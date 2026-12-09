// SPDX-License-Identifier: BSL-1.0
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Fluxion.Reflect;

/// <summary>Code/Foundation/Reflection/fluxion_reflect.h, as much of it as the binding uses.</summary>
internal static unsafe partial class Native
{
    private const string Lib = "fluxion_reflect";

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_value
    {
        internal void* type;
        internal void* ptr;
        internal fx_reflect_field* via;
        internal uint flags;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_attribute
    {
        internal void* type;
        internal void* value;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_field
    {
        internal ReflectStr name;
        internal void* type;
        internal nuint offset;
        internal ushort bit_offset, bit_size;
        internal uint flags;
        internal void* get, set, context;
        internal void* default_value;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
        internal void* owner;
        internal long tag;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_member
    {
        internal ReflectStr name;
        internal long value;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_param
    {
        internal ReflectStr name;
        internal void* type;
        internal void* default_value;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_method
    {
        internal ReflectStr name;
        internal void* type;
        internal void* invoke, context;
        internal uint flags;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_field_desc
    {
        internal byte* name;
        internal void* type;
        internal nuint offset;
        internal ushort bit_offset, bit_size;
        internal uint flags;
        internal void* get, set, context;
        internal void* default_value;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_method_desc
    {
        internal byte* name;
        internal void** @params;
        internal byte** param_names;
        internal void** param_defaults;
        internal nuint param_count;
        internal void* result;
        internal void* invoke, context;
        internal uint flags;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_record_desc
    {
        internal byte* name;
        internal nuint size, alignment;
        internal void* @base;
        internal fx_reflect_field_desc* fields;
        internal nuint field_count;
        internal fx_reflect_method_desc* methods;
        internal nuint method_count;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
        internal void* default_value;
        internal void* drop, drop_context;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_member_desc
    {
        internal byte* name;
        internal long value;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_enum_desc
    {
        internal byte* name;
        internal void* tag;
        internal fx_reflect_member_desc* members;
        internal nuint member_count;
        internal byte is_open, is_flags;
        internal fx_reflect_attribute* attributes;
        internal nuint attribute_count;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_reflect_json_options
    {
        internal byte indent, cbor, skip_defaults, patch;
    }

    // Lookups that never call back into managed code skip the GC transition.
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial uint fx_reflect_abi_version();
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial byte* fx_reflect_status_name(int status);

    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_arena_create(void** arena);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial void fx_reflect_arena_destroy(void* arena);

    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial int fx_reflect_type_kind(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial ReflectStr fx_reflect_type_name(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial ulong fx_reflect_type_id(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_size(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_alignment(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial ushort fx_reflect_type_bits(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_type_child(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_type_key(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_count(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_type_base(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_type_result(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial byte fx_reflect_type_is(void* t, void* b);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial byte fx_reflect_type_same(void* a, void* b);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_field_count(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial fx_reflect_field* fx_reflect_type_field_at(void* t, nuint i);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_field_index(void* t, byte* name, nuint len);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_member_count(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial fx_reflect_member* fx_reflect_type_member_at(void* t, nuint i);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_param_count(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial fx_reflect_param* fx_reflect_type_param_at(void* t, nuint i);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_type_method_count(void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial fx_reflect_method* fx_reflect_type_method_at(void* t, nuint i);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial fx_reflect_method* fx_reflect_type_method(void* t, byte* name, nuint len);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_type_attribute(void* t, void* attribute);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_attribute_find(fx_reflect_attribute* list, nuint count, void* attribute);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial ReflectStr fx_reflect_type_suggest(void* t, byte* name, nuint len);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_reflect_type_describe(void* t, byte* buffer, nuint capacity);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial ulong fx_reflect_type_fingerprint(void* t);

    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_create(void** r);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial void fx_reflect_registry_destroy(void* r);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_alias(void* r, byte* name, nuint len, void* t);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_retire(void* r, byte* name, nuint len);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_registry_find(void* r, byte* name, nuint len);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_registry_find_id(void* r, ulong id);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial nuint fx_reflect_registry_count(void* r);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial void* fx_reflect_registry_at(void* r, nuint i);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial ReflectStr fx_reflect_registry_suggest(void* r, byte* name, nuint len);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_add_c_types(void* r);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_define_scalar(void* r, byte* name, int kind, ushort bits, byte is_signed, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_define_string(void* r, byte* name, nuint size, nuint alignment, void* ops, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_define_opaque(void* r, byte* name, nuint size, nuint alignment, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_declare_record(void* r, byte* name, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_define_record(void* r, fx_reflect_record_desc* d, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_define_enum(void* r, fx_reflect_enum_desc* d, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_pointer_to(void* r, void* child, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_array_of(void* r, void* child, nuint count, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_list_of(void* r, void* child, nuint size, nuint alignment, void* ops, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_optional_of(void* r, void* child, nuint size, nuint alignment, void* ops, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_registry_add_function(void* r, fx_reflect_method_desc* d, fx_reflect_method** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl), typeof(CallConvSuppressGCTransition)])] internal static partial fx_reflect_method* fx_reflect_registry_function(void* r, byte* name, nuint len);

    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_create(void* t, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial void fx_reflect_value_destroy(fx_reflect_value* v);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_reset(fx_reflect_value* v);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_field(fx_reflect_value* v, byte* name, nuint len, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_field_at(fx_reflect_value* v, nuint i, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_index(fx_reflect_value* v, nuint i, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_len(fx_reflect_value* v, nuint* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_resize(fx_reflect_value* v, nuint count, void* arena);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_lookup(fx_reflect_value* v, fx_reflect_value* key, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_deref(fx_reflect_value* v, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial byte fx_reflect_value_is_null(fx_reflect_value* v);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_set_null(fx_reflect_value* v);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_unwrap(fx_reflect_value* v, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_unwrap_or_init(fx_reflect_value* v, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_activate(fx_reflect_value* v, byte* arm, nuint len, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_get_i64(fx_reflect_value* v, long* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_get_u64(fx_reflect_value* v, ulong* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_get_f64(fx_reflect_value* v, double* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_get_bool(fx_reflect_value* v, byte* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_get_string(fx_reflect_value* v, ReflectStr* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_set_i64(fx_reflect_value* v, long x);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_set_u64(fx_reflect_value* v, ulong x);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_set_f64(fx_reflect_value* v, double x);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_set_bool(fx_reflect_value* v, byte x);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_set_string(fx_reflect_value* v, byte* text, nuint len, void* arena);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_copy(fx_reflect_value* to, fx_reflect_value* from);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_convert(fx_reflect_value* to, fx_reflect_value* from, void* arena);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial byte fx_reflect_value_eql(fx_reflect_value* a, fx_reflect_value* b);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial ulong fx_reflect_value_hash(fx_reflect_value* v);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_path(fx_reflect_value* v, byte* path, nuint len, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_reflect_value_explain_path(fx_reflect_value* v, byte* path, nuint len, byte* buffer, nuint capacity);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_path_compile(void* t, byte* path, nuint len, void** out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_path_follow(void* p, fx_reflect_value* v, fx_reflect_value* out_);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial void* fx_reflect_path_type(void* p);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial void fx_reflect_path_destroy(void* p);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_reflect_value_diff(fx_reflect_value* a, fx_reflect_value* b, delegate* unmanaged[Cdecl]<void*, byte*, nuint, fx_reflect_value*, fx_reflect_value*, byte> fn, void* context);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_method_call(fx_reflect_method* m, fx_reflect_value* self, fx_reflect_value* args, nuint count, fx_reflect_value* result);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_call(fx_reflect_value* v, byte* name, nuint len, fx_reflect_value* args, nuint count, fx_reflect_value* result);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_to_json(fx_reflect_value* v, fx_reflect_json_options* options, byte* buffer, nuint capacity, nuint* needed);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_reflect_value_from_json(fx_reflect_value* v, byte* text, nuint len, fx_reflect_json_options* options, void* arena);
}
