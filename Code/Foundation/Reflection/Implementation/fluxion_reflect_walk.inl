/* SPDX-License-Identifier: BSL-1.0 */
/* Walks through whole values: compare, hash, diff, visit, convert, drop,
 * and a type written in fluxion-data's schema grammar. */

#define WALK_DEPTH 256

/* A property's or bit field's value read from each owner; false when it
 * cannot be (a property too big to hold). */
static bool load_pair(const fx_reflect_field *f, const void *a, const void *b, scratch *ta, scratch *tb, const void **pa, const void **pb) {
    fx_reflect_value va = {f->type, (void *)a, f, 0}, vb = {f->type, (void *)b, f, 0};
    return !load(&va, ta, pa) && !load(&vb, tb, pb);
}

/* ------------------------------------------------------------------ compare */

static bool eql_at(const fx_reflect_type *t, const void *a, const void *b, int depth);

static bool eql_items(const fx_reflect_type *child, const char *a, const char *b, size_t count, int depth) {
    if (child->traits & T_PLAIN) return memcmp(a, b, count * child->size) == 0;
    for (size_t i = 0; i < count; i++)
        if (!eql_at(child, a + i * child->size, b + i * child->size, depth)) return false;
    return true;
}

static bool eql_at(const fx_reflect_type *t, const void *a, const void *b, int depth) {
    if (t->traits & T_PLAIN) return memcmp(a, b, t->size) == 0;
    if (depth > WALK_DEPTH) return false;
    switch (t->kind) {
    case FX_REFLECT_BOOL: return (*(const uint8_t *)a != 0) == (*(const uint8_t *)b != 0);
    case FX_REFLECT_INT:
    case FX_REFLECT_ENUM: {
        num x, y;
        read_num(t, a, &x);
        read_num(t, b, &y);
        return x.u == y.u;
    }
    case FX_REFLECT_POINTER: {
        const void *pa = *(void *const *)a, *pb = *(void *const *)b;
        return pa == pb || (pa && pb && eql_at(t->child, pa, pb, depth + 1));
    }
    case FX_REFLECT_STRING: {
        const char *x, *y;
        size_t n, m;
        t->ops.string.view(a, &x, &n);
        t->ops.string.view(b, &y, &m);
        return n == m && memcmp(x, y, n) == 0;
    }
    case FX_REFLECT_ARRAY: return eql_items(t->child, a, b, t->count, depth + 1);
    case FX_REFLECT_LIST: {
        void *x, *y;
        size_t n, m;
        t->ops.list.view(a, &x, &n);
        t->ops.list.view(b, &y, &m);
        return n == m && eql_items(t->child, x, y, n, depth + 1);
    }
    case FX_REFLECT_MAP: {
        if (t->ops.map.count(a) != t->ops.map.count(b)) return false;
        size_t at = 0;
        const void *k;
        void *va;
        while (t->ops.map.next(a, &at, &k, &va)) {
            void *vb = t->ops.map.find(b, k);
            if (!vb || !eql_at(t->child, va, vb, depth + 1)) return false;
        }
        return true;
    }
    case FX_REFLECT_RECORD:
        for (size_t i = 0; i < t->field_count; i++) {
            const fx_reflect_field *f = &t->fields[i];
            if (FX_LIKELY(!f->get && !f->bit_size)) {
                if (!eql_at(f->type, (const char *)a + f->offset, (const char *)b + f->offset, depth)) return false;
                continue;
            }
            scratch ta, tb;
            const void *pa, *pb;
            if (load_pair(f, a, b, &ta, &tb, &pa, &pb) && !eql_at(f->type, pa, pb, depth)) return false;
        }
        return true;
    case FX_REFLECT_VARIANT: {
        int32_t i = variant_active(t, a);
        if (i != variant_active(t, b)) return false;
        if (i < 0) return memcmp(a, b, t->size) == 0;
        const void *pa = variant_payload(t, a, (uint32_t)i), *pb = variant_payload(t, b, (uint32_t)i);
        return pa == pb || (pa && pb && eql_at(t->fields[i].type, pa, pb, depth + 1));
    }
    case FX_REFLECT_OPTIONAL: {
        const void *pa = optional_payload(t, a), *pb = optional_payload(t, b);
        return pa ? pb && eql_at(t->child, pa, pb, depth + 1) : !pb;
    }
    default: return true;
    }
}

