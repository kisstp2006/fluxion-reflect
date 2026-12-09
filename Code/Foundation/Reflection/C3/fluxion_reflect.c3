// SPDX-License-Identifier: BSL-1.0
<*
 Fluxion Reflect for C3: types described at run time and values of them
 read, written, walked, called and serialized, through the C core
 (Code/Foundation/Reflection/fluxion_reflect.h). Link the static library
 (`zig build native` -> zig-out/lib/fluxion_reflect_static.lib or
 libfluxion_reflect_static.a, with fluxion_json_static) or the shared one.

 C3's own structs are described by the compiler: `registry.record(Unit)`
 walks Unit's members at compile time and finds each member's type by its
 C3 name, which `add_c3_types` registers for the primitives and String.

 ```c3
 import fluxion::foundation::reflect;

 Registry r = reflect::create()!;
 defer r.free();
 r.add_c3_types()!;
 r.record(Vec3)!;
 Type unit = r.record(Unit)!;

 Unit u;
 Value v = reflect::of(unit, &u);
 v.path("position.y")!.set_f64(2.5)!;      // u.position.y == 2.5
 String json = v.to_json(&buffer)!;
 ```

 Every fallible function returns an Optional whose excuse names the
 fx_reflect_status the C core gave: `reflect::NO_SUCH_FIELD` and the rest.
*>
module fluxion::foundation::reflect;

const uint ABI_VERSION = 1;
const uint CONST = 1;
const uint READ_ONLY_FIELD = 1;
const uint TAKES_SELF = 1;

enum Kind : CInt
{
	VOID, BOOL, INT, FLOAT, ENUM, POINTER, STRING, ARRAY, LIST, MAP, RECORD, VARIANT, OPTIONAL, FUNCTION, OPAQUE, TYPE,
}

typedef Registry = void*;
typedef Type = void*;
typedef Arena = void*;
typedef Path = void*;

alias GetFn = fn void(void* context, void* object, void* out);
alias SetFn = fn void(void* context, void* object, void* in);
alias InvokeFn = fn void(void* context, void** args, void* result);
alias DropFn = fn void(void* context, void* value);
alias NamerFn = fn usz(void* context, Kind kind, Type child, Type key, usz count, char* out, usz capacity);
alias DiffFn = fn bool(void* context, char* path, usz len, Value* a, Value* b);
alias StringViewFn = fn void(void* string, char** text, usz* len);
alias StringAssignFn = fn CInt(void* string, char* text, usz len, Arena arena);
alias ListViewFn = fn void(void* list, void** items, usz* count);
alias ListResizeFn = fn CInt(void* list, usz count, Arena arena);
alias MapCountFn = fn usz(void* map);
alias MapNextFn = fn bool(void* map, usz* at, void** key, void** value);
alias MapFindFn = fn void*(void* map, void* key);
alias MapInsertFn = fn CInt(void* map, void* key, Arena arena, void** value);
alias MapRemoveFn = fn bool(void* map, void* key);
alias OptionalPayloadFn = fn void*(void* optional);
alias OptionalSetNullFn = fn void(void* optional);
alias OptionalSetSomeFn = fn void*(void* optional);
alias VariantActiveFn = fn int(void* variant);
alias VariantPayloadFn = fn void*(void* variant, uint arm);
alias VariantActivateFn = fn void*(void* variant, uint arm);
alias VisitEnterFn = fn bool(void* context, Value* value);
alias VisitLeaveFn = fn void(void* context, Value* value);
alias VisitFieldFn = fn void(void* context, Field* field);
alias VisitKeyFn = fn void(void* context, Value* key);
alias VisitLeafFn = fn void(void* context, Value* value);

struct Str
{
	char* ptr;
	usz len;
}

fn String Str.str(self) => (String)self.ptr[:self.len];

struct Attribute
{
	Type type;
	void* value;
}

struct Value
{
	Type type;
	void* ptr;
	Field* via;
	uint flags;
}

struct Field
{
	Str name;
	Type type;
	usz offset;
	ushort bit_offset;
	ushort bit_size;
	uint flags;
	GetFn get;
	SetFn set;
	void* context;
	void* default_value;
	Attribute* attributes;
	usz attribute_count;
	Type owner;
	long tag;
}

struct Member
{
	Str name;
	long value;
	Attribute* attributes;
	usz attribute_count;
}

struct Param
{
	Str name;
	Type type;
	void* default_value;
}

struct Method
{
	Str name;
	Type type;
	InvokeFn invoke;
	void* context;
	uint flags;
	Attribute* attributes;
	usz attribute_count;
}

