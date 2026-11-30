// error: variable n may be used before it is assigned
// The A case assigns n only where flag is set, and a call assigns a
// variable outside it only where every way out of the case that runs
// does (§§4.4, 7.5, 8.2).
enum Choice { A, B }
fn run(c: Choice, flag: bool) {
    var n: i64;
    fn pick(a: Choice.A) { if flag { n = 1; } }
    fn pick(b: Choice.B) { n = 2; }
    pick(c);
    print(n);
}
fn main() { run(Choice.A {}, false); }
