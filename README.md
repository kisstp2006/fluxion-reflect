# Fluxion Reflect

Types described as data at run time, by any language, and values of them
read, written, walked, compared, called and serialized through those
descriptions. A C core with a C ABI, a C3 module and a thin C# layer over
it: an inspector, a console, a scene file, a script binding or a plugin sees
a C struct, a C3 struct and a C# struct the same way, because there is only
one implementation.

| Part | What it is |
| --- | --- |
| `fx_reflect_registry` | Types by name and by id, the functions added to it, and who names the types built from others. |
| `fx_reflect_type` | A description: a record, an enum, a variant, a list, a map, an optional, a pointer, a function... |
| `fx_reflect_value` | A type and an address: read, write, convert, walk into, compare, hash, call. |
| `fx_reflect_path` | `inventory[2].name`, read once against a type and followed into many values of it. |
| `fx_reflect_value_to_json` | Values as JSON and CBOR, through [Fluxion JSON](https://github.com/kisstp2006/fluxion-json). |
| `fx_reflect_arena` | Where text and list items read in are kept, freed at once. |

```c
fx_reflect_registry *r;
fx_reflect_registry_create(&r);
fx_reflect_registry_add_c_types(r);
const fx_reflect_type *f32 = fx_reflect_registry_find(r, FX_REFLECT_STR("float")), *vec2;
fx_reflect_field_desc fields[] = {FX_REFLECT_FIELD(Vec2, x, f32), FX_REFLECT_FIELD(Vec2, y, f32)};
fx_reflect_record_desc d = FX_REFLECT_RECORD(Vec2, "Vec2", fields);
fx_reflect_registry_define_record(r, &d, &vec2);

Vec2 at = {0};
fx_reflect_value v = fx_reflect_value_of(vec2, &at), y;
fx_reflect_value_path(&v, FX_REFLECT_STR("y"), &y);
fx_reflect_value_set_f64(&y, 2.5);   // at.y == 2.5f
```

```c3
Registry r = reflect::create()!;
defer r.free();
r.add_c3_types()!;
r.record(Vec3)!;                       // the compiler lists the members
Type unit = r.record(Unit)!;

Value v = reflect::of(unit, &u);
v.path("position.y")!.set_f64(2.5)!;
String json = v.to_json(&buffer)!;
```

```csharp
using var r = new Registry();
r.AddClrTypes();
r.Record<Vec3>();                      // System.Reflection lists the fields
var unit = r.Record<Unit>();
var pair = r.DefineRecord("Pair", 8, 4, [new("Left", f32, 0), new("Right", f32, 4)]);  // a layout a generator wrote: no reflection

var v = Value.Of(unit, ref u);
v.Path("Position.Y").SetDouble(2.5);
string json = v.ToJson();
```

**Nothing about a language is built in.** A type is what its description
says: its size, where each field lies, and - for a layout no offset can
state, a string, a list, a map, an optional, a variant - a handful of
functions that know it. The names of the primitives are the caller's:
`fx_reflect_registry_add_c_types` adds C's, the C3 module adds C3's (`ichar`,
`usz`, `String`) and the C# layer C#'s (`sbyte`, `Half`, `nint`), and a
script adds its own. The names of built types - a pointer to T, a list of T
- come from a namer a language may replace, so a C# registry can call a list
`List<float>` and a Zig one `[]f32`.

**A language describes its own types.** The C3 module walks a struct's
members at compile time (`Type::members`), the C# layer walks a struct's
fields with `System.Reflection` and asks the runtime for their offsets, and C
asks the compiler with `offsetof`. All three end in the same description, so
a value written as JSON by one is read back by another.

**Attributes are values of any registered type**, on a type, a field, an
enum member or a method, found by their type: a `Range { float min, max; }`
the inspector understands is a record like any other, not a fixed list of
attributes someone thought of first.

**A registry is built at start-up and read from any thread afterwards.**
Only defining and building types changes it; every lookup is a read, and the
lookups that change nothing are marked `pure`, so a compiler may make one
call of several.

## What a description holds

| Kind | What it is |
| --- | --- |
| `BOOL`, `INT`, `FLOAT` | 1 to 64 bits, signed or not; 16-, 32- and 64-bit IEEE floats. |
| `ENUM` | Named integers over an `INT` tag; open (any value of the tag is one) or flags (`"read\|write"`). |
| `STRING` | UTF-8 held as its ops say; by default a pointer and a length. |
| `ARRAY`, `LIST` | A fixed count, or one known at run time (by default `{T *items; size_t count}`, grown in the arena). |
| `MAP` | Keys to values, through ops: any hash map of any language. |
| `RECORD` | Named fields, perhaps a base record's first; methods, a base's overridden by name. |
| `VARIANT` | One of several arms with a tag saying which, at offsets or through ops. |
| `OPTIONAL` | A value or nothing: by default the value, then a bool. |
| `POINTER`, `FUNCTION`, `OPAQUE`, `TYPE` | An address; parameters and a result; a size and a name; a type held as a value. |

A field may be a **property** - read and written by a getter and a setter,
not by an offset - or a **bit field** of up to 64 bits anywhere in a little
endian word. A record may be **declared** first and described later, so a
tree's node holds a list of nodes. Every type has a **default**: a record's
built from its fields' declared values, an enum's its first member.

## What a value does

| Call | What it does |
| --- | --- |
| `field`, `index`, `lookup`, `deref`, `unwrap`, `activate` | Into a field, an item, a map's value, what a pointer points at, an optional's payload, a variant's arm. |
| `path` | `position.y`, `inventory[2].name`, `stats["health"]`, following pointers and optionals on the way. |
| `explain_path` | Why a path leads nowhere, in words: `Unit has no field "helth"; did you mean "health"?`. |
| `get_*`, `set_*` | Numbers converted where nothing is lost; 300 into 8 bits and 1.5 into an integer refused; enums by name. |
| `copy`, `convert` | The same type as bytes; another type by name - last year's record into this year's, field by field, arm by arm. |
| `eql`, `hash` | What they hold: records field by field, lists and strings by their items, maps in any order. |
| `diff` | Every leaf where two differ, as a path, for an undo stack or a network delta. |
| `visit` | A walk for a serializer or an inspector of any language. |
| `call` | A method by name, arguments converted to the parameters' types, defaults for those left out. |
| `to_json`, `from_json` | JSON or CBOR; leaving out what holds its default, or reading a patch over what is there. |

`fx_reflect_type_describe` writes a type in [Fluxion Data](https://github.com/kisstp2006/fluxion-data)'s
schema grammar, and `fx_reflect_type_fingerprint` is the xxHash64 of that
text: the fingerprint a Fluxion Data file of the type carries.

## Speed

`zig build bench` times each verb. Against the Zig implementation this one
replaced, on one core of a Ryzen 7 3750H, the better of three interleaved
runs:

| | this | before |
| --- | --- | --- |
| a field read by name, x1024 | 8.9 us | 28.9 us |
| a float field set by name, x1024 | 12.0 us | 28.1 us |
| a nested path, `position.y`, x1024 | 34.8 us | 82.1 us |
| a path into a list, `inventory[1].count`, x1024 | 55.5 us | 113.3 us |
| the same path compiled once, x1024 | 14.8 us | - |
| an inspector reading every field as a number, x1024 | 127 us | 167 us |
| a method called by name, x1024 | 10.0 us | 10.3 us |
| hash a unit, x1024 | 280 us | 1271 us |
| compare two units, x1024 | 30 us | 2746 us |
| a registry lookup by name, x1024 | 9.1 us | 17.8 us |
| "did you mean" over the registry | 0.57 us | 1.33 us |
| 256 units to JSON | 547 us | 846 us |
| 256 units from JSON | 721 us | 1368 us |

Two of those want a word. A lookup by id, 0.004 us for 1024 here against
0.83 us before, is not in the table: the lookup is `pure`, so the compiler
asks once for the whole loop, which says more about the benchmark than about
the table behind it. And the Zig implementation found `heal` at compile time,
because the type was known there; this one looks it up at run time, through
a cache of the name last asked for, and is still a little faster.

The C# layer against .NET's reflection, ten thousand values of an older
struct carried into a newer one field by field by name - reordered, a field
widened, one added (`Tools/Bench/Managed`, best of seven, two runs each):

| | JIT | NativeAOT |
| --- | --- | --- |
| `ConvertFrom` | 227 - 256 ns a value | 229 - 273 ns a value |
| `FieldInfo`'s `GetValue` and `SetValue` | 417 - 427 ns a value | 344 - 360 ns a value |
| a method emitted for the pair of types | 5.5 ns a value | - |

`ConvertFrom` is 1.3 to 1.9 times as fast as `FieldInfo`, but a method
emitted for the pair is forty times as fast again, and is ready sooner
(5.6 us against 10.3 us to describe both types here). Where code can be
emitted, as in a development reload, emitting wins; `ConvertFrom` is for
where it can't - under NativeAOT - and for types only a registry knows.

ZON, Zig's object notation, is gone with the Zig implementation: it is Zig's
own format, and JSON and CBOR say the same things in every language.

## Install

```bash
zig build native      # zig-out: fluxion_reflect (shared), fluxion_reflect_static, and fluxion_reflect.h
```

It builds for Windows, Linux, macOS and wasm32 (the static library only:
wasm has no stable shared ones). A C or C3 program links `fluxion_reflect_static` with `fluxion_json_static`,
or the shared `fluxion_reflect` with `FX_REFLECT_SHARED` defined. The C#
layer, `Fluxion.Reflect`, loads the shared library from beside the program;
its project copies it from `zig-out` there.

Four libraries come with it, fetched by the build and needing nothing from
you: [Fluxion Foundation](https://github.com/kisstp2006/fluxion-foundation)
for the basics, [Fluxion Hash](https://github.com/kisstp2006/fluxion-hash)
for type ids and value hashes, [Fluxion Text](https://github.com/kisstp2006/fluxion-text)
for "did you mean", and [Fluxion JSON](https://github.com/kisstp2006/fluxion-json)
for JSON and CBOR.

## The tests

Game types in C: a unit with a property, two bit fields, a map of stats
through ops, a variant shape, a range attribute and a tree of nodes. The
registry refuses what it should - a name taken, a layout whose fields do not
fit, a type looked up under an unknown name - and suggests what was meant.
Values are walked, converted from an older unit, compared, hashed, diffed and
called with converted arguments and defaults; JSON and CBOR go out and come
back equal, with defaults skipped and patches read over what is there. The
C3 and C# tests describe their own structs and enums from the language and
do the same through them.

| Folder | What is in it |
| --- | --- |
| `Code/Foundation/Reflection/` | The C header and core (`Implementation/`), the C3 module (`C3/`) and the C# layer (`Managed/`). |
| `UnitTests/FoundationTest/Reflection/` | The C, C3 and C# tests. |
| `Tools/Bench/` | The benchmark. |

## Build

```bash
zig build test                  # the C tests
zig build bench                 # fields, paths, calls, the registry and JSON timed; -- --only NAME
zig build native                # the C core as a shared and a static library, with its header
zig build test-c3 -Dc3c=<c3c>   # the C3 module
zig build test-managed          # the C# layer (.NET 10)
dotnet run -c Release --project Tools/Bench/Managed/Fluxion.Reflect.Bench  # the C# layer against .NET's reflection
```

## Licence

`SPDX-License-Identifier: BSL-1.0`

[Boost Software License 1.0](LICENSE) - use it, change it, ship it, in
anything. The one obligation is that the copyright notice and the licence
text travel with the *source*; a binary built from it carries nothing.

Fluxion libraries are licensed by layer: the foundation is CC0, the engine
infrastructure this one belongs to is BSL-1.0, and what builds on top of it
is BSD.
