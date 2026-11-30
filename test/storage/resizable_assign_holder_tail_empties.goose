// xfail: stdout-O0,O2 2 [1, 20]
// The return abandons the struct's new tail, so bag.xs is empty; tag may hold either value (§§4.4, 7.3).
struct Bag { tag: i64, xs: i64[>..] }
fn replace(bag: Bag&, stop: bool) {
    bag = Bag { tag: 8, xs: [1, if stop { return; } else { 2 }] };
}
fn main() {
    var bag = Bag { tag: 7, xs: [10, 20, 30] };
    replace(bag, true);
    print(bag.xs.len, " ", bag.xs);
}
