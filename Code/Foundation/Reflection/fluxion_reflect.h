/* SPDX-License-Identifier: BSL-1.0 */
/*
 * Fluxion Reflect: types described as data at run time, by any language, and
 * values of them read, written, walked, compared, called and serialized
 * through those descriptions.
 *
 *   fx_reflect_registry  types by name and by id, and the functions added
 *   fx_reflect_type      a description: a record, an enum, a list, a map...
 *   fx_reflect_value     a type and an address: a place holding a value
 *   fx_reflect_path      a path read once and followed many times
 *   fx_reflect_arena     where text and lists read in are kept
 *
 * Nothing about a language is built in. A type is what its description
 * says: its size, where each field lies, and - for a layout no offset can
 * state, a list, a string, a map - a handful of functions that know it. The
 * names of the primitives are the caller's (fx_reflect_registry_add_c_types
 * adds C's, a C# or C3 layer adds its own), attributes are values of any
 * registered type, and the names of built types (a pointer to T, a list of
 * T) come from a namer a language may replace.
 *
 *     fx_reflect_registry *r;
 *     fx_reflect_registry_create(&r);
 *     fx_reflect_registry_add_c_types(r);
 *     const fx_reflect_type *f32 = fx_reflect_registry_find(r, FX_REFLECT_STR("float"));
 *     fx_reflect_field_desc fields[] = {FX_REFLECT_FIELD(Vec2, x, f32), FX_REFLECT_FIELD(Vec2, y, f32)};
 *     fx_reflect_record_desc d = FX_REFLECT_RECORD(Vec2, "Vec2", fields);
 *     const fx_reflect_type *vec2;
 *     fx_reflect_registry_define_record(r, &d, &vec2);
 *
 *     Vec2 at = {0};
 *     fx_reflect_value v = fx_reflect_value_of(vec2, &at), y;
 *     fx_reflect_value_path(&v, FX_REFLECT_STR("y"), &y);
 *     fx_reflect_value_set_f64(&y, 2.5);   // at.y == 2.5f
 *
 * Strings are a pointer and a length, UTF-8, with no terminator needed. A
 * registry is built at start-up and read from any thread afterwards; only
 * defining and building types changes it.
 */
#ifndef FLUXION_REFLECT_H
#define FLUXION_REFLECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fluxion_basics.h"

#if !defined(FX_REFLECT_SHARED)
# define FX_REFLECT_API
#elif defined(FX_REFLECT_BUILD)
# define FX_REFLECT_API FX_EXPORT
#else
# define FX_REFLECT_API FX_IMPORT
#endif

/* A lookup that changes nothing: the compiler may make one call of several. */
#if defined(__GNUC__) || defined(__clang__)
# define FX_REFLECT_PURE __attribute__((pure))
#else
# define FX_REFLECT_PURE
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Changes whenever a declaration below does. */
#define FX_REFLECT_ABI_VERSION 1

/* A string literal as a pointer and a length. */
#define FX_REFLECT_STR(s) (s), (sizeof(s) - 1)

typedef enum fx_reflect_status {
    FX_REFLECT_OK = 0,
    /* Not a value of the kind the call is for, or not convertible. */
    FX_REFLECT_TYPE_MISMATCH = 1,
    FX_REFLECT_NO_SUCH_FIELD = 2,
    FX_REFLECT_NO_SUCH_MEMBER = 3,
    FX_REFLECT_NO_SUCH_METHOD = 4,
    FX_REFLECT_NO_SUCH_KEY = 5,
    FX_REFLECT_INDEX_OUT_OF_BOUNDS = 6,
    /* Reached through something read-only, or a field marked so. */
    FX_REFLECT_READ_ONLY = 7,
    /* A null pointer, or an optional holding nothing. */
    FX_REFLECT_NULL = 8,
    /* A number that does not fit, or a fraction where a whole was wanted. */
    FX_REFLECT_OUT_OF_RANGE = 9,
    /* Another arm of a variant than the live one. */
    FX_REFLECT_INACTIVE_ARM = 10,
    FX_REFLECT_NOT_CALLABLE = 11,
    FX_REFLECT_ARGUMENT_COUNT = 12,
    FX_REFLECT_ARGUMENT_TYPE = 13,
    /* Text, a path or JSON that does not read. */
    FX_REFLECT_SYNTAX = 14,
    FX_REFLECT_OUT_OF_MEMORY = 15,
    /* Not on this kind of type: a list with no resize, a map with no insert. */
    FX_REFLECT_UNSUPPORTED = 16,
    FX_REFLECT_NAME_TAKEN = 17,
    /* Sizes, offsets and alignments that contradict each other. */
    FX_REFLECT_INVALID_LAYOUT = 18,
    /* A null type in a description: one looked up under an unknown name. */
    FX_REFLECT_UNKNOWN_TYPE = 19,
    FX_REFLECT_INVALID_ARGUMENT = 20,
} fx_reflect_status;

