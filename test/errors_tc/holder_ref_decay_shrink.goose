// error: cannot clear arr
struct Holder { s: u8[:] }

fn get_s(x: Holder) -> u8[:] { return x.s; }

fn main() {
    var arr: u8[>..] = [10, 20];
    var h = Holder { s: arr[..] };
    let r = &h;
    let s = get_s(r);
    arr.clear();
    print(s[0]);
}
