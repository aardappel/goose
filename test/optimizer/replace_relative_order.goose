// runtime-debug all-levels
struct Buf { id: i64 }
struct Conn { next: linear Buf&<u32 in bufs>? }
var bufs: Buf[>..] = [];
var trace = 0;

fn slot() -> i64 { trace = trace * 10 + 1; 0 }
fn fresh() -> linear Buf? { trace = trace * 10 + 2; null }
trusted fn release(h: linear Buf?) {}

fn main() {
    var cs: Conn[>..<] = [];
    cs.push(Conn { next: null });
    release(replace(cs[slot()].next, fresh()));
    print(trace);
    let c = cs.pop();
    release(take(c.next));
}
