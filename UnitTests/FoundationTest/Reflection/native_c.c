/* SPDX-License-Identifier: BSL-1.0 */
/* The C API from C: a game's types described at run time, then read,
 * written, walked, compared, converted, called and sent through JSON. */
#include "fluxion_reflect.h"
#include "fluxion_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define S(s) (s), strlen(s)
#define OK(call) FX_CHECK((call) == FX_REFLECT_OK)

typedef struct Vec3 {
    float x, y, z;
} Vec3;

typedef struct Item {
    fx_reflect_str name;
    uint16_t count;
    float weight;
} Item;

typedef enum Team { RED, BLUE, GREEN, NEUTRAL } Team;

typedef struct OptU32 {
    uint32_t value;
    bool has;
} OptU32;

typedef struct Items {
    Item *items;
    size_t count;
} Items;

typedef struct Unit {
    fx_reflect_str name;
    float health;
    uint16_t armour;
    uint8_t team;
    Vec3 position, velocity;
    OptU32 target;
    bool alive;
    Items inventory;
    /* bit fields by hand: level in bits 0-4, rank in bits 5-7 */
    uint8_t packed;
} Unit;

/* A map of short names to ints, held its own way. */
typedef struct Stat {
    fx_reflect_str key;
    int32_t value;
} Stat;
typedef struct Stats {
    Stat entries[8];
    size_t count;
} Stats;

static size_t stats_count(const void *m) { return ((const Stats *)m)->count; }
static bool stats_next(const void *m, size_t *at, const void **key, void **value) {
    Stats *s = (Stats *)m;
    if (*at >= s->count) return false;
    *key = &s->entries[*at].key;
    *value = &s->entries[(*at)++].value;
    return true;
}
static void *stats_find(const void *m, const void *key) {
    Stats *s = (Stats *)m;
    const fx_reflect_str *k = key;
    for (size_t i = 0; i < s->count; i++)
        if (s->entries[i].key.len == k->len && !memcmp(s->entries[i].key.ptr, k->ptr, k->len)) return &s->entries[i].value;
    return NULL;
}
static fx_reflect_status stats_insert(void *m, const void *key, fx_reflect_arena *arena, void **value) {
    (void)arena;
    Stats *s = m;
    if (s->count == 8) return FX_REFLECT_OUT_OF_MEMORY;
    s->entries[s->count].key = *(const fx_reflect_str *)key;
    *value = &s->entries[s->count++].value;
    return FX_REFLECT_OK;
}
static bool stats_remove(void *m, const void *key) {
    Stats *s = m;
    int32_t *v = stats_find(m, key);
    if (!v) return false;
    size_t i = (size_t)((Stat *)((char *)v - offsetof(Stat, value)) - s->entries);
    s->entries[i] = s->entries[--s->count];
    return true;
}
static const fx_reflect_map_ops stats_ops = {stats_count, stats_next, stats_find, stats_insert, stats_remove};

/* A shape: a tagged union. */
typedef struct Shape {
    uint8_t tag;
    union {
        float radius;
        Vec3 box;
    };
} Shape;

static void heal(void *context, void *const *args, void *result) {
    (void)context;
    Unit *u = args[0];
    float amount = *(const float *)args[1];
    u->health = u->health + amount < 200 ? u->health + amount : 200;
    *(float *)result = u->health;
}

static void add(void *context, void *const *args, void *result) {
    *(int32_t *)result = *(const int32_t *)args[0] + *(const int32_t *)args[1] + (int32_t)(intptr_t)context;
}

/* A property: speed, read from the velocity. */
static void get_speed(void *context, const void *object, void *out) {
    (void)context;
    const Unit *u = object;
    *(float *)out = sqrtf(u->velocity.x * u->velocity.x + u->velocity.y * u->velocity.y + u->velocity.z * u->velocity.z);
}

typedef struct Game {
    fx_reflect_registry *r;
    const fx_reflect_type *f32, *u8, *u16, *u32, *i32, *boolean, *string, *vec3, *item, *team, *unit, *stats, *shape, *range;
} Game;

typedef struct Range {
    float min, max;
} Range;

static Game game;
static int drops;

static void drop_unit(void *context, void *value) {
    (void)context, (void)value;
    drops++;
}

