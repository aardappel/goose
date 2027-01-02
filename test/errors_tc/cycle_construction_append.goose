// error: cannot call levels, which grows all: the run appended to all is still under construction, and the growth would land inside it (§1.3)
// The literal levels returns is built where its result goes, which its call
// into the cycle among the elements may be made inside of (§7.8). That is at
// the end of `all` here, where the inner call appends as well.
var all: i64[>..] = [];
recursive fn levels(n: i64) -> i64[>..] {
    if n == 0 { return [0]; }
    return [n, count(n - 1)];
}
recursive fn count(n: i64) -> i64 { all.append(levels(n)); return all.len; }
fn main() { print(levels(3)); }
