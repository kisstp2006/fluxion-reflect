/* SPDX-License-Identifier: BSL-1.0 */
/* Paths: "position.y", "inventory[2].name", "stats[\"hp\"]", read against a
 * type into steps - one offset for a run of fields and array items - and
 * followed into values. */

enum { S_OFFSET, S_DEREF, S_UNWRAP, S_ARM, S_LIST, S_KEY, S_VIA };

typedef struct step {
    uint8_t op, constant;
    /* The segment it came from, for explain. */
    uint16_t at, len;
    uint32_t arm;
    /* An offset, or an index. */
    size_t n;
    /* What the step goes into. */
    const fx_reflect_type *type;
    /* A key's bytes; a property's or bit field's field. */
    const void *key;
} step;

typedef struct compiled {
    step *steps;
    size_t count, cap;
    unsigned char *keys;
    size_t used, key_cap;
    const fx_reflect_type *type;
    /* Where reading it stopped, and in what. */
    size_t at, len;
    const fx_reflect_type *in;
} compiled;

struct fx_reflect_path {
    const fx_reflect_type *from, *type;
    size_t count;
    step *steps;
};

static fx_reflect_status push(compiled *c, step s) {
    step *last = c->count ? &c->steps[c->count - 1] : NULL;
    if (s.op == S_OFFSET && last && last->op == S_OFFSET) {
        last->n += s.n;
        last->constant |= s.constant;
        last->len = (uint16_t)(s.at + s.len - last->at);
        return FX_REFLECT_OK;
    }
    if (c->count == c->cap) return FX_REFLECT_OUT_OF_MEMORY;
    c->steps[c->count++] = s;
    return FX_REFLECT_OK;
}

static void *keys_alloc(compiled *c, size_t size, size_t alignment) {
    uintptr_t base = (uintptr_t)c->keys, p = align_up(base + c->used, alignment ? alignment : 1);
    if (p + size > base + c->key_cap) return NULL;
    c->used = p + size - base;
    return (void *)p;
}

static fx_reflect_status fail(compiled *c, fx_reflect_status s, size_t at, size_t len) {
    c->at = at, c->len = len, c->in = c->type;
    return s;
}