static void define_game(void) {
    Game *g = &game;
    OK(fx_reflect_registry_create(&g->r));
    OK(fx_reflect_registry_add_c_types(g->r));
    fx_reflect_registry *r = g->r;
    g->f32 = fx_reflect_registry_find(r, S("float"));
    g->u8 = fx_reflect_registry_find(r, S("uint8_t"));
    g->u16 = fx_reflect_registry_find(r, S("uint16_t"));
    g->u32 = fx_reflect_registry_find(r, S("uint32_t"));
    g->i32 = fx_reflect_registry_find(r, S("int"));
    g->boolean = fx_reflect_registry_find(r, S("bool"));
    g->string = fx_reflect_registry_find(r, S("string"));
    FX_REQUIRE(g->f32 && g->u8 && g->u16 && g->u32 && g->i32 && g->boolean && g->string);
    FX_CHECK(g->i32 == fx_reflect_registry_find(r, S("int32_t")));

    fx_reflect_field_desc range_fields[] = {FX_REFLECT_FIELD(Range, min, g->f32), FX_REFLECT_FIELD(Range, max, g->f32)};
    fx_reflect_record_desc range = FX_REFLECT_RECORD(Range, "game.Range", range_fields);
    OK(fx_reflect_registry_define_record(r, &range, &g->range));

    fx_reflect_field_desc vec_fields[] = {FX_REFLECT_FIELD(Vec3, x, g->f32), FX_REFLECT_FIELD(Vec3, y, g->f32), FX_REFLECT_FIELD(Vec3, z, g->f32)};
    fx_reflect_record_desc vec = FX_REFLECT_RECORD(Vec3, "game.Vec3", vec_fields);
    OK(fx_reflect_registry_define_record(r, &vec, &g->vec3));

    static const Range weight_range = {0, 50};
    fx_reflect_attribute weight_attributes[] = {{g->range, &weight_range}};
    fx_reflect_field_desc item_fields[] = {FX_REFLECT_FIELD(Item, name, g->string), FX_REFLECT_FIELD(Item, count, g->u16),
                                           FX_REFLECT_FIELD(Item, weight, g->f32)};
    item_fields[2].attributes = weight_attributes, item_fields[2].attribute_count = 1;
    static const uint16_t one = 1;
    item_fields[1].default_value = &one;
    fx_reflect_record_desc item = FX_REFLECT_RECORD(Item, "game.Item", item_fields);
    OK(fx_reflect_registry_define_record(r, &item, &g->item));

    fx_reflect_member_desc members[] = {{"red", RED, NULL, 0}, {"blue", BLUE, NULL, 0}, {"green", GREEN, NULL, 0}, {"neutral", NEUTRAL, NULL, 0}};
    fx_reflect_enum_desc team = {"game.Team", g->u8, members, 4, false, false, NULL, 0};
    OK(fx_reflect_registry_define_enum(r, &team, &g->team));

    const fx_reflect_type *opt_u32, *items;
    OK(fx_reflect_registry_optional_of(r, g->u32, 0, 0, NULL, &opt_u32));
    FX_CHECK(fx_reflect_type_size(opt_u32) == sizeof(OptU32));
    OK(fx_reflect_registry_list_of(r, g->item, 0, 0, NULL, &items));
    const fx_reflect_type *again;
    OK(fx_reflect_registry_list_of(r, g->item, 0, 0, NULL, &again));
    FX_CHECK(again == items);
    FX_CHECK(fx_reflect_registry_find(r, S("list<game.Item>")) == items);

    static const float full = 100;
    static const fx_reflect_str unit_name = {"unit", 4};
    static const uint8_t neutral = NEUTRAL;
    static const bool alive = true;
    fx_reflect_field_desc unit_fields[] = {
        FX_REFLECT_FIELD(Unit, name, g->string),       FX_REFLECT_FIELD(Unit, health, g->f32),     FX_REFLECT_FIELD(Unit, armour, g->u16),
        FX_REFLECT_FIELD(Unit, team, g->team),         FX_REFLECT_FIELD(Unit, position, g->vec3),  FX_REFLECT_FIELD(Unit, velocity, g->vec3),
        FX_REFLECT_FIELD(Unit, target, opt_u32),       FX_REFLECT_FIELD(Unit, alive, g->boolean),  FX_REFLECT_FIELD(Unit, inventory, items),
        FX_REFLECT_FIELD(Unit, packed, g->u8),         FX_REFLECT_FIELD(Unit, packed, g->u8),      FX_REFLECT_FIELD(Unit, packed, g->f32),
    };
    unit_fields[0].default_value = &unit_name;
    unit_fields[1].default_value = &full;
    unit_fields[3].default_value = &neutral;
    unit_fields[7].default_value = &alive;
    unit_fields[9].name = "level", unit_fields[9].bit_offset = 0, unit_fields[9].bit_size = 5;
    unit_fields[10].name = "rank", unit_fields[10].bit_offset = 5, unit_fields[10].bit_size = 3;
    unit_fields[11].name = "speed", unit_fields[11].get = get_speed;
    const fx_reflect_type *heal_params[] = {g->f32};
    const char *heal_names[] = {"amount"};
    static const float ten = 10;
    const void *heal_defaults[] = {&ten};
    fx_reflect_method_desc methods[] = {{"heal", heal_params, heal_names, heal_defaults, 1, g->f32, heal, NULL, FX_REFLECT_TAKES_SELF, NULL, 0}};
    fx_reflect_record_desc unit = FX_REFLECT_RECORD(Unit, "game.Unit", unit_fields);
    unit.methods = methods, unit.method_count = 1, unit.drop = drop_unit;
    OK(fx_reflect_registry_define_record(r, &unit, &g->unit));

    OK(fx_reflect_registry_map_of(r, g->string, g->i32, sizeof(Stats), _Alignof(Stats), &stats_ops, &g->stats));

    fx_reflect_arm_desc arms[] = {{"circle", g->f32, 0, NULL, 0}, {"box", g->vec3, 1, NULL, 0}, {"none", NULL, 2, NULL, 0}};
    fx_reflect_variant_desc shape = {"game.Shape", sizeof(Shape), _Alignof(Shape), g->u8, offsetof(Shape, tag), offsetof(Shape, radius), arms, 3,
                                     NULL, NULL, 0};
    OK(fx_reflect_registry_define_variant(r, &shape, &g->shape));
}

