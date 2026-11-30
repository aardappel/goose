# Writing and running tests with `goose test`

`goose test [options] [--] [path ...]` discovers regular `*_test.goose` files.
With no paths it starts in the working directory. The directory walk skips
hidden files and directories, links, `build`, `build-*` and `dist`. Test IDs
look like `math_test.goose::test_group__addition` or
`math_test.goose::arithmetic::test_addition` in a namespace.

```goose
import testing;

fn test_addition(ctx: testing::TestContext&) {
    testing::check_eq(ctx, 2 + 2, 4);
}
```

Use `--list` to discover syntactic entries without resolving imports,
`--filter` and `--exclude` to select IDs by substring. Filtering does not
remove code from a selected root's compilation. If a root needs threads,
use `--backend native`; the default JIT backend does not fall back silently.
A global `fn main()` is a legacy single case and cannot be mixed with named
entries. Each root is built once; each attempt runs in a fresh process.

**Run only code you trust.** Tests execute on the host with your filesystem,
environment and network access. A process group or Windows Job Object and
deadlines supervise the work, not its privileges. Descendants that escape
OS supervision are not covered. Offline mode restricts Goose package
fetches only. `--allow-fetch` enables those fetches. `--allow-native-build`
permits C sources, headers, and sidecar builds; it is not a restriction on
loading prebuilt libraries. Test build intermediates are temporary by
default. `--cache` can reuse generated C for offline JIT roots without
sidecars, external packages, native build permission, embedded files or
shaders, coverage, warnings, or verbose builds. Goose re-resolves imports
and keys the artifact on the compiler executable, source paths and contents,
and code generation options. TinyCC and test processes still run every time.
The cache is local to `GOOSE_HOME/build/test-c-v1`; only opt in with a trusted
`GOOSE_HOME`. Native builds and test results are not cached.

Use `--jobs`, `--repeat`, `--shuffle --seed N`, or `--fail-fast` to control
attempts. The default build deadline is 300 seconds. An attempt gets 60
seconds including JIT compilation and relocation. See `goose test --help`
for the full option list. Exit codes are `0` for success, list or help,
`1` for failed tests, compilation, timeouts or coverage, `2` for usage,
no matches or infrastructure failure, and `130` on interrupt.

## Terminal reports

The default text report prints the number of selected attempts before building,
then streams progress in plan order, even with `--jobs`. A dot (`.`) means
passed, `F` means failed, `s` means skipped, and `E` means a build or runner
error. For example:

```text
========================== goose test session ==========================
backend: jit | jobs: 2
collected 3 cases

math_test.goose .Fs                                               [100%]

=============================== FAILURES ===============================
_____________________ math_test.goose::test_divide _____________________
assertion failed: divisor must not be zero

========================== short test summary ==========================
FAILED math_test.goose::test_divide
================= 1 failed, 1 passed, 1 skipped in 0.12s ================
```

Failures and errors have separate sections with relevant diagnostics and
captured stdout and stderr. Use `-v` (`--verbose`) to see each case's name,
status and captured output as its result is reported. Benchmark sample times
are kept in the report. Repeats, corpus inputs and benchmark warmups count as
attempts for progress. An ordinary root build error is reported once; the
cases it blocked do not advance the percentage. `--fail-fast` and interrupts
leave unrun attempts in the final `not run` count rather than treating them
as completed.

`--color auto` (the default) colors the text report only when stdout supports
color and `NO_COLOR` is unset. Redirecting stdout produces plain text unless
you use `--color always`; `--color never` disables report colors explicitly.
These options do not change `--list`, `--format jsonl`, or `--format junit`.

No report file is created by default. To keep the console report and also
save a JSON file, run:

```sh
goose test math_test.goose --json reports/tests.json
```

The file contains one versioned JSON object with a `results` array and a
`summary` object, using the same records as JSONL. It is written at the end
of the run, even when tests fail, and replaces an existing report at that
path. `--json` does not change stdout and cannot be used with `--list`.

## Fixtures, reports, and expected failures

Use an optional `name_test.expect.json` beside `name_test.goose`. For example:

```json
{
  "cwd": "fixtures",
  "env": { "MODE": "test", "OPTIONAL_SETTING": null },
  "cases": {
    "test_echo": { "stdin": "fixtures/input", "stdout": "fixtures/output" },
    "test_abort": { "abort": { "message": "bad argument", "phase": "body" } }
  }
}
```

Paths in the sidecar are relative to the source; they may not traverse
links or `..`. These checks apply to fixture selection, not to the test
program's own file access. `--cwd`, `--stdin`, `--env` and `--unset-env`
override case settings. Without a fixture, stdin is EOF. Ordinary relative
file access uses the case cwd, `resource_dir()` points at the test source
directory, and toolchain and package build paths use the invocation cwd.

`stdout` and `stderr` fixtures compare exact bytes and report the first
differing offset even beyond retained logs. `--update-snapshots` is explicit,
checks for collisions, and replaces each file only after a successful run.
Compiler output is not part of case snapshots. `--format jsonl` emits
versioned result and summary records; `--format junit` emits a test suite.
Captured output is capped at 256 KiB per stream and 16 MiB across the
coordinator. Results are ordered by the attempt plan; if concurrent cases
exhaust the shared output budget, retained prefixes may vary. The runner
does not include environment overlay values in its
reports, but programs can print anything they can read.

For `*_compile_fail_test.goose`, the sidecar is required even under
`--list`. Give an `errors` array and, optionally, a `warnings` array:

```json
{
  "errors": [
    { "stage": "typecheck", "file": "types_compile_fail_test.goose", "line": 3, "message": "unknown function" }
  ]
}
```

Stages are `parse`, `resolve`, and `typecheck`. `col` is optional; `message`
is a substring. Every error and warning must match a distinct expectation.
I/O, dependency, toolchain, and internal failures never satisfy a source
expectation. An expected abort matches a runtime terminal record and the
OS exit status, not printed stderr. The default phase is `body`. An early
`exit(0)`, timeout, crash, or missing completion does not pass.

## Properties, corpus inputs, benchmarks and coverage

`prop_*` entries can use `testing::seed(ctx)`. `--repeat N` increments the
property seed per attempt; `--replay SEED --filter ID` runs a chosen seed.
`fuzz_*` entries run with `--corpus DIR`, one regular file per attempt on
stdin. `--mutations N` adds deterministic byte mutations. This is local
corpus regression, not a continuous fuzzing service.
`--reduce NEW_FILE` tries up to 24 deletions within a 10-second budget for
the first failing corpus input. It only accepts a smaller input when the
failure classification, phase, OS status and reason still match. It does
not overwrite the corpus or turn the failing run into a success.

`--backend native --bench` includes `bench_*` entries. `--warmup` and
`--samples` control the number of invocations; samples measure dispatch in
nanoseconds, not toolchain or process startup. `testing::black_box` consumes
a `u64` value without exposing it to constant folding at the call site.

`--coverage FILE` writes LCOV by default, or JSON with `--coverage-format
json`. Use a dedicated report path. Goose replaces an existing file at that
path when it writes coverage, including for an incomplete run.
`--coverage-min PCT` gates on combined line and function coverage.
The denominator is the reachable typed statement positions and function
entries from the selected roots before the Goose optimizer, not branches
or the entire project. Unhit manifest items stay uncovered. Use `-O0`,
`-O1`, or `-O2` to change Goose optimization independently of the C compiler.
An interrupted or partial measurement does not satisfy a coverage gate.
