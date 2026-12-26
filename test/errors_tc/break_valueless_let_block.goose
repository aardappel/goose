// xfail: accepts-invalid
// error: this construct mixes valueless and valued breaks
// A block's tail and its breaks join into one type (§6.4), so a break without
// a value cannot leave a block that gives x one.
fn main() {
    var c = 0;
    let x = block {
        if c == 0 { break; }
        5
    };
    print(x);
}
