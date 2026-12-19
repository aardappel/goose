// error: cannot clear a (which p may point at) while s is still used
// A reused call that leaves run still runs the defers at that call. (§5.1, §6.6)
fn stop() { return from run; }

fn run(first: bool) {
    if first { stop(); }

    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    var p .= b;
    let s = a[..];

    defer print(s[0]);
    defer { p.clear(); p.push(99); }
    p .= a;
    stop();
}

fn main() { run(false); }
