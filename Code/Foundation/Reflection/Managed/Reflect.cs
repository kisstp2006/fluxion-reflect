// SPDX-License-Identifier: BSL-1.0
using System.Diagnostics.CodeAnalysis;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using static Fluxion.Reflect.Native;

namespace Fluxion.Reflect;

public enum ReflectStatus
{
    Ok, TypeMismatch, NoSuchField, NoSuchMember, NoSuchMethod, NoSuchKey, IndexOutOfBounds, ReadOnly, Null, OutOfRange, InactiveArm,
    NotCallable, ArgumentCount, ArgumentType, Syntax, OutOfMemory, Unsupported, NameTaken, InvalidLayout, UnknownType, InvalidArgument,
}

public enum ReflectKind { Void, Bool, Int, Float, Enum, Pointer, String, Array, List, Map, Record, Variant, Optional, Function, Opaque, Type }

/// <summary>What the C core refused.</summary>
public sealed class ReflectException(ReflectStatus status, string message) : Exception(message)
{
    public ReflectStatus Status { get; } = status;
}

/// <summary>UTF-8 text as a pointer and a length: fx_reflect_str, and the "ReflectStr" type AddClrTypes registers.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly unsafe struct ReflectStr(byte* ptr, nuint length)
{
    public readonly byte* Ptr = ptr;
    public readonly nuint Length = length;
    public ReadOnlySpan<byte> Utf8 => new(Ptr, (int)Length);
    public override string ToString() => Encoding.UTF8.GetString(Utf8);
}

/// <summary>JSON or CBOR, as fx_reflect_json_options says.</summary>
public readonly record struct JsonOptions(byte Indent = 0, bool Cbor = false, bool SkipDefaults = false, bool Patch = false)
{
    internal fx_reflect_json_options Native => new() { indent = Indent, cbor = (byte)(Cbor ? 1 : 0), skip_defaults = (byte)(SkipDefaults ? 1 : 0), patch = (byte)(Patch ? 1 : 0) };
}

public static unsafe class FluxionReflect
{
    public const uint TakesSelf = 1;
    public static uint AbiVersion => fx_reflect_abi_version();

    internal static void Check(int status)
    {
        if (status != 0) throw new ReflectException((ReflectStatus)status, Marshal.PtrToStringUTF8((nint)fx_reflect_status_name(status)) ?? "error");
    }

    /// <summary>Text as zero-terminated UTF-8 on the native heap, for a name the C core copies.</summary>
    internal static byte* Z(string text)
    {
        int n = Encoding.UTF8.GetByteCount(text);
        var p = (byte*)NativeMemory.Alloc((nuint)n + 1);
        Encoding.UTF8.GetBytes(text, new Span<byte>(p, n));
        p[n] = 0;
        return p;
    }

    /// <summary>Text as UTF-8: in room (on the caller's stack) when it fits.</summary>
    internal static ReadOnlySpan<byte> Utf8(string text, Span<byte> room) =>
        Encoding.UTF8.GetMaxByteCount(text.Length) > room.Length ? Encoding.UTF8.GetBytes(text) : room[..Encoding.UTF8.GetBytes(text, room)];
}

