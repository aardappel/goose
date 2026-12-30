// error: get reads through a reference or slice loaded out of storage, into A
// A read through a slice a call returns is a read of where it points
// (§11.3): A[i + 1], while another iteration writes it.
struct Holder { s: const i64[:] }
var A: i64[>..] = [1, 2, 3, 4];
var H = Holder { s: A };

fn get() -> const i64[:] { return H.s; }

fn main() {
    par for i in 4 { A[i] = get()[(i + 1) % 4] + 1; }
    print(A);
}
