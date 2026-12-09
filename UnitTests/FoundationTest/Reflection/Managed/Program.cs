// SPDX-License-Identifier: BSL-1.0
// The C# layer, with C#'s own structs and enums described from their fields.
// Run with `zig build test-managed`.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Fluxion.Reflect;

#pragma warning disable CS0649 // written through reflection

struct Vec3
{
    public float X, Y, Z;
}

enum Team : byte { Red, Blue }

struct Unit
{
    public ReflectStr Name;
    public float Health;
    public Vec3 Position;
    public ushort Armour;
    public Team Team;
}

static unsafe class Program
{
    static int checks;

    static void Check(bool condition, string what)
    {
        checks++;
        if (!condition) throw new Exception("check failed: " + what);
    }

    static void Expect(ReflectStatus status, Action action, string what)
    {
        try { action(); }
        catch (ReflectException e)
        {
            Check(e.Status == status, $"{what}: {e.Status} != {status}");
            return;
        }
        throw new Exception($"expected {status}: {what}");
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    static void Heal(void* context, void** args, void* result)
    {
        var u = (Unit*)args[0];
        u->Health = Math.Min(u->Health + *(float*)args[1], 200f);
        *(float*)result = u->Health;
    }

    static void Main()
    {
        Check(FluxionReflect.AbiVersion == 1, "abi version");
        using var r = new Registry();
        r.AddClrTypes();
        var f32 = r.Of<float>();
        r.Record<Vec3>();
        r.Enum<Team>();
        var unit = r.Record<Unit>(methods: new MethodSpec("heal", &Heal, f32, [f32]));

        // Described from the fields.
        Check(unit.Kind == ReflectKind.Record && unit.Size == sizeof(Unit), "record");
        Check(unit.FieldCount == 5 && unit.Field("Armour")!.Value.Offset == (int)Marshal.OffsetOf<Unit>("Armour"), "fields");
        Check(unit.Suggest("Helth") == "Health", "suggest");
        Check(r.Find("Team").Member(1).Name == "Blue", "enum");
        Check(unit.Describe().Contains("Health"), "describe: " + unit.Describe());

        // Described from a layout given, as a generator writes it.
        var pair = r.DefineRecord("Pair", 8, 4, [new RecordField("Left", f32, 0), new RecordField("Right", f32, 4)]);
        var mood = r.DefineEnum("Mood", r.Of<int>(), [new EnumMember("Calm", 0), new EnumMember("Angry", 7)]);
        Check(pair.Size == 8 && pair.Field("Right")!.Value.Offset == 4 && mood.Member(1) == ("Angry", 7L), "a record and an enum from a given layout");
        // Laid out otherwise, as code loaded again gives it: the older type stays for what holds it.
        var pairs = r.ListOf(pair);
        r.Retire("Pair");
        Check(r.Find("Pair").IsNull && r.Find("list<Pair>").IsNull && pair.Size == 8, "a retired type's names go, the type stays");
        var wider = r.DefineRecord("Pair", 16, 8, [new RecordField("Left", r.Of<double>(), 0), new RecordField("Right", r.Of<double>(), 8)]);
        Check(r.Find("Pair").Equals(wider) && wider.Size == 16 && !r.ListOf(wider).Equals(pairs), "and its name is defined again");

        // Read and written by name and by path.
        var name = Encoding.UTF8.GetBytes("Ada");
        fixed (byte* n = name)
        {
            var u = new Unit { Name = new ReflectStr(n, (nuint)name.Length), Health = 50, Armour = 3 };
            var v = Value.Of(unit, ref u);
            v.Path("Position.Y").SetDouble(2.5);
            Check(u.Position.Y == 2.5f, "path");
            Check(v.Field("Health").GetDouble() == 50 && v.Field("Name"u8).GetString() == "Ada", "fields read");
            v.Field("Team").SetString("Blue");
            Check(u.Team == Team.Blue, "enum by name");
            Expect(ReflectStatus.OutOfRange, () => v.Field("Armour").SetInt64(70000), "range");
            Expect(ReflectStatus.NoSuchField, () => v.Field("Helth"), "no field");
            Check(v.ExplainPath("Helth").Contains("Health"), "explain");
            using (var p = new CompiledPath(unit, "Position.Z")) p.Follow(v).SetDouble(-1);
            Check(u.Position.Z == -1f, "compiled path");

            // Called by name.
            u.Health = 150;
            float amount = 80, healed = 0;
            v.Call("heal", [Value.Of(f32, ref amount)], Value.Of(f32, ref healed));
            Check(healed == 200f && u.Health == 200f, "heal");
            Expect(ReflectStatus.NoSuchMethod, () => v.Call("hurt"), "no method");

            // JSON there and back, and what differs.
            var json = v.ToJson();
            Check(json == """{"Name":"Ada","Health":200.0,"Position":{"X":0.0,"Y":2.5,"Z":-1.0},"Armour":3,"Team":"Blue"}""", "json: " + json);
            using var arena = new Arena();
            var back = new Unit();
            var w = Value.Of(unit, ref back);
            w.FromJson(json, arena);
            Check(w.ContentEquals(v) && w.ContentHash() == v.ContentHash(), "read back");
            back.Armour = 9;
            var diff = v.Diff(w);
            Check(diff.Count == 1 && diff[0] == "Armour", "diff");
        }
        Console.WriteLine($"Fluxion.Reflect: {checks} checks passed");
    }
}