/// <summary>A description of a type, owned by its registry.</summary>
public readonly unsafe struct ReflectType(void* handle) : IEquatable<ReflectType>
{
    internal readonly void* Handle = handle;
    /// <summary>The native <c>fx_reflect_type*</c>, for another library's C API.</summary>
    public nint Pointer => (nint)Handle;
    public bool IsNull => Handle == null;
    public ReflectKind Kind => (ReflectKind)fx_reflect_type_kind(Handle);
    public string Name => fx_reflect_type_name(Handle).ToString();
    /// <summary>The name hashed: the same in every build, language and process.</summary>
    public ulong Id => fx_reflect_type_id(Handle);
    public int Size => (int)fx_reflect_type_size(Handle);
    public int Alignment => (int)fx_reflect_type_alignment(Handle);
    public int Bits => fx_reflect_type_bits(Handle);
    public ReflectType Child => new(fx_reflect_type_child(Handle));
    public ReflectType Key => new(fx_reflect_type_key(Handle));
    public int Count => (int)fx_reflect_type_count(Handle);
    public ReflectType Base => new(fx_reflect_type_base(Handle));
    public ReflectType Result => new(fx_reflect_type_result(Handle));
    public bool Is(ReflectType @base) => fx_reflect_type_is(Handle, @base.Handle) != 0;
    public bool Same(ReflectType other) => fx_reflect_type_same(Handle, other.Handle) != 0;

    public int FieldCount => (int)fx_reflect_type_field_count(Handle);
    public ReflectField Field(int index) => new(fx_reflect_type_field_at(Handle, (nuint)index));
    public ReflectField? Field(string name)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        nuint i;
        fixed (byte* p = s) i = fx_reflect_type_field_index(Handle, p, (nuint)s.Length);
        return i == nuint.MaxValue ? null : Field((int)i);
    }

    public int MemberCount => (int)fx_reflect_type_member_count(Handle);
    public (string Name, long Value) Member(int index)
    {
        var m = fx_reflect_type_member_at(Handle, (nuint)index);
        return (m->name.ToString(), m->value);
    }

    public int ParamCount => (int)fx_reflect_type_param_count(Handle);
    public (string Name, ReflectType Type) Param(int index)
    {
        var p = fx_reflect_type_param_at(Handle, (nuint)index);
        return (p->name.ToString(), new ReflectType(p->type));
    }

    public int MethodCount => (int)fx_reflect_type_method_count(Handle);
    public ReflectMethod Method(int index) => new(fx_reflect_type_method_at(Handle, (nuint)index));
    public ReflectMethod? Method(string name)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fx_reflect_method* m;
        fixed (byte* p = s) m = fx_reflect_type_method(Handle, p, (nuint)s.Length);
        return m == null ? null : new ReflectMethod(m);
    }

    /// <summary>An attribute's value, found by the attribute's type; null if none.</summary>
    public void* Attribute(ReflectType attribute) => fx_reflect_type_attribute(Handle, attribute.Handle);

    /// <summary>The field, member or method name nearest to name, or "".</summary>
    public string Suggest(string name)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fixed (byte* p = s) return fx_reflect_type_suggest(Handle, p, (nuint)s.Length).ToString();
    }

    /// <summary>The type in fluxion-data's schema grammar.</summary>
    public string Describe()
    {
        nuint n = fx_reflect_type_describe(Handle, null, 0);
        var buffer = new byte[n + 1];
        fixed (byte* p = buffer) fx_reflect_type_describe(Handle, p, n + 1);
        return Encoding.UTF8.GetString(buffer, 0, (int)n);
    }

    public ulong Fingerprint => fx_reflect_type_fingerprint(Handle);

    public bool Equals(ReflectType other) => Handle == other.Handle;
    public override bool Equals(object? o) => o is ReflectType t && Equals(t);
    public override int GetHashCode() => ((nint)Handle).GetHashCode();
    public override string ToString() => IsNull ? "(none)" : Name;
}

/// <summary>A record's field or a variant's arm.</summary>
public readonly unsafe struct ReflectField
{
    private readonly fx_reflect_field* f;
    internal ReflectField(fx_reflect_field* f) => this.f = f;
    public string Name => f->name.ToString();
    /// <summary>The name's UTF-8, which looks the field up again with no hash.</summary>
    public ReflectStr Utf8Name => f->name;
    public ReflectType Type => new(f->type);
    public int Offset => (int)f->offset;
    public int BitOffset => f->bit_offset;
    public int BitSize => f->bit_size;
    public bool IsProperty => f->get != null;
    public ReflectType Owner => new(f->owner);
    public long Tag => f->tag;
    public void* Attribute(ReflectType attribute) => fx_reflect_attribute_find(f->attributes, f->attribute_count, attribute.Handle);
}

/// <summary>A method of a record, or a free function.</summary>
public readonly unsafe struct ReflectMethod
{
    internal readonly fx_reflect_method* M;
    internal ReflectMethod(fx_reflect_method* m) => M = m;
    public string Name => M->name.ToString();
    public ReflectType Type => new(M->type);
    public bool TakesSelf => (M->flags & FluxionReflect.TakesSelf) != 0;
    public void* Attribute(ReflectType attribute) => fx_reflect_attribute_find(M->attributes, M->attribute_count, attribute.Handle);

    /// <summary>self is its object, when it takes one.</summary>
    public void Call(Value self, ReadOnlySpan<Value> args = default, Value? result = null)
    {
        var r = result.GetValueOrDefault();
        fixed (Value* a = args)
            FluxionReflect.Check(fx_reflect_method_call(M, &self.V, (fx_reflect_value*)a, (nuint)args.Length, result.HasValue ? &r.V : null));
    }
}