static Item inventory[3];

static Unit make_unit(void) {
    Unit u;
    memcpy(&u, fx_reflect_type_default(game.unit), sizeof u);
    inventory[0] = (Item){{"rope", 4}, 2, 1.5f};
    inventory[1] = (Item){{"torch", 5}, 3, 0.5f};
    inventory[2] = (Item){{"key", 3}, 1, 0.25f};
    u.inventory = (Items){inventory, 3};
    u.position = (Vec3){1, 2, 3};
    u.velocity = (Vec3){3, 0, 4};
    return u;
}

static void test_registry(void) {
    fx_reflect_registry *r = game.r;
    FX_CHECK(fx_reflect_registry_find(r, S("game.Unit")) == game.unit);
    FX_CHECK(fx_reflect_registry_find_id(r, fx_reflect_type_id(game.unit)) == game.unit);
    FX_CHECK(fx_reflect_registry_find(r, S("game.Nope")) == NULL);
    fx_reflect_str near = fx_reflect_registry_suggest(r, S("game.Unti"));
    FX_CHECK(near.len == 9 && !memcmp(near.ptr, "game.Unit", 9));
    FX_CHECK(fx_reflect_registry_define_record(r, &(fx_reflect_record_desc){"game.Unit", 4, 4, NULL, NULL, 0, NULL, 0, NULL, 0, NULL, NULL, NULL},
                                               NULL) == FX_REFLECT_NAME_TAKEN);
    fx_reflect_field_desc bad[] = {{"x", game.f32, 6, 0, 0, 0, NULL, NULL, NULL, NULL, NULL, 0}};
    FX_CHECK(fx_reflect_registry_define_record(r, &(fx_reflect_record_desc){"game.Bad", 8, 4, NULL, bad, 1, NULL, 0, NULL, 0, NULL, NULL, NULL},
                                               NULL) == FX_REFLECT_INVALID_LAYOUT);
    bad[0].type = NULL;
    FX_CHECK(fx_reflect_registry_define_record(r, &(fx_reflect_record_desc){"game.Bad", 8, 4, NULL, bad, 1, NULL, 0, NULL, 0, NULL, NULL, NULL},
                                               NULL) == FX_REFLECT_UNKNOWN_TYPE);
    FX_CHECK(fx_reflect_type_field_count(game.unit) == 12);
    FX_CHECK(fx_reflect_type_field_index(game.unit, S("armour")) == 2);
    const fx_reflect_field *weight = fx_reflect_type_field_at(game.item, 2);
    const Range *range = fx_reflect_attribute_find(weight->attributes, weight->attribute_count, game.range);
    FX_CHECK(range && range->max == 50);
    fx_reflect_str field = fx_reflect_type_suggest(game.unit, S("helth"));
    FX_CHECK(field.len == 6 && !memcmp(field.ptr, "health", 6));

    char text[512];
    size_t n = fx_reflect_type_describe(game.item, text, sizeof text);
    FX_CHECK(n == strlen("struct{name:[]u8,count:u16,weight:f32}") && !strcmp(text, "struct{name:[]u8,count:u16,weight:f32}"));
    fx_reflect_type_describe(game.team, text, sizeof text);
    FX_CHECK(!strcmp(text, "enum(u8){red,blue,green,neutral}"));
    FX_CHECK(fx_reflect_type_fingerprint(game.item) != 0 && fx_reflect_type_fingerprint(game.item) != fx_reflect_type_fingerprint(game.vec3));
}

