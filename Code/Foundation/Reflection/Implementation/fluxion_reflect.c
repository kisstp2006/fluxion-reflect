/* SPDX-License-Identifier: BSL-1.0 */
/*
 * Fluxion Reflect's core: arenas, the registry and what a type holds here;
 * values in fluxion_reflect_value.inl, paths in fluxion_reflect_path.inl,
 * the walks (compare, hash, diff, visit, convert, describe) in
 * fluxion_reflect_walk.inl, calls and JSON in fluxion_reflect_json.inl.
 */
#include "fluxion_reflect.h"

#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fluxion_hash.h"
#include "fluxion_json.h"
#include "fluxion_text.h"

/* Room on the stack for a property's value, a key, an argument. */
#define TMP 256
#define MAX_DEPTH 64

typedef union scratch {
    unsigned char bytes[TMP];
    max_align_t align;
} scratch;

/* ------------------------------------------------------------------ arenas */

typedef struct chunk {
    struct chunk *next;
    size_t size;
} chunk;

struct fx_reflect_arena {
    chunk *head;
    unsigned char *at, *end;
};

fx_reflect_status fx_reflect_arena_create(fx_reflect_arena **out) {
    *out = calloc(1, sizeof **out);
    return *out ? FX_REFLECT_OK : FX_REFLECT_OUT_OF_MEMORY;
}

void fx_reflect_arena_destroy(fx_reflect_arena *a) {
    if (!a) return;
    for (chunk *c = a->head, *next; c; c = next) {
        next = c->next;
        free(c);
    }
    free(a);
}

static uintptr_t align_up(uintptr_t p, size_t alignment) { return (p + alignment - 1) & ~(uintptr_t)(alignment - 1); }

void *fx_reflect_arena_alloc(fx_reflect_arena *a, size_t size, size_t alignment) {
    if (!a) return NULL;
    if (alignment == 0) alignment = 1;
    uintptr_t p = align_up((uintptr_t)a->at, alignment);
    if (!a->at || size > (uintptr_t)a->end - p || p > (uintptr_t)a->end) {
        size_t grow = a->head ? a->head->size * 2 : 4096, want = size + alignment + sizeof(chunk);
        if (grow > ((size_t)1 << 20)) grow = (size_t)1 << 20;
        if (want < grow) want = grow;
        chunk *c = malloc(want);
        if (!c) return NULL;
        c->next = a->head;
        c->size = want;
        a->head = c;
        a->at = (unsigned char *)(c + 1);
        a->end = (unsigned char *)c + want;
        p = align_up((uintptr_t)a->at, alignment);
    }
    a->at = (unsigned char *)(p + size);
    return (void *)p;
}

static void *arena_zero(fx_reflect_arena *a, size_t size, size_t alignment) {
    void *p = fx_reflect_arena_alloc(a, size, alignment);
    if (p) memset(p, 0, size);
    return p;
}

static char *arena_text(fx_reflect_arena *a, const char *text, size_t len) {
    char *p = fx_reflect_arena_alloc(a, len + 1, 1);
    if (!p) return NULL;
    if (len) memcpy(p, text, len);
    p[len] = 0;
    return p;
}

/* ------------------------------------------------------------------ names */

/* Names found by a hash: slots hold an index plus one. The names lie one
 * after another in block, and starts says which begins where: a name this
 * library handed out (an inspector walking the fields) comes back with no
 * hash at all. */
typedef struct names {
    uint32_t *slots;
    uint32_t mask;
    const char *block;
    size_t block_len;
    const uint16_t *starts;
    /* The name asked for last, as its address and its index: a caller asking
     * with the same string again (a literal) is answered without a hash. */
    _Atomic uint64_t recent;
} names;

static FX_ALWAYS_INLINE uint64_t load64(const void *p) {
    uint64_t x;
    memcpy(&x, p, 8);
    return x;
}

static FX_ALWAYS_INLINE uint32_t load32(const void *p) {
    uint32_t x;
    memcpy(&x, p, 4);
    return x;
}

static FX_NOINLINE bool same_long(const char *a, const char *b, size_t n) { return memcmp(a, b, n) == 0; }

/* Names compared and hashed with loads of the first and last bytes, not a
 * call: most names are short. */
static FX_ALWAYS_INLINE bool same_bytes(const char *a, const char *b, size_t n) {
    if (n >= 8) {
        if (n > 16) return same_long(a, b, n);
        return ((load64(a) ^ load64(b)) | (load64(a + n - 8) ^ load64(b + n - 8))) == 0;
    }
    if (n >= 4) return ((load32(a) ^ load32(b)) | (load32(a + n - 4) ^ load32(b + n - 4))) == 0;
    return n == 0 || (a[0] == b[0] && a[n / 2] == b[n / 2] && a[n - 1] == b[n - 1]);
}

static FX_NOINLINE uint64_t long_hash(const char *s, size_t n) {
    uint64_t h = n;
    for (; n > 16; s += 8, n -= 8) h = (h ^ load64(s)) * UINT64_C(0xFF51AFD7ED558CCD);
    return (h ^ load64(s) ^ (load64(s + n - 8) << 7)) * UINT64_C(0x9E3779B97F4A7C15);
}

static FX_ALWAYS_INLINE uint64_t name_hash64(const char *s, size_t n) {
    uint64_t x;
    if (n > 16) x = long_hash(s, n);
    else if (n >= 8) x = (load64(s) ^ (load64(s + n - 8) >> 3 | (uint64_t)n << 59)) * UINT64_C(0x9E3779B97F4A7C15);
    else if (n >= 4) x = ((uint64_t)load32(s) << 32 | load32(s + n - 4)) * UINT64_C(0x9E3779B97F4A7C15) + n;
    else x = (n ? (uint64_t)(unsigned char)s[0] << 16 | (uint64_t)(unsigned char)s[n / 2] << 8 | (unsigned char)s[n - 1] : 0) * UINT64_C(0x9E3779B97F4A7C15) + n;
    return x ^ (x >> 31);
}


#define NAME_AT(items, stride, i) ((const fx_reflect_str *)((const char *)(items) + (size_t)(i) * (stride)))

static bool names_build(fx_reflect_arena *a, names *ix, void *items, size_t stride, size_t count) {
    if (!count) return true;
    size_t total = 0, at = 0;
    for (size_t i = 0; i < count; i++) total += NAME_AT(items, stride, i)->len + 1;
    char *block = fx_reflect_arena_alloc(a, total, 1);
    uint16_t *starts = arena_zero(a, total * sizeof *starts, sizeof *starts);
    if (!block || !starts) return false;
    for (size_t i = 0; i < count; i++) {
        fx_reflect_str *k = (fx_reflect_str *)NAME_AT(items, stride, i);
        memcpy(block + at, k->ptr, k->len);
        block[at + k->len] = 0;
        k->ptr = block + at;
        if (i < UINT16_MAX) starts[at] = (uint16_t)(i + 1);
        at += k->len + 1;
    }
    ix->block = block, ix->block_len = total, ix->starts = starts;
    uint32_t cap = 4;
    while (cap < count * 2) cap <<= 1;
    if (!(ix->slots = arena_zero(a, cap * sizeof(uint32_t), sizeof(uint32_t)))) return false;
    ix->mask = cap - 1;
    for (size_t i = 0; i < count; i++) {
        const fx_reflect_str *k = NAME_AT(items, stride, i);
        uint32_t h = (uint32_t)(name_hash64(k->ptr, k->len) >> 32) & ix->mask;
        while (ix->slots[h]) h = (h + 1) & ix->mask;
        ix->slots[h] = (uint32_t)i + 1;
    }
    return true;
}

