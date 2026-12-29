// error: variable a may be used before it is assigned
// A function called may write an element or not, as far as its caller's fill
// goes: only what it leaves assigned whole counts (§4.4, §7.5).
fn main() {
    var a: i64[2];
    fn first() { a[0] = 1; }
    first();
    print(a[0]);
}
