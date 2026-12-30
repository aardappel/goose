// error: LIMIT is bound to a writable reference here
let LIMIT = 9223372036854775808;
fn change(x: u64&) { x = 2; }

fn main() {
    print(-LIMIT);
    change(LIMIT);
}
