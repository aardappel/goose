// error: which build returns by name
// A root struct's slice field leads the defer to out, which it would write
// after build returned it (§§6.6, 7.3).
root struct A { s: i64[:] }

fn build() -> i64[>..] {
    var spare: i64[>..] = [1];
    var out:   i64[>..] = [2];
    var a = A { spare[..] };
    a.s = out[..];
    defer a.s[0] = 3;
    return out;
}

fn main() { print(build()); }
