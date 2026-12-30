'use strict';

const assert = require('node:assert/strict');
const test = require('node:test');
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');
const { declarations, imports, importCandidates } = require('../src/language');
const { argumentsFor, compilerPath, stdlibDirectories } = require('../src/config');

test('outline ignores comments, strings, function types and local bindings', () => {
    const source = `/* fn hidden() { /* struct Hidden {} */ } */
namespace image;
import std;
type Callback = fn(i64) -> i64;
struct Pair<T> { a: T, b: T }
enum Shape { Circle { r: f64 }, Point }
extern fn c_puts(s: const u8[:]) -> i32;
recursive fn ::fact(n: i64) -> i64 {
    let text = "fn fake() {}";
    fn local() { }
    if n == 0 { 1 } else { n * fact(n - 1) }
}
thread_fn image::worker(n: i64) { qput(n); }
const a, b = 1, 2;
reusable[] var pool: Pair<i64>[>..] = [];
`;
    const result = declarations(source);
    assert.deepEqual(result.map(item => item.name), ['image', 'Callback', 'Pair', 'Shape', 'c_puts', '::fact', 'image::worker', 'a', 'b', 'pool']);
    for (const item of result) {
        assert.equal(source.slice(item.start, item.end), item.name);
        assert.ok(item.rangeStart <= item.start && item.rangeEnd >= item.end);
    }
    assert.ok(source.slice(result[5].rangeStart, result[5].rangeEnd).endsWith('\n}'));
});

test('outline and imports skip """ strings, which may span lines', () => {
    const source = `let shader = """
    struct Hidden {
    fn fake() {}
    import nope;
    """;
import std;
fn main() { print("""one "line" """); }
`;
    assert.deepEqual(declarations(source).map(item => item.name), ['shader', 'main']);
    assert.deepEqual(imports(source).map(item => item.parts), [['std']]);
});

test('outline tolerates incomplete declarations without throwing', () => {
    assert.deepEqual(declarations('fn '), []);
    const source = 'fn unfinished(x: i64) {';
    assert.equal(declarations(source)[0].rangeEnd, source.length);
});

test('imports support whitespace and nested comments, and ignore text in literals', () => {
    const source = `import std;
import .sub /* nested /* comment */ */ . module;
// import nope;
/* import nope; */
fn main() { print("import nope;"); }
import broken.
`;
    const result = imports(source);
    assert.deepEqual(result.map(({ parts, relative }) => ({ parts, relative })), [
        { parts: ['std'], relative: false }, { parts: ['sub', 'module'], relative: true }
    ]);
    assert.equal(source.slice(result[0].start, result[0].end), 'std');
    const root = path.resolve('project');
    assert.deepEqual(importCandidates(result[0], path.join(root, 'sub', 'current.goose'), path.join(root, 'main.goose'), [path.join(root, 'stdlib')]), [path.join(root, 'std.goose'), path.join(root, 'stdlib', 'std.goose')]);
    assert.deepEqual(importCandidates(result[1], path.join(root, 'lib', 'current.goose'), path.join(root, 'main.goose'), []), [path.join(root, 'lib', 'sub', 'module.goose')]);
});

test('compiler arguments are separate, check cannot accidentally run or emit C', () => {
    const config = { file: path.resolve('with spaces', 'main.goose'), stdlib: path.resolve('std lib'), output: 'output.c', runArguments: ['hello world', '--check', '$(echo unwanted)'] };
    assert.deepEqual(argumentsFor('check', config), ['check', '--stdlib', config.stdlib, config.file]);
    assert.deepEqual(argumentsFor('run', config), ['--stdlib', config.stdlib, '--jit', config.file, '--', ...config.runArguments]);
    assert.deepEqual(argumentsFor('generateC', config), ['--stdlib', config.stdlib, '-o', 'output.c', config.file]);
    assert.deepEqual(argumentsFor('build', config), ['build', '--stdlib', config.stdlib, config.file]);
    assert.throws(() => argumentsFor('unknown', config));
    assert.equal(compilerPath('custom-goose', process.cwd()), 'custom-goose');
    assert.equal(compilerPath('${workspaceFolder}/a b/goose', process.cwd()), path.join(process.cwd(), 'a b', 'goose'));
});

