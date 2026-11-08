// error: print prints: the iterations of a par for have no effect but their writes
fn main() {
    par for i in 4 { print(i); }
}