typedef enum fx_reflect_kind {
    FX_REFLECT_VOID = 0,
    FX_REFLECT_BOOL = 1,
    /* Two's complement, 1 to 64 bits. */
    FX_REFLECT_INT = 2,
    /* IEEE 754: 16, 32 or 64 bits. */
    FX_REFLECT_FLOAT = 3,
    /* Named integers, over an INT tag. */
    FX_REFLECT_ENUM = 4,
    /* The address of one value; may be null. */
    FX_REFLECT_POINTER = 5,
    /* UTF-8 text, held as its ops say. */
    FX_REFLECT_STRING = 6,
    /* A fixed count of items, one after another. */
    FX_REFLECT_ARRAY = 7,
    /* A count known at run time, items one after another, held as its ops say. */
    FX_REFLECT_LIST = 8,
    /* Keys to values, held as its ops say. */
    FX_REFLECT_MAP = 9,
    /* Named fields; perhaps a base record's first. */
    FX_REFLECT_RECORD = 10,
    /* One of several arms, with a tag saying which. */
    FX_REFLECT_VARIANT = 11,
    /* A value or nothing. */
    FX_REFLECT_OPTIONAL = 12,
    /* Something to call: parameters, a result. */
    FX_REFLECT_FUNCTION = 13,
    /* A size and a name; nothing inside is anybody's business. */
    FX_REFLECT_OPAQUE = 14,
    /* A `const fx_reflect_type *`: a type held as a value. */
    FX_REFLECT_TYPE = 15,
} fx_reflect_kind;

typedef struct fx_reflect_registry fx_reflect_registry;
typedef struct fx_reflect_type fx_reflect_type;
typedef struct fx_reflect_arena fx_reflect_arena;
typedef struct fx_reflect_path fx_reflect_path;

typedef struct fx_reflect_str {
    const char *ptr;
    size_t len;
} fx_reflect_str;

/* A value of a registered type, attached to a type, field, member or
 * method, and found by that type. */
typedef struct fx_reflect_attribute {
    const fx_reflect_type *type;
    const void *value;
} fx_reflect_attribute;

/* What a value is held through: the address of a value, or of the object
 * whose property or bit field it is. */
typedef struct fx_reflect_value {
    const fx_reflect_type *type;
    void *ptr;
    /* The property or bit field it is, read and written through its owner at
     * ptr; NULL for a value at ptr itself. */
    const struct fx_reflect_field *via;
    /* FX_REFLECT_CONST when reached through something read-only. */
    uint32_t flags;
} fx_reflect_value;

#define FX_REFLECT_CONST 1u

static inline fx_reflect_value fx_reflect_value_of(const fx_reflect_type *type, void *ptr) {
    fx_reflect_value v = {type, ptr, NULL, 0};
    return v;
}

static inline fx_reflect_value fx_reflect_value_of_const(const fx_reflect_type *type, const void *ptr) {
    fx_reflect_value v = {type, (void *)ptr, NULL, FX_REFLECT_CONST};
    return v;
}

FX_REFLECT_API uint32_t fx_reflect_abi_version(void);
FX_REFLECT_API const char *fx_reflect_status_name(fx_reflect_status status);
FX_REFLECT_API const char *fx_reflect_kind_name(fx_reflect_kind kind);

/* ------------------------------------------------------------------ arenas */

FX_REFLECT_API fx_reflect_status fx_reflect_arena_create(fx_reflect_arena **out);
/* Frees everything allocated from it at once. */
FX_REFLECT_API void fx_reflect_arena_destroy(fx_reflect_arena *arena);
FX_REFLECT_API void *fx_reflect_arena_alloc(fx_reflect_arena *arena, size_t size, size_t alignment);

/* ------------------------------------------------------------------ what a description holds */

/* Read and write a property: the getter writes the value to out, the setter
 * takes it from in. `object` is the record holding it. */
typedef void (*fx_reflect_get_fn)(void *context, const void *object, void *out);
typedef void (*fx_reflect_set_fn)(void *context, void *object, const void *in);

/* Calls a function: args[i] points at the i-th argument (the object itself
 * first, for a method that takes it), and what it returns goes to result:
 * room for a value of the result type, or NULL for a function with none. */
typedef void (*fx_reflect_invoke_fn)(void *context, void *const *args, void *result);