#define RECENT_ADDRESS(s) ((uint64_t)(uintptr_t)(s) << 16)

static FX_NOINLINE size_t names_hashed(const names *ix, const void *items, size_t stride, const char *s, size_t n) {
    if (!ix->slots) return SIZE_MAX;
    for (uint32_t h = (uint32_t)(name_hash64(s, n) >> 32) & ix->mask; ix->slots[h]; h = (h + 1) & ix->mask) {
        size_t i = ix->slots[h] - 1;
        const fx_reflect_str *k = NAME_AT(items, stride, i);
        if (k->len == n && same_bytes(k->ptr, s, n)) {
            if (i < 0xFFFF) atomic_store_explicit((_Atomic uint64_t *)&ix->recent, RECENT_ADDRESS(s) | i, memory_order_relaxed);
            return i;
        }
    }
    return SIZE_MAX;
}

/* The answer without a hash, when there is one: a name handed out here, or
 * the one asked for last. */
static FX_ALWAYS_INLINE size_t names_quick(const names *ix, const void *items, size_t stride, const char *s, size_t n) {
    uint64_t recent = atomic_load_explicit((_Atomic uint64_t *)&ix->recent, memory_order_relaxed);
    if ((recent & ~(uint64_t)0xFFFF) == RECENT_ADDRESS(s) && recent) {
        /* The same address, but perhaps not the same text: looked at again. */
        const fx_reflect_str *k = NAME_AT(items, stride, recent & 0xFFFF);
        if (k->len == n && n <= 16 && same_bytes(k->ptr, s, n)) return (size_t)(recent & 0xFFFF);
    }
    uintptr_t own = (uintptr_t)s - (uintptr_t)ix->block;
    if (own < ix->block_len && ix->starts[own] && NAME_AT(items, stride, ix->starts[own] - 1)->len == n) return ix->starts[own] - 1u;
    return SIZE_MAX;
}

static FX_ALWAYS_INLINE size_t names_find(const names *ix, const void *items, size_t stride, const char *s, size_t n) {
    size_t i = names_quick(ix, items, stride, s, n);
    return i != SIZE_MAX ? i : names_hashed(ix, items, stride, s, n);
}

/* One candidate for "did you mean", with the text both share at the start
 * and at the end left out, which changes no distance: "bench.Unti" against
 * "bench.Unit" is "ti" against "it". */
static void closest(const char *s, size_t n, const char *k, size_t m, size_t i, size_t max, bool *have, size_t *best, size_t *distance) {
    size_t p = 0;
    if ((n > m ? n - m : m - n) > max) return;
    while (p < n && p < m && s[p] == k[p]) p++;
    while (n > p && m > p && s[n - 1] == k[m - 1]) n--, m--;
    fx_text_closest_step((const uint8_t *)s + p, n - p, (const uint8_t *)k + p, m - p, i, max, have, best, distance);
}

static fx_reflect_str suggest_in(const void *items, size_t stride, size_t count, const char *s, size_t n) {
    fx_reflect_str none = {"", 0};
    bool have = false;
    size_t best = 0, distance = 0, max = n / 3 + 1;
    for (size_t i = 0; i < count; i++) {
        const fx_reflect_str *k = NAME_AT(items, stride, i);
        closest(s, n, k->ptr, k->len, i, max, &have, &best, &distance);
    }
    return have ? *NAME_AT(items, stride, best) : none;
}

/* ------------------------------------------------------------------ types */

enum {
    /* The bytes are the value: compared and hashed as bytes. */
    T_PLAIN = 1,
    T_OPEN = 2,
    T_FLAGS = 4,
    /* A drop somewhere inside, not behind a pointer. */
    T_DROPS = 8,
    /* Held through ops of the caller's, not the default layout. */
    T_OPS = 16,
    /* Declared, not yet defined: its size is not known. */
    T_INCOMPLETE = 32,
    T_RETURNS = 64, /* a function type whose result has bytes to write */
};

struct fx_reflect_type {
    fx_reflect_kind kind;
    uint16_t bits;
    bool is_signed;
    uint8_t traits;
    fx_reflect_str name;
    uint64_t id;
    size_t size, alignment, count;
    /* child: what it holds; key: a map's keys, a variant's tag; base: a record's. */
    const fx_reflect_type *child, *key, *base, *result;
    const fx_reflect_registry *registry;
    fx_reflect_field *fields;
    size_t field_count;
    fx_reflect_member *members;
    size_t member_count;
    fx_reflect_param *params;
    size_t param_count;
    fx_reflect_method *methods;
    size_t method_count;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
    names field_names, member_names, method_names;
    const void *default_value;
    /* A variant's tag and payload; an optional's presence flag and value. */
    size_t tag_offset, payload_offset;
    union {
        fx_reflect_string_ops string;
        fx_reflect_list_ops list;
        fx_reflect_map_ops map;
        fx_reflect_optional_ops optional;
        fx_reflect_variant_ops variant;
    } ops;
    fx_reflect_drop_fn drop;
    void *drop_context;
};

static const unsigned char zeroes[TMP];

static void store_bits(void *at, uint16_t bit_offset, uint16_t bit_size, uint64_t value);
static void store_uint(void *p, size_t size, uint64_t v);

/* What an arm that holds nothing holds. */
static const fx_reflect_type void_type = {.kind = FX_REFLECT_VOID, .traits = T_PLAIN, .name = {"void", 4}, .alignment = 1, .default_value = zeroes};

/* ------------------------------------------------------------------ the registry */

typedef struct entry {
    uint64_t hash;
    const void *item;
    fx_reflect_str name;
} entry;

typedef struct table {
    entry *slots;
    size_t cap, count;
} table;

struct fx_reflect_registry {
    fx_reflect_arena *arena;
    /* By a hash of the name, and by id: the name's xxHash64. */
    table types, ids, functions;
    const fx_reflect_type **list;
    size_t count, cap;
    const fx_reflect_method **function_list;
    size_t function_count, function_cap;
    fx_reflect_namer_fn namer;
    void *namer_context;
};

static uint64_t id_of(const char *name, size_t len) { return fx_hash_xx64(name, len, 0); }

static const entry *table_get(const table *t, uint64_t hash, const char *name, size_t len) {
    size_t mask = t->cap - 1;
    if (FX_UNLIKELY(!t->count)) return NULL;
    for (size_t i = hash & mask;; i = (i + 1) & mask) {
        const entry *e = &t->slots[i];
        if (e->hash == hash && e->item && (!name || (e->name.len == len && same_bytes(e->name.ptr, name, len)))) return e;
        if (!e->item) return NULL;
    }
}

static bool table_put(table *t, uint64_t hash, fx_reflect_str name, const void *item) {
    if ((t->count + 1) * 2 > t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 64;
        entry *slots = calloc(cap, sizeof *slots);
        if (!slots) return false;
        for (size_t i = 0; i < t->cap; i++) {
            if (!t->slots[i].item) continue;
            size_t j = t->slots[i].hash & (cap - 1);
            while (slots[j].item) j = (j + 1) & (cap - 1);
            slots[j] = t->slots[i];
        }
        free(t->slots);
        t->slots = slots;
        t->cap = cap;
    }
    size_t j = hash & (t->cap - 1);
    while (t->slots[j].item) j = (j + 1) & (t->cap - 1);
    t->slots[j] = (entry){hash, item, name};
    t->count++;
    return true;
}

static bool grow(void *list, size_t *cap, size_t count, size_t item) {
    void **p = list;
    if (count < *cap) return true;
    size_t next = *cap ? *cap * 2 : 32;
    void *q = realloc(*p, next * item);
    if (!q) return false;
    *p = q;
    *cap = next;
    return true;
}

