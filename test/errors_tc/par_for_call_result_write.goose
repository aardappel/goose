// error: this path writes through a reference or slice loaded out of storage, into A
// A slice that a call returns is the iteration's own only where it lies in
// a writable argument (§11.3): this one views a global, whose first element
// every iteration would write.
var A: i64[>..] = [0, 0, 0, 0];

fn get() -> i64[:] { return A; }

fn main() {
    par for i in 4 { get()[0] = i + 1; }
    print(A);
}
