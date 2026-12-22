// error: poke writes through a reference or slice held in what its parameter vs is handed, into a
// As par_for_holder_argument_write, for a slice of slices: handed read-only,
// its elements still load as writable as their slots say (§9.5).
fn poke(vs: i64[:][:], v: i64) { vs[0][0] = v; }

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    var vs: i64[:][>..] = [];
    vs.push(a);
    par for i in 4 { poke(vs, i + 1); }
    print(a);
}
