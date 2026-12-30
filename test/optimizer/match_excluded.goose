// The arms of a match over an integer run for none of the values the arms
// before them match, which bounds the integer where they leave out an end of
// what it can be.
fn before(xs: i64[:], n: i64) -> i64 {
    if n < 0 || n > xs.len { return -1; }
    match n {
        0 => 0,
        1 => xs[0],                          // bce:elide
        _ => xs[n - 1] + xs[n - 2],          // bce:elide
    }
}
fn middle(xs: i64[:], n: i64) -> i64 {
    if n < 0 || n >= xs.len { return -1; }
    match n {
        3 => 0,
        _ => xs[n - 1],                      // bce:keep
    }
}
fn ranges(xs: i64[:], n: u8) -> i64 {
    if xs.len < 4 { return -1; }
    // The caller passes at most 6. Excluding 6 also brings the earlier
    // exclusions of 4 and 5 to the end of the range.
    match n {
        8..255 => 0,
        4, 5 => 1,
        6..7 => 2,
        _ => xs[n],                          // bce:elide
    }
}
fn gap(xs: i64[:], n: u8) -> i64 {
    if xs.len < 4 || n > 7 { return -1; }
    match n {
        4, 5 => 1,
        6..7 => 2,
        _ => xs[n],                          // bce:keep
    }
}
fn falling(xs: i64[:], n: u8) -> i64 {
    if xs.len < 4 { return -1; }
    match n {
        8..255 => 0,
        6..7 => 2,
        4, 5 => 1,
        _ => xs[n],                          // bce:elide
    }
}
fn main() {
    let xs: i64[5] = [1, 2, 3, 4, 5];
    assert(gap(xs, xs[0] as u8) == 2);
    for i in 7 { print(before(xs, i), " ", middle(xs, xs[i / 2] + 1), " ", ranges(xs, i as u8), " ", falling(xs, i as u8)); }
}
