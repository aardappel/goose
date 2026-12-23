// Equal bounds under the length do not show that they are not negative: that
// the upper one is at least the slice's length, and so at least 0, holds only
// after the slice's own check.
fn cut(b: i64[:], lo: i64, hi: i64) -> i64 {
    if lo <= hi && hi <= lo && hi <= b.len {
        return b[lo..hi].len; // bce:keep
    }
    return -7;
}

fn cut_nonneg(b: i64[:], lo: i64, hi: i64) -> i64 {
    if 0 <= lo && lo <= hi && hi <= b.len {
        return b[lo..hi].len; // bce:elide
    }
    return -7;
}

fn main() {
    var ys: i64[>..] = [1, 2, 3];
    var at: i64[>..] = [2, -1];
    for i in at.len { print(cut_nonneg(ys[..], at[i], at[i])); }
    for i in at.len { print(cut(ys[..], at[i], at[i])); }
}
