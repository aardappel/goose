// xfail: accepts-invalid
// error: cannot call use, which grows q
// As append_block_call_grows, with the growth in a function value (§§4.2, 4.3).
fn use<F>() -> i64[>..] { return F(); }
fn main() {
    var q: i64[>..] = [1, 2];
    q.append(block { use() { q.push(9); [5, 6] } });
    print(q);
}
