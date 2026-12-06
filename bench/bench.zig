// SPDX-License-Identifier: BSL-1.0

//! Reflection as an editor and a save system use it, timed, on components
//! made here from a fixed seed.
//!
//!   zig build bench                          timings, printed
//!   zig build bench -- --out reflect.json    and written as fluxion-bench-v1
//!   zig build bench -- --only json           only the cases whose name has "json"
//!   zig build bench -- --rounds 15           more rounds (default 9, --quick 5)
//!
//! An inspector reading and writing fields by name and by path and walking
//! every field of a component; a console calling a method by name; a
//! registry looked up by name, by id and for a misspelt name; values hashed
//! and compared; and components written and read as ZON text and as JSON.

const std = @import("std");
const builtin = @import("builtin");
const reflect = @import("fluxion_reflect");

const Allocator = std.mem.Allocator;
const Io = std.Io;

const lib_name = "reflect";

const batch = 1024;
const text_batch = 256;

const Vec3 = struct { x: f32 = 0, y: f32 = 0, z: f32 = 0 };

const Item = struct {
    name: []const u8 = "",
    count: u16 = 0,
    weight: f32 = 0,
};

const Team = enum { red, blue, green, neutral };

/// A component as a game has them: nested structs, an enum, an optional, a
/// string and a slice of structs.
const Unit = struct {
    name: []const u8 = "unit",
    health: f32 = 100,
    armour: u16 = 0,
    team: Team = .neutral,
    position: Vec3 = .{},
    velocity: Vec3 = .{},
    target: ?u32 = null,
    alive: bool = true,
    inventory: []const Item = &.{},

    pub const reflect_name = "bench.Unit";
    pub const reflect_methods = .{.heal};

    pub fn heal(self: *Unit, amount: f32) f32 {
        self.health = @min(self.health + amount, 200);
        return self.health;
    }
};

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const gpa = init.gpa;
    var bench = try Bench.fromArgs(init, lib_name);

    var prng = std.Random.DefaultPrng.init(0x5eed_4ef1);
    const random = prng.random();

    const units = try arena.alloc(Unit, batch);
    for (units, 0..) |*unit, index| unit.* = try makeUnit(arena, random, index);

    // ------------------------------------------------------------- values
    try bench.run("value-field-by-name-read-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) !void {
            var sum: f64 = 0;
            for (components) |*unit| sum += (try reflect.Value.of(unit).field("health")).toFloat(f64).?;
            std.mem.doNotOptimizeAway(sum);
        }
    }.operation);
    try bench.run("value-field-by-name-set-float-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) !void {
            for (components, 0..) |*unit, index| try (try reflect.Value.of(unit).field("health")).setFloat(@as(f32, @floatFromInt(index % 200)));
            std.mem.doNotOptimizeAway(components[batch - 1].health);
        }
    }.operation);
    try bench.run("value-path-nested-read-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) !void {
            var sum: f64 = 0;
            for (components) |*unit| sum += (try reflect.Value.of(unit).path("position.y")).toFloat(f64).?;
            std.mem.doNotOptimizeAway(sum);
        }
    }.operation);
    try bench.run("value-path-slice-item-read-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) !void {
            var sum: f64 = 0;
            for (components) |*unit| sum += (try reflect.Value.of(unit).path("inventory[1].weight")).toFloat(f64).?;
            std.mem.doNotOptimizeAway(sum);
        }
    }.operation);
    // What an inspector does each frame: every top-level field read through
    // its descriptor, numbers converted for a widget.
    try bench.run("inspector-walk-all-fields-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) !void {
            const descriptor = reflect.typeOf(Unit);
            var sum: f64 = 0;
            for (components) |*unit| {
                const value = reflect.Value.of(unit);
                for (descriptor.fields()) |field| {
                    const field_value = try value.field(field.name.slice());
                    sum += field_value.toFloat(f64) orelse 0;
                }
            }
            std.mem.doNotOptimizeAway(sum);
        }
    }.operation);
    try bench.run("value-call-method-by-name-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) !void {
            var amount: f32 = 0.5;
            var healed: f32 = undefined;
            for (components) |*unit| try reflect.Value.of(unit).call("heal", &.{.of(&amount)}, .of(&healed));
            std.mem.doNotOptimizeAway(healed);
        }
    }.operation);
    try bench.run("value-hash-x1024", .{ .items = batch }, units, struct {
        fn operation(components: []Unit) void {
            for (components) |*unit| std.mem.doNotOptimizeAway(reflect.Value.of(unit).hash());
        }
    }.operation);
    const Comparing = struct { left: []Unit, right: []Unit };
    const copies = try arena.dupe(Unit, units);
    try bench.run("value-eql-x1024", .{ .items = batch }, Comparing{ .left = units, .right = copies }, struct {
        fn operation(input: Comparing) void {
            var equal: usize = 0;
            for (input.left, input.right) |*left, *right| equal += @intFromBool(reflect.Value.of(left).eql(reflect.Value.of(right)));
            std.mem.doNotOptimizeAway(equal);
        }
    }.operation);

    // ------------------------------------------------------------- registry
    // A registry holding the component and the types a project adds around it.
    var registry: reflect.Registry = .init(gpa);
    defer registry.deinit();
    const unit_type = try registry.add(Unit);
    _ = try registry.add(Item);
    _ = try registry.add(Vec3);
    _ = try registry.add(Team);
    _ = try registry.add(Tuning(0));
    _ = try registry.add(Tuning(1));
    _ = try registry.add(Tuning(2));
    _ = try registry.add(Tuning(3));
    const names = [_][]const u8{ "bench.Unit", "bench.Tuning1", "bench.Tuning3", "f32", "u16" };
    try bench.run("registry-find-by-name-x1024", .{ .items = batch }, &registry, struct {
        fn operation(table: *reflect.Registry) void {
            var found: usize = 0;
            for (0..batch) |index| found += @intFromBool(table.find(names[index % names.len]) != null);
            std.mem.doNotOptimizeAway(found);
        }
    }.operation);
    const Finding = struct { registry: *reflect.Registry, id: u64 };
    try bench.run("registry-find-by-id-x1024", .{ .items = batch }, Finding{ .registry = &registry, .id = unit_type.id }, struct {
        fn operation(input: Finding) void {
            var found: usize = 0;
            for (0..batch) |_| found += @intFromBool(input.registry.findId(input.id) != null);
            std.mem.doNotOptimizeAway(found);
        }
    }.operation);
    try bench.run("registry-suggest-typo", .{}, &registry, struct {
        fn operation(table: *reflect.Registry) void {
            std.mem.doNotOptimizeAway(table.suggest("bench.Unti"));
        }
    }.operation);

    // ------------------------------------------------------------- text, json
    const Texts = struct { gpa: Allocator, units: []Unit, zon: []const []const u8, json: []const []const u8, scratch: []Unit };
    const zon_texts = try arena.alloc([]const u8, text_batch);
    const json_texts = try arena.alloc([]const u8, text_batch);
    var zon_bytes: u64 = 0;
    var json_bytes: u64 = 0;
    for (zon_texts, json_texts, units[0..text_batch]) |*zon_text, *json_text, *unit| {
        zon_text.* = try std.fmt.allocPrint(arena, "{f}", .{reflect.Value.of(unit)});
        json_text.* = try reflect.json.stringify(arena, reflect.Value.of(unit), .{});
        zon_bytes += zon_text.len;
        json_bytes += json_text.len;
    }
    const texts: Texts = .{ .gpa = gpa, .units = units[0..text_batch], .zon = zon_texts, .json = json_texts, .scratch = try arena.alloc(Unit, text_batch) };
    try bench.run("zon-format-x256", .{ .items = text_batch, .bytes = zon_bytes }, texts, struct {
        fn operation(input: Texts) !void {
            var buffer: [1024]u8 = undefined;
            for (input.units) |*unit| {
                var writer: Io.Writer = .fixed(&buffer);
                try writer.print("{f}", .{reflect.Value.of(unit)});
                std.mem.doNotOptimizeAway(writer.end);
            }
        }
    }.operation);
    try bench.run("zon-parse-x256", .{ .items = text_batch, .bytes = zon_bytes }, texts, struct {
        fn operation(input: Texts) !void {
            var arena_state: std.heap.ArenaAllocator = .init(input.gpa);
            defer arena_state.deinit();
            for (input.scratch, input.zon) |*unit, zon_text| {
                unit.* = .{};
                try reflect.Value.of(unit).parse(zon_text, .{ .allocator = arena_state.allocator() });
            }
            std.mem.doNotOptimizeAway(input.scratch[text_batch - 1].health);
        }
    }.operation);
    try bench.run("json-stringify-x256", .{ .items = text_batch, .bytes = json_bytes }, texts, struct {
        fn operation(input: Texts) !void {
            for (input.units) |*unit| {
                const json_text = try reflect.json.stringify(input.gpa, reflect.Value.of(unit), .{});
                std.mem.doNotOptimizeAway(json_text.len);
                input.gpa.free(json_text);
            }
        }
    }.operation);
    try bench.run("json-parse-x256", .{ .items = text_batch, .bytes = json_bytes }, texts, struct {
        fn operation(input: Texts) !void {
            var arena_state: std.heap.ArenaAllocator = .init(input.gpa);
            defer arena_state.deinit();
            for (input.scratch, input.json) |*unit, json_text| try reflect.json.parse(reflect.Value.of(unit), json_text, .{ .allocator = arena_state.allocator() });
            std.mem.doNotOptimizeAway(input.scratch[text_batch - 1].health);
        }
    }.operation);

    try bench.finish();
}