static size_t default_namer(void *context, fx_reflect_kind kind, const fx_reflect_type *child, const fx_reflect_type *key, size_t count,
                            char *out, size_t capacity) {
    (void)context;
    int c = (int)child->name.len, k = key ? (int)key->name.len : 0;
    int n;
    switch (kind) {
    case FX_REFLECT_POINTER: n = snprintf(out, capacity, "pointer<%.*s>", c, child->name.ptr); break;
    case FX_REFLECT_ARRAY: n = snprintf(out, capacity, "array<%.*s, %zu>", c, child->name.ptr, count); break;
    case FX_REFLECT_LIST: n = snprintf(out, capacity, "list<%.*s>", c, child->name.ptr); break;
    case FX_REFLECT_OPTIONAL: n = snprintf(out, capacity, "optional<%.*s>", c, child->name.ptr); break;
    case FX_REFLECT_MAP: n = snprintf(out, capacity, "map<%.*s, %.*s>", k, key ? key->name.ptr : "", c, child->name.ptr); break;
    default: n = 0;
    }
    return n < 0 ? 0 : (size_t)n;
}

fx_reflect_status fx_reflect_registry_create(fx_reflect_registry **out) {
    fx_reflect_registry *r = calloc(1, sizeof *r);
    if (!r || fx_reflect_arena_create(&r->arena)) {
        free(r);
        return FX_REFLECT_OUT_OF_MEMORY;
    }
    r->namer = default_namer;
    *out = r;
    return FX_REFLECT_OK;
}

void fx_reflect_registry_destroy(fx_reflect_registry *r) {
    if (!r) return;
    fx_reflect_arena_destroy(r->arena);
    free(r->types.slots);
    free(r->ids.slots);
    free(r->functions.slots);
    free(r->list);
    free(r->function_list);
    free(r);
}

void fx_reflect_registry_set_namer(fx_reflect_registry *r, fx_reflect_namer_fn namer, void *context) {
    r->namer = namer ? namer : default_namer;
    r->namer_context = namer ? context : NULL;
}