static fx_reflect_status compile(compiled *c, const fx_reflect_type *t, const char *p, size_t n) {
    fx_reflect_status s;
    bool via = false;
    c->type = t;
    for (size_t i = 0; i < n;) {
        size_t start = i;
        const char *text;
        size_t len;
        bool bracket = p[i] == '[', quoted = false;
        if (via) return fail(c, FX_REFLECT_UNSUPPORTED, i, n - i);
        if (bracket) {
            i++;
            if (i < n && p[i] == '"') {
                char *out = keys_alloc(c, n - i, 1);
                if (!out) return FX_REFLECT_OUT_OF_MEMORY;
                len = 0;
                for (i++; i < n && p[i] != '"'; i++) out[len++] = p[i] == '\\' && i + 1 < n ? p[++i] : p[i];
                if (i + 1 >= n || p[i + 1] != ']') return fail(c, FX_REFLECT_SYNTAX, start, n - start);
                text = out, quoted = true, i += 2;
            } else {
                text = p + i;
                while (i < n && p[i] != ']') i++;
                if (i == n) return fail(c, FX_REFLECT_SYNTAX, start, n - start);
                len = (size_t)(p + i - text), i++;
            }
        } else {
            if (start && p[i++] != '.') return fail(c, FX_REFLECT_SYNTAX, start, 1);
            text = p + i;
            while (i < n && p[i] != '.' && p[i] != '[') i++;
            len = (size_t)(p + i - text);
            if (!len) return fail(c, FX_REFLECT_SYNTAX, start, i - start + (i < n));
        }
        uint16_t at = (uint16_t)start, seg = (uint16_t)(i - start);
        while (c->type->kind == FX_REFLECT_POINTER || c->type->kind == FX_REFLECT_OPTIONAL) {
            if ((s = push(c, (step){c->type->kind == FX_REFLECT_POINTER ? S_DEREF : S_UNWRAP, 0, at, seg, 0, 0, c->type, NULL}))) return s;
            c->type = c->type->child;
        }
        const fx_reflect_type *in = c->type;
        if (!bracket) {
            if (in->kind != FX_REFLECT_RECORD && in->kind != FX_REFLECT_VARIANT) return fail(c, FX_REFLECT_TYPE_MISMATCH, start, i - start);
            size_t f = names_find(&in->field_names, in->fields, sizeof *in->fields, text, len);
            if (f == SIZE_MAX) return fail(c, FX_REFLECT_NO_SUCH_FIELD, (size_t)(text - p), len);
            const fx_reflect_field *field = &in->fields[f];
            uint8_t constant = (field->flags & FX_REFLECT_READ_ONLY_FIELD) || (field->get && !field->set) ? FX_REFLECT_CONST : 0;
            if (in->kind == FX_REFLECT_VARIANT) s = push(c, (step){S_ARM, 0, at, seg, (uint32_t)f, 0, in, NULL});
            else if (field->get || field->bit_size) s = push(c, (step){S_VIA, constant, at, seg, 0, 0, in, field}), via = true;
            else s = push(c, (step){S_OFFSET, constant, at, seg, 0, field->offset, in, NULL});
            if (s) return s;
            c->type = field->type;
            continue;
        }
        /* An index: digits, perhaps a minus first. */
        int64_t index = 0;
        bool is_index = !quoted && len && len < 19 && (text[0] == '-' ? len > 1 : true);
        for (size_t d = text[0] == '-'; is_index && d < len; d++) {
            is_index = text[d] >= '0' && text[d] <= '9';
            index = index * 10 + (text[d] - '0');
        }
        if (text[0] == '-') index = -index;
        if (in->kind == FX_REFLECT_ARRAY || in->kind == FX_REFLECT_LIST) {
            if (!is_index) return fail(c, FX_REFLECT_SYNTAX, start, i - start);
            if (index < 0 || (in->kind == FX_REFLECT_ARRAY && (uint64_t)index >= in->count))
                return fail(c, FX_REFLECT_INDEX_OUT_OF_BOUNDS, start, i - start);
            if (in->kind == FX_REFLECT_ARRAY) s = push(c, (step){S_OFFSET, 0, at, seg, 0, (size_t)index * in->child->size, in, NULL});
            else s = push(c, (step){S_LIST, 0, at, seg, 0, (size_t)index, in, NULL});
        } else if (in->kind == FX_REFLECT_MAP) {
            const fx_reflect_type *kt = in->key;
            void *key = keys_alloc(c, kt->size ? kt->size : 1, kt->alignment);
            if (!key) return FX_REFLECT_OUT_OF_MEMORY;
            memcpy(key, kt->default_value, kt->size);
            if (kt->kind == FX_REFLECT_STRING && !quoted) {
                char *copy = keys_alloc(c, len, 1);
                if (!copy) return FX_REFLECT_OUT_OF_MEMORY;
                memcpy(copy, text, len);
                text = copy;
            }
            fx_reflect_value k = {kt, key, NULL, 0};
            if (fx_reflect_value_set_string(&k, text, len, NULL)) return fail(c, FX_REFLECT_NO_SUCH_KEY, start, i - start);
            s = push(c, (step){S_KEY, 0, at, seg, 0, 0, in, key});
        } else {
            return fail(c, FX_REFLECT_TYPE_MISMATCH, start, i - start);
        }
        if (s) return s;
        c->type = in->child;
    }
    return FX_REFLECT_OK;
}

/* Steps followed from v; *failed says which one stopped. */
static fx_reflect_status run(const step *steps, size_t count, const fx_reflect_type *end, const fx_reflect_value *v, fx_reflect_value *out,
                             size_t *failed) {
    char *p = v->ptr;
    uint32_t flags = v->flags;
    fx_reflect_status s = FX_REFLECT_OK;
    size_t k = 0;
    if (v->via) return *failed = 0, FX_REFLECT_UNSUPPORTED;
    if (!p) return *failed = 0, FX_REFLECT_NULL;
    for (; k < count; k++) {
        const step *st = &steps[k];
        flags |= st->constant;
        switch (st->op) {
        case S_OFFSET: p += st->n; continue;
        case S_DEREF: p = *(char **)p; break;
        case S_UNWRAP: p = optional_payload(st->type, p); break;
        case S_ARM:
            if ((st->type->key || (st->type->traits & T_OPS)) && variant_active(st->type, p) != (int32_t)st->arm) {
                s = FX_REFLECT_INACTIVE_ARM;
                goto stop;
            }
            p = variant_payload(st->type, p, st->arm);
            break;
        case S_LIST: {
            void *items;
            size_t n;
            st->type->ops.list.view(p, &items, &n);
            if (st->n >= n) {
                s = FX_REFLECT_INDEX_OUT_OF_BOUNDS;
                goto stop;
            }
            p = (char *)items + st->n * st->type->child->size;
            continue;
        }
        case S_KEY:
            if (!(p = st->type->ops.map.find(p, st->key))) {
                s = FX_REFLECT_NO_SUCH_KEY;
                goto stop;
            }
            continue;
        default:
            *out = (fx_reflect_value){end, p, st->key, flags};
            return FX_REFLECT_OK;
        }
        if (!p) {
            s = FX_REFLECT_NULL;
            goto stop;
        }
    }
    *out = (fx_reflect_value){end, p, NULL, flags};
    return FX_REFLECT_OK;
stop:
    *failed = k;
    return s;
}

