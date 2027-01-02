#!/usr/bin/env python3
"""Goose test runner: parses every test file, checks dump/reparse/dump
roundtrips to identical output, typechecks files not marked `parse-only` on
their first line, checks that error tests fail in the right phase, and (when a
C compiler is available) compiles and runs the generated C at -O0 and -O2,
comparing the two runs and required output in expected/<name>.out.
expected/<name>.aborts marks tests whose run is expected to end in a runtime
abort (nonzero exit) after printing their expected stdout. Each nonblank line
in expected/<name>.stderr must occur in stderr, so an unrelated crash cannot
satisfy an expected abort. Compiler error fixtures require `// error:`
diagnostic substrings in their source and the compiler's normal error exit.
`// warning:` substrings declare the warnings a fixture's typecheck prints,
one warning line each, in any order; a positive fixture without them must
print none. A first-line `runtime-debug` marker adds a targeted
GS_DEBUG=1 run, alongside the existing codegen_exec debug coverage. A
first-line `par-test` marker runs each built program once more with
GOOSE_THREADS=1, so a `par for` program's output is checked not to depend on
the pool (§11.3).
A first-line `dump-runtime` marker also executes the parser's dump, checking
that stable roundtripping preserved the original program's behavior.

A compiler built with the TinyCC backend runs the same programs a second way,
in JIT mode: no C file and no external compiler, the generated C built and run
inside the compiler process. Those runs are compared with the same blessed
outputs. A first-line `no-jit` marker leaves a test out of them, and a program
the backend refuses outright is counted as a skip, not a failure.

The examples of the language reference (docs/reference.md) and of the guide
to parallel loops (docs/parallel_loops.md) are checked by
scripts/check_doc_examples.py, a process of its own like the samples' runner:
every code block of a document compiles, the blocks marked `// error` fail,
and where the JIT runs, each complete program's output is the one the
document shows after it.

The audio/ tests use the SDL3 PCM mixer without a device, the gfx/ tests
use the SDL3 graphics module, the physics/ tests the Box3D
physics module and the ui/ tests the Nuklear ui module. They always parse,
typecheck and generate C; they build and run where the compiler has the
native layers they use built in -- their category's, and any other they
import, as a ui test drawing through gfx does -- built by `goose build`,
which links the packages the compiler was configured with, and a machine
without a GPU device counts as a skip for gfx. A fixture there with
`// error:` markers is a rejection test, as in errors_tc/. The packages
check their modules against their C layers themselves (test/api_check.py in
each of their repositories).

Profiles keep the CI coverage deliberate: baseline compares Goose/native C
-O0 and -O2 plus the targeted debug-runtime runs; sanitize uses Goose -O2 and
Clang -O1 with ASan/UBSan on Linux, including the samples and C runtime tests.
The goose_in_goose/ compiler is one multi-file bootstrap fixture: build three
native generations, require identical stage-2/stage-3 C, and run a self-check
of the stage-2 compiler, which stands for both, beside stage 3's build.
TinyCC also emits the same C when available.

The work runs on --jobs threads, each waiting on the processes it starts, and
the log comes out in the same order whatever the number of jobs: each piece of
work prints into a buffer of its own, shown once everything before it has
been. The log is in sections, each ending in a line counting its checks, with
everything but the ok lines printed in place: failures with what led to them,
and skips. -v prints the ok lines too; under GitHub Actions they are in a
collapsed group per section. The FAIL lines repeat at the end, with their
sections. A fixture's own runs happen one after another, since a program may
write files the next run of it would see. The bootstrap's chains at each level, its
JIT self-compiles and the samples' runner start first, being the longest.
One compiler run per fixture parses, checks the dump roundtrip (--roundtrip)
and typechecks; one per level writes the C and also runs the program through
TinyCC (-o with --jit). -j1 runs everything in order on one thread.

The checking runs go --batch files to one compiler process (goose
--multi-test), and the C of --batch fixtures builds into one executable that
runs any of their programs (CC.compile_programs), each run still a process of
its own; a batch that crashes or does not build leaves its files to runs of
their own, which report the failure as theirs. --batch 1 runs everything one
to a process.

  python test/run_tests.py [--exe path/to/goose] [--nocgen] [--no-jit] [-j N] [--batch N] [-v]
"""

import argparse
import ctypes
import json
import concurrent.futures
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import time
import traceback
from contextlib import contextmanager
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "scripts"))
import toolchain as tc


def native_modules(f, native):
    """The native modules a fixture uses: its category directory's, and any
    other it imports itself."""
    mods = [f.parent.name] if f.parent.name in native else []
    for m in tc.native_imports(f.read_text(encoding="utf-8")):
        if m not in mods:
            mods.append(m)
    return mods


def joined(text):
    """Output as it is compared: LF endings (run_capture already folded them)
    and no trailing blank line, which is how the blessed files are stored."""
    return text.rstrip("\n")


