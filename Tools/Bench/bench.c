/* SPDX-License-Identifier: BSL-1.0 */
/* Reflection as an editor and a save system use it, timed, on components
 * made here from a fixed seed.
 *
 *   zig build bench                          timings, printed
 *   zig build bench -- --out reflect.json    and written as fluxion-bench-v1
 *   zig build bench -- --only json           only the cases whose name has "json"
 *   zig build bench -- --rounds 15           more rounds (default 9, --quick 5)
 *
 * An inspector reading and writing fields by name and by path and walking
 * every field of a component; a console calling a method by name; a
 * registry looked up by name, by id and for a misspelt name; values hashed,
 * compared and diffed; and components written and read as JSON and CBOR.
 * The types are described with Zig's names for the primitives (f32, u16),
 * as a Zig program would describe them: nothing here is C's but the layout.
 * Each round repeats the operation until it has taken at least 30 ms; the
 * median and 95th percentile of the rounds are kept. */
#include "fluxion_reflect.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
# define WIN32_LEAN_AND_MEAN
# include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
# include <time.h>
static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
#endif

#define BATCH 1024
#define TEXT_BATCH 256
#define S(s) (s), strlen(s)
#define TRY(x)                                                                         \
    do {                                                                               \
        fx_reflect_status st_ = (x);                                                   \
        if (st_) {                                                                     \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, fx_reflect_status_name(st_)); \
            exit(1);                                                                   \
        }                                                                              \
    } while (0)

/* ------------------------------------------------------------------ the harness */

typedef struct result {
    const char *name;
    double median, p95;
    uint64_t bytes, items, iters;
} result;

static result results[64];
static int result_count, rounds = 9;
static const char *only;
static volatile double sink;
static volatile uint64_t sink_u;

typedef void (*bench_fn)(void *context);

static int by_value(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void run(const char *name, uint64_t bytes, uint64_t items, bench_fn f, void *context) {
    if (only && !strstr(name, only)) return;
    f(context);
    uint64_t reps = 1;
    for (;;) {
        uint64_t t = now_ns();
        for (uint64_t i = 0; i < reps; i++) f(context);
        uint64_t took = now_ns() - t;
        if (took >= 30000000 / 16) {
            reps = (reps * 30000000 + took - 1) / took;
            break;
        }
        reps *= 2;
    }
    double samples[64];
    for (int r = 0; r < rounds; r++) {
        uint64_t t = now_ns();
        for (uint64_t i = 0; i < reps; i++) f(context);
        samples[r] = (double)(now_ns() - t) / (double)reps;
    }
    qsort(samples, (size_t)rounds, sizeof *samples, by_value);
    int p95 = (rounds * 95 + 99) / 100 - 1;
    result r = {name, samples[rounds / 2], samples[p95 < rounds - 1 ? p95 : rounds - 1], bytes, items, reps * (uint64_t)rounds};
    results[result_count++] = r;
    printf("%-44s%9.3f us%9.3f us%8.1f%%", name, r.median / 1e3, r.p95 / 1e3, 100 * (r.p95 - r.median) / r.median);
    if (bytes) printf("%8.2f GB/s\n", (double)bytes / r.median);
    else if (items > 1) printf("%8.2f ns/item\n", r.median / (double)items);
    else printf("%8.2f Mop/s\n", 1e3 / r.median);
    fflush(stdout);
}

static void write_json(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "{\"schema\": \"fluxion-bench-v1\", \"lib\": \"reflect\", \"machine\": {\"arch\": \"%s\", \"os\": \"%s\"}, \"optimize\": \"fast\", \"rounds\": %d,\n \"results\": [\n",
#if defined(__x86_64__) || defined(_M_X64)
            "x86_64",
#elif defined(__aarch64__) || defined(_M_ARM64)
            "aarch64",
#else
            "other",
#endif
#if defined(_WIN32)
            "windows",
#else
            "posix",
#endif
            rounds);
    for (int k = 0; k < result_count; k++) {
        const result *r = &results[k];
        fprintf(f, "  {\"lib\": \"reflect\", \"case\": \"%s\", \"better\": \"lower\", \"ns_median\": %.0f, \"ns_p95\": %.0f, \"bytes\": %llu, \"iters\": %llu, \"extra\": {\"spread_pct\": %.2f, \"ns_per_op\": %.3f, \"ops_per_s\": %.1f",
                r->name, r->median, r->p95, (unsigned long long)r->bytes, (unsigned long long)r->iters, 100 * (r->p95 - r->median) / r->median, r->median,
                1e9 / r->median);
        if (r->bytes) fprintf(f, ", \"gb_per_s\": %.3f", (double)r->bytes / r->median);
        if (r->items > 1) fprintf(f, ", \"items\": %llu, \"ns_per_item\": %.3f, \"items_per_s\": %.1f", (unsigned long long)r->items, r->median / (double)r->items, 1e9 * (double)r->items / r->median);
        fprintf(f, "}}%s\n", k + 1 < result_count ? "," : "");
    }
    fprintf(f, " ]}\n");
    fclose(f);
    printf("wrote %s\n", path);
}

