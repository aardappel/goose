"""Paths on the command line and in imports: -o into a directory that does not
exist yet, for the C and for `goose build`'s executable; a package source of
"." or ".."; an --include path rooted by a leading separator kept as it is
when -o names a file in the working directory; an import that resolves
nowhere, which names the module and where it was looked for, or says that no
standard library was found; a directory where a file is read, a source or
an embed_file, which a POSIX system opens and then fails to read; a compiler
with no source tree around it, which finds the standard library it was
configured with; and --gen-runtime-header from such a compiler, which says it
cannot find the runtime's sources."""
import os
import re
import shutil
import tempfile
from pathlib import Path

import toolchain as tc


def _configured_stdlib(exe):
    """Returns the GOOSE_STDLIB_PATH baked into `exe` by CMake if its build
    directory's generated/build_paths.h is beside it, else None."""
    p = Path(exe).resolve().parent
    for cand in (p / "generated" / "build_paths.h", p.parent / "generated" / "build_paths.h"):
        if cand.is_file():
            m = re.search(r'^#define\s+GOOSE_STDLIB_PATH\s+"((?:\\.|[^"\\])*)"',
                          cand.read_text(encoding="utf-8"), re.M)
            if m:
                return re.sub(r'\\(["\\])', r'\1', m.group(1))
    return None


def _has_nearby_stdlib(exe):
    p = Path(exe).resolve().parent
    for _ in range(4):
        if (p / "stdlib" / "std.goose").is_file():
            return True
        if p.parent == p:
            break
        p = p.parent
    return False


