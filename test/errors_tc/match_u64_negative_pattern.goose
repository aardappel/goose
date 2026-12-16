// error: match pattern does not fit the scrutinee type u64
// Every pattern value must fit the scrutinee's type (§8.1): a negative
// literal does not fit u64 and must not wrap to UINT64_MAX.
fn main() {
    let x: u64 = 18446744073709551615;
    print(match x { -1 => 1, _ => 2 });
}
