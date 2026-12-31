"""Optional build-time SPIR-V optimization via external spirv-opt."""
import json
import os
import stat
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts"))
import toolchain as tc  # noqa: E402


MOCK_PY = r"""import os, struct, sys
log = os.environ.get("MOCK_SPIRV_LOG")
if "--version" in sys.argv:
    print("SPIRV-Tools version 2026.1")
    sys.exit(0)
if log:
    with open(log, "a", encoding="utf-8") as f:
        f.write(" ".join(sys.argv[1:]) + "\n")
if os.environ.get("MOCK_SPIRV_FAIL") == "1":
    print("mock spirv-opt failure", file=sys.stderr)
    sys.exit(1)
out_path = sys.argv[sys.argv.index("-o") + 1]
in_path = sys.argv[-3]
data = open(in_path, "rb").read()
assert len(data) >= 20 and len(data) % 4 == 0
assert struct.unpack("<I", data[:4])[0] == 0x07230203
# Emit a valid 24-byte SPIR-V payload (magic, version 1.3, generator, bound, schema, OpNop).
opt = struct.pack("<6I", 0x07230203, 0x00010300, 0, 1, 0, 0x00010000)
with open(out_path, "wb") as f:
    f.write(opt)
"""


def make_mock_tool(root):
    py = root / "mock_spirv_opt.py"
    tc.write_text(py, MOCK_PY)
    if os.name == "nt":
        tool = root / "spirv-opt.cmd"
        tc.write_text(tool, f'@echo off\r\n"{sys.executable}" "{py}" %*\r\n')
    else:
        tool = root / "spirv-opt"
        tc.write_text(tool, f'#!/bin/sh\nexec "{sys.executable}" "{py}" "$@"\n')
        tool.chmod(tool.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    return tool


def check_spirv_opt(exe, base):
    exe = Path(exe).resolve()
    probe = Path(__file__).resolve().parent / "gfx" / "probe.frag"
    with tempfile.TemporaryDirectory(prefix="spirv-opt-", dir=Path(base).resolve()) as tmp:
        root = Path(tmp)
        home = root / "goose_home"
        log = root / "calls.log"
        tool = make_mock_tool(root)
        env = dict(os.environ, GOOSE_HOME=str(home), GOOSE_SPIRV_OPT=str(tool),
                   MOCK_SPIRV_LOG=str(log))

        def require(ok, what):
            if not ok:
                raise RuntimeError(f"spirv-opt: {what}")

        def read_calls():
            if not log.exists():
                return []
            return [ln for ln in log.read_text(encoding="utf-8").splitlines() if ln.strip()]

        # 1. `goose toolchain --json` reports the discovered spirv-opt tool.
        code, out, err = tc.run_capture([exe, "toolchain", "--json"], cwd=root, env=env, timeout=60)
        info = json.loads(out)
        require(info.get("spirv_opt") and info["spirv_opt"]["version"] == "2026.1",
                f"toolchain --json missed spirv_opt: {out}{err}")

        # 2. `--compile-shader` stays unoptimized by default, optimizes with -O2,
        # and keeps MSL and HLSL payloads byte-for-byte intact.
        code, raw_info, err = tc.run_capture([exe, "--compile-shader", probe], cwd=root, env=env, timeout=60)
        require(code == 0 and len(read_calls()) == 0, f"default --compile-shader invoked spirv-opt: {raw_info}{err}")
        code, raw_msl, _ = tc.run_capture([exe, "--compile-shader", probe, "--shader-source", "msl"], cwd=root, env=env, timeout=60)
        require(code == 0, "raw msl")
        code, raw_hlsl, _ = tc.run_capture([exe, "--compile-shader", probe, "--shader-source", "hlsl"], cwd=root, env=env, timeout=60)
        require(code == 0, "raw hlsl")

        code, opt_info, err = tc.run_capture([exe, "-O2", "--compile-shader", probe], cwd=root, env=env, timeout=60)
        require(code == 0 and "SPIR-V 24," in opt_info, f"-O2 --compile-shader: {opt_info}{err}")
        calls = read_calls()
        require(len(calls) == 1 and "-O --preserve-bindings --preserve-spec-constants" in calls[0],
                f"unexpected spirv-opt flags: {calls}")
        code, opt_msl, _ = tc.run_capture([exe, "-O2", "--compile-shader", probe, "--shader-source", "msl"], cwd=root, env=env, timeout=60)
        code, opt_hlsl, _ = tc.run_capture([exe, "-O2", "--compile-shader", probe, "--shader-source", "hlsl"], cwd=root, env=env, timeout=60)
        # Body after the header line must match exactly.
        require(opt_msl.split("\n", 2)[2] == raw_msl.split("\n", 2)[2], "MSL changed after spirv-opt")
        require(opt_hlsl.split("\n", 2)[2] == raw_hlsl.split("\n", 2)[2], "HLSL changed after spirv-opt")
        # Both of those --shader-source calls hit the disk cache.
        require(len(read_calls()) == 1, f"expected disk cache hit, got {read_calls()}")

        # 3. Full `goose build` test if a C toolchain is available.
        if not info.get("cc"):
            return
        # Clear cache & log so `goose build` tests both fresh optimize and cache hit.
        log.unlink()
        for p in (home / "build" / "shaders").glob("*.spv"):
            p.unlink()

        tc.write_text(root / "probe.frag", probe.read_text(encoding="utf-8"))
        tc.write_text(root / "probe_common.glsl", (probe.parent / "probe_common.glsl").read_text(encoding="utf-8"))
        tc.write_text(root / "data.bin", "GSHD_RAW_FILE_PAYLOAD")
        tc.write_text(root / "app.goose", """import std;
let sh = embed_shader("probe.frag");
let raw = embed_file("data.bin");
fn u32le(b: const u8[:], o: i64) -> u32 {
    b[o] | ((b[o + 1] as u32) << 8) | ((b[o + 2] as u32) << 16) | ((b[o + 3] as u32) << 24)
}
fn main() {
    let spv_sz = u32le(sh, 36);
    let msl_off = u32le(sh, 40);
    let msl_sz = u32le(sh, 44);
    let hlsl_off = u32le(sh, 48);
    let hlsl_sz = u32le(sh, 52);
    print(spv_sz, " ", sh[msl_off + msl_sz] as i64, " ", sh[hlsl_off + hlsl_sz] as i64, " ", raw.len);
}
""")
        out_exe = root / ("app.exe" if os.name == "nt" else "app")

        # Release build optimizes and writes cache (does not touch GSHD embed_file).
        code, out, err = tc.run_capture([exe, "build", "-v", "app.goose", "-o", out_exe], cwd=root, env=env, timeout=120)
        require(code == 0 and "optimized 1/1 shader(s)" in out and "(0 cached)" in out,
                f"release build: exit {code}\n{out}{err}")
        require(len(read_calls()) == 1, f"expected 1 spirv-opt call on build, got {read_calls()}")
        code, run_out, run_err = tc.run_capture([out_exe], cwd=root, env=env, timeout=30)
        require(code == 0 and run_out.strip() == "24 0 0 21", f"opt app output: {run_out!r} {run_err}")

        # Second release build hits the cache (no new spirv-opt invocation).
        code, out, err = tc.run_capture([exe, "build", "-v", "app.goose", "-o", out_exe], cwd=root, env=env, timeout=120)
        require(code == 0 and "(1 cached)" in out and len(read_calls()) == 1,
                f"cached build: exit {code}\n{out}{err}")

        # --debug, -O0 and GOOSE_SPIRV_OPT=off all skip spirv-opt.
        for label, extra_args, extra_env in [
            ("--debug", ["--debug"], {}),
            ("-O0", ["-O0"], {}),
            ("GOOSE_SPIRV_OPT=off", [], {"GOOSE_SPIRV_OPT": "off"}),
        ]:
            e2 = dict(env, **extra_env)
            code, out, err = tc.run_capture([exe, "build", *extra_args, "app.goose", "-o", out_exe],
                                            cwd=root, env=e2, timeout=120)
            require(code == 0, f"{label} build failed: {out}{err}")
            code, run_out, _ = tc.run_capture([out_exe], cwd=root, env=e2, timeout=30)
            parts = run_out.strip().split()
            require(code == 0 and len(parts) == 4 and int(parts[0]) > 24 and parts[1:] == ["0", "0", "21"],
                    f"{label} unexpectedly optimized: {run_out!r}")
        require(len(read_calls()) == 1, f"skipped builds invoked spirv-opt: {read_calls()}")

        # Failing spirv-opt emits a warning and falls back to valid unoptimized SPIR-V.
        for p in (home / "build" / "shaders").glob("*.spv"):
            p.unlink()
        fail_env = dict(env, MOCK_SPIRV_FAIL="1")
        code, out, err = tc.run_capture([exe, "build", "app.goose", "-o", out_exe],
                                        cwd=root, env=fail_env, timeout=120)
        require(code == 0 and "warning: spirv-opt failed" in err,
                f"failing spirv-opt should warn and succeed: exit {code}\n{out}{err}")
        code, run_out, _ = tc.run_capture([out_exe], cwd=root, env=fail_env, timeout=30)
        parts = run_out.strip().split()
        require(code == 0 and int(parts[0]) > 24 and parts[1:] == ["0", "0", "21"],
                f"fallback app output bad: {run_out!r}")


if __name__ == "__main__":
    exe = sys.argv[1] if len(sys.argv) > 1 else str(tc.REPO_ROOT / "build" / "Release" / "goose.exe")
    check_spirv_opt(exe, tempfile.gettempdir())
    print("spirv_opt: PASS")
