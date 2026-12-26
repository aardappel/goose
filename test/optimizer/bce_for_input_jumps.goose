// A jump while evaluating the inner loop's input can skip the outer push.
// The length difference stays negative and the shift must be signed.
fn main() {
    var a: i64[>..] = [];
    for i in 5 {
        for j in { if i == 0 { continue; } 1 } {}
        a.push(i);
    }
    print(a.len, " ", (a.len - 5) >> 1);

    var b: i64[>..] = [];
    for i in 5 {
        for j in 0..{ if i == 2 { break; } 1 } {}
        b.push(i);
    }
    print(b.len, " ", (b.len - 5) >> 1);
}
