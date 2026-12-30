// error: cannot clear b while s is still used
// As root_field_block_store.goose, through a reference to the owner, by a
// block that two functions pass on.
struct N { v: i64 }
root struct A { n: N& }

fn with_ref<F>(x: N&) { F(x); }
fn forward<F>(x: N&) { with_ref(x) { z => F(z); }; }

fn main() {
    var g: N[>..] = [N { 7 }];
    var b: N[>..] = [N { 3 }];
    var a = A { g[0] };
    let r = a;
    forward(b[0]) { y => r.n .= y; };
    let s = &a.n;
    b.clear();
    b.push(N { 9 });
    print(s.v);
}
