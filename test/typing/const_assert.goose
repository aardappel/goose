// `const assert c, "message";` holds a function to a condition of its
// specialization (§6.5), and `holds_linear<T>` is the query that says whether a
// type carries an obligation or has a part that does (§5.5): the two are how
// a library keeps an operation that copies or reuses storage away from
// elements that hold linear values.
struct Plain { n: i64 }
struct Buf { n: i64 }
struct Conn { id: i64, input: linear Buf? }
struct Pair<T> { a: T, b: T }
const LIMIT = 4;

fn kind<T>(v: T&) -> u8[:] {
    const if holds_linear<T> { return "linear"; } else { return "plain"; }
}

fn fill<T>(dst: T[:], v: T) {
    const assert !holds_linear<T>, "fill copies v into every element, which a T that holds linear values does not allow";
    for i in dst.len { dst[i] = v; }
}

// A linear type is named to a query, and to a const for, as any other is.
fn kinds<T>() {
    const for <U> in types<T, T[>..]> {
        const if same<U, linear Buf?> {
            print("linear Buf?");
        } else const if holds_linear<U> {
            print("linear");
        } else {
            print("plain");
        }
    }
}

fn small<T>() -> i64 {
    const assert same<T, u8> || same<T, i64>, "small takes a u8 or an i64";
    const assert LIMIT > 2 && LIMIT * 2 == 8, "LIMIT is 4";
    const if same<T, u8> { return 1; } else { return 8; }
}

fn main() {
    var p = Plain { n: 1 };
    var c = Conn { id: 1, input: null };
    var pc = Pair<Conn> { a: Conn { id: 2, input: null }, b: Conn { id: 3, input: null } };
    var n = 3;
    print(kind(p), " ", kind(c), " ", kind(pc), " ", kind(n));
    var xs = [0, 0, 0];
    fill(xs, 7);
    print(xs, " ", small<u8>(), " ", small<i64>());
    kinds<linear Buf?>();
    kinds<linear i64>();
    kinds<Buf?>();
    const for <N, A> in fields<linear Conn> { print(N); }
    const assert true, "never said";
    // `assert` after `const` begins an assertion only where a condition
    // follows: it is still a name a constant can have.
    const assert = 5;
    print(assert);
    {
        const assert, other = 6, 7;
        print(assert, " ", other);
    }
    {
        const assert .= n;
        print(assert);
    }
}
