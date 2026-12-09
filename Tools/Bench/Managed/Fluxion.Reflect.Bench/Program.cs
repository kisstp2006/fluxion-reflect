// SPDX-License-Identifier: BSL-1.0
// The C# layer against .NET's reflection where both do the same job: a value of an older type carried into a newer one
// field by field by name, as a development reload carries what a script held into the newer code. Ten thousand values,
// carried by fluxion-reflect's ConvertFrom, by FieldInfo's GetValue and SetValue, and, on the JIT, by a method emitted
// for the pair of types, which is how the Fluxion engine's reload copies; and what each costs to make a pair ready.
// The best of seven runs. `dotnet run -c Release`, and `dotnet publish -c Release -r win-x64 -p:PublishAot=true` for
// NativeAOT.
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Numerics;
using System.Reflection;
using System.Reflection.Emit;
using System.Runtime.CompilerServices;
using Fluxion.Reflect;

const int Count = 10_000, Runs = 7;
const BindingFlags Fields = BindingFlags.Instance | BindingFlags.Public;
Console.WriteLine($"{Count} values of an older type carried into a newer one, {(RuntimeFeature.IsDynamicCodeSupported ? "on the JIT" : "under NativeAOT")}");

var older = GC.AllocateArray<GuardBefore>(Count, pinned: true);
var newer = GC.AllocateArray<GuardAfter>(Count, pinned: true);
for (var index = 0; index < Count; index++) older[index] = new() { Health = index, Speed = 2.5f, Home = new(index, -index), Score = index * 10L, Mood = (byte)index };

using var registry = new Registry();
var (before, after) = Describe(registry);
Report("fluxion-reflect's ConvertFrom:", Count, () =>
{
    for (var index = 0; index < Count; index++)
        Value.Of(after, ref newer[index]).ConvertFrom(Value.Of(before, ref older[index]));
});
Check(newer);

var pairs = Paired();
Report("FieldInfo's GetValue and SetValue:", Count, () =>
{
    for (var index = 0; index < Count; index++)
    {
        object from = older[index], to = default(GuardAfter);
        foreach (var (field, into) in pairs) into.SetValue(to, Convert.ChangeType(field.GetValue(from), into.FieldType));
        newer[index] = (GuardAfter)to;
    }
});
Check(newer);

if (RuntimeFeature.IsDynamicCodeSupported)
{
    var carry = Emitted(pairs);
    Report("a method emitted for the pair:", Count, () =>
    {
        for (var index = 0; index < Count; index++) carry(ref older[index], ref newer[index]);
    });
    Check(newer);
}

// What a pair of types costs before the first value: described to a registry of its own, or emitted for.
Report("a pair made ready, fluxion-reflect:", 1, () =>
{
    using var fresh = new Registry();
    Describe(fresh);
});
if (RuntimeFeature.IsDynamicCodeSupported) Report("a pair made ready, emitted:", 1, [RequiresDynamicCode("emits a method")] () => Emitted(Paired()));

void Report(string what, int each, Action run)
{
    var best = double.MaxValue;
    for (var round = 0; round <= Runs; round++)
    {
        var began = Stopwatch.GetTimestamp();
        run();
        // The first round warms up.
        if (round > 0) best = Math.Min(best, Stopwatch.GetElapsedTime(began).TotalNanoseconds / each);
    }
    Console.WriteLine($"{what,-38}{best,10:F1} ns{(each == 1 ? "" : " a value")}");
}

void Check(GuardAfter[] carried)
{
    var last = carried[^1];
    if (last.Health != Count - 1 || last.Mood != unchecked((byte)(Count - 1)) || last.Home.Y != -(Count - 1) || last.Shield != 0) throw new Exception($"carried wrong: {last}");
    Array.Clear(carried);
}

// The two types and the vector they share, from their layouts, as a source generator describes them.
static (ReflectType Before, ReflectType After) Describe(Registry registry)
{
    registry.AddClrTypes();
    var vector = registry.DefineRecord("Vector2", Unsafe.SizeOf<Vector2>(), sizeof(float),
                                       [new("X", registry.Of<float>(), 0), new("Y", registry.Of<float>(), sizeof(float))]);
    var sample = default(GuardBefore);
    var before = registry.DefineRecord("GuardBefore", Unsafe.SizeOf<GuardBefore>(), sizeof(long),
    [
        new("Health", registry.Of<int>(), Offset(ref sample, ref sample.Health)), new("Speed", registry.Of<float>(), Offset(ref sample, ref sample.Speed)),
        new("Home", vector, Offset(ref sample, ref sample.Home)), new("Score", registry.Of<long>(), Offset(ref sample, ref sample.Score)),
        new("Mood", registry.Of<byte>(), Offset(ref sample, ref sample.Mood)),
    ]);
    var next = default(GuardAfter);
    var after = registry.DefineRecord("GuardAfter", Unsafe.SizeOf<GuardAfter>(), sizeof(long),
    [
        new("Speed", registry.Of<float>(), Offset(ref next, ref next.Speed)), new("Health", registry.Of<int>(), Offset(ref next, ref next.Health)),
        new("Score", registry.Of<long>(), Offset(ref next, ref next.Score)), new("Mood", registry.Of<int>(), Offset(ref next, ref next.Mood)),
        new("Home", vector, Offset(ref next, ref next.Home)), new("Shield", registry.Of<int>(), Offset(ref next, ref next.Shield)),
    ]);
    return (before, after);
}

static int Offset<TRecord, TField>(ref TRecord record, ref TField field) =>
    (int)Unsafe.ByteOffset(ref Unsafe.As<TRecord, byte>(ref record), ref Unsafe.As<TField, byte>(ref field));

// The older type's fields with the newer type's of the same name.
static (FieldInfo From, FieldInfo Into)[] Paired()
{
    var into = typeof(GuardAfter).GetFields(Fields).ToDictionary(field => field.Name);
    return [.. typeof(GuardBefore).GetFields(Fields).Where(field => into.ContainsKey(field.Name)).Select(field => (field, into[field.Name]))];
}

// Loads each field of the older value and stores it in the newer's field of its name: a byte widens on the stack.
[RequiresDynamicCode("emits a method")]
static Carry Emitted((FieldInfo From, FieldInfo Into)[] pairs)
{
    var method = new DynamicMethod("Carry", null, [typeof(GuardBefore).MakeByRefType(), typeof(GuardAfter).MakeByRefType()], typeof(GuardAfter).Module, skipVisibility: true);
    var code = method.GetILGenerator();
    foreach (var (from, into) in pairs)
    {
        code.Emit(OpCodes.Ldarg_1);
        code.Emit(OpCodes.Ldarg_0);
        code.Emit(OpCodes.Ldfld, from);
        code.Emit(OpCodes.Stfld, into);
    }
    code.Emit(OpCodes.Ret);
    return method.CreateDelegate<Carry>();
}

internal delegate void Carry(ref GuardBefore from, ref GuardAfter to);

/// <summary>A guard as the older code held it.</summary>
internal struct GuardBefore
{
    public int Health;
    public float Speed;
    public Vector2 Home;
    public long Score;
    public byte Mood;
}

/// <summary>As the newer code holds it: its fields in another order, the mood widened, a shield added.</summary>
internal struct GuardAfter
{
    public float Speed;
    public int Health;
    public long Score;
    public int Mood;
    public Vector2 Home;
    public int Shield;

    public override readonly string ToString() => $"{Health} {Speed} {Score} {Mood} {Home} {Shield}";
}
