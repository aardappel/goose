// error: assigning to c.scratch would drop the linear Buf? it holds
// The second dispatch reuses the cases already checked before take.
struct Buf { n: i64 }
struct Conn { scratch: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { 1 }); }
trusted fn release(b: linear Buf?) {}
enum Choice { A, B }
fn refill(c: Conn&, choice: Choice.A) { release(replace(c.scratch, acquire())); }
fn refill(c: Conn&, choice: Choice.B) {}
fn run(choice: Choice) {
    var c = Conn { scratch: acquire() };
    refill(c, choice);
    release(take(c.scratch));
    refill(c, choice);
    c.scratch .= acquire();
    release(take(c.scratch));
}

fn main() { run(Choice.A {}); }