/// Further registered types, so lookups search a table of some size.
fn Tuning(comptime variant: u32) type {
    return struct {
        gain: f32 = 1,
        offset: i32 = variant,
        label: []const u8 = "",

        pub const reflect_name = std.fmt.comptimePrint("bench.Tuning{d}", .{variant});
    };
}

fn makeUnit(arena: Allocator, random: std.Random, index: usize) !Unit {
    const item_names = [_][]const u8{ "rope", "torch", "potion", "arrow", "bread", "key" };
    const inventory = try arena.alloc(Item, random.intRangeAtMost(usize, 2, 5));
    for (inventory) |*item| item.* = .{
        .name = item_names[random.uintLessThan(usize, item_names.len)],
        .count = random.intRangeAtMost(u16, 1, 99),
        .weight = random.float(f32) * 10,
    };
    return .{
        .name = try std.fmt.allocPrint(arena, "unit_{d}", .{index}),
        .health = random.float(f32) * 200,
        .armour = random.uintLessThan(u16, 50),
        .team = random.enumValue(Team),
        .position = .{ .x = random.float(f32) * 100, .y = random.float(f32) * 10, .z = random.float(f32) * 100 },
        .velocity = .{ .x = random.float(f32), .y = 0, .z = random.float(f32) },
        .target = if (random.boolean()) random.int(u32) else null,
        .alive = random.uintLessThan(u32, 10) != 0,
        .inventory = inventory,
    };
}