/* ------------------------------------------------------------------ the component */

typedef struct Vec3 {
    float x, y, z;
} Vec3;

typedef struct Item {
    fx_reflect_str name;
    uint16_t count;
    float weight;
} Item;

typedef struct Unit {
    fx_reflect_str name;
    float health;
    uint16_t armour;
    uint8_t team;
    Vec3 position, velocity;
    struct {
        uint32_t value;
        bool has;
    } target;
    bool alive;
    struct {
        Item *items;
        size_t count;
    } inventory;
} Unit;

typedef struct Tuning {
    float gain;
    int32_t offset;
    fx_reflect_str label;
} Tuning;

static void heal(void *context, void *const *args, void *result) {
    (void)context;
    Unit *u = args[0];
    float h = u->health + *(const float *)args[1];
    u->health = h < 200 ? h : 200;
    *(float *)result = u->health;
}

static fx_reflect_registry *registry;
static const fx_reflect_type *unit_type, *f32;

static void describe(void) {
    fx_reflect_registry *r;
    const fx_reflect_type *u16, *u32, *u8, *i32, *boolean, *string, *vec3, *item, *team, *target, *items;
    TRY(fx_reflect_registry_create(&r));
    TRY(fx_reflect_registry_define_scalar(r, "f32", FX_REFLECT_FLOAT, 32, false, &f32));
    TRY(fx_reflect_registry_define_scalar(r, "u8", FX_REFLECT_INT, 8, false, &u8));
    TRY(fx_reflect_registry_define_scalar(r, "u16", FX_REFLECT_INT, 16, false, &u16));
    TRY(fx_reflect_registry_define_scalar(r, "u32", FX_REFLECT_INT, 32, false, &u32));
    TRY(fx_reflect_registry_define_scalar(r, "i32", FX_REFLECT_INT, 32, true, &i32));
    TRY(fx_reflect_registry_define_scalar(r, "bool", FX_REFLECT_BOOL, 1, false, &boolean));
    TRY(fx_reflect_registry_define_string(r, "[]const u8", 0, 1, NULL, &string));

    fx_reflect_field_desc vec_fields[] = {FX_REFLECT_FIELD(Vec3, x, f32), FX_REFLECT_FIELD(Vec3, y, f32), FX_REFLECT_FIELD(Vec3, z, f32)};
    fx_reflect_record_desc vec = FX_REFLECT_RECORD(Vec3, "bench.Vec3", vec_fields);
    TRY(fx_reflect_registry_define_record(r, &vec, &vec3));
    fx_reflect_field_desc item_fields[] = {FX_REFLECT_FIELD(Item, name, string), FX_REFLECT_FIELD(Item, count, u16), FX_REFLECT_FIELD(Item, weight, f32)};
    fx_reflect_record_desc item_desc = FX_REFLECT_RECORD(Item, "bench.Item", item_fields);
    TRY(fx_reflect_registry_define_record(r, &item_desc, &item));
    fx_reflect_member_desc members[] = {{"red", 0, NULL, 0}, {"blue", 1, NULL, 0}, {"green", 2, NULL, 0}, {"neutral", 3, NULL, 0}};
    fx_reflect_enum_desc team_desc = {"bench.Team", u8, members, 4, false, false, NULL, 0};
    TRY(fx_reflect_registry_define_enum(r, &team_desc, &team));
    TRY(fx_reflect_registry_optional_of(r, u32, 0, 0, NULL, &target));
    TRY(fx_reflect_registry_list_of(r, item, 0, 0, NULL, &items));

    static const fx_reflect_str unit_name = {"unit", 4};
    static const float full = 100;
    static const uint8_t neutral = 3;
    static const bool alive = true;
    fx_reflect_field_desc fields[] = {
        FX_REFLECT_FIELD(Unit, name, string),   FX_REFLECT_FIELD(Unit, health, f32),   FX_REFLECT_FIELD(Unit, armour, u16),
        FX_REFLECT_FIELD(Unit, team, team),     FX_REFLECT_FIELD(Unit, position, vec3), FX_REFLECT_FIELD(Unit, velocity, vec3),
        FX_REFLECT_FIELD(Unit, target, target), FX_REFLECT_FIELD(Unit, alive, boolean), FX_REFLECT_FIELD(Unit, inventory, items),
    };
    fields[0].default_value = &unit_name, fields[1].default_value = &full, fields[3].default_value = &neutral, fields[7].default_value = &alive;
    const fx_reflect_type *params[] = {f32};
    fx_reflect_method_desc methods[] = {{"heal", params, NULL, NULL, 1, f32, heal, NULL, FX_REFLECT_TAKES_SELF, NULL, 0}};
    fx_reflect_record_desc unit = FX_REFLECT_RECORD(Unit, "bench.Unit", fields);
    unit.methods = methods, unit.method_count = 1;
    TRY(fx_reflect_registry_define_record(r, &unit, &unit_type));

    for (int k = 0; k < 4; k++) {
        char name[32];
        snprintf(name, sizeof name, "bench.Tuning%d", k);
        static const float one = 1;
        static int32_t offsets[4] = {0, 1, 2, 3};
        fx_reflect_field_desc tuning_fields[] = {FX_REFLECT_FIELD(Tuning, gain, f32), FX_REFLECT_FIELD(Tuning, offset, i32), FX_REFLECT_FIELD(Tuning, label, string)};
        tuning_fields[0].default_value = &one, tuning_fields[1].default_value = &offsets[k];
        fx_reflect_record_desc tuning = FX_REFLECT_RECORD(Tuning, name, tuning_fields);
        TRY(fx_reflect_registry_define_record(r, &tuning, NULL));
    }
    registry = r;
}

