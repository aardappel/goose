"""Every module of the standard library and the built-in packages, each checked
as a program of its own. A program's check leaves out the library functions it
does not use, so an error in one that no fixture uses shows only here."""
import shutil
import tempfile
from pathlib import Path

import toolchain as tc

STDLIB = tc.REPO_ROOT / "stdlib"


def builtin_sources(exe, modules, tmp):
    """The file of each of `modules`, which are compiled into the compiler: it
    knows where their packages are, and names them in a depfile."""
    if not modules:
        return []
    probe, dep = tmp / "probe.goose", tmp / "probe.d"
    tc.write_text(probe, "".join(f"import {m};\n" for m in modules) + "fn main() {}\n")
    code, out, err = tc.run_capture([exe, "-o", tmp / "probe.c", "--depfile", dep, probe])
    if code != 0:
        raise RuntimeError(f"importing {', '.join(modules)}: exit {code}\n{out}{err}")
    # The empty rules, one to a line, have one path each.
    files = [Path(line[:-1].replace("\\ ", " ").replace("\\#", "#").replace("$$", "$"))
             for line in dep.read_text(encoding="utf-8").splitlines() if line.endswith(":")]
    found = []
    for m in modules:
        at = [f for f in files if f.name == f"{m}.goose"]
        if len(at) != 1:
            raise RuntimeError(f"the depfile of a program importing {m} names {len(at)} {m}.goose")
        found.append(at[0])
    return found


def check_library_modules(exe, base, builtin):
    exe = Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="library-", dir=Path(base).resolve()) as tmp:
        tmp = Path(tmp)

        def check(path, *args):
            code, out, err = tc.run_capture([exe, "check", *args, path])
            return code, out + err

        modules = sorted(STDLIB.glob("*.goose")) + builtin_sources(exe, builtin, tmp)
        for path in modules:
            code, text = check(path)
            if code != 0:
                raise RuntimeError(f"{path}: exit {code}\n{text}")

        # Checking a module reaches a function nothing calls, and checking a
        # program that imports the module does not.
        lib = tmp / "stdlib"
        shutil.copytree(STDLIB, lib)
        with open(lib / "json.goose", "a", encoding="utf-8", newline="\n") as f:
            f.write('\nfn nothing_calls_this(a: i32) -> i32 { "text" }\n')
        code, text = check(lib / "json.goose", "--stdlib", lib)
        if code != 1 or "expected a value of type i32" not in text or "nothing_calls_this" not in text:
            raise RuntimeError(f"an error in an unused function of json.goose: exit {code}\n{text}")
        user = tmp / "user.goose"
        tc.write_text(user, "import json;\nfn main() {}\n")
        code, text = check(user, "--stdlib", lib)
        if code != 0:
            raise RuntimeError(f"a program that does not use the function: exit {code}\n{text}")
        return len(modules)
