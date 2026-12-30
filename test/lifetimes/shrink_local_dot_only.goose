// The method name in other.clear() is not a read of the view named clear.
fn main() {
    var data:  u8[>..] = [1, 2];
    var other: u8[>..] = [3];
    let clear = data[0..1];
    print(clear.len);
    fn use_other() { other.clear(); }
    data.clear();
    use_other();
}