// -------------------------------------------------------------------------
// The timing harness: the same in every Fluxion library's bench.
// -------------------------------------------------------------------------

/// How much one operation does, for the throughput figures.
const Work = struct {
    /// Bytes read or written per operation; gives GB/s when non-zero.
    bytes: u64 = 0,
    /// Things done per operation (keys hashed, vectors transformed); gives
    /// ns per item and items a second when more than one.
    items: u64 = 1,
    /// Further figures of the case's own, written into `extra` as they are.
    extra: []const Extra = &.{},
};

const Extra = struct { key: []const u8, value: f64 };

const Result = struct {
    case: []const u8,
    ns_median: f64,
    ns_p95: f64,
    iters: u64,
    work: Work,
};

const Bench = struct {
    lib: []const u8,
    gpa: Allocator,
    arena: Allocator,
    io: Io,
    rounds: usize,
    only: ?[]const u8,
    out_path: ?[]const u8,
    stdout: Io.File.Writer,
    stdout_buffer: [4096]u8,
    results: std.ArrayList(Result),

    const max_rounds = 64;
    const round_target_ns: u64 = 30 * std.time.ns_per_ms;

    fn fromArgs(init: std.process.Init, lib: []const u8) !*Bench {
        const arena = init.arena.allocator();
        const args = try init.minimal.args.toSlice(arena);
        const bench = try arena.create(Bench);
        bench.* = .{
            .lib = lib,
            .gpa = init.gpa,
            .arena = arena,
            .io = init.io,
            .rounds = 9,
            .only = null,
            .out_path = null,
            .stdout = undefined,
            .stdout_buffer = undefined,
            .results = .empty,
        };
        bench.stdout = .init(.stdout(), init.io, &bench.stdout_buffer);
        var index: usize = 1;
        while (index < args.len) : (index += 1) {
            const argument = args[index];
            const value = if (index + 1 < args.len) args[index + 1] else "";
            if (std.mem.eql(u8, argument, "--out")) {
                bench.out_path = value;
                index += 1;
            } else if (std.mem.eql(u8, argument, "--only")) {
                bench.only = value;
                index += 1;
            } else if (std.mem.eql(u8, argument, "--rounds")) {
                bench.rounds = std.math.clamp(try std.fmt.parseInt(usize, value, 10), 1, max_rounds);
                index += 1;
            } else if (std.mem.eql(u8, argument, "--quick")) {
                bench.rounds = 5;
            } else {
                std.debug.print("unknown argument: {s}\n", .{argument});
                return error.BadArgument;
            }
        }
        try bench.writer().print("{s:<44}{s:>12}{s:>12}{s:>9}{s:>12}\n", .{ "case", "median", "p95", "spread", "throughput" });
        return bench;
    }

    fn writer(bench: *Bench) *Io.Writer {
        return &bench.stdout.interface;
    }

    fn nanosSince(bench: *Bench, start: Io.Timestamp) u64 {
        const elapsed = start.durationTo(Io.Timestamp.now(bench.io, .awake));
        return @intCast(@max(elapsed.nanoseconds, 0));
    }

    /// Times `operation(context)`: each round repeats it until the round
    /// takes at least 30 ms, and the result is the time of one operation.
    fn run(bench: *Bench, name: []const u8, work: Work, context: anytype, comptime operation: anytype) !void {
        if (bench.only) |filter| if (std.mem.indexOf(u8, name, filter) == null) return;

        // Warm up, then double the repetitions until a batch is long enough
        // to time, and scale that up to a round.
        var repetitions: u64 = 1;
        while (true) {
            const start = Io.Timestamp.now(bench.io, .awake);
            for (0..repetitions) |_| try call(operation, context);
            const elapsed = bench.nanosSince(start);
            if (elapsed >= round_target_ns / 16) {
                repetitions = @max(1, (repetitions * round_target_ns + elapsed - 1) / elapsed);
                break;
            }
            repetitions *= 2;
        }

        var samples: [max_rounds]f64 = undefined;
        for (samples[0..bench.rounds]) |*sample| {
            const start = Io.Timestamp.now(bench.io, .awake);
            for (0..repetitions) |_| try call(operation, context);
            sample.* = @as(f64, @floatFromInt(bench.nanosSince(start))) / @as(f64, @floatFromInt(repetitions));
        }
        const sorted = samples[0..bench.rounds];
        std.mem.sort(f64, sorted, {}, std.sort.asc(f64));
        const p95_index = @min(sorted.len - 1, (sorted.len * 95 + 99) / 100 - 1);
        // A floor of a picosecond keeps the rates finite.
        const result: Result = .{
            .case = name,
            .ns_median = @max(sorted[sorted.len / 2], 1e-3),
            .ns_p95 = @max(sorted[p95_index], 1e-3),
            .iters = repetitions * bench.rounds,
            .work = work,
        };
        try bench.results.append(bench.arena, result);
        try bench.print(result);
    }

    /// Adds figures measured after the fact (how fragmented a heap ended up)
    /// to the case just run; nothing when `--only` skipped it.
    fn annotateLast(bench: *Bench, name: []const u8, extra: []const Extra) !void {
        if (bench.results.items.len == 0) return;
        const last = &bench.results.items[bench.results.items.len - 1];
        if (!std.mem.eql(u8, last.case, name)) return;
        const joined = try bench.arena.alloc(Extra, last.work.extra.len + extra.len);
        @memcpy(joined[0..last.work.extra.len], last.work.extra);
        @memcpy(joined[last.work.extra.len..], extra);
        last.work.extra = joined;
        for (extra) |figure| try bench.writer().print("{s:<44}{s} = {d:.4}\n", .{ "", figure.key, figure.value });
        try bench.writer().flush();
    }

    fn call(comptime operation: anytype, context: anytype) !void {
        const ReturnType = @typeInfo(@TypeOf(operation)).@"fn".return_type.?;
        if (@typeInfo(ReturnType) == .error_union) {
            try operation(context);
        } else {
            operation(context);
        }
    }

    fn print(bench: *Bench, result: Result) !void {
        const out = bench.writer();
        try out.print("{s:<44}{d:>9.3} us{d:>9.3} us{d:>8.1}%", .{
            result.case, result.ns_median / 1e3, result.ns_p95 / 1e3, spreadPercent(result),
        });
        if (result.work.bytes > 0) {
            try out.print("{d:>8.2} GB/s", .{gigabytesPerSecond(result)});
        } else if (result.work.items > 1) {
            try out.print("{d:>8.2} ns/item", .{result.ns_median / @as(f64, @floatFromInt(result.work.items))});
        } else {
            try out.print("{d:>8.2} Mop/s", .{1e3 / result.ns_median});
        }
        try out.writeAll("\n");
        try out.flush();
    }

    fn spreadPercent(result: Result) f64 {
        return if (result.ns_median > 0) 100 * (result.ns_p95 - result.ns_median) / result.ns_median else 0;
    }

    fn gigabytesPerSecond(result: Result) f64 {
        return @as(f64, @floatFromInt(result.work.bytes)) / result.ns_median;
    }

    fn finish(bench: *Bench) !void {
        defer bench.writer().flush() catch {};
        const path = bench.out_path orelse return;
        var json: Io.Writer.Allocating = .init(bench.gpa);
        defer json.deinit();
        const w = &json.writer;
        try w.print("{{\"schema\": \"fluxion-bench-v1\", \"lib\": \"{s}\", \"machine\": {{\"cpu\": \"{s}\", \"arch\": \"{s}\", \"os\": \"{s}\"}}, \"optimize\": \"{s}\", \"rounds\": {d},\n \"results\": [\n", .{
            bench.lib, builtin.cpu.model.name, @tagName(builtin.cpu.arch), @tagName(builtin.os.tag), @tagName(builtin.mode), bench.rounds,
        });
        for (bench.results.items, 0..) |result, index| {
            const items: f64 = @floatFromInt(result.work.items);
            try w.print("  {{\"lib\": \"{s}\", \"case\": \"{s}\", \"better\": \"lower\", \"ns_median\": {d}, \"ns_p95\": {d}, \"bytes\": {d}, \"iters\": {d}, \"extra\": {{\"spread_pct\": {d:.2}, \"ns_per_op\": {d:.3}, \"ops_per_s\": {d:.1}", .{
                bench.lib,                                         result.case,
                @as(u64, @intFromFloat(@round(result.ns_median))), @as(u64, @intFromFloat(@round(result.ns_p95))),
                result.work.bytes,                                 result.iters,
                spreadPercent(result),                             result.ns_median,
                1e9 / result.ns_median,
            });
            if (result.work.bytes > 0) try w.print(", \"gb_per_s\": {d:.3}", .{gigabytesPerSecond(result)});
            if (result.work.items > 1) try w.print(", \"items\": {d}, \"ns_per_item\": {d:.3}, \"items_per_s\": {d:.1}", .{
                result.work.items, result.ns_median / items, 1e9 * items / result.ns_median,
            });
            for (result.work.extra) |extra| try w.print(", \"{s}\": {d:.4}", .{ extra.key, extra.value });
            try w.print("}}}}{s}\n", .{if (index + 1 < bench.results.items.len) "," else ""});
        }
        try w.writeAll(" ]}\n");
        try Io.Dir.cwd().writeFile(bench.io, .{ .sub_path = path, .data = json.written() });
        try bench.writer().print("wrote {s}\n", .{path});
    }
};
