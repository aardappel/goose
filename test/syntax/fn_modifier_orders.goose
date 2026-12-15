// parse-only: function modifier orders accepted by Appendix D roundtrip
// cleanly (`checkfree` and `trusted` either side of `export`, and `trusted
// thread_fn`), while `inline`, `checkfree` and `trusted` stay identifiers
// elsewhere.
checkfree export fn a(x: i64) -> i64 { x }
trusted checkfree export fn b(x: i64) -> i64 { x }
checkfree trusted export fn c(x: i64) -> i64 { x }
export trusted checkfree fn d(x: i64) -> i64 { x }
trusted thread_fn worker(x: i64) {}

fn main() {
    let inline = a(1);
    let checkfree = b(inline);
    let trusted = c(checkfree) + d(1);
    print(trusted);
}
