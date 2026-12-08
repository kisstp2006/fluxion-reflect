/* SPDX-License-Identifier: BSL-1.0 */
/* Calls by name, and values written and read as JSON or CBOR through
 * fluxion-json's writer and reader. */

/* ------------------------------------------------------------------ calls */

#define MAX_PARAMS 32

static FX_NOINLINE fx_reflect_status call_slow(const fx_reflect_method *m, const fx_reflect_value *self, const fx_reflect_value *args, size_t count,
                                               const fx_reflect_value *result);

/* Arguments of the parameters' own types, a result of the result's: their
 * addresses handed over as they are. */
static FX_ALWAYS_INLINE fx_reflect_status method_fast(const fx_reflect_method *m, const fx_reflect_value *self, const fx_reflect_value *args,
                                                      size_t count, const fx_reflect_value *result) {
    const fx_reflect_type *ft = m->type;
    void *argv[5], **at = argv, *out = NULL;
    if (FX_UNLIKELY(count != ft->param_count || count > 4)) return call_slow(m, self, args, count, result);
    if (ft->traits & T_RETURNS) {
        if (FX_UNLIKELY(!result || result->type != ft->result || result->via || result->flags || !result->ptr))
            return call_slow(m, self, args, count, result);
        out = result->ptr;
    }
    if (m->flags & FX_REFLECT_TAKES_SELF) {
        if (FX_UNLIKELY(!self || self->via || !self->ptr || self->type->kind != FX_REFLECT_RECORD))
            return call_slow(m, self, args, count, result);
        *at++ = self->ptr;
    }
    for (size_t i = 0; i < count; i++) {
        if (FX_UNLIKELY(args[i].type != ft->params[i].type || args[i].via || !args[i].ptr))
            return call_slow(m, self, args, count, result);
        at[i] = args[i].ptr;
    }
    m->invoke(m->context, argv, out);
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_method_call(const fx_reflect_method *m, const fx_reflect_value *self, const fx_reflect_value *args, size_t count,
                                         const fx_reflect_value *result) {
    return method_fast(m, self, args, count, result);
}

static FX_NOINLINE fx_reflect_status call_slow(const fx_reflect_method *m, const fx_reflect_value *self, const fx_reflect_value *args, size_t count,
                                               const fx_reflect_value *result) {
    const fx_reflect_type *ft = m->type, *rt = ft->result;
    size_t n = ft->param_count, first = (m->flags & FX_REFLECT_TAKES_SELF) ? 1 : 0, used = 0;
    void *argv[MAX_PARAMS + 1], *out = NULL;
    union {
        unsigned char bytes[1024];
        max_align_t align;
    } room;
    fx_reflect_status s;
    if (count > n) return FX_REFLECT_ARGUMENT_COUNT;
    if (n > MAX_PARAMS) return FX_REFLECT_UNSUPPORTED;
    if (first) {
        fx_reflect_value c;
        if (!self) return FX_REFLECT_INVALID_ARGUMENT;
        if (FX_LIKELY(!self->via && self->ptr && self->type->kind == FX_REFLECT_RECORD)) argv[0] = self->ptr;
        else if ((s = inside(self, &c))) return s;
        else argv[0] = c.ptr;
    }
    for (size_t i = 0; i < n; i++) {
        const fx_reflect_param *p = &ft->params[i];
        if (i >= count) {
            if (!p->default_value) return FX_REFLECT_ARGUMENT_COUNT;
            argv[first + i] = (void *)p->default_value;
            continue;
        }
        if (FX_LIKELY(args[i].type == p->type && !args[i].via && args[i].ptr)) {
            argv[first + i] = args[i].ptr;
            continue;
        }
        uintptr_t at = align_up((uintptr_t)room.bytes + used, p->type->alignment);
        if (at + p->type->size > (uintptr_t)room.bytes + sizeof room.bytes) return FX_REFLECT_UNSUPPORTED;
        used = at + p->type->size - (uintptr_t)room.bytes;
        argv[first + i] = (void *)at;
        /* A number into a number, as most arguments are, written here: the
         * general conversion is a large function to go into for it. */
        if (!args[i].via && args[i].ptr && (p->type->kind == FX_REFLECT_INT || p->type->kind == FX_REFLECT_FLOAT) &&
            (args[i].type->kind == FX_REFLECT_INT || args[i].type->kind == FX_REFLECT_FLOAT)) {
            num v;
            read_num(args[i].type, args[i].ptr, &v);
            if (write_num(p->type, (void *)at, &v)) return FX_REFLECT_ARGUMENT_TYPE;
            continue;
        }
        memcpy((void *)at, p->type->default_value, p->type->size);
        fx_reflect_value slot = {p->type, (void *)at, NULL, 0};
        if (convert_value(&slot, &args[i], NULL, 0)) return FX_REFLECT_ARGUMENT_TYPE;
    }
    if (rt && rt->size) {
        if (result && result->type == rt && !result->via && !result->flags && result->ptr) {
            out = result->ptr;
        } else {
            uintptr_t at = align_up((uintptr_t)room.bytes + used, rt->alignment);
            if (at + rt->size > (uintptr_t)room.bytes + sizeof room.bytes) return FX_REFLECT_UNSUPPORTED;
            out = (void *)at;
            memcpy(out, rt->default_value, rt->size);
        }
    }
    m->invoke(m->context, argv, out);
    if (result && rt && out && out != result->ptr) {
        fx_reflect_value r = {rt, out, NULL, FX_REFLECT_CONST};
        return convert_value(result, &r, NULL, 0);
    }
    return FX_REFLECT_OK;
}

static FX_NOINLINE fx_reflect_status value_call_slow(const fx_reflect_value *v, const char *name, size_t len, const fx_reflect_value *args,
                                                     size_t count, const fx_reflect_value *result) {
    fx_reflect_value c;
    fx_reflect_status s = inside(v, &c);
    if (s) return s;
    if (c.type->kind != FX_REFLECT_RECORD) return FX_REFLECT_NOT_CALLABLE;
    const fx_reflect_method *m = fx_reflect_type_method(c.type, name, len);
    return m ? fx_reflect_method_call(m, &c, args, count, result) : FX_REFLECT_NO_SUCH_METHOD;
}

static FX_NOINLINE fx_reflect_status value_call_hashed(const fx_reflect_value *v, const char *name, size_t len, const fx_reflect_value *args,
                                                       size_t count, const fx_reflect_value *result) {
    const fx_reflect_type *t = v->type;
    size_t i = names_hashed(&t->method_names, t->methods, sizeof *t->methods, name, len);
    return i == SIZE_MAX ? FX_REFLECT_NO_SUCH_METHOD : fx_reflect_method_call(&t->methods[i], v, args, count, result);
}

/* Every way out a tail call: nothing kept across one. */
fx_reflect_status fx_reflect_value_call(const fx_reflect_value *v, const char *name, size_t len, const fx_reflect_value *args, size_t count,
                                        const fx_reflect_value *result) {
    const fx_reflect_type *t = v->type;
    if (FX_UNLIKELY(t->kind != FX_REFLECT_RECORD || v->via)) return value_call_slow(v, name, len, args, count, result);
    size_t i = names_quick(&t->method_names, t->methods, sizeof *t->methods, name, len);
    if (FX_UNLIKELY(i == SIZE_MAX)) return value_call_hashed(v, name, len, args, count, result);
    return method_fast(&t->methods[i], v, args, count, result);
}

/* ------------------------------------------------------------------ writing */

typedef struct json_out {
    fx_json_sink sink;
    char *user;
    size_t capacity, flushed;
    bool spilled;
    uint8_t spill[256];
} json_out;

/* Past the caller's buffer: what fits is kept, the rest only counted. */
static int json_spill(fx_json_sink *sink, const uint8_t *bytes, size_t n) {
    json_out *o = (json_out *)sink;
    if (!o->spilled) {
        size_t room = o->capacity - sink->end;
        if (room) memcpy(o->user + sink->end, bytes, n < room ? n : room);
        o->flushed = sink->end + n;
        o->spilled = true;
    } else {
        o->flushed += sink->end + n;
    }
    sink->buffer = o->spill;
    sink->end = 0;
    sink->capacity = sizeof o->spill;
    return 0;
}

#define JW(call)                                   \
    do {                                           \
        if ((call) != FX_JSON_OK) return FX_REFLECT_OUT_OF_RANGE; \
    } while (0)

static fx_reflect_status write_value(fx_json_writer *w, const fx_reflect_type *t, const void *p, const fx_reflect_json_options *o, int depth);

/* An enum's or a key's text; false when it is a number with no name. */
static bool name_text(const fx_reflect_type *t, const void *p, char *buffer, size_t capacity, fx_reflect_str *out) {
    num n;
    read_num(t, p, &n);
    const fx_reflect_member *m = member_of(t, n.i);
    if (m) return *out = m->name, true;
    if (!(t->traits & T_FLAGS) || !n.u) return false;
    size_t len = 0;
    uint64_t left = n.u;
    for (size_t i = 0; i < t->member_count && left; i++) {
        uint64_t bits = (uint64_t)t->members[i].value;
        if (!bits || (left & bits) != bits) continue;
        if (len + t->members[i].name.len + 1 > capacity) return false;
        if (len) buffer[len++] = '|';
        memcpy(buffer + len, t->members[i].name.ptr, t->members[i].name.len);
        len += t->members[i].name.len;
        left &= ~bits;
    }
    if (left) return false;
    *out = (fx_reflect_str){buffer, len};
    return true;
}

static fx_reflect_status write_items(fx_json_writer *w, const fx_reflect_type *child, const char *items, size_t n, const fx_reflect_json_options *o,
                                     int depth) {
    JW(fx_json_write_begin_array(w));
    for (size_t i = 0; i < n; i++) {
        fx_reflect_status s = write_value(w, child, items + i * child->size, o, depth + 1);
        if (s) return s;
    }
    JW(fx_json_write_end_array(w));
    return FX_REFLECT_OK;
}

static fx_reflect_status write_value(fx_json_writer *w, const fx_reflect_type *t, const void *p, const fx_reflect_json_options *o, int depth) {
    fx_reflect_status s;
    if (depth > WALK_DEPTH) return FX_REFLECT_UNSUPPORTED;
    switch (t->kind) {
    case FX_REFLECT_BOOL: JW(fx_json_write_bool(w, *(const uint8_t *)p != 0)); return FX_REFLECT_OK;
    case FX_REFLECT_FLOAT:
        if (t->bits == 32) { float f; memcpy(&f, p, 4); JW(fx_json_write_f32(w, f)); }
        else if (t->bits == 64) { double d; memcpy(&d, p, 8); JW(fx_json_write_f64(w, d)); }
        else { uint16_t h; memcpy(&h, p, 2); JW(fx_json_write_f16(w, h)); }
        return FX_REFLECT_OK;
    case FX_REFLECT_ENUM: {
        char buffer[256];
        fx_reflect_str name;
        if (name_text(t, p, buffer, sizeof buffer, &name)) {
            JW(fx_json_write_string(w, (const uint8_t *)name.ptr, name.len));
            return FX_REFLECT_OK;
        }
    } /* fall through: a number with no name */
    case FX_REFLECT_INT: {
        num n;
        read_num(t, p, &n);
        JW(n.tag == N_INT ? fx_json_write_i64(w, n.i) : fx_json_write_u64(w, n.u));
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_STRING: {
        const char *text;
        size_t len;
        t->ops.string.view(p, &text, &len);
        JW(fx_json_write_string(w, (const uint8_t *)text, len));
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_TYPE: {
        const fx_reflect_type *x = *(const fx_reflect_type *const *)p;
        JW(x ? fx_json_write_string(w, (const uint8_t *)x->name.ptr, x->name.len) : fx_json_write_null(w));
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_ARRAY: return write_items(w, t->child, p, t->count, o, depth);
    case FX_REFLECT_LIST: {
        void *items;
        size_t n;
        t->ops.list.view(p, &items, &n);
        return write_items(w, t->child, items, n, o, depth);
    }
    case FX_REFLECT_RECORD:
        JW(fx_json_write_begin_object(w));
        for (size_t i = 0; i < t->field_count; i++) {
            const fx_reflect_field *f = &t->fields[i];
            const void *at = (const char *)p + f->offset;
            scratch tmp;
            if (f->get || f->bit_size) {
                fx_reflect_value v = {f->type, (void *)p, f, 0};
                if (load(&v, &tmp, &at)) continue;
                if (o->skip_defaults && f->default_value && eql_at(f->type, at, f->default_value, depth)) continue;
            } else if (o->skip_defaults && eql_at(f->type, at, (const char *)t->default_value + f->offset, depth)) {
                continue;
            }
            JW(fx_json_write_key(w, (const uint8_t *)f->name.ptr, f->name.len));
            if ((s = write_value(w, f->type, at, o, depth + 1))) return s;
        }
        JW(fx_json_write_end_object(w));
        return FX_REFLECT_OK;
    case FX_REFLECT_OPTIONAL:
    case FX_REFLECT_POINTER: {
        const void *q = t->kind == FX_REFLECT_POINTER ? *(void *const *)p : optional_payload(t, p);
        if (!q) {
            JW(fx_json_write_null(w));
            return FX_REFLECT_OK;
        }
        return write_value(w, t->child, q, o, depth + 1);
    }
    case FX_REFLECT_VARIANT: {
        int32_t i = variant_active(t, p);
        const void *q = i < 0 ? NULL : variant_payload(t, p, (uint32_t)i);
        if (!q) {
            JW(fx_json_write_null(w));
            return FX_REFLECT_OK;
        }
        const fx_reflect_field *arm = &t->fields[i];
        if (arm->type->kind == FX_REFLECT_VOID) {
            JW(fx_json_write_string(w, (const uint8_t *)arm->name.ptr, arm->name.len));
            return FX_REFLECT_OK;
        }
        JW(fx_json_write_begin_object(w));
        JW(fx_json_write_key(w, (const uint8_t *)arm->name.ptr, arm->name.len));
        if ((s = write_value(w, arm->type, q, o, depth + 1))) return s;
        JW(fx_json_write_end_object(w));
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_MAP: {
        const fx_reflect_type *kt = t->key;
        bool object = kt->kind == FX_REFLECT_STRING || is_scalar(kt->kind);
        size_t at = 0;
        const void *k;
        void *v;
        JW(object ? fx_json_write_begin_object(w) : fx_json_write_begin_array(w));
        while (t->ops.map.next(p, &at, &k, &v)) {
            if (object) {
                char buffer[256];
                fx_reflect_str text;
                if (kt->kind == FX_REFLECT_STRING) kt->ops.string.view(k, &text.ptr, &text.len);
                else if (!(kt->kind == FX_REFLECT_ENUM && name_text(kt, k, buffer, sizeof buffer, &text))) scalar_text(kt, k, buffer, &text);
                JW(fx_json_write_key(w, (const uint8_t *)text.ptr, text.len));
            } else {
                JW(fx_json_write_begin_array(w));
                if ((s = write_value(w, kt, k, o, depth + 1))) return s;
            }
            if ((s = write_value(w, t->child, v, o, depth + 1))) return s;
            if (!object) JW(fx_json_write_end_array(w));
        }
        JW(object ? fx_json_write_end_object(w) : fx_json_write_end_array(w));
        return FX_REFLECT_OK;
    }
    default: JW(fx_json_write_null(w)); return FX_REFLECT_OK;
    }
}

fx_reflect_status fx_reflect_value_to_json(const fx_reflect_value *v, const fx_reflect_json_options *options, char *buffer, size_t capacity,
                                           size_t *needed) {
    static const fx_reflect_json_options none = {0};
    if (!options) options = &none;
    if (!buffer) capacity = 0;
    json_out o = {{(uint8_t *)buffer, 0, capacity, json_spill, NULL}, buffer, capacity, 0, false, {0}};
    fx_json_writer_options wo = {options->cbor ? FX_JSON_FORMAT_CBOR : FX_JSON_FORMAT_JSON, options->indent, 0, 0, FX_JSON_NON_FINITE_NULL, 80};
    fx_json_writer w;
    scratch tmp;
    const void *at;
    fx_reflect_status s = load(v, &tmp, &at);
    if (s) return s;
    fx_json_writer_init(&w, &o.sink, &wo);
    s = write_value(&w, v->type, at, options, 0);
    size_t total = o.spilled ? o.flushed + o.sink.end : o.sink.end;
    if (total < capacity) buffer[total] = 0;
    if (needed) *needed = total;
    return s;
}

/* ------------------------------------------------------------------ reading */

typedef struct json_in {
    fx_json_reader r;
    fx_reflect_arena *arena;
    const fx_reflect_json_options *o;
} json_in;

static void *json_realloc(void *context, void *ptr, size_t old_size, size_t new_size) {
    (void)context, (void)old_size;
    if (!new_size) {
        free(ptr);
        return NULL;
    }
    return realloc(ptr, new_size);
}

static fx_reflect_status from_json_status(fx_json_status s) { return s == FX_JSON_OUT_OF_MEMORY ? FX_REFLECT_OUT_OF_MEMORY : FX_REFLECT_SYNTAX; }

#define NEXT(token)                                                    \
    do {                                                               \
        fx_json_status js_ = fx_json_reader_next(&in->r, &(token));    \
        if (js_) return from_json_status(js_);                         \
    } while (0)
#define PEEK(kind)                                                     \
    do {                                                               \
        fx_json_status js_ = fx_json_reader_peek(&in->r, &(kind));     \
        if (js_) return from_json_status(js_);                         \
    } while (0)
#define SKIP()                                                         \
    do {                                                               \
        fx_json_status js_ = fx_json_reader_skip(&in->r);              \
        if (js_) return from_json_status(js_);                         \
    } while (0)

static fx_reflect_status read_at(json_in *in, const fx_reflect_type *t, void *p, int depth);

/* A map's slot for key: found, or made holding the default. */
static fx_reflect_status map_slot(const fx_reflect_type *t, void *map, const void *key, fx_reflect_arena *arena, void **slot) {
    if ((*slot = t->ops.map.find(map, key))) return FX_REFLECT_OK;
    if (!t->ops.map.insert) return FX_REFLECT_UNSUPPORTED;
    fx_reflect_status s = t->ops.map.insert(map, key, arena, slot);
    if (!s) memcpy(*slot, t->child->default_value, t->child->size);
    return s;
}

static fx_reflect_status read_field(json_in *in, const fx_reflect_field *f, void *p, int depth) {
    if (FX_LIKELY(!f->get && !f->bit_size)) return read_at(in, f->type, (char *)p + f->offset, depth);
    scratch tmp;
    const void *at;
    fx_reflect_value v = {f->type, p, f, 0};
    fx_reflect_status s = load(&v, &tmp, &at);
    if (s) return s;
    if (at != tmp.bytes) memcpy(tmp.bytes, at, f->type->size);
    if ((s = read_at(in, f->type, tmp.bytes, depth))) return s;
    s = store(&v, tmp.bytes);
    return s == FX_REFLECT_READ_ONLY ? FX_REFLECT_OK : s;
}

static fx_reflect_status read_at(json_in *in, const fx_reflect_type *t, void *p, int depth) {
    fx_json_token tk;
    uint8_t kind;
    fx_reflect_status s;
    if (depth > WALK_DEPTH) return FX_REFLECT_UNSUPPORTED;
    switch (t->kind) {
    case FX_REFLECT_BOOL:
        NEXT(tk);
        if (tk.kind != FX_JSON_BOOL) return FX_REFLECT_TYPE_MISMATCH;
        *(uint8_t *)p = tk.boolean;
        return FX_REFLECT_OK;
    case FX_REFLECT_INT:
    case FX_REFLECT_FLOAT:
    case FX_REFLECT_ENUM: {
        num n;
        NEXT(tk);
        if (tk.kind == FX_JSON_STRING && t->kind == FX_REFLECT_ENUM) s = enum_parse(t, (const char *)tk.text, tk.length, &n);
        else if (tk.kind != FX_JSON_NUMBER) return FX_REFLECT_TYPE_MISMATCH;
        else if (t->kind == FX_REFLECT_ENUM) s = fx_json_number_to_i64(tk.text, tk.length, &n.i) ? (n.tag = N_INT, FX_REFLECT_OK) : FX_REFLECT_OUT_OF_RANGE;
        else s = parse_num(t, (const char *)tk.text, tk.length, &n);
        return s ? s : write_num(t, p, &n);
    }
    case FX_REFLECT_STRING:
        NEXT(tk);
        if (tk.kind != FX_JSON_STRING) return FX_REFLECT_TYPE_MISMATCH;
        if (!in->arena && !(t->traits & T_OPS)) return FX_REFLECT_INVALID_ARGUMENT;
        return t->ops.string.assign(p, (const char *)tk.text, tk.length, in->arena);
    case FX_REFLECT_TYPE: {
        NEXT(tk);
        if (tk.kind == FX_JSON_NULL) return *(void **)p = NULL, FX_REFLECT_OK;
        if (tk.kind != FX_JSON_STRING) return FX_REFLECT_TYPE_MISMATCH;
        const fx_reflect_type *found = fx_reflect_registry_find(t->registry, (const char *)tk.text, tk.length);
        if (!found) return FX_REFLECT_UNKNOWN_TYPE;
        memcpy(p, &found, sizeof found);
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_RECORD:
        NEXT(tk);
        if (tk.kind != FX_JSON_OBJECT_BEGIN) return FX_REFLECT_TYPE_MISMATCH;
        if (!in->o->patch) memcpy(p, t->default_value, t->size);
        for (;;) {
            NEXT(tk);
            if (tk.kind == FX_JSON_OBJECT_END) return FX_REFLECT_OK;
            size_t i = names_find(&t->field_names, t->fields, sizeof *t->fields, (const char *)tk.text, tk.length);
            if (i == SIZE_MAX) SKIP();
            else if ((s = read_field(in, &t->fields[i], p, depth + 1))) return s;
        }
    case FX_REFLECT_ARRAY:
        NEXT(tk);
        if (tk.kind != FX_JSON_ARRAY_BEGIN) return FX_REFLECT_TYPE_MISMATCH;
        for (size_t i = 0;; i++) {
            PEEK(kind);
            if (kind == FX_JSON_ARRAY_END) break;
            if (i >= t->count) SKIP();
            else if ((s = read_at(in, t->child, (char *)p + i * t->child->size, depth + 1))) return s;
        }
        NEXT(tk);
        return FX_REFLECT_OK;
    case FX_REFLECT_LIST: {
        const fx_reflect_type *child = t->child;
        size_t size = child->size, cap = 0, n = 0;
        char *items = NULL;
        NEXT(tk);
        if (tk.kind != FX_JSON_ARRAY_BEGIN) return FX_REFLECT_TYPE_MISMATCH;
        if (!in->arena) return FX_REFLECT_INVALID_ARGUMENT;
        for (;;) {
            PEEK(kind);
            if (kind == FX_JSON_ARRAY_END) break;
            if (n == cap) {
                char *grown = fx_reflect_arena_alloc(in->arena, (cap = cap ? cap * 2 : 4) * (size ? size : 1), child->alignment);
                if (!grown) return FX_REFLECT_OUT_OF_MEMORY;
                if (n) memcpy(grown, items, n * size);
                items = grown;
            }
            memcpy(items + n * size, child->default_value, size);
            if ((s = read_at(in, child, items + n * size, depth + 1))) return s;
            n++;
        }
        NEXT(tk);
        if (!(t->traits & T_OPS)) {
            ((plain_list *)p)->items = items;
            ((plain_list *)p)->count = n;
            return FX_REFLECT_OK;
        }
        void *to;
        if ((s = resize_list(t, p, n, in->arena))) return s;
        t->ops.list.view(p, &to, &n);
        if (n) memcpy(to, items, n * size);
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_OPTIONAL:
    case FX_REFLECT_POINTER: {
        PEEK(kind);
        if (kind == FX_JSON_NULL) {
            NEXT(tk);
            if (t->kind == FX_REFLECT_POINTER) *(void **)p = NULL;
            else if (t->traits & T_OPS) t->ops.optional.set_null(p);
            else ((unsigned char *)p)[t->tag_offset] = 0;
            return FX_REFLECT_OK;
        }
        void *target = t->kind == FX_REFLECT_OPTIONAL ? optional_init(t, p) : *(void **)p;
        if (!target) {
            if (!in->arena) return FX_REFLECT_INVALID_ARGUMENT;
            if (!(target = fx_reflect_arena_alloc(in->arena, t->child->size ? t->child->size : 1, t->child->alignment))) return FX_REFLECT_OUT_OF_MEMORY;
            memcpy(target, t->child->default_value, t->child->size);
            *(void **)p = target;
        }
        return read_at(in, t->child, target, depth + 1);
    }
    case FX_REFLECT_VARIANT: {
        NEXT(tk);
        bool object = tk.kind == FX_JSON_OBJECT_BEGIN;
        if (object) NEXT(tk);
        if (tk.kind != FX_JSON_STRING && tk.kind != FX_JSON_KEY) return FX_REFLECT_TYPE_MISMATCH;
        size_t i = names_find(&t->field_names, t->fields, sizeof *t->fields, (const char *)tk.text, tk.length);
        if (i == SIZE_MAX) return FX_REFLECT_NO_SUCH_FIELD;
        void *payload = variant_activate(t, p, i);
        if (!payload) return FX_REFLECT_OUT_OF_MEMORY;
        if (!object) return FX_REFLECT_OK;
        if ((s = read_at(in, t->fields[i].type, payload, depth + 1))) return s;
        NEXT(tk);
        return tk.kind == FX_JSON_OBJECT_END ? FX_REFLECT_OK : FX_REFLECT_SYNTAX;
    }
    case FX_REFLECT_MAP: {
        const fx_reflect_type *kt = t->key;
        scratch key;
        void *slot;
        NEXT(tk);
        bool object = tk.kind == FX_JSON_OBJECT_BEGIN;
        if (!object && tk.kind != FX_JSON_ARRAY_BEGIN) return FX_REFLECT_TYPE_MISMATCH;
        for (;;) {
            memcpy(key.bytes, kt->default_value, kt->size);
            if (object) {
                NEXT(tk);
                if (tk.kind == FX_JSON_OBJECT_END) return FX_REFLECT_OK;
                fx_reflect_value k = {kt, key.bytes, NULL, 0};
                if ((s = fx_reflect_value_set_string(&k, (const char *)tk.text, tk.length, in->arena))) return s;
            } else {
                PEEK(kind);
                if (kind == FX_JSON_ARRAY_END) {
                    NEXT(tk);
                    return FX_REFLECT_OK;
                }
                NEXT(tk);
                if (tk.kind != FX_JSON_ARRAY_BEGIN) return FX_REFLECT_TYPE_MISMATCH;
                if ((s = read_at(in, kt, key.bytes, depth + 1))) return s;
            }
            if ((s = map_slot(t, p, key.bytes, in->arena, &slot)) || (s = read_at(in, t->child, slot, depth + 1))) return s;
            if (!object) {
                NEXT(tk);
                if (tk.kind != FX_JSON_ARRAY_END) return FX_REFLECT_SYNTAX;
            }
        }
    }
    default: SKIP(); return FX_REFLECT_OK;
    }
}

fx_reflect_status fx_reflect_value_from_json(const fx_reflect_value *v, const char *text, size_t len, const fx_reflect_json_options *options,
                                             fx_reflect_arena *arena) {
    static const fx_reflect_json_options none = {0};
    if (v->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    json_in state, *in = &state;
    fx_json_reader_options ro = {FX_JSON_SYNTAX_JSON, options && options->cbor ? FX_JSON_FORMAT_CBOR : FX_JSON_FORMAT_JSON, 512, NULL};
    in->arena = arena;
    in->o = options ? options : &none;
    fx_json_reader_init(&in->r, (const uint8_t *)text, len, &ro, json_realloc, NULL);
    fx_reflect_status s;
    if (!v->via) {
        s = v->ptr ? read_at(in, v->type, v->ptr, 0) : FX_REFLECT_NULL;
    } else {
        scratch tmp;
        const void *at;
        if (!(s = load(v, &tmp, &at))) {
            if (at != tmp.bytes) memcpy(tmp.bytes, at, v->type->size);
            if (!(s = read_at(in, v->type, tmp.bytes, 0))) s = store(v, tmp.bytes);
        }
    }
    fx_json_token end;
    if (!s && (fx_json_reader_next(&in->r, &end) || end.kind != FX_JSON_END)) s = FX_REFLECT_SYNTAX;
    fx_json_reader_free(&in->r);
    return s;
}
