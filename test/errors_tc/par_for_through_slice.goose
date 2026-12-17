// error: this path writes through a reference or slice loaded out of storage, into parameter boxes
// Iteration i owns boxes[i], an inline value, and every inline field of
// it; the slice stored in the field points wherever it was made to point,
// which may be the storage another box's slice views (§11.3). A write
// there needs a disjointness the element's ownership does not give.
struct Box { data: i64[:] }

fn bump(boxes: Box[:]) {
    par for &box in boxes { box.data[0]++; }
}

fn main() {
    var store: i64[>..] = [0, 0];
    var boxes: Box[>..] = [];
    for i in 4 { boxes.push(Box { data: store[..] }); }
    bump(boxes);
    print(store);
}