static uint64_t rng = 0x5eed4ef1;
static uint64_t next(void) {
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    return rng;
}
static float random_float(void) { return (float)(next() >> 40) / (float)(1u << 24); }

static Unit units[BATCH], copies[BATCH], scratch_units[TEXT_BATCH];

static void make_units(void) {
    static const char *const names[] = {"rope", "torch", "potion", "arrow", "bread", "key"};
    static char unit_names[BATCH][16];
    for (int k = 0; k < BATCH; k++) {
        Unit *u = &units[k];
        size_t n = 2 + next() % 4;
        Item *inventory = malloc(n * sizeof *inventory);
        for (size_t i = 0; i < n; i++) {
            const char *name = names[next() % 6];
            inventory[i] = (Item){{name, strlen(name)}, (uint16_t)(1 + next() % 99), random_float() * 10};
        }
        snprintf(unit_names[k], sizeof unit_names[k], "unit_%d", k);
        *u = (Unit){{unit_names[k], strlen(unit_names[k])},
                    random_float() * 200,
                    (uint16_t)(next() % 50),
                    (uint8_t)(next() % 4),
                    {random_float() * 100, random_float() * 10, random_float() * 100},
                    {random_float(), 0, random_float()},
                    {(uint32_t)next(), next() & 1},
                    next() % 10 != 0,
                    {inventory, n}};
        if (!u->target.has) u->target.value = 0;
    }
    memcpy(copies, units, sizeof units);
}

/* ------------------------------------------------------------------ the cases */

static void field_read(void *context) {
    (void)context;
    double sum = 0, d;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]), f;
        fx_reflect_value_field(&v, S("health"), &f);
        fx_reflect_value_get_f64(&f, &d);
        sum += d;
    }
    sink = sum;
}