static void test_values(void) {
    Unit u = make_unit();
    fx_reflect_value v = fx_reflect_value_of(game.unit, &u), f;
    double d;
    int64_t i;
    fx_reflect_str s;
    FX_CHECK(u.health == 100 && u.alive && u.team == NEUTRAL && u.name.len == 4);

    OK(fx_reflect_value_field(&v, S("health"), &f));
    OK(fx_reflect_value_get_f64(&f, &d));
    FX_CHECK(d == 100);
    OK(fx_reflect_value_set_f64(&f, 150.5));
    FX_CHECK(u.health == 150.5f);
    FX_CHECK(fx_reflect_value_field(&v, S("helth"), &f) == FX_REFLECT_NO_SUCH_FIELD);

    OK(fx_reflect_value_field(&v, S("armour"), &f));
    FX_CHECK(fx_reflect_value_set_i64(&f, 70000) == FX_REFLECT_OUT_OF_RANGE);
    FX_CHECK(fx_reflect_value_set_f64(&f, 1.5) == FX_REFLECT_OUT_OF_RANGE);
    OK(fx_reflect_value_set_f64(&f, 12));
    FX_CHECK(u.armour == 12);
    OK(fx_reflect_value_set_string(&f, S("0x20"), NULL));
    FX_CHECK(u.armour == 32);

    OK(fx_reflect_value_field(&v, S("team"), &f));
    OK(fx_reflect_value_get_string(&f, &s));
    FX_CHECK(s.len == 7 && !memcmp(s.ptr, "neutral", 7));
    OK(fx_reflect_value_set_string(&f, S("blue"), NULL));
    FX_CHECK(u.team == BLUE);
    FX_CHECK(fx_reflect_value_set_i64(&f, 9) == FX_REFLECT_OUT_OF_RANGE);
    FX_CHECK(fx_reflect_value_set_string(&f, S("purple"), NULL) == FX_REFLECT_NO_SUCH_MEMBER);

    /* Bit fields and a property. */
    OK(fx_reflect_value_field(&v, S("level"), &f));
    OK(fx_reflect_value_set_i64(&f, 17));
    FX_CHECK(fx_reflect_value_set_i64(&f, 40) == FX_REFLECT_OUT_OF_RANGE);
    OK(fx_reflect_value_field(&v, S("rank"), &f));
    OK(fx_reflect_value_set_i64(&f, 5));
    FX_CHECK(u.packed == (17 | 5 << 5));
    OK(fx_reflect_value_get_i64(&f, &i));
    FX_CHECK(i == 5);
    OK(fx_reflect_value_field(&v, S("speed"), &f));
    OK(fx_reflect_value_get_f64(&f, &d));
    FX_CHECK(d == 5);
    FX_CHECK(fx_reflect_value_set_f64(&f, 1) == FX_REFLECT_READ_ONLY);

    /* The optional, the list. */
    OK(fx_reflect_value_field(&v, S("target"), &f));
    FX_CHECK(fx_reflect_value_is_null(&f));
    fx_reflect_value payload;
    FX_CHECK(fx_reflect_value_unwrap(&f, &payload) == FX_REFLECT_NULL);
    OK(fx_reflect_value_unwrap_or_init(&f, &payload));
    OK(fx_reflect_value_set_u64(&payload, 7));
    FX_CHECK(u.target.has && u.target.value == 7);
    OK(fx_reflect_value_set_null(&f));
    FX_CHECK(!u.target.has);

    size_t n;
    OK(fx_reflect_value_field(&v, S("inventory"), &f));
    OK(fx_reflect_value_len(&f, &n));
    FX_CHECK(n == 3);
    fx_reflect_value item;
    OK(fx_reflect_value_index(&f, 1, &item));
    FX_CHECK(fx_reflect_value_index(&f, 3, &item) == FX_REFLECT_INDEX_OUT_OF_BOUNDS);
    fx_reflect_arena *arena;
    OK(fx_reflect_arena_create(&arena));
    OK(fx_reflect_value_resize(&f, 5, arena));
    FX_CHECK(u.inventory.count == 5 && u.inventory.items[4].count == 1 && u.inventory.items[1].count == 3);
    OK(fx_reflect_value_index(&f, 4, &item));
    fx_reflect_value name;
    OK(fx_reflect_value_field(&item, S("name"), &name));
    OK(fx_reflect_value_set_string(&name, S("lamp"), arena));
    FX_CHECK(u.inventory.items[4].name.len == 4 && !memcmp(u.inventory.items[4].name.ptr, "lamp", 4));

    /* Read-only, through a const value. */
    fx_reflect_value ro = fx_reflect_value_of_const(game.unit, &u);
    OK(fx_reflect_value_field(&ro, S("health"), &f));
    FX_CHECK(fx_reflect_value_set_f64(&f, 1) == FX_REFLECT_READ_ONLY);

    /* A value on the heap, and its drop. */
    fx_reflect_value made;
    OK(fx_reflect_value_create(game.unit, &made));
    FX_CHECK(((Unit *)made.ptr)->health == 100 && ((Unit *)made.ptr)->alive);
    fx_reflect_value_destroy(&made);
    FX_CHECK(drops == 1);
    fx_reflect_arena_destroy(arena);
}

