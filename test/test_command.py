#!/usr/bin/env python3
"""Exercise the installed test command and the standalone testing module."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time
import xml.etree.ElementTree as ET


REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import toolchain as tc


class Suite:
    def __init__(self, exe, directory):
        self.exe = exe
        self.dir = directory
        self.env = dict(os.environ, GOOSE_HOME=str(directory / 'home'))
        for key in ('GOOSE_STDLIB', 'GOOSE_TCCLIB', 'GOOSE_CC'):
            self.env.pop(key, None)
        self.count = 0

    def file(self, name, data):
        path = self.dir / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode())
        return path

    def expect(self, name, **data):
        return self.file(name.removesuffix('.goose') + '.expect.json', json.dumps(data))

    def run(self, *args, code=0, env=None):
        r = subprocess.run([str(self.exe), *map(str, args)], cwd=self.dir,
                           env=self.env | (env or {}), capture_output=True, timeout=90)
        self.count += 1
        assert r.returncode == code, (args, code, r.returncode,
                                      r.stdout[:7000], r.stderr[:3000])
        return r.stdout.decode(errors='replace')

    def test(self, *args, code=0, env=None):
        out = self.run('test', '--format', 'jsonl', *args, code=code, env=env)
        records = [json.loads(line) for line in out.splitlines()]
        assert all(r['version'] == 1 for r in records)
        assert records[-1]['type'] == 'summary'
        return records[:-1]


def smoke(s, backends=('jit', 'native'), flags=()):
    s.file('smoke_test.goose', '''import testing;
fn test_a(ctx: testing::TestContext&) {
    testing::check_eq(ctx, 2 + 2, 4);
    testing::require(testing::near(2.0, 2.0000000001));
    print("smoke");
}
''')
    assert '--backend' in s.run('test', '--help')
    assert '.SS test' in s.run('help', '--man')
    assert '--build-timeout' in s.run('completion', 'bash')
    assert s.run('test', '--list', 'smoke_test.goose').splitlines() == ['smoke_test.goose::test_a']
    for backend in backends:
        [r] = s.test('smoke_test.goose', '--backend', backend, *flags)
        assert (r['status'], r['stdout']) == ('passed', 'smoke\n'), r


def text_report(s):
    def run(*args, **kwargs):
        return s.run('test', *args, **kwargs).replace('\r\n', '\n')

    name = 'math_test.goose'
    s.file(name, '''import testing;
import os;
fn test_add() { print("passing output"); }
fn test_divide(ctx: testing::TestContext&) {
    print("failing stdout");
    write_stderr("failing stderr");
    testing::require_case(ctx, false, "divisor must not be zero");
}
fn test_optional(ctx: testing::TestContext&) { testing::skip(ctx, "not needed"); }
''')
    assert '--color auto|always|never' in run('--help')
    out = run(name, '--jobs', 2, code=1, env={'TERM': 'xterm', 'CLICOLOR_FORCE': '1'})
    assert '\x1b[' not in out, out
    assert re.search(r'^math_test\.goose \.Fs +\[100%\]$', out, re.M), out
    assert 'goose test session' in out and 'backend: jit | jobs: 2\ncollected 3 cases' in out, out
    assert re.search(r'1 failed, 1 passed, 1 skipped in \d+\.\d{2}s', out), out
    assert 'passing output' not in out and 'ERRORS' not in out, out
    redirected = s.dir / 'test-report.txt'
    with redirected.open('wb') as log:
        p = subprocess.run([str(s.exe), 'test', name, '--jobs', '2'], cwd=s.dir, env=s.env,
                           stdout=log, stderr=subprocess.PIPE, timeout=90)
    s.count += 1
    assert p.returncode == 1 and not p.stderr, (p.returncode, p.stderr)
    saved = redirected.read_text(encoding='utf-8')
    assert re.sub(r' in \d+\.\d{2}s', '', saved) == re.sub(r' in \d+\.\d{2}s', '', out), saved
    parts = ['FAILURES', name + '::test_divide', 'divisor must not be zero',
             'Captured stdout', 'failing stdout', 'Captured stderr', 'failing stderr',
             'short test summary', 'FAILED ' + name + '::test_divide']
    assert [out.index(part) for part in parts] == sorted(out.index(part) for part in parts), out
    out = run(name, '-v', code=1)
    assert re.search(r'^math_test\.goose::test_add PASSED +\[33%\]\n.*\npassing output$', out, re.M), out
    assert re.search(r'^math_test\.goose::test_divide FAILED +\[66%\]$', out, re.M), out
    assert re.search(r'^math_test\.goose::test_optional SKIPPED +\[100%\]\nnot needed$', out, re.M), out
    assert out.count('failing stdout') == out.count('failing stderr') == 1, out
    out = run(name, '--fail-fast', code=1)
    assert re.search(r'^math_test\.goose \.F +\[66%\]$', out, re.M), out
    assert '1 not run' in out and '--fail-fast' in out and '[100%]' not in out, out
    assert '\x1b[' in run(name, '--color', 'always', code=1, env={'NO_COLOR': '1'})
    assert '\x1b[' not in run(name, '--color', 'never', code=1)
    run(name, '--color', 'sometimes', code=2)
    assert run(name, '--list', '--color', 'always').splitlines() == [
        name + '::test_add', name + '::test_divide', name + '::test_optional']
    rows = s.test(name, '--color', 'always', code=1)
    assert [r['status'] for r in rows] == ['passed', 'failed', 'skipped'], rows
    xml = ET.fromstring(run(name, '--format', 'junit', '--color', 'always', code=1))
    assert (xml.attrib['tests'], xml.attrib['failures'], xml.attrib['skipped']) == ('3', '1', '1'), xml.attrib
    assert xml.findall('testcase')[1].findtext('system-out') == 'failing stdout\n'

    broken = 'broken_report_test.goose'
    s.file(broken, 'fn test_bad() { missing_report_function(); }\nfn test_blocked() {}\n')
    out = run(name, broken, '--jobs', 2, code=1)
    assert re.search(r'^broken_report_test\.goose E +\[0%\]$', out, re.M), out
    assert re.search(r'^math_test\.goose \.Fs +\[60%\]$', out, re.M), out
    assert ('ERRORS' in out and 'typecheck/source:' in out and 'missing_report_function' in out and
            'ERROR broken_report_test.goose::<build>' in out and '1 failed, 1 error, 1 passed, 1 skipped, 2 not run' in out), out
    # Build failures must also show up if fail-fast prevents *any* case workers.
    out = run(name, broken, '--fail-fast', code=1)
    assert '1 error, 5 not run' in out and '[0%]' in out, out

    # A compile-fail case has an attempt result even though it never launches
    # a case worker. In the text report it still follows the attempt plan.
    negative = 'z_report_compile_fail_test.goose'
    s.file(negative, 'fn main() { unknown_report_function(); }\n')
    s.expect(negative, errors=[dict(stage='typecheck', file=negative, line=1, message='unknown function')])
    out = run(name, negative, '--jobs', 2, code=1)
    assert re.search(r'^math_test\.goose \.Fs +\[75%\]\n' + re.escape(negative) + r' \. +\[100%\]$', out, re.M), out
    assert '1 failed, 2 passed, 1 skipped' in out, out


def json_report(s):
    name = 'json_report_test.goose'
    s.file(name, 'fn test_a() { print("hello"); }\nfn test_b() { abort("failure"); }\nfn test_c() {}\n')
    path = s.dir / 'json-reports' / 'test.json'
    out = s.run('test', name, '--jobs', 2, code=1)
    assert 'goose test session' in out and '1 failed, 2 passed' in out and not path.parent.exists(), out

    def read_report():
        data = json.loads(path.read_text(encoding='utf-8'))
        assert data['version'] == 1, data
        return data['results'], data['summary']

    out = s.run('test', name, '--jobs', 2, '--json', 'json-reports/test.json', code=1)
    rows, summary = read_report()
    assert 'goose test session' in out and '1 failed, 2 passed' in out and '"type":"result"' not in out, out
    assert [(r['id'], r['status']) for r in rows] == [(name + '::test_a', 'passed'),
        (name + '::test_b', 'abort'), (name + '::test_c', 'passed')], rows
    assert rows[0]['stdout'] == 'hello\n' and rows[1]['detail'] == 'failure', rows
    assert (summary['results'], summary['failed'], summary['skipped']) == (3, 1, 0), summary

    # The optional file and JSONL stdout carry exactly the same records from
    # one run. A new run replaces the report instead of appending to it.
    out = s.run('test', name, '--filter', 'test_a', '--json', path, '--format', 'jsonl')
    rows, summary = read_report()
    assert [json.loads(line) for line in out.splitlines()] == [*rows, summary], out
    assert len(rows) == 1 and summary['failed'] == 0, (rows, summary)
    s.run('test', name, '--json', code=2)
    s.run('test', name, '--json', path, '--list', code=2)
    s.run('test', name, '--json', path.parent, code=2)
    s.run('test', name, '--json', path, '--coverage', path, code=2)
    s.run('test', name, '--json', name, code=2)
    assert (s.dir / name).read_bytes().startswith(b'fn test_a()'), name


def live_text_report(s):
    if os.name == 'nt':
        return
    import errno
    import pty
    import select

    s.file('report_live/a_test.goose', '''import os;
import testing;
fn test_first(ctx: testing::TestContext&) {
    while !file_exists("report-second-finished") { sleep_ms(10); }
    while !file_exists("report-release-first") { sleep_ms(10); }
    testing::skip(ctx, "first");
}
''')
    s.file('report_live/b_test.goose', '''import os;
fn test_second() { assert(write_file("report-second-finished", "yes")); }
fn test_third() {
    assert(write_file("report-third-started", "yes"));
    while !file_exists("report-release-last") { sleep_ms(10); }
}
fn test_waiting() { while !file_exists("report-release-last") { sleep_ms(10); } }
fn test_z_unrun() {}
''')

    def check_terminal(term, no_color, interrupt):
        for name in ('report-second-finished', 'report-third-started', 'report-release-first', 'report-release-last'):
            (s.dir / name).unlink(missing_ok=True)
        env = dict(s.env, TERM=term)
        env.pop('NO_COLOR', None)
        if no_color:
            env['NO_COLOR'] = ''
        master, slave = pty.openpty()
        try:
            p = subprocess.Popen([str(s.exe), 'test', 'report_live', '--jobs', '2', '--timeout', '25'],
                                 cwd=s.dir, env=env, stdout=slave, stderr=subprocess.DEVNULL)
        finally:
            os.close(slave)
        output = b''

        def read_until(predicate):
            nonlocal output
            until = time.monotonic() + 15
            while not predicate():
                left = until - time.monotonic()
                assert left > 0, output
                if not select.select([master], [], [], min(left, .05))[0]:
                    continue
                try:
                    data = os.read(master, 8192)
                except OSError as e:
                    if e.errno != errno.EIO:  # Linux PTYs return EIO when the slave closes.
                        raise
                    data = b''
                if not data:
                    break
                output += data
            assert predicate(), output

        try:
            read_until(lambda: b'collected 5 cases' in output)
            # The second worker moved on to the third case, so the second
            # outcome is ready but must not be displayed ahead of the first.
            read_until(lambda: (s.dir / 'report-third-started').exists())
            assert b'b_test.goose' not in output, output
            s.file('report-release-first', '')
            read_until(lambda: b'report_live/b_test.goose ' in output)
            assert p.poll() is None and b' in ' not in output, output
            assert b'[20%]' in output and b'[100%]' not in output, output
            assert (b'\x1b[' in output) == (term != 'dumb' and not no_color), output
            if interrupt:
                p.send_signal(signal.SIGINT)
                read_until(lambda: b'not run in ' in output)
                assert p.wait(timeout=8) == 130 and b'Interrupted' in output and b'[100%]' not in output, output
            else:
                s.file('report-release-last', '')
                read_until(lambda: b'4 passed, 1 skipped' in output)
                assert p.wait(timeout=8) == 0 and b'[100%]' in output, output
        finally:
            if p.poll() is None:
                p.send_signal(signal.SIGINT)
                p.wait(timeout=8)
            os.close(master)
        s.count += 1

    check_terminal('xterm', False, True)
    check_terminal('xterm', True, False)
    check_terminal('dumb', False, False)


def compile_failures(s):
    for stage, source, message in (
        ('parse', 'fn main( {\n', 'parameter'),
        ('resolve', 'namespace alias = Missing;\n', 'unknown namespace Missing'),
        ('typecheck', 'fn main() { unavailable(); }\n', 'unknown function: unavailable'),
    ):
        name = f'{stage}_compile_fail_test.goose'
        s.file(name, source)
        exp = dict(stage=stage, file=name, line=1, message=message)
        s.expect(name, errors=[exp])
        assert '::compile_fail' in s.run('test', '--list', name)
        assert s.test(name)[0]['status'] == 'passed'
        s.expect(name, errors=[exp | {'stage': 'resolve' if stage != 'resolve' else 'parse'}])
        assert s.test(name, code=1)[0]['status'] == 'diagnostic_mismatch'
    name = 'entry_compile_fail_test.goose'
    s.file(name, 'namespace example;\nfn main() {}\nfn main(value: i64) {}\n')
    missing_main = 'program needs exactly one global fn main()'
    exp = dict(stage='typecheck', file=name, line=2, col=1, message=missing_main)
    s.expect(name, errors=[exp])
    assert s.test(name)[0]['status'] == 'passed'
    for change in ({'line': 3}, {'stage': 'resolve'}):
        s.expect(name, errors=[exp | change])
        [row] = s.test(name, code=1)
        assert row['status'] == 'diagnostic_mismatch', row
        assert f'{name}:2: error: {missing_main}' in row['stderr'], row
    name = 'dependency_compile_fail_test.goose'
    s.file(name, 'import missing from "goose-test/no-such-package@v99";\n')
    exp = dict(stage='resolve', file=name, line=1, message='is not fetched')
    s.expect(name, errors=[exp])
    [r] = s.test(name, code=1)
    assert 'resolve/dependency' in r['stderr'], r
    s.expect(name, errors=[exp | {'message': 'cannot find `git`'}])
    [r] = s.test(name, '--allow-fetch', code=1, env={'PATH': str(s.dir / 'no-tools')})
    assert 'resolve/toolchain' in r['stderr'], r
    s.file(name, 'import .unreadable;\n')
    (s.dir / 'unreadable.goose').mkdir()
    s.expect(name, errors=[exp | {'message': 'cannot open file'}])
    [r] = s.test(name, code=1)
    assert 'resolve/input_io' in r['stderr'], r
    name = 'embed_compile_fail_test.goose'
    for expr in ('embed_file("missing.bin")', 'embed_shader("missing.frag")',
                 r'embed_shader("frag", "#include \"missing.glsl\"")'):
        s.file(name, f'fn main() {{ print({expr}); }}\n')
        s.expect(name, errors=[dict(stage='typecheck', file=name, line=1, message='embed_')])
        [r] = s.test(name, code=1)
        assert 'typecheck/input_io' in r['stderr'], r
    name = 'warnings_compile_fail_test.goose'
    s.file(name, 'extern "first" fn a(); extern "second" fn b();\nfn main() { unavailable(); }\n')
    error = dict(stage='typecheck', file=name, line=2, message='unknown function: unavailable')
    warning = dict(stage='parse', file=name, line=1, message='is deprecated')
    s.expect(name, errors=[error], warnings=[warning, warning | {'message': 'extern "first"'}])
    assert s.test(name)[0]['status'] == 'passed'
    first_only = warning | {'message': 'extern "first"'}
    s.expect(name, errors=[error], warnings=[first_only, first_only])
    assert s.test(name, code=1)[0]['status'] == 'diagnostic_mismatch'


def lifecycle(s):
    name = 'lifecycle_test.goose'
    s.file(name, '''import testing;
fn setup_test(ctx: testing::TestContext&) {
    print("setup");
    if testing::case_label(ctx) == "lifecycle_test.goose::test_setup" { testing::skip(ctx, "setup skip"); }
}
fn teardown_test(ctx: testing::TestContext&) {
    print("teardown");
    if testing::case_label(ctx) == "lifecycle_test.goose::test_both" { testing::require_case(ctx, false, "teardown failed"); }
    if testing::case_label(ctx) == "lifecycle_test.goose::test_teardown_abort" { abort("teardown abort"); }
}
fn test_setup() { abort("body should not run"); }
fn test_body(ctx: testing::TestContext&) { testing::skip(ctx, "body skip"); }
fn test_both(ctx: testing::TestContext&) { testing::skip(ctx, "original reason"); }
fn test_require(ctx: testing::TestContext&) { testing::require_case(ctx, false, "cooperative failure"); }
fn test_hard() { testing::require(false, "hard abort"); }
fn test_teardown_abort() { }
fn test_early() { exit(0); }
''')
    s.expect(name, cases={'test_hard': {'abort': {'message': 'hard abort'}},
                          'test_teardown_abort': {'abort': {'message': 'teardown abort', 'phase': 'teardown'}}})
    for backend in ('jit', 'native'):
        rs = {r['id'].split('::')[-1]: r for r in s.test(name, '--backend', backend, '--jobs', 3, code=1)}
        assert [(rs[k]['status'], rs[k]['stdout']) for k in ('test_setup', 'test_body', 'test_both', 'test_require', 'test_hard')] == [
            ('skipped', 'setup\nteardown\n'), ('skipped', 'setup\nteardown\n'),
            ('failed', 'setup\nteardown\n'), ('failed', 'setup\nteardown\n'), ('passed', 'setup\n')], rs
        assert 'original reason' in rs['test_both']['detail'] and 'teardown failed' in rs['test_both']['detail']
        assert rs['test_early']['status'] == 'early_exit'
        assert rs['test_teardown_abort']['phase'] == 'teardown'
    xml = ET.fromstring(s.run('test', name, '--filter', 'test_setup', '--format', 'junit'))
    assert xml.attrib['skipped'] == '1' and xml.find('testcase/skipped') is not None


def whole_program(s):
    name = 'threads_test.goose'
    s.file(name, '''thread_fn task() { print("thread"); }
fn test_plain() { print("plain"); }
fn test_threaded() { thread_wait(thread_spawn(task)); }
''')
    [r] = s.test(name, '--filter', 'test_plain', code=1)
    assert r['status'] == 'backend_unsupported' and '--backend native' in r['detail'], r
    out = s.run('test', name, '--filter', 'test_plain', code=1)
    assert 'ERRORS' in out and 'ERROR threads_test.goose::<build>' in out and '--backend native' in out, out
    [r] = s.test(name, '--backend', 'native', '--exclude', 'test_threaded')
    assert r['stdout'] == 'plain\n', r
    [r] = s.test(name, '--backend', 'native', '--filter', 'test_threaded')
    assert r['stdout'] == 'thread\n', r


def terminal(s):
    name = 'arbitration_test.goose'
    s.file(name, '''import os;
thread_fn do_abort(ms: i64) { sleep_ms(ms); abort("winner"); }
thread_fn do_exit(ms: i64) { sleep_ms(ms); exit(1); }
fn test_abort_first() { thread_spawn(do_abort, 0); thread_spawn(do_exit, 250); sleep_ms(1000); }
fn test_exit_first() { thread_spawn(do_exit, 0); thread_spawn(do_abort, 250); sleep_ms(1000); }
fn test_race() { thread_spawn(do_abort, 0); thread_spawn(do_exit, 0); sleep_ms(1000); }
fn test_contained() { thread_wait(thread_spawn_contained(do_abort, 0)); }
''')
    s.expect(name, abort={'message': 'winner'}, cases={'test_contained': {'abort': None}})
    backend = ('--backend', 'native')
    [r] = s.test(name, *backend, '--filter', 'abort_first')
    assert (r['terminal'], r['raw_status']) == ('abort', 1), r
    [r] = s.test(name, *backend, '--filter', 'exit_first', code=1)
    assert (r['terminal'], r['raw_status'], r['status']) == ('exit', 1, 'abort_mismatch'), r
    [r] = s.test(name, *backend, '--filter', 'contained')
    assert (r['terminal'], r['raw_status']) == ('complete', 0), r
    # Neither winner is required, but every result must agree with its winner.
    s.expect(name, cases={'test_race': {'abort': {'message': 'winner'}}})
    raw = subprocess.run([str(s.exe), 'test', name, *backend, '--filter', 'race',
                          '--repeat', '8', '--format', 'jsonl'], cwd=s.dir, env=s.env,
                         capture_output=True, timeout=90)
    rows = [json.loads(x) for x in raw.stdout.splitlines()][:-1]
    assert len(rows) == 8 and raw.returncode == int(any(r['terminal'] == 'exit' for r in rows)), raw
    for r in rows:
        assert (r['terminal'], r['status'], r['raw_status']) in {
            ('abort', 'passed', 1), ('exit', 'abort_mismatch', 1)}, r
    name = 'loader_test.goose'
    s.file(name, 'extern "not-a-real-goose-library" { fn unavailable(); }\nfn test_loader() { unavailable(); }\n')
    s.expect(name, abort={'message': 'cannot load'})
    for b in ('jit', 'native'):
        [r] = s.test(name, '--backend', b, code=1)
        assert (r['status'], r['phase'], r['terminal']) == ('abort_mismatch', 'backend_setup', 'panic'), r


def custom_harness(s):
    name = 'harness.goose'
    s.file(name, '''import testing;
import exception;
fn begin(ctx: testing::TestContext&) {
    if testing::case_label(ctx) == "setup" { testing::skip(ctx, "setup skip"); }
}
fn body(ctx: testing::TestContext&) {
    if testing::case_label(ctx) == "body" { testing::skip(ctx, "body skip"); }
    if testing::case_label(ctx) == "require" { testing::require_case(ctx, false, "required"); }
    if testing::case_label(ctx) == "hard" { testing::require(false, "hard"); }
    testing::check_eq(ctx, 1, 2);
    testing::check(ctx, false, "second");
}
fn finish(ctx: testing::TestContext&) {
    print("teardown");
    if testing::case_label(ctx) == "body" { testing::require_case(ctx, false, "teardown failed"); }
}
fn throw_i64() { exception::throw(17); }
fn main() {
    testing::assert_throws<i64>(throw_i64);
    testing::assert_contains("abc", "bc");
    testing::assert_bytes_eq("x", "x");
    testing::assert_near(1.0, 1.0);
    testing::assert_ne(1, 2);
    testing::assert_eq(1, 1);
    assert(!testing::near(1.7e308, -1.7e308, 1.7e308, 1.5));
    assert(testing::near(1.7e308, -1.7e308, 0.0, 2.0));
    assert(!testing::near(0.0, -0.0, -1.0));
    assert(testing::near(0.0, -0.0));
    let av = args();
    if av.len > 1 {
        var hard = testing::context("hard");
        testing::run_case(hard, begin, body, finish);
    }
    var a = testing::context("setup");
    let ra = testing::run_case(a, begin, body, finish);
    assert(ra.status == testing::TestStatus.Skipped && ra.reason == "setup skip");
    var b = testing::context("body");
    let rb = testing::run_case(b, begin, body, finish);
    assert(rb.status == testing::TestStatus.Failed && rb.reason == "body skip" && rb.teardown_reason == "teardown failed");
    var c = testing::context("require");
    let rc = testing::run_case(c, begin, body, finish);
    assert(rc.status == testing::TestStatus.Failed && rc.reason == "required");
    var d = testing::context("check");
    let rd = testing::run_case(d, begin, body, finish);
    assert(rd.status == testing::TestStatus.Failed && rd.failures == 2);
}
''')
    s.file(name, 'import os;\n' + (s.dir / name).read_text())
    assert s.run('run', name) == 'teardown\n' * 4
    assert not s.run('run', name, '--', 'hard', code=1)
    app = s.dir / ('harness.exe' if os.name == 'nt' else 'harness')
    s.run('build', name, '-o', app)
    for tail, status, stdout in (([], 0, b'teardown\n' * 4), (['hard'], 1, b'')):
        r = subprocess.run([str(app), *tail], cwd=s.dir, env=s.env, capture_output=True, timeout=30)
        assert (r.returncode, r.stdout) == (status, stdout), r


def advanced(s):
    name = 'advanced_test.goose'
    s.file(name, '''import testing;
import os;
fn prop_seed(ctx: testing::TestContext&) { print(testing::seed(ctx)); }
fn bench_work() { testing::black_box(17); }
fn fuzz_bytes() {
    var text: u8[>..] = [];
    read_stdin(text);
    for b in text { if b == '!' { abort("bang"); } }
    print(text.len);
}
''')
    rows = s.test(name, '--seed', 42, '--repeat', 2)
    assert [(r['seed'], r['stdout']) for r in rows] == [(42, '42\n'), (43, '43\n')]
    assert s.test(name, '--replay', 43)[0]['stdout'] == '43\n'
    rows = s.test(name, '--backend', 'native', '--bench', '--filter', 'bench_work', '--warmup', 1, '--samples', 2)
    assert [r['attempt'] for r in rows] == [1, 2] and all(r['body_ns'] > 0 for r in rows), rows
    out = s.run('test', name, '--backend', 'native', '--bench', '--filter', 'bench_work', '--warmup', 1, '--samples', 2)
    assert 'BENCHMARKS' in out and re.search(r'bench_work \[attempt 2\]: [1-9]\d* ns', out), out
    assert 'collected 3 cases' in out and '[100%]' in out and '2 passed' in out, out
    s.file('corpus/a', 'ABC')
    assert [r['stdout'] for r in s.test(name, '--filter', 'fuzz_bytes', '--corpus', 'corpus')] == ['3\n']
    s.file('corpus/b', 'some!text')
    s.test(name, '--filter', 'fuzz_bytes', '--corpus', 'corpus', '--reduce', 'reduced', code=1)
    assert (s.dir / 'reduced').read_bytes() == b'!'


def outputs_and_timeout(s):
    name = 'flood_test.goose'
    s.file(name, '''import os;
fn test_flood() {
    for i in 350000 { write_stdout("x"); }
    write_stdout("A");
    write_stderr("raw");
}
''')
    s.file('stdout.bin', b'x' * 350000 + b'B')
    s.file('stderr.bin', b'raw')
    s.expect(name, stdout='stdout.bin', stderr='stderr.bin')
    [r] = s.test(name, code=1)
    assert r['status'] == 'output_mismatch' and r['stdout_mismatch'] == 350000
    assert len(r['stdout']) == 262144 and r['stdout_omitted'] == 87857
    assert s.test(name, '--update-snapshots')[0]['status'] == 'passed'
    assert (s.dir / 'stdout.bin').read_bytes() == b'x' * 350000 + b'A'
    s.run('test', name, '--update-snapshots', '--repeat', 2, code=2)
    assert s.test(name)[0]['status'] == 'passed'
    s.file('budget_test.goose', 'extern fn flood();\nfn test_budget() { flood(); }\n')
    s.file('budget_test.build', 'c_sources = ["budget.c"];\n')
    s.file('budget.c', '''#include <stdio.h>
#include <string.h>
void flood(void) {
    char bytes[4096];
    memset(bytes, 'X', sizeof bytes);
    for (int i = 0; i < 65; ++i) {
        fwrite(bytes, 1, sizeof bytes, stdout);
        fwrite(bytes, 1, sizeof bytes, stderr);
    }
}
''')
    rows = s.test('budget_test.goose', '--backend', 'native', '--allow-native-build', '--repeat', 33, '--jobs', 4)
    assert len(rows) == 33 and all(r['status'] == 'passed' for r in rows)
    retained = sum(len(r[k]) for r in rows for k in ('stdout', 'stderr'))
    # Successful build output shares the budget but is not in the case rows.
    assert 15 * 1024 * 1024 <= retained <= 16 * 1024 * 1024, retained
    for r in rows:
        for k in ('stdout', 'stderr'):
            assert len(r[k]) <= 256 * 1024 and len(r[k]) + r[k + '_omitted'] == 65 * 4096
    s.file('timeout_test.goose', 'import os;\nfn test_sleep() { sleep_ms(30000); }\n')
    [r] = s.test('timeout_test.goose', '--timeout', '.2', code=1)
    assert r['status'] == 'timeout', r
    if os.name != 'nt':
        p = subprocess.Popen([str(s.exe), 'test', 'timeout_test.goose'], cwd=s.dir, env=s.env,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            time.sleep(.5)
            p.send_signal(signal.SIGINT)
            p.communicate(timeout=8)
            assert p.returncode == 130
        finally:
            if p.poll() is None:
                p.kill()
                p.communicate()


def environment_overlays(s):
    name = 'environment_overlays_test.goose'
    s.file(name, '''import os;
fn show(key: const u8[:]) {
    var value: u8[>..] = [];
    if env(key, value) { print(str("set:", value)); }
    else { print("unset"); }
}
fn show_env() {
    show("TEST_MODE");
    show("test_mode");
    show("TEST_ÉTAT");
    show("test_état");
}
fn test_case_set() { show_env(); }
fn test_case_unset() { show_env(); }
fn test_file() { show_env(); }
''')
    windows = os.name == 'nt'
    inherited = {'TEST_MODE': 'parent', 'test_état': 'ตั้งต้นเล็ก'}
    if not windows:
        inherited.update(test_mode='parent lower', TEST_ÉTAT='ตั้งต้น')
    s.expect(name, env={'TEST_MODE': 'file', 'TEST_ÉTAT': 'ไฟล์'}, cases={
        'test_case_set': {'env': {'test_mode': 'case', 'test_état': 'กรณี'}},
        'test_case_unset': {'env': {'test_mode': None, 'test_état': None}},
    })

    def output(*values):
        return ''.join('unset\n' if value is None else f'set:{value}\n' for value in values)

    for backend in ('jit', 'native'):
        def check(expected, *options):
            rows = s.test(name, '--backend', backend, *options, env=inherited)
            assert [(r['status'], r['stdout']) for r in rows] == [
                ('passed', text) for text in expected], rows

        file_values = ('file', 'file', 'ไฟล์', 'ไฟล์') if windows else (
            'file', 'parent lower', 'ไฟล์', 'ตั้งต้นเล็ก')
        case_values = ('case', 'case', 'กรณี', 'กรณี') if windows else ('file', 'case', 'ไฟล์', 'กรณี')
        unset_values = (None, None, None, None) if windows else ('file', None, 'ไฟล์', None)
        check([output(*values) for values in (case_values, unset_values, file_values)])

        set_cli = ('--env', 'test_mode=cli', '--env', 'test_état=คำสั่ง')
        lower_unset = ('--unset-env', 'test_mode', '--unset-env', 'test_état')
        unset_cli = ('--unset-env', 'TEST_MODE', '--unset-env', 'TEST_ÉTAT') if windows else lower_unset
        cli_values = ('cli', 'cli', 'คำสั่ง', 'คำสั่ง') if windows else ('file', 'cli', 'ไฟล์', 'คำสั่ง')
        check([output(*cli_values)] * 3, *set_cli)
        check([output(*unset_values)] * 3, *lower_unset)
        check([output(*unset_values)] * 3, *set_cli, *unset_cli)
        check([output(*cli_values)] * 3, *unset_cli, *set_cli)

    for upper, lower in (('TEST_MODE', 'test_mode'), ('TEST_ÉTAT', 'test_état')):
        s.expect(name, env={upper: 'upper', lower: 'lower'})
        s.run('test', name, '--list', code=2 if windows else 0)


def context(s):
    environment_overlays(s)
    s.file('header.h', 'static int32_t from_header(void) { return 17; }\n')
    name = 'src/paths_test.goose'
    s.file(name, '''import os;
extern fn from_header() -> i32;
let build_value = from_header();
let case_text = read_case();
fn read_case() -> u8[>..] {
    var out: u8[>..] = [];
    assert(env("GOOSE_CASE_TEST", out));
    assert(read_file("local.txt", out));
    return out;
}
fn test_paths() {
    assert(build_value == 17);
    assert(case_text == "env:case");
    var text: u8[>..] = [];
    assert(read_file(str(resource_dir(), "resource.txt"), text));
    assert(text == "resource");
    var input: u8[>..] = [];
    read_stdin(input);
    assert(input == "fixture");
}
''')
    s.file('src/resource.txt', 'resource')
    s.file('src/input.txt', 'fixture')
    s.file('src/case/local.txt', 'case')
    s.expect(name, cwd='case', stdin='input.txt', env={'GOOSE_CASE_TEST': 'env:'})
    for backend in ('jit', 'native'):
        [r] = s.test(name, '--backend', backend, '--include', 'header.h', '--allow-native-build')
        assert r['status'] == 'passed', r


def build_supervision(s):
    name = 'parallel_test.goose'
    s.file(name, 'extern fn helper_value() -> i32;\nfn main() { assert(helper_value() == 17); }\n')
    s.file('parallel_test.build', 'c_sources = ["parallel_helper.c"];\n')
    s.file('parallel_helper.c', '#include <stdint.h>\nint32_t helper_value(void) { return 17; }\n')
    exe = str(s.exe)
    tests = [exe, 'test', '--backend', 'native', '--allow-native-build', name]
    suffix = '.exe' if os.name == 'nt' else ''
    with open(s.dir / 'parallel.log', 'w+b') as log:
        children = [subprocess.Popen(args, cwd=s.dir, env=s.env, stdout=log, stderr=log) for args in
                    (tests, tests, [exe, 'build', name, '-o', 'ordinary' + suffix])]
        try:
            assert [p.wait(timeout=90) for p in children] == [0, 0, 0], log.read(5000)
        finally:
            for p in children:
                if p.poll() is None:
                    p.kill()
                    p.wait()
    subprocess.run([str(s.dir / ('ordinary' + suffix))], cwd=s.dir, env=s.env, check=True, timeout=10)
    s.count += 4
    if os.name == 'nt':
        return
    s.file('descendant_test.goose', 'extern fn descendant();\nfn test_pipes() { descendant(); }\n')
    s.file('descendant_test.build', 'c_sources = ["descendant.c"];\n')
    s.file('descendant.c', '''#include <stdlib.h>
#include <unistd.h>
void descendant(void) {
    pid_t child = fork();
    if (child < 0) exit(2);
    if (!child) { sleep(30); _exit(0); }
}
''')
    [r] = s.test('descendant_test.goose', '--backend', 'native', '--allow-native-build', '--timeout', '2')
    assert r['status'] == 'passed', r
    tool = s.file('mock-cc', f'#!{sys.executable}\n' + '''import os, subprocess, sys
if '--version' in sys.argv:
    print('clang version 99.0.0')
    sys.exit(0)
for _ in range(96):
    os.write(2, b'x' * 16384)
subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
sys.exit(23)
''')
    tool.chmod(0o755)
    s.file('tool_test.goose', 'fn test_a() {}\n')
    [r, *_] = s.test('tool_test.goose', '--backend', 'native', '--cc', tool,
                      '--verbose', '--build-timeout', '4', code=1)
    assert r['status'] == 'build_error' and len(r['stderr']) == 262144, (r['status'], len(r['stderr']))
    # A cached checkout lock is shared with regular package resolution. Hold it
    # with an independent descriptor so the compiler worker cannot acquire it.
    import fcntl
    lock = s.dir / 'home/pkg/host.invalid/org/repo/v1.lock'
    lock.parent.mkdir(parents=True, exist_ok=True)
    s.file('locked_test.goose', 'import locked from "host.invalid/org/repo@v1";\nfn test_a() {}\n')
    with lock.open('wb') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        [r, *_] = s.test('locked_test.goose', '--allow-fetch', '--build-timeout', '1', code=1)
        assert r['status'] == 'build_timeout', r
        previous = s.file('locked-report.json', 'previous report')
        s.run('test', 'locked_test.goose', '--allow-fetch', '--build-timeout', '1',
              '--json', previous, code=2)
        assert previous.read_bytes() == b'previous report'



def coverage(s):
    name = 'cover_test.goose'
    s.file(name, 'fn helper() -> i64 {\n    return 7;\n}\nfn test_a() {\n    assert(helper() == 7);\n}\nfn test_b() {\n    print("uncovered");\n}\n')
    for backend in ('jit', 'native'):
        for level in ('-O0', '-O2'):
            s.test(name, '--filter', 'test_a', '--backend', backend, level,
                   '--coverage', 'cover.json', '--coverage-format', 'json')
            r = json.loads((s.dir / 'cover.json').read_text())
            assert r['complete'] and {(i['line'], i['function'], i['hit']) for i in r['items']} == {
                (1, 'helper', True), (2, '', True), (4, 'test_a', True),
                (5, '', True), (7, 'test_b', False), (8, '', False)}, r
    s.test(name, '--filter', 'test_a', '--coverage', 'cover.info', '--coverage-min', '100', code=1)
    root = 'coverage_import_test.goose'
    helper = 'coverage_helper_test.goose'
    s.file(root, 'import .coverage_helper_test;\nfn test_root() { assert(value(true) == 1); }\n')
    s.file(helper, """fn value(flag: bool) -> i64 {
    if flag {
        return 1;
    }
    return 2;
}
fn test_helper() { assert(value(false) == 2); }
""")
    for backend in ('jit', 'native'):
        for level in ('-O0', '-O2'):
            args = (root, '--backend', backend, level, '--coverage-min', 100)
            s.test(*args, '--coverage', 'root.json', '--coverage-format', 'json')
            report = json.loads((s.dir / 'root.json').read_text())
            assert report['complete'] and report['items'], report
            assert all(Path(item['file']).name == root and item['hit'] for item in report['items']), report
            s.test(*args, '--coverage', 'root.info')
            paths = [Path(line[3:]).name for line in (s.dir / 'root.info').read_text().splitlines()
                     if line.startswith('SF:')]
            assert paths == [root], paths
    s.test(root, helper, '--coverage', 'roots.json', '--coverage-format', 'json')
    report = json.loads((s.dir / 'roots.json').read_text())
    by_location = {(Path(i['file']).name, i['line'], i['function']): i['hit'] for i in report['items']}
    assert report['complete'] and by_location[(root, 2, 'test_root')], report
    assert not by_location[(helper, 3, '')] and by_location[(helper, 5, '')], report
    name = 'partial_test.goose'
    s.file(name, 'fn test_first() { abort("stop"); }\nfn test_second() {}\n')
    records = s.test(name, '--fail-fast', '--coverage', 'partial.json', '--coverage-format', 'json', code=1)
    assert records[-1]['status'] == 'coverage_failure' and not json.loads((s.dir / 'partial.json').read_text())['complete']


def benchmark_shuffle(s):
    name = 'shuffle_bench_test.goose'
    s.file(name, """import os;
