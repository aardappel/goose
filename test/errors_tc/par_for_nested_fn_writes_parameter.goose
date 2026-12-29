// error: poke writes parameter out, which the enclosing function owns
// A nested function that writes what a parameter of the function around it
// leads to, through a binder of its own: every iteration that calls it
// writes all of out (§11.3).
fn fill(out: i64[:]) {
    fn poke(v: i64) { for &x in out { x = v; } }
    par for i in 4 { poke(i + 1); }
}

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    fill(a);
    print(a);
}
