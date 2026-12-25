// error: a for loop's binder takes an integer type
// The null upper bound would let the counter pass the end of the array.
const a: u8[1] = [0];
type Link = u8 in? a;
fn main() {
    let end: Link = null;
    for i: Link in (0 as (u8 in a))..end { print(i); }
}