static void test_paths(void) {
    Unit u = make_unit();
    fx_reflect_value v = fx_reflect_value_of(game.unit, &u), f;
    double d;
    OK(fx_reflect_value_path(&v, S("position.y"), &f));
    OK(fx_reflect_value_get_f64(&f, &d));
    FX_CHECK(d == 2);
    OK(fx_reflect_value_path(&v, S("inventory[1].weight"), &f));
    OK(fx_reflect_value_get_f64(&f, &d));
    FX_CHECK(d == 0.5);
    FX_CHECK(fx_reflect_value_path(&v, S("inventory[9].weight"), &f) == FX_REFLECT_INDEX_OUT_OF_BOUNDS);
    FX_CHECK(fx_reflect_value_path(&v, S("target"), &f) == FX_REFLECT_OK);
    FX_CHECK(fx_reflect_value_path(&v, S("position.w"), &f) == FX_REFLECT_NO_SUCH_FIELD);
    FX_CHECK(fx_reflect_value_path(&v, S("position..x"), &f) == FX_REFLECT_SYNTAX);
    FX_CHECK(fx_reflect_value_path(&v, S("speed.x"), &f) == FX_REFLECT_UNSUPPORTED);

    char why[256];
    fx_reflect_value_explain_path(&v, S("position.w"), why, sizeof why);
    FX_CHECK(strstr(why, "no field \"w\"") != NULL);
    fx_reflect_value_explain_path(&v, S("helth"), why, sizeof why);
    FX_CHECK(strstr(why, "did you mean \"health\"") != NULL);
    fx_reflect_value_explain_path(&v, S("inventory[7].count"), why, sizeof why);
    FX_CHECK(strstr(why, "inventory[7]: index 7, but it holds 3") != NULL);
    FX_CHECK(fx_reflect_value_explain_path(&v, S("inventory[2].count"), why, sizeof why) == 0);

    fx_reflect_path *path;
    OK(fx_reflect_path_compile(game.unit, S("inventory[2].count"), &path));
    FX_CHECK(fx_reflect_path_type(path) == game.u16);
    OK(fx_reflect_path_follow(path, &v, &f));
    int64_t i;
    OK(fx_reflect_value_get_i64(&f, &i));
    FX_CHECK(i == 1);
    fx_reflect_path_destroy(path);

    /* Map keys, and a variant's arms. */
    Stats stats = {{{{"hp", 2}, 10}, {{"mp", 2}, 4}}, 2};
    fx_reflect_value m = fx_reflect_value_of(game.stats, &stats);
    OK(fx_reflect_value_path(&m, S("[\"mp\"]"), &f));
    OK(fx_reflect_value_get_i64(&f, &i));
    FX_CHECK(i == 4);
    OK(fx_reflect_value_path(&m, S("[hp]"), &f));
    FX_CHECK(fx_reflect_value_path(&m, S("[xp]"), &f) == FX_REFLECT_NO_SUCH_KEY);

    Shape shape = {1, {.box = {1, 2, 3}}};
    fx_reflect_value sv = fx_reflect_value_of(game.shape, &shape);
    OK(fx_reflect_value_path(&sv, S("box.z"), &f));
    OK(fx_reflect_value_get_f64(&f, &d));
    FX_CHECK(d == 3);
    FX_CHECK(fx_reflect_value_path(&sv, S("circle"), &f) == FX_REFLECT_INACTIVE_ARM);
    FX_CHECK(strcmp(fx_reflect_value_active(&sv)->name.ptr, "box") == 0);
    fx_reflect_value p;
    OK(fx_reflect_value_activate(&sv, S("circle"), &p));
    OK(fx_reflect_value_set_f64(&p, 2.5));
    FX_CHECK(shape.tag == 0 && shape.radius == 2.5f);
}

static void test_maps(void) {
    Stats stats = {{{{"hp", 2}, 10}}, 1};
    fx_reflect_value m = fx_reflect_value_of(game.stats, &stats), item, key;
    fx_reflect_str k = {"mp", 2};
    fx_reflect_value kv = fx_reflect_value_of(game.string, &k);
    OK(fx_reflect_value_insert(&m, &kv, NULL, &item));
    OK(fx_reflect_value_set_i64(&item, 3));
    FX_CHECK(stats.count == 2 && stats.entries[1].value == 3);
    size_t at = 0, n = 0;
    while (fx_reflect_value_next(&m, &at, &key, &item) == FX_REFLECT_OK) n++;
    FX_CHECK(n == 2);
    OK(fx_reflect_value_remove(&m, &kv));
    FX_CHECK(stats.count == 1);
    FX_CHECK(fx_reflect_value_lookup(&m, &kv, &item) == FX_REFLECT_NO_SUCH_KEY);
}

