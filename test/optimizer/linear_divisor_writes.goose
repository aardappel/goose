// runtime-debug all-levels
trusted fn make(n: u32) -> linear u32 { n }
trusted fn close(h: linear u32) {}

trusted fn divide(n: u32) {
    var h = make(n);
    let value: u32 = 103;
    for i: u32 in 3 {
        print(h, " ", value / h, " ", value % h);
        close(replace(h, make(i + 4)));
    }
    close(h);
}

fn main() { divide(2); }