bool fx_reflect_value_eql(const fx_reflect_value *a, const fx_reflect_value *b) {
    scratch ta, tb;
    const void *pa, *pb;
    if (!fx_reflect_type_same(a->type, b->type) || load(a, &ta, &pa) || load(b, &tb, &pb)) return false;
    return eql_at(a->type, pa, pb, 0);
}

/* ------------------------------------------------------------------ hash */

static uint64_t hash_at(const fx_reflect_type *t, const void *p, uint64_t h, int depth);

static uint64_t hash_items(const fx_reflect_type *child, const char *items, size_t count, uint64_t h, int depth) {
    h = fx_hash_combine_step(h, count);
    if (child->traits & T_PLAIN) return fx_hash_xx64(items, count * child->size, h);
    for (size_t i = 0; i < count; i++) h = hash_at(child, items + i * child->size, h, depth);
    return h;
}

static uint64_t hash_at(const fx_reflect_type *t, const void *p, uint64_t h, int depth) {
    if (t->traits & T_PLAIN) {
        if (t->size > 8) return fx_hash_xx64(p, t->size, h);
        uint64_t w = 0;
        memcpy(&w, p, t->size);
        return fx_hash_combine_step(h, w);
    }
    if (depth > WALK_DEPTH) return h;
    switch (t->kind) {
    case FX_REFLECT_BOOL: return fx_hash_combine_step(h, *(const uint8_t *)p != 0);
    case FX_REFLECT_INT:
    case FX_REFLECT_ENUM: {
        num x;
        read_num(t, p, &x);
        return fx_hash_combine_step(h, x.u);
    }
    case FX_REFLECT_POINTER: {
        const void *q = *(void *const *)p;
        return q ? hash_at(t->child, q, fx_hash_combine_step(h, 1), depth + 1) : fx_hash_combine_step(h, 0);
    }
    case FX_REFLECT_STRING: {
        const char *x;
        size_t n;
        t->ops.string.view(p, &x, &n);
        return fx_hash_xx64(x, n, h);
    }
    case FX_REFLECT_ARRAY: return hash_items(t->child, p, t->count, h, depth + 1);
    case FX_REFLECT_LIST: {
        void *items;
        size_t n;
        t->ops.list.view(p, &items, &n);
        return hash_items(t->child, items, n, h, depth + 1);
    }
    case FX_REFLECT_MAP: {
        /* In no order: the entries' hashes summed. */
        uint64_t sum = 0;
        size_t at = 0;
        const void *k;
        void *v;
        while (t->ops.map.next(p, &at, &k, &v)) sum += hash_at(t->child, v, hash_at(t->key, k, 0, depth + 1), depth + 1);
        return fx_hash_combine_step(h, sum);
    }
    case FX_REFLECT_RECORD:
        for (size_t i = 0; i < t->field_count; i++) {
            const fx_reflect_field *f = &t->fields[i];
            if (FX_LIKELY(!f->get && !f->bit_size)) {
                h = hash_at(f->type, (const char *)p + f->offset, h, depth);
                continue;
            }
            scratch tmp;
            const void *at;
            fx_reflect_value v = {f->type, (void *)p, f, 0};
            if (!load(&v, &tmp, &at)) h = hash_at(f->type, at, h, depth);
        }
        return h;
    case FX_REFLECT_VARIANT: {
        int32_t i = variant_active(t, p);
        if (i < 0) return fx_hash_xx64(p, t->size, h);
        const void *q = variant_payload(t, p, (uint32_t)i);
        h = fx_hash_combine_step(h, (uint64_t)i);
        return q ? hash_at(t->fields[i].type, q, h, depth + 1) : h;
    }
    case FX_REFLECT_OPTIONAL: {
        const void *q = optional_payload(t, p);
        return q ? hash_at(t->child, q, fx_hash_combine_step(h, 1), depth + 1) : fx_hash_combine_step(h, 0);
    }
    default: return h;
    }
}

uint64_t fx_reflect_value_hash(const fx_reflect_value *v) {
    scratch tmp;
    const void *at;
    return load(v, &tmp, &at) ? 0 : hash_at(v->type, at, FX_HASH_COMBINE_EMPTY, 0);
}

/* ------------------------------------------------------------------ diff */