static bool count_diff(void *context, const char *path, size_t len, const fx_reflect_value *a, const fx_reflect_value *b) {
    (void)a, (void)b;
    char *out = context;
    strncat(out, path, len);
    strcat(out, ";");
    return true;
}

typedef struct tally {
    int enters, leaves, leaves_seen, fields;
} tally;
static bool on_enter(void *c, const fx_reflect_value *v) { (void)v; return ((tally *)c)->enters++, true; }
static void on_leave(void *c, const fx_reflect_value *v) { (void)v; ((tally *)c)->leaves++; }
static void on_field(void *c, const fx_reflect_field *f) { (void)f; ((tally *)c)->fields++; }
static void on_leaf(void *c, const fx_reflect_value *v) { (void)v; ((tally *)c)->leaves_seen++; }

static void test_walks(void) {
    Unit a = make_unit(), b = a;
    fx_reflect_value va = fx_reflect_value_of(game.unit, &a), vb = fx_reflect_value_of(game.unit, &b);
    FX_CHECK(fx_reflect_value_eql(&va, &vb));
    FX_CHECK(fx_reflect_value_hash(&va) == fx_reflect_value_hash(&vb));
    Item other[3];
    memcpy(other, inventory, sizeof other);
    char rope[] = "rope";
    other[0].name.ptr = rope; /* another pointer, the same text */
    b.inventory.items = other;
    FX_CHECK(fx_reflect_value_eql(&va, &vb));
    FX_CHECK(fx_reflect_value_hash(&va) == fx_reflect_value_hash(&vb));
    other[1].count = 9;
    b.position.y = 7;
    FX_CHECK(!fx_reflect_value_eql(&va, &vb));
    FX_CHECK(fx_reflect_value_hash(&va) != fx_reflect_value_hash(&vb));
    char paths[256] = "";
    FX_CHECK(fx_reflect_value_diff(&va, &vb, count_diff, paths) == 2);
    FX_CHECK(!strcmp(paths, "position.y;inventory[1].count;"));

    tally t = {0};
    fx_reflect_visitor visitor = {on_enter, on_leave, on_field, NULL, on_leaf, &t};
    fx_reflect_value_visit(&va, &visitor);
    /* the unit, two vectors, the list and its three items */
    FX_CHECK(t.enters == 7 && t.leaves == 7);
    FX_CHECK(t.fields == 12 + 3 + 3 + 3 * 3);
}

/* Last year's unit: health was an int, team a string, no armour, a field since gone. */
typedef struct OldUnit {
    fx_reflect_str name;
    int32_t health;
    fx_reflect_str team;
    double old;
    Vec3 position;
} OldUnit;

static void test_convert(void) {
    const fx_reflect_type *old;
    fx_reflect_field_desc fields[] = {FX_REFLECT_FIELD(OldUnit, name, game.string), FX_REFLECT_FIELD(OldUnit, health, game.i32),
                                      FX_REFLECT_FIELD(OldUnit, team, game.string), FX_REFLECT_FIELD(OldUnit, old, game.f32),
                                      FX_REFLECT_FIELD(OldUnit, position, game.vec3)};
    fields[3].type = fx_reflect_registry_find(game.r, S("double"));
    fx_reflect_record_desc d = FX_REFLECT_RECORD(OldUnit, "game.OldUnit", fields);
    OK(fx_reflect_registry_define_record(game.r, &d, &old));
    OldUnit was = {{"orc", 3}, 80, {"green", 5}, 1.0, {4, 5, 6}};
    Unit now = make_unit();
    fx_reflect_arena *arena;
    OK(fx_reflect_arena_create(&arena));
    fx_reflect_value to = fx_reflect_value_of(game.unit, &now), from = fx_reflect_value_of_const(old, &was);
    OK(fx_reflect_value_convert(&to, &from, arena));
    FX_CHECK(now.health == 80 && now.team == GREEN && now.position.z == 6 && now.name.len == 3 && now.name.ptr == was.name.ptr);
    FX_CHECK(now.armour == 0);
    was.team = (fx_reflect_str){"pink", 4};
    FX_CHECK(fx_reflect_value_convert(&to, &from, arena) == FX_REFLECT_NO_SUCH_MEMBER);
    fx_reflect_arena_destroy(arena);
}

