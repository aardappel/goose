// error: match pattern does not fit the scrutinee type u64
// A range's lower bound must fit the scrutinee's type (§8.1): -5..-1 on u64
// is rejected rather than wrapping to high unsigned values.
fn main() {
    let x: u64 = 42;
    print(match x { -5..-1 => 1, _ => 2 });
}