typedef struct differ {
    fx_reflect_diff_fn fn;
    void *context;
    size_t len, found;
    bool stop;
    char path[512];
} differ;

static size_t diff_push(differ *d, const char *format, int n, const char *text) {
    size_t old = d->len;
    int w = snprintf(d->path + d->len, sizeof d->path - d->len, format, n, text);
    if (w > 0) d->len += (size_t)w < sizeof d->path - d->len ? (size_t)w : sizeof d->path - 1 - d->len;
    return old;
}

static size_t diff_index(differ *d, size_t i) {
    char digits[24];
    snprintf(digits, sizeof digits, "%zu", i);
    return diff_push(d, "[%.*s]", (int)strlen(digits), digits);
}

static void diff_pop(differ *d, size_t old) { d->path[d->len = old] = 0; }

static void diff_report(differ *d, const fx_reflect_type *t, const void *a, const void *b) {
    fx_reflect_value va = {t, (void *)a, NULL, FX_REFLECT_CONST}, vb = {t, (void *)b, NULL, FX_REFLECT_CONST};
    d->found++;
    if (d->fn && !d->fn(d->context, d->path, d->len, a ? &va : NULL, b ? &vb : NULL)) d->stop = true;
}

/* A map's key as a path writes it. */
static size_t diff_key(differ *d, const fx_reflect_type *t, const void *k) {
    char text[64];
    num n;
    fx_reflect_str s;
    fx_reflect_value v = {t, (void *)k, NULL, FX_REFLECT_CONST};
    if (t->kind == FX_REFLECT_STRING && !fx_reflect_value_get_string(&v, &s)) return diff_push(d, "[\"%.*s\"]", (int)s.len, s.ptr);
    if (!fx_reflect_value_get_string(&v, &s)) return diff_push(d, "[%.*s]", (int)s.len, s.ptr);
    if (!read_num(t, k, &n)) {
        if (n.tag == N_INT) snprintf(text, sizeof text, "%lld", (long long)n.i);
        else snprintf(text, sizeof text, "%llu", (unsigned long long)n.u);
        return diff_push(d, "[%.*s]", (int)strlen(text), text);
    }
    return diff_push(d, "[%.*s]", 1, "?");
}

static void diff_at(differ *d, const fx_reflect_type *t, const void *a, const void *b, int depth) {
    if (d->stop || eql_at(t, a, b, depth)) return;
    if (depth > WALK_DEPTH) return diff_report(d, t, a, b);
    switch (t->kind) {
    case FX_REFLECT_RECORD:
        for (size_t i = 0; i < t->field_count && !d->stop; i++) {
            const fx_reflect_field *f = &t->fields[i];
            size_t old = diff_push(d, d->len ? ".%.*s" : "%.*s", (int)f->name.len, f->name.ptr);
            scratch ta, tb;
            const void *pa = (const char *)a + f->offset, *pb = (const char *)b + f->offset;
            if (!(f->get || f->bit_size) || load_pair(f, a, b, &ta, &tb, &pa, &pb)) diff_at(d, f->type, pa, pb, depth);
            diff_pop(d, old);
        }
        return;
    case FX_REFLECT_ARRAY:
        for (size_t i = 0; i < t->count && !d->stop; i++) {
            size_t old = diff_index(d, i), size = t->child->size;
            diff_at(d, t->child, (const char *)a + i * size, (const char *)b + i * size, depth + 1);
            diff_pop(d, old);
        }
        return;
    case FX_REFLECT_LIST: {
        void *x, *y;
        size_t n, m, size = t->child->size;
        t->ops.list.view(a, &x, &n);
        t->ops.list.view(b, &y, &m);
        if (n != m) return diff_report(d, t, a, b);
        for (size_t i = 0; i < n && !d->stop; i++) {
            size_t old = diff_index(d, i);
            diff_at(d, t->child, (char *)x + i * size, (char *)y + i * size, depth + 1);
            diff_pop(d, old);
        }
        return;
    }
    case FX_REFLECT_VARIANT: {
        int32_t i = variant_active(t, a);
        const void *pa, *pb;
        if (i < 0 || i != variant_active(t, b) || !(pa = variant_payload(t, a, (uint32_t)i)) || !(pb = variant_payload(t, b, (uint32_t)i)))
            return diff_report(d, t, a, b);
        size_t old = diff_push(d, d->len ? ".%.*s" : "%.*s", (int)t->fields[i].name.len, t->fields[i].name.ptr);
        diff_at(d, t->fields[i].type, pa, pb, depth + 1);
        return diff_pop(d, old);
    }
    case FX_REFLECT_OPTIONAL:
    case FX_REFLECT_POINTER: {
        const void *pa = t->kind == FX_REFLECT_POINTER ? *(void *const *)a : optional_payload(t, a);
        const void *pb = t->kind == FX_REFLECT_POINTER ? *(void *const *)b : optional_payload(t, b);
        if (!pa || !pb) return diff_report(d, t, a, b);
        return diff_at(d, t->child, pa, pb, depth + 1);
    }
    case FX_REFLECT_MAP: {
        size_t at = 0;
        const void *k;
        void *va, *vb;
        while (!d->stop && t->ops.map.next(a, &at, &k, &va)) {
            size_t old = diff_key(d, t->key, k);
            if ((vb = t->ops.map.find(b, k))) diff_at(d, t->child, va, vb, depth + 1);
            else diff_report(d, t->child, va, NULL);
            diff_pop(d, old);
        }
        for (at = 0; !d->stop && t->ops.map.next(b, &at, &k, &vb);) {
            if (t->ops.map.find(a, k)) continue;
            size_t old = diff_key(d, t->key, k);
            diff_report(d, t->child, NULL, vb);
            diff_pop(d, old);
        }
        return;
    }
    default: return diff_report(d, t, a, b);
    }
}