struct StringOps
{
	StringViewFn view;
	StringAssignFn assign;
}

struct ListOps
{
	ListViewFn view;
	ListResizeFn resize;
}

struct MapOps
{
	MapCountFn count;
	MapNextFn next;
	MapFindFn find;
	MapInsertFn insert;
	MapRemoveFn remove;
}

struct OptionalOps
{
	OptionalPayloadFn payload;
	OptionalSetNullFn set_null;
	OptionalSetSomeFn set_some;
}

struct VariantOps
{
	VariantActiveFn active;
	VariantPayloadFn payload;
	VariantActivateFn activate;
}

struct FieldDesc
{
	ZString name;
	Type type;
	usz offset;
	ushort bit_offset;
	ushort bit_size;
	uint flags;
	GetFn get;
	SetFn set;
	void* context;
	void* default_value;
	Attribute* attributes;
	usz attribute_count;
}

struct MethodDesc
{
	ZString name;
	Type* params;
	ZString* param_names;
	void** param_defaults;
	usz param_count;
	Type result;
	InvokeFn invoke;
	void* context;
	uint flags;
	Attribute* attributes;
	usz attribute_count;
}

struct RecordDesc
{
	ZString name;
	usz size;
	usz alignment;
	Type base;
	FieldDesc* fields;
	usz field_count;
	MethodDesc* methods;
	usz method_count;
	Attribute* attributes;
	usz attribute_count;
	void* default_value;
	DropFn drop;
	void* drop_context;
}

struct MemberDesc
{
	ZString name;
	long value;
	Attribute* attributes;
	usz attribute_count;
}

struct EnumDesc
{
	ZString name;
	Type tag;
	MemberDesc* members;
	usz member_count;
	bool is_open;
	bool is_flags;
	Attribute* attributes;
	usz attribute_count;
}

struct ArmDesc
{
	ZString name;
	Type type;
	long tag;
	Attribute* attributes;
	usz attribute_count;
}

struct VariantDesc
{
	ZString name;
	usz size;
	usz alignment;
	Type tag;
	usz tag_offset;
	usz payload_offset;
	ArmDesc* arms;
	usz arm_count;
	VariantOps* ops;
	Attribute* attributes;
	usz attribute_count;
}

struct Visitor
{
	VisitEnterFn enter;
	VisitLeaveFn leave;
	VisitFieldFn field;
	VisitKeyFn key;
	VisitLeafFn leaf;
	void* context;
}

struct JsonOptions
{
	char indent;
	bool cbor;
	bool skip_defaults;
	bool patch;
}

// ------------------------------------------------------------------- C ABI

extern fn uint fx_reflect_abi_version();
extern fn ZString fx_reflect_status_name(CInt status);
extern fn ZString fx_reflect_kind_name(Kind kind);

extern fn CInt fx_reflect_arena_create(Arena* out);
extern fn void fx_reflect_arena_destroy(Arena arena);
extern fn void* fx_reflect_arena_alloc(Arena arena, usz size, usz alignment);

extern fn Kind fx_reflect_type_kind(Type t);
extern fn Str fx_reflect_type_name(Type t);
extern fn ulong fx_reflect_type_id(Type t);
extern fn usz fx_reflect_type_size(Type t);
extern fn usz fx_reflect_type_alignment(Type t);
extern fn ushort fx_reflect_type_bits(Type t);
extern fn bool fx_reflect_type_is_signed(Type t);
extern fn Type fx_reflect_type_child(Type t);
extern fn Type fx_reflect_type_key(Type t);
extern fn usz fx_reflect_type_count(Type t);
extern fn Type fx_reflect_type_base(Type t);
extern fn bool fx_reflect_type_is(Type t, Type base);
extern fn bool fx_reflect_type_same(Type a, Type b);
extern fn usz fx_reflect_type_field_count(Type t);
extern fn Field* fx_reflect_type_field_at(Type t, usz index);
extern fn usz fx_reflect_type_field_index(Type t, char* name, usz len);
extern fn usz fx_reflect_type_member_count(Type t);
extern fn Member* fx_reflect_type_member_at(Type t, usz index);
extern fn Member* fx_reflect_type_member(Type t, char* name, usz len);
extern fn usz fx_reflect_type_param_count(Type t);
extern fn Param* fx_reflect_type_param_at(Type t, usz index);
extern fn Type fx_reflect_type_result(Type t);
extern fn usz fx_reflect_type_method_count(Type t);
extern fn Method* fx_reflect_type_method_at(Type t, usz index);
extern fn Method* fx_reflect_type_method(Type t, char* name, usz len);
extern fn void* fx_reflect_type_attribute(Type t, Type attribute);
extern fn void* fx_reflect_attribute_find(Attribute* list, usz count, Type attribute);
extern fn void* fx_reflect_type_default(Type t);
extern fn Str fx_reflect_type_suggest(Type t, char* name, usz len);
extern fn usz fx_reflect_type_describe(Type t, char* buffer, usz capacity);
extern fn ulong fx_reflect_type_fingerprint(Type t);