/// <summary>A method a record is described with: invoke gets each argument's address, the object's first.</summary>
public readonly unsafe struct MethodSpec(string name, delegate* unmanaged[Cdecl]<void*, void**, void*, void> invoke, ReflectType result,
                                        ReflectType[] @params, bool takesSelf = true, void* context = null)
{
    public readonly string Name = name;
    public readonly delegate* unmanaged[Cdecl]<void*, void**, void*, void> Invoke = invoke;
    public readonly ReflectType Result = result;
    public readonly ReflectType[] Params = @params;
    public readonly bool TakesSelf = takesSelf;
    public readonly void* Context = context;
}

/// <summary>Where text and lists read in are kept, all freed at once.</summary>
public sealed unsafe class Arena : IDisposable
{
    internal void* Handle;

    public Arena()
    {
        void* a;
        FluxionReflect.Check(fx_reflect_arena_create(&a));
        Handle = a;
    }

    public void Dispose()
    {
        if (Handle != null) fx_reflect_arena_destroy(Handle);
        Handle = null;
    }
}

/// <summary>Types by name and by id. Built at start-up; read from any thread afterwards.</summary>
public sealed unsafe class Registry : IDisposable
{
    internal void* Handle;
    private readonly Dictionary<Type, ReflectType> clr = [];
    /// <summary>The native <c>fx_reflect_registry*</c>, for another library's C API.</summary>
    public nint Pointer => (nint)Handle;

    public Registry()
    {
        void* r;
        FluxionReflect.Check(fx_reflect_registry_create(&r));
        Handle = r;
    }

    public void Dispose()
    {
        if (Handle != null) fx_reflect_registry_destroy(Handle);
        Handle = null;
    }

    public ReflectType Find(string name) => Find(FluxionReflect.Utf8(name, stackalloc byte[256]));

    public ReflectType Find(ReadOnlySpan<byte> utf8)
    {
        fixed (byte* p = utf8) return new(fx_reflect_registry_find(Handle, p, (nuint)utf8.Length));
    }

    public ReflectType FindId(ulong id) => new(fx_reflect_registry_find_id(Handle, id));
    public int Count => (int)fx_reflect_registry_count(Handle);
    public ReflectType At(int index) => new(fx_reflect_registry_at(Handle, (nuint)index));