/* Room enough for any path of len bytes, but for a long run of pointers
 * to pointers: then compile says OUT_OF_MEMORY, and is given more. */
static void path_room(const char *p, size_t len, size_t *steps, size_t *keys) {
    size_t brackets = 0;
    for (size_t i = 0; i < len; i++) brackets += p[i] == '[';
    *steps = 4 * len + 8;
    *keys = 2 * len + brackets * (TMP + 16) + 16;
}

fx_reflect_status fx_reflect_path_compile(const fx_reflect_type *t, const char *p, size_t len, fx_reflect_path **out) {
    size_t steps, keys;
    path_room(p, len, &steps, &keys);
    if (len > UINT16_MAX) return FX_REFLECT_INVALID_ARGUMENT;
    for (;; steps *= 4) {
        fx_reflect_path *path = malloc(sizeof *path + steps * sizeof(step) + keys);
        if (!path) return FX_REFLECT_OUT_OF_MEMORY;
        compiled c = {(step *)(path + 1), 0, steps, (unsigned char *)((step *)(path + 1) + steps), 0, keys, NULL, 0, 0, NULL};
        fx_reflect_status s = compile(&c, t, p, len);
        if (s == FX_REFLECT_OK) {
            *path = (fx_reflect_path){t, c.type, c.count, c.steps};
            *out = path;
            return s;
        }
        free(path);
        if (s != FX_REFLECT_OUT_OF_MEMORY || c.count < c.cap || steps > 4096) return s;
    }
}

fx_reflect_status fx_reflect_path_follow(const fx_reflect_path *path, const fx_reflect_value *v, fx_reflect_value *out) {
    size_t failed;
    if (v->type != path->from && !fx_reflect_type_is(v->type, path->from) && !fx_reflect_type_same(v->type, path->from))
        return FX_REFLECT_TYPE_MISMATCH;
    return run(path->steps, path->count, path->type, v, out, &failed);
}

const fx_reflect_type *fx_reflect_path_type(const fx_reflect_path *path) { return path->type; }
void fx_reflect_path_destroy(fx_reflect_path *path) { free(path); }

/* A path compiled and followed, for what value_path will not take as it goes. */
static fx_reflect_status path_once(const fx_reflect_value *v, const char *p, size_t len, fx_reflect_value *out) {
    step steps[16];
    union {
        unsigned char bytes[512];
        max_align_t align;
    } keys;
    size_t failed;
    compiled c = {steps, 0, 16, keys.bytes, 0, sizeof keys, NULL, 0, 0, NULL};
    fx_reflect_status s = len <= UINT16_MAX ? compile(&c, v->type, p, len) : FX_REFLECT_OUT_OF_MEMORY;
    if (FX_LIKELY(s == FX_REFLECT_OK)) return run(c.steps, c.count, c.type, v, out, &failed);
    if (s != FX_REFLECT_OUT_OF_MEMORY) return s;
    /* Too long for the stack. */
    fx_reflect_path *path;
    if ((s = fx_reflect_path_compile(v->type, p, len, &path))) return s;
    s = fx_reflect_path_follow(path, v, out);
    fx_reflect_path_destroy(path);
    return s;
}

/* Followed as it is read, segment by segment. */
fx_reflect_status fx_reflect_value_path(const fx_reflect_value *v, const char *p, size_t n, fx_reflect_value *out) {
    fx_reflect_value at = *v;
    fx_reflect_status s;
    for (size_t i = 0; i < n;) {
        const char *text;
        size_t len, start = i;
        if (p[i] != '[') {
            if (start && p[i++] != '.') return FX_REFLECT_SYNTAX;
            for (text = p + i; i < n && p[i] != '.' && p[i] != '['; i++) {}
            if (!(len = (size_t)(p + i - text))) return FX_REFLECT_SYNTAX;
            if ((s = fx_reflect_value_field(&at, text, len, &at))) return s;
            continue;
        }
        /* A quoted key: compiled, which unescapes it. */
        if (i + 1 < n && p[i + 1] == '"') return path_once(v, p, n, out);
        for (text = p + ++i; i < n && p[i] != ']'; i++) {}
        if (i == n) return FX_REFLECT_SYNTAX;
        len = (size_t)(p + i++ - text);
        fx_reflect_value c;
        if ((s = inside(&at, &c))) return s;
        if (c.type->kind == FX_REFLECT_MAP) {
            scratch key;
            const fx_reflect_type *kt = c.type->key;
            memcpy(key.bytes, kt->default_value, kt->size);
            fx_reflect_value k = {kt, key.bytes, NULL, 0};
            if (fx_reflect_value_set_string(&k, text, len, NULL)) return FX_REFLECT_NO_SUCH_KEY;
            if ((s = fx_reflect_value_lookup(&c, &k, &at))) return s;
            continue;
        }
        if (c.type->kind != FX_REFLECT_ARRAY && c.type->kind != FX_REFLECT_LIST) return FX_REFLECT_TYPE_MISMATCH;
        bool negative = len && text[0] == '-';
        size_t index = 0, d = negative;
        if (d == len || len - d > 18) return FX_REFLECT_SYNTAX;
        for (; d < len; d++) {
            if (text[d] < '0' || text[d] > '9') return FX_REFLECT_SYNTAX;
            index = index * 10 + (size_t)(text[d] - '0');
        }
        if (negative) return FX_REFLECT_INDEX_OUT_OF_BOUNDS;
        if ((s = fx_reflect_value_index(&c, index, &at))) return s;
    }
    *out = at;
    return FX_REFLECT_OK;
}