extern fn CInt fx_reflect_registry_create(Registry* out);
extern fn void fx_reflect_registry_destroy(Registry r);
extern fn void fx_reflect_registry_set_namer(Registry r, NamerFn namer, void* context);
extern fn CInt fx_reflect_registry_add(Registry r, Type t);
extern fn CInt fx_reflect_registry_alias(Registry r, char* name, usz len, Type t);
extern fn CInt fx_reflect_registry_retire(Registry r, char* name, usz len);
extern fn Type fx_reflect_registry_find(Registry r, char* name, usz len);
extern fn Type fx_reflect_registry_find_id(Registry r, ulong id);
extern fn usz fx_reflect_registry_count(Registry r);
extern fn Type fx_reflect_registry_at(Registry r, usz index);
extern fn Str fx_reflect_registry_suggest(Registry r, char* name, usz len);
extern fn CInt fx_reflect_registry_add_c_types(Registry r);
extern fn CInt fx_reflect_registry_define_scalar(Registry r, ZString name, Kind kind, ushort bits, bool is_signed, Type* out);
extern fn CInt fx_reflect_registry_define_string(Registry r, ZString name, usz size, usz alignment, StringOps* ops, Type* out);
extern fn CInt fx_reflect_registry_define_opaque(Registry r, ZString name, usz size, usz alignment, Type* out);
extern fn CInt fx_reflect_registry_declare_record(Registry r, ZString name, Type* out);
extern fn CInt fx_reflect_registry_define_record(Registry r, RecordDesc* desc, Type* out);
extern fn CInt fx_reflect_registry_define_enum(Registry r, EnumDesc* desc, Type* out);
extern fn CInt fx_reflect_registry_define_variant(Registry r, VariantDesc* desc, Type* out);
extern fn CInt fx_reflect_registry_pointer_to(Registry r, Type child, Type* out);
extern fn CInt fx_reflect_registry_array_of(Registry r, Type child, usz count, Type* out);
extern fn CInt fx_reflect_registry_list_of(Registry r, Type child, usz size, usz alignment, ListOps* ops, Type* out);
extern fn CInt fx_reflect_registry_optional_of(Registry r, Type child, usz size, usz alignment, OptionalOps* ops, Type* out);
extern fn CInt fx_reflect_registry_map_of(Registry r, Type key, Type value, usz size, usz alignment, MapOps* ops, Type* out);
extern fn CInt fx_reflect_registry_function_of(Registry r, Type* params, ZString* names, void** defaults, usz count, Type result, Type* out);
extern fn CInt fx_reflect_registry_add_function(Registry r, MethodDesc* desc, Method** out);
extern fn Method* fx_reflect_registry_function(Registry r, char* name, usz len);
extern fn usz fx_reflect_registry_function_count(Registry r);
extern fn Method* fx_reflect_registry_function_at(Registry r, usz index);

