// from_bytes checks an image's indices against the array's current count
// (§3.11) and changes no count. So a count the calling function caches must
// be written out before the call, and stays good for growth after it.
var array: i64[>..] = [];
type Id = u8 in array;

fn grow_global(image: u8[2]) -> bool {
    array.push(0);
    let ids, ok = from_bytes<Id[>..]>(image);
    array.push(0);
    ok
}

// The same array under a parameter's name.
fn grow_param(p: i64[>..]&, image: u8[2]) -> bool {
    p.push(0);
    let ids, ok = from_bytes<Id[>..]>(image);
    p.push(0);
    ok
}

fn grow_captured(image: u8[2]) -> i64 {
    var ids: Id[>..] = [];
    fn add() {
        let decoded = from_bytes<Id[>..]>(image);
        ids.push(decoded[0]);
    }
    add();
    ids.len
}

fn main() {
    // Each first image holds the index just pushed, each second the next one.
    print(grow_global([1, 0]), " ", array.len);
    print(grow_global([1, 3]), " ", array.len);
    print(grow_param(array, [1, 4]), " ", array.len);
    print(grow_param(array, [1, 7]), " ", array.len);
    print(grow_captured([1, 0]));
}
