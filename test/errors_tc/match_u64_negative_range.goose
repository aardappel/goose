// error: match pattern does not fit the scrutinee type u64
// A range's upper bound must fit the scrutinee's type (§8.1): 0..-1 on u64
// must be rejected rather than wrapping -1 to UINT64_MAX.
fn main() {
    let x: u64 = 42;
    print(match x { 0..-1 => 1, _ => 2 });
}
