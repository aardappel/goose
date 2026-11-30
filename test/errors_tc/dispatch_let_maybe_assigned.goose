// error: cannot assign to let y, which may be assigned already
// The A case may have given y its value, so the statement after the call
// cannot give it one (§§4.4, 7.5, 8.2).
enum Choice { A, B }
fn run(c: Choice) {
    let y: i64;
    fn pick(a: Choice.A) { y = 1; }
    fn pick(b: Choice.B) {}
    pick(c);
    y = 2;
    print(y);
}
fn main() { run(Choice.B {}); }
