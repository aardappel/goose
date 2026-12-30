// runtime-debug all-levels
struct Holder { a: u8[>..]?, b: i64 }
fn main() {
    let nested: i64[3][5] = [[-1; 3]; 5];
    let mixed: i64[3][5] = [[-1, 0, -1]; 5];
    let hs: Holder[4] = [Holder { b: 0 }; 4];
    print(nested[4], " ", mixed[3], " ", hs[2].a == null);
    let refs: (u8[>..]?)[3] = [null; 3];
    print(refs[2] == null);
}
