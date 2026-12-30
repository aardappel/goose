"""sleep_ms through signals (stdlib/os.goose, POSIX only): a thread of a
shared library sends the sleeping thread SIGUSR1 every 2 ms, with a handler
installed, which ends a nanosleep early (EINTR) whatever SA_RESTART says, as
a profiler's SIGPROF or a SIGCHLD handler does. The sleep must last the
300 ms asked for, built and under the JIT, while the handler runs on
the sleeping thread."""
import os
import subprocess
import tempfile
from pathlib import Path

import toolchain as tc

LIB_SUFFIX = ".dylib" if tc.IS_MACOS else ".so"

LIBRARY_C = r'''
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

static pthread_t target, ticker;
static volatile int running;
static volatile sig_atomic_t handled;
static long period_ns;

static void on_signal(int sig) { (void)sig; handled++; }

static void *tick(void *arg) {
    (void)arg;
    struct timespec ts = { 0, period_ns };
    while (running) {
        nanosleep(&ts, NULL);
        pthread_kill(target, SIGUSR1);
    }
    return NULL;
}

/* SIGUSR1 to the calling thread every `us` microseconds from now on. */
void sigt_start(int64_t us) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGUSR1, &sa, NULL);
    target = pthread_self();
    period_ns = (long)us * 1000;
    running = 1;
    pthread_create(&ticker, NULL, tick, NULL);
}

/* No more signals; how many the handler took. */
int64_t sigt_stop(void) {
    running = 0;
    pthread_join(ticker, NULL);
    return handled;
}
'''

PROGRAM = """\
import std;
import os;

extern "lib/sigtest" {
    fn start(us: i64) = "sigt_start";
    fn stop() -> i64 = "sigt_stop";
}

fn main() {
    start(2000);
    let t0 = clock_ns();
    sleep_ms(300);
    let slept = (clock_ns() - t0) / 1000000;
    print(slept, " ", stop());
}
"""


def check_sleep_signals(exe, cc, base, *, jit):
    """Raises RuntimeError on a failure."""
    if tc.IS_WINDOWS:
        return  # Sleep is not ended by anything a signal does there.
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sleep-signals-", dir=base) as tmp:
        root = Path(tmp)
        (root / "lib").mkdir()
        tc.write_text(root / "sigtest.c", LIBRARY_C)
        ok, log = cc.compile_shared(root / "sigtest.c", root / "lib" / ("libsigtest" + LIB_SUFFIX),
                                    opt=1, extra=["-pthread"])
        if not ok:
            raise RuntimeError(f"sleep signals: building the test library:\n{log}")
        env = dict(os.environ, GOOSE_HOME=str(root / "home"))
        source = root / "sleep_signals.goose"
        tc.write_text(source, PROGRAM)
        app = root / "sleep_signals"

        def run(argv):
            r = subprocess.run([str(a) for a in argv], cwd=root, env=env, capture_output=True,
                               timeout=300)
            return r.returncode, tc.decode(r.stdout), tc.decode(r.stderr)

        code, out, err = run([exe, "build", "-o", app, source])
        if code != 0:
            raise RuntimeError(f"sleep signals: goose build:\n{out}{err}")
        runners = [("built", [app])] + ([("JIT", [exe, "run", source])] if jit else [])
        for how, argv in runners:
            code, out, err = run(argv)
            words = out.split()
            if code != 0 or len(words) != 2:
                raise RuntimeError(f"sleep signals: the {how} program exit {code}:\n{out}{err}")
            slept, handled = int(words[0]), int(words[1])
            # Over 300 ms the ticker sends about 150, a loaded machine far
            # fewer. One is enough to end a sleep that isn't resumed.
            if slept < 300 or handled < 1:
                raise RuntimeError(f"sleep signals: the {how} program's sleep_ms(300) lasted "
                                   f"{slept} ms, through {handled} signals")