extern fn CInt fx_reflect_value_create(Type t, Value* out);
extern fn void fx_reflect_value_destroy(Value* v);
extern fn CInt fx_reflect_value_reset(Value* v);
extern fn CInt fx_reflect_value_field(Value* v, char* name, usz len, Value* out);
extern fn CInt fx_reflect_value_field_at(Value* v, usz index, Value* out);
extern fn CInt fx_reflect_value_index(Value* v, usz index, Value* out);
extern fn CInt fx_reflect_value_len(Value* v, usz* out);
extern fn CInt fx_reflect_value_resize(Value* v, usz count, Arena arena);
extern fn CInt fx_reflect_value_lookup(Value* v, Value* key, Value* out);
extern fn CInt fx_reflect_value_insert(Value* v, Value* key, Arena arena, Value* out);
extern fn CInt fx_reflect_value_remove(Value* v, Value* key);
extern fn CInt fx_reflect_value_next(Value* v, usz* at, Value* key, Value* item);
extern fn CInt fx_reflect_value_deref(Value* v, Value* out);
extern fn bool fx_reflect_value_is_null(Value* v);
extern fn CInt fx_reflect_value_set_null(Value* v);
extern fn CInt fx_reflect_value_unwrap(Value* v, Value* out);
extern fn CInt fx_reflect_value_unwrap_or_init(Value* v, Value* out);
extern fn Field* fx_reflect_value_active(Value* v);
extern fn CInt fx_reflect_value_activate(Value* v, char* arm, usz len, Value* payload);
extern fn CInt fx_reflect_value_get_i64(Value* v, long* out);
extern fn CInt fx_reflect_value_get_u64(Value* v, ulong* out);
extern fn CInt fx_reflect_value_get_f64(Value* v, double* out);
extern fn CInt fx_reflect_value_get_bool(Value* v, bool* out);
extern fn CInt fx_reflect_value_get_string(Value* v, Str* out);
extern fn CInt fx_reflect_value_set_i64(Value* v, long x);
extern fn CInt fx_reflect_value_set_u64(Value* v, ulong x);
extern fn CInt fx_reflect_value_set_f64(Value* v, double x);
extern fn CInt fx_reflect_value_set_bool(Value* v, bool x);
extern fn CInt fx_reflect_value_set_string(Value* v, char* text, usz len, Arena arena);
extern fn CInt fx_reflect_value_copy(Value* to, Value* from);
extern fn CInt fx_reflect_value_convert(Value* to, Value* from, Arena arena);
extern fn bool fx_reflect_value_eql(Value* a, Value* b);
extern fn ulong fx_reflect_value_hash(Value* v);

extern fn CInt fx_reflect_value_path(Value* v, char* path, usz len, Value* out);
extern fn usz fx_reflect_value_explain_path(Value* v, char* path, usz len, char* buffer, usz capacity);
extern fn CInt fx_reflect_path_compile(Type t, char* path, usz len, Path* out);
extern fn CInt fx_reflect_path_follow(Path p, Value* v, Value* out);
extern fn Type fx_reflect_path_type(Path p);
extern fn void fx_reflect_path_destroy(Path p);

extern fn usz fx_reflect_value_diff(Value* a, Value* b, DiffFn fn_, void* context);
extern fn void fx_reflect_value_visit(Value* v, Visitor* visitor);
extern fn CInt fx_reflect_method_call(Method* m, Value* self, Value* args, usz count, Value* result);
extern fn CInt fx_reflect_value_call(Value* v, char* name, usz len, Value* args, usz count, Value* result);
extern fn CInt fx_reflect_value_to_json(Value* v, JsonOptions* options, char* buffer, usz capacity, usz* needed);
extern fn CInt fx_reflect_value_from_json(Value* v, char* text, usz len, JsonOptions* options, Arena arena);

// ------------------------------------------------------------------ status

excuse
{
	TYPE_MISMATCH,
	NO_SUCH_FIELD,
	NO_SUCH_MEMBER,
	NO_SUCH_METHOD,
	NO_SUCH_KEY,
	INDEX_OUT_OF_BOUNDS,
	READ_ONLY,
	NULL_VALUE,
	OUT_OF_RANGE,
	INACTIVE_ARM,
	NOT_CALLABLE,
	ARGUMENT_COUNT,
	ARGUMENT_TYPE,
	SYNTAX,
	OUT_OF_MEMORY,
	UNSUPPORTED,
	NAME_TAKEN,
	INVALID_LAYOUT,
	UNKNOWN_TYPE,
	INVALID_ARGUMENT,
}

<*
 The excuse for a non-zero fx_reflect_status.
*>
fn fault status_fault(CInt status)
{
	switch (status)
	{
		case 1: return TYPE_MISMATCH;
		case 2: return NO_SUCH_FIELD;
		case 3: return NO_SUCH_MEMBER;
		case 4: return NO_SUCH_METHOD;
		case 5: return NO_SUCH_KEY;
		case 6: return INDEX_OUT_OF_BOUNDS;
		case 7: return READ_ONLY;
		case 8: return NULL_VALUE;
		case 9: return OUT_OF_RANGE;
		case 10: return INACTIVE_ARM;
		case 11: return NOT_CALLABLE;
		case 12: return ARGUMENT_COUNT;
		case 13: return ARGUMENT_TYPE;
		case 14: return SYNTAX;
		case 15: return OUT_OF_MEMORY;
		case 16: return UNSUPPORTED;
		case 17: return NAME_TAKEN;
		case 18: return INVALID_LAYOUT;
		case 19: return UNKNOWN_TYPE;
		default: return INVALID_ARGUMENT;
	}
}

macro void? check(CInt status) @local
{
	if (status != 0) return status_fault(status)~;
}

