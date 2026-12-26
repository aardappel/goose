// error: which build returns by name
// h leads to the owner a, whose reference field a nested function pointed
// at an element of out (§§3.5, 6.6, 7.3).
struct N { v: i64 }
root struct A { n: N& }
struct H { a: A& }

fn build() -> N[>..] {
    var spare: N[>..] = [N { 1 }];
    var out:   N[>..] = [N { 2 }];
    var a = A { spare[0] };
    let h = H { a };
    fn set(n: N&) { a.n .= n; }
    set(out[0]);
    defer h.a.n.v = 3;
    return out;
}

fn main() { print(build()[0].v); }