size_t fx_reflect_value_diff(const fx_reflect_value *a, const fx_reflect_value *b, fx_reflect_diff_fn fn, void *context) {
    differ d = {fn, context, 0, 0, false, {0}};
    scratch ta, tb;
    const void *pa, *pb;
    if (load(a, &ta, &pa) || load(b, &tb, &pb)) return 0;
    if (!fx_reflect_type_same(a->type, b->type)) {
        diff_report(&d, a->type, pa, NULL);
        return d.found;
    }
    diff_at(&d, a->type, pa, pb, 0);
    return d.found;
}

/* ------------------------------------------------------------------ visit */

static void visit_at(const fx_reflect_visitor *vis, const fx_reflect_value *v, int depth) {
    const fx_reflect_type *t = v->type;
    void *ctx = vis->context;
    fx_reflect_value c = *v, child;
    scratch tmp;
    bool composite = t->kind == FX_REFLECT_RECORD || t->kind == FX_REFLECT_ARRAY || t->kind == FX_REFLECT_LIST || t->kind == FX_REFLECT_MAP ||
                     t->kind == FX_REFLECT_VARIANT || t->kind == FX_REFLECT_OPTIONAL || t->kind == FX_REFLECT_POINTER;
    if (v->via && composite) {
        const void *at;
        if (load(v, &tmp, &at)) return;
        c = (fx_reflect_value){t, (void *)at, NULL, FX_REFLECT_CONST};
    } else if (v->via || !composite || depth > WALK_DEPTH) {
        if (vis->leaf) vis->leaf(ctx, v);
        return;
    }
    if (t->kind == FX_REFLECT_OPTIONAL || t->kind == FX_REFLECT_POINTER) {
        void *q = t->kind == FX_REFLECT_POINTER ? *(void **)c.ptr : optional_payload(t, c.ptr);
        if (!q) {
            if (vis->leaf) vis->leaf(ctx, &c);
            return;
        }
        child = (fx_reflect_value){t->child, q, NULL, c.flags};
        return visit_at(vis, &child, depth + 1);
    }
    if (vis->enter && !vis->enter(ctx, &c)) return;
    switch (t->kind) {
    case FX_REFLECT_RECORD:
        for (size_t i = 0; i < t->field_count; i++) {
            if (vis->field) vis->field(ctx, &t->fields[i]);
            field_value(&c, &t->fields[i], &child);
            visit_at(vis, &child, depth + 1);
        }
        break;
    case FX_REFLECT_VARIANT: {
        int32_t i = variant_active(t, c.ptr);
        void *q = i < 0 ? NULL : variant_payload(t, c.ptr, (uint32_t)i);
        if (!q) break;
        if (vis->field) vis->field(ctx, &t->fields[i]);
        child = (fx_reflect_value){t->fields[i].type, q, NULL, c.flags};
        visit_at(vis, &child, depth + 1);
        break;
    }
    case FX_REFLECT_ARRAY:
    case FX_REFLECT_LIST: {
        void *items = c.ptr;
        size_t n = t->count;
        if (t->kind == FX_REFLECT_LIST) t->ops.list.view(c.ptr, &items, &n);
        for (size_t i = 0; i < n; i++) {
            child = (fx_reflect_value){t->child, (char *)items + i * t->child->size, NULL, c.flags};
            visit_at(vis, &child, depth + 1);
        }
        break;
    }
    default: {
        size_t at = 0;
        const void *k;
        void *item;
        while (t->ops.map.next(c.ptr, &at, &k, &item)) {
            fx_reflect_value key = {t->key, (void *)k, NULL, FX_REFLECT_CONST};
            if (vis->key) vis->key(ctx, &key);
            child = (fx_reflect_value){t->child, item, NULL, c.flags};
            visit_at(vis, &child, depth + 1);
        }
    }
    }
    if (vis->leave) vis->leave(ctx, &c);
}

