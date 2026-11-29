// Assertions and a typed, synchronous lifecycle for Goose test cases.
namespace testing;

import exception;
import math;
import os;

struct TestContext {
    label:       u8[],
    seed:        u64,
    deadline_ns: i64,
    scratch:     u8[],
    fixtures:    u8[],
    failures:    i64,
    diagnostics: u8[>..],
}

enum TestStatus { Passed, Failed, Skipped }

struct CaseResult {
    status:          TestStatus,
    reason:          u8[],
    teardown_reason: u8[],
    diagnostics:     u8[],
    failures:        i64,
}

struct CaseStop { skipped: bool, reason: u8[] }

fn equal(a, b) -> bool { a == b }

// Check tolerance before equality (including signed zero and equal infinities).
// For opposite signs, divide before subtracting if the subtraction overflows.
fn near(a: f64, b: f64, abs_tol: f64 = 1e-9, rel_tol: f64 = 1e-9) -> bool {
    if !::is_finite(abs_tol) || !::is_finite(rel_tol) || abs_tol < 0.0 || rel_tol < 0.0 { return false; }
    if a == b { return true; }
    if !::is_finite(a) || !::is_finite(b) { return false; }
    let aa = if a < 0.0 { -a } else { a };
    let bb = if b < 0.0 { -b } else { b };
    let scale = if aa > bb { aa } else { bb };
    let diff = if a > b { a - b } else { b - a };
    if ::is_finite(diff) {
        return diff <= abs_tol || diff / scale <= rel_tol;
    }
    if rel_tol < 1.0 { return false; }
    let small = if aa < bb { aa } else { bb };
    return small / scale <= rel_tol - 1.0;
}

fn limited(s: const u8[:], limit: i64) -> const u8[:] {
    let n = if s.len < limit { s.len } else { limit };
    return s[..n];
}

fn fail(message: const u8[:], file: const u8[:] = src_file(), line: i64 = src_line()) {
    abort(str(limited(file, 512), ":", line, ": ", limited(message, 2048)));
}

fn require(ok: bool, message: const u8[:] = "requirement failed", file: const u8[:] = src_file(), line: i64 = src_line()) {
    if !ok { fail(message, file, line); }
}

fn assert_eq(a, b, file: const u8[:] = src_file(), line: i64 = src_line()) {
    if !equal(a, b) { fail("values are not equal", file, line); }
}

fn assert_ne(a, b, file: const u8[:] = src_file(), line: i64 = src_line()) {
    if equal(a, b) { fail("values are equal", file, line); }
}

fn assert_near(a: f64, b: f64, abs_tol: f64 = 1e-9, rel_tol: f64 = 1e-9,
               file: const u8[:] = src_file(), line: i64 = src_line()) {
    if !near(a, b, abs_tol, rel_tol) { fail("values are not near", file, line); }
}

fn assert_bytes_eq(a: const u8[:], b: const u8[:], file: const u8[:] = src_file(), line: i64 = src_line()) {
    if a != b { fail("byte strings are not equal", file, line); }
}

fn assert_contains(haystack: const u8[:], needle: const u8[:], file: const u8[:] = src_file(), line: i64 = src_line()) {
    if needle.len == 0 { return; }
    if needle.len <= haystack.len {
        for i in haystack.len - needle.len + 1 {
            if haystack[i..i + needle.len] == needle { return; }
        }
    }
    fail("byte string does not contain the expected substring", file, line);
}

fn assert_throws<E, Body>(file: const u8[:] = src_file(), line: i64 = src_line()) {
    let caught = exception::handler<E>(Body);
    if caught.len == 0 { fail("expected a recoverable throw", file, line); }
}

fn log(ctx: TestContext&, message: const u8[:]) {
    if ctx.diagnostics.len >= 8192 { return; }
    for c in limited(message, 8191 - ctx.diagnostics.len) { ctx.diagnostics.push(c); }
    ctx.diagnostics.push('\n');
}

