// error: this path writes through a reference or slice loaded out of storage, into a global declared after this function is first called
// A function checked for the initializer of a global declared ahead of A
// reaches A through H all the same (§11.1, §11.3).
struct Cell { v: i64 }
struct Holder { dst: Cell[:], src: const Cell[:] }
var H = Holder { .. };

fn shift() {
    par for i in H.dst.len { H.dst[i].v = H.src[(i + 1) % H.src.len].v + 1; }
}
fn warm(n: i64) -> i64 { if n > 0 { shift(); } return n; }

var X = warm(0);
var A = [Cell { v: 1 }, Cell { v: 2 }, Cell { v: 3 }, Cell { v: 4 }];

fn main() {
    H.dst = A;
    H.src = A;
    shift();
    for c in A { print(c.v); }
}
