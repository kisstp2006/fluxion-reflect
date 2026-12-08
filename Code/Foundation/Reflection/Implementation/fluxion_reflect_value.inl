/* SPDX-License-Identifier: BSL-1.0 */
/* Values: scalars read and written, and the way into what a value holds. */

/* ------------------------------------------------------------------ numbers */

static uint64_t load_uint(const void *p, size_t size) {
    switch (size) {
    case 1: return *(const uint8_t *)p;
    case 2: { uint16_t x; memcpy(&x, p, 2); return x; }
    case 4: { uint32_t x; memcpy(&x, p, 4); return x; }
    case 8: { uint64_t x; memcpy(&x, p, 8); return x; }
    default: return 0;
    }
}

static void store_uint(void *p, size_t size, uint64_t v) {
    switch (size) {
    case 1: *(uint8_t *)p = (uint8_t)v; break;
    case 2: { uint16_t x = (uint16_t)v; memcpy(p, &x, 2); break; }
    case 4: { uint32_t x = (uint32_t)v; memcpy(p, &x, 4); break; }
    case 8: memcpy(p, &v, 8); break;
    default: break;
    }
}

/* Bit fields: bits of the little-endian word at p. */
static uint64_t load_bits(const void *at, uint16_t bit_offset, uint16_t bit_size) {
    const unsigned char *p = at;
    uint64_t w = 0;
    for (unsigned i = 0; i < (bit_offset + bit_size + 7u) / 8u; i++) w |= (uint64_t)p[i] << (8 * i);
    w >>= bit_offset;
    return bit_size >= 64 ? w : w & ((UINT64_C(1) << bit_size) - 1);
}

static void store_bits(void *at, uint16_t bit_offset, uint16_t bit_size, uint64_t value) {
    unsigned char *p = at;
    unsigned n = (bit_offset + bit_size + 7u) / 8u;
    uint64_t w = 0, mask = (bit_size >= 64 ? ~UINT64_C(0) : (UINT64_C(1) << bit_size) - 1) << bit_offset;
    for (unsigned i = 0; i < n; i++) w |= (uint64_t)p[i] << (8 * i);
    w = (w & ~mask) | ((value << bit_offset) & mask);
    for (unsigned i = 0; i < n; i++) p[i] = (unsigned char)(w >> (8 * i));
}

static double half_to_double(uint16_t h) {
    int e = (h >> 10) & 31, m = h & 1023;
    double v = e == 0 ? m * (1.0 / 16777216.0) : e == 31 ? (m ? 0.0 / 0.0 : 1.0 / 0.0) : (1024 + m) * (double)(1u << e) / (1u << 25);
    return (h & 0x8000) ? -v : v;
}

static uint16_t double_to_half(double d) {
    float f = (float)d;
    uint32_t x;
    memcpy(&x, &f, 4);
    uint16_t sign = (uint16_t)((x >> 16) & 0x8000);
    int e = (int)((x >> 23) & 255) - 127 + 15;
    uint32_t m = x & 0x7FFFFF;
    if (((x >> 23) & 255) == 255) return (uint16_t)(sign | 0x7C00 | (m ? 0x200 : 0));
    if (e >= 31) return (uint16_t)(sign | 0x7C00);
    if (e <= 0) {
        if (e < -10) return sign;
        m |= 0x800000;
        uint32_t shift = (uint32_t)(14 - e), half = m >> shift, rest = m & ((1u << shift) - 1), mid = 1u << (shift - 1);
        if (rest > mid || (rest == mid && (half & 1))) half++;
        return (uint16_t)(sign | half);
    }
    uint32_t half = ((uint32_t)e << 10) | (m >> 13), rest = m & 0x1FFF;
    if (rest > 0x1000 || (rest == 0x1000 && (half & 1))) half++;
    return (uint16_t)(sign | half);
}

/* A number as read: which of the four it is. */
enum { N_INT, N_UINT, N_FLOAT, N_BOOL };
typedef struct num {
    int tag;
    union {
        int64_t i;
        uint64_t u;
        double f;
    };
} num;

