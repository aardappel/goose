// error: match pattern does not fit the scrutinee type u64
// i64.min (-9223372036854775808) is negative and must not match 2^63 on a u64
// scrutinee (§8.1).
fn main() {
    let x: u64 = 9223372036854775808;
    print(match x { -9223372036854775808 => 1, _ => 2 });
}