def first_line(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.readline()


def parse_xfail(line):
    """The (stage, detail) of a first line holding an xfail marker, or None."""
    line = line.rstrip()
    if line.startswith("// xfail:"):
        stage, _, detail = line[len("// xfail:"):].strip().partition(" ")
        return stage, detail
    return None


def xfail_marker(path):
    """A first-line marker records the one known incorrect outcome."""
    return parse_xfail(first_line(path))


class RunXfail(NamedTuple):
    """A known wrong outcome of a run: `kind` "stdout" for a program that ends
    normally after printing the line `known`, "abort" for one that aborts with
    the message `known`, at each of `levels`."""
    kind: str
    levels: frozenset
    known: str


def run_xfail(marker):
    """The RunXfail of a `stdout-O1,O2` or `abort-O1,O2` marker, or None for
    another one."""
    match = marker and re.fullmatch(r"(stdout|abort)-(O[012](?:,O[012])*)", marker[0])
    return RunXfail(match[1], frozenset(level[1] for level in match[2].split(",")),
                    marker[1]) if match else None


def debug_fixture(f, line):
    """Whether a fixture also runs with GS_DEBUG: codegen_exec.goose and
    those whose first line asks for it."""
    return f.stem == "codegen_exec" or "runtime-debug" in line


def fixture_levels(levels, line):
    """Selected optimizer regressions exercise O1 as well as the profile levels,
    and a known wrong outcome also runs at every level its marker names."""
    extra = {"1"} if "all-levels" in line else set()
    if known := run_xfail(parse_xfail(line)):
        extra |= known.levels
    return tuple(sorted(set(levels) | extra)) if extra else levels


def has_bce_annotations(f):
    return bool(re.search(r"//\s*(?:bce:(?:elide|keep)|requires:(?:met|open))\b",
                          f.read_text(encoding="utf-8")))


def front_args(line, bce):
    """The flags of a positive fixture's one parse, roundtrip and typecheck
    run, by its first line and whether it has bce annotations."""
    # The bce annotations describe -O1.
    return ["--roundtrip"] + (["--parse"] if "parse-only" in line else
                              ["--check"] + (["-O1", "--bce-test"] if bce else []))


def runtime_defines(source):
    """The -D a fixture's first line asks every compile of it for."""
    source = Path(source)
    if source.suffix != ".goose" or not source.is_file():
        return []
    return re.findall(r"^// runtime-define: (\w+=\w+)$", first_line(source))


# What `goose --multi-test` ends each file's part of stdout and of stderr
# with, on a line of its own, followed by the file's exit code and name.
MULTIMARK = "==== goose --multi-test: exit"


def split_multi(text, files):
    """A `goose --multi-test` stream cut at each file's mark: (exit code,
    what the file printed) for each file it has the mark of, in order, and
    what follows the last mark. The line break before a mark is the mark's
    own."""
    parts, pos = [], 0
    for f in files:
        m = re.compile(rf"\n{re.escape(MULTIMARK)} (-?\d+) {re.escape(str(f))}\n").search(text, pos)
        if not m:
            break
        parts.append((int(m[1]), text[pos:m.start()]))
        pos = m.end()
    return parts, text[pos:]


def error_markers(path):
    return re.findall(r"^// error: (.+)$", path.read_text(encoding="utf-8"), re.MULTILINE)


def warning_markers(path):
    return re.findall(r"^// warning: (.+)$", path.read_text(encoding="utf-8"), re.MULTILINE)


def unmatched_warnings(markers, warnings):
    """Pairs each marker with a warning line of its own whose message contains
    it, as many as can be paired, and returns the markers and the lines left
    over. `warnings` holds (line, message) pairs. A marker can be part of
    several messages, so taking the first line that fits could leave another
    marker without the only line it fits: this is a maximum bipartite
    matching (augmenting paths). A line repeating an earlier one is offered
    last, so that it is the one left over when a warning prints twice."""
    lines = [line for line, _ in warnings]
    order = sorted(range(len(lines)), key=lambda w: lines[w] in lines[:w])
    owner = [None] * len(lines)

    def place(m, tried):
        for w in order:
            if w not in tried and markers[m] in warnings[w][1]:
                tried.add(w)
                if owner[w] is None or place(owner[w], tried):
                    owner[w] = m
                    return True
        return False

    missing = [marker for m, marker in enumerate(markers) if not place(m, set())]
    extra = [line for w, line in enumerate(lines) if owner[w] is None]
    return missing, extra


def call_chain(depth, nest=0):
    """A program whose compile-time call path is `depth` calls long: distinct
    functions, each calling the next from inside `nest` blocks."""
    fns = []
    for i in range(depth):
        call = f"step{i + 1}(a[0], n - 1) + 1"
        for _ in range(nest):
            call = f"{{ {call} }}"
        fns.append(f"fn step{i}(x: i64, n: i64) -> i64 {{\n"
                   f"    if n == 0 {{ return 0; }}\n"
                   f"    let a: i64[1] = [x];\n"
                   f"    {call}\n"
                   f"}}\n")
    fns.append(f"fn step{depth}(x: i64, n: i64) -> i64 {{ n }}\n")
    fns.append("fn main() { print(step0(1, 3)); }\n")
    return "".join(fns)


def guard_runs(guards, links):
    """A program of `guards` guards in a row, in a function's body and in a
    loop's, and of a chain of `links` single-use functions, each calling the
    next behind four guards. It prints `guards - 1`, -1, 5 and 3."""
    lines = ["fn many(x: i64) -> i64 {"]
    lines += [f"    guard x != {i} else {{ return {i}; }}" for i in range(guards)]
    lines += ["    -1", "}",
              "fn skips(n: i64) -> i64 {", "    var hits = 0;", "    for x in n {"]
    lines += [f"        guard x != {i} else {{ continue; }}" for i in range(guards)]
    lines += ["        hits++;", "    }", "    hits", "}"]
    for i in range(links):
        lines += [f"fn link{i}(x: i64, n: i64) -> i64 {{",
                  "    guard n != 0 else { return 0; }",
                  "    guard x != -1 else { return -1; }",
                  "    guard x != -2 else { return -2; }",
                  "    guard x != -3 else { return -3; }",
                  "    let a: i64[1] = [x];",
                  f"    link{i + 1}(a[0], n - 1) + 1",
                  "}"]
    lines.append(f"fn link{links}(x: i64, n: i64) -> i64 {{ n }}")
    lines.append(f'fn main() {{ print(many({guards - 1}), " ", many(-1), " ", '
                 f'skips({guards + 5}), " ", link0(1, 3)); }}')
    return "\n".join(lines) + "\n"


class Out:
    """What one piece of the suite printed and how many failures it counted,
    held until the pieces before it have printed theirs. `value` is what the
    piece hands on to a later one."""

    def __init__(self):
        self.text = []
        self.failures = 0
        self.value = None


class Section:
    """One section of the log, printed as its slots finish: what they print
    but their ok lines, in place, and a closing line counting its checks.
    ok lines print too with `verbose`. Under GitHub Actions they go into
    collapsed groups, closed before anything else prints, so that no failure
    hides inside one. Without either, the title starts the line that the
    counts end, unless something else prints in between. Either way the
    title prints as the section starts, ahead of anything in it, and shows
    where the suite was should it stop there."""

    def __init__(self, title, verbose, github):
        self.title, self.verbose, self.github = title, verbose, github
        self.oks, self.xfails, self.fails, self.failures = 0, 0, [], 0
        # "title": the title is on a line not yet ended; "group": a GitHub
        # group is open; None: at the start of a line, outside a group.
        if github:
            sys.stdout.write(f"::group::{title}\n")
            self.state = "group"
        else:
            sys.stdout.write(f"== {title}" + ("\n" if verbose else ""))
            self.state = None if verbose else "title"
        sys.stdout.flush()

    def add(self, out):
        self.failures += out.failures
        for line in "".join(out.text).splitlines():
            if line.startswith("ok   "):
                if line.startswith("ok   XFAIL "):
                    self.xfails += 1
                else:
                    self.oks += 1
                if self.github:
                    if self.state != "group":
                        sys.stdout.write(f"::group::{self.title} (continued)\n")
                        self.state = "group"
                elif not self.verbose:
                    continue
            else:
                if line.startswith("FAIL "):
                    self.fails.append(line)
                sys.stdout.write({"group": "::endgroup::\n", "title": "\n"}.get(self.state, ""))
                self.state = None
            sys.stdout.write(line + "\n")
        sys.stdout.flush()

    def close(self):
        # A failure that printed no FAIL line still counts.
        fails = max(len(self.fails), self.failures)
        counts = f"{self.oks} ok" + (f", {self.xfails} XFAIL" if self.xfails else "")
        if fails:
            counts += f", {fails} FAIL"
        if self.state == "title":
            sys.stdout.write(f": {counts}\n")
        else:
            sys.stdout.write(("::endgroup::\n" if self.state == "group" else "") +
                             f"== {self.title}: {counts}\n")
        sys.stdout.flush()


class Fixture:
    """One positive fixture's results, an Out per section of the log it
    prints in, and the skips it adds to the summaries."""

    def __init__(self):
        self.front, self.bce, self.cgen, self.dump = Out(), Out(), Out(), Out()
        self.debug, self.jit, self.jitdebug = Out(), Out(), Out()
        self.nativeskips, self.jitskips = [], []
        # What fixture() found and generated, for the rest of the fixture.
        self.line, self.dumped = "", False
        # By build_options key, the compiler run that wrote the C and where.
        self.modules, self.jitlevels, self.gen, self.c = [], (), {}, {}
        # Whether the compiler builds its program (goose build) rather than
        # this runner: a .build sidecar beside it (C of its own), or a
        # packages/ fixture, whose packages may have C the runner cannot
        # see.
        self.sidecar = False


class Runner:
    """Runs the suite's work on a pool of threads, which mostly wait for the
    processes they start, and prints it in a fixed order: each piece of work
    prints into an Out of its own, and `sections` lists, in the order the log
    shows them, each section's title and its slots, the callables that hand
    the Outs over. A job may wait for a job submitted before it, which the
    pool has started by then, never for a later one. With one job everything
    runs as it is submitted, on this thread."""

    def __init__(self, exe, jobs, verbose=False):
        self.exe = exe
        self.failures = 0
        # Every FAIL line the log printed, with its section's title.
        self.failed = []
        self.verbose = verbose
        self.github = os.environ.get("GITHUB_ACTIONS") == "true"
        self.local = threading.local()
        self.pool = concurrent.futures.ThreadPoolExecutor(jobs) if jobs > 1 else None
        self.jobs = jobs
        # Files to a `goose --multi-test` run (goose_each); 0 chooses by the
        # number of files and jobs.
        self.batch = 0
        self.fronts = {}
        self.run_xfails = {}
        # Slots shown before any section print as they are.
        self.sections = [(None, [])]
        self.gpulock = None
        # What the C that `goose -o` writes links with, built once per
        # configuration by whichever job first asks for it.
        self.runtime = tc.GooseRuntime(exe, tc.REPO_ROOT / "build" / "gen" / "runtime")

    # --- output -----------------------------------------------------------

    def say(self, text):
        """A line of the current piece of work's output, or straight to stdout
        outside one."""
        out = getattr(self.local, "out", None)
        if out is None:
            sys.stdout.write(text + "\n")
        else:
            out.text.append(text + "\n")

    def ok(self, what):
        self.say(f"ok   {what}")

    def fail(self, what, detail=None):
        if detail:
            self.say(detail[:-1] if detail.endswith("\n") else detail)
        self.say(f"FAIL {what}")
        out = getattr(self.local, "out", None)
        if out is None:
            self.failures += 1
        else:
            out.failures += 1

    @contextmanager
    def into(self, out):
        """Prints what runs inside into `out`."""
        prev = getattr(self.local, "out", None)
        self.local.out = out
        try:
            yield out
        finally:
            self.local.out = prev

    def absorb(self, out):
        """Prints what another piece of work printed into `out`, and counts
        its failures, as part of the current one."""
        for line in out.text:
            self.say(line[:-1])
        cur = getattr(self.local, "out", None)
        if cur is None:
            self.failures += out.failures
        else:
            cur.failures += out.failures

    # --- scheduling -------------------------------------------------------

    def submit(self, fn, *args, alone=False):
        """A future of fn(*args), run on the pool, or with `alone` on a
        thread of its own."""
        if self.pool and alone:
            thread = concurrent.futures.ThreadPoolExecutor(1)
            future = thread.submit(fn, *args)
            thread.shutdown(wait=False)
            return future
        if self.pool:
            return self.pool.submit(fn, *args)
        future = concurrent.futures.Future()
        try:
            future.set_result(fn(*args))
        except BaseException as exc:
            future.set_exception(exc)
        return future

    def task(self, fn, *args, alone=False):
        """A future of the Out that fn(*args) prints into, with its result as
        the Out's value."""
        def run():
            out = Out()
            with self.into(out):
                out.value = fn(*args)
            return out
        return self.submit(run, alone=alone)

    def section(self, title):
        """Starts a section of the log: the slots shown from here on, up to
        the next section, print under `title`."""
        self.sections.append((title, []))

    def show(self, source):
        """Adds a slot: a future of an Out, or a callable returning one."""
        self.sections[-1][1].append(source.result if isinstance(source, concurrent.futures.Future)
                                    else source)

    def show_task(self, fn, *args):
        future = self.task(fn, *args)
        self.show(future)
        return future

    def show_later(self, fn, *args):
        """Adds a slot that runs fn(*args) on this thread when the log reaches
        it, once everything shown before it is done: for comparisons and
        summaries over the results of earlier pieces."""
        def run():
            out = Out()
            with self.into(out):
                fn(*args)
            return out
        self.show(run)

    def flush(self):
        """Prints the slots in order, each as soon as it and everything before
        it is done, a section at a time (Section), and adds up their
        failures."""
        for title, slots in self.sections:
            section = Section(title, self.verbose, self.github) if title else None
            for slot in slots:
                try:
                    out = slot()
                except Exception:
                    out = Out()
                    out.text.append(traceback.format_exc())
                    out.text.append("FAIL runner exception\n")
                    out.failures = 1
                if section:
                    section.add(out)
                else:
                    sys.stdout.write("".join(out.text))
                    sys.stdout.flush()
                self.failures += out.failures
            if section:
                section.close()
                self.failed += [(title, line) for line in section.fails]
        self.sections = [(None, [])]

    def finish(self):
        """Prints how the suite went, after the log: the FAIL lines again, by
        section, which under GitHub Actions are also annotations of the run.
        The exit code."""
        if not self.failures:
            print("all tests passed")
            return 0
        print(f"{self.failures} FAILURE(S)" + (":" if self.failed else ""))
        for title, line in self.failed:
            if self.github:
                print("::error::" + f"{title}: {line}".replace("%", "%25"))
            else:
                print(f"{title}: {line}")
        return 1

    # --- running the compiler and what it built ---------------------------

    def goose(self, *args, env=None):
        """The compiler under test, as (exit code, stdout, stderr). Both
        streams are captured rather than shown, so a failing step can print
        what happened without having to run the compiler a second time."""
        return self.screened(args[-1], tc.run_capture(self.goose_argv(args), env=env))

    def goose_argv(self, args):
        # Resource-bound regressions use the same runtime configuration
        # through generated C and TinyCC, at every optimization level.
        # --stats for the parsed ok and typechecked ok lines the checks read,
        # after the command where the arguments start with one.
        args = [str(a) for a in args]
        verb = args[:1] if args and not args[0].startswith("-") and len(args) > 1 else []
        return ([self.exe] + verb + ["--stats"] + ["-D" + d for d in runtime_defines(args[-1])] +
                args[len(verb):])

    def screened(self, what, result):
        """A compiler run's result, failing the current piece of work if the
        compiler's sanitizers reported anything."""
        if tc.sanitizer_failure(result[2]):
            self.fail(f"compiler sanitizer {what}", result[2])
        return result

    def goose_each(self, args, files):
        """What goose(*args, f) runs the compiler for, for each of `files`,
        as callables returning its (exit code, stdout, stderr) unscreened:
        the runs happen on the pool, up to `batch` files to one `goose
        --multi-test` (multi_test), and screened() is for whoever uses
        them. A file with runtime defines runs in a plain run of its own,
        as every file does with a `batch` of 1."""
        results = {}
        alone = [f for f in files if self.batch == 1 or runtime_defines(f)]
        together = [f for f in files if f not in alone]
        size = self.batch or max(1, min(32, len(together) // (2 * self.jobs)))
        for i in range(0, len(together), size):
            chunk = together[i:i + size]
            future = self.submit(self.multi_test, args, chunk)
            for f in chunk:
                results[f] = lambda f=f, future=future: future.result()[f]
        for f in alone:
            results[f] = self.submit(tc.run_capture, self.goose_argv([*args, f])).result
        return results

    def multi_test(self, args, files):
        """{f: what `goose *args f` gives} for each of `files`, from one
        `goose --multi-test *args *files` where it got through them: each
        file's part of both streams ends in a line of its own with what the
        file's run would have exited with (MULTIMARK). A run that ends
        before a file's mark, a crash or an abort, gets through the files
        before it; the rest run one to a process, which shows the failure
        as theirs. A batch that exits with an error after every mark, or
        prints anything after the last one (a leak report), gets through
        none."""
        argv = [self.exe, "--multi-test", "--stats"] + [str(a) for a in args] + [str(f) for f in files]
        code, out, err = tc.run_capture(argv)
        outs, outrest = split_multi(out, files)
        errs, errrest = split_multi(err, files)
        done = {}
        for f, (ocode, o), (ecode, e) in zip(files, outs, errs):
            if ocode != ecode:
                break
            done[f] = (ocode, o, e)
        if len(done) == len(files) and (code != 0 or outrest or errrest):
            done = {}
        for f in files:
            if f not in done:
                done[f] = tc.run_capture(self.goose_argv([*args, f]))
        return done

    def run_expected(self, argv, name, label):
        """Run a program and validate it. `argv` is the built executable, or
        the compiler running the program in JIT mode; in both cases stdout is
        the program's alone, since the compiler's own progress lines move to
        stderr when it runs a program."""
        return self.check_run(name, label, *tc.run_capture([str(a) for a in argv]))

    def check_run(self, name, label, code, out, err):
        """Validate termination and diagnostics before comparing stdout."""
        aborts = (HERE / "expected" / f"{name}.aborts").exists()
        if tc.sanitizer_failure(err):
            self.fail(f"sanitizer {label}", err)
            return None
        if (aborts and code == 0) or (not aborts and code != 0):
            self.fail(f"run {label} (exit {code})", err)
            return None
        if not self.check_stderr(name, label, err, required=aborts):
            return None
        return out

    def check_stderr(self, name, label, err, required=False):
        markers = self.stderr_markers(name)
        if required and markers is None:
            self.fail(f"missing expected-stderr {label}")
            return False
        if markers is not None and (not markers or any(marker not in err for marker in markers)):
            self.fail(f"expected-stderr {label}", err)
            return False
        return True

    def stderr_markers(self, name):
        """The lines of the fixture's .stderr file, or None where it has none."""
        stderr_file = HERE / "expected" / f"{name}.stderr"
        if not stderr_file.exists():
            return None
        return [line.strip() for line in tc.decode(stderr_file.read_bytes()).splitlines()
                if line.strip()]

    def check_stdout(self, name, label, out):
        expfile = HERE / "expected" / f"{name}.out"
        if not expfile.exists():
            self.fail(f"missing expected-output {label}")
            return False
        want = joined(tc.decode(expfile.read_bytes()))
        if joined(out) == want:
            return True
        self.fail(f"expected-output {label}", f"--- got:\n{out}\n--- want:\n{want}")
        return False

    def check_outputs(self, f, label, runs):
        """Report one outcome for this backend after checking its optimization levels."""
        if f in self.run_xfails:
            # The levels its marker names are not among them (known_run).
            for level in sorted(runs):
                self.check_stdout(f.stem, f"{label} -O{level} {f.name}", runs[level])
        elif len({joined(out) for out in runs.values()}) != 1:
            self.fail(f"{label}-output-differs-by-O {f.name}")
        elif self.check_stdout(f.stem, f"{label} {f.name}", runs["2"]):
            self.ok(f"{'cgen+run' if label == 'cgen' else label} {f.name}")

    def known_run(self, f, level, label, code, out, err):
        """Judge a run at a level that its fixture's marker names, and return
        whether it is one. The recorded outcome is an expected failure; the
        intended one fails the suite, and so does any other."""
        xfail = self.run_xfails.get(f)
        if not xfail or level not in xfail.levels:
            return False
        name, label = f.stem, f"{label} -O{level} {f.name}"
        aborts = (HERE / "expected" / f"{name}.aborts").exists()
        expfile = HERE / "expected" / f"{name}.out"
        want = joined(tc.decode(expfile.read_bytes())) if expfile.exists() else None
        markers = self.stderr_markers(name)
        printed, reported = joined(out) == want, all(m in err for m in markers or [])
        if xfail.kind == "stdout":
            known = code == 0 and out.removesuffix("\n") == xfail.known and (aborts or reported)
        else:
            # The source location after the message may have parentheses in its path.
            location = r"(?: \((?:[^()]|\([^()]*\))*:\d+\))?"
            known = aborts and code != 0 and printed and re.search(
                rf"^goose runtime error: {re.escape(xfail.known)}{location}$", err, re.M)
        if tc.sanitizer_failure(err):
            self.fail(f"sanitizer {label}", err)
        elif want is None:
            self.fail(f"missing expected-output {label}")
        elif not markers and (aborts or markers is not None):
            self.fail(f"missing expected-stderr {label}")
        elif printed and reported and (code != 0) == aborts:
            self.fail(f"XPASS {label}: remove the xfail marker")
        elif known:
            self.ok(f"XFAIL {label}")
        else:
            self.fail(f"unexpected failure {label} (exit {code})",
                      f"--- got:\n{out}{err}\n--- want:\n{want}")
        return True

    def known_invalid_c(self, f):
        """A fixture that typechecks, but whose C no C compiler here accepts,
        at -O0 and at -O2. A goose built with assertions or UBSan may stop at
        one of their checks in the C generator instead, which counts as the
        same failure; any other error or crash of goose does not."""
        code, out, err = self.goose("--roundtrip", "--check", f)
        if code != 0 or not re.search(r"^roundtrip ok:.*^typechecked ok:", out + err, re.M | re.S):
            self.fail(f"typecheck {f.name}", out + err)
            return
        if not self.check_warnings(f, out, err):
            return
        for level in ("0", "2"):
            label = f"invalid-c -O{level} {f.name}"
            cfile = self.gendir / f"{f.stem}-xfail-O{level}.c"
            cfile.unlink(missing_ok=True)
            code, out, err = tc.run_capture(self.goose_argv([f"-O{level}", "-o", cfile, f]))
            if code != 0 and any(re.search(r"\bcodegen\w*\.(?:h|cpp)\b", line) and
                                 re.search("Assertion|: runtime error: ", line)
                                 for line in err.splitlines()):
                self.ok(f"XFAIL {label}")
                continue
            if code != 0 or tc.sanitizer_failure(err) or not cfile.is_file():
                self.fail(f"unexpected failure {label} (exit {code})", out + err)
                continue
            accepts = {}
            if self.cc:
                accepts["cc"] = self.cc.compile_object(cfile, cfile.with_suffix(".o"),
                                                       opt=self.build_options(level)[0],
                                                       extra=self.extra)
            if self.jit and all(self.native[m] for m in native_modules(f, self.native)):
                code, out, err = self.goose(f"-O{level}", "--jit", f)
                if code == 0 or tc.JIT_UNSUPPORTED not in err:
                    rejected = code == 1 and re.search(f"^{tc.JIT_BAD_C}$", err, re.M)
                    accepts["jit"] = not rejected, out + err
            rejecting = [name for name, (ok, _) in accepts.items() if not ok]
            if not accepts:
                self.say(f"skip {label} (no C compiler found or --nocgen)")
            elif not rejecting:
                self.fail(f"XPASS {label}: remove the xfail marker")
            elif len(rejecting) < len(accepts):
                self.fail(f"only {rejecting[0]} rejects {label}", accepts[rejecting[0]][1])
            else:
                self.ok(f"XFAIL {label}")

    def known_compile_failure(self, f, stage, detail):
        """Check the failing compiler phase without scheduling dependent builds or runs."""
        for level in (("0", "2") if stage == "codegen" else (None,)):
            args = ["--check"] if level is None else [
                f"-O{level}", "-o", self.gendir / f"{f.stem}-xfail-O{level}.c"]
            code, out, err = self.goose("--roundtrip", *args, f)
            log = out + err
            label = f"{stage} {f.name}" if level is None else f"{stage} -O{level} {f.name}"
            diagnostic = "error" if stage == "typecheck" else "codegen"
            headers = re.findall(r"^(\S.*?):\d+(?::\d+)?: (error|codegen): (.+)$", err, re.M)
            if code == 0:
                self.fail(f"XPASS {label}: remove the xfail marker")
            elif (code != 1 or not re.search(r"^roundtrip ok:", log, re.M) or
                  (stage == "codegen" and not re.search(r"^typechecked ok:", log, re.M)) or
                  len(headers) != 1 or Path(headers[0][0]) != f or
                  headers[0][1] != diagnostic or not headers[0][2].startswith(detail)):
                self.fail(f"unexpected failure {label}", log)
            elif self.check_warnings(f, out, err):
                self.ok(f"XFAIL {label}")

    def typecheck_error(self, f, result):
        code, out, err = self.screened(f, result)
        marker = xfail_marker(f)
        if not re.search(r"^parsed ok:", out + err, re.M):
            self.fail(f"tc-error-parses {f.name}", out + err)
        elif marker is not None and (marker != ("accepts-invalid", "") or not error_markers(f)):
            self.fail(f"invalid xfail marker or missing // error: in {f.name}")
        elif marker and code == 0 and re.search(r"^typechecked ok:", out + err, re.M):
            if self.check_warnings(f, out, err):
                self.ok(f"XFAIL typecheck {f.name}")
        elif self.check_error(f, "expected-tc-error", code, out, err):
            if marker:
                self.fail(f"XPASS typecheck {f.name}: remove the xfail marker")
            else:
                self.ok(f"tc-error {f.name}")

    def check_error(self, path, label, code, out, err):
        # CompileError exits with 1. Signals, access violations and assertion
        # failures are compiler bugs, even if they printed a matching message.
        if code != 1 or tc.sanitizer_failure(err):
            self.fail(f"{label} {path.name} (exit {code})", out + err)
            return False
        markers = error_markers(path)
        # Match diagnostic headers and structural lines -- expansion
        # contexts, the instantiation chain's frames less where they were
        # instantiated from, an overload candidate's reason -- not echoed
        # source (which may itself name the expected message). The
        # missing-main error has no source location.
        diagnostics = []
        for line in err.splitlines():
            match = (re.match(r"^\S.*:\d+(?::\d+)?: error: (.*)$", line) or
                     re.match(r"^  (in (?:fn|thread_fn) .*) instantiated from .*:\d+$", line) or
                     re.match(r"^  candidate \S+ at .*?:\d+: (.*)$", line))
            if match:
                diagnostics.append(match[1])
            elif line.startswith("  in const for "):
                diagnostics.append(line.strip())
            elif line == "program needs exactly one global fn main()":
                diagnostics.append(line)
        diagnostics = "\n".join(diagnostics)
        missing = [m for m in markers if m not in diagnostics]
        if not markers or missing:
            self.fail(f"expected-diagnostic {path.name}",
                      f"missing: {missing or ['// error: marker']}\n{err}")
            return False
        # Checking stops at the error, so which warnings print before it
        # depends on how far it got: a rejection test answers for them only
        # if it declares them.
        return not warning_markers(path) or self.check_warnings(path, out, err)

    def check_warnings(self, path, out, err):
        """The warnings a check printed are the ones the fixture's `// warning:`
        lines declare: one warning line per marker, the marker part of its
        message, in any order. A fixture without markers prints none."""
        # A diagnostic's echoed source is indented, and a warning at no known
        # place is located at "?".
        warnings = [(match[0], match[1]) for match in
                    (re.match(r"\S.*?: warning: (.*)$", line)
                     for line in out.splitlines() + err.splitlines()) if match]
        missing, extra = unmatched_warnings(warning_markers(path), warnings)
        if missing or extra:
            self.fail(f"expected-warnings {path.name}",
                      "".join(f"no warning for marker: {m}\n" for m in missing) +
                      "".join(f"no marker for warning: {w}\n" for w in extra) + out + err)
            return False
        return True

    # --- one positive fixture ---------------------------------------------

    def fixture(self, f):
        """What the suite does with one positive fixture up to its C: the
        front end's checks, then the C at each level, and the program's
        runs through TinyCC, and the C of its dump and debug programs. The
        rest (fixture_runs) follows in a job of its own once the C is
        built, so that the fixture's runs, which may share files the
        program writes, still happen one after another."""
        res = Fixture()
        res.line = line = first_line(f)
        res.sidecar = f.with_suffix(".build").exists() or f.parent.name == "packages"
        bce = has_bce_annotations(f)
        with self.into(res.front):
            res.dumped = self.front(f, line, bce, res)
        if "parse-only" in line:
            if bce:
                with self.into(res.bce):
                    code, out, err = self.goose("-O1", "--check", "--bce-test", f)
                    if code != 0:
                        self.fail(f"bce-test {f.name}", out + err)
                    else:
                        self.ok(f"bce-test {f.name}")
            return res
        self.generate(f, line, res)
        if self.cc and res.dumped:
            with self.into(res.dump):
                res.c["dump"] = self.gendir / f"{f.stem}-dump.c"
                res.gen["dump"] = self.goose("-O2", "-o", res.c["dump"], self.dumpdir / f.name)
        if self.cc and debug_fixture(f, line):
            with self.into(res.debug):
                res.c["debug"] = self.gendir / f"{f.stem}-debug.c"
                res.gen["debug"] = self.goose("-O2", "-o", res.c["debug"], f)
        return res

    def fixture_runs(self, f, generated, builds):
        """The rest of what the suite does with a positive fixture, after
        fixture() (`generated`, its future): build and run its C, and its
        dump and debug programs. `builds` has, by build_options key, a
        future of what build_programs built for a batch of fixtures."""
        res = generated.result()
        line = res.line
        if "parse-only" in line:
            return res
        built = {key: b.result().get(f) for key, b in builds.items()}
        self.programs(f, res, built)
        if self.cc and res.dumped:
            with self.into(res.dump):
                self.dump_program(f, res, built.get("dump"))
        debug = debug_fixture(f, line)
        if self.cc and debug:
            with self.into(res.debug):
                self.debug_program(f, res, built.get("debug"))
        if self.jit and debug and "no-jit" not in line and f.name not in res.jitskips:
            with self.into(res.jitdebug):
                out = self.check_run(f.stem, f"jit-debug {f.name}",
                                     *self.goose("-O2", "--jit", "-DGS_DEBUG=1", f))
                if out is not None and self.check_stdout(f.stem, f"jit-debug {f.name}", out):
                    self.ok(f"jit-debug {f.name}")
        return res

    def front(self, f, line, bce, res):
        """Parses, checks the dump/reparse/dump roundtrip, and typechecks with
        the fixture's warnings, in one compiler run that says how far it got.
        Returns whether the dump was written for a `dump-runtime` run."""
        parseonly = "parse-only" in line
        if "dump-runtime" in line:
            dumpfile = self.dumpdir / f.name
            dumpfile.unlink(missing_ok=True)
            code, out, err = self.goose("--dump-file", dumpfile, *front_args(line, bce), f)
        else:
            dumpfile = None
            code, out, err = self.screened(f, self.fronts[f]())
        text = out + err
        if not re.search(r"^parsed ok:", text, re.M):
            self.fail(f"parse {f.name}", text)
            return False
        if not re.search(r"^roundtrip ok:", text, re.M):
            what = "reparse-of-dump" if "the dump does not parse again" in err else "roundtrip"
            self.fail(f"{what} {f.name}", text)
            return False
        self.ok(f"parse+roundtrip {f.name}")
        if parseonly:
            return bool(dumpfile)
        # A failed annotation is reported after a successful typecheck.
        bcefailed = bce and re.search(r"^bce-test: \d+ annotation failure", err, re.M)
        if not re.search(r"^typechecked ok:", text, re.M) or (code != 0 and not bcefailed):
            self.fail(f"typecheck {f.name}", text)
        elif self.check_warnings(f, out, err):
            self.ok(f"typecheck {f.name}")
        if bce:
            with self.into(res.bce):
                if code != 0:
                    self.fail(f"bce-test {f.name}", text)
                else:
                    self.ok(f"bce-test {f.name}")
        return bool(dumpfile)

    def generate(self, f, line, res):
        """Generates C at each level, and runs the program through TinyCC.
        Where both happen, one compiler run writes the C and runs the
        program in-process: --jit with -o."""
        name = f.stem
        res.modules = modules = native_modules(f, self.native)
        levels = fixture_levels(self.levels, line) if self.cc else ()
        # A native module's fixture runs in-process only where the package
        # is compiled in; the compiler would otherwise build the package.
        available = all(self.native[m] for m in modules)
        res.jitlevels = jitlevels = fixture_levels(("0", "2"), line) if self.jit and available and \
            "no-jit" not in line else ()
        gen, cfiles = res.gen, res.c
        with self.into(res.cgen):
            for ol in sorted(set(levels) | set(jitlevels)):
                args = [f"-O{ol}"]
                if ol in levels:
                    cfiles[ol] = self.gendir / f"{name}-O{ol}.c"
                    cfiles[ol].unlink(missing_ok=True)
                    args += ["-o", cfiles[ol]]
                if ol in jitlevels:
                    args.append("--jit")
                with self.gpu(modules):
                    gen[ol] = self.goose(*args, f)

    def build_options(self, key):
        """How a fixture's C is built: at a level ("0", "2"), its dump's
        ("dump") or its GS_DEBUG build ("debug"). (opt, defines)."""
        if key in ("dump", "debug"):
            return 2 if self.profile == "baseline" else 1, ["GS_DEBUG=1"] if key == "debug" else []
        return int(key) if self.profile == "baseline" else 1, []

    def builds_together(self, res, key):
        """Whether the C a fixture() result wrote for `key` is there to build
        with others': not where it links a native layer, or was not written
        (where a JIT run of it followed, the run has the exit code)."""
        cfile = res.c.get(key)
        if cfile is None or res.modules or res.sidecar:
            return False
        return cfile.is_file() if key in res.jitlevels else res.gen[key][0] == 0

    def build_programs(self, key, generated):
        """Builds the programs that the fixture() futures in `generated`
        (fixture: future) wrote the C of for `key` (build_options) into one
        executable (CC.compile_programs), where there are two or more and
        they build; {fixture: the argv that runs its program} for those."""
        fixtures = [f for f, future in generated.items()
                    if self.builds_together(future.result(), key)]
        if len(fixtures) < 2:
            return {}
        exe = self.gendir / "programs" / f"{fixtures[0].stem}-{key}{tc.EXE_SUFFIX}"
        exe.parent.mkdir(parents=True, exist_ok=True)
        opt, defines = self.build_options(key)
        ok, _ = self.cc.compile_programs([generated[f].result().c[key] for f in fixtures], exe,
                                         opt=opt, defines=defines, extra=self.extra,
                                         strict_decls=True, runtime=self.runtime,
                                         log=exe.with_suffix(".cc.log"))
        return {f: [exe, str(k)] for k, f in enumerate(fixtures)} if ok else {}

    def programs(self, f, res, built):
        """Builds and runs the C generate() wrote at each level, where
        `built` has no argv for it from build_programs, on its own, and
        judges the program's TinyCC runs."""
        name = f.stem
        modules = res.modules
        levels = fixture_levels(self.levels, first_line(f)) if self.cc else ()
        jitlevels, gen, cfiles = res.jitlevels, res.gen, res.c
        if levels:
            with self.into(res.cgen):
                runs, bad = {}, False
                for ol in levels:
                    cfile = cfiles[ol]
                    efile = self.gendir / f"{name}-O{ol}{tc.EXE_SUFFIX}"
                    code, out, err = gen[ol]
                    # A run that went on to run the program has its exit code;
                    # the C is there if the compile got that far.
                    if code != 0 if ol not in jitlevels else not cfile.is_file():
                        self.fail(f"cgen -O{ol} {f.name}", out + err)
                        bad = True
                        continue
                    # A program using a native module still generates C without
                    # the layer; there is just nothing to link it with.
                    if any(not self.native[m] for m in modules):
                        res.nativeskips.append(f.name)
                        bad = True
                        continue
                    argv = built.get(ol)
                    if not argv and (res.sidecar or modules):
                        # A program with C of its own, or using a native
                        # module, is built by the compiler, which builds or
                        # finds that C too (native.h, builtin.h).
                        argv = [efile]
                        code, out, err = tc.run_capture([self.exe, "build", f"-O{ol}", "-o", efile, f])
                        if code != 0:
                            if tc.NO_TOOLCHAIN in err or tc.NO_CMAKE in err:
                                res.nativeskips.append(f.name)
                            else:
                                self.fail(f"goose build -O{ol} {f.name}", out + err)
                            bad = True
                            continue
                    elif not argv:
                        # A program that did not build in a batch shows here
                        # why, built on its own.
                        argv = [efile]
                        opt, _ = self.build_options(ol)
                        ok, log = self.cc.compile(cfile, efile, opt=opt,
                                                  extra=self.extra, strict_decls=True,
                                                  runtime=self.runtime,
                                                  log=self.gendir / f"{name}-O{ol}.cc.log")
                        if not ok:
                            self.fail(f"cc -O{ol} {f.name}", "\n".join(log.splitlines()[:8]))
                            bad = True
                            continue
                    with self.gpu(modules):
                        code, out, err = tc.run_capture(argv)
                    if "gfx" in modules and tc.GFX_NO_DEVICE in err:
                        res.nativeskips.append(f.name)
                        bad = True
                        break
                    if self.known_run(f, ol, "cgen", code, out, err):
                        continue
                    out = self.check_run(name, f"-O{ol} {f.name}", code, out, err)
                    if out is None:
                        bad = True
                        continue
                    # A par for program prints the same bytes whatever runs
                    # its iterations (§11.3): once more on one thread.
                    if "par-test" in first_line(f):
                        with self.gpu(modules):
                            code1, out1, err1 = tc.run_capture(
                                argv, env=dict(os.environ, GOOSE_THREADS="1"))
                        seq = self.check_run(name, f"-O{ol} GOOSE_THREADS=1 {f.name}", code1,
                                             out1, err1)
                        if seq is None:
                            bad = True
                            continue
                        if seq != out:
                            self.fail(f"par-test-differs -O{ol} {f.name}",
                                      f"pool:\n{out}\nGOOSE_THREADS=1:\n{seq}")
                            bad = True
                            continue
                    runs[ol] = out
                if not bad:
                    self.check_outputs(f, "cgen", runs)

        if not self.jit:
            return
        if any(not self.native[m] for m in modules):
            if f.name not in res.nativeskips:
                res.nativeskips.append(f.name)
            return
        if not jitlevels:
            res.jitskips.append(f.name)
            return
        with self.into(res.jit):
            runs, bad = {}, False
            for ol in jitlevels:
                code, out, err = gen[ol]
                # A refusal is the backend saying the program needs something
                # it does not have yet, which is a gap to report, not a failure
                # of this test.
                if code != 0 and tc.JIT_UNSUPPORTED in err:
                    res.jitskips.append(f.name)
                    return
                if any(tc.native_unavailable(m, err) for m in modules) or \
                        (code != 0 and (tc.NO_TOOLCHAIN in err or tc.NO_CMAKE in err)):
                    res.nativeskips.append(f.name)
                    return
                if self.known_run(f, ol, "jit", code, out, err):
                    continue
                out = self.check_run(name, f"jit -O{ol} {f.name}", code, out, err)
                if out is None:
                    bad = True
                    continue
                runs[ol] = out
            if bad:
                return
            self.check_outputs(f, "jit", runs)

    def dump_program(self, f, res, argv):
        """A stable dump can still change grouping and therefore semantics:
        the dumped program runs against the original expectations. Its C is
        from fixture(); `argv` runs it where build_programs built it."""
        dumpfile = self.dumpdir / f.name
        code, out, err = res.gen["dump"]
        if code != 0:
            self.fail(f"cgen-dump {dumpfile.name}", out + err)
            return
        if not argv:
            argv = [self.gendir / f"{f.stem}-dump{tc.EXE_SUFFIX}"]
            opt, defines = self.build_options("dump")
            ok, log = self.cc.compile(res.c["dump"], argv[0], opt=opt, defines=defines,
                                      extra=self.extra, strict_decls=True, runtime=self.runtime,
                                      log=self.gendir / f"{f.stem}-dump.cc.log")
            if not ok:
                self.fail(f"cc-dump {dumpfile.name}", log)
                return
        out = self.run_expected(argv, f.stem, f"dump {dumpfile.name}")
        if out is not None and self.check_stdout(f.stem, f"dump {dumpfile.name}", out):
            self.ok(f"dump+run {dumpfile.name}")

    def debug_program(self, f, res, argv):
        """GS_DEBUG changes language overflow/cast checks, independently of
        native optimization: its helpers under O2. The C is from fixture();
        `argv` runs it where build_programs built it."""
        name = f.stem
        code, out, err = res.gen["debug"]
        if code != 0:
            self.fail(f"cgen-debug {f.name}", out + err)
            return
        if not argv:
            argv = [self.gendir / f"{name}-debug{tc.EXE_SUFFIX}"]
            opt, defines = self.build_options("debug")
            ok, log = self.cc.compile(res.c["debug"], argv[0], opt=opt, defines=defines,
                                      extra=self.extra, strict_decls=True, runtime=self.runtime,
                                      log=self.gendir / f"{name}-debug.cc.log")
            if not ok:
                self.fail(f"cgen-debug-cc {f.name}", "\n".join(log.splitlines()[:8]))
                return
        out = self.run_expected(argv, name, f"debug {f.name}")
        if out is not None and self.check_stdout(name, f"debug {f.name}", out):
            self.ok(f"cgen-debug {f.name}")

    @contextmanager
    def gpu(self, modules):
        """Holds the GPU for a program using gfx, where --gpu-jobs limits how
        many of those run at once."""
        if "gfx" not in modules or self.gpulock is None:
            yield
            return
        with self.gpulock:
            yield

    def check_optimizer(self, level, specs):
        # Observe the transformed bodies, rather than accepting a successful
        # --specs command or pinning unstable specialization IDs/pass counts.
        bodies = {}
        for spec in specs.split("// spec ")[1:]:
            match = re.search(r"^fn ((?:tre|gb)_\w+)\([^\n]*\) \{\n", spec, re.MULTILINE)
            if match:
                bodies[match[1]] = spec[match.end():]
        optimized = level != "-O0"
        shapes = {
            "tre_add": (optimized, not optimized),
            "tre_condition": (optimized, not optimized),
            "tre_rev": (optimized, not optimized),
            "tre_plain": (optimized, not optimized),
            "tre_mixed": (optimized, True),
            "tre_mod": (False, True),
            "tre_flt": (False, True),
            "tre_from": (False, True),
            "tre_inloop": (False, True),
            "tre_walk": (optimized, not optimized),
            "tre_local": (False, True),
            "tre_and": (optimized, not optimized),
        }
        valid = True
        for name, want in shapes.items():
            body = bodies.get(name)
            got = None if body is None else (
                bool(re.search(r"\bloop \{", body)),
                bool(re.search(rf"\b{name}\(", body)),
            )
            if got != want:
                self.fail(f"tail-recursion {level} {name}",
                          f"(loop, self call): got {got}, want {want}")
                valid = False
        # A u64 above i64.max that the optimizer makes -- a fold, a tail loop's
        # accumulator start -- dumps as that value, not as its bits signed.
        want = ["18446744073709539270"] + (["var acc = 18446744073709551615;"] if optimized else [])
        missing = [w for w in want if w not in specs]
        if missing or "-12346" in specs:
            self.fail(f"u64 constants {level}", f"missing {missing} or a signed -12346")
            valid = False
        # Guarded base-case inlining: a copy of the body's first statement
        # per self-call site the rewrite took.
        copies = {
            "gb_callback": 3 if optimized else 1,
            "gb_build": 3 if optimized else 1,
            "gb_walk": 2 if optimized else 1,
            "gb_count": 3 if optimized else 1,
            "gb_arena": 3 if optimized else 1,
            "gb_method": 3 if optimized else 1,
            "gb_global": 1,
            "gb_field": 1,
            "gb_arith": 1,
            "gb_var": 1,
        }
        for name, want in copies.items():
            body = bodies.get(name)
            got = None if body is None else body.count("gb_visits += 1;")
            if got != want:
                self.fail(f"guarded base case {level} {name}",
                          f"copies of the body's start: got {got}, want {want}")
                valid = False
        # Min/max chains: ra_edit's alone is regrouped, its operands bound in
        # the order written and the carried operand2 combined last.
        bound = re.findall(r"\blet (operand\d+) = ", specs)
        combined = re.findall(r"\blet [ab] = (operand\d+);", specs)
        want = (["operand1", "operand2", "operand3"], ["operand1", "operand3", "operand2"]) \
            if optimized else ([], [])
        if (bound, combined) != want:
            self.fail(f"min/max chains {level}",
                      f"(bound, combined): got {(bound, combined)}, want {want}")
            valid = False
        # Inlining heuristics: which bodies are left out of line.
        live = set(re.findall(r"^(?:inline )?fn (i[hl]_\w+)\(", specs, re.MULTILINE))
        left = {
            "ih_rare": True,
            "ih_early": True,
            "ih_check": not optimized,
            "ih_wrap": not optimized,
            "ih_twin": True,
            "ih_key": not optimized,
            "ih_slow": True,
            "ih_front": True,
            "ih_work": not optimized,
            # inline fn: inlined however big, and whatever function value
            # it takes; its twin without the keyword stays; one returning
            # two values stays a call in Goose.
            "il_big": not optimized,
            "il_simd": not optimized,
            "il_plain": True,
            "il_pair": True,
            "il_apply": not optimized,
        }
        for name, want in left.items():
            if (name in live) != want:
                self.fail(f"inlining heuristics {level} {name}",
                          f"left out of line: got {name in live}, want {want}")
                valid = False
        return valid

    def check_abandoned_accumulator(self, level, specs):
        bodies = {}
        for spec in specs.split("// spec ")[1:]:
            match = re.search(r"^fn (\w+)\([^\n]*\) \{\n", spec, re.MULTILINE)
            if match:
                bodies[match[1]] = spec[match.end():]
        optimized = level != "-O0"
        shapes = {
            "leave_arg": (False, True),
            "leave_block": (optimized, True),
            "leave_mixed": (optimized, True),
            "leave_sequence": (optimized, True),
            "safe_block": (optimized, not optimized),
            "safe_plain_block": (optimized, not optimized),
        }
        valid = True
        for name, want in shapes.items():
            body = bodies.get(name)
            got = None if body is None else (
                bool(re.search(r"\bloop \{", body)),
                bool(re.search(rf"\b{name}\(", body)),
            )
            if got != want:
                self.fail(f"abandoned-accumulator {level} {name}",
                          f"(loop, self call): got {got}, want {want}")
                valid = False
        return valid

    def check_loop_shapes(self, text):
        # The loops codegen restates mark themselves in the C with a comment
        # naming the shape (optimize_loops.h, BCE's lenbound). Every shape_
        # function of the fixture must have the one it is named for, and no
        # keep_ function any.
        bodies = {}
        texts = {}
        for m in re.finditer(r"^static [^\n;]*?\b((?:shape|keep)_\w+?)_g\d*\([^\n]*\) \{\n(.*?)^\}\n",
                             text, re.MULTILINE | re.DOTALL):
            bodies[m[1]] = re.findall(r"/\* loop shape: ([^*]*?) \*/", m[2])
            texts[m[1]] = m[2]
        strip = "strip-mined by"
        sums = "sum terms in blocks of 8"
        bound = "trip count bounded by"
        down = "countdown counted up"
        shapes = {
            "shape_strip_lanes": f"{strip} 8", "shape_strip_count": f"{strip} 4",
            "shape_strip_range": f"{strip} 3", "shape_strip_u8": f"{strip} 16",
            "shape_strip_return": f"{strip} 4", "shape_strip_structs": f"{strip} 2",
            "shape_strip_fixed": f"{strip} 4", "shape_strip_div": f"{strip} 4",
            "shape_sum_dot": sums, "shape_sum_count": sums, "shape_sum_f32": sums,
            "shape_sum_range": sums, "shape_sum_spec": sums, "keep_sum_reads": None,
            "shape_sum_whole": sums, "shape_sum_ragged": sums, "shape_sum_fixed": sums,
            "shape_bound_count": f"{bound} 8", "shape_bound_any": f"{bound} 8",
            "shape_bound_all": f"{bound} 8", "shape_bound_for": f"{bound} 6",
            "shape_bound_grow": f"{bound} 8",
            "shape_down": down, "shape_down_u8": down, "shape_down_i8": down,
            "shape_down_u64": down, "shape_down_jumps": down, "keep_down_twice": None,
        }
        valid = True
        for name, want in shapes.items():
            got = bodies.get(name)
            if got is None:
                self.fail(f"loop shapes {name}", "no C function of its own (inlined?)")
                valid = False
            elif (want not in got) if want else got:
                self.fail(f"loop shapes {name}", f"got {got}, want {want or 'none'}")
                valid = False
        # Both copies of a body run in blocks divide by the magic number of a
        # divisor the loop cannot change (HoistDivisors), never by the divisor.
        body = texts.get("shape_strip_div", "")
        if "gs_divu32_q(" not in body or re.search(r"\bgs_(?:div|mod)_u32\(", body):
            self.fail("loop shapes shape_strip_div", "a division not by the divisor's magic number")
            valid = False
        # From 0 to a constant multiple of the block size, the blocks run every
        # iteration and there is no loop for the rest (CodeGen::GenBlocked,
        # #210); any other count, constant or not, keeps it.
        tails = {
            "shape_sum_whole": False, "shape_sum_fixed": False, "shape_sum_ragged": True,
            "shape_sum_count": True, "shape_sum_dot": True, "shape_strip_fixed": True,
        }
        for name, want in tails.items():
            got = bool(re.search(r"^\s*for \(; ", texts.get(name, ""), re.MULTILINE))
            if got != want:
                self.fail(f"loop shapes {name}",
                          f"loop for the rest: got {got}, want {want}")
                valid = False
        # A && or || condition is a chain of branches (CodeGen::GenBranch):
        # neither the 0/1 flag the right operand sets inside an `if`, which
        # a value keeps, nor the two flags combined with & or | of a loop that
        # can be straight-line code (§6.11), nor an inlined bool call's result
        # held for the branch (or the call left a call).
        def forms(body):
            got = set()
            if re.search(r"uint8_t (t\d+) = \(uint8_t\)\([^\n]* != 0\);\n\s*if \(!?\1\) \{", body):
                got.add("flag")
            if re.search(r"\(uint8_t\)\(t\d+ [&|] \(uint8_t\)\(", body):
                got.add("speculative")
            if (re.search(r"^\s*uint8_t (t\d+);\n(?:.*\n)*?\s*if \(!?\(?\1\)?\) ", body, re.M)
                    or re.search(r"\bclean_g\d*\(", body)):
                got.add("call")
            return got
        chains = {
            "shape_chain_while": set(), "shape_chain_skip": set(), "shape_chain_if": set(),
            "shape_chain_guard": set(), "shape_chain_order": set(), "shape_chain_call": set(),
            "keep_chain_value": {"flag"}, "keep_chain_spec": {"speculative"},
            "shape_sum_spec": {"speculative"},
        }
        for name, want in chains.items():
            if name not in texts:
                self.fail(f"loop shapes {name}", "no C function of its own (inlined?)")
                valid = False
            elif forms(texts[name]) != want:
                self.fail(f"loop shapes {name}",
                          f"got {sorted(forms(texts[name])) or 'branches'}, want {sorted(want) or 'branches'}")
                valid = False
        return valid

    # --- the Goose-written compiler ---------------------------------------

    def goose_in_goose(self, cc, profile, extra, jit):
        """Exercise the compiler as a large program, then execute its output.

        Stage 1 comes from the compiler under test; each subsequent stage is
        emitted by the preceding executable from the same Goose sources.
        All native stages use the selected toolchain/profile, including the
        sanitizer flags. These modules are not standalone output fixtures.

        The chain of stages at each level, and the JIT self-compile at each,
        are jobs of their own, started here; what this returns adds their
        slots, and those of the comparisons between them, to the log."""
        source = HERE / "goose_in_goose" / "main.goose"
        directory = tc.REPO_ROOT / "build" / "gen" / profile / "goose_in_goose"

        # Generated compilers need the same stack budget as the host. Only
        # the child's soft limit is raised, by the shell that starts it: the
        # suite process keeps its own, and a preexec_fn is not safe with the
        # suite's threads.
        stack_prefix = []
        if sys.platform.startswith("linux"):
            import resource
            soft, hard = resource.getrlimit(resource.RLIMIT_STACK)
            target = 64 * 1024 * 1024
            if hard != resource.RLIM_INFINITY:
                target = min(target, hard)
            if soft != resource.RLIM_INFINITY and soft < target:
                stack_prefix = ["sh", "-c", f'ulimit -S -s {target // 1024} && exec "$@"', "sh"]

        def run(argv, label, log):
            try:
                # The -O0 chain is the suite's critical path; on Windows its
                # compilers run ahead of the work around them.
                result = subprocess.run(stack_prefix + [str(a) for a in argv], cwd=tc.REPO_ROOT,
                                        capture_output=True, timeout=180,
                                        creationflags=getattr(subprocess,
                                                              "ABOVE_NORMAL_PRIORITY_CLASS", 0))
                code, out, err = result.returncode, tc.decode(result.stdout), tc.decode(result.stderr)
            except subprocess.TimeoutExpired as exc:
                code, out, err = -1, tc.decode(exc.stdout or b""), tc.decode(exc.stderr or b"") + "\n180s timeout"
            except OSError as exc:
                code, out, err = -1, "", str(exc)
            tc.write_text(log, f"exit {code}\n{out}{err}")
            if code != 0 or tc.sanitizer_failure(err):
                self.fail(f"{label} (exit {code}; log: {log})", out + err)
                return None
            self.ok(label)
            return out

        stack_flags = []
        if cc:
            if cc.style == "msvc":
                stack_flags = ["/F67108864"]
            elif tc.IS_WINDOWS:
                # A gcc-style Clang driver can still use the MSVC linker.
                _, target, _ = tc.run_capture([cc.cc, "-dumpmachine"])
                stack_flags = ["-Wl,/STACK:67108864"] if "msvc" in target else ["-Wl,--stack,67108864"]
            elif tc.IS_MACOS:
                stack_flags = ["-Wl,-stack_size,0x4000000"]

        def self_check(compiler, label, log):
            """The built compiler checks its own sources, without pinning
            internal counts."""
            out = run([compiler, "--check", source], f"self-check {label} stage 2", log)
            if out is not None and not re.fullmatch(r"checked \d+ specializations, \d+ types", out.strip()):
                self.fail(f"self-check output {label}", out)
            # Exercise the bootstrap compiler's own index checks, including
            # global initialization, which runs outside any function.
            owner = "var a: i64[>..] = [1];\n"
            index = "type Id = u32 in a;\nlet id = 0 as Id;\n"
            main = "fn main() { print(a[id]); }\n"
            for case, program, error in [
                ("index", owner + index + main, ""),
                ("early", index + owner + main, "uninitialized global"),
                ("shrink", owner + index + "let x = a.pop();\n" + main, "cannot shrink a grow-only array"),
                ("default", owner + index + "struct S { id: Id }\nfn main() { let s = default<S>(); }\n",
                 "cannot zero-fill an index type"),
            ]:
                probe = log.parent / f"{case}.goose"
                tc.write_text(probe, program)
                code, out, err = tc.run_capture([*stack_prefix, compiler, "--check", probe], timeout=30)
                if code != int(bool(error)) or error not in err or tc.sanitizer_failure(err):
                    self.fail(f"index {case} {label} stage 2", out + err)
                else:
                    self.ok(f"index {case} {label} stage 2")

        def chain(ol):
            """The native stages at one level; the stage-2 C, when they all
            built."""
            label = f"goose_in_goose -O{ol}"
            work = directory / f"O{ol}"
            work.mkdir(parents=True, exist_ok=True)
            if not cc:
                run([self.exe, f"-O{ol}", "--check", source], f"typecheck {label}", work / "host.check.log")
                return None
            checks = []
            try:
                return stages(ol, label, work, checks)
            finally:
                for check in checks:
                    self.absorb(check.result())

        def stages(ol, label, work, checks):
            compiler = self.exe
            cfiles = []
            for stage in range(1, 4):
                cfile = work / f"stage{stage}.c"
                executable = work / f"stage{stage}{tc.EXE_SUFFIX}"
                cfile.unlink(missing_ok=True)
                executable.unlink(missing_ok=True)
                flags = [f"-O{ol}"] if stage == 1 else []
                what = f"{label} stage {stage}"
                if run([compiler, *flags, "-o", cfile, source], f"emit {what}",
                       work / f"stage{stage}.emit.log") is None:
                    return None
                if not cfile.is_file() or not cfile.stat().st_size:
                    self.fail(f"missing or empty C output {what}")
                    return None
                # Later stages hold the Goose-written compiler's own runtime.
                ok, log = cc.compile(cfile, executable, opt=ol if profile == "baseline" else 1,
                                     extra=[*extra, *stack_flags], strict_decls=True,
                                     runtime=self.runtime if stage == 1 else None,
                                     log=work / f"stage{stage}.cc.log")
                if not ok:
                    self.fail(f"cc {what}", log)
                    return None
                self.ok(f"cc {what}")
                cfiles.append(cfile)
                compiler = executable
                # Stage 3 is built from the same C as stage 2 (the fixed
                # point below), so stage 2 self-checks for both, while stage 3
                # is emitted and built: the -O0 chain is the suite's critical
                # path.
                if stage == 2:
                    checks.append(self.task(self_check, executable, label,
                                            work / "stage2.check.log", alone=True))
            native_c = cfiles[1].read_bytes()
            if native_c != cfiles[2].read_bytes():
                self.fail(f"fixed point {label}", f"C differs: {cfiles[1]} vs {cfiles[2]}")
            else:
                self.ok(f"fixed point {label} ({len(native_c)} bytes)")
            return native_c

        def jit_self_compile(ol):
            """The Goose-written compiler run through TinyCC, compiling
            itself; the C it wrote."""
            label = f"goose_in_goose -O{ol}"
            work = directory / f"O{ol}"
            work.mkdir(parents=True, exist_ok=True)
            cfile = work / "jit-stage2.c"
            cfile.unlink(missing_ok=True)
            out = run([self.exe, f"-O{ol}", "--jit", source, "--", "-o", cfile, source],
                      f"JIT self-compile {label}", work / "jit.emit.log")
            if out is None:
                return None
            if not cfile.is_file() or not cfile.stat().st_size:
                self.fail(f"missing or empty JIT C output {label}")
                return None
            return cfile.read_bytes()

        levels = (0, 2) if profile == "baseline" else (2,)
        chains = {ol: self.task(chain, ol) for ol in levels}
        jits = {ol: self.task(jit_self_compile, ol) for ol in levels} if jit else {}

        def compare_jit(ol):
            jit_c, native_c = jits[ol].result().value, chains[ol].result().value
            if jit_c is not None and native_c is not None:
                if jit_c != native_c:
                    self.fail(f"JIT/native self-compile differs goose_in_goose -O{ol}")
                else:
                    self.ok(f"JIT/native self-compile matches goose_in_goose -O{ol}")

        def compare_levels():
            outputs = [chains[ol].result().value for ol in levels]
            if len(outputs) == 2 and None not in outputs:
                if outputs[0] != outputs[1]:
                    self.fail("goose_in_goose self-compile differs between O0 and O2")
                else:
                    self.ok("goose_in_goose self-compile matches between O0 and O2")

        def show():
            self.section("goose_in_goose bootstrap")
            if not cc:
                self.show_later(self.say, "skip native goose_in_goose bootstrap "
                                          "(no C compiler found or --nocgen)")
            for ol in levels:
                self.show(chains[ol])
                if jit:
                    self.show(jits[ol])
                    self.show_later(compare_jit, ol)
            self.show_later(compare_levels)
        return show


def default_jobs():
    """One job per logical processor, up to 32: the C compiler stops getting
    faster well before that, and the rest of the work is mostly short
    processes."""
    return min(os.cpu_count() or 1, 32)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", help="the goose compiler to test")
    ap.add_argument("--nocgen", action="store_true",
                    help="skip everything that needs a C compiler")
    ap.add_argument("--profile", choices=("baseline", "sanitize"), default="baseline",
                    help="baseline: native O0/O2; sanitize: Linux Clang ASan/UBSan at O1")
    ap.add_argument("--cc", choices=("native", "clang", "gcc", "msvc", "ftlc"),
                    help="require this C toolchain instead of optional auto-discovery")
    ap.add_argument("--require-clang", action="store_true",
                    help="fail if the baseline's second C-front-end check is unavailable")
    ap.add_argument("--no-jit", action="store_true",
                    help="skip the in-process TinyCC runs even where they are available")
    ap.add_argument("--goose-in-goose-only", action="store_true",
                    help="run only the multi-stage Goose-written compiler regression")
    ap.add_argument("-j", "--jobs", type=int, default=default_jobs(),
                    help=f"how many jobs run at once (default {default_jobs()}); "
                         "1 runs everything in order on one thread")
    ap.add_argument("--gpu-jobs", type=int, default=0,
                    help="how many gfx programs run at once (default: no limit "
                         "beyond --jobs)")
    ap.add_argument("--batch", type=int, default=0,
                    help="how many files one `goose --multi-test` run checks, and how "
                         "many programs one executable holds (default: by the number of "
                         "files and jobs); 1 gives each a process and an executable of "
                         "its own")
    ap.add_argument("-v", "--verbose", action="store_true",
                    help="print a line for every check that passed, not only each "
                         "section's count of them")
    args = ap.parse_args()

    if args.nocgen and (args.cc or args.require_clang or args.profile != "baseline"):
        ap.error("--nocgen cannot be combined with a required toolchain or sanitizer profile")
    if args.profile == "sanitize" and (not sys.platform.startswith("linux") or
                                        args.cc not in (None, "clang")):
        ap.error("the sanitize profile requires Linux and Clang")
    if args.jobs < 1 or args.gpu_jobs < 0 or args.batch < 0:
        ap.error("--jobs must be at least 1, and --gpu-jobs and --batch at least 0")

    tc.setup_console()
    # The compiler's cache (runtime objects, fetched packages) for everything
    # the suite runs: under the build tree, never the user's own.
    os.environ["GOOSE_HOME"] = str(tc.REPO_ROOT / "build" / "goose-home")
    started = time.perf_counter()
    # The suite opens no windows: a gfx program asking for one draws off
    # screen instead.
    os.environ["GOOSE_GFX_HEADLESS"] = "1"
    exe = tc.find_goose(args.exe)
    # Everything that changes this process's environment (vcvars) or writes
    # a shared file (the JIT probe) happens here, before any job starts.
    cc = None if args.nocgen else tc.test_cc("clang" if args.profile == "sanitize" else args.cc)
    extra = tc.SANITIZER_FLAGS if args.profile == "sanitize" else ()
    if args.profile == "sanitize":
        tc.use_sanitizer_suppressions()
    # Not under the sanitizers: the program runs inside the compiler process and
    # is not itself instrumented, and its runtime allocations are still held
    # when the compiler exits, which LeakSanitizer reports against the compiler.
    jit = not args.no_jit and args.profile != "sanitize"
    r = Runner(exe, args.jobs, args.verbose)
    r.gpulock = threading.BoundedSemaphore(args.gpu_jobs) if args.gpu_jobs else None
    r.batch = args.batch

    # The bootstrap is the longest chain of work in the suite, so it starts
    # first, and the samples' runner, a process of its own, next.
    show_goose_in_goose = r.goose_in_goose(cc, args.profile, extra, jit)
    if args.goose_in_goose_only:
        show_goose_in_goose()
        r.flush()
        return r.finish()

    # The samples: compiled, built, run and compared with their expected output
    # (or only typechecked without a C compiler), by their own runner, with
    # as many jobs as this one.
    sargs = [sys.executable, str(tc.REPO_ROOT / "samples" / "run_samples.py"),
             "--exe", str(exe), "--jobs", str(args.jobs)]
    if args.gpu_jobs:
        sargs += ["--gpu-jobs", str(args.gpu_jobs)]
    if not jit:
        sargs.append("--no-jit")
    if args.nocgen:
        sargs.append("--nocgen")
    else:
        sargs += ["--profile", args.profile]
        if args.cc:
            sargs += ["--cc", args.cc]

    def samples():
        result = subprocess.run(sargs, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        # The section's count says what the runner's last line would.
        lines = [line for line in tc.decode(result.stdout).splitlines()
                 if line != "all samples passed"]
        if lines:
            r.say("\n".join(lines))
        if result.returncode != 0:
            r.local.out.failures += max(1, sum(line.startswith("FAIL ") for line in lines))
    # On a thread of its own rather than one of the pool's, which it would
    # keep waiting the whole time.
    samples_future = r.task(samples, alone=True)

    clang = None if args.nocgen or args.profile == "sanitize" else tc.find_clang_c()
    if args.require_clang and not clang:
        ap.error("requested secondary C front end is unavailable: clang")
    # Which native modules (by a fixture's category directory and what it
    # imports) have their package compiled into the compiler: a fixture using
    # one that is not only generates C, so that the suite never has the
    # compiler fetch and build a package.
    builtin = tc.builtin_modules(exe)
    native = {m: m in builtin for m in tc.NATIVE_MODULES}
    print(f"profile: {args.profile}; C backend: {cc.desc if cc else 'none'}; "
          f"JIT backend: {'TinyCC' if jit else 'none'}; " +
          "; ".join(f"{m}: {'built in' if have else 'not built in'}" for m, have in native.items()))
    builddir = tc.REPO_ROOT / "build"
    builddir.mkdir(parents=True, exist_ok=True)
    dumpdir = builddir / "dump"
    dumpdir.mkdir(parents=True, exist_ok=True)
    gendir = builddir / "gen" / args.profile
    gendir.mkdir(parents=True, exist_ok=True)
    r.cc, r.native, r.profile, r.extra, r.jit = cc, native, args.profile, extra, jit
    r.levels = ("0", "2") if args.profile == "baseline" else ("2",)
    r.gendir, r.dumpdir = gendir, dumpdir
    deepdir = gendir

    # The examples of the language reference and of the guide to parallel
    # loops, compiled and (through the JIT) run by their own checker, which
    # reports a FAIL line per block that does not compile or print what the
    # document shows, and a summary line last.
    def doc_examples(doc, outname):
        dargs = [sys.executable, str(tc.REPO_ROOT / "scripts" / "check_doc_examples.py"),
                 str(tc.REPO_ROOT / "docs" / f"{doc}.md"), "--exe", str(exe),
                 "--jobs", str(args.jobs), "--out-dir", str(gendir / outname)]
        if jit:
            dargs.append("--run")
        result = subprocess.run(dargs, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        lines = tc.decode(result.stdout).splitlines()
        if result.returncode == 0 and lines:
            r.ok(f"{doc} examples: " + lines[-1])
        else:
            r.say("\n".join(lines) if lines else "the checker printed nothing")
            r.local.out.failures += max(1, sum(line.startswith("FAIL ") for line in lines))
    doc_examples_futures = [r.task(doc_examples, "reference", "doc_examples", alone=True),
                            r.task(doc_examples, "parallel_loops", "doc_examples_parallel_loops",
                                   alone=True)]

    # One level of category directories; nested syntax helpers and the modules
    # of the goose_in_goose bootstrap are exercised through their entry points.
    # The lsp/ fixtures are the language server's, driven by lsp_protocol.py,
    # and spmd_fuzz_issues/ holds programs spmd_fuzz.py reduced, which C
    # compilers miscompile.
    tests = [f for f in sorted(HERE.glob("*/*.goose"))
             if f.parent.name not in ("errors", "errors_tc", "goose_in_goose", "lsp",
                                     "spmd_fuzz_issues") and
             f.name != "lexer_tokens.goose"]
    if len({f.stem for f in tests}) != len(tests):
        ap.error("fixture names must be unique across categories (shared expected/ and build outputs)")
    # A native module's (audio, gfx, physics or ui) fixture with error markers
    # is a rejection test, kept beside what it rejects (for gfx, shaders).
    native_errors = [f for f in tests if f.parent.name in native and error_markers(f)]
    tests = [f for f in tests if f not in native_errors]

    compile_failures = {}
    for f in tests:
        marker = xfail_marker(f)
        if marker is None:
            continue
        stage, detail = marker
        if stage in ("typecheck", "codegen") and detail or marker == ("invalid-c", ""):
            compile_failures[f] = marker
        elif (known := run_xfail(marker)) and detail:
            r.run_xfails[f] = known
        else:
            ap.error(f"invalid xfail marker in {f}")
    tests = [f for f in tests if f not in compile_failures]

    # The generated programs below take long to check; they start before the
    # fixtures. Their files are written here, before any job reads them.
    call_chain_file = deepdir / "call_chain.goose"
    tc.write_text(call_chain_file, call_chain(2000))
    too_deep_file = deepdir / "call_chain_too_deep.goose"
    tc.write_text(too_deep_file, "// error: compile-time call path too deep\n" +
                  call_chain(6000, nest=32))
    guard_runs_file = deepdir / "guard_runs.goose"
    tc.write_text(guard_runs_file, guard_runs(300, 200))

    # The typechecker checks a function inside the call that first reaches it,
    # so its native stack grows with the compile-time call path, which a
    # program can make as long as it likes. A chain of 2000 distinct functions
    # checks and runs. At -O2 the inliner folds its single-use functions into
    # one body per 64 levels of C blocks: one body as deep as the chain would
    # cost time and memory quadratic in its length, and C that MSVC rejects
    # past 128 levels and clang past 256. A chain of 6000 that calls each next
    # function from 32 blocks deep takes more stack than any build of the
    # compiler has, a clang -O3 one holding about 1100 of those calls, and is
    # an error rather than a crash.
    def call_chain_checks():
        f = call_chain_file
        code, out, err = r.goose("-O0", "--check", f)
        if code != 0:
            r.fail(f"typecheck {f.name}", out + err)
        else:
            r.ok(f"typecheck {f.name}")
        if jit:
            code, out, err = r.goose("-O0", "--jit", f)
            if code != 0 or joined(out) != "3":
                r.fail(f"jit {f.name} (exit {code})", out + err)
            else:
                r.ok(f"jit {f.name}")
        if cc:
            cfile = deepdir / "call_chain-O2.c"
            efile = deepdir / f"call_chain-O2{tc.EXE_SUFFIX}"
            code, out, err = r.goose("-O2", "-o", cfile, f)
            if code != 0:
                r.fail(f"cgen -O2 {f.name}", out + err)
            else:
                ok, log = cc.compile(cfile, efile, opt=2 if args.profile == "baseline" else 1,
                                     extra=extra, strict_decls=True, runtime=r.runtime,
                                     log=deepdir / "call_chain-O2.cc.log")
                if not ok:
                    r.fail(f"cc -O2 {f.name}", "\n".join(log.splitlines()[:8]))
                else:
                    code, out, err = tc.run_capture([efile])
                    if code != 0 or joined(out) != "3":
                        r.fail(f"run -O2 {f.name} (exit {code})", out + err)
                    else:
                        r.ok(f"cgen+run -O2 {f.name}")

    def call_chain_too_deep():
        f = too_deep_file
        code, out, err = r.goose("-O0", "--check", f)
        if r.check_error(f, "expected-tc-error", code, out, err):
            r.ok(f"tc-error {f.name}")

    # A guard is an if over the rest of its block (§6.4), whose rest codegen
    # emits after the else rather than in a C block of its own where the else
    # leaves, so 300 guards in a row build with MSVC, which stops at 128
    # levels of blocks, and with clang, at 256. The inliner counts no block
    # for such a rest either: a chain of calls, each behind four guards,
    # folds into bodies MAXNEST (64) levels deep, which blocks opened by
    # codegen but not counted by the inliner would make over 300 deep.
    def guard_runs_level(ol):
        f = guard_runs_file
        cfile = deepdir / f"guard_runs-O{ol}.c"
        efile = deepdir / f"guard_runs-O{ol}{tc.EXE_SUFFIX}"
        code, out, err = r.goose(f"-O{ol}", "-o", cfile, f)
        if code != 0:
            r.fail(f"cgen -O{ol} {f.name}", out + err)
            return
        ok, log = cc.compile(cfile, efile, opt=int(ol) if args.profile == "baseline" else 1,
                             extra=extra, strict_decls=True, runtime=r.runtime,
                             log=deepdir / f"guard_runs-O{ol}.cc.log")
        if not ok:
            r.fail(f"cc -O{ol} {f.name}", "\n".join(log.splitlines()[:8]))
            return
        code, out, err = tc.run_capture([efile])
        if code != 0 or joined(out) != "299 -1 5 3":
            r.fail(f"run -O{ol} {f.name} (exit {code})", out + err)
        else:
            r.ok(f"cgen+run -O{ol} {f.name}")

    # Each binding shares both operands. Expanding every path through
    # them would visit the first comparison 2**64 times.
    def shared_conditions():
        f = deepdir / "shared_conditions.goose"
        lets = "".join(f"    let b{i+1} = b{i} && b{i};\n" for i in range(64))
        tc.write_text(f, "fn pos(n: i64) requires n > 0 { print(n); }\n"
                         "fn main() {\n    let b0 = 1 > 2;\n" + lets +
                         "    if b64 { pos(0); }\n}\n")
        try:
            argv = r.goose_argv(("-O0", "--check", f))
            code, out, err = r.screened(f, tc.run_capture(argv, timeout=30))
        except subprocess.TimeoutExpired:
            r.fail(f"typecheck {f.name}", "timed out expanding shared conditions")
            return
        if code:
            r.fail(f"typecheck {f.name}", out + err)
        else:
            r.ok(f"typecheck {f.name}")

    # Every inlined call names the array anew, and all those names have one
    # length. A bounds query that visited each of them would take minutes here.
    def named_array_calls():
        f = deepdir / "named_array_calls.goose"
        calls = "".join(f"    s += get(cells, i, {k % 13});\n" for k in range(500))
        tc.write_text(f, "var cells: i64[>..] = [];\ntype Cell = u32 in cells;\n"
                         "fn get(xs: i64[>..]&, i: Cell, k: i64) -> i64 {\n"
                         "    if k > xs.len { return 0; }\n    return xs[i] + k;\n}\n"
                         "fn main() {\n    for q in 9 { cells.push(q); }\n"
                         "    let i = 7 as Cell;\n    var s = 0;\n" + calls +
                         "    print(s);\n}\n")
        try:
            argv = r.goose_argv(("-O2", "--check", f))
            code, out, err = r.screened(f, tc.run_capture(argv, timeout=30))
        except subprocess.TimeoutExpired:
            r.fail(f"typecheck {f.name}", "timed out relating one array's names")
            return
        if code:
            r.fail(f"typecheck {f.name}", out + err)
        else:
            r.ok(f"typecheck {f.name}")

    deep = [r.task(call_chain_checks), r.task(call_chain_too_deep), r.task(shared_conditions),
            r.task(named_array_calls)]
    deep += [r.task(guard_runs_level, ol) for ol in (r.levels if cc else ())]

    # The fixtures' parse, roundtrip and typecheck runs, in batches by their
    # flags, start before the rest of each fixture, which waits for them.
    fronts = {}
    for f in tests:
        line = first_line(f)
        if "dump-runtime" not in line:
            fronts.setdefault(tuple(front_args(line, has_bce_annotations(f))), []).append(f)
    for args_, files in fronts.items():
        r.fronts.update(r.goose_each(list(args_), files))
    # The fixtures that take longest, those building and running graphics,
    # physics or ui programs, start first.
    order = sorted(tests, key=lambda f: not native_modules(f, native))
    generated = {f: r.submit(r.fixture, f) for f in order}
    # The C of the other fixtures builds in batches, each kind of build
    # (build_options) by itself, and the rest of each fixture follows once
    # its batches are built.
    builds = {}
    plain = [f for f in order if not native_modules(f, native)]
    kinds = {ol: [f for f in plain if "parse-only" not in first_line(f)] for ol in r.levels}
    kinds["dump"] = [f for f in plain if "dump-runtime" in first_line(f)]
    kinds["debug"] = [f for f in plain if debug_fixture(f, first_line(f))]
    for key, together in kinds.items() if cc and r.batch != 1 else ():
        size = r.batch or max(2, min(32, len(together) // (2 * args.jobs)))
        for i in range(0, len(together), size):
            chunk = {f: generated[f] for f in together[i:i + size]}
            future = r.submit(r.build_programs, key, chunk)
            for f in chunk:
                builds.setdefault(f, {})[key] = future
    fixtures = {f: r.submit(r.fixture_runs, f, generated[f], builds.get(f, {})) for f in order}

    # --- what the log shows, in order ---------------------------------------

    r.section("lexer and shader compiler")

    def lexer_tokens():
        code, out, err = r.goose("--tokens", HERE / "syntax" / "lexer_tokens.goose")
        if code != 0:
            r.fail("lex lexer_tokens.goose", out + err)
        elif r.check_stdout("lexer_tokens", "lexer_tokens.goose", out):
            r.ok("lex lexer_tokens.goose")
    r.show_task(lexer_tokens)

    # The shader compiler is built into every compiler, SDL or not: a shader
    # compiles, #include included, and a binding outside SDL_GPU's sets is
    # rejected with the rule it broke.
    def shader_probe():
        code, out, err = r.goose("--compile-shader", HERE / "gfx" / "probe.frag")
        want = "samplers 1, storage textures 0 ro / 0 rw, storage buffers 0 ro / 0 rw, uniform blocks 1 (32 bytes)"
        if code != 0 or want not in out:
            r.fail("compile-shader probe.frag", out + err)
        else:
            r.ok("compile-shader probe.frag")

    def shader_badset():
        code, out, err = r.goose("--compile-shader", HERE / "gfx" / "probe_badset.frag")
        if code != 1 or "sampler 'tex' is in set 0, and must be in set 2" not in err:
            r.fail("compile-shader probe_badset.frag", out + err)
        else:
            r.ok("compile-shader probe_badset.frag")
    r.show_task(shader_probe)
    r.show_task(shader_badset)

    # An error in shader source written in the program is reported at its own
    # line of the program: the one using `oops` in these fixtures.
    def shader_error_line(name):
        f = HERE / "gfx" / f"{name}.goose"
        lines = f.read_text(encoding="utf-8").splitlines()
        at = next(i for i, text in enumerate(lines, 1) if "oops" in text and not text.startswith("//"))
        code, out, err = r.goose("--check", f)
        if code != 1 or f"{f.name}:{at}: error: embed_shader: undeclared identifier 'oops'" not in err:
            r.fail(f"shader error line {f.name}", out + err)
        else:
            r.ok(f"shader error line {f.name}")
    for name in ("gfx_err_shader_syntax", "gfx_err_shader_part"):
        r.show_task(shader_error_line, name)

    r.section("parse, roundtrip and typecheck")
    for f in tests:
        r.show(lambda f=f: fixtures[f].result().front)

    # The optimizer runs in every typecheck above, at -O1 for bce annotations
    # and -O2 otherwise; also exercise every level (and the --specs dump path)
    # on the optimizer coverage file.
    r.section("optimizer, stack report and C shapes")

    def optimize(lvl):
        code, out, err = r.goose(lvl, "--check", "--specs", HERE / "optimizer" / "optimize.goose")
        if code != 0:
            r.fail(f"optimize {lvl}", out + err)
        elif r.check_optimizer(lvl, out):
            r.ok(f"optimize {lvl}")
    for lvl in ("-O0", "-O1", "-O2"):
        r.show_task(optimize, lvl)

    def abandoned_accumulator(lvl):
        code, out, err = r.goose(lvl, "--check", "--specs",
                                 HERE / "optimizer" / "tre_abandoned_accumulator.goose")
        if code != 0:
            r.fail(f"abandoned-accumulator {lvl}", out + err)
        elif r.check_abandoned_accumulator(lvl, out):
            r.ok(f"abandoned-accumulator {lvl}")
    for lvl in ("-O0", "-O1", "-O2"):
        r.show_task(abandoned_accumulator, lvl)

    def requires_loops():
        code, out, err = r.goose("-O1", "--check", "--specs",
                                 HERE / "optimizer" / "requires_recursion.goose")
        loops = {m[1] for spec in out.split("// spec ")[1:]
                 if (m := re.search(r"^fn (\w+)\(", spec, re.MULTILINE)) and "loop {" in spec}
        if code or not {"sum", "drop"}.issubset(loops):
            r.fail("requires in tail loops", out + err)
        else:
            r.ok("requires in tail loops")
    r.show_task(requires_loops)

    # The data stack report (--stacks): a program with a worker, whose
    # first-line budget caps the workers at one, a recursive one whose
    # first-line GS_MAX_STACKS the compiler checks the count against, and one
    # whose worker only puts a fixed value: it holds no regions, which caps
    # nothing. The counts themselves follow the emitted code and are not
    # pinned, other than that worker's none.
    def stacks_report(f, patterns):
        # The report goes where the compiler's messages do: without an -o,
        # stderr where it has TinyCC to run the program, stdout where it
        # would write the .c instead.
        code, out, err = r.goose("-O1", "--check", "--stacks", f)
        missing = [p for p in patterns
                   if not any(re.search(p, s, re.MULTILINE) for s in (out, err))]
        if code != 0 or missing:
            r.fail(f"stacks {f.name}", f"missing {missing}\n{out}{err}")
        else:
            r.ok(f"stacks {f.name}")
    r.show_task(stacks_report, HERE / "threads" / "thread_cap.goose", [
        r"^data stacks: 2 GB reserved per stack, 1 MB guard gap, 4 GB budget: 1 regions, GS_MAX_STACKS 1024$",
        r"^main program: \d+ data stacks \+ 0 global stacks = \d+ regions$",
        r"^worker `worker`: [1-9]\d* data stacks \+ 0 argument and global stacks = \d+ regions$",
        r"^thread cap: 1 workers \(\(1 - \d+\) / \d+\), what hardware_threads\(\) reports at most$",
        r"^fn worker: [1-9]\d* own, \d+ with callees$",
    ])
    r.show_task(stacks_report, HERE / "codegen" / "cycle_scratch_locals.goose", [
        r"^data stacks: .*, GS_MAX_STACKS 4$",
        r"^main program: [1-4] data stacks \+ 0 global stacks = [1-4] regions$",
        r"^thread cap: none, no workers$",
        r"^fn in_block: [1-9]\d* own, [1-4] with callees$",
    ])
    r.show_task(stacks_report, HERE / "threads" / "thread_spawn_discarded.goose", [
        r"^worker `worker`: 0 data stacks \+ 0 argument and global stacks = 0 regions$",
        r"^thread cap: none, no worker holds a region$",
    ])
    # Keep the operands at or below the element limit. Only the packed
    # layout, including length headers, padding and tags, exceeds it (§10.4).
    def layout_limit():
        source = gendir / "layout_limit.goose"
        for decl, ty, fits in [
            ("", "u8[281474976710656]", True),
            ("", "u8[4294967296][4294967296]", False),
            ("", "u8[..281474976710656]", False),
            ("struct S { a: u8, pad 281474976710656 }", "S", False),
            ("enum E { A { x: u8[281474976710656] } }", "E", False),
        ]:
            tc.write_text(source, f"{decl}\nfn main() {{ let v = default<{ty}>(); }}\n")
            code, out, err = r.goose("-O0", "--check", "--stacks", source)
            if code != (0 if fits else 1) or (not fits and "2^48 byte limit" not in err):
                r.fail(f"layout limit {ty}", out + err)
            else:
                r.ok(f"layout limit {ty}")
    r.show_task(layout_limit)
    # The loops codegen restates, read in the C of their fixture, where -O1
    # keeps each function a C function of its own.
    def loop_shapes():
        f = HERE / "optimizer" / "loop_shapes.goose"
        cfile = gendir / "loop_shapes-shapes.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail(f"loop shapes {f.name}", out + err)
        elif r.check_loop_shapes(cfile.read_text()):
            r.ok(f"loop shapes {f.name}")
    r.show_task(loop_shapes)
    # The loops found independent give the same run backwards, and are told to
    # the C compiler.
    def independent_loops():
        f = HERE / "optimizer" / "loop_indep.goose"
        want = (HERE / "expected" / "loop_indep.out").read_text()
        cfile = gendir / "loop_indep-shapes.c"
        if jit:
            for level in ("-O0", "-O1", "-O2"):
                code, out, err = r.goose(level, "--jit", "--reverse-independent", f)
                if code != 0 or out != want:
                    r.fail(f"independent loops {level} reversed", out + err)
                else:
                    r.ok(f"independent loops {level} reversed")
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0 or not re.search(r"^ *GS_INDEP_LOOP$", cfile.read_text(), re.M):
            r.fail("independent loops in C", out + err)
        else:
            r.ok("independent loops in C")
        # A function of the program's own: one the runtime names gets no prototype.
        f = gendir / "pure_extern_shapes.goose"
        f.write_text('extern pure fn weigh(x: f64) -> f64;\n'
                     'fn main() { print(weigh(8.0)); }\n')
        cfile = gendir / "pure_extern_shapes.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0 or "\nGS_PURE gs_f64 weigh(gs_f64);" not in cfile.read_text():
            r.fail("pure extern in C", out + err)
        else:
            r.ok("pure extern in C")
    r.show_task(independent_loops)
    # What the report on each function says, as text and as JSON.
    def claims_report():
        f = HERE / "optimizer" / "claims_report.goose"
        want = (HERE / "expected" / "claims_report.txt").read_text()
        code, out, err = r.goose("check", "--claims", f)
        text = re.sub(r"^(fn \S+  ).*claims_report\.goose:", r"\1claims_report.goose:", out, flags=re.M)
        if code != 0 or text != want:
            r.fail("claims report", text + err)
        else:
            r.ok("claims report")
        code, out, err = r.goose("check", "--claims-json", f)
        try:
            report = json.loads(out)
            fns = {fn["name"]: fn for fn in report["functions"]}
            good = (code == 0 and fns["total"]["wouldHold"] == ["checkfree", "abortfree"]
                    and fns["main"]["aborts"].count("coroutine resume") == 1
                    and not fns["count"]["aborts"]
                    and fns["pick"]["checks"][0]["text"] == "items[at]"
                    and not fns["pick"]["checks"][0]["proven"]
                    and fns["mean"]["abortsInCalls"] == ["division by zero"]
                    and fns["gather"]["grows"] == ["out"]
                    and report["totals"]["independentLoops"] == 1)
        except (ValueError, KeyError, IndexError):
            good = False
        if good:
            r.ok("claims report as JSON")
        else:
            r.fail("claims report as JSON", out + err)
        code, out, err = r.goose("check", "--claims", "--diagnostics", "json", f)
        if code != 0 or out.strip() != "[]" or "fn total  " not in err:
            r.fail("claims with JSON diagnostics", out + err)
        else:
            r.ok("claims with JSON diagnostics")
        code, out, err = r.goose("check", "--claims-json", "--specs", "--no-bce", f)
        try:
            fns = {fn["name"]: fn for fn in json.loads(out)["functions"]}
            good = (code == 0 and fns["gather"]["resizesUnknown"]
                    and all("hint" not in c for c in fns["relog"]["checks"]))
        except (ValueError, KeyError):
            good = False
        if good:
            r.ok("claims without BCE")
        else:
            r.fail("claims without BCE", out + err)

        # A render can abort on the formatter's clause. A clause already
        # proven at entry needs no check even in a checkfree render.
        probe = gendir / "claims_render.goose"
        tc.write_text(probe, """struct Item { n: i64 }
struct Safe { n: i64 }
fn format(out: u8[>..]&, x: Item) requires out.len > 0 { format(out, x.n); }
fn format(out: u8[>..]&, x: Safe) requires out.len >= 0 { format(out, x.n); }
checkfree fn safe(x: Safe) { print(x); }
fn show(x: Item, xs: i64[:]) -> i64 { print(x); if xs.len == 0 { return 0; } xs[0] }
fn main() { safe(Safe { n: 0 }); print(show(Item { n: 1 }, [1, 2])); }
""")
        code, out, err = r.goose("check", "--claims-json", probe)
        try:
            fns = {fn["name"]: fn for fn in json.loads(out)["functions"]}
            good = (code == 0 and not fns["show"]["wouldHold"]
                    and "requires" in fns["show"]["abortsInCalls"]
                    and "requires" in fns["main"]["abortsInCalls"]
                    and not fns["safe"]["abortsInCalls"])
        except (ValueError, KeyError):
            good = False
        if good:
            r.ok("claims across implicit format calls")
        else:
            r.fail("claims across implicit format calls", out + err)

        # What an abortfree function would still have to lose, and one that
        # was abortfree in an earlier report.
        probe = gendir / "claims_abortfree.goose"
        source = """abortfree fn half(n: i64) -> i64 { n / 2 }
fn all(xs: i64[:], n: i64) -> i64 { if n < xs.len && n > 0 { xs[n] / n } else { 0 } }
fn next() -> i64 { let xs = [1, 2]; let i = qget<i64>(); if i == 1 { xs[i] } else { 0 } }
fn wrapped<F>(xs: i64[:]) -> i64 { if xs.len > 0 { xs[0] + F() } else { 0 } }
fn main() {
    qput(1); qput(2);
    print(half(6), all([1, 2, 3], hardware_threads()), next(), wrapped([1, 2]) { qget<i64>() });
}
"""
        tc.write_text(probe, source)
        code, out, err = r.goose("check", "--claims-json", probe)
        try:
            report = json.loads(out)
            fns = {fn["name"]: fn for fn in report["functions"]}
            good = (code == 0 and fns["half"]["claims"] == ["abortfree"] and not fns["half"]["wouldHold"]
                    and fns["all"]["wouldHold"] == ["checkfree", "abortfree"]
                    and fns["next"]["wouldHold"] == ["checkfree"]
                    and fns["wrapped"]["wouldHold"] == ["checkfree"]
                    and not fns["wrapped"]["abortsInCalls"]
                    and report["totals"]["couldBeAbortfree"] == 1)
            old = gendir / "claims_abortfree.json"
            tc.write_text(old, out)
            tc.write_text(probe, source.replace("abortfree fn half", "checkfree fn half"))
            code, out, err = r.goose("check", "--claims-since", old, probe)
            good = good and code == 0 and "claims    no longer abortfree" in out
        except (ValueError, KeyError):
            good = False
        if good:
            r.ok("claims of abortfree")
        else:
            r.fail("claims of abortfree", out + err)

        # A coroutine has one entry. Its result check belongs to the
        # function reading the frame, even when both calls are inlined.
        for level in ("-O0", "-O1", "-O2"):
            code, out, err = r.goose("check", level, "--claims-json", HERE / "optimizer" / "abortfree_forms.goose")
            try:
                functions = json.loads(out)["functions"]
                fns = {fn["name"]: fn for fn in functions}
                good = (code == 0 and sum(fn["name"] == "evens" for fn in functions) == 1
                        and not fns["evens"]["aborts"] and fns["finish"]["aborts"] == ["coroutine result"]
                        and "coroutine result" in fns["main"]["abortsInCalls"])
            except (ValueError, KeyError):
                good = False
            if good:
                r.ok(f"claims of a coroutine and its result {level}")
            else:
                r.fail(f"claims of a coroutine and its result {level}", out + err)

        # The inliner leaves a claim over all that it covered: what is refused
        # is on the same lines at every level.
        for f in sorted((HERE / "errors_tc").glob("abortfree_*.goose")):
            refused = []
            for level in ("-O0", "-O1", "-O2"):
                code, out, err = r.goose("check", level, f)
                refused.append(sorted(set(re.findall(r":(\d+): error: abortfree fn", err))))
            if code == 1 and refused[0] and refused.count(refused[0]) == 3:
                r.ok(f"{f.name} at each level")
            else:
                r.fail(f"{f.name}: refused at lines {refused} at -O0, -O1 and -O2", err)

        probe = gendir / "claims_unchecked.goose"
        tc.write_text(probe, """fn positive(n: i64) requires n > 0 { print(n); }
fn main() { positive(-1); }
""")
        for level in ("-O0", "-O2"):
            code, out, err = r.goose("check", level, "--claims-json", "--no-bce", probe)
            try:
                fns = {fn["name"]: fn for fn in json.loads(out)["functions"]}
                good = code == 0 and "requires" in fns["main"]["abortsInCalls"]
            except (ValueError, KeyError):
                good = False
            if good:
                r.ok("requires without BCE " + level)
            else:
                r.fail("requires without BCE " + level, out + err)

        # Codegen checks an assignment even on a line with a proven push,
        # and checks a field default in the function that uses it.
        tc.write_text(gendir / "claims_defaults.goose",
                      "var larger: i64[..3] = [1, 2, 3];\nstruct Small { a: i64[..2] = larger }\n")
        probe = gendir / "claims_extra.goose"
        tc.write_text(probe, """import .claims_defaults;
recursive fn cycle(a: i32[>..<]&, add: bool) {
    if add { a.push(2); cycle(a, false); } else { a.pop(); }
}
fn apply<F>(n: i64) { F(n); }
fn forward<G>(n: i64) { apply(n) { G(it); }; }
fn main() {
    var t: i32[>..<] = [];
    cycle(t, true);
    forward(3) { assert(it != 3); };
    var a: i64[..2] = [];
    a.push(3); a = larger;
    let b = Small {};
    print(a.len, " ", b.a.len);
}
""")
        code, out, err = r.goose("check", "--claims-json", probe)
        try:
            report = json.loads(out)
            fns = {fn["name"]: fn for fn in report["functions"]}
            good = (code == 0 and report["totals"]["checks"]["capacity"] == {"proven": 1, "total": 3}
                    and any(c.get("file", "").endswith("claims_defaults.goose")
                            and c["line"] == 2 for c in fns["main"]["checks"])
                    and fns["apply"]["abortsInCalls"] == ["assert"]
                    and fns["forward"]["abortsInCalls"] == ["assert"]
                    and fns["cycle"]["resizes"] == ["a"] and not fns["cycle"]["grows"])
        except (ValueError, KeyError):
            good = False
        if good:
            r.ok("claims across defaults and calls")
        else:
            r.fail("claims across defaults and calls", out + err)

        # Three users of the same defaults, including a nested call and a
        # global initializer. The capacity check is visible only to codegen.
        probe = gendir / "claims_inlined_defaults.goose"
        tc.write_text(probe, """var a: i64[>..] = [1];
var k = 0 as (u32 in a);
var larger: i64[..3] = [1, 2, 3];
struct A { b: i64 = a[3], c: i64, d: i64[..2] = larger }
fn first() -> A { A { c: a[k] } }
fn second() -> A { default<A>() }
fn wrap() -> A { first() }
fn make() -> A { A { c: 4 } }
var start = make();
fn main() { if k == 0 { print(wrap().b); } else { print(second().d.len, start.b); } }
""")
        for level in ("-O0", "-O1", "-O2"):
            code, out, err = r.goose("check", level, "--claims-json", probe)
            try:
                report = json.loads(out)
                fns = {fn["name"]: fn for fn in report["functions"]}
                aborts = ["capacity", "index"]
                good = (code == 0 and report["totals"]["checks"]["index"] == {"proven": 1, "total": 4}
                        and all(fns[name]["aborts"] == aborts and not fns[name]["wouldHold"]
                                for name in ("first", "second", "make"))
                        and all(not fns[name]["checks"] and fns[name]["abortsInCalls"] == aborts
                                for name in ("wrap", "main")))
            except (ValueError, KeyError):
                good = False
            if good:
                r.ok(f"claims for inlined defaults {level}")
            else:
                r.fail(f"claims for inlined defaults {level}", out + err)
    r.show_task(claims_report)
    # What an edited program lost against the report on it before.
    def claims_since():
        before = """import std;
var log: i64[>..] = [];
fn total(xs: i64[:]) -> i64 { var t = 0; for i in xs.len { t += xs[i]; } t }
fn scale(to: distinct i64[:], from: i64[:]) {
    if to.len != from.len { return; }
    for i in to.len { to[i] = from[i] * 2; }
}
fn at(xs: i64[:], n: i64) -> i64 { if n >= 0 && n < xs.len { xs[n] } else { 0 } }
fn at(xs: i64[:]) -> i64 { if xs.len > 2 { xs[2] } else { 0 } }
fn pick(xs: i64[:], n: i64) -> i64 { xs[n] }
fn entry(n: i64) -> i64 { if n >= 0 && n < log.len { log[n] } else { 0 } }
fn grow(xs: i64[>..]&) { for i in 3 { xs.push(i); } }
recursive fn count(n: i64) -> i64 { if n > 0 { count(n - 1) + 1 } else { 0 } }
fn all(xs: i64[:]) -> i64 { count(total(xs)) + at(xs) + at(xs, 1) + pick(xs, total(xs) - 3) }
recursive fn even(n: i64) -> bool { if n == 0 { return true; } odd(n - 1) }
recursive fn odd(n: i64) -> bool { if n == 0 { return false; } even(n - 1) }
fn third(n: i64) -> i64 { n / 3 }
fn thirds(xs: i64[:]) -> i64 { var t = 0; each_rev(xs) { x => t += third(x); }; t }
fn two(xs: i64[:], i: i64, j: i64) -> i64 {
    if i < 0 || i >= xs.len { return 0; }
    xs[i] + xs[j]
}
fn again(xs: i64[:], i: i64) -> i64 {
    var t = 0;
    if i >= 0 && i < xs.len { t += xs[i]; }
    if t > 5 { t += xs[i]; }
    t
}
let start = total([1, 2, 3]);
let entry_at = if start < log.len && start >= 0 { log[start] } else { 0 };
fn main() {
    var a = [1, 2, 3]; let b = [4, 5, 6];
    scale(a[..], b[..]);
    grow(log);
    print(all(log[..]), " ", entry(total(b[..])), " ", count(total(b[..])));
    print(even(start), thirds(b[..]), two(b[..], start, entry_at), again(b[..], start), entry_at);
}
"""
        after = before
        for old, new in (("in xs.len { t += xs[i]; }", "in xs.len { t += xs[i + 1]; }"),   # One that was proven.
                         ("to: distinct", "to:"),
                         ("to[i] = from[i] * 2", "to[i] = to[0] + from[i]"),
                         ("fn pick(xs: i64[:], n: i64) -> i64 { xs[n] }",   # One that stayed.
                          "fn pick(xs: i64[:], k: i64) -> i64 { let n = k + 1; xs[k + 1] }"),
                         ("xs.len > 2", "xs.len > 1"),                # The same text, proven before.
                         ("if n >= 0 && n < log.len { log[n] } else { 0 }", "raw(n)"),
                         ("fn grow(", "fn raw(n: i64) -> i64 { log[n] }\nfn grow("),   # A new function.
                         ("xs.push(i); }", "xs.push(i); xs.pop(); }"),
                         ("{ count(n - 1)", "{ print(n); count(n - 1)"),
                         ("{ return false; }", "{ print(n); return false; }"),   # In a cycle of calls.
                         ("n / 3", "30 / n"),                         # Reached through a library function.
                         # One check more is proven, and one fewer.
                         ("xs[i] + xs[j]", "xs[i + 1] + (if j >= 0 && j < xs.len { xs[j] } else { 0 })"),
                         ("i >= 0 && i < xs.len {", "i >= 0 && i <= xs.len {"),   # The first of two alike.
                         ("start < log.len", "start <= log.len")):
            assert after.count(old) == 1, old
            after = after.replace(old, new)
        a, b, report = (gendir / n for n in ("claims_before.goose", "claims_after.goose", "claims_before.json"))
        tc.write_text(a, before)
        tc.write_text(b, after)
        code, out, err = r.goose("check", "--claims-json", a)
        want = (HERE / "expected" / "claims_since.txt").read_text()
        nothing = ("nothing lost\nchecks that stay: +0 -0; functions that may abort: +0 -0; "
                   "loops no longer independent: 0\n")
        # Windows PowerShell writes UTF-16 for `>`.
        for encoding in ("utf-8", "utf-8-sig", "utf-16"):
            report.write_text(out, encoding=encoding)
            code, same, err = r.goose("check", "--claims-since", report, a)
            if code != 0 or same != nothing:
                r.fail(f"claims since itself, as {encoding}", same + err)
                return
        code, text, err = r.goose("check", "--claims-since", report, b)
        text = re.sub(r"^(fn \S+  |    ).*claims_after\.goose:", r"\1claims_after.goose:", text, flags=re.M)
        if code != 0 or text != want:
            r.fail("claims since a report", text + err)
        else:
            r.ok("claims since a report")
        # Nothing is lost to parameter names, order and nesting.
        tc.write_text(a, """import std;
var log: i64[>..] = [];
fn put(to: i64[>..]&, n: i64) { to.push(n); log.push(n); }
fn copy(to: distinct i64[:], from: i64[:]) { for i in min(to.len, from.len) { to[i] = from[i]; } }
fn first(xs: i64[:], n: i64) -> i64 {
    fn at(ys: i64[:], k: i64) -> i64 { if k >= 0 && k < ys.len { ys[k] } else { 0 } }
    at(xs, n)
}
fn second(xs: i64[:], n: i64) -> i64 {
    fn at(ys: i64[:], k: i64) -> i64 { ys[k] }
    at(xs, n)
}
fn main() {
    var a: i64[>..] = [];
    put(a, 1); put(a, 2);
    var b = [0, 0];
    copy(b[..], a[..]);
    print(first(b[..], a.len), second(b[..], a.len - 1));
}
""")
        tc.write_text(b, """import std;
fn main() {
    var a: i64[>..] = [];
    put(a, 1); put(a, 2);
    var b = [0, 0];
    copy(b[..], a[..]);
    print(first(b[..], a.len), second(b[..], a.len - 1));
}
fn second(xs: i64[:], n: i64) -> i64 {
    fn at(ys: i64[:], k: i64) -> i64 { ys[k] }
    at(xs, n)
}
fn first(xs: i64[:], n: i64) -> i64 {
    fn at(ys: i64[:], k: i64) -> i64 { if k >= 0 && k < ys.len { ys[k] } else { 0 } }
    at(xs, n)
}
fn copy(dst: distinct i64[:], src: i64[:]) { for i in min(dst.len, src.len) { dst[i] = src[i]; } }
fn put(out: i64[>..]&, n: i64) { out.push(n); log.push(n); }
var log: i64[>..] = [];
""")
        code, out, err = r.goose("check", "--claims-json", a)
        tc.write_text(report, out)
        code, text, err = r.goose("check", "--claims-since", report, b)
        if code != 0 or text != nothing:
            r.fail("claims since a report, renamed and moved", text + err)
        else:
            r.ok("claims since a report, renamed and moved")
        # Even a single replacement can be a write to another array.
        source = """var old: i64[..4] = [];
var backup: i64[..4] = [];
export fn put(n: i64) { old.push(n); }
fn main() { print(backup.len); }
"""
        tc.write_text(a, source)
        code, out, err = r.goose("check", "--claims-json", a)
        tc.write_text(report, out)
        for name in ("backup", "journal"):
            changed = source.split("\n", 1)[1] if name == "backup" else source
            tc.write_text(b, changed.replace("old", name))
            code, text, err = r.goose("check", "--claims-since", report, b)
            if code != 0 or f"arrays    now grows {name}\n" not in text:
                r.fail(f"claims since redirecting a global write to {name}", text + err)
            else:
                r.ok(f"claims since redirecting a global write to {name}")
        # An array's growth is told of the function that has the push, also
        # where the optimizer inlines every call of it. What `relay` does to
        # its local array is more than the analysis can name.
        source = """import std;
var log: i64[>..] = [];
fn put(n: i64) { print(n); }
fn add(to: i64[>..]&, n: i64) { if n > 0 { print(n); } }
fn relay(n: i64) { var s: u8[>..] = []; format_int(s, n, 2, 8, '0'); print(s); put(n); }
fn main() { var a: i64[>..] = []; relay(1); add(a, 2); print(a.len, log.len); }
"""
        grown = source.replace("{ print(n); }\nfn add", "{ print(n); log.push(n); }\nfn add")
        grown = grown.replace("n > 0 { print(n); }", "n > 0 { print(n); to.push(n); }")
        for level, below in (("-O0", "relay"), ("-O2", "relay, main")):
            tc.write_text(a, source)
            tc.write_text(b, grown)
            code, out, err = r.goose("check", level, "--claims-json", a)
            tc.write_text(report, out)
            code, text, err = r.goose("check", level, "--claims-since", report, b)
            lines = [re.sub(r"^(fn \S+)  .*", r"\1", line) for line in text.splitlines() if line][:-1]
            if code != 0 or lines != ["fn put", "  arrays    now grows log", "fn add", "  arrays    now grows to",
                                      "by what they call or the blocks they run, now", f"  grows log: {below}"]:
                r.fail(f"claims since an array grows in an inlined function {level}", text + err)
            else:
                r.ok(f"claims since an array grows in an inlined function {level}")
        # Overloads can move past each other while their parameters are renamed.
        main = "fn main() { print(foo(3 as i32), foo(4 as i64)); }\n"
        tc.write_text(a, "abortfree fn foo(n: i64) -> i64 { n }\nfn foo(x: i32) -> i64 { x }\n" + main)
        tc.write_text(b, "fn foo(c: i32) -> i64 { c }\nabortfree fn foo(d: i64) -> i64 { d }\n" + main)
        code, out, err = r.goose("check", "--claims-json", a)
        tc.write_text(report, out)
        code, text, err = r.goose("check", "--claims-since", report, b)
        if code != 0 or text != nothing:
            r.fail("claims since reordering overloads", text + err)
        else:
            r.ok("claims since reordering overloads")
        # A write that now goes to a global instead of a parameter, even
        # when the global takes the parameter's name.
        source = """var extra: i64[..4] = [];
export fn put(xs: i64[..4]&, n: i64) { xs.push(n); }
fn main() {}
"""
        tc.write_text(a, source)
        code, out, err = r.goose("check", "--claims-json", a)
        tc.write_text(report, out)
        for name in ("extra", "xs"):
            tc.write_text(b, source.replace("xs:", "dst:").replace("xs.push", "extra.push").replace("extra", name))
            code, text, err = r.goose("check", "--claims-since", report, b)
            if code != 0 or f"arrays    now grows {name}\n" not in text:
                r.fail(f"claims since a write to a parameter, now to global {name}", text + err)
            else:
                r.ok(f"claims since a write to a parameter, now to global {name}")
        # With a report of its own on stdout, the comparison is on stderr.
        code, out, err = r.goose("check", "-O0", "--claims-json", "--claims-since", report, a)
        if (code != 0 or json.loads(out)["options"] != "-O0" or
                "note: the earlier report was made with -O2 and this one with -O0" not in err):
            r.fail("claims since a report of other options", out + err)
        else:
            r.ok("claims since a report of other options")
        for path, message in ((a, "not a report that --claims-json of this version made: "),
                              (gendir / "no_such.json", "cannot read the earlier report: ")):
            code, out, err = r.goose("check", "--claims-since", path, a)
            if code != 1 or message not in err:
                r.fail("claims since what is no report", out + err)
                return
        r.ok("claims since what is no report")
    r.show_task(claims_since)
    def claims_clauses():
        probe = gendir / "claims_clauses.goose"
        report = gendir / "claims_clauses.json"
        pair = """fn pair(a: i64, b: i64) -> left: i64, right: i64
    requires a > 0 && b >= 0 ensures left == a && right == b { return a, b; }
fn main() { let l, r = pair(2, 3); print(l, r); }
"""
        tc.write_text(probe, pair)
        code, out, err = r.goose("check", "--claims-json", probe)
        try:
            data = json.loads(out)
            fn = data["functions"][0]
            good = (code == 0 and fn["requires"]["normalized"] == "$p0 > 0 && $p1 >= 0"
                    and fn["ensures"] == {"text": "left == a && right == b", "normalized": "$r0 == $p0 && $r1 == $p1"}
                    and data["functions"][1]["ensures"] is None)
        except (ValueError, TypeError, KeyError, IndexError):
            good = False
        if not good:
            r.fail("clauses in claims JSON", out + err)
            return
        tc.write_text(report, out)
        renamed = """fn pair(x: i64, y: i64) -> p: i64, q: i64
    requires (x > 0) && (y >= 0) ensures p == x && q == y { return x, y; }
fn main() { let l, r = pair(2, 3); print(l, r); }
"""
        changed = pair.replace("a > 0", "a >= 1").replace("left == a", "a == left")
        reordered = pair.replace("a: i64, b: i64", "b: i64, a: i64")
        removed = pair.replace("requires a > 0 && b >= 0 ensures left == a && right == b ", "")
        for source, expected in (
                (renamed, ("nothing lost",)),
                (changed, ("requires  changed from a > 0 && b >= 0 to a >= 1 && b >= 0",
                           "ensures   changed from left == a && right == b to a == left && right == b")),
                (reordered, ("requires  bindings changed", "ensures   bindings changed")),
                (removed, ("requires  removed a > 0 && b >= 0", "ensures   removed left == a && right == b"))):
            tc.write_text(probe, source)
            code, text, err = r.goose("check", "--claims-since", report, probe)
            if code or not all(line in text for line in expected):
                r.fail("claims since a clause edit", text + err)
                return
        code, out, err = r.goose("check", "--claims-json", probe)
        tc.write_text(report, out)
        tc.write_text(probe, pair)
        code, out, err = r.goose("check", "--claims", "--claims-since", report, probe)
        if (code or "ensures   left == a && right == b" not in out or "requires  added a > 0" not in err
                or "ensures   added left == a" not in err):
            r.fail("clauses added", out + err)
            return
        # A report that did not record clauses cannot tell what was added.
        for fn in data["functions"] + [data["globals"]]:
            for key in ("requires", "ensures", "waits", "waitsInCalls"):
                fn.pop(key, None)
        tc.write_text(report, json.dumps(data))
        code, text, err = r.goose("check", "--claims-since", report, probe)
        if code or "did not record clauses or waits" not in text or "nothing lost" not in text:
            r.fail("claims since a report without clauses", text + err)
        else:
            r.ok("claims since a clause edit")
    r.show_task(claims_clauses)
    def claims_waits():
        probe = gendir / "claims_waits.goose"
        report = gendir / "claims_waits.json"
        source = """fn take() -> i64 { let n, got = qget<i64>(1); n }
fn relay() -> i64 { take() }
fn apply<F>() -> i64 { F() }
fn forward<G>() -> i64 { apply() { G() } }
fn other() -> i64 { forward() { let n, got = qget<i64>(1); n } }
fn safe() -> i64 { apply() { 5 } }
let start = relay();
fn main() { qput(3); qput(4); print(start, relay(), other(), safe()); }
"""
        for level in ("-O0", "-O2"):
            tc.write_text(probe, source)
            code, out, err = r.goose("check", level, "--claims-json", probe)
            tc.write_text(report, out)
            tc.write_text(probe, source.replace("let n, got = qget<i64>(1); n", "qget<i64>()"))
            code, out, err = r.goose("check", level, "--claims-json", "--claims-since", report, probe)
            try:
                data = json.loads(out)
                direct = [f["name"] for f in data["functions"] if f["waits"]]
                via = [f["name"] for f in data["functions"] if f["waitsInCalls"]]
                good = (code == 0 and direct == ["take", "other"] and via == ["relay", "apply", "forward", "main"]
                        and data["globals"]["waitsInCalls"] and not data["globals"]["waits"]
                        and data["totals"]["cannotAbort"] == 7 and "fn take " in err and "fn other " in err
                        and "may wait without end: relay, apply, forward, main" in err
                        and "global initializers\n  may wait without end at qget in what it calls" in err)
            except (ValueError, KeyError):
                good = False
            if good:
                r.ok("claims of untimed qget " + level)
            else:
                r.fail("claims of untimed qget " + level, out + err)
    r.show_task(claims_waits)
    # A shared partition is checked once before the fork or lane loop.
    # The worker uses that check at both calls and still checks each k.
    def chunk_at_checks():
        cfile = gendir / "chunk_at_loops-shapes.c"
        code, out, err = r.goose("-O0", "-o", cfile, HERE / "codegen" / "chunk_at_loops.goose")
        if code != 0:
            r.fail("chunk_at checks", out + err)
            return
        text = cfile.read_text()
        def body(name):
            match = re.search(rf"^static [^\n;]*\b{name}_g\([^\n]*\) \{{\n(.*?)^\}}\n",
                              text, re.MULTILINE | re.DOTALL)
            return match[1] if match else ""
        def checked_calls(body):
            return len(re.findall(r"\bgs_chunk_at\([^\n]*, 1, &", body))
        caller, worker, simd = body("fill_runs"), body("fill_runs_par"), body("run_size")
        nested = body("nested_size")
        scan = "gs_chunk_bounds("
        if (caller.count(scan) != 1 or caller.find(scan) > caller.find("gs_par_for(")
                or scan in worker or checked_calls(worker) != 2
                or simd.count(scan) != 1 or simd.find(scan) > simd.find("for (")
                or checked_calls(simd) != 1
                or not checked_calls(nested)
                or nested.count(scan) != checked_calls(nested)
                or nested.count("gs_chunk_at(") != checked_calls(nested)):
            r.fail("chunk_at checks", caller + worker + simd + nested)
        else:
            r.ok("chunk_at checks")
    r.show_task(chunk_at_checks)
    # An inline fn returning two values stays a call in Goose and is declared
    # GS_INLINE in the C, for the C compiler to inline (§7.13).
    def inline_fn_c():
        f = HERE / "optimizer" / "optimize.goose"
        cfile = gendir / "optimize-inline.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail("inline fn C", out + err)
            return
        text = cfile.read_text()
        pair = re.search(r"^static GS_INLINE [^\n;]*\bil_pair_g\d*\(", text, re.MULTILINE)
        plain = re.search(r"^static GS_INLINE [^\n;]*\bil_plain_g\d*\(", text, re.MULTILINE)
        if not pair or plain:
            r.fail("inline fn C", f"il_pair GS_INLINE: {bool(pair)}, il_plain GS_INLINE: {bool(plain)}")
        else:
            r.ok("inline fn C")
    r.show_task(inline_fn_c)
    # Where a loop fixes a divisor, the plain division runs only without a
    # magic number, as the other arm of the conditional (FixedDivX). Run ahead
    # of it the results are the same, but the division is not saved.
    def fixed_divisions():
        f = HERE / "codegen" / "loop_invariant_divisors.goose"
        cfile = gendir / "loop_invariant_divisors-c.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail("fixed divisions C", out + err)
            return
        fixed = re.findall(r"!= GS_DIVU_NONE \? .*;$", cfile.read_text(), re.MULTILINE)
        fails = r"\(gs_divfail\([^)]*\), 0\)"
        arm = re.compile(rf" : (?:{fails}\);$|(?:\(GS_HAVE_U128 \? {fails} : )?GS_DIVQ\()")
        early = [x for x in fixed if not arm.search(x)]
        if early or not any("GS_DIVQ(" in x for x in fixed):
            r.fail("fixed divisions C", "\n".join(early) or "no plain division in an arm")
        else:
            r.ok("fixed divisions C")
    r.show_task(fixed_divisions)
    # A slice and a builder parameter are two C parameters each (spec C.3),
    # the slice's data pointer as `void *` (ParamFields).
    def member_params():
        f = HERE / "codegen" / "member_parameters.goose"
        cfile = gendir / "member_parameters-sig.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail(f"member parameters {f.name}", out + err)
            return
        sig = re.search(r"^static void walk_g\w*\(([^)]*)\) \{$", cfile.read_text(),
                        re.MULTILINE)
        want = (r"void \*\w+, int64_t \w+, gs_i64 \w+, gs_rhdr \*\w+, gs_stack \*\w+, "
                r"void \*\w+, int64_t \w+")
        if not sig or not re.fullmatch(want, sig[1]):
            r.fail(f"member parameters {f.name}",
                   f"walk's parameters: got {sig[1] if sig else None}")
        else:
            r.ok(f"member parameters {f.name}")
    r.show_task(member_params)
    # Both functions store a u32 link. Only set_narrow can cross from a
    # frame object's tail to its header. Check the emitted paths independently
    # of the addresses chosen when the programs run.
    def relative_store_c(f, fn, split):
        label = f"relative store in {f.stem}.{fn}"
        cfile = gendir / f"{f.stem}-store-check.c"
        code, out, err = r.goose("-O0", "-o", cfile, f)
        if code != 0:
            r.fail(label, out + err)
            return
        body = re.search(r"^static [^\n;]*\b" + fn + r"_g\w*\([^\n]*\) \{\n(.*?)^\}\n",
                         cfile.read_text(), re.MULTILINE | re.DOTALL)
        if not body or "gs_abort(GS_E_RELOFF" not in body[1]:
            r.fail(label, body[1] if body else f"missing {fn}")
        elif ("#if GS_STACK_RESERVE" in body[1]) == split or ("(uintptr_t)" in body[1]) != split:
            r.fail(label, body[1])
        else:
            r.ok(label)
    r.show_task(relative_store_c, HERE / "codegen" / "frame_relative_offsets.goose", "set_narrow", True)
    r.show_task(relative_store_c, HERE / "storage" / "relative_destination_results.goose", "make", False)
    # A large fixed variable at its only use is the callee's argument itself
    # (CodeGen::SingleUses, MovableArg); one read again, or read through a
    # reference or a deferred body, or used in a loop it is declared outside
    # of, is copied first. At -O0, which inlines nothing.
    def last_use_moves():
        f = HERE / "codegen" / "last_use_moves.goose"
        cfile = gendir / "last_use_moves-shapes.c"
        code, out, err = r.goose("-O0", "-o", cfile, f)
        if code != 0:
            r.fail(f"last-use moves {f.name}", out + err)
            return
        text = cfile.read_text()
        def given(fn, var):
            return re.search(rf"\b{fn}_g\(&\(\*{var}_g\)[,)]", text) is not None
        # ("spoil", "d") is pass_on's parameter handed on.
        moved = [("bump", "a"), ("spoil", "dl"), ("spoil", "d")]
        copied = [("bump", "b"), ("spoil", "c"), ("bump", "c"), ("spoil", "e"),
                  ("both", "h"), ("spoil", "j"), ("pass_on", "m"), ("read_after", "m"),
                  ("spoil", "n"), ("spoil", "q"), ("spoil", "w"), ("spoil", "ix"),
                  ("spoil", "px"), ("spoil", "sx"), ("spoil", "dx"), ("spoil2", "cx")]
        wrong = [f"{fn}({v}) not given" for fn, v in moved if not given(fn, v)]
        wrong += [f"{fn}({v}) given" for fn, v in copied if given(fn, v)]
        if wrong:
            r.fail(f"last-use moves {f.name}", ", ".join(wrong))
        else:
            r.ok(f"last-use moves {f.name}")
    r.show_task(last_use_moves)
    # Specializations whose C is the same but for the names of the functions
    # they call and the numbers of their long-distance returns are written
    # once (CodeGen::MergeSpecs): every function of the fixture but main and
    # triple is specialized twice (--specs), and has one C function, at -O0,
    # which inlines nothing, but for mapped, whose copies differ in a
    # constant and keep two. total's copies call triple, specialized once,
    # whose name stays in their text. ignore and discard, two functions
    # whose C is the same (checked, so that this is not vacuous), keep one
    # each, as only copies of one function merge. Each target number thrown
    # is one that a kept target catches, and only the kept targets' channels
    # are declared.
    def merged_specs():
        f = HERE / "codegen" / "merged_specs.goose"
        cfile = gendir / "merged_specs-merged.c"
        code, out, err = r.goose("-O0", "--specs", "-o", cfile, f)
        if code != 0:
            r.fail(f"merged specs {f.name}", out + err)
            return
        text = cfile.read_text()
        names = ["total", "ping", "pong", "reject", "check", "scan", "outer", "inner", "leaf",
                 "wide_sum", "doubled", "ignore", "discard"]
        specs = re.findall(r"^// spec \d+:[^\n]*\nfn (\w+)\(", out, re.MULTILINE)
        wrong = [f"{n}: {specs.count(n)} specializations, want {want}"
                 for n, want in [(n, 2) for n in names + ["mapped"]] + [("triple", 1)]
                 if specs.count(n) != want]
        for n, er, want in ([(n, "", 1) for n in names + ["triple"]] +
                            [("doubled", "_er", 1), ("mapped", "", 2)]):
            defs = re.findall(rf"^static [^\n;]*\b{n}_g(?:_\d+)?{er}\([^\n]*\) \{{$",
                              text, re.MULTILINE)
            if len(defs) != want:
                wrong.append(f"{n}{er}: {len(defs)} C functions, want {want}")
        # A function's parameters and body, without its name.
        def body(n):
            m = re.search(rf"^static [^\n;]*\b{n}_g(?:_\d+)?(\([^\n]*\) \{{\n.*?^\}})$",
                          text, re.MULTILINE | re.DOTALL)
            return m.group(1) if m else None
        if body("ignore") is None or body("ignore") != body("discard"):
            wrong.append("ignore and discard: not the same C, so keeping them apart tests nothing")
        caught = re.findall(r"\bgs_rf == (\d+)\)", text)
        thrown = set(re.findall(r"\bgs_rf = ([1-9]\d*);", text))
        declared = set(re.findall(r"^static GS_TLS [^\n]*\bgs_lret_(\d+)_0;$", text, re.MULTILINE))
        if len(caught) != 3 or len(set(caught)) != 3:
            wrong.append(f"targets caught: {caught}, want 3 distinct")
        if not thrown or not thrown <= set(caught) or declared != set(caught):
            wrong.append(f"thrown {sorted(thrown)}, caught {caught}, declared {sorted(declared)}")
        if wrong:
            r.fail(f"merged specs {f.name}", ", ".join(wrong))
        else:
            r.ok(f"merged specs {f.name}")
    r.show_task(merged_specs)
    # Root descriptors expose ordinary component metadata to top caching and
    # loop-view hoisting, even when Goose leaves the helper out of line.
    def root_owner_caches():
        cfile = gendir / "root_owner_caches-shapes.c"
        code, out, err = r.goose("-O0", "-o", cfile, HERE / "codegen" / "root_owner_caches.goose")
        if code != 0:
            r.fail("root owner caches", out + err)
            return
        text = cfile.read_text()
        def body(name):
            match = re.search(rf"^static [^\n;]*\b{name}_g\w*\([^\n]*\) \{{\n(.*?)^\}}\n",
                              text, re.MULTILINE | re.DOTALL)
            return match[1] if match else ""
        grow, summation = body("grow"), body("sum")
        prefix, _, loop = grow.partition("for (")
        cached = all(re.search(rf"uint8_t \*\w+ = .*\.{f}_g\.stk->top;", prefix)
                     and re.search(rf"int64_t \w+ = .*\.{f}_g\.hdr->len;", prefix)
                     for f in ("first", "second"))
        hoisted = all(s in summation.partition("for (")[0] for s in ("hdr->base", "hdr->len"))
        # All header reads/writes in grow's loop use the caches, and sum's
        # indexed load no longer goes through a descriptor or bounds check.
        growth_body = loop.partition("\n    }")[0]
        read_body = summation.partition("for (")[2].partition("\n    }")[0]
        if not cached or not hoisted or "hdr->" in growth_body or "hdr->" in read_body:
            r.fail("root owner caches", grow + summation)
        else:
            r.ok("root owner caches")
    r.show_task(root_owner_caches)
    def bulk_default_loops():
        cfile = gendir / "bulk-default-loops-shapes.c"
        code, out, err = r.goose("-O0", "-o", cfile, HERE / "codegen" / "bulk_default_loops.goose")
        if code != 0:
            r.fail("bulk default loops", out + err)
            return
        text = cfile.read_text()
        bodies = re.findall(r"^static [^\n;]*\b(?:grow|fill)_g\w*\([^\n]*\) \{\n(.*?)^\}\n",
                            text, re.MULTILINE | re.DOTALL)
        bulk = [b for b in bodies if "GS_MEMZERO" in b and "for (" not in b]
        effects = [b for b in bodies if "next_g" in b and "for (" in b]
        if len(bulk) != 4 or len(effects) != 2:
            r.fail("bulk default loops", "\n".join(bodies))
        else:
            r.ok("bulk default loops")
    r.show_task(bulk_default_loops)
    # Inlined helpers and chains of immutable root aliases keep one spelling
    # of each component. This caller remains out of line (multiple results).
    def root_alias_caches():
        cfile = gendir / "root_alias_caches-shapes.c"
        code, out, err = r.goose("-O2", "-o", cfile, HERE / "codegen" / "root_alias_caches.goose")
        if code != 0:
            r.fail("root alias caches", out + err)
            return
        text = cfile.read_text()
        match = re.search(r"^static [^\n;]*\bgrow_g\w*\([^\n]*\) \{\n(.*?)^\}\n",
                          text, re.MULTILINE | re.DOTALL)
        body = match[1] if match else ""
        prefix, _, loop = body.partition("for (")
        cached = all(re.search(rf"uint8_t \*\w+ = .*\.{f}_g\.stk->top;", prefix)
                     and re.search(rf"int64_t \w+ = .*\.{f}_g\.hdr->len;", prefix)
                     for f in ("first", "second"))
        # No aliases or metadata traffic in the inlined loop; bounds/runtime
        # checks elsewhere are unaffected by this representation change.
        loop = loop.partition("\n    }")[0]
        if not cached or "hdr->" in loop or "stk->" in loop or "State_g *" in loop:
            r.fail("root alias caches", body)
        else:
            r.ok("root alias caches")
    r.show_task(root_alias_caches)
    # A known owner survives out-of-line calls and recursive forwarding;
    # merged, mutable and local owners still use the descriptor interface.
    def root_call_identity():
        for opt in (0, 2):
            cfile = gendir / f"root_call_identity-O{opt}-shapes.c"
            code, out, err = r.goose(f"-O{opt}", "-o", cfile, HERE / "codegen" / "root_call_identity.goose")
            if code != 0:
                r.fail(f"root call identity O{opt}", out + err)
                continue
            text = cfile.read_text()
            def bodies(name):
                return re.findall(rf"^static [^\n;]*\b{name}_g\w*\([^\n]*\) \{{\n(.*?)^\}}\n",
                                  text, re.MULTILINE | re.DOTALL)
            direct = bodies("known") + bodies("descend")
            generic = bodies("shared") + bodies("shared_recursive") + bodies("dynamic")
            if (len(direct) < 2 or not all("gs_component_one_g_" in b and "hdr->" not in b for b in direct)
                    or len(generic) < 3 or not all("hdr->" in b for b in generic)):
                r.fail(f"root call identity O{opt}", "\n".join(direct + generic))
            else:
                r.ok(f"root call identity O{opt}")
    r.show_task(root_call_identity)
    def root_call_caches():
        cfile = gendir / "root_call_caches-shapes.c"
        code, out, err = r.goose("-O2", "-o", cfile, HERE / "codegen" / "root_call_caches.goose")
        if code != 0:
            r.fail("root call caches", out + err)
            return
        text = cfile.read_text()
        def body(name):
            match = re.search(rf"^static [^\n;]*\b{name}_g\w*\([^\n]*\) \{{\n(.*?)^\}}\n",
                              text, re.MULTILINE | re.DOTALL)
            return match[1] if match else ""
        ok = True
        for name in ("pair", "direct"):
            prefix, _, loop = body(name).partition("for (")
            ok &= len(re.findall(r"uint8_t \*\w+ = .*->top;", prefix)) == 1
            ok &= len(re.findall(r"int64_t \w+ = .*\.len;", prefix)) == 1
            ok &= "GS_GL" not in loop.partition("\n    }")[0]
        outer = body("outer")
        before, call, after = outer.partition(" = inner_g(")
        ok &= bool(call)
        for component in (0, 1):
            stack = rf"\(&GS_GL->gs_gstk_gs_component_state_g_{component}\)->top"
            length = rf"GS_GL->gs_component_state_g_{component}\.len"
            ok &= bool(re.search(stack + r" = \w+;", before) and re.search(length + r" = \w+;", before))
            ok &= bool(re.search(r"\w+ = " + stack + ";", after) and re.search(r"\w+ = " + length + ";", after))
        mixed = body("mixed").partition("for (")[2].partition("\n    }")[0]
        ok &= "gs_gstk_gs_component_state_g_0)->top" in mixed and ".stk->top" in mixed
        if ok:
            r.ok("root call caches")
        else:
            r.fail("root call caches", "\n".join(body(n) for n in ("pair", "outer", "mixed", "direct")))
    r.show_task(root_call_caches)
    # A root reference the callee only projects or forwards arrives as its
    # descriptor's members; one it returns, stores or captures, or that is
    # forwarded to such a callee, as the descriptor's address. So does one to
    # a root of more members than codegen's maxsplitmembers.
    def root_split_params():
        for opt in (0, 2):
            cfile = gendir / f"root_split_params-O{opt}-shapes.c"
            code, out, err = r.goose(f"-O{opt}", "-o", cfile, HERE / "codegen" / "root_split_params.goose")
            if code != 0:
                r.fail(f"root split params O{opt}", out + err)
                continue
            text = cfile.read_text()
            sigs = {m[1]: m[2] for m in re.finditer(r"^static [^\n;(]*\b(\w+?)_g(?:_\d+)?\(([^\n]*)\) \{$",
                                                    text, re.MULTILINE)}
            split = ("fill", "forward", "aliased", "deep")
            whole = ("via_same", "stored", "captured")
            ok = all(n in sigs and "_first_g_hdr" in sigs[n] and "r_S_g" not in sigs[n] for n in split)
            ok &= all(n in sigs and "r_S_g s_g" in sigs[n] and "_first_g_hdr" not in sigs[n] for n in whole)
            ok &= "_d_g_hdr" in sigs.get("eight", "") and "r_Eight_g" not in sigs["eight"]
            ok &= all("r_Nine_g w_g" in sigs.get(n, "") and "_a_g_hdr" not in sigs[n]
                      for n in ("nine", "nine_forward"))
            if ok:
                r.ok(f"root split params O{opt}")
            else:
                r.fail(f"root split params O{opt}", "\n".join(f"{n}: {s}" for n, s in sigs.items()))
    r.show_task(root_split_params)
    # Fields nothing can move are member stores, not stores through a
    # pointer taken first (StableDest).
    def member_stores():
        f = HERE / "codegen" / "member_stores.goose"
        cfile = gendir / "member_stores-c.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail(f"member stores {f.name}", out + err)
            return
        body = re.search(r"^static void store_links_g\w*\([^\n]*\) \{\n(.*?)^\}\n",
                         cfile.read_text(), re.MULTILINE | re.DOTALL)
        stores = body and all(re.search(rf"\)\.{fld}_g = ", body[1]) for fld in ("w", "prev"))
        if not stores or re.search(r"gs_f64 \*t\d+ = &", body[1]):
            r.fail(f"member stores {f.name}", body[1] if body else "no store_links in the C")
        else:
            r.ok(f"member stores {f.name}")
    r.show_task(member_stores)
    # A constant array of listed elements is static data at any length, and
    # a long fill keeps its runtime initialization (MAXSTATICELEMS), in a
    # static of its own outside the globals struct.
    def static_arrays():
        f = HERE / "codegen" / "const_global_folding.goose"
        cfile = gendir / "const_global_folding-static.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail(f"static arrays {f.name}", out + err)
            return
        text = cfile.read_text()
        listed = re.search(r"^static const a260_i64 LONG_g\w* = ", text, re.MULTILINE)
        filled = re.search(r"^static a300_i64 FILLED_g\w*;$", text, re.MULTILINE)
        nested = re.search(r"^static a32_a32_u32 GRID_g\w*;$", text, re.MULTILINE)
        if not listed or not filled or not nested or "GS_GL->FILLED_g" in text:
            r.fail(f"static arrays {f.name}", f"LONG static: {bool(listed)}, "
                   f"FILLED shared: {bool(filled)}, GRID shared: {bool(nested)}")
        else:
            r.ok(f"static arrays {f.name}")
    r.show_task(static_arrays)
    # A constant fill or string past MAXSTATICELEMS is a static of its own,
    # read in place by every worker rather than copied at spawn (§11.2).
    def shared_fills():
        f = HERE / "threads" / "thread_shared_fills.goose"
        cfile = gendir / "thread_shared_fills-shared.c"
        code, out, err = r.goose("-O1", "-o", cfile, f)
        if code != 0:
            r.fail(f"shared fills {f.name}", out + err)
            return
        text = cfile.read_text()
        bad = [n for n in ("TABLE", "ZEROS", "TEXT")
               if not re.search(rf"^static \w+ {n}_g\w*;$", text, re.MULTILINE) or
                  f"GS_GL->{n}_g" in text]
        if bad:
            r.fail(f"shared fills {f.name}", "copied or not static: " + ", ".join(bad))
        else:
            r.ok(f"shared fills {f.name}")
    r.show_task(shared_fills)

    # Every annotated regression, including the expected-abort cases. These
    # describe the O1 pass; O0/O2 execution checks semantics.
    r.section("bounds-check annotations")
    for f in tests:
        r.show(lambda f=f: fixtures[f].result().bce)

    # --- codegen: generate C, compile, run, compare ------------------------
    def native_skips():
        skipped = [name for f in tests for name in fixtures[f].result().nativeskips]
        if skipped:
            r.say(f"skip running {len(set(skipped))} audio, gfx, physics or ui test(s) (no "
                  f"layer for them, or no GPU device): " + ", ".join(sorted(set(skipped))))

    r.section("generated C, built and run at " + " and ".join(f"-O{ol}" for ol in r.levels))
    if not cc:
        r.show_later(r.say, "skip codegen run tests (no C compiler found or --nocgen)")
    for f in tests if cc else ():
        r.show(lambda f=f: fixtures[f].result().cgen)
    r.show_later(native_skips)
    if cc:
        for kind, title in (("dump", "dump-runtime programs"), ("debug", "GS_DEBUG programs")):
            r.section(title)
            for f in tests:
                r.show(lambda f=f, kind=kind: getattr(fixtures[f].result(), kind))

        r.section("compiler roots, runtime lifecycle and clang")

        # test/cc_bugs/README.md has an entry for every C compiler bug Goose
        # works around, and a comment "C compiler bug workaround [id]" marks
        # each place in the source that exists for one. An id without an
        # entry, a listed site without its comment or a listed test that is
        # gone means a workaround was added or taken out without its entry,
        # and the README says what has to hold before one goes. cl's switches
        # are in src/toolchain.h for the compiler and in scripts/toolchain.py
        # for this suite, and have to be the same list.
        def cc_bug_index():
            root = HERE.parent
            readme = (HERE / "cc_bugs" / "README.md").read_text(encoding="utf-8")
            entries = {m.group(1): m.group(2)
                       for m in re.finditer(r"^## ([a-z0-9-]+)\n(.*?)(?=^## |\Z)", readme, re.M | re.S)}
            tagged = {}     # id -> the files with its comment
            for d in ("src", "scripts", "stdlib"):
                for p in sorted((root / d).rglob("*")):
                    # runtime_inline.h is src/runtime's text again.
                    if p.suffix not in (".h", ".cpp", ".py", ".goose") or p.name == "runtime_inline.h":
                        continue
                    text = p.read_text(encoding="utf-8", errors="replace")
                    for i in re.findall(r"C compiler bug workaround \[([a-z0-9-]+)\]", text):
                        tagged.setdefault(i, set()).add(p.relative_to(root).as_posix())
            problems = []

            def field(body, name):
                m = re.search(rf"^- \*\*{name}:\*\*(.*?)(?=^- \*\*|\Z)", body, re.M | re.S)
                return re.findall(r"`([^`]+)`", m.group(1)) if m else []

            for i, files in sorted(tagged.items()):
                if i not in entries:
                    problems.append(f"[{i}] in {', '.join(sorted(files))} has no entry")
            for i, body in sorted(entries.items()):
                sites = field(body, "Sites")
                if not sites:
                    problems.append(f"[{i}] lists no site")
                for f in sites:
                    if f not in tagged.get(i, ()):
                        problems.append(f"[{i}] lists {f}, which has no comment "
                                        f"\"C compiler bug workaround [{i}]\"")
                for f in sorted(tagged.get(i, set()) - set(sites)):
                    problems.append(f"[{i}] is in {f}, which its entry does not list")
                for f in field(body, "Test"):
                    if f.startswith("test/") and not (root / f).exists():
                        problems.append(f"[{i}] names the test {f}, which does not exist")
            switches = [re.findall(r'"(/d2[A-Za-z0-9-]+)"', (root / f).read_text(encoding="utf-8"))
                        for f in ("src/toolchain.h", "scripts/toolchain.py")]
            if switches[0] != switches[1]:
                problems.append(f"src/toolchain.h passes cl {switches[0]} and scripts/toolchain.py {switches[1]}")
            if problems:
                r.fail("cc bug index", "test/cc_bugs/README.md and the source disagree:\n  " +
                       "\n  ".join(problems))
            else:
                r.ok(f"cc bug index ({len(entries)} entries, {sum(len(v) for v in tagged.values())} sites)")

        r.show_task(cc_bug_index)

        # Algebraic properties of the compiler's root domain are easier to
        # exhaust over small abstract states than to express in Goose, and
        # its containers to compare with the standard ones directly.
        def compiler_unit(name, sources=(), flags=()):
            out_exe = gendir / f"{name}{tc.EXE_SUFFIX}"
            ok, log = cc.compile([HERE / f"{name}.cpp", *sources], out_exe, cpp=True,
                                 opt=2 if args.profile == "baseline" else 1,
                                 extra=[*extra, *flags], log=gendir / f"{name}.cc.log")
            if not ok:
                r.fail(f"compiler-cc {name}", log)
            else:
                code, out, err = tc.run_capture([out_exe])
                if code != 0 or tc.sanitizer_failure(err):
                    r.fail(f"compiler {name}", out + err)
                else:
                    r.ok(f"compiler {name}")
        for name in ("compiler_roots", "compiler_containers"):
            r.show_task(compiler_unit, name)
        r.show_task(compiler_unit, "compiler_process",
                    [HERE.parent / "src" / name for name in ("process.cpp", "progress.cpp")],
                    [("/I" if cc.style == "msvc" else "-I") +
                     str(HERE.parent / "third_party" / "subprocess")])

        # Direct runtime lifecycle checks use small region limits and allocator
        # instrumentation that cannot be expressed by a Goose program. Keep
        # these focused native tests in both profiles.
        def runtime_lifecycle(name, directory):
            src = HERE / directory / f"{name}.c"
            out_exe = gendir / f"{name}{tc.EXE_SUFFIX}"
            ok, log = cc.compile(src, out_exe, opt=2 if args.profile == "baseline" else 1,
                                 extra=extra, strict_decls=True,
                                 log=gendir / f"{name}.cc.log")
            if not ok:
                r.fail(f"runtime-cc {name}", log)
            else:
                out = r.run_expected([out_exe], name, name)
                if out is not None and r.check_stdout(name, name, out):
                    r.ok(f"runtime {name}")
        r.show_task(runtime_lifecycle, "runtime_threads_lifecycle", "threads")
        r.show_task(runtime_lifecycle, "runtime_trim_memory", "runtime")

        # Library builds' C hosts, each built with the C the compiler writes for
        # its program (--header). host_exit's ends the program with goose_exit
        # and starts it again over fresh globals and queues, and ending it
        # while a worker still runs is a runtime error. export's and
        # bce_export_entry's call the exports' wrappers, which only a C host
        # may (§7.11).
        def host_program(sub, stem, hostc, runs):
            src = HERE / sub / f"{stem}.goose"
            cfile = gendir / f"{stem}.c"
            code, out, err = r.goose("-O1", "--header", gendir / f"{stem}.h", "-o", cfile, src)
            if code != 0:
                r.fail(f"host cgen {stem}.goose", out + err)
                return
            # Beside the header it includes.
            host = gendir / f"{stem}_main.c"
            shutil.copyfile(HERE / sub / hostc, host)
            out_exe = gendir / f"{stem}{tc.EXE_SUFFIX}"
            ok, log = cc.compile([host, cfile], out_exe, opt=1, extra=extra, strict_decls=True,
                                 runtime=r.runtime, log=gendir / f"{stem}.cc.log")
            if not ok:
                r.fail(f"host cc {stem}", "\n".join(log.splitlines()[:8]))
                return
            for name, argv in runs:
                out = r.run_expected([out_exe] + argv, name, name)
                if out is not None and r.check_stdout(name, name, out):
                    r.ok(f"host {name}")
        r.show_task(host_program, "threads", "host_exit", "host_exit.c",
                    (("host_exit_c", []), ("host_exit_live", ["live"])))
        r.show_task(host_program, "codegen", "export", "export_host.c",
                    (("export_host", []), ("export_host_early", ["early"])))
        r.show_task(host_program, "optimizer", "bce_export_entry", "bce_export_entry_host.c",
                    (("bce_export_entry_host", []),))

        # The same coverage test through clang, release and debug. A compiler
        # that accepts more C than the standard does is not what checks the
        # generated C is actually valid: a call to a function defined only in
        # debug builds compiled silently under MSVC and broke every clang
        # release build.
        def clang_codegen():
            src = gendir / "cgclang.c"
            code, out, err = r.goose("-O2", "-o", src, HERE / "codegen" / "codegen_exec.goose")
            if code != 0:
                r.fail("cgen-clang codegen_exec.goose", out + err)
                return
            for label in ("release", "debug"):
                out_exe = gendir / f"cgclang-{label}{tc.EXE_SUFFIX}"
                ok, log = clang.compile(src, out_exe, opt=1, warn="off", strict_decls=True,
                                        defines=["GS_DEBUG=1"] if label == "debug" else [],
                                        runtime=r.runtime, log=gendir / f"cgclang-{label}.log")
                if not ok:
                    r.fail(f"cgen-clang-{label} codegen_exec.goose",
                           "\n".join(log.splitlines()[:8]))
                    continue
                out = r.run_expected([out_exe], "codegen_exec", f"clang-{label} codegen_exec.goose")
                if out is not None and r.check_stdout("codegen_exec", f"clang-{label}", out):
                    r.ok(f"cgen-clang-{label} codegen_exec.goose")
        # The versions of the simd functions (spec §7.12) exist only where
        # clang builds for x86-64: each level the C may be built for runs
        # here, at -O2 so the loops vectorize, and has to print what the
        # baseline does. On a CPU without AVX-512 or AVX2 the higher builds
        # run the highest version it has, which is still a version.
        # simd_versions.goose covers the language's side; the stdlib fixtures
        # check the library's simd functions, as clang builds them.
        def clang_simd_versions(ctext):
            # Every simd function keeps its versions, the single-use ones the
            # optimizer would otherwise inline and the element-run twin too.
            # The generic total has two specializations, numbered.
            missing = [f for f in ("caesar_g", "checksum_g", "muladd_g", "squares_g", "minmax_g",
                                   "biased_g", "fib_g", "sum3_g", "squares_g_er")
                       if f"{f}_simd1(" not in ctext or f"{f}_simd2(" not in ctext]
            if len(set(re.findall(r"\b(total_g_\d+)_simd[12]\(", ctext))) != 2:
                missing.append("total_g")
            return missing

        def clang_simd_named(*names):
            # A C name may carry a specialization's number after the module's.
            def missing(ctext):
                return [f for f in names
                        if not re.search(rf"\b{f}_g\d+(_\d+)?_simd1\(", ctext)
                        or not re.search(rf"\b{f}_g\d+(_\d+)?_simd2\(", ctext)]
            return missing

        def clang_simd(name, path, versions):
            src = gendir / f"simdclang-{name}.c"
            code, out, err = r.goose("-O2", "-o", src, path)
            if code != 0:
                r.fail(f"simd-clang {name}.goose", out + err)
                return
            missing = versions(src.read_text(encoding="utf-8"))
            if missing:
                r.fail(f"simd-clang {name}.goose", f"no simd versions of {', '.join(missing)}")
                return
            for level in ("2", "1", "0"):
                label = f"simd{level}"
                out_exe = gendir / f"simdclang-{name}-{level}{tc.EXE_SUFFIX}"
                ok, log = clang.compile(src, out_exe, opt=2, warn="off", strict_decls=True,
                                        defines=[f"GS_SIMD={level}"], runtime=r.runtime,
                                        log=gendir / f"simdclang-{name}-{level}.log")
                if not ok:
                    r.fail(f"{label}-clang {name}.goose", "\n".join(log.splitlines()[:8]))
                    continue
                out = r.run_expected([out_exe], name, f"clang-{label} {name}.goose")
                if out is not None and r.check_stdout(name, f"clang-{label}", out):
                    r.ok(f"{label}-clang {name}.goose")
        # math's mul_add is the one result a simd function's versions may give
        # differently from its baseline (spec §7.12): rounded once where the
        # code is built for FMA. Built by clang at each level, a plain
        # function rounds as the target does (once on arm64, twice on a plain
        # x86-64 build) and the simd function's versions round once, which on
        # x86-64 a CPU with AVX2 and FMA runs at levels 1 and 2. Where the CPU
        # can't be asked, levels 1 and 2 may give either.
        def host_fma():
            if tc.IS_WINDOWS:
                try:
                    import ctypes
                    # PF_AVX2_INSTRUCTIONS_AVAILABLE; every CPU with AVX2
                    # this runs on has FMA.
                    return bool(ctypes.windll.kernel32.IsProcessorFeaturePresent(40))
                except (AttributeError, OSError):
                    return None
            if sys.platform.startswith("linux"):
                try:
                    flags = set()
                    for line in open("/proc/cpuinfo", encoding="utf-8"):
                        if line.startswith("flags"):
                            flags.update(line.split(":", 1)[1].split())
                            break
                    return "avx2" in flags and "fma" in flags
                except OSError:
                    return None
            return None

        def clang_mul_add():
            name = "simd_mul_add"
            arm = platform.machine().lower() in ("arm64", "aarch64")
            fma = host_fma()
            # The program reports five calls: a plain function's, then in a
            # simd function a direct call, an inline helper's, a plain
            # helper's and one through a function value. At Goose -O2 the
            # helpers are inlined (the plain one may or may not be); at -O0
            # nothing is, and both keep the plain function's rounding.
            for gopt in ("-O2", "-O0"):
                tag = gopt[1:].lower()
                src = gendir / f"muladdclang-{tag}.c"
                code, out, err = r.goose(gopt, "-o", src, HERE / "codegen" / f"{name}.goose")
                if code != 0:
                    r.fail(f"mul_add-clang{gopt} {name}.goose", out + err)
                    continue
                ctext = src.read_text(encoding="utf-8")
                if not re.search(r"#define GS_MUL_ADD_MODE fused\nGS_SIMD_TARGET1 static [^\n]*"
                                 r"\bdirect_g\w*_simd1\(", ctext):
                    r.fail(f"mul_add-clang{gopt} {name}.goose", "no fused mode around the AVX2 version")
                    continue
                for level in ("2", "1", "0"):
                    label = f"mul_add-simd{level}-clang{gopt} {name}.goose"
                    out_exe = gendir / f"muladdclang-{tag}-{level}{tc.EXE_SUFFIX}"
                    ok, log = clang.compile(src, out_exe, opt=2, warn="off", strict_decls=True,
                                            defines=[f"GS_SIMD={level}"], runtime=r.runtime,
                                            log=gendir / f"muladdclang-{tag}-{level}.log")
                    if not ok:
                        r.fail(label, "\n".join(log.splitlines()[:8]))
                        continue
                    out = r.check_run(name, label, *tc.run_capture([out_exe, "modes"]))
                    if out is None:
                        continue
                    lines = joined(out).splitlines()
                    got = lines[-1].split() if lines else []
                    plain = {"fused" if arm else "separate"}
                    simd = ({"fused"} if arm else {"separate"} if level == "0" else
                            {"fused", "separate"} if fma is None else {"fused" if fma else "separate"})
                    inlined = simd if gopt == "-O2" else plain
                    want = [plain, simd, inlined, simd | plain if gopt == "-O2" else plain, simd]
                    if len(lines) != 2 or lines[0] != "true" or len(got) != len(want) or                             any(g not in w for g, w in zip(got, want)):
                        r.fail(label, f"got {out!r}; want " +
                               " ".join("|".join(sorted(w)) for w in want))
                    else:
                        r.ok(label)

        # Elementwise float arithmetic as one vector operation (GS_VEC,
        # runtime.h): vec_elemwise's struct and array shapes are computed
        # through each of the six vector types where the compiler has vector
        # extensions, and nothing else is. Built by clang with GS_VEC on and
        # off, both print the member-by-member results.
        def clang_vec():
            name = "vec_elemwise"
            src = gendir / "vecclang.c"
            code, out, err = r.goose("-O2", "-o", src, HERE / "codegen" / f"{name}.goose")
            if code != 0:
                r.fail(f"vec-clang {name}.goose", out + err)
                return
            ctext = src.read_text(encoding="utf-8")
            missing = [v for v in ("gs_vf64_2", "gs_vf64_4", "gs_vf64_8", "gs_vf32_4", "gs_vf32_8", "gs_vf32_16")
                       if f"GS_VST({v}," not in ctext]
            if missing:
                r.fail(f"vec-clang {name}.goose", f"no vector operations on {', '.join(missing)}")
                return
            # The generated code's tests are indented; runtime.h's are not.
            opens = len(re.findall(r"^\s+#if GS_VEC$", ctext, re.M))
            elses = len(re.findall(r"^\s+#else$", ctext, re.M))
            if opens == 0 or opens > elses:
                r.fail(f"vec-clang {name}.goose", f"{opens} vector operations, {elses} member-by-member ones")
                return
            for on in ("1", "0"):
                label = f"vec{on}"
                out_exe = gendir / f"vecclang-{on}{tc.EXE_SUFFIX}"
                ok, log = clang.compile(src, out_exe, opt=2, warn="off", strict_decls=True,
                                        defines=[f"GS_VEC={on}"], runtime=r.runtime,
                                        log=gendir / f"vecclang-{on}.log")
                if not ok:
                    r.fail(f"{label}-clang {name}.goose", "\n".join(log.splitlines()[:8]))
                    continue
                out = r.run_expected([out_exe], name, f"clang-{label} {name}.goose")
                if out is not None and r.check_stdout(name, f"clang-{label}", out):
                    r.ok(f"{label}-clang {name}.goose")

        # Whether this machine runs AVX-512 code (F, BW, DQ and VL, the level
        # a lowered `simd for` counts 512-bit lanes at); None where unknown.
        def host_avx512():
            if tc.IS_WINDOWS:
                try:
                    import ctypes
                    # PF_AVX512F_INSTRUCTIONS_AVAILABLE; the CPUs with it this
                    # runs on have the other three.
                    return bool(ctypes.windll.kernel32.IsProcessorFeaturePresent(41))
                except (AttributeError, OSError):
                    return None
            if sys.platform.startswith("linux"):
                try:
                    for line in open("/proc/cpuinfo", encoding="utf-8"):
                        if line.startswith("flags"):
                            flags = set(line.split(":", 1)[1].split())
                            return {"avx512f", "avx512bw", "avx512dq", "avx512vl"} <= flags
                except OSError:
                    return None
            return None

        # A `simd for` body lowered to lanes and masks (codegen_spmd.h): each
        # spmd_* fixture, built by clang with the lane layer off, which runs
        # the scalar loop, and on, at the baseline's lane count and, where
        # this machine runs them, AVX2's and AVX-512's, prints the same bytes
        # and aborts with the same message. The layer is clang's vector
        # extensions and, with GS_SPMD_INTRIN=1, the x86 intrinsics that are
        # MSVC's, which cl builds at the same levels (ccx, a cl).
        #
        # A function with a `simd for` has a version per level above the one
        # its C is built for and picks one at run time (spec 11.3), so each
        # of those builds caps the versions at its own level (GS_SIMD) and
        # runs that level's lanes whatever the machine has. The build after
        # them is the default one, whose functions choose.
        #
        # A loop with a reduction runs in lanes only where they were measured
        # to pay (Spmd::When), by the compiler and the level: here everywhere.
        def clang_spmd(f, ccx=None):
            ccx = ccx or clang
            who = "msvc" if ccx is not clang else "clang"
            name = f.stem
            src = gendir / f"spmd{who}-{name}.c"
            code, out, err = r.goose("-O2", "-o", src, f, env=dict(os.environ, GOOSE_SPMD_SUMS="1"))
            if code != 0:
                r.fail(f"spmd-{who} {name}.goose", out + err)
                return
            if not re.search(r"^\s+#if GS_SPMD$", src.read_text(encoding="utf-8"), re.M):
                r.fail(f"spmd-{who} {name}.goose", "no simd for was lowered")
                return
            x86 = platform.machine().lower() in ("x86_64", "amd64")
            msvc = ccx.style == "msvc"
            levels = [("", [], ["GS_SIMD=0"])]
            if x86 and host_fma():
                levels.append(("-avx2", ["/arch:AVX2"] if msvc else ["-mavx2", "-mfma"],
                               ["GS_SIMD=1"]))
            if x86 and host_avx512():
                levels.append(("-avx512", ["/arch:AVX512"] if msvc else
                               ["-mavx512f", "-mavx512bw", "-mavx512dq", "-mavx512vl", "-mfma"], []))
            if x86:
                levels.append(("-versions", [], []))
            layers = [("0", ["GS_SPMD=0"]), ("1", ["GS_SPMD=1"])]
            if x86 and who == "clang":
                layers.append(("x", ["GS_SPMD_INTRIN=1"]))
            for tag, flags, cap in levels:
                for on, defines in layers:
                    # MSVC has versions of lowered loops alone.
                    if tag == "-versions" and on == "0" and msvc:
                        continue
                    label = f"spmd{on}{tag}"
                    out_exe = gendir / f"spmd{who}-{name}{tag}-{on}{tc.EXE_SUFFIX}"
                    ok, log = ccx.compile(src, out_exe, opt=2, warn="off", strict_decls=True,
                                          defines=defines + cap, extra=flags, runtime=r.runtime,
                                          log=gendir / f"spmd{who}-{name}{tag}-{on}.log")
                    if not ok:
                        r.fail(f"{label}-{who} {name}.goose", "\n".join(log.splitlines()[:8]))
                        continue
                    out = r.run_expected([out_exe], name, f"{who}-{label} {name}.goose")
                    if out is not None and r.check_stdout(name, f"{who}-{label}", out):
                        r.ok(f"{label}-{who} {name}.goose")

        # The lane layer's x86 intrinsics (src/runtime/runtime_lanes.h): the
        # header is what scripts/gen_spmd_intrin.py writes, and it has every
        # operation of runtime.h's lane layer at every type, unit and level,
        # so that no program a lowering writes fails to build under MSVC.
        def lanes_vocab():
            gen = HERE.parent / "scripts" / "gen_spmd_intrin.py"
            for flag in ("--check", "--vocab"):
                code, out, err = tc.run_capture([sys.executable, str(gen), flag])
                if code != 0:
                    r.fail(f"lanes {flag}", (out + err)[-3000:])
                    return
            r.ok("lanes header and vocabulary")

        # A function has a version per instruction set wherever its C holds
        # a `simd for` (spec 11.3), with no `simd fn` in the program: a
        # plain fn, a coro fn, a recursive fn and the body of a `par for`
        # around the loop, each under the test that says which C compilers
        # build it (GS_SIMD_VERSION, runtime.h, of whether the function is a
        # simd fn and whether a loop of its was lowered to lanes): a lowered
        # loop's for all of them, and those of a loop left to the C
        # compiler's vectorizer for the ones with a target attribute. A
        # function that only forks the `par for` has none. The fixture's
        # runs are clang_spmd's, as for every spmd_* one.
        def simd_for_versions():
            name = "spmd_auto_versions"
            src = gendir / f"{name}-shape.c"
            code, out, err = r.goose("-O2", "-o", src, HERE / "codegen" / f"{name}.goose")
            if code != 0:
                r.fail(f"simd for versions {name}.goose", out + err)
                return
            ctext = src.read_text(encoding="utf-8")

            def versions(lowered, fn):
                return all(re.search(rf"^#if GS_SIMD_VERSION\({lv}, 0, {lowered}\)\n#undef GS_VBITS\n"
                                     rf"#define GS_VBITS {bits}\n"
                                     rf"#undef GS_MUL_ADD_MODE\n#define GS_MUL_ADD_MODE fused\n"
                                     rf"GS_SIMD_TARGET{lv} static \w+ {fn}_simd{lv}\(", ctext, re.M)
                           for lv, bits in ((1, 256), (2, 512)))
            wrong = [fn for lowered, fn in ((1, "orbit_g"), (1, "grid_par_g"), (1, "scaled_g"),
                                            (1, "halves_g"), (1, r"\w+_par_g\w*"), (0, "picked_g"))
                     if not versions(lowered, fn)]
            if not re.search(r"^static void grid_g\(", ctext, re.M) or "grid_g_simd" in ctext:
                wrong.append("grid_g (one function, no versions)")
            if wrong:
                r.fail(f"simd for versions {name}.goose", f"not as expected: {', '.join(wrong)}")
            else:
                r.ok(f"simd for versions {name}.goose")

        # Where the lanes run a loop with a reduction (Spmd::When): what the
        # report says of it and the condition its C is under.
        def simd_for_reductions():
            name = "spmd_reduce_where"
            src = gendir / f"{name}.c"
            code, out, err = r.goose("-O2", "--simd-report", "-o", src, HERE / "codegen" / f"{name}.goose")
            if code != 0:
                r.fail(f"simd for reductions {name}.goose", out + err)
                return
            got = [re.sub(r"^.*?:(\d+): simd for: ", r"\1: ", line) for line in (out + err).splitlines()
                   if ": simd for: " in line and "simd for: lowered" not in line]
            got += sorted({line.strip() for line in src.read_text(encoding="utf-8").splitlines()
                           if line.strip().startswith("#if GS_SPMD && GS_VBITS")})
            want = (HERE / "expected" / f"{name}.report").read_text(encoding="utf-8").splitlines()
            if got != want:
                r.fail(f"simd for reductions {name}.goose", "\n".join(got))
            else:
                r.ok(f"simd for reductions {name}.goose")

        r.show_task(lanes_vocab)
        r.show_task(simd_for_versions)
        r.show_task(simd_for_reductions)
        if args.profile == "sanitize":
            pass  # The full generated-C suite already ran through Clang.
        elif not clang:
            r.show_later(r.say, "skip cgen-clang (no clang found)")
        else:
            r.show_task(clang_codegen)
            r.show_task(clang_simd, "simd_versions", HERE / "codegen" / "simd_versions.goose",
                        clang_simd_versions)
            r.show_task(clang_simd, "stdlib_base64", HERE / "stdlib" / "stdlib_base64.goose",
                        clang_simd_named("base64_encode", "base64_decode",
                                         "base64_encode_url", "base64_decode_url"))
            r.show_task(clang_mul_add)
            r.show_task(clang_vec)
            # C compiler bug [clang-uniform-division] (test/cc_bugs/README.md):
            # the AVX-512 versions are where clang vectorizes these loops.
            r.show_task(clang_simd, "simd_uniform_divisor", HERE / "codegen" / "simd_uniform_divisor.goose",
                        lambda ctext: [f for f in ("rem_under_if_g", "rem_after_continue_g", "quotient_g")
                                       if f"{f}_simd1(" not in ctext or f"{f}_simd2(" not in ctext])
            for f in sorted((HERE / "codegen").glob("spmd_*.goose")):
                r.show_task(clang_spmd, f)
        if cc and cc.style == "msvc" and cc.name != "clang" and args.profile != "sanitize":
            for f in sorted((HERE / "codegen").glob("spmd_*.goose")):
                r.show_task(clang_spmd, f, cc)

    r.section("driver, diagnostics and language server")

    def driver_verbs():
        """The verb forms of the command line against the flag forms they
        stand for: `goose run`, `goose check` and `goose version`, the help, a
        mistyped command, --color, --stats, the completion scripts and the
        man page."""
        probe = gendir / "verbs.goose"
        tc.write_text(probe, 'fn main() { print("verbs"); }\n')
        checks = []
        if jit:
            code, out, err = tc.run_capture([exe, "run", probe])
            checks.append(("run", code == 0 and out.strip() == "verbs", out + err))
        code, out, err = tc.run_capture([exe, "check", probe])
        checks.append(("check", code == 0 and not out and not err, out + err))
        # A standard library can store a byte view that escapes into user code.
        lib = gendir / "view_stdlib"
        lib.mkdir(exist_ok=True)
        tc.write_text(lib / "std.goose", """struct View { bytes: const u8[:] }
var shared = View { "abcdefgh" };
fn put(x: const i64[:]) { shared.bytes = bytes_of(x); }
""")
        use = gendir / "view_user.goose"
        tc.write_text(use, """import std;
var b: i64[>..] = [1, 2, 3, 4];
fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[o.len - 1 - i]; }
}
fn go() { let v = shared; mix(v.bytes, b[..]); }
fn main() { go(); put(b[..]); go(); print(b); }
""")
        code, out, err = tc.run_capture([exe, "check", "--stdlib", lib, use])
        checks.append(("--stdlib escaping byte view", code == 1 and "s may alias parameter o" in err,
                       out + err))
        # A mode that stops before C emission has no native build to run.
        for flag in ("--tokens", "--parse", "--dump", "--dump-docs", "--check"):
            code, out, err = tc.run_capture([exe, "build", "--cc", "no-such-compiler", flag, probe])
            checks.append((f"build {flag}", code == 0 and not err, out + err))
        # A large write can fail immediately; a short dump may fail only on close.
        for flag, tail, marker in [("--emit-runtime", [], "GS_RUNTIME_OBJECT"),
                                   ("--dump-file", [probe], 'print("verbs")')]:
            dest = gendir / (flag[2:] + ".txt")
            command = [exe, "check", flag] if tail else [exe, flag]
            code, out, err = tc.run_capture([*command, dest, *tail])
            checks.append((flag, code == 0 and dest.is_file() and
                           marker in dest.read_text(encoding="utf-8"), out + err))
            if Path("/dev/full").is_char_device():
                code, out, err = tc.run_capture([*command, "/dev/full", *tail])
                checks.append((f"{flag} write failure", code == 1 and "cannot write" in err
                               and "/dev/full" in err and "wrote " not in out, out + err))
        byteprobe = gendir / "dump_bytes.goose"
        literal = r'"\xffé\x80\xe2\x82"'
        tc.write_text(byteprobe, 'fn main() { print(' + literal + '); }\n')
        code, out, err = tc.run_capture([exe, "--dump", byteprobe])
        checks.append(("--dump byte escapes", code == 0 and literal in out, out + err))
        code, out, err = tc.run_capture([exe, "check", "--stats", probe])
        checks.append(("check --stats", code == 0 and "typechecked ok" in out + err and
                       "verbs" not in out, out + err))
        code, out, err = tc.run_capture([exe, "run", "-o", str(gendir / "verbs.c"), probe])
        checks.append(("run -o (refused)", code != 0 and "takes no -o" in err, out + err))
        for prefix in ([], ["run"]):
            code, out, err = tc.run_capture([exe, *prefix, "--dry-run", probe])
            checks.append((" ".join([*prefix, "--dry-run (refused)"]),
                           code == 1 and not out and "option of goose build" in err, out + err))
        version = re.compile(r"goose \S+ \(runtime [0-9a-f]{12}\)\s*$")
        code, out, err = tc.run_capture([exe, "version"])
        checks.append(("version", code == 0 and version.match(out) is not None, out + err))
        code, out2, err = tc.run_capture([exe, "--version"])
        checks.append(("--version", code == 0 and out2 == out, out2 + err))
        # A word that is no command, option or file is a mistyped command.
        code, out, err = tc.run_capture([exe, "biuld", str(probe)])
        checks.append(("a mistyped command", code == 1 and "unknown command biuld" in err and
                       "did you mean build?" in err, out + err))
        code, out, err = tc.run_capture([exe, "nosuch.goose"])
        checks.append(("a missing file", code == 1 and "cannot open file" in err, out + err))
        # --color always colors an error, and NO_COLOR, or output that is no
        # terminal, colors nothing.
        bad = gendir / "verbs_bad.goose"
        tc.write_text(bad, "fn main() {\n    let y = (;\n}\n")
        code, out, err = tc.run_capture([exe, "check", "--color", "always", bad])
        checks.append(("--color always", code == 1 and "\x1b[1;31merror: \x1b[0m" in err and
                       "\x1b[1;32m^\x1b[0m" in err, repr(err)))
        code, out, err = tc.run_capture([exe, "check", bad])
        checks.append(("no color off a terminal", code == 1 and "\x1b" not in err and
                       "error: expression expected" in err, repr(err)))
        nocolor = subprocess.run([str(exe), "check", bad], capture_output=True,
                                 env=dict(os.environ, NO_COLOR="1", CLICOLOR_FORCE="1"))
        checks.append(("NO_COLOR", b"\x1b" not in nocolor.stderr, repr(nocolor.stderr)))
        forced = subprocess.run([str(exe), "check", bad], capture_output=True,
                                env={k: v for k, v in dict(os.environ, CLICOLOR_FORCE="1").items()
                                     if k != "NO_COLOR"})
        checks.append(("CLICOLOR_FORCE", b"\x1b[1;31m" in forced.stderr, repr(forced.stderr)))
        code, out, err = tc.run_capture([exe, "check", "--color", "sometimes", probe])
        checks.append(("--color sometimes (refused)", code == 1 and "auto, always or never" in err,
                       out + err))
        # The completion scripts, from the help: each names every command,
        # and bash's, run, completes a command, an option and a file.
        for shell in ["bash", "zsh", "fish", "powershell"]:
            code, out, err = tc.run_capture([exe, "completion", shell])
            # fish names a long option without its dashes.
            names = ["-l debug", "-l check"] if shell == "fish" else ["--debug", "--check"]
            checks.append((f"completion {shell}", code == 0 and
                           all(v in out for v in ["build", "doc", "format", ".goose", *names]),
                           out[:400] + err))
            if shell in ("bash", "zsh") and shutil.which(shell) and os.name != "nt":
                script = gendir / f"completion.{shell}"
                tc.write_text(script, out)
                if shell == "bash":
                    probe_dir = gendir / "completion_probe"
                    probe_dir.mkdir(parents=True, exist_ok=True)
                    for name in ("complete_me.goose", "spaced file.goose", "literal[ab].goose",
                                 "literala.goose", "spaced file.txt"):
                        (probe_dir / name).touch()
                    (probe_dir / "spaced dir").mkdir(exist_ok=True)
                    probe_sh = ('source "$1"; t() { COMP_WORDS=("$@"); '
                                'COMP_CWORD=$(( ${#COMP_WORDS[@]} - 1 )); COMPREPLY=(); _goose; '
                                'printf "%s\\n" "${COMPREPLY[@]}"; }; '
                                't goose bu; t goose build --dr; t goose complete_m; '
                                't goose run "spaced f"; t goose run "spaced d"; t goose run "literal["')
                    r2 = subprocess.run(["bash", "-c", probe_sh, "_", str(script)], capture_output=True,
                                        text=True, cwd=probe_dir)
                    lines = r2.stdout.splitlines()
                    checks.append(("completion bash, run", r2.returncode == 0 and lines == [
                        "build", "--dry-run", "complete_me.goose", "spaced file.goose", "spaced dir",
                        "literal[ab].goose"], r2.stdout + r2.stderr))
                else:
                    r2 = subprocess.run(["zsh", "-n", str(script)], capture_output=True, text=True)
                    checks.append(("completion zsh parses", r2.returncode == 0, r2.stderr))
        code, out, err = tc.run_capture([exe, "completion", "tcsh"])
        checks.append(("completion tcsh (refused)", code == 1 and "bash, zsh, fish or powershell" in err,
                       out + err))
        # The man page holds every command's help.
        code, man, err = tc.run_capture([exe, "help", "--man"])
        checks.append(("help --man", code == 0 and man.startswith(".TH GOOSE 1") and
                       all(f".SS {v}\n" in man for v in ["run", "build", "doc", "format", "completion"]),
                       man[:400] + err))
        if shutil.which("groff") and os.name != "nt":
            page = gendir / "goose.1"
            tc.write_text(page, man)
            r2 = subprocess.run(["groff", "-man", "-ww", "-z", str(page)], capture_output=True, text=True)
            checks.append(("help --man is a man page groff reads without warnings",
                           r2.returncode == 0 and not r2.stderr, r2.stderr))
        # Less than a page or two of data stack is no reservation to run on.
        code, out, err = tc.run_capture([exe, "check", "--stack-reserve", "5000", probe])
        checks.append(("check --stack-reserve 5000 (refused)",
                       code == 1 and "from 64 KB" in err, out + err))
        # --no-bce warns that the program's checkfree functions go unverified,
        # and not about the standard library's.
        nobce = gendir / "verbs_nobce.goose"
        tc.write_text(nobce, "import std;\nfn main() { print(min(1, 2)); }\n")
        code, out, err = tc.run_capture([exe, "check", "--no-bce", nobce])
        checks.append(("check --no-bce, std's checkfree", code == 0 and not out and not err, out + err))
        tc.write_text(nobce, "import std;\ncheckfree fn f(x: i64) -> i64 { min(x, 2) }\n"
                             "fn main() { print(f(1)); }\n")
        code, out, err = tc.run_capture([exe, "check", "--no-bce", nobce])
        checks.append(("check --no-bce, a checkfree fn", code == 0 and
                       "checkfree is not verified under --no-bce" in err, out + err))
        tc.write_text(nobce, "abortfree fn f(x: i64) -> i64 { 2 / x }\nfn main() { print(f(1)); }\n")
        code, out, err = tc.run_capture([exe, "check", "--no-bce", nobce])
        checks.append(("check --no-bce, an abortfree fn", code == 0 and
                       "abortfree is not verified under --no-bce" in err and "may abort" not in err,
                       out + err))
        tc.write_text(nobce, "fn main() { abortfree fn f(x: i64) -> r: i64 ensures r > 0 { 2 / x } print(f(1)); }\n")
        code, out, err = tc.run_capture([exe, "check", "--no-bce", nobce])
        checks.append(("check --no-bce, nested claims", code == 0 and
                       "abortfree is not verified under --no-bce" in err and
                       "ensures is not verified under --no-bce" in err, out + err))
        # --simd-report says of each simd for whether it was lowered to lanes,
        # and names a C function that is called once per lane.
        simdrep = gendir / "verbs_simd_report.goose"
        tc.write_text(simdrep, "import math;\n"
                               "fn wave(out: f32[:], f: f32) {\n"
                               "    simd for &y, i in out { y = sin(i * f); }\n"
                               "}\n"
                               "fn main() { var a: f32[>..] = [0.0, 0.0]; wave(a, 0.5); print(a[1]); }\n")
        code, out, err = tc.run_capture([exe, "check", "--simd-report", simdrep])
        checks.append(("check --simd-report", code == 0 and not out and
                       ":3: simd for: lowered, unit 32" in err and
                       "a call per lane (line 3): `sin`" in err, out + err))
        # --simd names the instruction set a program is built for, alone or
        # with the ones above it. The C gets it as the runtime's two macros:
        # the highest level with versions, where that is not the highest
        # there is, and the level the C compiler's flags must give, where
        # that is above the target's own.
        code, out, err = tc.run_capture([exe, "check", "--simd", "avx3", simdrep])
        checks.append(("check --simd avx3 (refused)",
                       code == 1 and "--simd takes sse2, avx2, avx512 or native" in err, out + err))
        for level, want in (("sse2", ["#define GS_SIMD 0"]), ("sse2+", []),
                            ("avx2", ["#define GS_SIMD 1", "#define GS_SIMD_MIN 1"]),
                            ("avx2+", ["#define GS_SIMD_MIN 1"]), ("avx512", ["#define GS_SIMD_MIN 2"])):
            csrc = gendir / f"verbs_simd_{level.replace('+', 'p')}.c"
            code, out, err = tc.run_capture([exe, "--simd", level, "--standalone", "-o", csrc, simdrep])
            head = csrc.read_text(encoding="utf-8").split("/* ==== runtime.h", 1)[0] if code == 0 else ""
            got = re.findall(r"^#define GS_SIMD(?:_MIN)? \d$", head, re.M)
            checks.append((f"--simd {level} -o", code == 0 and got == want, out + err + repr(got)))
        # The help: `goose --help` on the commands, `goose <command> --help`
        # and `goose help <topic>` on each, which between them name every
        # option the driver reads, but for the hidden shader ones.
        code, overview, err = tc.run_capture([exe, "--help"])
        checks.append(("--help", code == 0 and "build" in overview and
                       "--multi-test" not in overview, overview + err))
        pages = overview
        for cmd in ["run", "build", "check", "doc", "fetch", "format", "toolchain", "version", "lsp",
                    "completion"]:
            code, out, err = tc.run_capture([exe, cmd, "--help"])
            checks.append((f"{cmd} --help", code == 0 and
                           out.startswith(f"usage: goose {cmd}"), out + err))
            pages += out
        for topic in ["c", "internals"]:
            code, out, err = tc.run_capture([exe, "help", topic])
            checks.append((f"help {topic}", code == 0 and out.startswith("usage:"), out + err))
            pages += out
        hidden = {"--compile-shader", "--shader-source"}
        options = set(re.findall(r'arg == "(-[^"]+)"',
                                 (HERE.parent / "src" / "main.cpp").read_text(encoding="utf-8")))
        missing = sorted(o for o in options - hidden if not re.search(re.escape(o) + r"\b", pages))
        checks.append(("help on every option", len(options) > 20 and not missing,
                       f"in no help: {missing}"))
        code, out, err = tc.run_capture([exe, "help", "build"])
        checks.append(("help build", code == 0 and "--dry-run" in out, out + err))
        code, out, err = tc.run_capture([exe, "help", "nosuch"])
        checks.append(("help nosuch (refused)", code == 1 and "no help on nosuch" in err,
                       out + err))
        code, out, err = tc.run_capture([exe])
        checks.append(("(no file)", code == 1 and "usage:" in err and "--help" in err, out + err))
        code, out, err = tc.run_capture([exe, "build"])
        checks.append(("build (no file)", code == 1 and "usage: goose build" in err and
                       "goose build --help" in err, out + err))
        # The compiler's own toolchain discovery: where this runner found a C
        # compiler, the compiler must find one too, and say so as JSON.
        code, out, err = tc.run_capture([exe, "toolchain", "--json"])
        try:
            info = json.loads(out)
            good = (cc is None or info.get("cc") is not None) and \
                   code == (0 if info.get("cc") else 1)
        except ValueError:
            good = False
        checks.append(("toolchain --json", good, out + err))
        # A control character in what it reports is escaped, not lost.
        home = str(gendir / "home\twith a tab")
        tab = subprocess.run([str(exe), "toolchain", "--json"], capture_output=True, text=True,
                             errors="replace", env=dict(os.environ, GOOSE_HOME=home))
        try:
            good = json.loads(tab.stdout).get("home") == home.replace("\\", "/")
        except ValueError:
            good = False
        checks.append(("toolchain --json with a tab in GOOSE_HOME", good, tab.stdout + tab.stderr))
        # A directory on PATH that has a tool's name is not that tool.
        fakebin = gendir / "fakebin"
        (fakebin / "git").mkdir(parents=True, exist_ok=True)
        found = subprocess.run([str(exe), "toolchain", "--json"], capture_output=True, text=True,
                               errors="replace",
                               env=dict(os.environ, PATH=os.pathsep.join(
                                   [str(fakebin), os.environ.get("PATH", "")])))
        try:
            git = json.loads(found.stdout).get("git")
            good = not git or Path(git["path"]) != fakebin / "git"
        except ValueError:
            good = False
        checks.append(("toolchain --json with a directory named git on PATH", good,
                       found.stdout + found.stderr))
        code, out, err = tc.run_capture([exe, "toolchain", "--cc", str(fakebin)])
        checks.append(("toolchain --cc <directory> (refused)",
                       code == 1 and "expected an executable file" in out + err, out + err))
        # With no C compiler anywhere, every one looked for is named.
        nowhere = gendir / "nowhere"
        nowhere.mkdir(exist_ok=True)
        env = {k: v for k, v in os.environ.items()
               if k.upper() not in ("GOOSE_CC", "PATH", "PROGRAMFILES", "PROGRAMW6432",
                                     "PROGRAMFILES(X86)")}
        # Nothing on PATH, no Visual Studio where vswhere would be, and no
        # LLVM where its installer puts it. Windows gives a 64-bit process
        # ProgramFiles from ProgramW6432, so that one is hidden too.
        env.update({"PATH": str(nowhere), "GOOSE_HOME": str(nowhere / "home"),
                    "PROGRAMFILES": str(nowhere), "PROGRAMW6432": str(nowhere),
                    "PROGRAMFILES(X86)": str(nowhere)})
        nocc = subprocess.run([str(exe), "toolchain"], capture_output=True, text=True,
                              errors="replace", env=env)
        names = re.search(r"cannot find a C compiler \(looked for ([^)]*)\)", nocc.stdout)
        checks.append(("toolchain with no C compiler",
                       nocc.returncode == 1 and names is not None and
                       all(re.search(rf"\b{n}\b", names[1]) for n in ("clang", "gcc", "cc")),
                       nocc.stdout + nocc.stderr))
        # A C compiler that cannot be started is reported with the reason.
        notcc = gendir / ("not_a_compiler" + tc.EXE_SUFFIX)
        tc.write_text(notcc, "not a program\n")
        code, out, err = tc.run_capture([exe, "build", "--cc", str(notcc), "-o",
                                         str(gendir / ("never" + tc.EXE_SUFFIX)), probe])
        checks.append(("build --cc <not a program> (refused)",
                       code == 1 and "cannot start" in out + err and "No error" not in out + err,
                       out + err))
        if cc:
            # `goose build` against the toolchain the compiler finds itself:
            # the executable beside -o, running; a dry run writing none.
            built = gendir / ("verbs_built" + tc.EXE_SUFFIX)
            code, out, err = tc.run_capture([exe, "build", "-o", str(built), probe])
            good = code == 0 and built.exists()
            if good:
                code, out2, err2 = tc.run_capture([built])
                good = code == 0 and out2.strip() == "verbs"
                out, err = out + out2, err + err2
            checks.append(("build", good, out + err))

            shared_src = gendir / "verbs_shared.goose"
            tc.write_text(shared_src,
                          'export "goose_add" fn add(a: i32, b: i32) -> i32 { a + b }\n'
                          'export fn copy_one(dst: distinct i64[:], src: const i64[:]) { dst[0] = src[0]; }\n')
            shared_suffix = ".dll" if tc.IS_WINDOWS else ".dylib" if tc.IS_MACOS else ".so"
            shared_out = gendir / ("verbs_shared" + shared_suffix)
            code, out, err = tc.run_capture(
                [exe, "build", "--shared", "-o", str(shared_out), shared_src])
            good = code == 0 and shared_out.exists()
            detail = out + err
            if good:
                try:
                    lib = ctypes.CDLL(str(shared_out.resolve()))
                    lib.goose_init.argtypes = [ctypes.c_int,
                                               ctypes.POINTER(ctypes.c_char_p)]
                    lib.goose_init.restype = None
                    lib.goose_add.argtypes = [ctypes.c_int32, ctypes.c_int32]
                    lib.goose_add.restype = ctypes.c_int32
                    lib.goose_exit.argtypes = []
                    lib.goose_exit.restype = None
                    lib.goose_init(0, None)
                    good = lib.goose_add(20, 22) == 42
                    lib.goose_exit()
                except (AttributeError, OSError) as e:
                    good = False
                    detail += str(e)
            checks.append(("build --shared", good, detail))

            # On macOS a host records the library's install name and dyld
            # reads it at launch: it must not be the -o path as written,
            # which is relative to wherever the build ran.
            if tc.IS_MACOS and shared_out.exists():
                code, out, err = tc.run_capture(["otool", "-D", str(shared_out)])
                want = "@rpath/" + shared_out.name
                checks.append(("build --shared install name",
                               code == 0 and out.strip().splitlines()[-1:] == [want],
                               out + err))

            # A shared build can also emit the C host header. Exercise the
            # documented host surface and make sure the declarations are there.
            shared_header = gendir / "verbs_shared.h"
            shared_header_out = gendir / ("verbs_shared_header" + shared_suffix)
            code, out, err = tc.run_capture(
                [exe, "build", "--shared", "--header", str(shared_header),
                 "-o", str(shared_header_out), shared_src])
            good = code == 0 and shared_header_out.exists() and shared_header.exists()
            detail = out + err
            if good:
                header_text = shared_header.read_text(encoding="utf-8", errors="replace")
                good = all(name in header_text
                           for name in ("goose_init", "goose_exit", "goose_add", "copy_one",
                                        "distinct: no other argument may reach storage reachable from gs_export_arg0"))
            checks.append(("build --shared --header", good, detail))

            # Without -o, the platform's normal shared-library spelling is used.
            default_src = gendir / "verbs_shared_default.goose"
            tc.write_text(default_src,
                          'export "goose_add" fn add(a: i32, b: i32) -> i32 { a + b }\n')
            default_out = gendir / (
                "verbs_shared_default.dll" if tc.IS_WINDOWS else
                "libverbs_shared_default.dylib" if tc.IS_MACOS else
                "libverbs_shared_default.so")
            if default_out.exists():
                default_out.unlink()
            code, out, err = tc.run_capture([exe, "build", "--shared", default_src])
            checks.append(("build --shared default output",
                           code == 0 and default_out.exists(), out + err))

            # Shared-library mode, like --header, requires something for the
            # host to call.
            no_export = gendir / "verbs_shared_no_export.goose"
            tc.write_text(no_export, "fn helper() -> i32 { 1 }\n")
            no_export_out = gendir / ("verbs_shared_no_export" + shared_suffix)
            code, out, err = tc.run_capture(
                [exe, "build", "--shared", "-o", str(no_export_out), no_export])
            checks.append(("build --shared without export (refused)",
                           code == 1 and
                           "--header and --shared require at least one export fn"
                           in out + err,
                           out + err))

            code, out, err = tc.run_capture([exe, "check", "--shared", probe])
            checks.append(("check --shared (refused)",
                           code == 1 and "--shared is an option of goose build" in err,
                           out + err))

            dry = gendir / ("verbs_dry" + tc.EXE_SUFFIX)
            code, out, err = tc.run_capture([exe, "build", "--dry-run", "-o", str(dry), probe])
            checks.append(("build --dry-run", code == 0 and not dry.exists() and
                           "verbs" in out and "goose_runtime" in out, out + err))

            # --simd on a build: the C compiler is told the level, on x86-64
            # and from AVX2 up. C written for AVX2 and compiled without that
            # is an error of the C's own. A program built for this machine's
            # level runs, and prints what the default build prints.
            x86 = platform.machine().lower() in ("x86_64", "amd64")
            for level, avx2, avx512 in (("sse2", False, False), ("avx2", True, False),
                                        ("avx512+", None, True)):
                code, out, err = tc.run_capture([exe, "build", "--dry-run", "--simd", level,
                                                 "-o", str(dry), simdrep])
                has2 = re.search(r"(/arch:AVX2|-mavx2)(?!\w)", out) is not None
                has512 = re.search(r"(/arch:AVX512|-mavx512f)(?!\w)", out) is not None
                checks.append((f"build --dry-run --simd {level}", code == 0 and
                               (avx2 is None or has2 == (x86 and avx2)) and has512 == (x86 and avx512),
                               out + err))
            if x86:
                # What a gcc or clang targets when no flag names a level is
                # its builder's choice, and some are built to target AVX2:
                # this compile leaves it out by name.
                ok, log = cc.compile(gendir / "verbs_simd_avx2.c",
                                     gendir / ("verbs_simd_unflagged" + tc.EXE_SUFFIX), opt=0,
                                     warn="off", extra=[] if cc.style == "msvc" else ["-mno-avx2"],
                                     log=gendir / "verbs_simd_unflagged.log")
                checks.append(("--simd avx2 C built without AVX2 (refused)",
                               not ok and "goose --simd" in log,
                               log[:600] or ("compiled without an error" if ok else
                                             "the C compiler failed without a message")))
            outs = []
            for level in ("native", "sse2+"):
                built = gendir / (f"verbs_simd_{level.replace('+', 'p')}" + tc.EXE_SUFFIX)
                code, out, err = tc.run_capture([exe, "build", "--simd", level, "-o", str(built), simdrep])
                if code == 0 and built.exists():
                    code, out, err = tc.run_capture([built])
                outs.append(out.strip() if code == 0 else f"failed: {out + err}")
            checks.append(("build --simd native", outs[0] == outs[1] and outs[0].startswith("0.4"),
                           "\n".join(outs)))
        for what, good, text in checks:
            if good:
                r.ok(f"goose {what}")
            else:
                r.fail(f"goose {what}", text)
    r.show_task(driver_verbs)

    def compiler_discovery():
        import unittest
        import toolchain_selection
        result = unittest.TestResult()
        unittest.defaultTestLoader.loadTestsFromModule(toolchain_selection).run(result)
        if result.testsRun and result.wasSuccessful():
            r.ok("compiler discovery: --exe as given, else build/'s Release, RelWithDebInfo, "
                 "single-configuration and Debug compilers in that order; a missing --exe, "
                 "or no compiler, refused; C toolchain banner versions")
        else:
            r.fail("compiler discovery", "".join(trace for _, trace in result.errors +
                                                 result.failures) or "no tests ran")
    r.show_task(compiler_discovery)

    def native_toolchain_banners():
        from toolchain_selection import check_native_banners
        try:
            check_native_banners(exe, cc, gendir)
            r.ok("native toolchain: localized cl banners preserve version, cache ID and workarounds")
        except (RuntimeError, OSError, ValueError, subprocess.TimeoutExpired) as e:
            r.fail("native toolchain banners", str(e))
    if cc:
        r.show_task(native_toolchain_banners)

    def cli_paths():
        from cli_paths import check_cli_paths
        try:
            check_cli_paths(exe, cc, gendir, jit=jit)
            r.ok("command line paths: new -o directories, \".\" and \"..\" sources, rooted "
                 "--include, unresolved imports, a directory as a source or an embed_file, "
                 "the configured standard library, no runtime sources")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("command line paths", str(e))
    r.show_task(cli_paths)

    def depfile():
        from depfile import check_depfile
        try:
            check_depfile(exe, gendir)
            r.ok("C depfile: imports, sidecars, embedded data, shader includes and rebuilds")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("C depfile", str(e))
    r.show_task(depfile)

    def library_modules():
        from library_modules import check_library_modules
        try:
            count = check_library_modules(exe, gendir, builtin)
            r.ok(f"library modules: each of the {count} checked as a program of its own")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("library modules", str(e))
    r.show_task(library_modules)

    def spirv_opt():
        from spirv_opt import check_spirv_opt
        try:
            check_spirv_opt(exe, gendir)
            r.ok("optional spirv-opt: discovery, build optimization, disk cache, debug/O0 skip and fallback")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("optional spirv-opt", str(e))
    r.show_task(spirv_opt)

    def emit_order():
        from emit_order import check_emit_order
        try:
            n = check_emit_order(HERE.parent / "src")
            r.ok(f"emit order: no two of the code generator's {n} emitting members in one "
                 "unsequenced expression, so the C it writes is the same whichever C++ "
                 "compiler built it")
        except RuntimeError as e:
            r.fail("emit order", str(e))
    r.show_task(emit_order)

    def deep_expressions():
        from deep_expressions import check_deep_expressions
        try:
            check_deep_expressions(exe, cc, gendir)
            r.ok("deep expressions: sums thousands of terms long, written as C a compiler "
                 "takes, run" + (" and built" if cc else "") + ", operands still in order")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("deep expressions", str(e))
    r.show_task(deep_expressions)

    def copy_elision():
        from copy_elision import check_copy_elision
        try:
            n = check_copy_elision(exe, cc, gendir)
            r.ok(f"copy elision: {n} generated programs print the same at -O0 and -O2, with "
                 "the copies of fixed structs over 256 bytes left out and with "
                 "--no-copy-elision" + (", built" if cc else ", run"))
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("copy elision", str(e))
    r.show_task(copy_elision)

    def operand_order():
        from operand_order import check_operand_order
        try:
            n, _ = check_operand_order(exe, gendir)
            r.ok(f"operand order: {n} programs with two operands in one construct behave as "
                 "the same operands one statement at a time")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("operand order", str(e))
    if r.jit:
        r.show_task(operand_order)

    def main_stack():
        from main_stack import check_main_stack
        try:
            skipped = check_main_stack(exe, cc, gendir)
            if skipped:
                r.say(f"skip main stack ({skipped})")
            else:
                where = "run" + (" and built" if cc else "")
                limit = "" if tc.IS_WINDOWS else " with the soft stack limit lowered to 8 MB"
                r.ok(f"main stack: a recursion of about 12 MB built / 24 MB in goose run, "
                     f"{where}{limit}")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("main stack", str(e))
    r.show_task(main_stack)

    def line_directives():
        from line_directives import check_line_directives
        try:
            n = check_line_directives(exe, gendir)
            r.ok(f"line directives: under -g, the C of {n} fixtures charges no gs_* function "
                 "and not main to a Goose line")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("line directives", str(e))
    r.show_task(line_directives)

    def run_backtraces():
        from run_backtraces import check_run_backtraces
        try:
            n = check_run_backtraces(exe, gendir)
            r.ok(f"run backtraces: goose run -g prints the Goose frames of {n} aborts and "
                 "crashes, and nothing changes without -g")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("run backtraces", str(e))
    if jit:
        r.show_task(run_backtraces)

    def diagnostics_json():
        from diagnostics_json import check_diagnostics_json
        try:
            check_diagnostics_json(exe, gendir)
            r.ok("diagnostics as JSON: the text mode's text, positions and ranges, the "
                 "instantiation chain at its calls, warnings, several errors at once")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("diagnostics as JSON", str(e))
    r.show_task(diagnostics_json)

    def doc_comments():
        from doc_comments import check_doc_comments
        try:
            check_doc_comments(exe, gendir)
            r.ok("documentation comments: the comment lines above declarations, fields and "
                 "variants, and what ends a run of them")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("documentation comments", str(e))
    r.show_task(doc_comments)

    def format_layout():
        from format import check_format
        try:
            check_format(exe, gendir)
            r.ok("format: the layout of the golden cases, each a fixed point, and the command "
                 "line: in place, --check, the directory walk, errors and exit codes")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("format", str(e))
    r.show_task(format_layout)

    def format_sweep():
        from format import check_format_sweep
        try:
            summary = check_format_sweep(exe, [HERE.parent / "samples", HERE.parent / "stdlib",
                                               HERE.parent / "bench", HERE])
            r.ok(f"format --verify over samples, stdlib, bench and test: {summary}")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("format --verify", str(e))
    r.show_task(format_sweep)

    def lsp_protocol():
        from lsp_protocol import check_lsp_protocol
        try:
            check_lsp_protocol(exe, gendir)
            r.ok("language server: diagnostics, hover, definition, references, rename, symbols, "
                 "call hierarchy, semantic tokens, signature help, inlay hints, folding and selection ranges, "
                 "completion, code lenses, edits and cancellation, requests right behind a change")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("language server", str(e))
    r.show_task(lsp_protocol)

    r.section("native builds, packages and runtime I/O")

    def shared_library_paths():
        from shared_library_paths import check_shared_library_paths
        try:
            check_shared_library_paths(exe, cc, gendir)
            r.ok("shared library paths: C host lookup from another directory and after relocation")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("shared library paths", str(e))
    if cc and sys.platform.startswith("linux"):
        r.show_task(shared_library_paths)

    def extern_types():
        from extern_types import check_extern_types
        try:
            check_extern_types(exe, cc, gendir, jit=jit, runtime=r.runtime, extra=extra)
            r.ok("extern types: unused and partially used C adapters")
        except RuntimeError as e:
            r.fail("extern types", str(e))
    if cc or jit:
        r.show_task(extern_types)

    def extern_dylib():
        from extern_dylib import check_extern_dylib
        try:
            check_extern_dylib(exe, cc, gendir, jit=jit, runtime=r.runtime, extra=extra)
            r.ok("extern dylib: a block's members bound from a shared library by name, "
                 "missing library and symbol, unused members, a package with both kinds")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("extern dylib", str(e))
    if cc:
        r.show_task(extern_dylib)

    def resource_paths():
        from resource_paths import check_resource_paths
        try:
            check_resource_paths(exe, cc, gendir, jit=jit, runtime=r.runtime, extra=extra)
            r.ok("resource paths: JIT/native roots, relocation and unchanged cwd")
        except RuntimeError as e:
            r.fail("resource paths", str(e))
    if cc or jit:
        r.show_task(resource_paths)

    def jit_runtime():
        from jit_runtime import check_jit_runtime
        try:
            check_jit_runtime(exe, gendir)
            r.ok("embedded JIT runtime: bundled files, exit/abort statuses and resource roots")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("embedded JIT runtime", str(e))
    if jit:
        r.show_task(jit_runtime)

    def git_packages():
        from packages_git import check_git_packages
        try:
            skipped = check_git_packages(exe, gendir, jit=jit)
            if skipped:
                r.say(f"skip packages from git ({skipped})")
            else:
                r.ok("packages from git: concurrent fetches, submodules, interrupted fetch, "
                     "tag, commit, update, differing ref, offline, cache path")
        except RuntimeError as e:
            r.fail("packages from git", str(e))
    r.show_task(git_packages)

    def runtime_cache():
        from runtime_cache import check_runtime_cache
        try:
            check_runtime_cache(exe, cc, gendir)
            r.ok("runtime cache: concurrent builds, failed compile, retry and reuse")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("runtime cache", str(e))
    if cc:
        r.show_task(runtime_cache)

    def native_cache():
        from native_cache import check_native_cache
        try:
            check_native_cache(exe, cc, gendir)
            r.ok("native part cache: concurrent builds of one package compile its C once")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("native part cache", str(e))
    if cc:
        r.show_task(native_cache)

    def runtime_io():
        from runtime_io import check_runtime_io
        try:
            check_runtime_io(exe, gendir, jit=jit)
            r.ok("runtime io: stdin's bytes as they came, read_line into a builder holding a "
                 "carriage return, a NUL byte and a 70,000-byte line, write_file_atomic "
                 "keeping a file's permissions")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("runtime io", str(e))
    if cc:
        r.show_task(runtime_io)

    def sleep_signals():
        from sleep_signals import check_sleep_signals
        try:
            check_sleep_signals(exe, cc, gendir, jit=jit)
            r.ok("sleep signals: sleep_ms lasts as asked while a handler takes signals")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("sleep signals", str(e))
    if cc and not tc.IS_WINDOWS:
        r.show_task(sleep_signals)

    def exit_race():
        from exit_race import check_exit_race
        try:
            check_exit_race(exe, gendir)
            r.ok("exit race: threads exiting at once end with their code")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("exit race", str(e))
    if cc:
        r.show_task(exit_race)

    def abort_on_fail():
        from abort_on_fail import check_abort_on_fail
        try:
            check_abort_on_fail(exe, gendir)
            r.ok("abort on fail: GS_ABORT_ON_FAIL aborts runtime errors while exit() and JIT stay clean")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("abort on fail", str(e))
    if cc:
        r.show_task(abort_on_fail)

    def huge_pages():
        from huge_pages import check_huge_pages
        try:
            skipped = check_huge_pages(exe, gendir)
            if skipped:
                r.say(f"skip huge pages ({skipped})")
            else:
                r.ok("huge pages: data stack regions start without them")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("huge pages", str(e))
    if cc:
        r.show_task(huge_pages)

    def libm_calls():
        from libm_calls import check_libm_calls
        try:
            skipped = check_libm_calls(exe, [cc, clang], gendir)
            if skipped:
                r.say(f"skip libm calls ({skipped})")
            else:
                r.ok("libm calls: math's functions known to gcc and clang as libm's")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("libm calls", str(e))
    if cc or clang:
        r.show_task(libm_calls)

    def commit_limit():
        from commit_limit import check_commit_limit
        try:
            skipped = check_commit_limit(exe, gendir)
            if skipped:
                r.say(f"skip commit limit ({skipped})")
            else:
                r.ok("commit limit: a data stack the system will not commit is out of memory")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("commit limit", str(e))
    if cc:
        r.show_task(commit_limit)

    def cmake_install():
        from cmake_install import check_cmake_install
        try:
            skipped = check_cmake_install(exe, gendir, jit=jit)
            if skipped:
                r.say(f"skip CMake install ({skipped})")
            else:
                r.ok("CMake install: relocated compiler, stdlib, TinyCC and archive version")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("CMake install", str(e))
    if cc:
        r.show_task(cmake_install)

    def native_toolchain():
        from native_toolchain import check_native_toolchain
        try:
            skipped = check_native_toolchain(exe, gendir, jit=jit)
            if skipped:
                r.say(f"skip native toolchain ({skipped})")
            else:
                r.ok("native toolchain: one C toolchain for a CMake package, the runtime "
                     "and the link")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("native toolchain", str(e))
    if cc:
        r.show_task(native_toolchain)

    def cmake_response_files():
        from native_toolchain import check_cmake_response_files
        try:
            skipped = check_cmake_response_files(exe, gendir)
            if skipped:
                r.say(f"skip CMake response files ({skipped})")
            else:
                r.ok("CMake response files: cc-style archive paths with and without spaces")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("CMake response files", str(e))
    if cc:
        r.show_task(cmake_response_files)

    def native_rebuild():
        from native_rebuild import check_native_rebuild
        try:
            skipped = check_native_rebuild(exe, gendir, jit=jit)
            if skipped:
                r.say(f"skip native rebuild ({skipped})")
            else:
                r.ok("native rebuild: edited C, new and excluded extern fns, CMake options, targets "
                     "and C++")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("native rebuild", str(e))
    if cc:
        r.show_task(native_rebuild)

    def native_builder():
        from native_builder import check_native_builder
        try:
            skipped = check_native_builder(exe, gendir, jit=jit)
            if skipped:
                r.say(f"skip native builder ({skipped})")
            else:
                r.ok("native builder: C appends to a builder through goose.h, a program's and "
                     "a CMake package's")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("native builder", str(e))
    if cc:
        r.show_task(native_builder)

    def split_build():
        from split_build import check_split_build
        try:
            skipped = check_split_build(exe, gendir, cc)
            if skipped:
                r.say(f"skip split build ({skipped})")
            else:
                r.ok("split build: parallel C units, merged specializations, shared data, queues, and runtime stacks")
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e:
            r.fail("split build", str(e))
    if cc and args.profile == "baseline":
        r.show_task(split_build)

    show_goose_in_goose()

    # --- JIT: the same programs, compiled and run inside the compiler --------
    # No C file, no external toolchain: what this checks is that the generated
    # C is portable enough for a third, very different C implementation, and
    # that a program means the same when TinyCC builds it.
    r.section("JIT (TinyCC) runs")
    if not jit:
        r.show_later(r.say, "skip JIT run tests (sanitizer profile, --no-jit, or a compiler "
                            "built without the TinyCC backend)")
    else:
        for kind in ("jit", "jitdebug"):
            for f in tests:
                r.show(lambda f=f, kind=kind: getattr(fixtures[f].result(), kind))

        def jit_skips():
            skipped = [name for f in tests for name in fixtures[f].result().jitskips]
            if skipped:
                r.say(f"skip {len(skipped)} JIT test(s) the backend cannot run yet: "
                      + ", ".join(sorted(set(skipped))))
        r.show_later(jit_skips)

    parse_errors = sorted((HERE / "errors").glob("*.goose"))
    parse_runs = r.goose_each(["--parse"], parse_errors)

    def parse_error(f):
        code, out, err = r.screened(f, parse_runs[f]())
        if r.check_error(f, "expected-error", code, out, err):
            r.ok(f"error {f.name}")
    r.section("parse errors (errors/)")
    for f in parse_errors:
        r.show_later(parse_error, f)

    # Typecheck error tests: must parse, must fail the typechecker. One
    # compiler run tells the two apart by whether it reported the parse done.
    tc_errors = sorted((HERE / "errors_tc").glob("*.goose")) + native_errors
    tc_runs = r.goose_each(["--check"], tc_errors)

    r.section("typecheck errors (errors_tc/ and native modules' rejection tests)")
    for f in tc_errors:
        r.show_later(lambda f=f: r.typecheck_error(f, tc_runs[f]()))

    r.section("known compiler failures in positive fixtures")
    for f, (stage, detail) in compile_failures.items():
        if stage == "invalid-c":
            r.show_task(r.known_invalid_c, f)
        else:
            r.show_task(r.known_compile_failure, f, stage, detail)

    # Recovery fixtures: several errors each, which the parser and the
    # checker go on past (docs/implementation.md §2 and §3.1), reported in
    # the order found, in text and as JSON. Each `// error:` marker is part
    # of the message of the error in its position, and there are no others.
    recovery = sorted((HERE / "errors_tc" / "recovery").glob("*.goose"))
    recovery_runs = r.goose_each(["--check"], recovery)

    def recovery_error(f):
        code, out, err = r.screened(f, recovery_runs[f]())
        if code != 1 or tc.sanitizer_failure(err):
            r.fail(f"recovery {f.name} (exit {code})", out + err)
            return
        markers = error_markers(f)
        heads = [m[1] for m in (re.match(r"^\S.*:\d+(?::\d+)?: error: (.*)$", line)
                                for line in err.splitlines()) if m]

        def in_order(got):
            return len(got) == len(markers) and all(m in g for m, g in zip(markers, got))
        if not in_order(heads):
            r.fail(f"recovery {f.name}: the errors in order",
                   "want:\n" + "\n".join(markers) + "\ngot:\n" + "\n".join(heads) + "\n" + err)
            return
        jcode, jout, jerr = r.goose("check", "--diagnostics", "json", f)
        try:
            diags = json.loads(jout)
        except ValueError:
            diags = []
        messages = [d["message"] for d in diags if d.get("severity") == "error"]
        if jcode != 1 or not in_order(messages) or any("line" not in d for d in diags):
            r.fail(f"recovery {f.name}: --diagnostics json", jout + jerr)
            return
        r.ok(f"recovery {f.name}")
    r.section("recovery (errors_tc/recovery/)")
    for f in recovery:
        r.show_later(recovery_error, f)

    r.section("long call chains and guard runs")
    for future in deep:
        r.show(future)

    r.section("documentation examples (docs/reference.md, docs/parallel_loops.md)")
    for future in doc_examples_futures:
        r.show(future)

    r.section("samples")
    r.show(samples_future)

    r.flush()
    if r.pool:
        r.pool.shutdown()
    print(f"({time.perf_counter() - started:.0f}s with {args.jobs} job(s))")
    return r.finish()


if __name__ == "__main__":
    sys.exit(main())
