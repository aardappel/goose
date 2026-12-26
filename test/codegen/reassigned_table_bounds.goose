// A var of const array type permits whole-array assignment (§4.4).
var ids: const i64[2] = [0, 1];

fn main() {
    let a = [11, 22];
    print(a[ids[1]]);
    ids = [2, 3];
    print(a[ids[1]]);
}