    public string Suggest(string name)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fixed (byte* p = s) return fx_reflect_registry_suggest(Handle, p, (nuint)s.Length).ToString();
    }

    public void Alias(string name, ReflectType type)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fixed (byte* p = s) FluxionReflect.Check(fx_reflect_registry_alias(Handle, p, (nuint)s.Length, type.Handle));
    }

    /// <summary>Takes the type called <paramref name="name"/> out, with its other names and the types built over it, so
    /// the name can be defined again, as code loaded again lays it out otherwise. The type stays as it was for what
    /// still holds it; a record with a field of it keeps it too, until that is retired and defined again.</summary>
    public void Retire(string name)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fixed (byte* p = s) FluxionReflect.Check(fx_reflect_registry_retire(Handle, p, (nuint)s.Length));
    }

    public void AddCTypes() => FluxionReflect.Check(fx_reflect_registry_add_c_types(Handle));

    /// <summary>C#'s primitives under C#'s names - bool, sbyte to ulong, char, Half, float, double, nint, nuint - and ReflectStr.</summary>
    public void AddClrTypes()
    {
        Scalar<bool>("bool", ReflectKind.Bool, 8, false);
        Scalar<sbyte>("sbyte", ReflectKind.Int, 8, true);
        Scalar<byte>("byte", ReflectKind.Int, 8, false);
        Scalar<short>("short", ReflectKind.Int, 16, true);
        Scalar<ushort>("ushort", ReflectKind.Int, 16, false);
        Scalar<char>("char", ReflectKind.Int, 16, false);
        Scalar<int>("int", ReflectKind.Int, 32, true);
        Scalar<uint>("uint", ReflectKind.Int, 32, false);
        Scalar<long>("long", ReflectKind.Int, 64, true);
        Scalar<ulong>("ulong", ReflectKind.Int, 64, false);
        Scalar<Half>("Half", ReflectKind.Float, 16, true);
        Scalar<float>("float", ReflectKind.Float, 32, true);
        Scalar<double>("double", ReflectKind.Float, 64, true);
        Scalar<nint>("nint", ReflectKind.Int, (ushort)(sizeof(nint) * 8), true);
        Scalar<nuint>("nuint", ReflectKind.Int, (ushort)(sizeof(nint) * 8), false);
        var name = FluxionReflect.Z("ReflectStr");
        void* t;
        try { FluxionReflect.Check(fx_reflect_registry_define_string(Handle, name, (nuint)sizeof(ReflectStr), (nuint)sizeof(nint), null, &t)); }
        finally { NativeMemory.Free(name); }
        clr[typeof(ReflectStr)] = new(t);
    }

    public ReflectType DefineScalar(string name, ReflectKind kind, int bits, bool isSigned)
    {
        var z = FluxionReflect.Z(name);
        void* t;
        try { FluxionReflect.Check(fx_reflect_registry_define_scalar(Handle, z, (int)kind, (ushort)bits, (byte)(isSigned ? 1 : 0), &t)); }
        finally { NativeMemory.Free(z); }
        return new(t);
    }

    private void Scalar<T>(string name, ReflectKind kind, int bits, bool isSigned) => clr[typeof(T)] = DefineScalar(name, kind, bits, isSigned);

    public ReflectType DefineOpaque(string name, int size, int alignment) => Make(name, (r, z, t) => fx_reflect_registry_define_opaque(r, z, (nuint)size, (nuint)alignment, t));
    /// <summary>A record named now and described later: a tree's node may hold a list of nodes.</summary>
    public ReflectType DeclareRecord(string name) => Make(name, (r, z, t) => fx_reflect_registry_declare_record(r, z, t));
    public ReflectType PointerTo(ReflectType child) => Make(null, (r, _, t) => fx_reflect_registry_pointer_to(r, child.Handle, t));
    public ReflectType ArrayOf(ReflectType child, int count) => Make(null, (r, _, t) => fx_reflect_registry_array_of(r, child.Handle, (nuint)count, t));
    /// <summary>A {T* items; nuint count} the arena grows.</summary>
    public ReflectType ListOf(ReflectType child) => Make(null, (r, _, t) => fx_reflect_registry_list_of(r, child.Handle, 0, 0, null, t));
    /// <summary>The value, then a bool saying it is there.</summary>
    public ReflectType OptionalOf(ReflectType child) => Make(null, (r, _, t) => fx_reflect_registry_optional_of(r, child.Handle, 0, 0, null, t));

    private delegate int Maker(void* registry, byte* name, void** type);

    private ReflectType Make(string? name, Maker make)
    {
        var z = name == null ? null : FluxionReflect.Z(name);
        void* t;
        try { FluxionReflect.Check(make(Handle, z, &t)); }
        finally { NativeMemory.Free(z); }
        return new(t);
    }

    /// <summary>The registry's type for a C# type: a primitive, or one Record or Enum described.</summary>
    public ReflectType Of<T>() => Of(typeof(T));

    public ReflectType Of(Type type)
    {
        if (clr.TryGetValue(type, out var t)) return t;
        if (type.IsPointer) return clr[type] = PointerTo(Of(type.GetElementType()!));
        return Find(type.Name);
    }

    /// <summary>A C# enum: its members by name, over its underlying type.</summary>
    public ReflectType Enum<T>(string? name = null, bool isFlags = false) where T : unmanaged, Enum
    {
        var names = System.Enum.GetNames<T>();
        var values = System.Enum.GetValuesAsUnderlyingType<T>();
        var members = new EnumMember[names.Length];
        for (int i = 0; i < names.Length; i++) members[i] = new(names[i], Convert.ToInt64(values.GetValue(i)));
        return clr[typeof(T)] = DefineEnum(name ?? typeof(T).Name, Of(System.Enum.GetUnderlyingType(typeof(T))), members,
                                           isFlags || typeof(T).IsDefined(typeof(FlagsAttribute)));
    }

    /// <summary>An enum from its members' names and values over its tag type, with nothing asked of .NET's reflection:
    /// what a source generator writes, and what NativeAOT keeps.</summary>
    public ReflectType DefineEnum(string name, ReflectType tag, ReadOnlySpan<EnumMember> members, bool isFlags = false)
    {
        var descs = new fx_reflect_member_desc[members.Length];
        var z = FluxionReflect.Z(name);
        try
        {
            for (int i = 0; i < members.Length; i++) descs[i] = new() { name = FluxionReflect.Z(members[i].Name), value = members[i].Value };
            fixed (fx_reflect_member_desc* m = descs)
            {
                var d = new fx_reflect_enum_desc { name = z, tag = tag.Handle, members = m, member_count = (nuint)descs.Length, is_flags = (byte)(isFlags ? 1 : 0) };
                void* t;
                FluxionReflect.Check(fx_reflect_registry_define_enum(Handle, &d, &t));
                return new(t);
            }
        }
        finally
        {
            NativeMemory.Free(z);
            foreach (var m in descs) NativeMemory.Free(m.name);
        }
    }

    /// <summary>A record from its size, alignment and fields at their offsets, with nothing asked of .NET's
    /// reflection: a struct whose layout a source generator wrote.</summary>
    public ReflectType DefineRecord(string name, int size, int alignment, ReadOnlySpan<RecordField> fields, ReflectType @base = default)
    {
        var descs = new fx_reflect_field_desc[fields.Length];
        var z = FluxionReflect.Z(name);
        try
        {
            for (int i = 0; i < fields.Length; i++)
            {
                if (fields[i].Type.IsNull) throw new ReflectException(ReflectStatus.UnknownType, $"{name}.{fields[i].Name}: no type");
                descs[i] = new() { name = FluxionReflect.Z(fields[i].Name), type = fields[i].Type.Handle, offset = (nuint)fields[i].Offset };
            }
            fixed (fx_reflect_field_desc* f = descs)
            {
                var d = new fx_reflect_record_desc
                {
                    name = z, size = (nuint)size, alignment = (nuint)alignment, @base = @base.Handle, fields = f, field_count = (nuint)descs.Length,
                };
                void* t;
                FluxionReflect.Check(fx_reflect_registry_define_record(Handle, &d, &t));
                return new(t);
            }
        }
        finally
        {
            NativeMemory.Free(z);
            foreach (var f in descs) NativeMemory.Free(f.name);
        }
    }

    /// <summary>
    /// A C# struct described from its fields: each found by its type (a primitive, a
    /// ReflectStr, or a struct or enum described before), at the offset the runtime
    /// gives it. Names are the fields' own.
    /// </summary>
    public ReflectType Record<[DynamicallyAccessedMembers(DynamicallyAccessedMemberTypes.PublicFields | DynamicallyAccessedMemberTypes.NonPublicFields)] T>(
        string? name = null, ReflectType @base = default, params ReadOnlySpan<MethodSpec> methods) where T : unmanaged
    {
        var fields = typeof(T).GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic);
        var descs = new fx_reflect_field_desc[fields.Length];
        var methodDescs = new fx_reflect_method_desc[methods.Length];
        var owned = new List<nint>();
        byte* Own(string s)
        {
            var p = FluxionReflect.Z(s);
            owned.Add((nint)p);
            return p;
        }
        try
        {
            for (int i = 0; i < fields.Length; i++)
            {
                var type = Of(fields[i].FieldType);
                if (type.IsNull) throw new ReflectException(ReflectStatus.UnknownType, $"{typeof(T).Name}.{fields[i].Name}: no type {fields[i].FieldType.Name}");
                descs[i] = new() { name = Own(fields[i].Name), type = type.Handle, offset = (nuint)Marshal.OffsetOf<T>(fields[i].Name) };
            }
            for (int i = 0; i < methods.Length; i++)
            {
                var m = methods[i];
                var ps = (void**)NativeMemory.Alloc((nuint)Math.Max(m.Params.Length, 1), (nuint)sizeof(void*));
                owned.Add((nint)ps);
                for (int k = 0; k < m.Params.Length; k++) ps[k] = m.Params[k].Handle;
                methodDescs[i] = new()
                {
                    name = Own(m.Name), @params = ps, param_count = (nuint)m.Params.Length, result = m.Result.Handle, invoke = m.Invoke,
                    context = m.Context, flags = m.TakesSelf ? FluxionReflect.TakesSelf : 0,
                };
            }
            fixed (fx_reflect_field_desc* f = descs)
            fixed (fx_reflect_method_desc* md = methodDescs)
            {
                var d = new fx_reflect_record_desc
                {
                    name = Own(name ?? typeof(T).Name), size = (nuint)sizeof(T), alignment = (nuint)AlignOf<T>(), @base = @base.Handle,
                    fields = f, field_count = (nuint)descs.Length, methods = md, method_count = (nuint)methodDescs.Length,
                };
                void* t;
                FluxionReflect.Check(fx_reflect_registry_define_record(Handle, &d, &t));
                return clr[typeof(T)] = new(t);
            }
        }
        finally
        {
            foreach (var p in owned) NativeMemory.Free((void*)p);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Padded<T> where T : unmanaged
    {
        public byte Head;
        public T Item;
    }

    private static int AlignOf<T>() where T : unmanaged => sizeof(Padded<T>) - sizeof(T);

    /// <summary>A free function, callable by name.</summary>
    public ReflectMethod AddFunction(MethodSpec spec)
    {
        var z = FluxionReflect.Z(spec.Name);
        var ps = stackalloc void*[Math.Max(spec.Params.Length, 1)];
        for (int k = 0; k < spec.Params.Length; k++) ps[k] = spec.Params[k].Handle;
        try
        {
            var d = new fx_reflect_method_desc
            {
                name = z, @params = ps, param_count = (nuint)spec.Params.Length, result = spec.Result.Handle, invoke = spec.Invoke, context = spec.Context,
            };
            fx_reflect_method* m;
            FluxionReflect.Check(fx_reflect_registry_add_function(Handle, &d, &m));
            return new(m);
        }
        finally { NativeMemory.Free(z); }
    }

    public ReflectMethod? Function(string name)
    {
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fx_reflect_method* m;
        fixed (byte* p = s) m = fx_reflect_registry_function(Handle, p, (nuint)s.Length);
        return m == null ? null : new ReflectMethod(m);
    }
}

