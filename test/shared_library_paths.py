"""A Linux C host linked by path finds its Goose library after relocation."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import toolchain as tc


def check_shared_library_paths(exe, cc, base, *, flags=()):
    """Raises RuntimeError on a failure. Linux only; the caller checks it."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="shared-paths-", dir=base) as tmp:
        root = Path(tmp)
        env = dict(os.environ, GOOSE_HOME=str(root / "home"))
        env.pop("LD_LIBRARY_PATH", None)
        source = root / "lib.goose"
        header = root / "library.h"
        host = root / "host.c"
        tc.write_text(source,
                      'export "goose_add" fn add(a: i32, b: i32) -> i32 { a + b }\n')
        tc.write_text(host, '#include "library.h"\n'
                            'int main(int argc, char **argv) {\n'
                            '    goose_init(argc, argv);\n'
                            '    int ok = goose_add(20, 22) == 42;\n'
                            '    goose_exit();\n'
                            '    return ok ? 0 : 1;\n}\n')

        def run(argv, cwd=root):
            r = subprocess.run([str(a) for a in argv], cwd=cwd, env=env,
                               capture_output=True, text=True, timeout=300)
            if r.returncode != 0:
                raise RuntimeError(f"shared library paths ({cwd}): {argv}\n"
                                   f"{r.stdout}{r.stderr}")

        # Relative and absolute -o, the default name, and a basename that
        # -Wl,-soname,<name> would split at its comma.
        for case, name in enumerate(("libx.so", "lib absolute.so", None,
                                     "lib space,comma.so")):
            folder = root / f"case-{case}"
            folder.mkdir()
            lib = folder / (name or "liblib.so")
            local_source = source
            if name is None:
                local_source = folder / "lib.goose"
                shutil.copyfile(source, local_source)
            output = [] if name is None else ["-o", lib if case == 1 else lib.relative_to(root)]
            run([exe, "build", "--shared", *flags, "--cc", cc.cc, "--header", header,
                 *output, local_source])
            app = folder / "host"
            # Link by a relative path containing a directory.
            run([cc.cc, host, lib.relative_to(root), "-Wl,-rpath,$ORIGIN", "-o", app])
            run([app])
            run([app], cwd=folder)
            moved = root / f"moved-{case}"
            shutil.move(folder, moved)
            run([moved / "host"])