static void field_set(void *context) {
    (void)context;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]), f;
        fx_reflect_value_field(&v, S("health"), &f);
        fx_reflect_value_set_f64(&f, (float)(k % 200));
    }
    sink = units[BATCH - 1].health;
}

static void path_read(void *context) {
    const char *path = context;
    double sum = 0, d;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]), f;
        fx_reflect_value_path(&v, path, strlen(path), &f);
        fx_reflect_value_get_f64(&f, &d);
        sum += d;
    }
    sink = sum;
}

static void compiled_read(void *context) {
    const fx_reflect_path *path = context;
    double sum = 0, d;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]), f;
        fx_reflect_path_follow(path, &v, &f);
        fx_reflect_value_get_f64(&f, &d);
        sum += d;
    }
    sink = sum;
}

static void inspector_walk(void *context) {
    (void)context;
    double sum = 0;
    size_t n = fx_reflect_type_field_count(unit_type);
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]), f;
        for (size_t i = 0; i < n; i++) {
            const fx_reflect_field *field = fx_reflect_type_field_at(unit_type, i);
            double d = 0;
            fx_reflect_value_field(&v, field->name.ptr, field->name.len, &f);
            if (fx_reflect_value_get_f64(&f, &d)) d = 0;
            sum += d;
        }
    }
    sink = sum;
}

static void call_method(void *context) {
    (void)context;
    float amount = 0.5f, healed = 0;
    fx_reflect_value arg = fx_reflect_value_of(f32, &amount), out = fx_reflect_value_of(f32, &healed);
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]);
        fx_reflect_value_call(&v, S("heal"), &arg, 1, &out);
    }
    sink = healed;
}

static void hash_all(void *context) {
    (void)context;
    uint64_t h = 0;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]);
        h ^= fx_reflect_value_hash(&v);
    }
    sink_u = h;
}

static void eql_all(void *context) {
    (void)context;
    size_t equal = 0;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value a = fx_reflect_value_of(unit_type, &units[k]), b = fx_reflect_value_of(unit_type, &copies[k]);
        equal += fx_reflect_value_eql(&a, &b);
    }
    sink_u = equal;
}

static void diff_all(void *context) {
    (void)context;
    size_t found = 0;
    for (int k = 0; k < BATCH; k++) {
        fx_reflect_value a = fx_reflect_value_of(unit_type, &units[k]), b = fx_reflect_value_of(unit_type, &units[(k + 1) % BATCH]);
        found += fx_reflect_value_diff(&a, &b, NULL, NULL);
    }
    sink_u = found;
}

static const char *const lookups[] = {"bench.Unit", "bench.Tuning1", "bench.Tuning3", "f32", "u16"};
static size_t lookup_lens[5];

static void find_by_name(void *context) {
    (void)context;
    size_t found = 0;
    for (int k = 0; k < BATCH; k++) found += fx_reflect_registry_find(registry, lookups[k % 5], lookup_lens[k % 5]) != NULL;
    sink_u = found;
}

static void find_by_id(void *context) {
    uint64_t id = *(const uint64_t *)context;
    size_t found = 0;
    for (int k = 0; k < BATCH; k++) found += fx_reflect_registry_find_id(registry, id) != NULL;
    sink_u = found;
}

static void suggest(void *context) {
    (void)context;
    sink_u = fx_reflect_registry_suggest(registry, S("bench.Unti")).len;
}

typedef struct texts {
    char *text[TEXT_BATCH];
    size_t len[TEXT_BATCH];
    fx_reflect_json_options options;
} texts;

static void stringify(void *context) {
    const texts *t = context;
    char buffer[1024];
    for (int k = 0; k < TEXT_BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]);
        size_t n;
        fx_reflect_value_to_json(&v, &t->options, buffer, sizeof buffer, &n);
        /* As a caller keeping it would: a copy of its own. */
        char *kept = malloc(n);
        memcpy(kept, buffer, n);
        sink_u = (uint64_t)kept[n / 2];
        free(kept);
    }
}

