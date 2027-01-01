// error: cannot clear a (which p may point at) while s is still used
// A coroutine finishing after a yield runs its pending defers too. (§5.1, §6.6)
coro fn task() {
    yield;
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let s = a[..];
    var p .= b;
    defer print(s[0]);
    defer { p.clear(); p.push(99); }
    p .= a;
}

fn main() {
    var c = task {};
    resume(c);
    resume(c);
}
