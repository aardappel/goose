// error: which is before the declaration of log
// A frame is laid out where its type is first needed, by checking the body:
// a global the body names is declared by then, or its declaration gives its
// type (§7.16).
coro fn worker(id: i64) yield i64 {
    yield id;
    log.push(id);
}
var first: worker = worker { 2 };
var log = [0];
fn main() { resume(first); }
