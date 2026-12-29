// error: holds variable-size elements, which cannot be indexed
// A sequential array cannot be indexed, so nothing is an index of it. (spec §3.11)
var names: u8[][>..] = [];
fn main() {
    names.push("a");
    let w = 0 as (u32 in names);
    print(w);
}
