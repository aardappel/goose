// error: poke writes through a reference or slice held in what its parameter h is handed, into a
// As par_for_holder_argument_write, the holder being the element at the
// iteration's index: the element is the iteration's, what it holds is not.
struct Holder { s: i64[:] }

fn poke(h: Holder, v: i64) { h.s[0] = v; }

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    var hs: Holder[4] = [Holder { s: a }; 4];
    par for i in 4 { poke(hs[i], i + 1); }
    print(a);
}
