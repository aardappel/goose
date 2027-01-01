// error: cannot clear a while s is still used
// A receiver with no binding at the defer can have one at the exit. (§5.1, §6.6)
fn run(var p: u8[>..]?) {
    var a: u8[>..] = [1];
    let s = a[..];
    {
        defer {
            if p { p.clear(); p.push(99); }
        }
        p .= a;
    }
    print(s[0]);
}

fn main() { run(null); }
