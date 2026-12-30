// A defer may write through a root struct's slice and reference fields that
// lead to other arrays than the one the function returns by name, and
// through one that leads to an array whose element is returned (§6.6).
struct N { v: i64 }
root struct A { s: i64[:], n: N& }

fn build(log: i64[>..]&) -> i64[>..] {
    var ns:  N[>..]   = [N { 1 }];
    var out: i64[>..] = [2];
    var a = A { log[..], ns[0] };
    defer {
        a.n.v += 10;
        a.s[0] += a.n.v;
    }
    out.push(a.s[0]);
    return out;
}

fn first() -> i64 {
    var xs: i64[>..] = [4];
    var ns: N[>..]   = [N { 1 }];
    var a = A { xs[..], ns[0] };
    defer {
        a.s[0] = 5;
        print("deferred ", xs[0]);
    }
    return xs[0];
}

fn main() {
    var log: i64[>..] = [100];
    print(build(log), " ", log);
    print(first());
}
