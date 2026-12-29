"""Under -DGS_ABORT_ON_FAIL=1, runtime errors (bounds checks, abort(), panics,
and stack overflows) terminate via abort() so fuzzers and crash harnesses catch
them as crashes, while explicit exit() calls and hosted JIT runs still exit
normally. Default builds without the macro keep exiting with code 1."""
import os
import signal
import subprocess
import tempfile
from pathlib import Path

import toolchain as tc

OOB_PROGRAM = """\
fn show(i: i64) {
    let a: i64[2] = [1, 2];
    print(a[i]);
}
fn main() { show(5); }
"""

ABORT_PROGRAM = """\
fn main() {
    abort("boom");
}
"""

EXIT_PROGRAM = """\
import os;
fn main() {
    exit(2);
}
"""

STACK_OVERFLOW_PROGRAM = """\
fn main() {
    var a: i64[>..] = [];
    while true {
        a.push(1);
    }
}
"""


def _build(exe, source, out, extra, env):
    r = subprocess.run([str(exe), "build", *extra, "-o", str(out), str(source)],
                       cwd=source.parent, env=env, capture_output=True, text=True,
                       errors="replace", timeout=300)
    if r.returncode != 0:
        raise RuntimeError(f"abort_on_fail: goose build {' '.join(extra)}:\n{r.stdout}{r.stderr}")


def _expect_abort(code, label):
    if tc.IS_WINDOWS:
        if code in (0, 1):
            raise RuntimeError(f"abort_on_fail: {label} exited cleanly with {code}, expected abort")
    else:
        if code != -signal.SIGABRT:
            raise RuntimeError(
                f"abort_on_fail: {label} ended with {code}, expected {-signal.SIGABRT} (SIGABRT)"
            )


def check_abort_on_fail(exe, base):
    """Raises RuntimeError on a failure."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="abort-on-fail-", dir=base) as tmp:
        root = Path(tmp)
        env = dict(os.environ, GOOSE_HOME=str(root / "home"))
        oob_src = root / "oob.goose"
        abort_src = root / "abort_msg.goose"
        exit_src = root / "exit_code.goose"
        ovf_src = root / "stack_ovf.goose"
        tc.write_text(oob_src, OOB_PROGRAM)
        tc.write_text(abort_src, ABORT_PROGRAM)
        tc.write_text(exit_src, EXIT_PROGRAM)
        tc.write_text(ovf_src, STACK_OVERFLOW_PROGRAM)

        # Default (GS_ABORT_ON_FAIL=0): OOB exits with 1.
        default_bin = root / ("oob_default" + tc.EXE_SUFFIX)
        _build(exe, oob_src, default_bin, [], env)
        rc = subprocess.run([str(default_bin)], cwd=root, capture_output=True, timeout=60).returncode
        if rc != 1:
            raise RuntimeError(f"abort_on_fail: default OOB ended with {rc}, expected 1")

        # Separate runtime + standalone: OOB and abort() raise SIGABRT; exit(2) stays 2.
        for mode, flags in (("separate", ["-DGS_ABORT_ON_FAIL=1"]),
                            ("standalone", ["--standalone", "-DGS_ABORT_ON_FAIL=1"])):
            oob_bin = root / (f"oob_{mode}" + tc.EXE_SUFFIX)
            _build(exe, oob_src, oob_bin, flags, env)
            rc = subprocess.run([str(oob_bin)], cwd=root, capture_output=True, timeout=60).returncode
            _expect_abort(rc, f"{mode} OOB")

            abort_bin = root / (f"abort_{mode}" + tc.EXE_SUFFIX)
            _build(exe, abort_src, abort_bin, flags, env)
            rc = subprocess.run([str(abort_bin)], cwd=root, capture_output=True, timeout=60).returncode
            _expect_abort(rc, f"{mode} abort()")

            exit_bin = root / (f"exit_{mode}" + tc.EXE_SUFFIX)
            _build(exe, exit_src, exit_bin, flags, env)
            rc = subprocess.run([str(exit_bin)], cwd=root, capture_output=True, timeout=60).returncode
            if rc != 2:
                raise RuntimeError(f"abort_on_fail: {mode} exit(2) ended with {rc}, expected 2")

        # Built data-stack overflow with -DGS_ABORT_ON_FAIL=1 terminates as a crash.
        ovf_bin = root / ("stack_ovf" + tc.EXE_SUFFIX)
        _build(exe, ovf_src, ovf_bin, ["--stack-reserve", "1M", "-DGS_ABORT_ON_FAIL=1"], env)
        rc = subprocess.run([str(ovf_bin)], cwd=root, capture_output=True, timeout=60).returncode
        _expect_abort(rc, "data stack overflow")

        # Hosted JIT (`goose run`): runtime errors and stack overflows still exit 1 cleanly.
        r = subprocess.run([str(exe), "-DGS_ABORT_ON_FAIL=1", str(oob_src)],
                           cwd=root, env=env, capture_output=True, timeout=60)
        if r.returncode != 1:
            raise RuntimeError(f"abort_on_fail: JIT OOB ended with {r.returncode}, expected 1")

        r = subprocess.run(
            [str(exe), "run", "--stack-reserve", "1M", "-DGS_ABORT_ON_FAIL=1", str(ovf_src)],
            cwd=root, env=env, capture_output=True, timeout=60,
        )
        if r.returncode != 1:
            raise RuntimeError(
                f"abort_on_fail: JIT stack overflow ended with {r.returncode}, expected 1"
            )