static fx_reflect_status put_type(fx_reflect_registry *r, fx_reflect_str name, const fx_reflect_type *t, bool listed) {
    const entry *e = table_get(&r->types, name_hash64(name.ptr, name.len), name.ptr, name.len);
    if (e) return e->item == t ? FX_REFLECT_OK : FX_REFLECT_NAME_TAKEN;
    if (listed && !grow(&r->list, &r->cap, r->count, sizeof *r->list)) return FX_REFLECT_OUT_OF_MEMORY;
    if (!table_put(&r->types, name_hash64(name.ptr, name.len), name, t)) return FX_REFLECT_OUT_OF_MEMORY;
    if (listed && !table_put(&r->ids, t->id, t->name, t)) return FX_REFLECT_OUT_OF_MEMORY;
    if (listed) r->list[r->count++] = t;
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_registry_add(fx_reflect_registry *r, const fx_reflect_type *t) {
    if (!t) return FX_REFLECT_UNKNOWN_TYPE;
    return put_type(r, t->name, t, true);
}

fx_reflect_status fx_reflect_registry_alias(fx_reflect_registry *r, const char *name, size_t len, const fx_reflect_type *t) {
    if (!t) return FX_REFLECT_UNKNOWN_TYPE;
    const entry *e = table_get(&r->types, name_hash64(name, len), name, len);
    if (e) return e->item == t ? FX_REFLECT_OK : FX_REFLECT_NAME_TAKEN;
    const char *copy = arena_text(r->arena, name, len);
    if (!copy) return FX_REFLECT_OUT_OF_MEMORY;
    return put_type(r, (fx_reflect_str){copy, len}, t, false);
}

static bool among(const void *item, const fx_reflect_type *const *gone, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (item == gone[i]) return true;
    return false;
}

/* t's entries but those of a type in gone, in new slots: NULL when out of memory. */
static entry *without(const table *t, const fx_reflect_type *const *gone, size_t n, size_t *count) {
    entry *slots = calloc(t->cap ? t->cap : 1, sizeof *slots);
    if (!slots) return NULL;
    *count = 0;
    for (size_t i = 0; i < t->cap; i++) {
        if (!t->slots[i].item || among(t->slots[i].item, gone, n)) continue;
        size_t j = t->slots[i].hash & (t->cap - 1);
        while (slots[j].item) j = (j + 1) & (t->cap - 1);
        slots[j] = t->slots[i];
        (*count)++;
    }
    return slots;
}

fx_reflect_status fx_reflect_registry_retire(fx_reflect_registry *r, const char *name, size_t len) {
    const fx_reflect_type *t = fx_reflect_registry_find(r, name, len);
    if (!t) return FX_REFLECT_UNKNOWN_TYPE;
    const fx_reflect_type **gone = malloc((r->count + 1) * sizeof *gone);
    if (!gone) return FX_REFLECT_OUT_OF_MEMORY;
    size_t n = 0;
    gone[n++] = t;
    /* A built type is listed after what it is built over. */
    for (size_t i = 0; i < r->count; i++)
        if (r->list[i] != t && (among(r->list[i]->child, gone, n) || among(r->list[i]->key, gone, n))) gone[n++] = r->list[i];
    size_t type_count, id_count;
    entry *types = without(&r->types, gone, n, &type_count), *ids = types ? without(&r->ids, gone, n, &id_count) : NULL;
    if (!ids) {
        free(types);
        free(gone);
        return FX_REFLECT_OUT_OF_MEMORY;
    }
    free(r->types.slots);
    free(r->ids.slots);
    r->types.slots = types, r->types.count = type_count;
    r->ids.slots = ids, r->ids.count = id_count;
    size_t kept = 0;
    for (size_t i = 0; i < r->count; i++)
        if (!among(r->list[i], gone, n)) r->list[kept++] = r->list[i];
    r->count = kept;
    free(gone);
    return FX_REFLECT_OK;
}

const fx_reflect_type *fx_reflect_registry_find(const fx_reflect_registry *r, const char *name, size_t len) {
    const entry *e = table_get(&r->types, name_hash64(name, len), name, len);
    return e ? e->item : NULL;
}

const fx_reflect_type *fx_reflect_registry_find_id(const fx_reflect_registry *r, uint64_t id) {
    const entry *e = table_get(&r->ids, id, NULL, 0);
    return e ? e->item : NULL;
}

size_t fx_reflect_registry_count(const fx_reflect_registry *r) { return r->count; }
const fx_reflect_type *fx_reflect_registry_at(const fx_reflect_registry *r, size_t i) { return i < r->count ? r->list[i] : NULL; }

fx_reflect_str fx_reflect_registry_suggest(const fx_reflect_registry *r, const char *name, size_t len) {
    fx_reflect_str none = {"", 0};
    bool have = false;
    size_t best = 0, distance = 0, max = len / 3 + 1;
    for (size_t i = 0; i < r->types.cap; i++) {
        const entry *e = &r->types.slots[i];
        if (e->item) closest(name, len, e->name.ptr, e->name.len, i, max, &have, &best, &distance);
    }
    return have ? r->types.slots[best].name : none;
}

/* A new type named name, not yet registered. */
static fx_reflect_status new_type(fx_reflect_registry *r, fx_reflect_kind kind, const char *name, size_t len, fx_reflect_type **out) {
    if (!name) return FX_REFLECT_INVALID_ARGUMENT;
    if (table_get(&r->types, name_hash64(name, len), name, len)) return FX_REFLECT_NAME_TAKEN;
    fx_reflect_type *t = arena_zero(r->arena, sizeof *t, _Alignof(fx_reflect_type));
    const char *copy = t ? arena_text(r->arena, name, len) : NULL;
    if (!copy) return FX_REFLECT_OUT_OF_MEMORY;
    t->kind = kind;
    t->name = (fx_reflect_str){copy, len};
    t->id = id_of(copy, len);
    t->registry = r;
    t->alignment = 1;
    t->default_value = zeroes;
    *out = t;
    return FX_REFLECT_OK;
}

static fx_reflect_status commit(fx_reflect_registry *r, fx_reflect_type *t, const fx_reflect_type **out) {
    fx_reflect_status s = put_type(r, t->name, t, true);
    if (s == FX_REFLECT_OK && out) *out = t;
    return s;
}

static bool power_of_two(size_t x) { return x && !(x & (x - 1)); }
static bool incomplete(const fx_reflect_type *t) { return t->traits & T_INCOMPLETE; }

/* Default bytes of size, in the arena; zeroes for small ones that stay zero. */
static unsigned char *default_bytes(fx_reflect_registry *r, fx_reflect_type *t) {
    unsigned char *d = arena_zero(r->arena, t->size ? t->size : 1, t->alignment);
    if (d) t->default_value = d;
    return d;
}

static fx_reflect_status copy_attributes(fx_reflect_registry *r, const fx_reflect_attribute *from, size_t count, const fx_reflect_attribute **to) {
    *to = NULL;
    if (!count) return FX_REFLECT_OK;
    fx_reflect_attribute *a = fx_reflect_arena_alloc(r->arena, count * sizeof *a, _Alignof(fx_reflect_attribute));
    if (!a) return FX_REFLECT_OUT_OF_MEMORY;
    for (size_t i = 0; i < count; i++) {
        if (!from[i].type) return FX_REFLECT_UNKNOWN_TYPE;
        a[i] = from[i];
    }
    *to = a;
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_registry_define_scalar(fx_reflect_registry *r, const char *name, fx_reflect_kind kind, uint16_t bits,
                                                    bool is_signed, const fx_reflect_type **out) {
    size_t size;
    switch (kind) {
    case FX_REFLECT_VOID: size = 0, bits = 0; break;
    case FX_REFLECT_BOOL: size = 1, bits = 1; break;
    case FX_REFLECT_INT:
        if (bits == 0 || bits > 64) return FX_REFLECT_INVALID_ARGUMENT;
        size = bits <= 8 ? 1 : bits <= 16 ? 2 : bits <= 32 ? 4 : 8;
        break;
    case FX_REFLECT_FLOAT:
        if (bits != 16 && bits != 32 && bits != 64) return FX_REFLECT_INVALID_ARGUMENT;
        size = bits / 8;
        break;
    case FX_REFLECT_TYPE: size = sizeof(void *), bits = 0; break;
    default: return FX_REFLECT_INVALID_ARGUMENT;
    }
    fx_reflect_type *t;
    fx_reflect_status s = new_type(r, kind, name, name ? strlen(name) : 0, &t);
    if (s) return s;
    t->size = size;
    t->alignment = size ? size : 1;
    t->bits = bits;
    t->is_signed = kind == FX_REFLECT_INT && is_signed;
    t->traits = kind == FX_REFLECT_INT && bits != size * 8 ? 0 : T_PLAIN;
    return commit(r, t, out);
}

static void str_view(const void *s, const char **text, size_t *len) {
    const fx_reflect_str *str = s;
    *text = str->ptr ? str->ptr : "";
    *len = str->len;
}

static fx_reflect_status str_assign(void *s, const char *text, size_t len, fx_reflect_arena *arena) {
    fx_reflect_str *str = s;
    if (arena && !(text = arena_text(arena, text, len))) return FX_REFLECT_OUT_OF_MEMORY;
    str->ptr = text;
    str->len = len;
    return FX_REFLECT_OK;
}

fx_reflect_status fx_reflect_registry_define_string(fx_reflect_registry *r, const char *name, size_t size, size_t alignment,
                                                    const fx_reflect_string_ops *ops, const fx_reflect_type **out) {
    if (ops && (!ops->view || !ops->assign || !power_of_two(alignment))) return FX_REFLECT_INVALID_ARGUMENT;
    fx_reflect_type *t;
    fx_reflect_status s = new_type(r, FX_REFLECT_STRING, name, name ? strlen(name) : 0, &t);
    if (s) return s;
    t->size = ops ? size : sizeof(fx_reflect_str);
    t->alignment = ops ? alignment : _Alignof(fx_reflect_str);
    t->ops.string = ops ? *ops : (fx_reflect_string_ops){str_view, str_assign};
    t->traits = ops ? T_OPS : 0;
    if (t->size > TMP && !default_bytes(r, t)) return FX_REFLECT_OUT_OF_MEMORY;
    return commit(r, t, out);
}

fx_reflect_status fx_reflect_registry_define_opaque(fx_reflect_registry *r, const char *name, size_t size, size_t alignment,
                                                    const fx_reflect_type **out) {
    if (!power_of_two(alignment)) return FX_REFLECT_INVALID_ARGUMENT;
    fx_reflect_type *t;
    fx_reflect_status s = new_type(r, FX_REFLECT_OPAQUE, name, name ? strlen(name) : 0, &t);
    if (s) return s;
    t->size = size;
    t->alignment = alignment;
    t->traits = T_PLAIN;
    if (size > TMP && !default_bytes(r, t)) return FX_REFLECT_OUT_OF_MEMORY;
    return commit(r, t, out);
}

static size_t text_len(const char *s) { return s ? strlen(s) : 0; }

fx_reflect_status fx_reflect_registry_define_enum(fx_reflect_registry *r, const fx_reflect_enum_desc *d, const fx_reflect_type **out) {
    if (!d->tag) return FX_REFLECT_UNKNOWN_TYPE;
    if (d->tag->kind != FX_REFLECT_INT || (d->member_count && !d->members)) return FX_REFLECT_INVALID_ARGUMENT;
    fx_reflect_type *t;
    fx_reflect_status s = new_type(r, FX_REFLECT_ENUM, d->name, text_len(d->name), &t);
    if (s) return s;
    t->child = d->tag;
    t->size = d->tag->size;
    t->alignment = d->tag->alignment;
    t->bits = d->tag->bits;
    t->is_signed = d->tag->is_signed;
    t->traits = (uint8_t)((d->tag->traits & T_PLAIN) | (d->is_open ? T_OPEN : 0) | (d->is_flags ? T_FLAGS : 0));
    t->member_count = d->member_count;
    if (d->member_count && !(t->members = fx_reflect_arena_alloc(r->arena, d->member_count * sizeof *t->members, _Alignof(fx_reflect_member))))
        return FX_REFLECT_OUT_OF_MEMORY;
    for (size_t i = 0; i < d->member_count; i++) {
        const fx_reflect_member_desc *m = &d->members[i];
        const char *n = arena_text(r->arena, m->name, text_len(m->name));
        if (!n) return FX_REFLECT_OUT_OF_MEMORY;
        t->members[i] = (fx_reflect_member){{n, text_len(m->name)}, m->value, NULL, m->attribute_count};
        if ((s = copy_attributes(r, m->attributes, m->attribute_count, &t->members[i].attributes))) return s;
    }
    if ((s = copy_attributes(r, d->attributes, d->attribute_count, &t->attributes))) return s;
    if (!names_build(r->arena, &t->member_names, t->members, sizeof *t->members, t->member_count)) return FX_REFLECT_OUT_OF_MEMORY;
    if (d->member_count && !d->is_flags && d->members[0].value) {
        unsigned char *def = default_bytes(r, t);
        if (!def) return FX_REFLECT_OUT_OF_MEMORY;
        store_uint(def, t->size, (uint64_t)d->members[0].value);
    }
    return commit(r, t, out);
}

static bool fits(size_t offset, size_t size, size_t total) { return offset <= total && size <= total - offset; }

static const fx_reflect_type *arm_type(const fx_reflect_type *t) { return t ? t : &void_type; }

fx_reflect_status fx_reflect_registry_define_variant(fx_reflect_registry *r, const fx_reflect_variant_desc *d, const fx_reflect_type **out) {
    if (!power_of_two(d->alignment) || !d->arm_count || !d->arms) return FX_REFLECT_INVALID_ARGUMENT;
    if (d->ops && (!d->ops->active || !d->ops->payload || !d->ops->activate)) return FX_REFLECT_INVALID_ARGUMENT;
    if (!d->ops && d->tag && d->tag->kind != FX_REFLECT_INT && d->tag->kind != FX_REFLECT_ENUM) return FX_REFLECT_INVALID_ARGUMENT;
    if (!d->ops && d->tag && !fits(d->tag_offset, d->tag->size, d->size)) return FX_REFLECT_INVALID_LAYOUT;
    fx_reflect_type *t;
    fx_reflect_status s = new_type(r, FX_REFLECT_VARIANT, d->name, text_len(d->name), &t);
    if (s) return s;
    t->size = d->size;
    t->alignment = d->alignment;
    t->key = d->ops ? NULL : d->tag;
    t->tag_offset = d->tag_offset;
    t->payload_offset = d->payload_offset;
    if (d->ops) t->ops.variant = *d->ops, t->traits |= T_OPS;
    t->field_count = d->arm_count;
    if (!(t->fields = arena_zero(r->arena, d->arm_count * sizeof *t->fields, _Alignof(fx_reflect_field)))) return FX_REFLECT_OUT_OF_MEMORY;
    for (size_t i = 0; i < d->arm_count; i++) {
        const fx_reflect_arm_desc *a = &d->arms[i];
        fx_reflect_field *f = &t->fields[i];
        const char *n = arena_text(r->arena, a->name, text_len(a->name));
        if (!n) return FX_REFLECT_OUT_OF_MEMORY;
        f->name = (fx_reflect_str){n, text_len(a->name)};
        f->type = arm_type(a->type);
        f->offset = d->payload_offset;
        f->owner = t;
        f->tag = a->tag;
        if (incomplete(f->type) || (!d->ops && !fits(d->payload_offset, f->type->size, d->size))) return FX_REFLECT_INVALID_LAYOUT;
        if (f->type->traits & T_DROPS) t->traits |= T_DROPS;
        f->attribute_count = a->attribute_count;
        if ((s = copy_attributes(r, a->attributes, a->attribute_count, &f->attributes))) return s;
    }
    if ((s = copy_attributes(r, d->attributes, d->attribute_count, &t->attributes))) return s;
    if (!names_build(r->arena, &t->field_names, t->fields, sizeof *t->fields, t->field_count)) return FX_REFLECT_OUT_OF_MEMORY;
    if (!d->ops) {
        unsigned char *def = default_bytes(r, t);
        if (!def) return FX_REFLECT_OUT_OF_MEMORY;
        if (t->key) store_uint(def + d->tag_offset, t->key->size, (uint64_t)t->fields[0].tag);
        memcpy(def + d->payload_offset, t->fields[0].type->default_value, t->fields[0].type->size);
    }
    return commit(r, t, out);
}

/* Built types: named by the namer, made once. */
static fx_reflect_status built(fx_reflect_registry *r, fx_reflect_kind kind, const fx_reflect_type *child, const fx_reflect_type *key,
                               size_t count, fx_reflect_type **made, const fx_reflect_type **found) {
    char buffer[256], *name = buffer;
    size_t len = r->namer(r->namer_context, kind, child, key, count, buffer, sizeof buffer);
    if (len >= sizeof buffer) {
        if (!(name = malloc(len + 1))) return FX_REFLECT_OUT_OF_MEMORY;
        r->namer(r->namer_context, kind, child, key, count, name, len + 1);
    }
    const fx_reflect_type *t = fx_reflect_registry_find(r, name, len);
    fx_reflect_status s = FX_REFLECT_OK;
    if (t) {
        if (t->kind != kind || t->child != child || (kind == FX_REFLECT_MAP && t->key != key) || (kind == FX_REFLECT_ARRAY && t->count != count))
            s = FX_REFLECT_NAME_TAKEN;
        *found = t;
    } else {
        s = new_type(r, kind, name, len, made);
        *found = NULL;
    }
    if (name != buffer) free(name);
    return s;
}

fx_reflect_status fx_reflect_registry_pointer_to(fx_reflect_registry *r, const fx_reflect_type *child, const fx_reflect_type **out) {
    if (!child) return FX_REFLECT_UNKNOWN_TYPE;
    fx_reflect_type *t;
    fx_reflect_status s = built(r, FX_REFLECT_POINTER, child, NULL, 0, &t, out);
    if (s || *out) return s;
    t->child = child;
    t->size = sizeof(void *);
    t->alignment = _Alignof(void *);
    return commit(r, t, out);
}

fx_reflect_status fx_reflect_registry_array_of(fx_reflect_registry *r, const fx_reflect_type *child, size_t count, const fx_reflect_type **out) {
    if (!child) return FX_REFLECT_UNKNOWN_TYPE;
    if (incomplete(child) || (child->size && count > SIZE_MAX / child->size)) return FX_REFLECT_INVALID_LAYOUT;
    fx_reflect_type *t;
    fx_reflect_status s = built(r, FX_REFLECT_ARRAY, child, NULL, count, &t, out);
    if (s || *out) return s;
    t->child = child;
    t->count = count;
    t->size = child->size * count;
    t->alignment = child->alignment;
    t->traits = child->traits & (T_PLAIN | T_DROPS);
    if (child->default_value != zeroes || t->size > TMP) {
        unsigned char *def = default_bytes(r, t);
        if (!def) return FX_REFLECT_OUT_OF_MEMORY;
        for (size_t i = 0; i < count; i++) memcpy(def + i * child->size, child->default_value, child->size);
    }
    return commit(r, t, out);
}

typedef struct plain_list {
    void *items;
    size_t count;
} plain_list;

static void list_view(const void *list, void **items, size_t *count) {
    const plain_list *l = list;
    *items = l->items;
    *count = l->count;
}

fx_reflect_status fx_reflect_registry_list_of(fx_reflect_registry *r, const fx_reflect_type *child, size_t size, size_t alignment,
                                              const fx_reflect_list_ops *ops, const fx_reflect_type **out) {
    if (!child) return FX_REFLECT_UNKNOWN_TYPE;
    if (ops && (!ops->view || !power_of_two(alignment))) return FX_REFLECT_INVALID_ARGUMENT;
    fx_reflect_type *t;
    fx_reflect_status s = built(r, FX_REFLECT_LIST, child, NULL, 0, &t, out);
    if (s || *out) return s;
    t->child = child;
    t->size = ops ? size : sizeof(plain_list);
    t->alignment = ops ? alignment : _Alignof(plain_list);
    t->ops.list = ops ? *ops : (fx_reflect_list_ops){list_view, NULL};
    t->traits = ops ? T_OPS : 0;
    if (t->size > TMP && !default_bytes(r, t)) return FX_REFLECT_OUT_OF_MEMORY;
    return commit(r, t, out);
}

fx_reflect_status fx_reflect_registry_optional_of(fx_reflect_registry *r, const fx_reflect_type *child, size_t size, size_t alignment,
                                                  const fx_reflect_optional_ops *ops, const fx_reflect_type **out) {
    if (!child) return FX_REFLECT_UNKNOWN_TYPE;
    if (ops && (!ops->payload || !ops->set_null || !ops->set_some || !power_of_two(alignment))) return FX_REFLECT_INVALID_ARGUMENT;
    if (!ops && incomplete(child)) return FX_REFLECT_INVALID_LAYOUT;
    fx_reflect_type *t;
    fx_reflect_status s = built(r, FX_REFLECT_OPTIONAL, child, NULL, 0, &t, out);
    if (s || *out) return s;
    t->child = child;
    if (ops) {
        t->size = size;
        t->alignment = alignment;
        t->ops.optional = *ops;
        t->traits = T_OPS;
    } else {
        t->tag_offset = child->size;
        t->alignment = child->alignment;
        t->size = align_up(child->size + 1, child->alignment);
        t->traits = child->traits & T_DROPS;
    }
    if (t->size > TMP && !default_bytes(r, t)) return FX_REFLECT_OUT_OF_MEMORY;
    return commit(r, t, out);
}

fx_reflect_status fx_reflect_registry_map_of(fx_reflect_registry *r, const fx_reflect_type *key, const fx_reflect_type *value, size_t size,
                                             size_t alignment, const fx_reflect_map_ops *ops, const fx_reflect_type **out) {
    if (!key || !value) return FX_REFLECT_UNKNOWN_TYPE;
    if (!ops || !ops->count || !ops->next || !ops->find || !power_of_two(alignment)) return FX_REFLECT_INVALID_ARGUMENT;
    if (key->size > TMP) return FX_REFLECT_UNSUPPORTED;
    fx_reflect_type *t;
    fx_reflect_status s = built(r, FX_REFLECT_MAP, value, key, 0, &t, out);
    if (s || *out) return s;
    t->child = value;
    t->key = key;
    t->size = size;
    t->alignment = alignment;
    t->ops.map = *ops;
    t->traits = T_OPS;
    if (t->size > TMP && !default_bytes(r, t)) return FX_REFLECT_OUT_OF_MEMORY;
    return commit(r, t, out);
}

/* Function types are not registered: two functions of the same signature
 * may name their parameters differently. */
fx_reflect_status fx_reflect_registry_function_of(fx_reflect_registry *r, const fx_reflect_type *const *params, const char *const *names_,
                                                  const void *const *defaults, size_t count, const fx_reflect_type *result,
                                                  const fx_reflect_type **out) {
    char name[512];
    size_t len = (size_t)snprintf(name, sizeof name, "fn(");
    for (size_t i = 0; i < count; i++) {
        if (!params[i]) return FX_REFLECT_UNKNOWN_TYPE;
        if (len < sizeof name)
            len += (size_t)snprintf(name + len, sizeof name - len, "%s%.*s", i ? ", " : "", (int)params[i]->name.len, params[i]->name.ptr);
    }
    if (len < sizeof name)
        len += (size_t)snprintf(name + len, sizeof name - len, result ? ") %.*s" : ")", result ? (int)result->name.len : 0,
                                result ? result->name.ptr : "");
    if (len >= sizeof name) len = sizeof name - 1;
    fx_reflect_type *t = arena_zero(r->arena, sizeof *t, _Alignof(fx_reflect_type));
    const char *copy = t ? arena_text(r->arena, name, len) : NULL;
    if (!copy) return FX_REFLECT_OUT_OF_MEMORY;
    *t = (fx_reflect_type){.kind = FX_REFLECT_FUNCTION, .name = {copy, len}, .id = id_of(copy, len), .registry = r, .alignment = 1,
                           .default_value = zeroes, .result = result, .param_count = count,
                           .traits = T_PLAIN | (result && (result->size || incomplete(result)) ? T_RETURNS : 0)};
    if (count && !(t->params = fx_reflect_arena_alloc(r->arena, count * sizeof *t->params, _Alignof(fx_reflect_param))))
        return FX_REFLECT_OUT_OF_MEMORY;
    for (size_t i = 0; i < count; i++) {
        char fallback[24];
        const char *n = names_ && names_[i] ? names_[i] : fallback;
        if (n == fallback) snprintf(fallback, sizeof fallback, "arg%zu", i);
        if (!(n = arena_text(r->arena, n, strlen(n)))) return FX_REFLECT_OUT_OF_MEMORY;
        t->params[i] = (fx_reflect_param){{n, strlen(n)}, params[i], defaults ? defaults[i] : NULL};
    }
    *out = t;
    return FX_REFLECT_OK;
}

static fx_reflect_status make_method(fx_reflect_registry *r, const fx_reflect_method_desc *d, fx_reflect_method *m) {
    if (!d->name || !d->invoke || (d->param_count && !d->params)) return FX_REFLECT_INVALID_ARGUMENT;
    fx_reflect_status s = fx_reflect_registry_function_of(r, d->params, d->param_names, d->param_defaults, d->param_count, d->result, &m->type);
    if (s) return s;
    const char *n = arena_text(r->arena, d->name, strlen(d->name));
    if (!n) return FX_REFLECT_OUT_OF_MEMORY;
    m->name = (fx_reflect_str){n, strlen(n)};
    m->invoke = d->invoke;
    m->context = d->context;
    m->flags = d->flags;
    m->attribute_count = d->attribute_count;
    return copy_attributes(r, d->attributes, d->attribute_count, &m->attributes);
}

fx_reflect_status fx_reflect_registry_add_function(fx_reflect_registry *r, const fx_reflect_method_desc *d, const fx_reflect_method **out) {
    if (!d->name) return FX_REFLECT_INVALID_ARGUMENT;
    size_t len = strlen(d->name);
    if (table_get(&r->functions, name_hash64(d->name, len), d->name, len)) return FX_REFLECT_NAME_TAKEN;
    fx_reflect_method *m = arena_zero(r->arena, sizeof *m, _Alignof(fx_reflect_method));
    if (!m) return FX_REFLECT_OUT_OF_MEMORY;
    fx_reflect_status s = make_method(r, d, m);
    if (s) return s;
    if (!grow(&r->function_list, &r->function_cap, r->function_count, sizeof *r->function_list) ||
        !table_put(&r->functions, name_hash64(m->name.ptr, m->name.len), m->name, m))
        return FX_REFLECT_OUT_OF_MEMORY;
    r->function_list[r->function_count++] = m;
    if (out) *out = m;
    return FX_REFLECT_OK;
}

const fx_reflect_method *fx_reflect_registry_function(const fx_reflect_registry *r, const char *name, size_t len) {
    const entry *e = table_get(&r->functions, name_hash64(name, len), name, len);
    return e ? e->item : NULL;
}

size_t fx_reflect_registry_function_count(const fx_reflect_registry *r) { return r->function_count; }
const fx_reflect_method *fx_reflect_registry_function_at(const fx_reflect_registry *r, size_t i) {
    return i < r->function_count ? r->function_list[i] : NULL;
}

static bool overlaps(const fx_reflect_field *a, const fx_reflect_field *b) {
    return a->offset < b->offset + b->type->size && b->offset < a->offset + a->type->size;
}

fx_reflect_status fx_reflect_registry_declare_record(fx_reflect_registry *r, const char *name, const fx_reflect_type **out) {
    const fx_reflect_type *found = fx_reflect_registry_find(r, name, text_len(name));
    if (found && found->kind == FX_REFLECT_RECORD) return *out = found, FX_REFLECT_OK;
    fx_reflect_type *t;
    fx_reflect_status s = new_type(r, FX_REFLECT_RECORD, name, text_len(name), &t);
    if (s) return s;
    t->traits = T_INCOMPLETE;
    return commit(r, t, out);
}

fx_reflect_status fx_reflect_registry_define_record(fx_reflect_registry *r, const fx_reflect_record_desc *d, const fx_reflect_type **out) {
    const fx_reflect_type *base = d->base;
    if (!power_of_two(d->alignment) || (d->field_count && !d->fields) || (d->method_count && !d->methods)) return FX_REFLECT_INVALID_ARGUMENT;
    if (base && (base->kind != FX_REFLECT_RECORD || base->size > d->size || incomplete(base))) return FX_REFLECT_INVALID_LAYOUT;
    for (size_t i = 0; i < d->field_count; i++) {
        const fx_reflect_field_desc *f = &d->fields[i];
        if (!f->type) return FX_REFLECT_UNKNOWN_TYPE;
        if (!f->name) return FX_REFLECT_INVALID_ARGUMENT;
        if (incomplete(f->type)) return FX_REFLECT_INVALID_LAYOUT;
        if (f->get) continue;
        if (f->bit_size) {
            if (f->type->kind != FX_REFLECT_INT && f->type->kind != FX_REFLECT_BOOL && f->type->kind != FX_REFLECT_ENUM) return FX_REFLECT_INVALID_LAYOUT;
            if (f->bit_offset + f->bit_size > 64 || !fits(f->offset, (f->bit_offset + f->bit_size + 7u) / 8u, d->size)) return FX_REFLECT_INVALID_LAYOUT;
        } else if (!fits(f->offset, f->type->size, d->size)) {
            return FX_REFLECT_INVALID_LAYOUT;
        }
    }
    fx_reflect_type *t;
    const fx_reflect_type *declared = d->name ? fx_reflect_registry_find(r, d->name, strlen(d->name)) : NULL;
    fx_reflect_status s = FX_REFLECT_OK;
    if (declared && incomplete(declared) && declared->registry == r) t = (fx_reflect_type *)declared;
    else if ((s = new_type(r, FX_REFLECT_RECORD, d->name, text_len(d->name), &t))) return s;
    t->size = d->size;
    t->alignment = d->alignment;
    t->base = base;
    t->drop = d->drop;
    t->drop_context = d->drop_context;

    size_t inherited = base ? base->field_count : 0;
    t->field_count = inherited + d->field_count;
    if (t->field_count && !(t->fields = arena_zero(r->arena, t->field_count * sizeof *t->fields, _Alignof(fx_reflect_field))))
        return FX_REFLECT_OUT_OF_MEMORY;
    if (inherited) memcpy(t->fields, base->fields, inherited * sizeof *t->fields);
    bool plain = !base || (base->traits & T_PLAIN);
    size_t covered = base ? base->size : 0;
    uint8_t drops = (d->drop || (base && (base->traits & T_DROPS))) ? T_DROPS : 0;
    for (size_t i = 0; i < d->field_count; i++) {
        const fx_reflect_field_desc *fd = &d->fields[i];
        fx_reflect_field *f = &t->fields[inherited + i];
        const char *n = arena_text(r->arena, fd->name, strlen(fd->name));
        if (!n) return FX_REFLECT_OUT_OF_MEMORY;
        *f = (fx_reflect_field){{n, strlen(n)}, fd->type, fd->offset, fd->bit_offset, fd->bit_size, fd->flags, fd->get, fd->set,
                                fd->context, fd->default_value, NULL, fd->attribute_count, t, 0};
        if ((s = copy_attributes(r, fd->attributes, fd->attribute_count, &f->attributes))) return s;
        if (fd->get) continue;
        if (fd->bit_size) {
            plain = false;
            continue;
        }
        if (!(f->type->traits & T_PLAIN)) plain = false;
        if (f->type->traits & T_DROPS) drops = T_DROPS;
        covered += f->type->size;
        for (size_t j = inherited; j < inherited + i && plain; j++)
            if (!t->fields[j].get && !t->fields[j].bit_size && overlaps(f, &t->fields[j])) plain = false;
    }
    t->traits = (uint8_t)((plain && covered == d->size ? T_PLAIN : 0) | drops); /* complete now */
    if (!names_build(r->arena, &t->field_names, t->fields, sizeof *t->fields, t->field_count)) return FX_REFLECT_OUT_OF_MEMORY;

    /* Methods: the base's, then these; one of the same name replaces it. */
    size_t base_methods = base ? base->method_count : 0;
    t->method_count = base_methods;
    if ((base_methods || d->method_count) &&
        !(t->methods = fx_reflect_arena_alloc(r->arena, (base_methods + d->method_count) * sizeof *t->methods, _Alignof(fx_reflect_method))))
        return FX_REFLECT_OUT_OF_MEMORY;
    if (base_methods) memcpy(t->methods, base->methods, base_methods * sizeof *t->methods);
    for (size_t i = 0; i < d->method_count; i++) {
        fx_reflect_method m = {0};
        if ((s = make_method(r, &d->methods[i], &m))) return s;
        size_t at = t->method_count;
        for (size_t j = 0; j < base_methods; j++)
            if (t->methods[j].name.len == m.name.len && memcmp(t->methods[j].name.ptr, m.name.ptr, m.name.len) == 0) at = j;
        t->methods[at] = m;
        if (at == t->method_count) t->method_count++;
    }
    if (!names_build(r->arena, &t->method_names, t->methods, sizeof *t->methods, t->method_count)) return FX_REFLECT_OUT_OF_MEMORY;
    if ((s = copy_attributes(r, d->attributes, d->attribute_count, &t->attributes))) return s;

    /* The default: given whole, or zero, the base's, then each field's. */
    bool zero = !d->default_value && !base;
    for (size_t i = 0; i < d->field_count && zero; i++) {
        const fx_reflect_field *f = &t->fields[inherited + i];
        if (!f->get && (f->default_value || f->type->default_value != zeroes)) zero = false;
    }
    if (!zero || d->size > TMP) {
        unsigned char *def = default_bytes(r, t);
        if (!def) return FX_REFLECT_OUT_OF_MEMORY;
        if (d->default_value) {
            memcpy(def, d->default_value, d->size);
        } else {
            if (base) memcpy(def, base->default_value, base->size);
            for (size_t i = inherited; i < t->field_count; i++) {
                const fx_reflect_field *f = &t->fields[i];
                const void *v = f->default_value ? f->default_value : f->type->default_value;
                if (f->get) continue;
                if (f->bit_size) {
                    uint64_t x = 0;
                    memcpy(&x, v, f->type->size < 8 ? f->type->size : 8);
                    store_bits(def + f->offset, f->bit_offset, f->bit_size, x);
                } else {
                    memcpy(def + f->offset, v, f->type->size);
                }
            }
        }
    }
    return commit(r, t, out);
}

fx_reflect_status fx_reflect_registry_add_c_types(fx_reflect_registry *r) {
    static const struct {
        const char *name;
        fx_reflect_kind kind;
        uint16_t bits;
        bool is_signed;
    } scalars[] = {
        {"void", FX_REFLECT_VOID, 0, false},   {"bool", FX_REFLECT_BOOL, 1, false},     {"char", FX_REFLECT_INT, 8, CHAR_MIN < 0},
        {"int8_t", FX_REFLECT_INT, 8, true},   {"uint8_t", FX_REFLECT_INT, 8, false},   {"int16_t", FX_REFLECT_INT, 16, true},
        {"uint16_t", FX_REFLECT_INT, 16, false}, {"int32_t", FX_REFLECT_INT, 32, true}, {"uint32_t", FX_REFLECT_INT, 32, false},
        {"int64_t", FX_REFLECT_INT, 64, true}, {"uint64_t", FX_REFLECT_INT, 64, false}, {"float", FX_REFLECT_FLOAT, 32, false},
        {"double", FX_REFLECT_FLOAT, 64, false},
    };
    fx_reflect_status s;
    for (size_t i = 0; i < sizeof scalars / sizeof scalars[0]; i++) {
        const fx_reflect_type *t = fx_reflect_registry_find(r, scalars[i].name, strlen(scalars[i].name));
        if (!t && (s = fx_reflect_registry_define_scalar(r, scalars[i].name, scalars[i].kind, scalars[i].bits, scalars[i].is_signed, NULL)))
            return s;
    }
    static const struct {
        const char *name;
        size_t size;
        bool is_signed;
    } aliases[] = {
        {"signed char", 1, true},           {"unsigned char", 1, false},         {"short", sizeof(short), true},
        {"unsigned short", sizeof(short), false}, {"int", sizeof(int), true},    {"unsigned int", sizeof(int), false},
        {"unsigned", sizeof(int), false},   {"long", sizeof(long), true},        {"unsigned long", sizeof(long), false},
        {"long long", sizeof(long long), true}, {"unsigned long long", sizeof(long long), false}, {"size_t", sizeof(size_t), false},
        {"ptrdiff_t", sizeof(ptrdiff_t), true}, {"intptr_t", sizeof(intptr_t), true}, {"uintptr_t", sizeof(uintptr_t), false},
    };
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; i++) {
        char target[16];
        snprintf(target, sizeof target, "%sint%zu_t", aliases[i].is_signed ? "" : "u", aliases[i].size * 8);
        const fx_reflect_type *t = fx_reflect_registry_find(r, target, strlen(target));
        if ((s = fx_reflect_registry_alias(r, aliases[i].name, strlen(aliases[i].name), t))) return s;
    }
    if (!fx_reflect_registry_find(r, FX_REFLECT_STR("string")) && (s = fx_reflect_registry_define_string(r, "string", 0, 1, NULL, NULL))) return s;
    return FX_REFLECT_OK;
}

/* ------------------------------------------------------------------ what a type says */

uint32_t fx_reflect_abi_version(void) { return FX_REFLECT_ABI_VERSION; }

const char *fx_reflect_status_name(fx_reflect_status status) {
    static const char *const names_[] = {"ok", "type mismatch", "no such field", "no such member", "no such method", "no such key",
                                         "index out of bounds", "read only", "null", "out of range", "inactive arm", "not callable",
                                         "argument count", "argument type", "syntax", "out of memory", "unsupported", "name taken",
                                         "invalid layout", "unknown type", "invalid argument"};
    return (unsigned)status < sizeof names_ / sizeof names_[0] ? names_[status] : "unknown status";
}

const char *fx_reflect_kind_name(fx_reflect_kind kind) {
    static const char *const names_[] = {"void", "bool", "int", "float", "enum", "pointer", "string", "array",
                                         "list", "map", "record", "variant", "optional", "function", "opaque", "type"};
    return (unsigned)kind < sizeof names_ / sizeof names_[0] ? names_[kind] : "unknown";
}

fx_reflect_kind fx_reflect_type_kind(const fx_reflect_type *t) { return t->kind; }
fx_reflect_str fx_reflect_type_name(const fx_reflect_type *t) { return t->name; }
uint64_t fx_reflect_type_id(const fx_reflect_type *t) { return t->id; }
size_t fx_reflect_type_size(const fx_reflect_type *t) { return t->size; }
size_t fx_reflect_type_alignment(const fx_reflect_type *t) { return t->alignment; }
uint16_t fx_reflect_type_bits(const fx_reflect_type *t) { return t->bits; }
bool fx_reflect_type_is_signed(const fx_reflect_type *t) { return t->is_signed; }
const fx_reflect_type *fx_reflect_type_child(const fx_reflect_type *t) { return t->child; }
const fx_reflect_type *fx_reflect_type_key(const fx_reflect_type *t) { return t->key; }
size_t fx_reflect_type_count(const fx_reflect_type *t) { return t->count; }
const fx_reflect_type *fx_reflect_type_base(const fx_reflect_type *t) { return t->base; }
const void *fx_reflect_type_default(const fx_reflect_type *t) { return t->default_value; }

bool fx_reflect_type_is(const fx_reflect_type *t, const fx_reflect_type *base) {
    for (; t; t = t->base)
        if (t == base) return true;
    return false;
}

bool fx_reflect_type_same(const fx_reflect_type *a, const fx_reflect_type *b) {
    return a == b || (a && b && a->kind == b->kind && a->size == b->size && a->name.len == b->name.len &&
                      same_bytes(a->name.ptr, b->name.ptr, a->name.len));
}

size_t fx_reflect_type_field_count(const fx_reflect_type *t) { return t->field_count; }
const fx_reflect_field *fx_reflect_type_field_at(const fx_reflect_type *t, size_t i) { return i < t->field_count ? &t->fields[i] : NULL; }
size_t fx_reflect_type_field_index(const fx_reflect_type *t, const char *name, size_t len) {
    return names_find(&t->field_names, t->fields, sizeof *t->fields, name, len);
}
size_t fx_reflect_type_member_count(const fx_reflect_type *t) { return t->member_count; }
const fx_reflect_member *fx_reflect_type_member_at(const fx_reflect_type *t, size_t i) { return i < t->member_count ? &t->members[i] : NULL; }
const fx_reflect_member *fx_reflect_type_member(const fx_reflect_type *t, const char *name, size_t len) {
    size_t i = names_find(&t->member_names, t->members, sizeof *t->members, name, len);
    return i == SIZE_MAX ? NULL : &t->members[i];
}
size_t fx_reflect_type_param_count(const fx_reflect_type *t) { return t->param_count; }
const fx_reflect_param *fx_reflect_type_param_at(const fx_reflect_type *t, size_t i) { return i < t->param_count ? &t->params[i] : NULL; }
const fx_reflect_type *fx_reflect_type_result(const fx_reflect_type *t) { return t->result; }
size_t fx_reflect_type_method_count(const fx_reflect_type *t) { return t->method_count; }
const fx_reflect_method *fx_reflect_type_method_at(const fx_reflect_type *t, size_t i) { return i < t->method_count ? &t->methods[i] : NULL; }
const fx_reflect_method *fx_reflect_type_method(const fx_reflect_type *t, const char *name, size_t len) {
    size_t i = names_find(&t->method_names, t->methods, sizeof *t->methods, name, len);
    return i == SIZE_MAX ? NULL : &t->methods[i];
}

const void *fx_reflect_attribute_find(const fx_reflect_attribute *list, size_t count, const fx_reflect_type *attribute) {
    for (size_t i = 0; i < count; i++)
        if (fx_reflect_type_same(list[i].type, attribute)) return list[i].value;
    return NULL;
}

const void *fx_reflect_type_attribute(const fx_reflect_type *t, const fx_reflect_type *attribute) {
    for (; t; t = t->base) {
        const void *v = fx_reflect_attribute_find(t->attributes, t->attribute_count, attribute);
        if (v) return v;
    }
    return NULL;
}

fx_reflect_str fx_reflect_type_suggest(const fx_reflect_type *t, const char *name, size_t len) {
    fx_reflect_str best = suggest_in(t->fields, sizeof *t->fields, t->field_count, name, len);
    if (!best.len) best = suggest_in(t->members, sizeof *t->members, t->member_count, name, len);
    if (!best.len) best = suggest_in(t->methods, sizeof *t->methods, t->method_count, name, len);
    return best;
}

#include "fluxion_reflect_value.inl"
#include "fluxion_reflect_path.inl"
#include "fluxion_reflect_walk.inl"
#include "fluxion_reflect_json.inl"