def check_cli_paths(exe, cc, base, *, jit=False):
    """Raises RuntimeError on a failure."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    configured = _configured_stdlib(exe)
    configured_exists = bool(configured and Path(configured).is_dir())
    with tempfile.TemporaryDirectory(prefix="cli-paths-", dir=base) as tmp:
        root = Path(tmp)
        clean_env = {k: v for k, v in os.environ.items() if k not in ("GOOSE_STDLIB", "GOOSE_RUNTIME")}
        env = dict(clean_env)
        # When a packager configures GOOSE_STDLIB_PATH to a not-yet-installed
        # prefix (or "") and builds out of tree, provide the tree's stdlib for
        # the non-discovery checks; the lone-compiler check below still runs
        # with clean_env to verify GOOSE_STDLIB_PATH itself.
        if configured is not None and not configured_exists and not _has_nearby_stdlib(exe):
            env["GOOSE_STDLIB"] = os.environ.get("GOOSE_STDLIB",
                                                 str(Path(__file__).resolve().parent.parent / "stdlib"))

        def run(argv, cwd=root, run_env=None):
            code, out, err = tc.run_capture(argv, cwd=cwd, env=env if run_env is None else run_env,
                                            timeout=300)
            return code, out + err

        def require(good, what, text):
            if not good:
                raise RuntimeError(f"command line paths: {what}:\n{text}")

        probe = root / "probe.goose"
        tc.write_text(probe, 'import std;\nfn main() { print("paths"); }\n')

        cfile = root / "new" / "c" / "probe.c"
        code, text = run([exe, "-o", cfile, probe])
        require(code == 0 and cfile.is_file(), "-o into a new directory", text)
        if cc:
            built = root / "new" / "bin" / ("probe" + tc.EXE_SUFFIX)
            code, text = run([exe, "build", "-o", built, probe])
            require(code == 0 and built.is_file(), "goose build -o into a new directory", text)

        # A package whose root is the program's directory, and its parent.
        (root / "dots" / "app").mkdir(parents=True)
        tc.write_text(root / "dots" / "dots.goose", "namespace dots;\nfn seven() -> i64 { 7 }\n")
        tc.write_text(root / "dots" / "app" / "app.goose",
                      'import std;\nimport dots from "..";\nfn main() { print(dots::seven()); }\n')
        code, text = run([exe, "check", root / "dots" / "app" / "app.goose"])
        require(code == 0, 'a package from ".."', text)
        tc.write_text(root / "dots" / "here.goose",
                      'import std;\nimport dots from ".";\nfn main() { print(dots::seven()); }\n')
        code, text = run([exe, "check", root / "dots" / "here.goose"])
        require(code == 0, 'a package from "."', text)

        # The same file by its relative path and by its absolute package path.
        tc.write_text(root / "both.goose", 'import dots from "./dots";\nimport .dots.dots;\n'
                      'fn main() { print(dots::seven()); }\n')
        code, text = run([exe, "check", "both.goose"])
        require(code == 0, "a module reached by two paths", text)

        # Rooted by its separator alone, as a path is on POSIX, or on Windows
        # on the current drive.
        header = root / "inc_probe.h"
        tc.write_text(header, "/* An --include header. */\n")
        rooted = header.as_posix()
        if tc.IS_WINDOWS:
            rooted = rooted[2:]
        code, text = run([exe, "-o", "rooted.c", "--include", rooted, probe])
        written = (root / "rooted.c").read_text(encoding="utf-8") if code == 0 else ""
        require(f'#include "{rooted}"' in written,
                f"--include {rooted} with -o rooted.c",
                text + "".join(line for line in written.splitlines(True) if "#include" in line))

        if jit:
            # Combining -o into a nested directory with --jit must keep
            # relative #includes in the written C file while still resolving
            # sidecar c_headers and CWD-relative --include headers in TinyCC.
            (root / "jitinc").mkdir()
            tc.write_text(root / "jitinc" / "helper.h",
                          "#include <stdint.h>\n"
                          "static inline int64_t helper_add(int64_t x) { return x + 10; }\n")
            tc.write_text(root / "jitinc" / "app.build", 'c_headers = ["helper.h"];\n')
            tc.write_text(root / "cwd_inc.h",
                          "#include <stdint.h>\n"
                          "static inline int64_t cwd_mul(int64_t x) { return x * 2; }\n")
            tc.write_text(root / "jitinc" / "app.goose",
                          "extern fn helper_add(x: i64) -> i64;\n"
                          "extern fn cwd_mul(x: i64) -> i64;\n"
                          "fn main() { print(cwd_mul(helper_add(16))); }\n")
            deep_abs = root / "deep" / "a" / "b" / "c" / "d" / "out.c"
            code, text = run([exe, "-o", deep_abs, "--jit", "--include", "cwd_inc.h",
                              root / "jitinc" / "app.goose"])
            written = deep_abs.read_text(encoding="utf-8") if deep_abs.is_file() else ""
            require(code == 0 and text.strip() == "52" and
                    '#include "../../../../../jitinc/helper.h"' in written,
                    "-o <nested-abs> --jit with c_headers and --include",
                    text + "".join(line for line in written.splitlines(True) if "#include" in line))
            deep_rel = Path("deep/a/b/c/d/rel.c")
            code, text = run([exe, "-o", deep_rel, "--jit", "--include", "cwd_inc.h",
                              root / "jitinc" / "app.goose"])
            written = (root / deep_rel).read_text(encoding="utf-8") if (root / deep_rel).is_file() else ""
            require(code == 0 and text.strip() == "52" and
                    '#include "../../../../../cwd_inc.h"' in written,
                    "-o <nested-rel> --jit with c_headers and --include",
                    text + "".join(line for line in written.splitlines(True) if "#include" in line))

        tc.write_text(root / "missing.goose", "import std;\nimport no_such_module;\n"
                                              "fn main() {}\n")
        code, text = run([exe, "check", root / "missing.goose"])
        require(code == 1 and "missing.goose:2: error: cannot find the module no_such_module, "
                              "looked for" in text and
                text.count("no_such_module.goose") >= 2, "an import resolving nowhere", text)
        # A standard library found from the compiler's directory is named by
        # its normalized path, which diagnostics and runtime errors print for
        # its files.
        tc.write_text(root / "libdiag.goose", "import slot_pool;\nfn main() {\n"
                                              "    var pool = slot_pool<i64> {};\n"
                                              "    let r = pool.alloc_ref(1);\n"
                                              "    pool.free_ref(r);\n}\n")
        code, text = run([exe, "check", "--diagnostics", "json", root / "libdiag.goose"])
        files = [f.replace("\\\\", "/") for f in re.findall(r'"file": *"([^"]*)"', text)]
        require(code == 1 and any(f.endswith("/slot_pool.goose") for f in files) and
                not any("/../" in f or "/./" in f for f in files),
                "a standard library file's path in a diagnostic", text)
        # The source tree's standard library, named by --stdlib, as stdlib/ in
        # the working directory and, for a compiler in its build tree, beside
        # the compiler: it is looked in once. An installed compiler's own
        # standard library is another place, listed too.
        stdlib = Path(__file__).resolve().parent.parent / "stdlib"
        code, text = run([exe, "check", "--stdlib", stdlib, root / "missing.goose"],
                         cwd=stdlib.parent)
        require(code == 1 and text.count(f"{stdlib.as_posix()}/no_such_module.goose") == 1,
                "an import resolving nowhere, with the standard library found three ways", text)
        # One that holds std.goose is the whole of it: a module it lacks isn't
        # taken from the compiler's own, whose std.goose would come along.
        # A directory without std.goose adds its modules to the compiler's.
        only = root / "onlystd"
        only.mkdir()
        shutil.copy2(stdlib / "std.goose", only)
        tc.write_text(root / "usespath.goose",
                      'import path;\nfn main() { print(path::ext("a.b")); }\n')
        code, text = run([exe, "check", "--stdlib", only, root / "usespath.goose"])
        require(code == 1 and "cannot find the module path" in text and
                "already declared" not in text, "a --stdlib without the module imported", text)
        extra = root / "extra"
        extra.mkdir()
        tc.write_text(extra / "toolbox.goose", "fn hammer() -> i64 { return 3; }\n")
        tc.write_text(root / "usesboth.goose", "import path;\nimport toolbox;\n"
                      'fn main() { print(path::ext("a.b"), hammer()); }\n')
        code, text = run([exe, "check", "--stdlib", extra, root / "usesboth.goose"])
        require(code == 0, "a --stdlib that adds a module", text)

        (root / "adir").mkdir()
        code, text = run([exe, "check", root / "adir"])
        require(code == 1 and "cannot open file: " in text, "a directory as the source", text)
        tc.write_text(root / "embeds.goose", 'fn main() { print(embed_file("adir").len); }\n')
        code, text = run([exe, "check", root / "embeds.goose"])
        require(code == 1 and "error: embed_file: cannot open " in text,
                "a directory to embed_file", text)

        # A compiler with no standard library around it, as from a build
        # directory outside the source tree, finds the one it was configured
        # with. When a packager configured a destination prefix not installed
        # yet (or empty), verify the compiler searches that exact path (or none).
        lone = root / "lone" / "a" / "b" / "c"
        lone.mkdir(parents=True)
        lonexe = shutil.copy2(exe, lone / Path(exe).name)
        code, text = run([lonexe, "check", probe], cwd=lone, run_env=clean_env)
        if configured is not None and not configured_exists:
            want_dir = Path(configured).as_posix().rstrip("/") + "/" if configured else ""
            require(code == 1 and "found no standard library" in text and
                    (not want_dir or want_dir in text.replace("\\", "/")),
                    "the configured standard library (not installed yet)", text)
        else:
            require(code == 0, "the configured standard library", text)
            code, text = run([lonexe, "check", root / "missing.goose"], cwd=lone, run_env=clean_env)
            require(code == 1 and "cannot find the module no_such_module" in text and
                    "found no standard library" not in text and
                    re.search(r"/stdlib/no_such_module\.goose", text),
                    "an import resolving nowhere, from the configured standard library", text)
        # Nor the runtime's sources, which --gen-runtime-header says.
        code, text = run([lonexe, "--gen-runtime-header"], cwd=lone, run_env=clean_env)
        require(code == 1 and "cannot locate the runtime sources" in text,
                "--gen-runtime-header outside a source tree", text)