static fx_reflect_status read_num(const fx_reflect_type *t, const void *p, num *out) {
    switch (t->kind) {
    case FX_REFLECT_BOOL:
        out->tag = N_BOOL, out->u = *(const uint8_t *)p != 0;
        return FX_REFLECT_OK;
    case FX_REFLECT_ENUM:
    case FX_REFLECT_INT: {
        uint64_t u = load_uint(p, t->size);
        if (t->bits < 64) {
            if (t->is_signed) u = (uint64_t)((int64_t)(u << (64 - t->bits)) >> (64 - t->bits));
            else u &= (UINT64_C(1) << t->bits) - 1;
        }
        out->tag = t->is_signed ? N_INT : N_UINT, out->u = u;
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_FLOAT:
        out->tag = N_FLOAT;
        if (t->bits == 32) { float f; memcpy(&f, p, 4); out->f = f; }
        else if (t->bits == 64) memcpy(&out->f, p, 8);
        else { uint16_t h; memcpy(&h, p, 2); out->f = half_to_double(h); }
        return FX_REFLECT_OK;
    default: return FX_REFLECT_TYPE_MISMATCH;
    }
}

/* 2^63 and 2^64 as doubles. */
#define TWO63 9223372036854775808.0
#define TWO64 18446744073709551616.0

static fx_reflect_status num_i64(const num *n, int64_t *out) {
    switch (n->tag) {
    case N_INT: *out = n->i; return FX_REFLECT_OK;
    case N_BOOL: *out = (int64_t)n->u; return FX_REFLECT_OK;
    case N_UINT:
        if (n->u > INT64_MAX) return FX_REFLECT_OUT_OF_RANGE;
        *out = (int64_t)n->u;
        return FX_REFLECT_OK;
    default:
        if (!(n->f >= -TWO63 && n->f < TWO63) || (double)(int64_t)n->f != n->f) return FX_REFLECT_OUT_OF_RANGE;
        *out = (int64_t)n->f;
        return FX_REFLECT_OK;
    }
}

static fx_reflect_status num_u64(const num *n, uint64_t *out) {
    switch (n->tag) {
    case N_UINT: case N_BOOL: *out = n->u; return FX_REFLECT_OK;
    case N_INT:
        if (n->i < 0) return FX_REFLECT_OUT_OF_RANGE;
        *out = (uint64_t)n->i;
        return FX_REFLECT_OK;
    default:
        if (!(n->f >= 0 && n->f < TWO64) || (double)(uint64_t)n->f != n->f) return FX_REFLECT_OUT_OF_RANGE;
        *out = (uint64_t)n->f;
        return FX_REFLECT_OK;
    }
}

static fx_reflect_status num_f64(const num *n, double *out) {
    switch (n->tag) {
    case N_FLOAT: *out = n->f; return FX_REFLECT_OK;
    case N_INT: {
        double d = (double)n->i;
        if (d >= TWO63 || (int64_t)d != n->i) return FX_REFLECT_OUT_OF_RANGE;
        *out = d;
        return FX_REFLECT_OK;
    }
    default: {
        double d = (double)n->u;
        if (d >= TWO64 || (uint64_t)d != n->u) return FX_REFLECT_OUT_OF_RANGE;
        *out = d;
        return FX_REFLECT_OK;
    }
    }
}

static bool enum_has(const fx_reflect_type *t, int64_t v) {
    if (t->traits & T_OPEN) return true;
    if (t->traits & T_FLAGS) {
        uint64_t all = 0;
        for (size_t i = 0; i < t->member_count; i++) all |= (uint64_t)t->members[i].value;
        return ((uint64_t)v & ~all) == 0;
    }
    for (size_t i = 0; i < t->member_count; i++)
        if (t->members[i].value == v) return true;
    return false;
}

/* Written as t holds it, refusing what does not fit. */
static fx_reflect_status write_num(const fx_reflect_type *t, void *p, const num *n) {
    fx_reflect_status s;
    switch (t->kind) {
    case FX_REFLECT_BOOL: {
        uint64_t u;
        if ((s = num_u64(n, &u))) return s;
        if (u > 1) return FX_REFLECT_OUT_OF_RANGE;
        *(uint8_t *)p = (uint8_t)u;
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_ENUM:
    case FX_REFLECT_INT: {
        uint64_t u;
        if (t->is_signed) {
            int64_t i;
            if ((s = num_i64(n, &i))) return s;
            if (t->bits < 64 && (i < -(INT64_C(1) << (t->bits - 1)) || i >= (INT64_C(1) << (t->bits - 1)))) return FX_REFLECT_OUT_OF_RANGE;
            u = (uint64_t)i;
        } else {
            if ((s = num_u64(n, &u))) return s;
            if (t->bits < 64 && u >> t->bits) return FX_REFLECT_OUT_OF_RANGE;
        }
        if (t->kind == FX_REFLECT_ENUM && !enum_has(t, (int64_t)u)) return FX_REFLECT_OUT_OF_RANGE;
        store_uint(p, t->size, u);
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_FLOAT: {
        double d = n->tag == N_FLOAT ? n->f : n->tag == N_INT ? (double)n->i : (double)n->u;
        if (t->bits == 64) {
            memcpy(p, &d, 8);
        } else if (t->bits == 32) {
            float f = (float)d;
            if (d == d && (f - f) != 0 && (d - d) == 0) return FX_REFLECT_OUT_OF_RANGE;
            memcpy(p, &f, 4);
        } else {
            uint16_t h = double_to_half(d);
            if ((h & 0x7C00) == 0x7C00 && !(h & 0x3FF) && (d - d) == 0) return FX_REFLECT_OUT_OF_RANGE;
            memcpy(p, &h, 2);
        }
        return FX_REFLECT_OK;
    }
    default: return FX_REFLECT_TYPE_MISMATCH;
    }
}

/* ------------------------------------------------------------------ through properties and bit fields */

/* Where a value's bytes are: at ptr, or read into tmp from its owner. */
static fx_reflect_status load(const fx_reflect_value *v, scratch *tmp, const void **at) {
    const fx_reflect_field *f = v->via;
    if (FX_LIKELY(!f)) {
        if (!v->ptr) return FX_REFLECT_NULL;
        *at = v->ptr;
        return FX_REFLECT_OK;
    }
    if (v->type->size > TMP) return FX_REFLECT_UNSUPPORTED;
    if (f->get) {
        f->get(f->context, v->ptr, tmp->bytes);
    } else {
        uint64_t w = load_bits((const char *)v->ptr + f->offset, f->bit_offset, f->bit_size);
        if (v->type->is_signed && f->bit_size < 64) w = (uint64_t)((int64_t)(w << (64 - f->bit_size)) >> (64 - f->bit_size));
        store_uint(tmp->bytes, v->type->size, w);
    }
    *at = tmp->bytes;
    return FX_REFLECT_OK;
}

/* Bytes of the value's type written back through its owner. */
static fx_reflect_status store(const fx_reflect_value *v, const void *bytes) {
    const fx_reflect_field *f = v->via;
    if (v->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    if (!f) {
        memcpy(v->ptr, bytes, v->type->size);
    } else if (f->get) {
        if (!f->set) return FX_REFLECT_READ_ONLY;
        f->set(f->context, v->ptr, bytes);
    } else {
        uint64_t w = load_uint(bytes, v->type->size);
        if (f->bit_size < 64) {
            int64_t lo = v->type->is_signed ? -(INT64_C(1) << (f->bit_size - 1)) : 0;
            int64_t hi = v->type->is_signed ? (INT64_C(1) << (f->bit_size - 1)) - 1 : (int64_t)((UINT64_C(1) << f->bit_size) - 1);
            int64_t x = v->type->is_signed ? (int64_t)(w << (64 - v->type->size * 8)) >> (64 - v->type->size * 8) : (int64_t)w;
            if (x < lo || x > hi) return FX_REFLECT_OUT_OF_RANGE;
        }
        store_bits((char *)v->ptr + f->offset, f->bit_offset, f->bit_size, w);
    }
    return FX_REFLECT_OK;
}

static bool is_scalar(fx_reflect_kind k) { return k == FX_REFLECT_BOOL || k == FX_REFLECT_INT || k == FX_REFLECT_FLOAT || k == FX_REFLECT_ENUM; }

static fx_reflect_status get_num(const fx_reflect_value *v, num *out) {
    if (!is_scalar(v->type->kind)) return FX_REFLECT_TYPE_MISMATCH;
    if (FX_LIKELY(!v->via && v->ptr)) return read_num(v->type, v->ptr, out);
    scratch tmp;
    const void *at;
    fx_reflect_status s = load(v, &tmp, &at);
    return s ? s : read_num(v->type, at, out);
}

static fx_reflect_status set_num(const fx_reflect_value *v, const num *n) {
    if (v->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    if (FX_LIKELY(!v->via)) return v->ptr ? write_num(v->type, v->ptr, n) : FX_REFLECT_NULL;
    scratch tmp;
    const void *at;
    fx_reflect_status s = load(v, &tmp, &at);
    if (!s) s = write_num(v->type, tmp.bytes, n);
    return s ? s : store(v, tmp.bytes);
}

fx_reflect_status fx_reflect_value_get_i64(const fx_reflect_value *v, int64_t *out) {
    num n;
    fx_reflect_status s = get_num(v, &n);
    return s ? s : num_i64(&n, out);
}

fx_reflect_status fx_reflect_value_get_u64(const fx_reflect_value *v, uint64_t *out) {
    num n;
    fx_reflect_status s = get_num(v, &n);
    return s ? s : num_u64(&n, out);
}

static FX_NOINLINE fx_reflect_status get_f64_slow(const fx_reflect_value *v, double *out) {
    num n;
    fx_reflect_status s = get_num(v, &n);
    return s ? s : num_f64(&n, out);
}

fx_reflect_status fx_reflect_value_get_f64(const fx_reflect_value *v, double *out) {
    const fx_reflect_type *t = v->type;
    if (FX_LIKELY(!v->via && v->ptr)) {
        const void *p = v->ptr;
        switch (t->kind) {
        case FX_REFLECT_FLOAT:
            if (t->bits == 32) {
                float f;
                memcpy(&f, p, 4);
                return *out = f, FX_REFLECT_OK;
            }
            if (t->bits == 64) return memcpy(out, p, 8), FX_REFLECT_OK;
            break;
        case FX_REFLECT_INT:
        case FX_REFLECT_ENUM:
            if (t->size <= 4 && t->bits == t->size * 8) {
                uint64_t u = load_uint(p, t->size);
                return *out = t->is_signed ? (double)((int64_t)(u << (64 - t->bits)) >> (64 - t->bits)) : (double)u, FX_REFLECT_OK;
            }
            break;
        case FX_REFLECT_BOOL: return *out = *(const uint8_t *)p != 0, FX_REFLECT_OK;
        default:
            if (!is_scalar(t->kind)) return FX_REFLECT_TYPE_MISMATCH;
        }
    }
    return get_f64_slow(v, out);
}

fx_reflect_status fx_reflect_value_get_bool(const fx_reflect_value *v, bool *out) {
    num n;
    uint64_t u;
    fx_reflect_status s = get_num(v, &n);
    if (!s) s = num_u64(&n, &u);
    if (!s && u > 1) s = FX_REFLECT_OUT_OF_RANGE;
    if (!s) *out = u != 0;
    return s;
}

fx_reflect_status fx_reflect_value_set_i64(const fx_reflect_value *v, int64_t x) {
    num n = {.tag = N_INT, .i = x};
    return set_num(v, &n);
}

fx_reflect_status fx_reflect_value_set_u64(const fx_reflect_value *v, uint64_t x) {
    num n = {.tag = N_UINT, .u = x};
    return set_num(v, &n);
}

fx_reflect_status fx_reflect_value_set_f64(const fx_reflect_value *v, double x) {
    const fx_reflect_type *t = v->type;
    if (FX_LIKELY(!v->via && v->ptr && !v->flags && t->kind == FX_REFLECT_FLOAT && t->bits == 32)) {
        float f = (float)x;
        if ((f - f) != 0 && (x - x) == 0) return FX_REFLECT_OUT_OF_RANGE;
        memcpy(v->ptr, &f, 4);
        return FX_REFLECT_OK;
    }
    num n = {.tag = N_FLOAT, .f = x};
    return set_num(v, &n);
}

fx_reflect_status fx_reflect_value_set_bool(const fx_reflect_value *v, bool x) {
    num n = {.tag = N_BOOL, .u = x};
    return set_num(v, &n);
}

/* ------------------------------------------------------------------ text */

static const fx_reflect_member *member_of(const fx_reflect_type *t, int64_t value) {
    for (size_t i = 0; i < t->member_count; i++)
        if (t->members[i].value == value) return &t->members[i];
    return NULL;
}

fx_reflect_status fx_reflect_value_get_string(const fx_reflect_value *v, fx_reflect_str *out) {
    scratch tmp;
    const void *at;
    fx_reflect_status s = load(v, &tmp, &at);
    if (s) return s;
    switch (v->type->kind) {
    case FX_REFLECT_STRING:
        if (v->via) return FX_REFLECT_UNSUPPORTED; /* the text would be lent from a copy */
        v->type->ops.string.view(at, &out->ptr, &out->len);
        return FX_REFLECT_OK;
    case FX_REFLECT_ENUM: {
        num n;
        read_num(v->type, at, &n);
        const fx_reflect_member *m = member_of(v->type, n.i);
        if (!m) return FX_REFLECT_OUT_OF_RANGE;
        *out = m->name;
        return FX_REFLECT_OK;
    }
    case FX_REFLECT_TYPE: {
        const fx_reflect_type *t;
        memcpy(&t, at, sizeof t);
        if (!t) return FX_REFLECT_NULL;
        *out = t->name;
        return FX_REFLECT_OK;
    }
    default: return FX_REFLECT_TYPE_MISMATCH;
    }
}

/* An enum's value from "name" or "a|b" for flags, or a number for an open one. */
static fx_reflect_status enum_parse(const fx_reflect_type *t, const char *text, size_t len, num *out) {
    out->tag = t->is_signed ? N_INT : N_UINT;
    out->u = 0;
    if (t->traits & T_FLAGS) {
        for (size_t start = 0, i = 0; i <= len; i++) {
            if (i < len && text[i] != '|') continue;
            const fx_reflect_member *m = fx_reflect_type_member(t, text + start, i - start);
            if (!m && i > start) return FX_REFLECT_NO_SUCH_MEMBER;
            if (m) out->u |= (uint64_t)m->value;
            start = i + 1;
        }
        return FX_REFLECT_OK;
    }
    const fx_reflect_member *m = fx_reflect_type_member(t, text, len);
    if (m) {
        out->i = m->value;
        return FX_REFLECT_OK;
    }
    if ((t->traits & T_OPEN) && fx_json_number_to_i64((const uint8_t *)text, len, &out->i)) return FX_REFLECT_OK;
    return FX_REFLECT_NO_SUCH_MEMBER;
}

/* A scalar's value from text: a number, true or false, a member's name. */
static fx_reflect_status parse_num(const fx_reflect_type *t, const char *text, size_t len, num *out) {
    const uint8_t *u = (const uint8_t *)text;
    switch (t->kind) {
    case FX_REFLECT_ENUM: return enum_parse(t, text, len, out);
    case FX_REFLECT_BOOL:
        if (len == 4 && !memcmp(text, "true", 4)) return out->tag = N_BOOL, out->u = 1, FX_REFLECT_OK;
        if (len == 5 && !memcmp(text, "false", 5)) return out->tag = N_BOOL, out->u = 0, FX_REFLECT_OK;
        return FX_REFLECT_SYNTAX;
    case FX_REFLECT_INT:
        if (fx_json_number_to_i64(u, len, &out->i)) return out->tag = N_INT, FX_REFLECT_OK;
        if (fx_json_number_to_u64(u, len, &out->u)) return out->tag = N_UINT, FX_REFLECT_OK;
        return fx_json_number_to_f64(u, len, &out->f) ? FX_REFLECT_OUT_OF_RANGE : FX_REFLECT_SYNTAX;
    case FX_REFLECT_FLOAT:
        if (t->bits == 32) {
            float f;
            if (!fx_json_number_to_f32(u, len, &f)) return FX_REFLECT_SYNTAX;
            out->tag = N_FLOAT, out->f = f;
            return FX_REFLECT_OK;
        }
        return fx_json_number_to_f64(u, len, &out->f) ? (out->tag = N_FLOAT, FX_REFLECT_OK) : FX_REFLECT_SYNTAX;
    default: return FX_REFLECT_TYPE_MISMATCH;
    }
}

fx_reflect_status fx_reflect_value_set_string(const fx_reflect_value *v, const char *text, size_t len, fx_reflect_arena *arena) {
    const fx_reflect_type *t = v->type;
    if (v->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    if (t->kind == FX_REFLECT_STRING) {
        if (v->via) return FX_REFLECT_UNSUPPORTED;
        return v->ptr ? t->ops.string.assign(v->ptr, text, len, arena) : FX_REFLECT_NULL;
    }
    if (t->kind == FX_REFLECT_TYPE) {
        const fx_reflect_type *found = fx_reflect_registry_find(t->registry, text, len);
        if (!found) return FX_REFLECT_UNKNOWN_TYPE;
        return store(v, &found);
    }
    num n;
    fx_reflect_status s = parse_num(t, text, len, &n);
    return s ? s : set_num(v, &n);
}

/* ------------------------------------------------------------------ the way in */

static void field_value(const fx_reflect_value *owner, const fx_reflect_field *f, fx_reflect_value *out) {
    out->type = f->type;
    out->flags = owner->flags | ((f->flags & FX_REFLECT_READ_ONLY_FIELD) || (f->get && !f->set) ? FX_REFLECT_CONST : 0);
    if (FX_LIKELY(!f->get && !f->bit_size)) {
        out->ptr = (char *)owner->ptr + f->offset;
        out->via = NULL;
    } else {
        out->ptr = owner->ptr;
        out->via = f;
    }
}

static void *optional_payload(const fx_reflect_type *t, const void *p) {
    if (t->traits & T_OPS) return t->ops.optional.payload(p);
    return ((const unsigned char *)p)[t->tag_offset] ? (void *)p : NULL;
}

static int32_t variant_active(const fx_reflect_type *t, const void *p) {
    if (t->traits & T_OPS) return t->ops.variant.active(p);
    if (!t->key) return -1;
    num n;
    read_num(t->key, (const char *)p + t->tag_offset, &n);
    for (size_t i = 0; i < t->field_count; i++)
        if (t->fields[i].tag == n.i) return (int32_t)i;
    return -1;
}

static void *variant_payload(const fx_reflect_type *t, const void *p, uint32_t arm) {
    return (t->traits & T_OPS) ? t->ops.variant.payload(p, arm) : (char *)p + t->payload_offset;
}

/* Into what a pointer or an optional holds, as often as it takes. */
static fx_reflect_status follow(fx_reflect_value *v) {
    for (;;) {
        const fx_reflect_type *t = v->type;
        void *p;
        if (t->kind == FX_REFLECT_POINTER) p = *(void **)v->ptr;
        else if (t->kind == FX_REFLECT_OPTIONAL) p = optional_payload(t, v->ptr);
        else return FX_REFLECT_OK;
        if (v->via) return FX_REFLECT_UNSUPPORTED;
        if (!p) return FX_REFLECT_NULL;
        v->ptr = p;
        v->type = t->child;
    }
}

/* A value whose bytes are where ptr points: none through a property. */
static fx_reflect_status inside(const fx_reflect_value *v, fx_reflect_value *out) {
    if (v->via) return FX_REFLECT_UNSUPPORTED;
    if (!v->ptr) return FX_REFLECT_NULL;
    *out = *v;
    return follow(out);
}

static fx_reflect_status arm_value(const fx_reflect_value *v, size_t i, fx_reflect_value *out) {
    const fx_reflect_type *t = v->type;
    if ((t->key || (t->traits & T_OPS)) && variant_active(t, v->ptr) != (int32_t)i) return FX_REFLECT_INACTIVE_ARM;
    out->type = t->fields[i].type;
    out->ptr = variant_payload(t, v->ptr, (uint32_t)i);
    out->via = NULL;
    out->flags = v->flags;
    return out->ptr ? FX_REFLECT_OK : FX_REFLECT_NULL;
}

static FX_NOINLINE fx_reflect_status field_slow(const fx_reflect_value *v, const char *name, size_t len, fx_reflect_value *out);

fx_reflect_status fx_reflect_value_field(const fx_reflect_value *v, const char *name, size_t len, fx_reflect_value *out) {
    const fx_reflect_type *t = v->type;
    if (FX_LIKELY(t->kind == FX_REFLECT_RECORD && !v->via && v->ptr)) {
        size_t i = names_find(&t->field_names, t->fields, sizeof *t->fields, name, len);
        if (i == SIZE_MAX) return FX_REFLECT_NO_SUCH_FIELD;
        field_value(v, &t->fields[i], out);
        return FX_REFLECT_OK;
    }
    return field_slow(v, name, len, out);
}

static FX_NOINLINE fx_reflect_status field_slow(const fx_reflect_value *v, const char *name, size_t len, fx_reflect_value *out) {
    const fx_reflect_type *t;
    fx_reflect_value c;
    fx_reflect_status s = inside(v, &c);
    if (s) return s;
    t = c.type;
    if (t->kind != FX_REFLECT_RECORD && t->kind != FX_REFLECT_VARIANT) return FX_REFLECT_TYPE_MISMATCH;
    size_t i = names_find(&t->field_names, t->fields, sizeof *t->fields, name, len);
    if (i == SIZE_MAX) return FX_REFLECT_NO_SUCH_FIELD;
    if (t->kind == FX_REFLECT_VARIANT) return arm_value(&c, i, out);
    field_value(&c, &t->fields[i], out);
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_field_at(const fx_reflect_value *v, size_t i, fx_reflect_value *out) {
    fx_reflect_value c;
    fx_reflect_status s = inside(v, &c);
    if (s) return s;
    const fx_reflect_type *t = c.type;
    if (t->kind != FX_REFLECT_RECORD && t->kind != FX_REFLECT_VARIANT) return FX_REFLECT_TYPE_MISMATCH;
    if (i >= t->field_count) return FX_REFLECT_INDEX_OUT_OF_BOUNDS;
    if (t->kind == FX_REFLECT_VARIANT) return arm_value(&c, i, out);
    field_value(&c, &t->fields[i], out);
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_index(const fx_reflect_value *v, size_t i, fx_reflect_value *out) {
    fx_reflect_value c;
    fx_reflect_status s = inside(v, &c);
    if (s) return s;
    const fx_reflect_type *t = c.type;
    void *items;
    size_t count;
    if (t->kind == FX_REFLECT_ARRAY) items = c.ptr, count = t->count;
    else if (t->kind == FX_REFLECT_LIST) t->ops.list.view(c.ptr, &items, &count);
    else return FX_REFLECT_TYPE_MISMATCH;
    if (i >= count) return FX_REFLECT_INDEX_OUT_OF_BOUNDS;
    *out = (fx_reflect_value){t->child, (char *)items + i * t->child->size, NULL, c.flags};
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_len(const fx_reflect_value *v, size_t *out) {
    fx_reflect_value c;
    fx_reflect_status s = inside(v, &c);
    if (s) return s;
    const fx_reflect_type *t = c.type;
    void *items;
    const char *text;
    switch (t->kind) {
    case FX_REFLECT_ARRAY: *out = t->count; return FX_REFLECT_OK;
    case FX_REFLECT_LIST: t->ops.list.view(c.ptr, &items, out); return FX_REFLECT_OK;
    case FX_REFLECT_MAP: *out = t->ops.map.count(c.ptr); return FX_REFLECT_OK;
    case FX_REFLECT_STRING: t->ops.string.view(c.ptr, &text, out); return FX_REFLECT_OK;
    default: return FX_REFLECT_TYPE_MISMATCH;
    }
}

/* A list of the default layout grown or shrunk: a new block from the arena. */
static fx_reflect_status resize_list(const fx_reflect_type *t, void *p, size_t count, fx_reflect_arena *arena) {
    void *items;
    size_t old;
    t->ops.list.view(p, &items, &old);
    if (t->traits & T_OPS) {
        if (!t->ops.list.resize) return FX_REFLECT_UNSUPPORTED;
        fx_reflect_status s = t->ops.list.resize(p, count, arena);
        if (s) return s;
        t->ops.list.view(p, &items, &count);
    } else if (count > old) {
        if (!arena) return FX_REFLECT_INVALID_ARGUMENT;
        size_t size = t->child->size;
        if (size && count > SIZE_MAX / size) return FX_REFLECT_OUT_OF_MEMORY;
        void *grown = fx_reflect_arena_alloc(arena, count * size ? count * size : 1, t->child->alignment);
        if (!grown) return FX_REFLECT_OUT_OF_MEMORY;
        if (old) memcpy(grown, items, old * size);
        ((plain_list *)p)->items = items = grown;
        ((plain_list *)p)->count = count;
    } else {
        ((plain_list *)p)->count = count;
    }
    for (size_t i = old; i < count; i++) memcpy((char *)items + i * t->child->size, t->child->default_value, t->child->size);
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_resize(const fx_reflect_value *v, size_t count, fx_reflect_arena *arena) {
    fx_reflect_value c;
    fx_reflect_status s = inside(v, &c);
    if (s) return s;
    if (c.type->kind != FX_REFLECT_LIST) return FX_REFLECT_TYPE_MISMATCH;
    if (c.flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    return resize_list(c.type, c.ptr, count, arena);
}

static fx_reflect_status convert_value(const fx_reflect_value *to, const fx_reflect_value *from, fx_reflect_arena *arena, int depth);

/* A key as the map holds keys: the bytes of key, or converted into tmp. */
static fx_reflect_status map_key(const fx_reflect_type *map, const fx_reflect_value *key, scratch *tmp, const void **at) {
    if (key->type == map->key && !key->via) {
        *at = key->ptr;
        return key->ptr ? FX_REFLECT_OK : FX_REFLECT_NULL;
    }
    memcpy(tmp->bytes, map->key->default_value, map->key->size);
    fx_reflect_value k = {map->key, tmp->bytes, NULL, 0};
    fx_reflect_status s = convert_value(&k, key, NULL, 0);
    *at = tmp->bytes;
    return s == FX_REFLECT_OK ? s : FX_REFLECT_NO_SUCH_KEY;
}

static fx_reflect_status map_of(const fx_reflect_value *v, fx_reflect_value *c) {
    fx_reflect_status s = inside(v, c);
    return s ? s : c->type->kind == FX_REFLECT_MAP ? FX_REFLECT_OK : FX_REFLECT_TYPE_MISMATCH;
}

fx_reflect_status fx_reflect_value_lookup(const fx_reflect_value *v, const fx_reflect_value *key, fx_reflect_value *out) {
    fx_reflect_value c;
    scratch tmp;
    const void *k;
    fx_reflect_status s = map_of(v, &c);
    if (!s) s = map_key(c.type, key, &tmp, &k);
    if (s) return s;
    void *found = c.type->ops.map.find(c.ptr, k);
    if (!found) return FX_REFLECT_NO_SUCH_KEY;
    *out = (fx_reflect_value){c.type->child, found, NULL, c.flags};
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_insert(const fx_reflect_value *v, const fx_reflect_value *key, fx_reflect_arena *arena, fx_reflect_value *out) {
    fx_reflect_value c;
    scratch tmp;
    const void *k;
    fx_reflect_status s = map_of(v, &c);
    if (!s) s = map_key(c.type, key, &tmp, &k);
    if (s) return s;
    const fx_reflect_type *t = c.type;
    void *found = t->ops.map.find(c.ptr, k);
    if (!found) {
        if (c.flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
        if (!t->ops.map.insert) return FX_REFLECT_UNSUPPORTED;
        if ((s = t->ops.map.insert(c.ptr, k, arena, &found))) return s;
        memcpy(found, t->child->default_value, t->child->size);
    }
    *out = (fx_reflect_value){t->child, found, NULL, c.flags};
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_remove(const fx_reflect_value *v, const fx_reflect_value *key) {
    fx_reflect_value c;
    scratch tmp;
    const void *k;
    fx_reflect_status s = map_of(v, &c);
    if (!s) s = map_key(c.type, key, &tmp, &k);
    if (s) return s;
    if (c.flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    if (!c.type->ops.map.remove) return FX_REFLECT_UNSUPPORTED;
    return c.type->ops.map.remove(c.ptr, k) ? FX_REFLECT_OK : FX_REFLECT_NO_SUCH_KEY;
}

fx_reflect_status fx_reflect_value_next(const fx_reflect_value *v, size_t *at, fx_reflect_value *key, fx_reflect_value *item) {
    fx_reflect_value c;
    fx_reflect_status s = map_of(v, &c);
    if (s) return s;
    const void *k;
    void *value;
    if (!c.type->ops.map.next(c.ptr, at, &k, &value)) return FX_REFLECT_NO_SUCH_KEY;
    *key = (fx_reflect_value){c.type->key, (void *)k, NULL, FX_REFLECT_CONST};
    *item = (fx_reflect_value){c.type->child, value, NULL, c.flags};
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_deref(const fx_reflect_value *v, fx_reflect_value *out) {
    if (v->type->kind != FX_REFLECT_POINTER) return FX_REFLECT_TYPE_MISMATCH;
    if (v->via) return FX_REFLECT_UNSUPPORTED;
    void *p = v->ptr ? *(void **)v->ptr : NULL;
    if (!p) return FX_REFLECT_NULL;
    *out = (fx_reflect_value){v->type->child, p, NULL, v->flags};
    return FX_REFLECT_OK;
}

bool fx_reflect_value_is_null(const fx_reflect_value *v) {
    if (!v->ptr) return true;
    if (v->via) return false;
    if (v->type->kind == FX_REFLECT_POINTER) return *(void **)v->ptr == NULL;
    if (v->type->kind == FX_REFLECT_OPTIONAL) return optional_payload(v->type, v->ptr) == NULL;
    return false;
}

fx_reflect_status fx_reflect_value_set_null(const fx_reflect_value *v) {
    const fx_reflect_type *t = v->type;
    if (v->via) return FX_REFLECT_UNSUPPORTED;
    if (v->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    if (t->kind == FX_REFLECT_POINTER) *(void **)v->ptr = NULL;
    else if (t->kind != FX_REFLECT_OPTIONAL) return FX_REFLECT_TYPE_MISMATCH;
    else if (t->traits & T_OPS) t->ops.optional.set_null(v->ptr);
    else ((unsigned char *)v->ptr)[t->tag_offset] = 0;
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_value_unwrap(const fx_reflect_value *v, fx_reflect_value *out) {
    if (v->type->kind != FX_REFLECT_OPTIONAL) return FX_REFLECT_TYPE_MISMATCH;
    if (v->via) return FX_REFLECT_UNSUPPORTED;
    void *p = optional_payload(v->type, v->ptr);
    if (!p) return FX_REFLECT_NULL;
    *out = (fx_reflect_value){v->type->child, p, NULL, v->flags};
    return FX_REFLECT_OK;
}

static void *optional_init(const fx_reflect_type *t, void *p) {
    void *payload = optional_payload(t, p);
    if (payload) return payload;
    if (t->traits & T_OPS) payload = t->ops.optional.set_some(p);
    else ((unsigned char *)p)[t->tag_offset] = 1, payload = p;
    if (payload) memcpy(payload, t->child->default_value, t->child->size);
    return payload;
}

fx_reflect_status fx_reflect_value_unwrap_or_init(const fx_reflect_value *v, fx_reflect_value *out) {
    if (v->type->kind != FX_REFLECT_OPTIONAL) return FX_REFLECT_TYPE_MISMATCH;
    if (v->via) return FX_REFLECT_UNSUPPORTED;
    if (!optional_payload(v->type, v->ptr) && (v->flags & FX_REFLECT_CONST)) return FX_REFLECT_READ_ONLY;
    void *p = optional_init(v->type, v->ptr);
    if (!p) return FX_REFLECT_OUT_OF_MEMORY;
    *out = (fx_reflect_value){v->type->child, p, NULL, v->flags};
    return FX_REFLECT_OK;
}

const fx_reflect_field *fx_reflect_value_active(const fx_reflect_value *v) {
    if (v->type->kind != FX_REFLECT_VARIANT || v->via || !v->ptr) return NULL;
    int32_t i = variant_active(v->type, v->ptr);
    return i < 0 ? NULL : &v->type->fields[i];
}

static void *variant_activate(const fx_reflect_type *t, void *p, size_t i) {
    void *payload;
    if (t->traits & T_OPS) {
        payload = t->ops.variant.activate(p, (uint32_t)i);
    } else {
        if (t->key) {
            num n = {.tag = N_INT, .i = t->fields[i].tag};
            write_num(t->key, (char *)p + t->tag_offset, &n);
        }
        payload = (char *)p + t->payload_offset;
    }
    if (payload) memcpy(payload, t->fields[i].type->default_value, t->fields[i].type->size);
    return payload;
}

fx_reflect_status fx_reflect_value_activate(const fx_reflect_value *v, const char *arm, size_t len, fx_reflect_value *payload) {
    const fx_reflect_type *t = v->type;
    if (t->kind != FX_REFLECT_VARIANT) return FX_REFLECT_TYPE_MISMATCH;
    if (v->via) return FX_REFLECT_UNSUPPORTED;
    if (v->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    size_t i = names_find(&t->field_names, t->fields, sizeof *t->fields, arm, len);
    if (i == SIZE_MAX) return FX_REFLECT_NO_SUCH_FIELD;
    void *p = variant_activate(t, v->ptr, i);
    if (!p) return FX_REFLECT_OUT_OF_MEMORY;
    if (payload) *payload = (fx_reflect_value){t->fields[i].type, p, NULL, v->flags};
    return FX_REFLECT_OK;
}

/* ------------------------------------------------------------------ whole values */

static void drop_at(const fx_reflect_type *t, void *p);

static void *aligned_malloc(size_t size, size_t alignment) {
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    unsigned char *raw = malloc(size + alignment + sizeof(void *));
    if (!raw) return NULL;
    void **p = (void **)align_up((uintptr_t)(raw + sizeof(void *)), alignment);
    p[-1] = raw;
    return p;
}

fx_reflect_status fx_reflect_value_create(const fx_reflect_type *t, fx_reflect_value *out) {
    void *p = aligned_malloc(t->size ? t->size : 1, t->alignment);
    if (!p) return FX_REFLECT_OUT_OF_MEMORY;
    memcpy(p, t->default_value, t->size);
    *out = fx_reflect_value_of(t, p);
    return FX_REFLECT_OK;
}

void fx_reflect_value_destroy(const fx_reflect_value *v) {
    if (!v || !v->ptr) return;
    drop_at(v->type, v->ptr);
    free(((void **)v->ptr)[-1]);
}

fx_reflect_status fx_reflect_value_reset(const fx_reflect_value *v) { return store(v, v->type->default_value); }

fx_reflect_status fx_reflect_value_copy(const fx_reflect_value *to, const fx_reflect_value *from) {
    const fx_reflect_type *a = to->type, *b = from->type;
    if (!fx_reflect_type_same(a, b) && !fx_reflect_type_is(a, b) && !fx_reflect_type_is(b, a)) return FX_REFLECT_TYPE_MISMATCH;
    if (to->flags & FX_REFLECT_CONST) return FX_REFLECT_READ_ONLY;
    scratch tmp;
    const void *at;
    fx_reflect_status s = load(from, &tmp, &at);
    if (s) return s;
    if (to->via || a->size <= b->size) return to->via ? store(to, at) : (memmove(to->ptr, at, a->size), FX_REFLECT_OK);
    memmove(to->ptr, at, b->size);
    return FX_REFLECT_OK;
}