fn record(tag: const u8[:]) { assert(append_file("shuffle-order.txt", tag)); }
fn record_timing_attempt(tag: const u8[:]) {
    record(tag);
    var order: u8[>..] = [];
    assert(read_file("shuffle-order.txt", order));
    var count = 0;
    for ch in order { if ch == tag[0] { count++; } }
    print(count);
}
fn test_a() { record("a"); }
fn bench_one() { record_timing_attempt("A"); }
fn test_b() { record("b"); }
fn test_c() { record("c"); }
fn bench_two() { record_timing_attempt("B"); }
fn test_d() { record("d"); }
""")
    flags = (name, '--backend', 'native', '--bench', '--warmup', 2, '--samples', 2)
    trace = s.dir / 'shuffle-order.txt'
    tags = {'bench_one': 'A', 'bench_two': 'B', 'test_a': 'a', 'test_b': 'b',
            'test_c': 'c', 'test_d': 'd'}

    def run(*opts):
        trace.unlink(missing_ok=True)
        rows = s.test(*flags, *opts)
        attempts = [(r['id'], r['attempt'], r['stdout'].strip()) for r in rows]
        assert len(attempts) == 8 and all(r['status'] == 'passed' for r in rows), rows
        actual = trace.read_text()
        expected = ''.join(tags[case.split('::')[-1]] for case, _, _ in attempts)
        assert actual == expected.replace('AA', 'AAAA').replace('BB', 'BBBB'), actual
        assert [(attempt, stdout) for case, attempt, stdout in attempts if '::bench_' in case] == [
            (1, '3'), (2, '4'), (1, '3'), (2, '4')], attempts
        return attempts, actual

    baseline, baseline_trace = run()
    shuffled, shuffled_trace = run('--shuffle', '--seed', 1, '--json', 'shuffle-report.json')
    assert (shuffled, shuffled_trace) == run('--shuffle', '--seed', 1)
    assert shuffled != baseline and shuffled_trace != baseline_trace, shuffled
    assert [i for i, char in enumerate(shuffled_trace) if char.isupper()] == [
        i for i, char in enumerate(baseline_trace) if char.isupper()], shuffled_trace
    assert [(r['id'], r['attempt'], r['stdout'].strip()) for r in
            json.loads((s.dir / 'shuffle-report.json').read_text())['results']] == shuffled
    trace.unlink()
    xml = ET.fromstring(s.run('test', *flags, '--shuffle', '--seed', 1, '--format', 'junit'))
    assert [node.attrib['name'] for node in xml.findall('testcase')] == [row[0] for row in shuffled]
    assert trace.read_text() == shuffled_trace


def artifact_cache(s):
    root = 'cached_test.goose'
    cache = s.dir / 'home/build/test-c-v1'
    s.file(root, 'import .cache_helper;\nfn test_cached() { print(value()); }\n')
    s.file('cache_helper.goose', 'fn value() -> i64 { 11 }\n')
    assert not s.test(root)[0]['cache_hit'] and not cache.exists()
    first = s.test(root, '--cache')[0]
    second = s.test(root, '--cache')[0]
    assert (first['cache_hit'], second['cache_hit'], second['stdout']) == (False, True, '11\n')
    assert second['tinycc_us'] > 0
    [artifact] = list(cache.glob('*.c-cache'))
    digest, content = artifact.read_bytes().split(b'\n', 1)
    key = artifact.stem.encode()
    assert hashlib.sha256(b'64:' + key + content).hexdigest().encode() == digest
    artifact.write_bytes(b'\n' + content)
    assert not s.test(root, '--cache')[0]['cache_hit']
    assert s.test(root, '--cache')[0]['cache_hit']
    s.file('cache_helper.goose', 'fn value() -> i64 { 22 }\n')
    changed = s.test(root, '--cache')[0]
    assert (changed['cache_hit'], changed['stdout']) == (False, '22\n')
    assert not s.test(root, '--cache', '--debug')[0]['cache_hit']
    assert not s.test(root, '--cache', '--allow-native-build')[0]['cache_hit']
    s.file('cached_test.build', 'output = "ordinary";\n')
    assert not s.test(root, '--cache')[0]['cache_hit']
    embedded = 'cache_embed_test.goose'
    s.file('cache_data', b'A')
    s.file(embedded, 'fn test_embed() { print(embed_file("cache_data")); }\n')
    assert not s.test(embedded, '--cache')[0]['cache_hit']
    s.file('cache_data', b'B')
    changed = s.test(embedded, '--cache')[0]
    assert (changed['cache_hit'], changed['stdout']) == (False, 'B\n')


def sanitizer(s):
    flags = ('--backend', 'native', '--native-sanitizers')
    smoke(s, ('native',), ('--native-sanitizers',))
    name = 'overflow_test.goose'
    s.file(name, '''import os;
extern fn checked_add(a: i32) -> i32;
fn test_overflow() {
    var input: u8[>..] = [];
    assert(read_line(input));
    if input == "max" { print(checked_add(2147483647)); }
    abort("expected abort");
}
''')
    s.file('helper.c', '#include <stdint.h>\nint32_t checked_add(int32_t n) { return n + 1; }\n')
    s.file('overflow_test.build', 'c_sources = ["helper.c"];\n')
    s.file('input', 'max\n')
    s.expect(name, stdin='input', abort={'message': 'expected abort'})
    [r] = s.test(name, *flags, '--allow-native-build', code=1)
    assert r['status'] == 'sanitizer_error' and r['raw_status'] != 0 and 'signed integer overflow' in r['stderr'], r
    reports = s.dir / 'ubsan-log'
    [r] = s.test(name, *flags, '--allow-native-build', code=1,
                 env={'UBSAN_OPTIONS': f'halt_on_error=1:log_path={reports}'})
    assert r['status'] == 'sanitizer_error' and r['raw_status'] != 0 and 'signed integer overflow' not in r['stderr'], r
    assert any(b'signed integer overflow' in log.read_bytes() for log in s.dir.glob('ubsan-log.*'))
    s.file('overflow_test.build', 'cmake_target = "overflow_helper";\n')
    s.file('CMakeLists.txt', '''cmake_minimum_required(VERSION 3.20)
project(overflow_helper C)
add_library(overflow_helper STATIC helper.c)
''')
    [r] = s.test(name, *flags, '--allow-native-build', code=1)
    assert r['status'] == 'sanitizer_error' and 'signed integer overflow' in r['stderr'], r
    s.file('helper.c', '''#include <stdint.h>
#include <stdlib.h>
int32_t checked_access(int32_t index) {
    int32_t *values = malloc(sizeof *values);
    if (!values) abort();
    values[0] = 0;
    int32_t result = ((volatile int32_t *)values)[index];
    free(values);
    return result;
}
''')
    s.file(name, '''extern fn checked_access(index: i32) -> i32;
fn test_access() { print(checked_access(2)); abort("expected abort"); }
''')
    s.expect(name, abort={'message': 'expected abort'})
    [r] = s.test(name, *flags, '--allow-native-build', code=1)
    assert r['status'] == 'sanitizer_error' and 'AddressSanitizer: heap-buffer-overflow' in r['stderr'], r




def shader_include_outputs(s):
    import errno

    project = 'shader_include_outputs'
    root = f'{project}/file_test.goose'
    inline = f'{project}/inline_test.goose'
    shader_path = f'{project}/shader.frag'
    shader = ('#include "common.glsl"\nlayout(location = 0) out vec4 result;\n'
              'void main() { result = shader_color(); }\n')
    common_bytes = b'#include "nested.glsl"\nvec4 shader_color() { return nested_color(); }\n'
    nested_bytes = b'vec4 nested_color() { return vec4(1.0); }\n'
    common = s.file(f'{project}/common.glsl', common_bytes)
    nested = s.file(f'{project}/nested.glsl', nested_bytes)
    s.file(shader_path, shader)
    marker = s.dir / 'shader-test-executed'
    for test_root, expression in ((root, 'embed_shader("shader.frag")'),
                                  (inline, f'embed_shader("frag", {json.dumps(shader)})')):
        s.file(test_root, f'''import os;
fn test_shader() {{
    assert({expression}.len > 0);
    assert(write_file("{marker.name}", "yes"));
}}
''')
    saved_json = b'original JSON report\r\n'
    saved_coverage = b'original coverage report\r\n'
    report = s.file(f'{project}/results.json', saved_json)
    coverage = s.file(f'{project}/coverage.info', saved_coverage)
    alias = s.dir / project / 'nested-alias.info'
    try:
        os.link(nested, alias)
    except OSError as error:
        if error.errno not in (errno.ENOSYS, errno.ENOTSUP, errno.EPERM):
            raise
        alias = nested

    def reject(test_root, expected_input, *outputs):
        result = subprocess.run([str(s.exe), 'test', test_root, *map(str, outputs)],
                                cwd=s.dir, env=s.env, capture_output=True, timeout=90)
        s.count += 1
        assert result.returncode == 2, (result.returncode, result.stdout, result.stderr)
        _, separator, path = result.stderr.partition(b'conflicts with input ')
        assert separator and expected_input.name.encode() in path, result.stderr
        assert not marker.exists()
        assert common.read_bytes() == common_bytes
        assert nested.read_bytes() == alias.read_bytes() == nested_bytes
        assert nested.samefile(alias)
        assert report.read_bytes() == saved_json
        assert coverage.read_bytes() == saved_coverage

    reject(root, common, '--json', common, '--coverage', coverage)
    reject(root, nested, '--coverage', alias, '--json', report)
    reject(inline, common, '--json', common, '--coverage', coverage)

    s.file(shader_path, shader + '#include "missing.glsl"\n')
    [failed] = s.test(root, code=1)
    assert failed['status'] == 'compile_error' and 'typecheck/input_io' in failed['stderr'], failed
    reject(root, nested, '--coverage', alias, '--json', report)

    s.file(shader_path, shader)
    [passed] = s.test(root, '--json', report, '--coverage', coverage)
    assert passed['status'] == 'passed' and marker.read_bytes() == b'yes', passed
    assert json.loads(report.read_bytes())['results'] == [passed]
    assert b'SF:' in coverage.read_bytes()
    for _ in range(2):
        [cached] = s.test(root, '--cache')
        assert cached['status'] == 'passed' and not cached['cache_hit'], cached


def reviewed_runner(s):
    shader_include_outputs(s)
    project = 'runner_review'
    root = f'{project}/a_test.goose'
    source = '''import .dependency;
fn test_a() { print(value()); }
fn test_b() { print("second"); }
'''
    s.file(root, source)
    s.file(f'{project}/dependency.goose', 'fn value() -> i64 { 17 }\n')
    fixture = s.file(f'{project}/testdata/expected.txt', '17\n')
    hidden = s.file(f'{project}/testdata/nested/fixture_test.goose', 'fn test_fixture() {}\n')
    s.expect(root, cases={'test_a': {'stdout': 'testdata/expected.txt'}})
    assert s.run('test', '--list', project).splitlines() == [
        f'{root}::test_a', f'{root}::test_b']
    assert s.run('test', '--list', hidden).strip().endswith('::test_fixture')
    assert s.run('test', '--list', f'{project}/testdata').strip().endswith('::test_fixture')
    for target in (s.dir / root, s.dir / project / 'dependency.goose', fixture):
        content = target.read_bytes()
        for flag in ('--coverage', '--json'):
            s.run('test', root, flag, target, code=2)
            assert target.read_bytes() == content, target

    alias = s.dir / project / 'alias.info'
    os.link(fixture, alias)
    s.run('test', root, '--coverage', alias, code=2)
    assert alias.read_bytes() == fixture.read_bytes() == b'17\n'
    if os.name != 'nt':
        link = s.dir / project / 'link.json'
        link.symlink_to(fixture)
        s.run('test', root, '--json', link, code=2)
        assert link.is_symlink() and fixture.read_bytes() == b'17\n'

    report = s.dir / project / 'racing.json'
    p1, p2 = [subprocess.Popen([str(s.exe), 'test', root, '--filter', name, '--json', str(report)],
                               cwd=s.dir, env=s.env, stdout=subprocess.DEVNULL)
              for name in ('::test_a', '::test_b')]
    try:
        assert [p1.wait(timeout=90), p2.wait(timeout=90)] == [0, 0]
    finally:
        for proc in (p1, p2):
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    s.count += 2
    result = json.loads(report.read_text(encoding='utf-8'))
    assert result['summary']['results'] == 1 and result['results'][0]['stdout'] in ('17\n', 'second\n'), result
    if os.name != 'nt':
        assert report.stat().st_mode & 0o777 == 0o600
    s.run('test', root, '--json', f'{project}/conflict', '--coverage', f'{project}/conflict/coverage.out', code=2)
    assert not (s.dir / project / 'conflict').exists()


    invalid = f'{project}/invalid_test.goose'
    s.file(invalid, 'import os;\nfn test_a() { assert(make_dir("invalid.json")); }\n')
    s.run('test', invalid, '--json', 'invalid.json', code=2)
    assert (s.dir / 'invalid.json').is_dir() and not list(s.dir.glob('.goose-test-output-*'))

    negative = f'{project}/z_compile_fail_test.goose'
    s.file(negative, 'fn main() { unavailable(); }\n')
    s.expect(negative, errors=[dict(stage='typecheck', file=Path(negative).name, line=1, message='unknown function')])
    expected = [f'{root}::test_a', f'{root}::test_b', f'{negative}::compile_fail']
    rows = s.test(root, negative, '--jobs', 2, '--json', report)
    assert [r['id'] for r in rows] == expected
    assert json.loads(report.read_text(encoding='utf-8'))['results'] == rows
    xml = ET.fromstring(s.run('test', root, negative, '--jobs', 2, '--format', 'junit'))
    assert [node.attrib['name'] for node in xml.findall('testcase')] == expected

    name = f'{project}/namespace_test.goose'
    s.file(name, 'namespace example;\nfn main() {}\nfn test_example() { main(); }\n')
    assert s.run('test', name, '--list').strip().endswith('::example::test_example')
    s.test(name)
    legacy = f'{project}/legacy_test.goose'
    s.file(legacy, 'import os;\nfn main() { assert(args().len == 1); }\n')
    for backend in ('jit', 'native'):
        s.test(legacy, '--backend', backend)
        s.test(legacy, '--backend', backend, '--coverage', f'{project}/coverage.out')
        [r] = s.test(legacy, '--backend', backend, '--cwd', f'{project}/missing', code=2)
        assert r['status'] == 'infra_error', r

    if os.name == 'nt':
        directory = f'{project}/ทดสอบ café'
        name = f'{directory}/unicode_test.goose'
        s.file(name, '''import os;
import testing;
extern "kernel32.dll" { fn active_code_page() -> u32 = "GetACP"; }
fn test_resource() {
    var text: u8[>..] = [];
    assert(read_file(str(resource_dir(), "testdata/data.txt"), text));
    print(text);
}
fn test_context_paths(ctx: testing::TestContext&) {
    let fixtures = testing::fixture_dir(ctx);
    testing::assert_contains(fixtures, "ทดสอบ ");
    var fixture: u8[>..] = [];
    assert(read_file(str(fixtures, "testdata/data.txt"), fixture));
    assert(fixture == "unicode");
    let scratch = str(testing::scratch_dir(ctx), "scratch data.txt");
    testing::assert_contains(scratch, "พื้นที่ ชั่วคราว");
    assert(write_file(scratch, fixture));
    var saved: u8[>..] = [];
    assert(read_file(scratch, saved));
    assert(saved == fixture);
    print(saved);
    print(active_code_page());
}
fn bench_resource() { test_resource(); }
''')
        s.file(f'{directory}/testdata/data.txt', 'unicode')
        s.file(f'{directory}/testdata/stdout.txt', 'unicode\n')
        s.expect(name, cases={'test_resource': {'stdout': 'testdata/stdout.txt'},
                              'bench_resource': {'stdout': 'testdata/stdout.txt'}})
        temp = s.dir / directory / 'พื้นที่ ชั่วคราว'
        temp.mkdir()
        env = {'TEMP': str(temp), 'TMP': str(temp)}
        rows = s.test(name, '--backend', 'native', '--coverage', f'{directory}/coverage.out', env=env)
        assert [(r['id'].rsplit('::', 1)[1], r['status']) for r in rows] == [
            ('test_context_paths', 'passed'), ('test_resource', 'passed')], rows
        fixture, code_page = rows[0]['stdout'].splitlines()
        assert fixture == 'unicode' and int(code_page) > 0, rows[0]
        print(f'Windows native test worker GetACP(): {code_page}')
        if os.environ.get('GITHUB_ACTIONS') == 'true':
            assert int(code_page) != 65001, 'Windows CI must exercise a non-UTF-8 worker code page'
        [r] = s.test(name, '--backend', 'native', '--bench', '--filter', 'bench_resource', '--samples', 1, env=env)
        assert r['body_ns'] > 0, r

    many = f'{project}/many_compile_fail_test.goose'
    for count, code in ((300, 0), (1024, 2)):
        warnings = [f'extern "library" fn declaration_{i}();' for i in range(count)]
        s.file(many, '\n'.join(warnings) + '\nfn main() { unavailable(); }\n')
        s.expect(many, errors=[dict(stage='typecheck', file=Path(many).name, line=count + 1, message='unknown function')],
                 warnings=[dict(stage='parse', file=Path(many).name, line=i + 1, message='is deprecated') for i in range(count)])
        [r] = s.test(many, code=code)
        assert r['status'] == ('passed' if code == 0 else 'infra_error'), r

    fuzz = f'{project}/fuzz_test.goose'
    s.file(fuzz, '''import os;
fn fuzz_echo() {
    var text: u8[>..] = [];
    read_stdin(text);
    for b in text { if b == '!' { print("wrong"); return; } }
    print("right");
}
''')
    corpus = f'{project}/testdata/fuzz/fuzz_echo'
    s.file(f'{corpus}/seed', 'some!bytes')
    s.file(f'{project}/testdata/fuzz-output.txt', 'right\n')
    s.expect(fuzz, stdout='testdata/fuzz-output.txt')
    reduced = f'{project}/reduced'
    s.test(fuzz, '--corpus', corpus, '--reduce', reduced, code=1)
    assert (s.dir / reduced).read_bytes() == b'!'
    s.run('test', fuzz, '--corpus', corpus, '--reduce', reduced, code=2)
    assert (s.dir / reduced).read_bytes() == b'!'


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--exe', type=Path, help='the Goose compiler to test')
    ap.add_argument('--profile', choices=('baseline', 'sanitizer', 'release-smoke'), default='baseline')
    ap.add_argument('--hide-source-stdlib', action='store_true', help='release workflow only; restore in finally')
    args = ap.parse_args()
    exe = tc.find_goose(args.exe)
    original = REPO / 'stdlib'
    hidden = REPO / 'stdlib-release-smoke-hidden'
    if args.hide_source_stdlib:
        if args.profile != 'release-smoke' or hidden.exists() or not original.is_dir():
            ap.error('cannot temporarily hide the source standard library')
        original.rename(hidden)
    try:
        with TemporaryDirectory(prefix='goose-test-command-') as temp:
            s = Suite(exe, Path(temp))
            if args.profile == 'release-smoke':
                assert (exe.parent / 'stdlib' / 'testing.goose').is_file()
                assert '.SS test' in (exe.parent / 'man' / 'goose.1').read_text(encoding='utf-8')
                smoke(s)
            elif args.profile == 'sanitizer':
                sanitizer(s)
            else:
                for check in (smoke, text_report, json_report, live_text_report, compile_failures, lifecycle, whole_program,
                              terminal, custom_harness, outputs_and_timeout, context, build_supervision, coverage,
                              advanced, benchmark_shuffle, artifact_cache, reviewed_runner):
                    check(s)
            print(f'{args.profile}: {s.count} public command checks passed')
    finally:
        if args.hide_source_stdlib:
            hidden.rename(original)


if __name__ == '__main__':
    main()
