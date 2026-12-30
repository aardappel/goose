// error: ns may alias parameter out, which the iterations of this par for write
// As par_for_alias_held_type.goose, for an array of arrays: the `u8[:]`
// written is one of the strings read.
import std;
var names: u8[..16][>..] = [];
var gbuf: u8[4] = [0, 0, 0, 0];
var GN: u8[:] = gbuf[..];
fn g(out: u8[:], ns: const u8[..16][:]) {
    par for i in out.len {
        var c: u8 = 0;
        for n in ns { if n.len > i { c += n[i]; } }
        out[i] = c;
    }
}
fn main() {
    names.push("alpha");
    names.push("beta");
    for &n in names { GN = n[..]; }
    g(GN, names);
    print(names.len);
}
