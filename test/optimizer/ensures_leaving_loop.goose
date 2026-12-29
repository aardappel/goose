// A while loop whose body always leaves on its first iteration ends in one of
// two ways, and what follows it knows only what holds for both.
import std;
fn floor0(k: i64) -> r: i64 ensures r >= 0 { if k < 0 { 0 } else { k } }

fn first(a: i64[:], k: i64) -> i64 {
    let z = floor0(k);
    var w = 0;
    while w < a.len {
        if a.len == a.len { break; }
        w++;
    }
    if z > 5 { return a[0]; } // bce:keep
    return z;
}

fn entered(a: i64[:]) -> r: i64 ensures r >= 0 {
    var w = 0;
    while w < a.len {
        if w == 0 { break; }
        w++;
    }
    assert(w == 0); // abort:elide
    if a.len > 0 {
        let v = a[w]; // bce:elide
        return max(v, 0);
    }
    assert(a.len == 0); // abort:elide
    return 9;
}

fn emptied(a: i64[:]) -> r: i64 ensures r <= 3 {
    var w = 0;
    while w < a.len {
        if w == 0 { return 3; }
        w++;
    }
    return a.len;
}

fn main() {
    let xs = [5, 6, 7];
    let lens: i64[>..] = [3, 0];
    print(first(xs[..lens[0]], 7), " ", first(xs[..lens[1]], lens[0]));
    print(entered(xs[..lens[0]]), " ", entered(xs[..lens[1]]));
    print(emptied(xs[..lens[0]]), " ", emptied(xs[..lens[1]]));
}
