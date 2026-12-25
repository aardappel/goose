// error: this path writes through a reference or slice loaded out of storage
// As par_for_call_result_write, the function returning a slice it loaded
// out of a global holder.
struct Holder { s: i64[:] }
var A: i64[>..] = [0, 0, 0, 0];
var H = Holder { s: A };

fn get() -> i64[:] { return H.s; }

fn main() {
    par for i in 4 { get()[0] = i + 1; }
    print(A);
}