test('stdlib search preserves compiler precedence', () => {
    const cwd = path.resolve('project');
    const config = { cwd, compiler: path.join(cwd, 'build', 'Release', 'goose'), stdlib: path.join(cwd, 'custom') };
    assert.deepEqual(stdlibDirectories(config, { GOOSE_STDLIB: 'env-lib' }).slice(0, 5), [
        path.join(cwd, 'custom'), path.join(cwd, 'env-lib'),
        path.join(cwd, 'build', 'Release', 'stdlib'), path.join(cwd, 'build', 'stdlib'), path.join(cwd, 'stdlib')
    ]);
});

test('fallback import links find the standard library in a relocated install', t => {
    const root = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'goose vscode install ')));
    t.after(() => fs.rmSync(root, { recursive: true, force: true }));
    const cwd = path.join(root, 'project');
    const prefix = path.join(root, 'relocated prefix');
    const bin = path.join(prefix, 'bin');
    const executable = path.join(bin, process.platform === 'win32' ? 'goose.exe' : 'goose');
    const installed = path.join(prefix, 'share', 'goose', 'stdlib');
    const sourceTree = path.join(prefix, 'stdlib');
    const alongside = path.join(bin, 'stdlib');
    const custom = path.join(cwd, 'custom');
    const fromEnv = path.join(cwd, 'env-lib');
    const workspaceLib = path.join(cwd, 'stdlib');
    fs.mkdirSync(bin, { recursive: true });
    // A stub, deliberately not a real compiler: import links never run it.
    fs.writeFileSync(executable, '', { mode: 0o755 });

    const file = path.join(cwd, 'main.goose');
    const item = imports('import math;')[0];
    const moduleFile = dir => path.join(dir, 'math.goose');
    function addModule(dir) {
        fs.mkdirSync(dir, { recursive: true });
        fs.writeFileSync(moduleFile(dir), '');
    }
    function resolve(config, env) {
        return importCandidates(item, file, file, stdlibDirectories(config, env))
            .find(candidate => fs.existsSync(candidate));
    }
    const config = { cwd, compiler: executable, stdlib: custom };
    addModule(installed);
    addModule(workspaceLib);
    assert.equal(resolve(config, {}), moduleFile(installed));
    const viaPath = { ...config, compiler: 'goose' };
    assert.equal(resolve(viaPath, { PATH: bin }), moduleFile(installed));
    assert.equal(resolve(viaPath, { PATH: path.relative(cwd, bin) }), moduleFile(installed));
    const shadow = path.join(root, 'shadow');
    fs.mkdirSync(path.join(shadow, path.basename(executable)), { recursive: true });
    assert.equal(resolve(viaPath, { PATH: [shadow, bin].join(path.delimiter) }), moduleFile(installed));
    if (process.platform !== 'win32') {
        const link = path.join(root, 'path', 'goose');
        fs.mkdirSync(path.dirname(link));
        fs.symlinkSync(executable, link);
        assert.equal(resolve(viaPath, { PATH: path.dirname(link) }), moduleFile(installed));
        assert.equal(resolve({ ...config, compiler: link }, {}), moduleFile(installed));
    }
    addModule(sourceTree);
    assert.equal(resolve(config, {}), moduleFile(sourceTree));
    addModule(alongside);
    assert.equal(resolve(config, {}), moduleFile(alongside));
    addModule(fromEnv);
    assert.equal(resolve(config, { GOOSE_STDLIB: 'env-lib' }), moduleFile(fromEnv));
    addModule(custom);
    assert.equal(resolve(config, { GOOSE_STDLIB: 'env-lib' }), moduleFile(custom));
});

test('all repository Goose sources can be scanned with valid ranges', () => {
    const root = path.resolve(__dirname, '../..');
    let files = 0;
    function visit(dir) {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const file = path.join(dir, entry.name);
            if (entry.isDirectory()) visit(file);
            else if (file.endsWith('.goose')) {
                const source = fs.readFileSync(file, 'utf8');
                for (const item of [...declarations(source), ...imports(source)]) {
                    assert.ok(item.start >= 0 && item.end <= source.length && item.end > item.start, file);
                }
                files++;
            }
        }
    }
    for (const dir of ['test', 'samples', 'stdlib']) visit(path.join(root, dir));
    assert.ok(files > 100);
});
