// error: match pattern does not fit the scrutinee type u64
// Matching through a u64& reference checks pattern fit against u64 (§8.1).
fn main() {
    var x: u64 = 18446744073709551615;
    let r: u64& = x;
    print(match r { 0, -1 => 1, _ => 2 });
}