static void parse(void *context) {
    const texts *t = context;
    fx_reflect_arena *arena;
    fx_reflect_arena_create(&arena);
    for (int k = 0; k < TEXT_BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &scratch_units[k]);
        fx_reflect_value_from_json(&v, t->text[k], t->len[k], &t->options, arena);
    }
    sink = scratch_units[TEXT_BATCH - 1].health;
    fx_reflect_arena_destroy(arena);
}

static uint64_t make_texts(texts *t) {
    uint64_t bytes = 0;
    for (int k = 0; k < TEXT_BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &units[k]);
        size_t n;
        fx_reflect_value_to_json(&v, &t->options, NULL, 0, &n);
        t->text[k] = malloc(n + 1);
        TRY(fx_reflect_value_to_json(&v, &t->options, t->text[k], n + 1, &n));
        t->len[k] = n;
        bytes += n;
    }
    /* Read back, the same component. */
    fx_reflect_arena *arena;
    TRY(fx_reflect_arena_create(&arena));
    for (int k = 0; k < TEXT_BATCH; k++) {
        fx_reflect_value v = fx_reflect_value_of(unit_type, &scratch_units[k]), w = fx_reflect_value_of(unit_type, &units[k]);
        TRY(fx_reflect_value_from_json(&v, t->text[k], t->len[k], &t->options, arena));
        if (!fx_reflect_value_eql(&v, &w)) fprintf(stderr, "unit %d does not read back the same\n", k), exit(1);
    }
    fx_reflect_arena_destroy(arena);
    return bytes;
}

int main(int argc, char **argv) {
    const char *out_path = NULL;
    for (int i = 1; i < argc; i++) {
        const char *value = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(argv[i], "--out")) out_path = value, i++;
        else if (!strcmp(argv[i], "--only")) only = value, i++;
        else if (!strcmp(argv[i], "--rounds")) rounds = atoi(value), i++;
        else if (!strcmp(argv[i], "--quick")) rounds = 5;
        else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (rounds < 1) rounds = 1;
    if (rounds > 64) rounds = 64;
    describe();
    make_units();
    for (int k = 0; k < 5; k++) lookup_lens[k] = strlen(lookups[k]);
    printf("%-44s%12s%12s%9s%12s\n", "case", "median", "p95", "spread", "throughput");

    run("value-field-by-name-read-x1024", 0, BATCH, field_read, NULL);
    run("value-field-by-name-set-float-x1024", 0, BATCH, field_set, NULL);
    run("value-path-nested-read-x1024", 0, BATCH, path_read, "position.y");
    run("value-path-slice-item-read-x1024", 0, BATCH, path_read, "inventory[1].weight");
    fx_reflect_path *compiled;
    TRY(fx_reflect_path_compile(unit_type, S("inventory[1].weight"), &compiled));
    run("path-compiled-slice-item-read-x1024", 0, BATCH, compiled_read, compiled);
    run("inspector-walk-all-fields-x1024", 0, BATCH, inspector_walk, NULL);
    run("value-call-method-by-name-x1024", 0, BATCH, call_method, NULL);
    run("value-hash-x1024", 0, BATCH, hash_all, NULL);
    run("value-eql-x1024", 0, BATCH, eql_all, NULL);
    run("value-diff-x1024", 0, BATCH, diff_all, NULL);

    uint64_t id = fx_reflect_type_id(unit_type);
    run("registry-find-by-name-x1024", 0, BATCH, find_by_name, NULL);
    run("registry-find-by-id-x1024", 0, BATCH, find_by_id, &id);
    run("registry-suggest-typo", 0, 1, suggest, NULL);

    static texts json, cbor;
    cbor.options.cbor = true;
    uint64_t json_bytes = make_texts(&json), cbor_bytes = make_texts(&cbor);
    run("json-stringify-x256", json_bytes, TEXT_BATCH, stringify, &json);
    run("json-parse-x256", json_bytes, TEXT_BATCH, parse, &json);
    run("cbor-write-x256", cbor_bytes, TEXT_BATCH, stringify, &cbor);
    run("cbor-read-x256", cbor_bytes, TEXT_BATCH, parse, &cbor);
    fx_reflect_path_destroy(compiled);
    fx_reflect_registry_destroy(registry);
    if (out_path) write_json(out_path);
    return 0;
}
