// What always holds of a variable, such as `0 <= w` with `w < a.len`, holds
// where the variable exists. It gives `a` no element on a path that never
// declared it.
fn counted(a: i64[:], n: i64) -> i64 {
    var s = 0;
    for i in n {
        if a.len > 0 {
            var w = 0;
            if w + 1 < a.len { w++; }
            s += a[w]; // bce:elide
        }
    }
    if s < 0 { s += a[0]; } // bce:keep
    return s;
}

fn waited(a: i64[:], n: i64) -> i64 {
    var s = 0;
    var i = 0;
    while i < n {
        if a.len > 0 {
            var w: u8 = 0;
            if w as i64 + 1 < a.len && w < 200 { w++; }
            s += a[w]; // bce:elide
        }
        i++;
    }
    if s < 0 { s += a[0]; } // bce:keep
    return s;
}

// The else branch never runs, and w is below anything there.
var log: i64[>..] = [];
fn joined(a: i64[:]) -> i64 {
    let x = a.len;
    if a.len >= x {
        log.push(1);
    } else {
        var w = 0;
        log.push(a[w]);
        log.push(2);
    }
    if log[0] < 0 { // bce:elide
        return a[0]; // bce:keep
    }
    return log.len;
}

fn main() {
    let xs = [5, 6, 7];
    let lens: i64[>..] = [3, 0];
    let some = xs[..lens[0]];
    let none = xs[..lens[1]];
    print(counted(some, 2), " ", waited(some, 3), " ", joined(some));
    print(counted(none, 2), " ", waited(none, 3), " ", joined(none));
}
