"""Handled POSIX signals must not end stdin or file reads, including a
partially read line or fread buffer. Real EOF and permanent errors still end
the read. Uses a pipe (a FIFO for read_file) and a handler without SA_RESTART.
"""
import errno
import os
from pathlib import Path
import select
import signal
import subprocess
import tempfile
import time

import toolchain as tc

HELPER = r"""
#include <signal.h>
#include <unistd.h>
static volatile sig_atomic_t seen;
static void handled(int sig) { (void)sig; seen = 1; }
int prepare_input(int bad) {
    struct sigaction sa = {0};
    sa.sa_handler = handled;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGUSR1, &sa, 0) != 0) return 0;
    if (bad) close(STDIN_FILENO);
    return 1;
}
int input_signal_seen(void) { return seen; }
"""

PROGRAM = r"""import os;
extern fn prepare_input(bad: i32) -> i32;
extern fn input_signal_seen() -> i32;
fn main() {
    let argv = args();
    assert(prepare_input(if argv[3] == "bad" { 1 } else { 0 }) != 0);
    print("ready");
    flush_stdout();
    var got: u8[>..] = [];
    got.append("prefix:");
    if argv[1] == "lines" {
        while read_line(got) { got.append("|"); }
    } else if argv[1] == "all" {
        read_stdin(got);
    } else if argv[1] == "pieces" {
        while read_stdin(got, 3) {}
    } else {
        print(read_file(argv[2], got));
    }
    if argv[3] == "signal" { assert(input_signal_seen() != 0); }
    write_stdout(got);
}
"""


def check_input_signals(exe, base, *, jit):
    """Raises RuntimeError on a failure; Windows has no POSIX EINTR."""
    if tc.IS_WINDOWS:
        return
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="input-signals-", dir=base) as tmp:
        root = Path(tmp)
        env = dict(os.environ, GOOSE_HOME=str(root / "home"))
        source = root / "input.goose"
        tc.write_text(source, PROGRAM)
        tc.write_text(root / "input.c", HELPER)
        tc.write_text(root / "input.build", 'c_sources = ["input.c"];\n')
        app = root / "input"
        built = subprocess.run([exe, "build", "-o", str(app), str(source)], cwd=root,
                               env=env, capture_output=True, timeout=300)
        if built.returncode:
            raise RuntimeError(f"input signals: build:\n{tc.decode(built.stdout + built.stderr)}")
        runners = [("built", [str(app)])]
        if jit:
            runners.append(("JIT", [exe, "run", str(source), "--"]))
        fifo = root / "input.fifo"
        os.mkfifo(fifo)
        for how, argv in runners:
            for mode in ("lines", "all", "pieces", "file"):
                for kind in ("signal", "eof", "bad"):
                    feed = None
                    path = root if kind == "bad" else fifo
                    p = subprocess.Popen(argv + [mode, str(path), kind], cwd=root, env=env,
                                         stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                         stderr=subprocess.PIPE, bufsize=0)
                    try:
                        ready = select.select([p.stdout], [], [], 30)[0]
                        marker = p.stdout.readline() if ready else b""
                        if marker != b"ready\n":
                            if p.poll() is None:
                                p.kill()
                            out, err = p.communicate()
                            raise RuntimeError(f"input signals: {how} {mode} {kind}: no ready marker: "
                                               f"{marker + out!r} {tc.decode(err)}")
                        if mode == "file" and kind != "bad":
                            # Wait for the reader's open before supplying the
                            # writer, so even immediate EOF cannot race it.
                            deadline = time.monotonic() + 30
                            while True:
                                try:
                                    fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
                                    feed = os.fdopen(fd, "wb", buffering=0)
                                    break
                                except OSError as e:
                                    if (e.errno != errno.ENXIO or p.poll() is not None or
                                            time.monotonic() >= deadline):
                                        raise
                                    time.sleep(.002)
                        if kind == "signal":
                            for chunk in (b"", b"ab\r", b"\nc\0", b"d\r"):
                                if chunk:
                                    (feed or p.stdin).write(chunk)
                                    (feed or p.stdin).flush()
                                # Several signals per chunk exercise both an
                                # empty read and reads after partial data.
                                for _ in range(5):
                                    p.send_signal(signal.SIGUSR1)
                                    time.sleep(.002)
                        if feed:
                            feed.close()
                        p.stdin.close()
                        p.stdin = None
                        out, err = p.communicate(timeout=30)
                        want = b"prefix:"
                        if kind == "signal":
                            want += b"ab|c\0d\r|" if mode == "lines" else b"ab\r\nc\0d\r"
                        if mode == "file":
                            want = (b"false\n" if kind == "bad" else b"true\n") + want
                        if p.returncode or out != want:
                            raise RuntimeError(f"input signals: {how} {mode} {kind}: expected "
                                               f"{want!r}, exit {p.returncode}, got {out!r}: "
                                               f"{tc.decode(err)}")
                    except BrokenPipeError as e:
                        raise RuntimeError(f"input signals: {how} {mode}: read ended before input") from e
                    finally:
                        if feed:
                            feed.close()
                        if p.poll() is None:
                            p.kill()
                        p.communicate()
