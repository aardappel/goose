// error: abortfree fn share may abort in code written in fn share_of: the divisor is 0
// error: abortfree fn make may abort in code written in a global initializer or a field's default: the divisor is 0
// error: abortfree fn keep calls kept, which may abort: nothing shows that the limited array has the capacity
// error: abortfree fn pass calls part, which may abort: nothing shows d != 0
// error: abortfree fn known may abort: nothing shows x >= 0, and i64.min has no quotient by -1
// Bodies that the optimizer reduces to a value: the claim still covers what
// that value takes (§7.19).
var none = 0;
var big: i64[..8] = [1, 2, 3, 4, 5, 6, 7];
struct Rate { per: i64 = 10 / none, n: i64 }

fn share_of() -> i64 { 10 / none }
abortfree fn share() -> i64 { share_of() }
abortfree fn make() -> Rate { Rate { n: 1 } }
fn kept() -> i64[..4] { big }
abortfree fn keep() -> i64[..4] { kept() }
fn part(d: i64) -> i64 { 10 / d }
abortfree fn pass(d: i64) -> i64 { part(d) }
abortfree fn known(x: i64) -> i64 { x / -1 }

fn main() {
    if hardware_threads() > 0 { print(share(), make().n, keep(), pass(big[0]), pass(3), known(big[1])); }
}