macro Type? made(CInt status, Type t) @local
{
	check(status)!;
	return t;
}

fn uint abi_version() => fx_reflect_abi_version();

<*
 What of an snprintf-style length fits in capacity bytes, a zero after it.
*>
fn usz clip(usz n, usz capacity) @local => n < capacity ? n : capacity > 0 ? capacity - 1 : 0;

// ------------------------------------------------------------------ arenas

fn Arena? arena()
{
	Arena a;
	check(fx_reflect_arena_create(&a))!;
	return a;
}

fn void Arena.free(self) => fx_reflect_arena_destroy(self);
fn void* Arena.alloc(self, usz size, usz alignment = 16) => fx_reflect_arena_alloc(self, size, alignment);

// ------------------------------------------------------------------- types

fn Kind Type.kind(self) => fx_reflect_type_kind(self);
fn String Type.name(self) => fx_reflect_type_name(self).str();
fn ulong Type.id(self) => fx_reflect_type_id(self);
fn usz Type.size(self) => fx_reflect_type_size(self);
fn usz Type.alignment(self) => fx_reflect_type_alignment(self);
fn ushort Type.bits(self) => fx_reflect_type_bits(self);
fn bool Type.is_signed(self) => fx_reflect_type_is_signed(self);
fn Type Type.child(self) => fx_reflect_type_child(self);
fn Type Type.key(self) => fx_reflect_type_key(self);
fn usz Type.count(self) => fx_reflect_type_count(self);
fn Type Type.base(self) => fx_reflect_type_base(self);
fn bool Type.is(self, Type base) => fx_reflect_type_is(self, base);
fn bool Type.same(self, Type other) => fx_reflect_type_same(self, other);
fn Type Type.result(self) => fx_reflect_type_result(self);
fn void* Type.default_value(self) => fx_reflect_type_default(self);
fn void* Type.attribute(self, Type attribute) => fx_reflect_type_attribute(self, attribute);
fn ulong Type.fingerprint(self) => fx_reflect_type_fingerprint(self);

<*
 A record's fields (its bases' first) or a variant's arms; members of an
 enum; parameters of a function; methods of a record.
*>
fn Field[] Type.fields(self) => fx_reflect_type_field_at(self, 0)[:fx_reflect_type_field_count(self)];
fn Member[] Type.members(self) => fx_reflect_type_member_at(self, 0)[:fx_reflect_type_member_count(self)];
fn Param[] Type.params(self) => fx_reflect_type_param_at(self, 0)[:fx_reflect_type_param_count(self)];
fn Method[] Type.methods(self) => fx_reflect_type_method_at(self, 0)[:fx_reflect_type_method_count(self)];

fn Field* Type.field(self, String name)
{
	usz i = fx_reflect_type_field_index(self, name.ptr, name.len);
	return i == usz::max ? null : fx_reflect_type_field_at(self, i);
}

fn Member* Type.member(self, String name) => fx_reflect_type_member(self, name.ptr, name.len);
fn Method* Type.method(self, String name) => fx_reflect_type_method(self, name.ptr, name.len);

<*
 The field, member or method name nearest to `name`, or "".
*>
fn String Type.suggest(self, String name) => fx_reflect_type_suggest(self, name.ptr, name.len).str();

<*
 The type in fluxion-data's schema grammar, into `buffer`.
*>
fn String Type.describe(self, char[] buffer)
{
	usz n = fx_reflect_type_describe(self, buffer.ptr, buffer.len);
	return (String)buffer[:clip(n, buffer.len)];
}

fn void* Field.attribute(&self, Type attribute) => fx_reflect_attribute_find(self.attributes, self.attribute_count, attribute);
fn void* Member.attribute(&self, Type attribute) => fx_reflect_attribute_find(self.attributes, self.attribute_count, attribute);
fn void* Method.attribute(&self, Type attribute) => fx_reflect_attribute_find(self.attributes, self.attribute_count, attribute);

<*
 Calls the method; `self_value` is its object when it takes one.
*>
fn void? Method.call(&self, Value* self_value, Value[] args = {}, Value* result = null)
	=> check(fx_reflect_method_call(self, self_value, args.ptr, args.len, result));

// ---------------------------------------------------------------- registry

fn Registry? create()
{
	Registry r;
	check(fx_reflect_registry_create(&r))!;
	return r;
}