void fx_reflect_value_visit(const fx_reflect_value *v, const fx_reflect_visitor *visitor) { visit_at(visitor, v, 0); }

/* ------------------------------------------------------------------ convert */

/* A scalar's text: a member's name, a number, true or false. */
static fx_reflect_status scalar_text(const fx_reflect_type *t, const void *p, char *buffer, fx_reflect_str *out) {
    num n;
    fx_reflect_status s = read_num(t, p, &n);
    if (s) return s;
    const fx_reflect_member *m = t->kind == FX_REFLECT_ENUM ? member_of(t, n.i) : NULL;
    size_t len;
    if (m) {
        *out = m->name;
        return FX_REFLECT_OK;
    }
    if (n.tag == N_BOOL) len = (size_t)snprintf(buffer, 32, "%s", n.u ? "true" : "false");
    else if (n.tag == N_INT) len = (size_t)snprintf(buffer, 32, "%lld", (long long)n.i);
    else if (n.tag == N_UINT) len = (size_t)snprintf(buffer, 32, "%llu", (unsigned long long)n.u);
    else if (n.f - n.f != 0) len = (size_t)snprintf(buffer, 32, "%s", n.f != n.f ? "nan" : n.f < 0 ? "-inf" : "inf");
    else len = t->bits == 32 ? fx_json_format_f32((float)n.f, buffer) : fx_json_format_f64(n.f, buffer);
    *out = (fx_reflect_str){buffer, len};
    return FX_REFLECT_OK;
}

