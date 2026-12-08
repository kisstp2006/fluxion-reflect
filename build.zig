// SPDX-License-Identifier: BSL-1.0

const std = @import("std");

const c_flags: []const []const u8 = &.{ "-std=c11", "-Wall", "-Wextra", "-Werror" };
const c_shared_flags: []const []const u8 = &.{ "-std=c11", "-Wall", "-Wextra", "-Werror", "-DFX_REFLECT_SHARED", "-DFX_REFLECT_BUILD" };
const core_dir = "Code/Foundation/Reflection/";
const test_dir = "UnitTests/FoundationTest/Reflection/";

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    // The core is always optimised: a Debug build of it says nothing.
    const core_optimize: std.lang.Optimize = if (optimize == .debug) .fast else optimize;
    const json = b.dependency("fluxion_json", .{ .target = target, .optimize = core_optimize });
    const json_static = nativeOf(json, "fluxion_json_static");

    const static = coreLibrary(b, target, core_optimize, "fluxion_reflect_static", .static);
    const shared = coreLibrary(b, target, core_optimize, "fluxion_reflect", .dynamic);
    shared.root_module.linkLibrary(json_static);
    const native = b.step("native", "Build the C core as a static and a shared library, with its header");
    native.dependOn(&b.addInstallArtifact(static, .{}).step);
    // wasm has no stable shared libraries: a page links the static one.
    if (!target.result.cpu.arch.isWasm()) native.dependOn(&b.addInstallArtifact(shared, .{}).step);
    b.getInstallStep().dependOn(native);

    // zig build test: the C API from C.
    const c_test = program(b, target, optimize, "fluxion-reflect-c-tests", test_dir ++ "native_c.c", &.{ static, json_static });
    const run_c_test = b.addRunArtifact(c_test);
    run_c_test.expectExitCode(0);
    b.step("test", "Run the C API tests").dependOn(&run_c_test.step);

    // zig build bench [-- --out reflect.json --only NAME --rounds N]
    const bench = program(b, target, core_optimize, "fluxion-reflect-bench", "Tools/Bench/bench.c", &.{ static, json_static });
    b.installArtifact(bench);
    const run_bench = b.addRunArtifact(bench);
    run_bench.addPassthruArgs();
    b.step("bench", "Time fields, paths, calls, the registry and JSON through reflection").dependOn(&run_bench.step);

    // zig build test-managed: the C# layer against the shared library.
    const dotnet = b.option([]const u8, "dotnet", "Path to the .NET SDK's dotnet") orelse "dotnet";
    const managed = b.addSystemCommand(&.{ dotnet, "run", "--project" });
    managed.addFileArg(b.path(test_dir ++ "Managed/Fluxion.Reflect.Tests.csproj"));
    managed.addArgs(&.{ "--configuration", "Release" });
    managed.addDirectoryArg2(shared.getEmittedBin().dirname(), .{ .prefix = "--property:FluxionReflectNativeDir=", .make_absolute = true });
    b.step("test-managed", "Run the C# layer's tests (.NET 10)").dependOn(&managed.step);

    // zig build test-c3: the C3 module's tests, against the static library.
    const c3c = b.option([]const u8, "c3c", "Path to the C3 compiler (c3c)") orelse "c3c";
    const c3 = b.addSystemCommand(&.{ c3c, "compile-test", "--test-quiet" });
    c3.addFileArg2(b.path(core_dir ++ "C3/fluxion_reflect.c3"), .{ .make_absolute = true });
    c3.addFileArg2(b.path(test_dir ++ "fluxion_reflect_test.c3"), .{ .make_absolute = true });
    for ([_]*std.Build.Step.Compile{ static, json_static }) |lib| {
        c3.addArg("-l");
        c3.addFileArg2(lib.getEmittedBin(), .{ .make_absolute = true });
    }
    c3.addArg("--obj-out");
    _ = c3.addOutputDirectoryArg2("c3-obj", .{ .make_absolute = true });
    c3.addArg("-o");
    _ = c3.addOutputFileArg2("fluxion-reflect-c3-tests", .{ .make_absolute = true });
    const c3_scratch = b.addWriteFiles();
    _ = c3_scratch.add("README", "c3c working directory");
    c3.setCwd(c3_scratch.getDirectory());
    b.step("test-c3", "Run the C3 module's tests").dependOn(&c3.step);
}

/// A library a dependency builds for its `native` step.
fn nativeOf(dep: *std.Build.Dependency, name: []const u8) *std.Build.Step.Compile {
    const native = dep.builder.top_level_steps.get("native") orelse @panic("no native step");
    for (native.step.dependencies.items) |step| {
        const install = step.cast(std.Build.Step.InstallArtifact) orelse continue;
        if (std.mem.eql(u8, install.artifact.name, name)) return install.artifact;
    }
    std.debug.panic("no {s} in the native step", .{name});
}

fn coreLibrary(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.lang.Optimize,
    name: []const u8,
    linkage: std.builtin.LinkMode,
) *std.Build.Step.Compile {
    const m = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true, .pic = true });
    includes(b, m);
    m.addCSourceFile(.{ .file = b.path(core_dir ++ "Implementation/fluxion_reflect.c"), .flags = if (linkage == .dynamic) c_shared_flags else c_flags });
    const lib = b.addLibrary(.{ .name = name, .linkage = linkage, .root_module = m });
    // Its stack probes (__chkstk_ms on Windows) come from compiler-rt, which a
    // C3 or C program linking the static library would not otherwise have.
    if (linkage == .static) lib.bundle_compiler_rt = true;
    lib.installHeader(b.path(core_dir ++ "fluxion_reflect.h"), "fluxion_reflect.h");
    lib.installHeader(b.dependency("fluxion_foundation", .{}).path("Code/Foundation/Basics/fluxion_basics.h"), "fluxion_basics.h");
    return lib;
}

/// A C program over the static libraries.
fn program(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.lang.Optimize,
    name: []const u8,
    file: []const u8,
    libs: []const *std.Build.Step.Compile,
) *std.Build.Step.Compile {
    const m = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true });
    includes(b, m);
    m.addCSourceFile(.{ .file = b.path(file), .flags = c_flags });
    for (libs) |lib| m.linkLibrary(lib);
    return b.addExecutable(.{ .name = name, .root_module = m });
}

/// The library's own header, the Foundation's (basics, tests), and
/// fluxion-hash's, fluxion-text's and fluxion-json's.
fn includes(b: *std.Build, m: *std.Build.Module) void {
    m.addIncludePath(b.path(core_dir));
    const foundation = b.dependency("fluxion_foundation", .{});
    for ([_][]const u8{ "Basics", "Testing" }) |dir| m.addIncludePath(foundation.path(b.fmt("Code/Foundation/{s}", .{dir})));
    m.addIncludePath(b.dependency("fluxion_hash", .{}).path("Code/Foundation/Hashing"));
    m.addIncludePath(b.dependency("fluxion_text", .{}).path("Code/Foundation/Strings"));
    m.addIncludePath(b.dependency("fluxion_json", .{}).path("Code/Foundation/Serialization"));
}
