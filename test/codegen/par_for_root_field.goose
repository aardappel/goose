// par-test
// A function called in a par for body reads a growable field of a global root
// struct, by index, as a slice and in a loop over its elements: naming the
// field takes no data stack, which the body has none of (§11.3). Recursive so
// that none of them is inlined.
root struct Table { items: i64[>..], names: u8[varint][>..] }
var table = Table { items: [1, 2, 3, 4], names: ["a", "bcd", "ef", ""] };

recursive fn sum_from(first: i64) -> i64 {
    if first == 4 { return 0; }
    return table.items[first] + sum_from(first + 1);
}

recursive fn total(xs: const i64[:], n: i64) -> i64 {
    if n == 0 { return 0; }
    return xs[n - 1] + total(table.items[..], n - 1);
}

recursive fn letters(t: const Table&, n: i64) -> i64 {
    if n == 0 { return 0; }
    var c = 0;
    for name in t.names { c += name.len; }
    return c + letters(t, n - 1);
}

fn main() {
    var sums: i64[>..] = [];
    sums.resize(4, 0);
    par for i in 4 { sums[i] = sum_from(i); }
    print(sums);
    par for i in 4 { sums[i] = total(table.items[..], i) * 100 + letters(table, i); }
    print(sums);
}
