// error: peek reads through a reference or slice loaded out of storage, into A
// What a function reads through a reference it loads out of a global, the
// body reads at the call (§11.3).
struct Holder { s: const i64[:] }
var A: i64[>..] = [1, 2, 3, 4];
var H = Holder { s: A };

fn peek(k: i64) -> i64 { return H.s[k]; }

fn main() {
    par for i in 4 { A[i] = peek((i + 1) % 4) + 1; }
    print(A);
}
