// xfail: accepts-invalid
// error: cannot call g, which grows q
// g builds its result in q, also as the value of a block (§4.3), and nothing
// may grow q until it is complete (§4.2).
fn main() {
    var q: i64[>..] = [1, 2];
    fn g() -> i64[>..] {
        q.push(9);
        return [5, 6];
    }
    q.append(block { g() });
    print(q);
}
