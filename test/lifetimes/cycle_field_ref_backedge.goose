// Every call of the cycle passes a.xs for xs: the back edge passes the storage
// the entry call did, named through a's class (§7.8).
root struct Arena { xs: i64[>..] }

recursive fn count(a: Arena&, xs: i64[>..]&, n: i64) -> i64 {
    if n > 0 { return count(a, a.xs, n - 1); }
    return xs.len;
}

fn main() {
    var a = Arena { [1] };
    print(count(a, a.xs, 1));
}
