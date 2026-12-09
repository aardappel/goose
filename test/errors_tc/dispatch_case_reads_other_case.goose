// error: variable x may be used before it is assigned
// The B case runs instead of the A case, never after it, so it finds x as
// the arguments leave it: unassigned (§§4.4, 7.5, 8.2).
enum Choice { A, B }
fn run(c: Choice) {
    let x: i64;
    fn pick(a: Choice.A) { x = 1; }
    fn pick(b: Choice.B) { print(x); }
    pick(c);
}
fn main() { run(Choice.B {}); }