fn void Registry.free(self) => fx_reflect_registry_destroy(self);
fn void Registry.set_namer(self, NamerFn namer, void* context = null) => fx_reflect_registry_set_namer(self, namer, context);
fn void? Registry.add(self, Type t) => check(fx_reflect_registry_add(self, t));
fn void? Registry.add_alias(self, String name, Type t) => check(fx_reflect_registry_alias(self, name.ptr, name.len, t));
<*
 Takes the type of that name out, with its other names and the types built over it, so the name can be defined
 again; the type stays as it was for what still holds it.
*>
fn void? Registry.retire(self, String name) => check(fx_reflect_registry_retire(self, name.ptr, name.len));
fn Type Registry.find(self, String name) => fx_reflect_registry_find(self, name.ptr, name.len);
fn Type Registry.find_id(self, ulong id) => fx_reflect_registry_find_id(self, id);
fn usz Registry.count(self) => fx_reflect_registry_count(self);
fn Type Registry.at(self, usz index) => fx_reflect_registry_at(self, index);
fn String Registry.suggest(self, String name) => fx_reflect_registry_suggest(self, name.ptr, name.len).str();
fn void? Registry.add_c_types(self) => check(fx_reflect_registry_add_c_types(self));

<*
 C3's primitives under C3's names: bool, ichar to ulong, float16, float,
 double, usz, isz, iptr, uptr, and String, which is a fx_reflect_str.
*>
fn void? Registry.add_c3_types(self)
{
	Type t;
	check(fx_reflect_registry_define_scalar(self, "void", VOID, 0, false, &t))!;
	check(fx_reflect_registry_define_scalar(self, "bool", BOOL, 8, false, &t))!;
	check(fx_reflect_registry_define_scalar(self, "float16", FLOAT, 16, true, &t))!;
	check(fx_reflect_registry_define_scalar(self, "float", FLOAT, 32, true, &t))!;
	check(fx_reflect_registry_define_scalar(self, "double", FLOAT, 64, true, &t))!;
	ZString[*] signed = { "ichar", "short", "int", "long" };
	ZString[*] unsigned = { "char", "ushort", "uint", "ulong" };
	foreach (i, name : signed)
	{
		check(fx_reflect_registry_define_scalar(self, name, INT, (ushort)(8 << i), true, &t))!;
		check(fx_reflect_registry_define_scalar(self, unsigned[i], INT, (ushort)(8 << i), false, &t))!;
	}
	String width = usz::size == 8 ? "long" : "int";
	String uwidth = usz::size == 8 ? "ulong" : "uint";
	self.add_alias("isz", self.find(width))!;
	self.add_alias("iptr", self.find(width))!;
	self.add_alias("usz", self.find(uwidth))!;
	self.add_alias("uptr", self.find(uwidth))!;
	check(fx_reflect_registry_define_string(self, "String", String::size, String::alignment, null, &t))!;
}

fn Type? Registry.define_scalar(self, ZString name, Kind kind, ushort bits, bool is_signed = true)
{
	Type t;
	return made(fx_reflect_registry_define_scalar(self, name, kind, bits, is_signed, &t), t);
}

fn Type? Registry.define_string(self, ZString name, usz size, usz alignment, StringOps* ops = null)
{
	Type t;
	return made(fx_reflect_registry_define_string(self, name, size, alignment, ops, &t), t);
}

fn Type? Registry.define_opaque(self, ZString name, usz size, usz alignment)
{
	Type t;
	return made(fx_reflect_registry_define_opaque(self, name, size, alignment, &t), t);
}

fn Type? Registry.declare_record(self, ZString name)
{
	Type t;
	return made(fx_reflect_registry_declare_record(self, name, &t), t);
}

fn Type? Registry.define_record(self, RecordDesc* desc)
{
	Type t;
	return made(fx_reflect_registry_define_record(self, desc, &t), t);
}

fn Type? Registry.define_enum(self, EnumDesc* desc)
{
	Type t;
	return made(fx_reflect_registry_define_enum(self, desc, &t), t);
}

fn Type? Registry.define_variant(self, VariantDesc* desc)
{
	Type t;
	return made(fx_reflect_registry_define_variant(self, desc, &t), t);
}

fn Type? Registry.pointer_to(self, Type child)
{
	Type t;
	return made(fx_reflect_registry_pointer_to(self, child, &t), t);
}

fn Type? Registry.array_of(self, Type child, usz count)
{
	Type t;
	return made(fx_reflect_registry_array_of(self, child, count, &t), t);
}

<*
 A list: with no ops, a {T* items; usz count} - a C3 slice.
*>
fn Type? Registry.list_of(self, Type child, usz size = 0, usz alignment = 0, ListOps* ops = null)
{
	Type t;
	return made(fx_reflect_registry_list_of(self, child, size, alignment, ops, &t), t);
}

