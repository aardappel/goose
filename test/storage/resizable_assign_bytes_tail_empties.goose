// o.bag lies in o's bytes behind name, and the return abandons its new tail: bag.xs is empty, tag may hold either value (§§4.4, 7.3).
struct Bag { tag: i64, xs: i64[>..] }
struct Outer { name: u8[], bag: Bag }

fn replace(o: Outer&, stop: bool) {
    o.bag = Bag { tag: 8, xs: [1, if stop { return; } else { 2 }] };
}

fn main() {
    var o = Outer { name: "abc", bag: Bag { tag: 7, xs: [10, 20, 30] } };
    replace(o, true);
    print(o.bag.xs.len, " ", o.bag.xs);
    o.bag.xs.push(5);
    print(o.name, " ", o.bag.xs.len, " ", o.bag.xs);
    replace(o, false);
    print(o.bag.tag, " ", o.bag.xs);
}