/// <summary>
/// A type and an address: a place holding a value. The address must stay put while the
/// value is used - native memory, a stack local, or something pinned.
/// </summary>
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Value
{
    internal fx_reflect_value V;

    public Value(ReflectType type, void* ptr, bool readOnly = false) => V = new() { type = type.Handle, ptr = ptr, flags = readOnly ? 1u : 0 };

    /// <summary>x seen through type; x must not move (a local, or pinned).</summary>
    public static Value Of<T>(ReflectType type, ref T x) where T : unmanaged => new(type, Unsafe.AsPointer(ref x));

    public readonly ReflectType Type => new(V.type);
    public readonly void* Address => V.ptr;
    public readonly ReflectKind Kind => Type.Kind;

    /// <summary>A new value on the native heap holding the type's default; Destroy frees it.</summary>
    public static Value Create(ReflectType type)
    {
        Value v;
        FluxionReflect.Check(fx_reflect_value_create(type.Handle, &v.V));
        return v;
    }

    public readonly void Destroy()
    {
        var v = V;
        fx_reflect_value_destroy(&v);
    }

    public readonly void Reset()
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_reset(&v));
    }

    public readonly Value Field(string name) => Field(FluxionReflect.Utf8(name, stackalloc byte[256]));

    public readonly Value Field(ReadOnlySpan<byte> utf8)
    {
        var v = V;
        Value o;
        fixed (byte* p = utf8) FluxionReflect.Check(fx_reflect_value_field(&v, p, (nuint)utf8.Length, &o.V));
        return o;
    }

    public readonly Value Field(ReflectStr name)
    {
        var v = V;
        Value o;
        FluxionReflect.Check(fx_reflect_value_field(&v, name.Ptr, name.Length, &o.V));
        return o;
    }

    public readonly Value FieldAt(int index)
    {
        var v = V;
        Value o;
        FluxionReflect.Check(fx_reflect_value_field_at(&v, (nuint)index, &o.V));
        return o;
    }

    public readonly Value this[int index]
    {
        get
        {
            var v = V;
            Value o;
            FluxionReflect.Check(fx_reflect_value_index(&v, (nuint)index, &o.V));
            return o;
        }
    }

    public readonly int Length
    {
        get
        {
            var v = V;
            nuint n;
            FluxionReflect.Check(fx_reflect_value_len(&v, &n));
            return (int)n;
        }
    }

    public readonly void Resize(int count, Arena? arena = null)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_resize(&v, (nuint)count, arena == null ? null : arena.Handle));
    }

    public readonly Value Lookup(Value key)
    {
        var v = V;
        Value o;
        FluxionReflect.Check(fx_reflect_value_lookup(&v, &key.V, &o.V));
        return o;
    }

    public readonly Value Deref()
    {
        var v = V;
        Value o;
        FluxionReflect.Check(fx_reflect_value_deref(&v, &o.V));
        return o;
    }

    public readonly bool IsNull
    {
        get
        {
            var v = V;
            return fx_reflect_value_is_null(&v) != 0;
        }
    }

    public readonly void SetNull()
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_set_null(&v));
    }

    public readonly Value Unwrap(bool orInit = false)
    {
        var v = V;
        Value o;
        FluxionReflect.Check(orInit ? fx_reflect_value_unwrap_or_init(&v, &o.V) : fx_reflect_value_unwrap(&v, &o.V));
        return o;
    }

    public readonly Value Activate(string arm)
    {
        var v = V;
        var s = FluxionReflect.Utf8(arm, stackalloc byte[256]);
        Value o;
        fixed (byte* p = s) FluxionReflect.Check(fx_reflect_value_activate(&v, p, (nuint)s.Length, &o.V));
        return o;
    }

    public readonly double GetDouble()
    {
        var v = V;
        double x;
        FluxionReflect.Check(fx_reflect_value_get_f64(&v, &x));
        return x;
    }

    public readonly long GetInt64()
    {
        var v = V;
        long x;
        FluxionReflect.Check(fx_reflect_value_get_i64(&v, &x));
        return x;
    }

    public readonly ulong GetUInt64()
    {
        var v = V;
        ulong x;
        FluxionReflect.Check(fx_reflect_value_get_u64(&v, &x));
        return x;
    }

    public readonly bool GetBool()
    {
        var v = V;
        byte x;
        FluxionReflect.Check(fx_reflect_value_get_bool(&v, &x));
        return x != 0;
    }

    /// <summary>A string's text, an enum's member name, a type's name.</summary>
    public readonly string GetString()
    {
        var v = V;
        ReflectStr s;
        FluxionReflect.Check(fx_reflect_value_get_string(&v, &s));
        return s.ToString();
    }

    public readonly void SetDouble(double x)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_set_f64(&v, x));
    }

    public readonly void SetInt64(long x)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_set_i64(&v, x));
    }

    public readonly void SetUInt64(ulong x)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_set_u64(&v, x));
    }

    public readonly void SetBool(bool x)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_set_bool(&v, (byte)(x ? 1 : 0)));
    }

    /// <summary>A string, kept in the arena; an enum by member name; a number written as text.</summary>
    public readonly void SetString(string text, Arena? arena = null)
    {
        var v = V;
        var s = FluxionReflect.Utf8(text, stackalloc byte[256]);
        fixed (byte* p = s) FluxionReflect.Check(fx_reflect_value_set_string(&v, p, (nuint)s.Length, arena == null ? null : arena.Handle));
    }

    public readonly void CopyFrom(Value from)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_copy(&v, &from.V));
    }

    /// <summary>From another type, by name: last year's record into this year's.</summary>
    public readonly void ConvertFrom(Value from, Arena? arena = null)
    {
        var v = V;
        FluxionReflect.Check(fx_reflect_value_convert(&v, &from.V, arena == null ? null : arena.Handle));
    }

    public readonly bool ContentEquals(Value other)
    {
        var v = V;
        return fx_reflect_value_eql(&v, &other.V) != 0;
    }

    public readonly ulong ContentHash()
    {
        var v = V;
        return fx_reflect_value_hash(&v);
    }

    /// <summary>"position.y", "inventory[2].name", "stats[\"health\"]".</summary>
    public readonly Value Path(string path)
    {
        var v = V;
        var s = FluxionReflect.Utf8(path, stackalloc byte[256]);
        Value o;
        fixed (byte* p = s) FluxionReflect.Check(fx_reflect_value_path(&v, p, (nuint)s.Length, &o.V));
        return o;
    }

    /// <summary>Why a path leads nowhere, with the name probably meant.</summary>
    public readonly string ExplainPath(string path)
    {
        var v = V;
        var buffer = new byte[512];
        var s = FluxionReflect.Utf8(path, stackalloc byte[256]);
        nuint n;
        fixed (byte* b = buffer)
        fixed (byte* p = s)
            n = fx_reflect_value_explain_path(&v, p, (nuint)s.Length, b, (nuint)buffer.Length);
        return Encoding.UTF8.GetString(buffer, 0, (int)Math.Min(n, (nuint)buffer.Length - 1));
    }

    /// <summary>Every leaf where the two differ, as paths.</summary>
    public readonly List<string> Diff(Value other)
    {
        var v = V;
        var found = new List<string>();
        var handle = GCHandle.Alloc(found);
        try { fx_reflect_value_diff(&v, &other.V, &OnDiff, (void*)GCHandle.ToIntPtr(handle)); }
        finally { handle.Free(); }
        return found;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte OnDiff(void* context, byte* path, nuint len, fx_reflect_value* a, fx_reflect_value* b)
    {
        ((List<string>)GCHandle.FromIntPtr((nint)context).Target!).Add(Encoding.UTF8.GetString(path, (int)len));
        return 1;
    }

    /// <summary>A method of the value's type, by name, with the value as its object.</summary>
    public readonly void Call(string name, ReadOnlySpan<Value> args = default, Value? result = null)
    {
        var v = V;
        var r = result.GetValueOrDefault();
        var s = FluxionReflect.Utf8(name, stackalloc byte[256]);
        fixed (byte* p = s)
        fixed (Value* a = args)
            FluxionReflect.Check(fx_reflect_value_call(&v, p, (nuint)s.Length, (fx_reflect_value*)a, (nuint)args.Length, result.HasValue ? &r.V : null));
    }

    public readonly void Call(ReadOnlySpan<byte> utf8, ReadOnlySpan<Value> args, Value result)
    {
        var v = V;
        fixed (byte* p = utf8)
        fixed (Value* a = args)
            FluxionReflect.Check(fx_reflect_value_call(&v, p, (nuint)utf8.Length, (fx_reflect_value*)a, (nuint)args.Length, &result.V));
    }

    public readonly byte[] ToJsonUtf8(JsonOptions options = default)
    {
        var v = V;
        var o = options.Native;
        Span<byte> first = stackalloc byte[512];
        nuint needed;
        fixed (byte* p = first) FluxionReflect.Check(fx_reflect_value_to_json(&v, &o, p, (nuint)first.Length, &needed));
        if (needed <= (nuint)first.Length) return first[..(int)needed].ToArray();
        var all = new byte[needed + 1];
        fixed (byte* p = all) FluxionReflect.Check(fx_reflect_value_to_json(&v, &o, p, (nuint)all.Length, &needed));
        return all[..(int)needed];
    }

    public readonly string ToJson(JsonOptions options = default) => Encoding.UTF8.GetString(ToJsonUtf8(options));

    /// <summary>Read in; strings and lists come from the arena.</summary>
    public readonly void FromJson(ReadOnlySpan<byte> utf8, Arena? arena = null, JsonOptions options = default)
    {
        var v = V;
        var o = options.Native;
        fixed (byte* p = utf8) FluxionReflect.Check(fx_reflect_value_from_json(&v, p, (nuint)utf8.Length, &o, arena == null ? null : arena.Handle));
    }

    public readonly void FromJson(string json, Arena? arena = null, JsonOptions options = default) => FromJson(Encoding.UTF8.GetBytes(json), arena, options);

    public override readonly string ToString() => $"{Type} at 0x{(nint)V.ptr:x}";
}

/// <summary>A path read once against a type and followed into many values of it, no name looked up again.</summary>
public sealed unsafe class CompiledPath : IDisposable
{
    private void* handle;

    public CompiledPath(ReflectType type, string path)
    {
        var s = FluxionReflect.Utf8(path, stackalloc byte[256]);
        void* made;
        fixed (byte* p = s) FluxionReflect.Check(fx_reflect_path_compile(type.Handle, p, (nuint)s.Length, &made));
        handle = made;
    }

    public ReflectType Type => new(fx_reflect_path_type(handle));

    public Value Follow(Value value)
    {
        Value o;
        FluxionReflect.Check(fx_reflect_path_follow(handle, &value.V, &o.V));
        return o;
    }

    public void Dispose()
    {
        if (handle != null) fx_reflect_path_destroy(handle);
        handle = null;
    }
}

/// <summary>An enum's member: its name and value.</summary>
public readonly record struct EnumMember(string Name, long Value);

/// <summary>A record's field: its name, its type and where it is in the record.</summary>
public readonly record struct RecordField(string Name, ReflectType Type, int Offset);