fn Type? Registry.optional_of(self, Type child, usz size = 0, usz alignment = 0, OptionalOps* ops = null)
{
	Type t;
	return made(fx_reflect_registry_optional_of(self, child, size, alignment, ops, &t), t);
}

fn Type? Registry.map_of(self, Type key, Type value, usz size, usz alignment, MapOps* ops)
{
	Type t;
	return made(fx_reflect_registry_map_of(self, key, value, size, alignment, ops, &t), t);
}

fn Method*? Registry.add_function(self, MethodDesc* desc)
{
	Method* m;
	check(fx_reflect_registry_add_function(self, desc, &m))!;
	return m;
}

fn Method* Registry.function(self, String name) => fx_reflect_registry_function(self, name.ptr, name.len);

<*
 A C3 struct described by the compiler: each member found in the registry
 under its type's C3 name, so the types of its members come first. `name`
 is the record's name, the struct's own by default.

 @param $Type : "a struct"
*>
macro Type? Registry.record(self, $Type, ZString name = null, Type base = (Type)null, MethodDesc[] methods = {})
{
	FieldDesc[$Type::members.len] fields;
	$foreach $i, $m : $Type::members:
		fields[$i] = { .name = $m.name, .type = self.find($Typefrom($m.type)::name), .offset = $m.offset };
		if (fields[$i].type == (Type)null) return UNKNOWN_TYPE~;
	$endforeach
	RecordDesc d = { .name = name ?: (ZString)$Type::name, .size = $Type::size, .alignment = $Type::alignment, .base = base,
	                 .fields = &fields, .field_count = fields.len, .methods = methods.ptr, .method_count = methods.len };
	return self.define_record(&d);
}

<*
 A C3 enum described by the compiler: members by name, at their ordinals.

 @param $Type : "an enum"
*>
macro Type? Registry.enumeration(self, $Type, ZString name = null)
{
	MemberDesc[$Type::len] members;
	$foreach $i, $name : $Type::names:
		members[$i] = { .name = $name, .value = $i };
	$endforeach
	EnumDesc d = { .name = name ?: (ZString)$Type::name, .tag = self.find($Typefrom($Type::inner)::name), .members = &members, .member_count = members.len };
	return self.define_enum(&d);
}

// ------------------------------------------------------------------ values

fn Value of(Type t, void* ptr) => { t, ptr, null, 0 };
fn Value of_const(Type t, void* ptr) => { t, ptr, null, CONST };

<*
 A value of t on the heap, holding its default; free with destroy.
*>
fn Value? new(Type t)
{
	Value v;
	check(fx_reflect_value_create(t, &v))!;
	return v;
}

fn void Value.destroy(&self) => fx_reflect_value_destroy(self);
fn void? Value.reset(&self) => check(fx_reflect_value_reset(self));
fn Kind Value.kind(&self) => fx_reflect_type_kind(self.type);

fn Value? Value.field(&self, String name)
{
	Value out;
	check(fx_reflect_value_field(self, name.ptr, name.len, &out))!;
	return out;
}

fn Value? Value.field_at(&self, usz index)
{
	Value out;
	check(fx_reflect_value_field_at(self, index, &out))!;
	return out;
}

fn Value? Value.index(&self, usz index)
{
	Value out;
	check(fx_reflect_value_index(self, index, &out))!;
	return out;
}

fn usz? Value.len(&self)
{
	usz n;
	check(fx_reflect_value_len(self, &n))!;
	return n;
}

fn void? Value.resize(&self, usz count, Arena arena = (Arena)null) => check(fx_reflect_value_resize(self, count, arena));

fn Value? Value.lookup(&self, Value* key)
{
	Value out;
	check(fx_reflect_value_lookup(self, key, &out))!;
	return out;
}

fn Value? Value.insert(&self, Value* key, Arena arena = (Arena)null)
{
	Value out;
	check(fx_reflect_value_insert(self, key, arena, &out))!;
	return out;
}

fn void? Value.remove(&self, Value* key) => check(fx_reflect_value_remove(self, key));

<*
 A map's next entry: `at` starts at zero; NO_SUCH_KEY at the end.
*>
fn void? Value.next(&self, usz* at, Value* key, Value* item) => check(fx_reflect_value_next(self, at, key, item));

fn Value? Value.deref(&self)
{
	Value out;
	check(fx_reflect_value_deref(self, &out))!;
	return out;
}

fn bool Value.is_null(&self) => fx_reflect_value_is_null(self);
fn void? Value.set_null(&self) => check(fx_reflect_value_set_null(self));