static void test_calls(void) {
    Unit u = make_unit();
    fx_reflect_value v = fx_reflect_value_of(game.unit, &u);
    float amount = 50, healed = 0;
    fx_reflect_value arg = fx_reflect_value_of(game.f32, &amount), out = fx_reflect_value_of(game.f32, &healed);
    OK(fx_reflect_value_call(&v, S("heal"), &arg, 1, &out));
    FX_CHECK(u.health == 150 && healed == 150);
    OK(fx_reflect_value_call(&v, S("heal"), NULL, 0, &out));
    FX_CHECK(healed == 160);
    int32_t big = 100;
    double as_double = 0;
    fx_reflect_value int_arg = fx_reflect_value_of(game.i32, &big), double_out = fx_reflect_value_of(fx_reflect_registry_find(game.r, S("double")), &as_double);
    OK(fx_reflect_value_call(&v, S("heal"), &int_arg, 1, &double_out));
    FX_CHECK(as_double == 200);
    FX_CHECK(fx_reflect_value_call(&v, S("hurt"), NULL, 0, NULL) == FX_REFLECT_NO_SUCH_METHOD);
    FX_CHECK(fx_reflect_value_call(&v, S("heal"), &arg, 2, NULL) == FX_REFLECT_ARGUMENT_COUNT);
    fx_reflect_str text = {"x", 1};
    fx_reflect_value bad = fx_reflect_value_of(game.string, &text);
    FX_CHECK(fx_reflect_value_call(&v, S("heal"), &bad, 1, NULL) == FX_REFLECT_ARGUMENT_TYPE);

    const fx_reflect_type *params[] = {game.i32, game.i32};
    fx_reflect_method_desc d = {"add", params, NULL, NULL, 2, game.i32, add, (void *)(intptr_t)1000, 0, NULL, 0};
    const fx_reflect_method *m;
    OK(fx_reflect_registry_add_function(game.r, &d, &m));
    FX_CHECK(fx_reflect_registry_function(game.r, S("add")) == m);
    int32_t x = 2, y = 3, sum = 0;
    fx_reflect_value args[] = {fx_reflect_value_of(game.i32, &x), fx_reflect_value_of(game.i32, &y)}, result = fx_reflect_value_of(game.i32, &sum);
    OK(fx_reflect_method_call(m, NULL, args, 2, &result));
    FX_CHECK(sum == 1005);
    FX_CHECK(!strcmp(fx_reflect_type_param_at(m->type, 1)->name.ptr, "arg1"));
}

static void test_json(void) {
    Unit u = make_unit(), back;
    u.target = (OptU32){42, true};
    u.team = RED;
    fx_reflect_value v = fx_reflect_value_of(game.unit, &u), w = fx_reflect_value_of(game.unit, &back);
    char text[1024];
    size_t needed;
    OK(fx_reflect_value_to_json(&v, NULL, text, sizeof text, &needed));
    FX_CHECK(needed == strlen(text));
    FX_CHECK(strstr(text, "\"team\":\"red\"") && strstr(text, "\"target\":42") && strstr(text, "{\"name\":\"torch\",\"count\":3,\"weight\":0.5}"));
    FX_CHECK(strstr(text, "\"speed\":5") && strstr(text, "\"level\":0"));
    fx_reflect_arena *arena;
    OK(fx_reflect_arena_create(&arena));
    memset(&back, 0, sizeof back);
    OK(fx_reflect_value_from_json(&w, text, needed, NULL, arena));
    FX_CHECK(fx_reflect_value_eql(&v, &w));

    /* Too small a buffer: what fits, and the length it needs. */
    char small[16];
    size_t again;
    OK(fx_reflect_value_to_json(&v, NULL, small, sizeof small, &again));
    FX_CHECK(again == needed && !memcmp(small, text, sizeof small));

    /* CBOR, and leaving defaults out. */
    uint8_t cbor[1024];
    fx_reflect_json_options binary = {0, true, false, false};
    OK(fx_reflect_value_to_json(&v, &binary, (char *)cbor, sizeof cbor, &needed));
    FX_CHECK(needed < strlen(text));
    memset(&back, 0, sizeof back);
    OK(fx_reflect_value_from_json(&w, (const char *)cbor, needed, &binary, arena));
    FX_CHECK(fx_reflect_value_eql(&v, &w));
    Unit fresh = make_unit();
    fresh.inventory = (Items){0};
    fx_reflect_json_options lean = {0, false, true, false};
    fx_reflect_value fv = fx_reflect_value_of(game.unit, &fresh);
    OK(fx_reflect_value_to_json(&fv, &lean, text, sizeof text, &needed));
    FX_CHECK(!strstr(text, "health") && strstr(text, "position"));

    /* Patching keeps what the text leaves out. */
    fx_reflect_json_options patch = {0, false, false, true};
    back = u;
    OK(fx_reflect_value_from_json(&w, S("{\"health\": 5, \"unknown\": [1, {\"a\": 2}]}"), &patch, arena));
    FX_CHECK(back.health == 5 && back.armour == u.armour && back.inventory.count == 3);
    FX_CHECK(fx_reflect_value_from_json(&w, S("{\"health\": \"no\"}"), NULL, arena) == FX_REFLECT_TYPE_MISMATCH);
    FX_CHECK(fx_reflect_value_from_json(&w, S("{\"health\": 5"), NULL, arena) == FX_REFLECT_SYNTAX);

    /* A map, a variant. */
    Stats stats = {{{{"hp", 2}, 10}, {{"mp", 2}, 4}}, 2}, got = {0};
    fx_reflect_value m = fx_reflect_value_of(game.stats, &stats), g = fx_reflect_value_of(game.stats, &got);
    OK(fx_reflect_value_to_json(&m, NULL, text, sizeof text, &needed));
    FX_CHECK(!strcmp(text, "{\"hp\":10,\"mp\":4}"));
    OK(fx_reflect_value_from_json(&g, text, needed, NULL, arena));
    FX_CHECK(fx_reflect_value_eql(&m, &g));
    Shape shape = {1, {.box = {1, 2, 3}}}, read = {0};
    fx_reflect_value sv = fx_reflect_value_of(game.shape, &shape), rv = fx_reflect_value_of(game.shape, &read);
    OK(fx_reflect_value_to_json(&sv, NULL, text, sizeof text, &needed));
    FX_CHECK(!strcmp(text, "{\"box\":{\"x\":1.0,\"y\":2.0,\"z\":3.0}}"));
    OK(fx_reflect_value_from_json(&rv, text, needed, NULL, arena));
    FX_CHECK(read.tag == 1 && read.box.z == 3);
    shape.tag = 2;
    OK(fx_reflect_value_to_json(&sv, NULL, text, sizeof text, &needed));
    FX_CHECK(!strcmp(text, "\"none\""));
    fx_reflect_arena_destroy(arena);
}

