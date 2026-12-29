// xfail: stdout-O0,O1,O2 [1]
// The value of an `if` a loop works on is a copy of the slice its branch
// gives (§4.1), which assigning s anew leaves alone.
fn main() {
    let a = [1, 2, 3];
    var s = a[..];
    let t = a[..1];
    var seen: i64[>..] = [];
    for x in (if true { s } else { t }) {
        s = s[..1];
        seen.push(x);
    }
    print(seen);
}