size_t fx_reflect_value_explain_path(const fx_reflect_value *v, const char *p, size_t len, char *buffer, size_t capacity) {
    size_t steps, keys, failed = 0;
    path_room(p, len, &steps, &keys);
    if (len > UINT16_MAX) return (size_t)snprintf(buffer, capacity, "a path of %zu bytes is too long", len);
    void *block = malloc(steps * sizeof(step) + keys);
    if (!block) return (size_t)snprintf(buffer, capacity, "out of memory");
    compiled c = {block, 0, steps, (unsigned char *)block + steps * sizeof(step), 0, keys, NULL, 0, 0, NULL};
    fx_reflect_value out;
    fx_reflect_status s = compile(&c, v->type, p, len);
    int n = 0, prefix;
    const fx_reflect_type *in = c.in;
    if (s) {
        prefix = (int)(c.at + c.len);
        if (s == FX_REFLECT_NO_SUCH_FIELD) {
            fx_reflect_str near = suggest_in(in->fields, sizeof *in->fields, in->field_count, p + c.at, c.len);
            n = snprintf(buffer, capacity, "%.*s: %.*s has no field \"%.*s\"", prefix, p, (int)in->name.len, in->name.ptr, (int)c.len, p + c.at);
            if (near.len && n >= 0 && (size_t)n < capacity)
                n += snprintf(buffer + n, capacity - (size_t)n, "; did you mean \"%.*s\"?", (int)near.len, near.ptr);
        } else if (s == FX_REFLECT_TYPE_MISMATCH) {
            n = snprintf(buffer, capacity, "%.*s: %.*s is a %s, which has %s", prefix, p, (int)in->name.len, in->name.ptr,
                         fx_reflect_kind_name(in->kind), p[c.at] == '[' ? "no items" : "no fields");
        } else if (s == FX_REFLECT_INDEX_OUT_OF_BOUNDS) {
            n = snprintf(buffer, capacity, "%.*s: past the end of %.*s, which holds %zu", prefix, p, (int)in->name.len, in->name.ptr, in->count);
        } else if (s == FX_REFLECT_UNSUPPORTED) {
            n = snprintf(buffer, capacity, "%.*s: nothing goes past a property or a bit field", prefix, p);
        } else if (s == FX_REFLECT_SYNTAX) {
            n = snprintf(buffer, capacity, "%.*s: does not read as a path", prefix, p);
        } else {
            n = snprintf(buffer, capacity, "%.*s: %s", prefix, p, fx_reflect_status_name(s));
        }
    } else if ((s = run(c.steps, c.count, c.type, v, &out, &failed))) {
        const step *st = &c.steps[failed < c.count ? failed : 0];
        prefix = c.count ? (int)(st->at + st->len) : 0;
        if (s == FX_REFLECT_INDEX_OUT_OF_BOUNDS) {
            fx_reflect_value at = *v;
            size_t count = 0;
            void *items;
            if (!run(c.steps, failed, st->type, v, &at, &failed)) st->type->ops.list.view(at.ptr, &items, &count);
            n = snprintf(buffer, capacity, "%.*s: index %zu, but it holds %zu", prefix, p, st->n, count);
        } else if (s == FX_REFLECT_INACTIVE_ARM) {
            n = snprintf(buffer, capacity, "%.*s: not the live arm of %.*s", prefix, p, (int)st->type->name.len, st->type->name.ptr);
        } else {
            n = snprintf(buffer, capacity, "%.*s: %s", prefix, p, fx_reflect_status_name(s));
        }
    } else if (capacity) {
        buffer[0] = 0;
    }
    free(block);
    return n < 0 ? 0 : (size_t)n;
}