fn check(ctx: TestContext&, ok: bool, message: const u8[:] = "check failed", file: const u8[:] = src_file(), line: i64 = src_line()) {
    if ok { return; }
    ctx.failures += 1;
    if ctx.diagnostics.len < 8192 { log(ctx, str(limited(file, 512), ":", line, ": ", limited(message, 2048))); }
}

fn check_eq(ctx: TestContext&, a, b, file: const u8[:] = src_file(), line: i64 = src_line()) {
    check(ctx, equal(a, b), "values are not equal", file, line);
}

fn require_case(ctx, ok: bool, message: const u8[:] = "requirement failed",
                file: const u8[:] = src_file(), line: i64 = src_line()) {
    if ok { return; }
    check(ctx, false, message, file, line);
    exception::throw(CaseStop { skipped: false, reason: str(limited(message, 2048)) });
}

fn skip(ctx, reason: const u8[:]) {
    exception::throw(CaseStop { skipped: true, reason: str(limited(reason, 2048)) });
}

fn case_label(ctx: TestContext&) -> const u8[:] { return ctx.label[..]; }
fn deadline(ctx: TestContext&) -> i64 { ctx.deadline_ns }
fn seed(ctx: TestContext&) -> u64 { ctx.seed }
extern fn black_box(value: u64) = "gs_test_black_box_u64";
fn scratch_dir(ctx: TestContext&) -> const u8[:] { return ctx.scratch[..]; }
fn fixture_dir(ctx: TestContext&) -> const u8[:] { return ctx.fixtures[..]; }

fn context(label: const u8[:] = "", seed: u64 = 0, deadline_ns: i64 = 0,
           scratch: const u8[:] = "", fixtures: const u8[:] = "") -> TestContext {
    return TestContext { label: str(label), seed: seed, deadline_ns: deadline_ns,
                         scratch: str(scratch), fixtures: str(fixtures), failures: 0, diagnostics: [] };
}

fn runner_number(s: const u8[:]) -> u64 {
    var n: u64 = 0;
    for c in s { n = n * 10 + (c - '0'); }
    return n;
}

fn runner_context() -> TestContext {
    let args = ::args();
    return context(args[1], runner_number(args[2]), runner_number(args[3]) as i64,
                   args[4], args[5]);
}

extern fn phase(value: i32) = "gs_test_phase";
extern fn outcome(status: i32, reason: const u8[:], teardown_reason: const u8[:], diagnostics: const u8[:]) = "gs_test_outcome";

fn no_hook(ctx: TestContext&) {}

// The catch is scoped to each call. Teardown is outside the first handler,
// not a defer, and is attempted once on cooperative returns from setup/body.
fn run_case<Setup, Body, Teardown>(ctx: TestContext&) -> CaseResult {
    fn invoke() {
        phase(2);
        Setup(ctx);
        phase(3);
        Body(ctx);
    }
    fn cleanup() {
        phase(4);
        Teardown(ctx);
    }
    let stopped = exception::handler<CaseStop>(invoke);
    let cleanup_stopped = exception::handler<CaseStop>(cleanup);
    var status = TestStatus.Passed;
    var reason:          u8[>..] = [];
    var teardown_reason: u8[>..] = [];
    for s in stopped {
        status = if s.skipped { TestStatus.Skipped } else { TestStatus.Failed };
        for c in s.reason { reason.push(c); }
    }
    for s in cleanup_stopped {
        status = TestStatus.Failed;
        for c in s.reason { teardown_reason.push(c); }
    }
    if ctx.failures != 0 { status = TestStatus.Failed; }
    return CaseResult { status: status, reason: copy(reason), teardown_reason: copy(teardown_reason),
                        diagnostics: copy(ctx.diagnostics), failures: ctx.failures };
}

fn publish_case(result: CaseResult&) {
    var status: i32 = 0;
    if result.status == TestStatus.Failed { status = 1; }
    if result.status == TestStatus.Skipped { status = 2; }
    outcome(status, result.reason, result.teardown_reason, result.diagnostics);
}
