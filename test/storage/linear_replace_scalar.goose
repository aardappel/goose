trusted fn make(n: i64) -> linear i64 { n }
trusted fn close(h: linear i64) { print(h); }

fn main() {
    var h = make(1);
    close(replace(h, make(2)));
    close(h);
}
