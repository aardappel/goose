trusted fn make(n: i64) -> linear i64 { n }
trusted fn close(h: linear i64) { print(h); }

trusted fn shift(x: i64) {
    var h = make(x);
    if h >= 0 {
        close(replace(h, make(-2)));
        print(h >> 1);
    }
    close(h);
}

fn main() { shift(3); }
