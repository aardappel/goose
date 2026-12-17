// error: a numeric cast cannot create a linear u64
trusted fn close(h: linear u64) {}
fn main() {
    let fake = 123 as linear u64;
    close(fake);
}
