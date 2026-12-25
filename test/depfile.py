"""The inputs of C emission, and a real incremental rebuild when Make or Ninja is installed."""
import os
import shutil
import tempfile
from pathlib import Path

import toolchain as tc


def check_depfile(exe, base):
    exe = Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="depfile-", dir=Path(base).resolve()) as tmp:
        root = Path(tmp)
        env = dict(os.environ, GOOSE_EXE=str(exe))
        env.pop("MAKEFLAGS", None)

        def run(*args, fail=False):
            code, out, err = tc.run_capture(args, cwd=root, env=env, timeout=60)
            if (code != 0) != fail:
                raise RuntimeError(f"{args}: exit {code}\n{out}{err}")

        def require(ok, what):
            if not ok:
                raise RuntimeError(f"depfile: {what}")

        pkg = root / "local package"
        pkg.mkdir()
        tc.write_text(pkg / "p.goose", "namespace p; import .leaf; fn get() -> i64 { value() }\n")
        tc.write_text(pkg / "leaf.goose", "namespace p; fn value() -> i64 { 42 }\n")
        tc.write_text(pkg / "p.build", "// package settings\n")
        tc.write_text(root / "app.build", "// program settings\n")
        tc.write_text(root / "data #1$.txt", "one")
        tc.write_text(root / "app.goose", 'import std; import p from "./local package";\n'
                      'fn main() { print(p::get(), embed_file("data #1$.txt")); }\n')
        dep = root / "deps" / "app.d"
        out = root / "out file.c"
        run(exe, "-o", out.name, "app.goose")
        before = out.read_bytes()
        run(exe, "-o", out.name, "--depfile", dep, "app.goose")
        rule = dep.read_text(encoding="utf-8")
        require(out.read_bytes() == before, "changed C output")
        require(rule.startswith("out\\ file.c: "), rule)
        for name in ["app.goose", "app.build", "std.goose", "data\\ \\#1$$.txt",
                     "local\\ package/p.build", "local\\ package/p.goose",
                     "local\\ package/leaf.goose"]:
            require(rule.count(name) == (1 if name == "app.goose" else 2),
                    f"expected {name} on the target and empty rule: {rule}")

        # A path collision, invalid mode or write error must not refresh the target.
        for args in [["--check"], ["--jit"], ["--parse"], ["--dump-docs"],
                     ["--multi-test"], ["--depfile", "second.d"]]:
            run(exe, "app.goose", "-o", out.name, "--depfile", dep, *args, fail=True)
        run(exe, "app.goose", "--depfile", dep, fail=True)
        run(exe, "build", "app.goose", "-o", out.name, "--depfile", dep, fail=True)
        run(exe, "-o", out.name, "app.goose", "--depfile", fail=True)
        run(exe, "--emit-runtime", "runtime.c", "--depfile", dep, fail=True)
        run(exe, "--depfile", dep, "--emit-runtime", "runtime.c", fail=True)
        require(not (root / "runtime.c").exists(), "--emit-runtime with --depfile")
        for bad in ["./out file.c", "app.goose", "app.build", "data #1$.txt", "deps"]:
            run(exe, "-o", out.name, "--depfile", bad, "app.goose", fail=True)
        require(out.read_bytes() == before and dep.read_text(encoding="utf-8") == rule,
                "a failed invocation replaced existing output")

        # All generated files must be distinct, even without --depfile.
        tc.write_text(root / "host.goose", "export fn twice(x: i64) -> i64 { x + x }\n")
        for args in [["-o", "./app.goose"], ["-o", "local package/leaf.goose"],
                     ["-o", "app.build"], ["-o", "data #1$.txt"],
                     ["--dump-file", "app.goose"], ["--dump-file", "data #1$.txt"],
                     ["build", "-o", "app.goose"]]:
            path = root / args[-1]
            saved = path.read_bytes()
            run(exe, *args, "app.goose", fail=True)
            require(path.read_bytes() == saved, f"{args} modified {path}")
        for name in ("./host.c", "host.goose", "host.debug.json"):
            run(exe, "-o", "host.c", "-g", "--header", name, "host.goose", fail=True)
            require(not (root / "host.c").exists(), "a conflicting header left a C file")
        try:
            os.link(root / "host.goose", root / "alias.c")
        except OSError:
            pass
        else:
            run(exe, "-o", "alias.c", "--header", "host.h", "host.goose", fail=True)

        # File and inline shaders both use the shader compiler's include resolver.
        gfx = Path(__file__).resolve().parent / "gfx"
        run(exe, "-o", "shader.c", "--depfile", dep, gfx / "gfx_shader_sources.goose")
        shader = dep.read_text(encoding="utf-8")
        require(shader.count("probe.frag") == shader.count("probe_common.glsl") == 2,
                f"expected the shader includes on the target and empty rule: {shader}")

        # The shader compiler takes C strings, whereas embed_file reads binary data.
        for src in ("probe.frag", "probe_common.glsl"):
            for name in ("probe.frag", "probe_common.glsl"):
                data = (gfx / name).read_bytes()
                (root / name).write_bytes(data + (b"\0ignored" if name == src else b""))
            code, _, err = tc.run_capture([exe, "--compile-shader", "probe.frag"], cwd=root, env=env)
            require(code == 1 and f"{src}: NUL character in shader source" in err, err)
        tc.write_text(root / "binary.goose", 'fn main() { print(embed_file("probe_common.glsl").len); }\n')
        run(exe, "-o", "binary.c", "--depfile", "binary.d", "binary.goose")

        # Check directory aliases even before either output exists.
        if os.name != "posix":
            return
        (root / "alias").symlink_to("deps", target_is_directory=True)
        run(exe, "-o", "alias/new.c", "--depfile", "deps/new.c", "app.goose", fail=True)
        require(not (root / "deps/new.c").exists(), "aliased outputs were written")

        # Exercise a real incremental build where the tools are installed.
        for tool, build, rules in [
            ("make", "Makefile", 'app.c: app.goose\n\t"$${GOOSE_EXE}" -o $@ --depfile app.d $<\n'
             '-include app.d\n'),
            ("ninja", "build.ninja", 'rule goose\n'
             '  command = "$${GOOSE_EXE}" -o $out --depfile app.d $in\n'
             '  depfile = app.d\nbuild app.c: goose app.goose\n'),
        ]:
            if not shutil.which(tool):
                continue
            tc.write_text(root / build, rules)
            target = root / "app.c"
            if target.exists():
                target.unlink()
            leaf = pkg / "leaf.goose"
            tc.write_text(pkg / "p.goose",
                          "namespace p; import .leaf; fn get() -> i64 { value() }\n")
            tc.write_text(leaf, "namespace p; fn value() -> i64 { 42 }\n")
            run(tool)
            stamp = target.stat().st_mtime_ns
            run(tool)
            require(target.stat().st_mtime_ns == stamp, f"{tool} rebuilt an unchanged program")
            old = target.read_bytes()
            tc.write_text(leaf, "namespace p; fn value() -> i64 { 43 }\n")
            # Make the leaf newer than the C even on coarse file systems.
            os.utime(leaf, ns=(stamp + 1000000000, stamp + 1000000000))
            run(tool)
            require(target.read_bytes() != old, f"{tool} missed a transitive change")

            leaf2 = pkg / "leaf2.goose"
            leaf.rename(leaf2)
            tc.write_text(pkg / "p.goose",
                          "namespace p; import .leaf2; fn get() -> i64 { value() }\n")
            run(tool)
            rebuilt = (root / "app.d").read_text(encoding="utf-8")
            require("leaf2.goose" in rebuilt and "leaf.goose" not in rebuilt,
                    f"{tool} did not recover from an imported-file rename: {rebuilt}")

            leaf2.unlink()
            tc.write_text(pkg / "p.goose",
                          "namespace p; fn get() -> i64 { 44 }\n")
            run(tool)
            rebuilt = (root / "app.d").read_text(encoding="utf-8")
            require("leaf2.goose" not in rebuilt,
                    f"{tool} did not recover from an imported-file removal: {rebuilt}")
