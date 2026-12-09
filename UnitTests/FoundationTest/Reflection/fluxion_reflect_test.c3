// SPDX-License-Identifier: BSL-1.0
// The C3 module, with C3's own structs described by the compiler. Run with
// `zig build test-c3 -Dc3c=<path to c3c>`.
module fluxion::foundation::reflect::tests;
import fluxion::foundation::reflect;
import std::core::test;

struct Vec3
{
	float x, y, z;
}

enum Team : char
{
	RED,
	BLUE,
}

struct Unit
{
	String name;
	float health;
	Vec3 position;
	ushort armour;
	Team team;
	int[] scores;
}

fn void heal(void* context, void** args, void* result)
{
	Unit* u = args[0];
	float h = u.health + *(float*)args[1];
	u.health = h < 200 ? h : 200;
	*(float*)result = u.health;
}

fn Registry game() @local
{
	Registry r = reflect::create()!!;
	r.add_c3_types()!!;
	r.record(Vec3)!!;
	r.enumeration(Team)!!;
	r.add_alias("int[]", r.list_of(r.find("int"))!!)!!;
	Type f = r.find("float");
	Type[1] params = { f };
	MethodDesc[1] methods = { { .name = "heal", .params = &params, .param_count = 1, .result = f, .invoke = &heal, .flags = reflect::TAKES_SELF } };
	r.record(Unit, methods: &methods)!!;
	return r;
}

fn void describes_c3_structs() @test
{
	Registry r = game();
	defer r.free();
	Type unit = r.find("Unit");
	Unit probe;
	test::@check(unit.kind() == Kind.RECORD, "record");
	test::@check(unit.size() == Unit::size, "size");
	test::@check(unit.fields().len == 6, "fields");
	test::@check(unit.field("armour").offset == (usz)((char*)&probe.armour - (char*)&probe), "offset");
	test::@check(unit.suggest("helth") == "health", "suggest");
	test::@check(r.find("Team").members()[1].name.str() == "BLUE", "enum");
	test::@check(r.find("usz").same(r.find("ulong")) || usz::size != 8, "usz");
}

fn void retires_a_type() @test
{
	Registry r = game();
	defer r.free();
	Type older = r.find("Vec3");
	Type older_list = r.list_of(older)!!;
	r.add_alias("Point", older)!!;
	r.retire("Vec3")!!;
	test::@check(r.find("Vec3") == (Type)null && r.find("Point") == (Type)null && r.find("list<Vec3>") == (Type)null, "its names and what is built over it go");
	test::@check(older.name() == "Vec3" && older.size() == Vec3::size && r.find("Unit").field("position").type == older, "but it stays for what holds it");
	FieldDesc[1] fields = { { .name = "w", .type = r.find("double") } };
	Type newer = r.define_record(&&(RecordDesc){ .name = "Vec3", .size = 8, .alignment = 8, .fields = &fields, .field_count = 1 })!!;
	test::@check(r.find("Vec3") == newer && newer.size() == 8 && r.list_of(newer)!! != older_list, "the name is defined again");
	test::@check(@catch(r.retire("Vec3x")) == reflect::UNKNOWN_TYPE, "a name no type has");
}

fn void reads_and_writes() @test
{
	Registry r = game();
	defer r.free();
	Unit u = { .name = "Ada", .health = 50, .armour = 3 };
	Value v = reflect::of(r.find("Unit"), &u);
	v.path("position.y")!!.set_f64(2.5)!!;
	test::@check(u.position.y == 2.5f, "path");
	test::@check(v.field("health")!!.get_f64()!! == 50, "health");
	test::@check(v.field("name")!!.get_string()!! == "Ada", "name");
	v.field("team")!!.set_string("BLUE")!!;
	test::@check(u.team == BLUE, "team");
	test::@check(@catch(v.field("armour")!!.set_i64(70000)) == reflect::OUT_OF_RANGE, "range");
	test::@check(@catch(v.field("helth")) == reflect::NO_SUCH_FIELD, "no field");
	char[128] why;
	test::@check(v.explain_path("helth", &why).contains("health"), "explain");

	Path p = reflect::compile(r.find("Unit"), "position.z")!!;
	defer p.free();
	p.follow(&v)!!.set_f64(-1)!!;
	test::@check(u.position.z == -1f, "compiled path");
}

fn void calls_methods() @test
{
	Registry r = game();
	defer r.free();
	Unit u = { .health = 150 };
	float amount = 80;
	float healed;
	Value v = reflect::of(r.find("Unit"), &u);
	Value[1] args = { reflect::of(r.find("float"), &amount) };
	Value out = reflect::of(r.find("float"), &healed);
	v.call("heal", &args, &out)!!;
	test::@check(healed == 200f && u.health == 200f, "heal");
	test::@check(@catch(v.call("hurt")) == reflect::NO_SUCH_METHOD, "no method");
}

fn void json_round_trip() @test
{
	Registry r = game();
	defer r.free();
	Arena arena = reflect::arena()!!;
	defer arena.free();
	int[3] scores = { 1, 2, 3 };
	Unit u = { .name = "Ada", .health = 75.5, .position = { 1, 2, 3 }, .armour = 4, .team = BLUE, .scores = &scores };
	Value v = reflect::of(r.find("Unit"), &u);
	char[512] buffer;
	String text = v.to_json(&buffer)!!;
	test::@check(text == `{"name":"Ada","health":75.5,"position":{"x":1.0,"y":2.0,"z":3.0},"armour":4,"team":"BLUE","scores":[1,2,3]}`, "json: %s", text);

	Unit back;
	Value w = reflect::of(r.find("Unit"), &back);
	w.from_json(text, arena)!!;
	test::@check(w.eql(&v) && back.scores.len == 3 && back.scores[2] == 3, "read back");
	back.health = 1;
	test::@check(v.diff(&w) == 1, "diff");
}