fn Value? Value.unwrap(&self)
{
	Value out;
	check(fx_reflect_value_unwrap(self, &out))!;
	return out;
}

fn Value? Value.unwrap_or_init(&self)
{
	Value out;
	check(fx_reflect_value_unwrap_or_init(self, &out))!;
	return out;
}

fn Field* Value.active(&self) => fx_reflect_value_active(self);

fn Value? Value.activate(&self, String arm)
{
	Value out;
	check(fx_reflect_value_activate(self, arm.ptr, arm.len, &out))!;
	return out;
}

fn long? Value.get_i64(&self)
{
	long x;
	check(fx_reflect_value_get_i64(self, &x))!;
	return x;
}

fn ulong? Value.get_u64(&self)
{
	ulong x;
	check(fx_reflect_value_get_u64(self, &x))!;
	return x;
}

fn double? Value.get_f64(&self)
{
	double x;
	check(fx_reflect_value_get_f64(self, &x))!;
	return x;
}

fn bool? Value.get_bool(&self)
{
	bool x;
	check(fx_reflect_value_get_bool(self, &x))!;
	return x;
}

<*
 A string's text (lent), an enum's member name, a type's name.
*>
fn String? Value.get_string(&self)
{
	Str s;
	check(fx_reflect_value_get_string(self, &s))!;
	return s.str();
}

fn void? Value.set_i64(&self, long x) => check(fx_reflect_value_set_i64(self, x));
fn void? Value.set_u64(&self, ulong x) => check(fx_reflect_value_set_u64(self, x));
fn void? Value.set_f64(&self, double x) => check(fx_reflect_value_set_f64(self, x));
fn void? Value.set_bool(&self, bool x) => check(fx_reflect_value_set_bool(self, x));
fn void? Value.set_string(&self, String text, Arena arena = (Arena)null) => check(fx_reflect_value_set_string(self, text.ptr, text.len, arena));

fn void? Value.copy(&self, Value* from) => check(fx_reflect_value_copy(self, from));

<*
 From another type, by name: last year's record into this year's.
*>
fn void? Value.convert(&self, Value* from, Arena arena = (Arena)null) => check(fx_reflect_value_convert(self, from, arena));
fn bool Value.eql(&self, Value* other) => fx_reflect_value_eql(self, other);
fn ulong Value.hash(&self) => fx_reflect_value_hash(self);

<*
 "position.y", "inventory[2].name", "stats[\"health\"]".
*>
fn Value? Value.path(&self, String path)
{
	Value out;
	check(fx_reflect_value_path(self, path.ptr, path.len, &out))!;
	return out;
}

<*
 Why a path leads nowhere, in words, into `buffer`.
*>
fn String Value.explain_path(&self, String path, char[] buffer)
{
	usz n = fx_reflect_value_explain_path(self, path.ptr, path.len, buffer.ptr, buffer.len);
	return (String)buffer[:clip(n, buffer.len)];
}

<*
 Every leaf where the two differ, as a path; the number found.
*>
fn usz Value.diff(&self, Value* other, DiffFn each = null, void* context = null) => fx_reflect_value_diff(self, other, each, context);
fn void Value.visit(&self, Visitor* visitor) => fx_reflect_value_visit(self, visitor);

fn void? Value.call(&self, String name, Value[] args = {}, Value* result = null)
	=> check(fx_reflect_value_call(self, name.ptr, name.len, args.ptr, args.len, result));

<*
 Written into `buffer`; OUT_OF_MEMORY when it does not fit.
*>
fn String? Value.to_json(&self, char[] buffer, JsonOptions options = {})
{
	usz needed;
	check(fx_reflect_value_to_json(self, &options, buffer.ptr, buffer.len, &needed))!;
	if (needed > buffer.len) return OUT_OF_MEMORY~;
	return (String)buffer[:needed];
}

fn void? Value.from_json(&self, String text, Arena arena = (Arena)null, JsonOptions options = {})
	=> check(fx_reflect_value_from_json(self, text.ptr, text.len, &options, arena));

// ------------------------------------------------------------------- paths

fn Path? compile(Type t, String path)
{
	Path p;
	check(fx_reflect_path_compile(t, path.ptr, path.len, &p))!;
	return p;
}

fn Value? Path.follow(self, Value* v)
{
	Value out;
	check(fx_reflect_path_follow(self, v, &out))!;
	return out;
}

fn Type Path.result(self) => fx_reflect_path_type(self);
fn void Path.free(self) => fx_reflect_path_destroy(self);