static fx_reflect_status convert_value(const fx_reflect_value *to, const fx_reflect_value *from, fx_reflect_arena *arena, int depth) {
    const fx_reflect_type *a = to->type, *b = from->type;
    scratch ft;
    const void *fp;
    fx_reflect_status s;
    if (to->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    if (depth > WALK_DEPTH) return FX_REFLECT_UNSUPPORTED;
    /* A number into a number, as a call's arguments mostly are. */
    if (FX_LIKELY(!from->via && from->ptr && (b->kind == FX_REFLECT_INT || b->kind == FX_REFLECT_FLOAT) &&
                  (a->kind == FX_REFLECT_INT || a->kind == FX_REFLECT_FLOAT))) {
        num n;
        read_num(b, from->ptr, &n);
        return set_num(to, &n);
    }
    if ((s = load(from, &ft, &fp))) return s;
    if (fx_reflect_type_same(a, b)) return store(to, fp);
    fx_reflect_value f = {b, (void *)fp, NULL, FX_REFLECT_CONST};
    /* What a pointer or an optional holds, or nothing. */
    const void *inner = b->kind == FX_REFLECT_POINTER ? *(void *const *)fp : b->kind == FX_REFLECT_OPTIONAL ? optional_payload(b, fp) : fp;
    const fx_reflect_type *inner_type = inner == fp ? b : b->child;
    if (inner != fp && a->kind != FX_REFLECT_POINTER && a->kind != FX_REFLECT_OPTIONAL) {
        if (!inner) return FX_REFLECT_NULL;
        f = (fx_reflect_value){inner_type, (void *)inner, NULL, FX_REFLECT_CONST};
        return convert_value(to, &f, arena, depth + 1);
    }
    if (is_scalar(a->kind) || a->kind == FX_REFLECT_TYPE) {
        fx_reflect_str text;
        char buffer[32];
        num n;
        if (b->kind == FX_REFLECT_STRING) b->ops.string.view(fp, &text.ptr, &text.len);
        else if (b->kind == FX_REFLECT_TYPE && *(void *const *)fp) text = (*(const fx_reflect_type *const *)fp)->name;
        else if (a->kind == FX_REFLECT_ENUM && b->kind == FX_REFLECT_ENUM && (s = scalar_text(b, fp, buffer, &text))) return s;
        else if (b->kind != FX_REFLECT_ENUM || a->kind != FX_REFLECT_ENUM) {
            if (a->kind == FX_REFLECT_TYPE || read_num(b, fp, &n)) return FX_REFLECT_TYPE_MISMATCH;
            return set_num(to, &n);
        }
        return fx_reflect_value_set_string(to, text.ptr, text.len, arena);
    }
    if (to->via) return FX_REFLECT_UNSUPPORTED;
    switch (a->kind) {
    case FX_REFLECT_STRING: {
        char buffer[32];
        fx_reflect_str text;
        if (b->kind == FX_REFLECT_STRING) b->ops.string.view(fp, &text.ptr, &text.len);
        else if (b->kind == FX_REFLECT_TYPE && *(void *const *)fp) text = (*(const fx_reflect_type *const *)fp)->name;
        else if (!is_scalar(b->kind) || (s = scalar_text(b, fp, buffer, &text))) return s ? s : FX_REFLECT_TYPE_MISMATCH;
        if (text.ptr == buffer && !arena) return FX_REFLECT_INVALID_ARGUMENT;
        return a->ops.string.assign(to->ptr, text.ptr, text.len, arena);
    }
    case FX_REFLECT_RECORD:
        if (b->kind != FX_REFLECT_RECORD) return FX_REFLECT_TYPE_MISMATCH;
        for (size_t i = 0; i < a->field_count; i++) {
            size_t j = names_find(&b->field_names, b->fields, sizeof *b->fields, a->fields[i].name.ptr, a->fields[i].name.len);
            fx_reflect_value tv, fv;
            if (j == SIZE_MAX) continue;
            field_value(to, &a->fields[i], &tv);
            field_value(&f, &b->fields[j], &fv);
            if (tv.flags & FX_REFLECT_CONST) continue;
            if ((s = convert_value(&tv, &fv, arena, depth + 1))) return s;
        }
        return FX_REFLECT_OK;
    case FX_REFLECT_ARRAY:
    case FX_REFLECT_LIST: {
        void *from_items = (void *)fp, *items = to->ptr;
        size_t n = b->count, count = a->count;
        if (b->kind == FX_REFLECT_LIST) b->ops.list.view(fp, &from_items, &n);
        else if (b->kind != FX_REFLECT_ARRAY) return FX_REFLECT_TYPE_MISMATCH;
        if (a->kind == FX_REFLECT_LIST) {
            if ((s = resize_list(a, to->ptr, n, arena))) return s;
            a->ops.list.view(to->ptr, &items, &count);
        }
        for (size_t i = 0; i < n && i < count; i++) {
            fx_reflect_value tv = {a->child, (char *)items + i * a->child->size, NULL, 0};
            fx_reflect_value fv = {b->child, (char *)from_items + i * b->child->size, NULL, FX_REFLECT_CONST};
            if ((s = convert_value(&tv, &fv, arena, depth + 1))) return s;
        }
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_OPTIONAL:
    case FX_REFLECT_POINTER: {
        if (!inner) return fx_reflect_value_set_null(to);
        void *target;
        if (a->kind == FX_REFLECT_OPTIONAL) {
            target = optional_init(a, to->ptr);
        } else if (!(target = *(void **)to->ptr)) {
            if (!arena) return FX_REFLECT_INVALID_ARGUMENT;
            if (!(target = fx_reflect_arena_alloc(arena, a->child->size ? a->child->size : 1, a->child->alignment))) return FX_REFLECT_OUT_OF_MEMORY;
            memcpy(target, a->child->default_value, a->child->size);
            *(void **)to->ptr = target;
        }
        if (!target) return FX_REFLECT_OUT_OF_MEMORY;
        fx_reflect_value tv = {a->child, target, NULL, 0}, fv = {inner_type, (void *)inner, NULL, FX_REFLECT_CONST};
        return convert_value(&tv, &fv, arena, depth + 1);
    }
    case FX_REFLECT_VARIANT: {
        int32_t i = b->kind == FX_REFLECT_VARIANT ? variant_active(b, fp) : -1;
        if (i < 0) return b->kind == FX_REFLECT_VARIANT ? FX_REFLECT_UNSUPPORTED : FX_REFLECT_TYPE_MISMATCH;
        size_t j = names_find(&a->field_names, a->fields, sizeof *a->fields, b->fields[i].name.ptr, b->fields[i].name.len);
        if (j == SIZE_MAX) return FX_REFLECT_NO_SUCH_FIELD;
        void *payload = variant_activate(a, to->ptr, j), *source = variant_payload(b, fp, (uint32_t)i);
        if (!payload || !source) return FX_REFLECT_NULL;
        fx_reflect_value tv = {a->fields[j].type, payload, NULL, 0}, fv = {b->fields[i].type, source, NULL, FX_REFLECT_CONST};
        return convert_value(&tv, &fv, arena, depth + 1);
    }
    case FX_REFLECT_MAP: {
        if (b->kind != FX_REFLECT_MAP) return FX_REFLECT_TYPE_MISMATCH;
        size_t at = 0;
        const void *k;
        void *v;
        while (b->ops.map.next(fp, &at, &k, &v)) {
            fx_reflect_value key = {b->key, (void *)k, NULL, FX_REFLECT_CONST}, slot, fv = {b->child, v, NULL, FX_REFLECT_CONST};
            if ((s = fx_reflect_value_insert(to, &key, arena, &slot)) || (s = convert_value(&slot, &fv, arena, depth + 1))) return s;
        }
        return FX_REFLECT_OK;
    }
    default: return FX_REFLECT_TYPE_MISMATCH;
    }
}

fx_reflect_status fx_reflect_value_convert(const fx_reflect_value *to, const fx_reflect_value *from, fx_reflect_arena *arena) {
    return convert_value(to, from, arena, 0);
}

/* ------------------------------------------------------------------ drop */

static void drop_at(const fx_reflect_type *t, void *p) {
    if (!(t->traits & T_DROPS)) return;
    for (const fx_reflect_type *b = t; b; b = b->base)
        if (b->drop) b->drop(b->drop_context, p);
    switch (t->kind) {
    case FX_REFLECT_RECORD:
        for (size_t i = 0; i < t->field_count; i++)
            if (!t->fields[i].get && !t->fields[i].bit_size) drop_at(t->fields[i].type, (char *)p + t->fields[i].offset);
        break;
    case FX_REFLECT_ARRAY:
        for (size_t i = 0; i < t->count; i++) drop_at(t->child, (char *)p + i * t->child->size);
        break;
    case FX_REFLECT_OPTIONAL: {
        void *q = optional_payload(t, p);
        if (q) drop_at(t->child, q);
        break;
    }
    case FX_REFLECT_VARIANT: {
        int32_t i = variant_active(t, p);
        void *q = i < 0 ? NULL : variant_payload(t, p, (uint32_t)i);
        if (q) drop_at(t->fields[i].type, q);
        break;
    }
    default: break;
    }
}

/* ------------------------------------------------------------------ describe */

typedef struct text_out {
    char *buffer;
    size_t capacity, len;
} text_out;

static void put_text(text_out *o, const char *s, size_t n) {
    if (o->len < o->capacity) memcpy(o->buffer + o->len, s, n < o->capacity - o->len ? n : o->capacity - o->len);
    o->len += n;
}

static void put_str(text_out *o, fx_reflect_str s) { put_text(o, s.ptr, s.len); }
static void put_c(text_out *o, const char *s) { put_text(o, s, strlen(s)); }

static void put_number(text_out *o, const char *format, unsigned long long x) {
    char digits[32];
    put_text(o, digits, (size_t)snprintf(digits, sizeof digits, format, x));
}

/* A record of nothing but bit fields, one after another from bit 0: a packed
 * struct, its integer as many bits as they are; 0 for any other. */
static uint64_t packed_bits(const fx_reflect_type *t) {
    uint64_t at = 0;
    for (size_t i = 0; i < t->field_count; i++) {
        const fx_reflect_field *f = &t->fields[i];
        if (f->get) continue;
        if (!f->bit_size || f->offset * 8u + f->bit_offset != at) return 0;
        at += f->bit_size;
    }
    return at;
}

static void describe_at(text_out *o, const fx_reflect_type *t, const fx_reflect_type **open, size_t depth) {
    for (size_t i = 0; i < depth; i++)
        if (open[i] == t) return put_str(o, t->name);
    if (depth == 64) return put_str(o, t->name);
    open[depth++] = t;
    switch (t->kind) {
    case FX_REFLECT_VOID: return put_c(o, "void");
    case FX_REFLECT_BOOL: return put_c(o, "bool");
    case FX_REFLECT_TYPE: return put_c(o, "type");
    case FX_REFLECT_INT: return put_number(o, t->is_signed ? "i%llu" : "u%llu", t->bits);
    case FX_REFLECT_FLOAT: return put_number(o, "f%llu", t->bits);
    case FX_REFLECT_STRING: return put_c(o, "[]u8");
    case FX_REFLECT_OPAQUE: return put_str(o, t->name);
    case FX_REFLECT_POINTER: put_c(o, "*"); return put_str(o, t->child->name);
    case FX_REFLECT_OPTIONAL: put_c(o, "?"); return describe_at(o, t->child, open, depth);
    case FX_REFLECT_LIST: put_c(o, "[]"); return describe_at(o, t->child, open, depth);
    case FX_REFLECT_ARRAY: put_number(o, "[%llu]", t->count); return describe_at(o, t->child, open, depth);
    case FX_REFLECT_MAP:
        put_c(o, "map(");
        describe_at(o, t->key, open, depth);
        put_c(o, ",");
        describe_at(o, t->child, open, depth);
        return put_c(o, ")");
    case FX_REFLECT_ENUM:
        put_c(o, "enum(");
        describe_at(o, t->child, open, depth);
        put_c(o, "){");
        for (size_t i = 0; i < t->member_count; i++) {
            if (i) put_c(o, ",");
            put_str(o, t->members[i].name);
        }
        if (t->traits & T_OPEN) put_c(o, t->member_count ? ",_" : "_");
        return put_c(o, "}");
    case FX_REFLECT_FUNCTION:
        put_c(o, "fn(");
        for (size_t i = 0; i < t->param_count; i++) {
            if (i) put_c(o, ",");
            describe_at(o, t->params[i].type, open, depth);
        }
        put_c(o, ")");
        return describe_at(o, t->result ? t->result : &void_type, open, depth);
    default: break;
    }
    bool record = t->kind == FX_REFLECT_RECORD;
    uint64_t packed = record ? packed_bits(t) : 0;
    if (packed) put_number(o, "packed(u%llu){", packed);
    else put_c(o, record ? "struct{" : t->key || (t->traits & T_OPS) ? "union{" : "untagged union{");
    size_t written = 0;
    for (size_t i = 0; i < t->field_count; i++) {
        const fx_reflect_field *f = &t->fields[i];
        if (f->get) continue;
        if (written++) put_c(o, ",");
        put_str(o, f->name);
        put_c(o, ":");
        if (f->bit_size && f->type->kind == FX_REFLECT_INT) put_number(o, f->type->is_signed ? "i%llu" : "u%llu", f->bit_size);
        else describe_at(o, f->type, open, depth);
    }
    put_c(o, "}");
}

size_t fx_reflect_type_describe(const fx_reflect_type *t, char *buffer, size_t capacity) {
    const fx_reflect_type *open[64];
    text_out o = {buffer, capacity, 0};
    describe_at(&o, t, open, 0);
    if (capacity) buffer[o.len < capacity ? o.len : capacity - 1] = 0;
    return o.len;
}

uint64_t fx_reflect_type_fingerprint(const fx_reflect_type *t) {
    char small[1024], *text = small;
    size_t len = fx_reflect_type_describe(t, small, sizeof small);
    if (len >= sizeof small) {
        if (!(text = malloc(len + 1))) return 0;
        fx_reflect_type_describe(t, text, len + 1);
    }
    uint64_t id = fx_hash_xx64(text, len, 0);
    if (text != small) free(text);
    return id;
}
