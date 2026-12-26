// error: poke writes through a reference or slice held in what its parameter h is handed, into a
// Owning an argument is not owning what it holds (§11.3): the function
// writes a[0] through the slice in the holder, in every iteration.
struct Holder { s: i64[:] }

fn poke(h: Holder, v: i64) { h.s[0] = v; }

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    let h = Holder { s: a };
    par for i in 4 { poke(h, i + 1); }
    print(a);
}
