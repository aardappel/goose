// runtime-debug all-levels: the slice length is fixed before the index runs.
fn main() {
    let a = [4, 5, 6];
    var n = 1;
    print(a[..n]        // bce:elide
        [{ n++; 1 }]);  // bce:keep
}