/* Lets go of what a value holds besides its own bytes, before they are freed. */
typedef void (*fx_reflect_drop_fn)(void *context, void *value);

#define FX_REFLECT_READ_ONLY_FIELD 1u

/* A record's field, or a variant's arm. */
typedef struct fx_reflect_field {
    fx_reflect_str name;
    const fx_reflect_type *type;
    /* Bytes from the start of the record. For a bit field, the byte holding
     * its lowest bit. */
    size_t offset;
    /* bit_size bits from bit_offset of the little-endian word at offset;
     * zero for a field of whole bytes. */
    uint16_t bit_offset, bit_size;
    uint32_t flags;
    /* A property, when get is not NULL: read and written by calls, not by offset. */
    fx_reflect_get_fn get;
    fx_reflect_set_fn set;
    void *context;
    /* The field's declared value, or NULL for zero. */
    const void *default_value;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
    /* The record that declares it: a base record's, for an inherited field.
     * For a variant's arm, its tag value. */
    const fx_reflect_type *owner;
    int64_t tag;
} fx_reflect_field;

typedef struct fx_reflect_member {
    fx_reflect_str name;
    int64_t value;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_member;

typedef struct fx_reflect_param {
    fx_reflect_str name;
    const fx_reflect_type *type;
    /* What a call that leaves it out passes, or NULL: it may not be left out. */
    const void *default_value;
} fx_reflect_param;

#define FX_REFLECT_TAKES_SELF 1u

typedef struct fx_reflect_method {
    fx_reflect_str name;
    /* A FUNCTION type: parameters, result. */
    const fx_reflect_type *type;
    fx_reflect_invoke_fn invoke;
    void *context;
    /* FX_REFLECT_TAKES_SELF: the object comes first, before the parameters. */
    uint32_t flags;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_method;

/* A string held its own way. view lends the text; assign stores text,
 * copying it into the arena when the layout keeps a pointer to it. */
typedef struct fx_reflect_string_ops {
    void (*view)(const void *string, const char **text, size_t *len);
    fx_reflect_status (*assign)(void *string, const char *text, size_t len, fx_reflect_arena *arena);
} fx_reflect_string_ops;

/* A list whose items lie one after another. resize may be NULL: then the
 * count is fixed, and assigning a list of another count is refused. */
typedef struct fx_reflect_list_ops {
    void (*view)(const void *list, void **items, size_t *count);
    fx_reflect_status (*resize)(void *list, size_t count, fx_reflect_arena *arena);
} fx_reflect_list_ops;

/* A map's entries in an order of its own: *at starts at zero, and next
 * hands over the entry there and advances it, false at the end. find and
 * insert hand back where a key's value lives; insert makes room for it,
 * holding the value type's default. insert and remove may be NULL. */
typedef struct fx_reflect_map_ops {
    size_t (*count)(const void *map);
    bool (*next)(const void *map, size_t *at, const void **key, void **value);
    void *(*find)(const void *map, const void *key);
    fx_reflect_status (*insert)(void *map, const void *key, fx_reflect_arena *arena, void **value);
    bool (*remove)(void *map, const void *key);
} fx_reflect_map_ops;

/* An optional or a variant whose layout no offsets state. */
typedef struct fx_reflect_optional_ops {
    void *(*payload)(const void *optional);
    void (*set_null)(void *optional);
    void *(*set_some)(void *optional);
} fx_reflect_optional_ops;

typedef struct fx_reflect_variant_ops {
    /* The live arm's index, or -1 when none is known. */
    int32_t (*active)(const void *variant);
    void *(*payload)(const void *variant, uint32_t arm);
    void *(*activate)(void *variant, uint32_t arm);
} fx_reflect_variant_ops;

/* ------------------------------------------------------------------ types */

FX_REFLECT_API FX_REFLECT_PURE fx_reflect_kind fx_reflect_type_kind(const fx_reflect_type *type);
FX_REFLECT_API fx_reflect_str fx_reflect_type_name(const fx_reflect_type *type);
/* The name hashed: the same number in every build, language and process. */
FX_REFLECT_API FX_REFLECT_PURE uint64_t fx_reflect_type_id(const fx_reflect_type *type);
FX_REFLECT_API FX_REFLECT_PURE size_t fx_reflect_type_size(const fx_reflect_type *type);
FX_REFLECT_API size_t fx_reflect_type_alignment(const fx_reflect_type *type);
/* An INT's or FLOAT's bits, and whether an INT is signed. */
FX_REFLECT_API uint16_t fx_reflect_type_bits(const fx_reflect_type *type);
FX_REFLECT_API bool fx_reflect_type_is_signed(const fx_reflect_type *type);
/* What a POINTER, ARRAY, LIST or OPTIONAL holds; a MAP's values; an ENUM's tag. */
FX_REFLECT_API const fx_reflect_type *fx_reflect_type_child(const fx_reflect_type *type);
/* A MAP's keys; a VARIANT's tag. */
FX_REFLECT_API const fx_reflect_type *fx_reflect_type_key(const fx_reflect_type *type);
/* An ARRAY's count. */
FX_REFLECT_API size_t fx_reflect_type_count(const fx_reflect_type *type);
/* A RECORD's base, or NULL. */
FX_REFLECT_API const fx_reflect_type *fx_reflect_type_base(const fx_reflect_type *type);
/* type itself, or a record with it among its bases. */
FX_REFLECT_API bool fx_reflect_type_is(const fx_reflect_type *type, const fx_reflect_type *base);
/* The same type: one description, or the same name, kind and size. */
FX_REFLECT_API bool fx_reflect_type_same(const fx_reflect_type *a, const fx_reflect_type *b);

/* A RECORD's fields, its bases' first; a VARIANT's arms. */
FX_REFLECT_API FX_REFLECT_PURE size_t fx_reflect_type_field_count(const fx_reflect_type *type);
FX_REFLECT_API FX_REFLECT_PURE const fx_reflect_field *fx_reflect_type_field_at(const fx_reflect_type *type, size_t index);
/* By name, through a hash: SIZE_MAX when there is none. */
FX_REFLECT_API FX_REFLECT_PURE size_t fx_reflect_type_field_index(const fx_reflect_type *type, const char *name, size_t len);
FX_REFLECT_API size_t fx_reflect_type_member_count(const fx_reflect_type *type);
FX_REFLECT_API const fx_reflect_member *fx_reflect_type_member_at(const fx_reflect_type *type, size_t index);
FX_REFLECT_API FX_REFLECT_PURE const fx_reflect_member *fx_reflect_type_member(const fx_reflect_type *type, const char *name, size_t len);
/* A FUNCTION's parameters and result. */
FX_REFLECT_API size_t fx_reflect_type_param_count(const fx_reflect_type *type);
FX_REFLECT_API const fx_reflect_param *fx_reflect_type_param_at(const fx_reflect_type *type, size_t index);
FX_REFLECT_API const fx_reflect_type *fx_reflect_type_result(const fx_reflect_type *type);
/* A RECORD's methods, its bases' too. */
FX_REFLECT_API size_t fx_reflect_type_method_count(const fx_reflect_type *type);
FX_REFLECT_API const fx_reflect_method *fx_reflect_type_method_at(const fx_reflect_type *type, size_t index);
FX_REFLECT_API FX_REFLECT_PURE const fx_reflect_method *fx_reflect_type_method(const fx_reflect_type *type, const char *name, size_t len);

/* An attribute's value, found by the attribute's type; NULL if none. */
FX_REFLECT_API const void *fx_reflect_type_attribute(const fx_reflect_type *type, const fx_reflect_type *attribute);
FX_REFLECT_API const void *fx_reflect_attribute_find(const fx_reflect_attribute *list, size_t count, const fx_reflect_type *attribute);
/* The value a new one holds: its default bytes, size bytes long. */
FX_REFLECT_API const void *fx_reflect_type_default(const fx_reflect_type *type);

/* The field, member or method name nearest to name, or a zero-length str. */
FX_REFLECT_API fx_reflect_str fx_reflect_type_suggest(const fx_reflect_type *type, const char *name, size_t len);

/* The type written in fluxion-data's schema grammar, snprintf-style, and the
 * xxHash64 of that text: the fingerprint a fluxion-data file of the type
 * carries. */
FX_REFLECT_API size_t fx_reflect_type_describe(const fx_reflect_type *type, char *buffer, size_t capacity);
FX_REFLECT_API uint64_t fx_reflect_type_fingerprint(const fx_reflect_type *type);

/* ------------------------------------------------------------------ the registry */

/* Names a built type: written into out, snprintf-style. kind is POINTER,
 * ARRAY (count items), LIST, OPTIONAL or MAP (child is the value, key the key). */
typedef size_t (*fx_reflect_namer_fn)(void *context, fx_reflect_kind kind, const fx_reflect_type *child, const fx_reflect_type *key,
                                      size_t count, char *out, size_t capacity);

FX_REFLECT_API fx_reflect_status fx_reflect_registry_create(fx_reflect_registry **out);
FX_REFLECT_API void fx_reflect_registry_destroy(fx_reflect_registry *registry);
/* Who names built types; the default writes "pointer<T>", "array<T, 4>",
 * "list<T>", "optional<T>" and "map<K, V>". */
FX_REFLECT_API void fx_reflect_registry_set_namer(fx_reflect_registry *registry, fx_reflect_namer_fn namer, void *context);

/* A type described somewhere else - another registry, another library -
 * under its own name. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_add(fx_reflect_registry *registry, const fx_reflect_type *type);
/* A second name for a type already there: "int" for int32_t. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_alias(fx_reflect_registry *registry, const char *name, size_t len,
                                                          const fx_reflect_type *type);
/* Takes the type of that name out of the registry, with its other names and
 * every type built over it ("list<T>", "pointer<T>"), so the name can be
 * defined again, as code loaded again lays it out otherwise. The type itself
 * stays as it was for what still holds it, until the registry is destroyed;
 * a record with a field of it keeps it too: retire and define that again. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_retire(fx_reflect_registry *registry, const char *name, size_t len);
FX_REFLECT_API FX_REFLECT_PURE const fx_reflect_type *fx_reflect_registry_find(const fx_reflect_registry *registry, const char *name, size_t len);
FX_REFLECT_API FX_REFLECT_PURE const fx_reflect_type *fx_reflect_registry_find_id(const fx_reflect_registry *registry, uint64_t id);
FX_REFLECT_API size_t fx_reflect_registry_count(const fx_reflect_registry *registry);
FX_REFLECT_API const fx_reflect_type *fx_reflect_registry_at(const fx_reflect_registry *registry, size_t index);
/* The registered name nearest to name, or a zero-length str. */
FX_REFLECT_API fx_reflect_str fx_reflect_registry_suggest(const fx_reflect_registry *registry, const char *name, size_t len);

/* C's primitives, under C's names: void, bool, char, the <stdint.h> types,
 * int and its kin, size_t, float, double, and "string": a fx_reflect_str. A
 * helper, not a requirement; another language adds its own. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_add_c_types(fx_reflect_registry *registry);

/* The primitives. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_define_scalar(fx_reflect_registry *registry, const char *name, fx_reflect_kind kind,
                                                                  uint16_t bits, bool is_signed, const fx_reflect_type **out);
/* Text held as ops say, in a value of size bytes. NULL ops: a fx_reflect_str
 * pointing at the text, which assign copies into the arena - or, with no
 * arena, points at the text it was given. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_define_string(fx_reflect_registry *registry, const char *name, size_t size,
                                                                  size_t alignment, const fx_reflect_string_ops *ops,
                                                                  const fx_reflect_type **out);
/* An opaque type: a size and a name. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_define_opaque(fx_reflect_registry *registry, const char *name, size_t size,
                                                                  size_t alignment, const fx_reflect_type **out);

typedef struct fx_reflect_field_desc {
    const char *name;
    const fx_reflect_type *type;
    size_t offset;
    uint16_t bit_offset, bit_size;
    uint32_t flags;
    fx_reflect_get_fn get;
    fx_reflect_set_fn set;
    void *context;
    const void *default_value;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_field_desc;

typedef struct fx_reflect_method_desc {
    const char *name;
    const fx_reflect_type *const *params;
    /* May be NULL, or hold NULLs: "arg0", "arg1"... */
    const char *const *param_names;
    /* May be NULL, or hold NULLs: none. */
    const void *const *param_defaults;
    size_t param_count;
    /* NULL for none. */
    const fx_reflect_type *result;
    fx_reflect_invoke_fn invoke;
    void *context;
    uint32_t flags;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_method_desc;

typedef struct fx_reflect_record_desc {
    const char *name;
    size_t size, alignment;
    /* Its fields and methods come first, as inherited. */
    const fx_reflect_type *base;
    const fx_reflect_field_desc *fields;
    size_t field_count;
    const fx_reflect_method_desc *methods;
    size_t method_count;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
    /* size bytes a new one starts as; NULL: zero, then each field's default. */
    const void *default_value;
    fx_reflect_drop_fn drop;
    void *drop_context;
} fx_reflect_record_desc;

typedef struct fx_reflect_member_desc {
    const char *name;
    int64_t value;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_member_desc;

typedef struct fx_reflect_enum_desc {
    const char *name;
    /* An INT. */
    const fx_reflect_type *tag;
    const fx_reflect_member_desc *members;
    size_t member_count;
    /* Any value of the tag is one, named or not. */
    bool is_open;
    /* Members are bits, and a value is any of them together: "read|write". */
    bool is_flags;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_enum_desc;

typedef struct fx_reflect_arm_desc {
    const char *name;
    /* NULL for an arm that holds nothing. */
    const fx_reflect_type *type;
    int64_t tag;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_arm_desc;

typedef struct fx_reflect_variant_desc {
    const char *name;
    size_t size, alignment;
    /* An INT or ENUM at tag_offset; NULL for a union that does not say which arm lives. */
    const fx_reflect_type *tag;
    size_t tag_offset, payload_offset;
    const fx_reflect_arm_desc *arms;
    size_t arm_count;
    /* For a layout no offsets state: then tag and the offsets are not read. */
    const fx_reflect_variant_ops *ops;
    const fx_reflect_attribute *attributes;
    size_t attribute_count;
} fx_reflect_variant_desc;

/* A record named now and described later, by define_record under the same
 * name: types can point at it (pointer_to, list_of) before it is complete,
 * and a tree's node hold a list of nodes. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_declare_record(fx_reflect_registry *registry, const char *name, const fx_reflect_type **out);

/* Each refuses a name already taken, a NULL type, and a layout whose pieces
 * do not fit in it. A base record lies at offset zero of the records made
 * from it. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_define_record(fx_reflect_registry *registry, const fx_reflect_record_desc *desc,
                                                                  const fx_reflect_type **out);
FX_REFLECT_API fx_reflect_status fx_reflect_registry_define_enum(fx_reflect_registry *registry, const fx_reflect_enum_desc *desc,
                                                                const fx_reflect_type **out);
FX_REFLECT_API fx_reflect_status fx_reflect_registry_define_variant(fx_reflect_registry *registry, const fx_reflect_variant_desc *desc,
                                                                   const fx_reflect_type **out);

/* Types built from others, once each: asked for again, the same one. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_pointer_to(fx_reflect_registry *registry, const fx_reflect_type *child,
                                                               const fx_reflect_type **out);
FX_REFLECT_API fx_reflect_status fx_reflect_registry_array_of(fx_reflect_registry *registry, const fx_reflect_type *child, size_t count,
                                                             const fx_reflect_type **out);
/* NULL ops: a {T *items; size_t count} that resize reallocates in the arena. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_list_of(fx_reflect_registry *registry, const fx_reflect_type *child, size_t size,
                                                            size_t alignment, const fx_reflect_list_ops *ops, const fx_reflect_type **out);
/* NULL ops: the value, then a bool saying it is there (size and alignment
 * are then the compiler's, and not read). */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_optional_of(fx_reflect_registry *registry, const fx_reflect_type *child, size_t size,
                                                                size_t alignment, const fx_reflect_optional_ops *ops,
                                                                const fx_reflect_type **out);
FX_REFLECT_API fx_reflect_status fx_reflect_registry_map_of(fx_reflect_registry *registry, const fx_reflect_type *key,
                                                           const fx_reflect_type *value, size_t size, size_t alignment,
                                                           const fx_reflect_map_ops *ops, const fx_reflect_type **out);
/* A function's type, from its parameters and result (NULL for none). */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_function_of(fx_reflect_registry *registry, const fx_reflect_type *const *params,
                                                                const char *const *names, const void *const *defaults, size_t count,
                                                                const fx_reflect_type *result, const fx_reflect_type **out);

/* A free function, callable by name. */
FX_REFLECT_API fx_reflect_status fx_reflect_registry_add_function(fx_reflect_registry *registry, const fx_reflect_method_desc *desc,
                                                                 const fx_reflect_method **out);
FX_REFLECT_API FX_REFLECT_PURE const fx_reflect_method *fx_reflect_registry_function(const fx_reflect_registry *registry, const char *name, size_t len);
FX_REFLECT_API size_t fx_reflect_registry_function_count(const fx_reflect_registry *registry);
FX_REFLECT_API const fx_reflect_method *fx_reflect_registry_function_at(const fx_reflect_registry *registry, size_t index);

/* Describing a C record: the compiler knows the layout, so ask it. */
#define FX_REFLECT_FIELD(Record, member, field_type) \
    {#member, (field_type), offsetof(Record, member), 0, 0, 0, NULL, NULL, NULL, NULL, NULL, 0}
#define FX_REFLECT_RECORD(Record, record_name, field_array)                                                                     \
    {(record_name), sizeof(Record), _Alignof(Record), NULL, (field_array), sizeof(field_array) / sizeof((field_array)[0]), NULL, \
     0, NULL, 0, NULL, NULL, NULL}

/* ------------------------------------------------------------------ values */

/* A new value on the heap, holding the type's default. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_create(const fx_reflect_type *type, fx_reflect_value *out);
/* Drops what it holds (the type's drop, field by field) and frees it. */
FX_REFLECT_API void fx_reflect_value_destroy(const fx_reflect_value *value);
/* Sets it to the type's default. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_reset(const fx_reflect_value *value);

/* Into a record's field or a variant's live arm; through pointers on the way. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_field(const fx_reflect_value *value, const char *name, size_t len, fx_reflect_value *out);
FX_REFLECT_API fx_reflect_status fx_reflect_value_field_at(const fx_reflect_value *value, size_t index, fx_reflect_value *out);
/* An ARRAY's or LIST's item. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_index(const fx_reflect_value *value, size_t index, fx_reflect_value *out);
/* An ARRAY's, LIST's, MAP's or STRING's count. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_len(const fx_reflect_value *value, size_t *out);
/* A list's new count: new items hold the child's default. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_resize(const fx_reflect_value *value, size_t count, fx_reflect_arena *arena);

/* A map's value under key, which is a value of the map's key type. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_lookup(const fx_reflect_value *value, const fx_reflect_value *key, fx_reflect_value *out);
/* The same, made (holding the default) when it is not there. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_insert(const fx_reflect_value *value, const fx_reflect_value *key, fx_reflect_arena *arena,
                                                        fx_reflect_value *out);
FX_REFLECT_API fx_reflect_status fx_reflect_value_remove(const fx_reflect_value *value, const fx_reflect_value *key);
/* A map's entries: *at starts at zero; FX_REFLECT_NO_SUCH_KEY at the end. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_next(const fx_reflect_value *value, size_t *at, fx_reflect_value *key,
                                                      fx_reflect_value *item);

/* What a pointer points at. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_deref(const fx_reflect_value *value, fx_reflect_value *out);
/* A null pointer, or an optional holding nothing. */
FX_REFLECT_API bool fx_reflect_value_is_null(const fx_reflect_value *value);
FX_REFLECT_API fx_reflect_status fx_reflect_value_set_null(const fx_reflect_value *value);
/* An optional's payload: FX_REFLECT_NULL when it holds nothing. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_unwrap(const fx_reflect_value *value, fx_reflect_value *out);
/* The same, first made from the child's default when there is none. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_unwrap_or_init(const fx_reflect_value *value, fx_reflect_value *out);
/* A variant's live arm, or NULL. */
FX_REFLECT_API const fx_reflect_field *fx_reflect_value_active(const fx_reflect_value *value);
/* Make an arm the live one, holding its default. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_activate(const fx_reflect_value *value, const char *arm, size_t len, fx_reflect_value *payload);

/* Read as these, converting where nothing is lost: an integer from a float
 * with no fraction, a float from an integer it holds exactly, a bool from 0
 * or 1, an enum's tag. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_get_i64(const fx_reflect_value *value, int64_t *out);
FX_REFLECT_API fx_reflect_status fx_reflect_value_get_u64(const fx_reflect_value *value, uint64_t *out);
FX_REFLECT_API fx_reflect_status fx_reflect_value_get_f64(const fx_reflect_value *value, double *out);
FX_REFLECT_API fx_reflect_status fx_reflect_value_get_bool(const fx_reflect_value *value, bool *out);
/* A STRING's text, lent; an ENUM's member name; a TYPE's name. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_get_string(const fx_reflect_value *value, fx_reflect_str *out);
/* Written, refusing what does not fit: 300 into 8 bits, 1.5 into an integer. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_set_i64(const fx_reflect_value *value, int64_t x);
FX_REFLECT_API fx_reflect_status fx_reflect_value_set_u64(const fx_reflect_value *value, uint64_t x);
FX_REFLECT_API fx_reflect_status fx_reflect_value_set_f64(const fx_reflect_value *value, double x);
FX_REFLECT_API fx_reflect_status fx_reflect_value_set_bool(const fx_reflect_value *value, bool x);
/* A STRING (stored as its ops store it), an ENUM by member name ("a|b" for
 * flags), a number written as text. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_set_string(const fx_reflect_value *value, const char *text, size_t len,
                                                            fx_reflect_arena *arena);

/* The bytes of one into the other: the same type, or one a base of the
 * other. What they point at is shared, not copied. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_copy(const fx_reflect_value *to, const fx_reflect_value *from);
/* From one type into another: records field by field by name, variants
 * arm by arm by name, enums member by member by name, lists and arrays
 * item by item, scalars converted where nothing is lost, text to and from
 * numbers and names - a value of last year's type into this year's. New
 * strings, list items and pointed-at values come from the arena. The same
 * type is copied as bytes. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_convert(const fx_reflect_value *to, const fx_reflect_value *from, fx_reflect_arena *arena);
/* What they hold, compared: records field by field, lists and strings by
 * their items, pointers by what they point at, floats by their bits. */
FX_REFLECT_API bool fx_reflect_value_eql(const fx_reflect_value *a, const fx_reflect_value *b);
FX_REFLECT_API uint64_t fx_reflect_value_hash(const fx_reflect_value *value);

/* ------------------------------------------------------------------ paths */

/* "position.y", "inventory[2].name", "stats[\"health\"]", "items[0]": fields
 * by name, items by index, map values by key; pointers and optionals are
 * followed on the way. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_path(const fx_reflect_value *value, const char *path, size_t len, fx_reflect_value *out);
/* Why a path does not lead anywhere, in words, with the name that was
 * probably meant; snprintf-style. */
FX_REFLECT_API size_t fx_reflect_value_explain_path(const fx_reflect_value *value, const char *path, size_t len, char *buffer,
                                                   size_t capacity);
/* A path read once against a type, and followed into many values of it with
 * no name looked up again. */
FX_REFLECT_API fx_reflect_status fx_reflect_path_compile(const fx_reflect_type *type, const char *path, size_t len, fx_reflect_path **out);
FX_REFLECT_API fx_reflect_status fx_reflect_path_follow(const fx_reflect_path *path, const fx_reflect_value *value, fx_reflect_value *out);
FX_REFLECT_API const fx_reflect_type *fx_reflect_path_type(const fx_reflect_path *path);
FX_REFLECT_API void fx_reflect_path_destroy(fx_reflect_path *path);

/* ------------------------------------------------------------------ walking */

/* Every leaf where a and b differ, as a path ("inventory[1].count"), in
 * order; a list of another length is one difference. Stops when fn says
 * false. The number of differences found. */
typedef bool (*fx_reflect_diff_fn)(void *context, const char *path, size_t len, const fx_reflect_value *a, const fx_reflect_value *b);
FX_REFLECT_API size_t fx_reflect_value_diff(const fx_reflect_value *a, const fx_reflect_value *b, fx_reflect_diff_fn fn, void *context);

/* A walk through a value, for a serializer or an inspector of any language:
 * enter and leave a record, list, array, map or variant; a field or key
 * before what it names; a leaf for the rest. Any may be NULL. A false return
 * from enter skips what is inside. */
typedef struct fx_reflect_visitor {
    bool (*enter)(void *context, const fx_reflect_value *value);
    void (*leave)(void *context, const fx_reflect_value *value);
    void (*field)(void *context, const fx_reflect_field *field);
    void (*key)(void *context, const fx_reflect_value *key);
    void (*leaf)(void *context, const fx_reflect_value *value);
    void *context;
} fx_reflect_visitor;
FX_REFLECT_API void fx_reflect_value_visit(const fx_reflect_value *value, const fx_reflect_visitor *visitor);

/* ------------------------------------------------------------------ calls */

/* args are values of the parameters' types, or convertible to them; a
 * parameter left out at the end takes its default. result may be NULL. */
FX_REFLECT_API fx_reflect_status fx_reflect_method_call(const fx_reflect_method *method, const fx_reflect_value *self,
                                                       const fx_reflect_value *args, size_t count, const fx_reflect_value *result);
/* A method of the value's type, by name, with the value as its object. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_call(const fx_reflect_value *value, const char *name, size_t len,
                                                      const fx_reflect_value *args, size_t count, const fx_reflect_value *result);

/* ------------------------------------------------------------------ JSON and CBOR */

typedef struct fx_reflect_json_options {
    /* Spaces a level; 0 is one line. */
    uint8_t indent;
    /* CBOR instead of JSON text. */
    bool cbor;
    /* Leave out fields that hold their default, and optionals holding nothing. */
    bool skip_defaults;
    /* Reading: keep what fields the text leaves out held, rather than
     * setting them to their default. */
    bool patch;
} fx_reflect_json_options;

/* Written into buffer, what fits with a zero after it when there is room;
 * *needed is the full length. options may be NULL. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_to_json(const fx_reflect_value *value, const fx_reflect_json_options *options,
                                                         char *buffer, size_t capacity, size_t *needed);
/* Read in; strings and lists are allocated from arena. */
FX_REFLECT_API fx_reflect_status fx_reflect_value_from_json(const fx_reflect_value *value, const char *text, size_t len,
                                                           const fx_reflect_json_options *options, fx_reflect_arena *arena);

#ifdef __cplusplus
}
#endif

#endif /* FLUXION_REFLECT_H */
