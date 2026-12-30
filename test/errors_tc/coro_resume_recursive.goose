// error: coro fn again is resumed from its own body
// A resume is a call of the coroutine's body, which cannot be recursive
// (2.2): a coroutine resumes no frame of its own type.
coro fn again(n: i64) yield i64 {
    yield n;
    let v, more = resume(all[0]);
    yield v;
}
var all: again[>..] = [];
fn main() {
    all.push(again { 1 });
    resume(all[0]);
}