/* A tree: a node holding a list of nodes, declared before it is defined. */
typedef struct Node {
    int32_t value;
    struct {
        struct Node *items;
        size_t count;
    } children;
    struct Node *parent;
} Node;

static void test_recursive(void) {
    const fx_reflect_type *node, *nodes, *parent;
    OK(fx_reflect_registry_declare_record(game.r, "game.Node", &node));
    OK(fx_reflect_registry_list_of(game.r, node, 0, 0, NULL, &nodes));
    OK(fx_reflect_registry_pointer_to(game.r, node, &parent));
    FX_CHECK(fx_reflect_registry_array_of(game.r, node, 2, NULL) == FX_REFLECT_INVALID_LAYOUT);
    fx_reflect_field_desc fields[] = {FX_REFLECT_FIELD(Node, value, game.i32), FX_REFLECT_FIELD(Node, children, nodes), FX_REFLECT_FIELD(Node, parent, parent)};
    fx_reflect_record_desc d = FX_REFLECT_RECORD(Node, "game.Node", fields);
    const fx_reflect_type *defined;
    OK(fx_reflect_registry_define_record(game.r, &d, &defined));
    FX_CHECK(defined == node && fx_reflect_type_size(node) == sizeof(Node));
    Node leaves[2] = {{1, {0}, NULL}, {2, {0}, NULL}}, root = {0, {leaves, 2}, NULL};
    leaves[0].parent = leaves[1].parent = &root;
    fx_reflect_value v = fx_reflect_value_of(node, &root), f;
    int64_t i;
    OK(fx_reflect_value_path(&v, S("children[1].value"), &f));
    OK(fx_reflect_value_get_i64(&f, &i));
    FX_CHECK(i == 2);
    OK(fx_reflect_value_path(&v, S("children[0].parent.children[1].value"), &f));
    char text[256];
    size_t n;
    Node copy_leaves[2] = {{1, {0}, NULL}, {2, {0}, NULL}}, copy = {0, {copy_leaves, 2}, NULL};
    fx_reflect_value c = fx_reflect_value_of(node, &copy);
    FX_CHECK(fx_reflect_value_eql(&v, &c) == false); /* the leaves' parents differ */
    root.children.count = 0;
    OK(fx_reflect_value_to_json(&v, NULL, text, sizeof text, &n));
    FX_CHECK(!strcmp(text, "{\"value\":0,\"children\":[],\"parent\":null}"));
}

int main(void) {
    define_game();
    test_registry();
    test_values();
    test_paths();
    test_maps();
    test_walks();
    test_convert();
    test_calls();
    test_json();
    test_recursive();
    fx_reflect_registry_destroy(game.r);
    return fx_test_result("fluxion-reflect C API");
}
