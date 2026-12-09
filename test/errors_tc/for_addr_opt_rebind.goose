// error: optional value must be narrowed
struct Box { items: i64[4] }

fn main() {
    var b = Box { items: [1, 2, 3, 4] };
    var opt: Box? = b;
    if opt != null {
        for x in &opt.items {
            print(x);
            opt .= null;
        }
    }
}
