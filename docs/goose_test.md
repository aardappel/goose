# Project testing with `goose test`

`goose test` finds tests in `*_test.goose` files, runs them, and reports
which cases passed, failed, or were skipped. Use the
[`testing` module reference](stdlib.md#testing) to look up assertion and
lifecycle APIs.

## Write and run a test

Save this as `math_test.goose` in your project.

```goose
import testing;

fn add(a: i64, b: i64) -> i64 { a + b }

fn test_add(ctx: testing::TestContext&) {
    testing::check_eq(ctx, add(2, 3), 5);
    testing::check_eq(ctx, add(-2, 2), 0);
}
```

Run it from the directory containing the file.

```sh
goose test math_test.goose
goose test --list math_test.goose
```

The first command reports one passed case. The second prints its ID,
`math_test.goose::test_add`. To see a failure, change the expected `5`
to `6` and run the first command again. The report identifies the case and
the line of the failed check.

## Discover and select cases

```text
goose test [options] [--] [path ...]
```

Pass files or directories. With no paths, Goose searches the current
directory. The directory walk skips hidden entries, symbolic links,
`testdata`, `build`, `build-*`, and `dist`. Use `testdata/` for fixtures
beside the tests, following Go's convention. You can still list or run
a test under `testdata/` by passing its file or directory explicitly.
[Go test discovery](https://pkg.go.dev/cmd/go#hdr-Test_packages)

A test is a top-level `fn test_name()` or
`fn test_name(ctx: testing::TestContext&)` with no return value. Put the
test function in the discovered file. Imported functions can serve as
helpers. A name in a namespace appears qualified in the ID, for example
`math_test.goose::arithmetic::test_add`. A legacy file can have a single
global `fn main()` as its test entry instead of named cases.

| Command or option | What it does |
| --- | --- |
| `goose test --list` | Print case IDs without resolving imports or running tests. |
| `--filter test_add` | Select IDs containing `test_add`. Repeat the option to include any of several substrings. |
| `--exclude test_slow` | Drop IDs containing `test_slow` from the selection. |
| `--backend native` | Build an executable using a native C toolchain. Required for tests that start threads. The default backend is JIT. |
| `--jobs 4` | Allow up to four concurrent workers. The default is one. |
| `--fail-fast` | Stop scheduling work after a failure. Already running work can finish. |
| `--timeout 10` | Allow ten seconds per attempt, including JIT startup. The default is 60 seconds. |
| `--build-timeout 120` | Allow 120 seconds per file build. The default is 300 seconds. |

Goose builds each selected file once and runs each attempt in a fresh
process. Filters select cases to run. The build still checks all code in
each selected file. Use `goose test --help` for the complete option list.

## Set up and clean up a case

When a test file imports `testing`, it can define `setup_test` and
`teardown_test` in the same namespace as its tests. Each hook takes a
`testing::TestContext&`. Save this as `lifecycle_test.goose` to try the
three phases.

```goose
import testing;

fn setup_test(ctx: testing::TestContext&) {
    testing::log(ctx, "setting up");
}

fn test_label(ctx: testing::TestContext&) {
    testing::check(ctx, testing::case_label(ctx).len > 0, "missing case ID");
}

fn teardown_test(ctx: testing::TestContext&) {
    testing::log(ctx, "cleaning up");
}
```

| API | Use it when |
| --- | --- |
| `testing::check`, `testing::check_eq` | Record a failed check and continue the case. |
| `testing::require_case` | Stop the current phase on failure and let the runner attempt teardown. |
| `testing::skip` | Stop the current phase and record a skip reason. A teardown failure changes the result to failed. |
| `testing::require`, `testing::assert_eq`, and other standalone assertions | Abort immediately on failure. A runtime abort can prevent teardown. |

A cooperative stop in setup skips the body and still attempts teardown.
For a custom harness written as an ordinary Goose program, see the
[runnable harness example](../samples/33_custom_harness.goose).

## Check output and runtime aborts

A file called `echo_test.expect.json` supplies expectations for
`echo_test.goose`. This example feeds a file to stdin, compares stdout
byte for byte, and checks a separate case that should abort.

```goose
import os;

fn test_echo() {
    var text: u8[>..] = [];
    read_stdin(text);
    write_stdout(text);
}

fn test_bad_input() {
    abort("bad input");
}
```

Save this as `echo_test.expect.json`.

```json
{
  "cases": {
    "test_echo": { "stdin": "testdata/echo.in", "stdout": "testdata/echo.out" },
    "test_bad_input": { "abort": { "message": "bad input", "phase": "body" } }
  }
}
```

Create the fixture files as shown below. Put `hello` followed by a newline
in both `echo.in` and `echo.out`.

```text
echo_test.goose
echo_test.expect.json
testdata/
  echo.in
  echo.out
```

Run `goose test echo_test.goose`. Both cases pass. Change one byte of
`echo.out` and the report gives the first differing byte offset.

| Expectation | Meaning |
| --- | --- |
| `stdin` | Read input from this file. The default is EOF. |
| `stdout`, `stderr` | Compare the respective output stream to this file. Compiler output is separate. |
| `cwd` | Set the case working directory. The default is the invocation directory. |
| `env` | Overlay environment variables for the case. A string sets a value and `null` removes it. |
| `abort` | Require a recorded runtime abort whose message contains the given text. The phase defaults to `body`. A case can use `null` to clear a file-wide abort expectation. |
| `cases` | Override file-wide settings by case name. Use the qualified function name for namespaced cases. |

Paths in the expectation file are relative to the test source and may
not traverse links or `..`. The options `--cwd`, `--stdin`, `--env`,
and `--unset-env` override case settings. `resource_dir()` identifies the
test source directory even when the case uses a different working directory.

Use `goose test --update-snapshots echo_test.goose` to replace the expected
output files with actual output after a successful run. Review those file
changes just as you would a change to an assertion. An expected abort
checks the process exit status as well as the runtime record. Printing the
expected text or exiting early does not satisfy it.

## Check compiler diagnostics

Save the following as `missing_compile_fail_test.goose`.

```goose
fn main() { unavailable(); } // error
```

Save the expectation as `missing_compile_fail_test.expect.json`.

```json
{
  "errors": [
    {
      "stage": "typecheck",
      "file": "missing_compile_fail_test.goose",
      "line": 1,
      "message": "unknown function: unavailable"
    }
  ]
}
```

Run `goose test missing_compile_fail_test.goose`. It passes when the
compiler produces that diagnostic. Use `parse`, `resolve`, or
`typecheck` for the stage. `message` matches a substring, and `col` is
optional. Add a `warnings` array of the same shape when needed. Every
reported diagnostic must match a distinct expectation. A dependency, I/O,
toolchain, or internal failure cannot satisfy a source diagnostic.

## Read reports and use them in CI

The text report shows `.` for a pass, `F` for a failure, `s` for a skip,
and `E` for a build or runner error. Use `-v` to show each case name and
its captured output. `--color auto` colors terminal output when supported
and respects `NO_COLOR`. Use `--color never` for plain text.

```sh
goose test math_test.goose --json build/tests.json
goose test math_test.goose --format jsonl
goose test math_test.goose --format junit > tests.xml
```

| Output | Contents |
| --- | --- |
| `--json FILE` | Keep the selected stdout format and write one versioned object with `results` and `summary`. It replaces a regular file at the chosen output path after writing the complete report, including after test failures. |
| `--format jsonl` | Write one JSON record per reported result, then a summary record. Results include the case ID, status, attempt number, duration, details, seed, and captured streams. |
| `--format junit` | Write a JUnit XML suite with testcase, failure, skip, and output elements. |

Structured reports omit attempts that never ran. Results follow the attempt plan. A build failure appears once at the
first affected case. Retained stdout and stderr are
capped at 256 KiB per stream and 16 MiB for the run. JSON results include
`stdout_omitted` and `stderr_omitted` when interpreting truncated output.

| Exit code | Meaning |
| --- | --- |
| `0` | Passed, or a successful list or help request. |
| `1` | A test, build, timeout, or coverage check failed. |
| `2` | Invalid usage, no matching cases, or a runner infrastructure error. |
| `130` | Interrupted. |

To validate changes to the command itself, run the host-command suite from a
compiler checkout. The baseline uses the normal compiler build. The sanitizer
profile needs a compiler built with ASan and UBSan, as in the Linux CI job.

```sh
python test/test_command.py --exe build/goose --profile baseline
python test/test_command.py --exe build-sanitize/goose --profile sanitizer
```

The [compiler test suite](testing.md) covers the broader compiler and runtime.

## Repeat cases and measure coverage

| Task | Options and behavior |
| --- | --- |
| Repeat or shuffle | `--repeat N` reruns selected cases. `--shuffle --seed N` shuffles the case plan reproducibly. With `--bench`, benchmark attempts keep their plan positions and run warmups before samples. |
| Run a property | Name the function `prop_…` and read the attempt's seed with `testing::seed(ctx)`. The seed increments for each repeat. Use `--filter ID --replay SEED` to rerun a specific seed. |
| Replay a local corpus | Name the function `fuzz_…` and read stdin. `--corpus DIR` supplies one input per regular file and `--mutations N` adds deterministic byte mutations. Use `testdata/fuzz/<function>/` for corpus files and pass the directory to `--corpus`. `--reduce NEW_FILE` can save a smaller input for a reproducible assertion failure, abort, crash, or output mismatch. |
| Benchmark a case | Name the function `bench_…` and use `--backend native --bench`. `--warmup` and `--samples` default to two and five. `body_ns` measures the dispatch time inside the executable. Pass a `u64` to `testing::black_box` to keep its computation observable. |

To collect coverage for the first example, run the following command.

```sh
goose test math_test.goose --coverage build/coverage.out --coverage-min 80
```

Coverage counts line and function entries in reachable typed code from each
selected test root before Goose optimization. Imported code contributes entries
when its file is run as a selected test root. Unexecuted entries in a selected
root count toward the threshold, which combines lines and functions.
An incomplete measurement fails the gate. The default format is LCOV.
Use `--coverage-format json` for JSON. Run the same command again to
replace the report at its chosen path. Goose stages JSON and coverage
reports before publishing them as complete files. On POSIX, the published
files are readable and writable by their owner only. Report targets that
alias source files, fixtures, or other inputs discovered by the runner
are rejected. If a build ends before the runner can determine its inputs,
the runner preserves existing output files and reports an infrastructure
error. Use dedicated output paths such as `build/coverage.out`.

Corpus directories can follow Go's `testdata/fuzz/<function>/` layout.
With a function named `fuzz_echo` and input files in its corpus directory,
run `goose test --filter fuzz_echo --corpus testdata/fuzz/fuzz_echo`.
Goose reads the bytes in each file directly.
[Go fuzz corpus layout](https://pkg.go.dev/testing#hdr-Fuzzing)

## Host execution and build inputs

Run tests you trust. Tests execute on the host with your filesystem,
environment, and network access. A process group or Windows Job Object
supervises workers and enforces deadlines. Goose package fetches are
disabled by default. Use `--allow-fetch` to enable them and
`--allow-native-build` to permit C sources, headers, and sidecar builds.

Use `--debug` to enable runtime checks, `-O0`, `-O1`, or `-O2` to
choose the Goose optimization level, and `--cc` to select a native C
toolchain. `--cache` reuses generated C for eligible offline JIT builds
under `GOOSE_HOME/build/test-c-v1`. The runner still compiles the generated
C with TinyCC and executes each attempt. Coverage, embedded data, native
build inputs, and external packages can make a build ineligible for caching.
