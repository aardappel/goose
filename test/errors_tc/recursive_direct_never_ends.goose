// error: enum E contains itself by value in each variant, so no value of it would ever end
// A payload may hold its own enum (§3.4), as long as some variant does not.
enum E { A { e: E.. }, B { x: i32, e: E.. } }
fn main() {
    var es: E..[>..] = [];
    print(es.len);
}
