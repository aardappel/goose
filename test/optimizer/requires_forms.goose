// `requires` (§7.17) on every kind of function that takes one, and calls of
// it from every kind of code.

enum Shape { Sq { n: i64 }, Bar { w: i64, h: i64 } }

// The cases of a dispatch, each judged against the arguments of the call.
fn area(s: Shape.Sq, k: i64) -> i64 requires k > 0 { s.n * s.n * k } // abort:elide
fn area(s: Shape.Bar, k: i64) -> i64 requires k > 0 && k < 100 { s.w * s.h * k } // abort:elide

// A generic's clause may name its constants.
fn pick<i64 N>(xs: i64[N]&, i: i64) -> i64 requires i >= 0 && i < N { xs[i] } // bce:elide
fn size<i64 N>(xs: i64[N]&) -> i64 requires N > 0 { N }

var table: i64[>..] = [1, 2, 3];
fn look(i: i64) -> i64 requires 0 <= i && i < table.len { table[i] } // bce:elide
let early = look(2);

// One that takes a block, whose calls are its writer's.
fn each<F>(n: i64) requires n >= 0 { for i in n { F(i); } }

struct Name { text: u8[varint] }
fn format(out: u8[>..]&, n: const Name&) requires out.len < 1000 { format(out, "<", n.text, ">"); }

export fn requires_forms_half(n: i64) -> i64 requires n >= 0 { n / 2 }

simd fn scale(xs: f32[>..]&, n: i64) requires 0 <= n && n <= xs.len {
    simd for i in n { xs[i] = xs[i] * 2.0; } // bce:elide
}

fn at(xs: f32[:], i: i64) -> f32 requires i >= 0 && i < xs.len { xs[i] } // bce:elide

fn total(xs: f32[:]) -> f32 {
    reduce var t: f32 = 0.0;
    par for i in xs.len { t += at(xs, i); } // requires:met
    t
}

coro fn walk(xs: f32[:]) yield f32 {
    for i in xs.len { yield at(xs, i); }
}

checkfree fn ends(xs: f32[:]) -> f32 {
    if xs.len == 0 { return 0.0; }
    at(xs, 0) + at(xs, xs.len - 1) // requires:met
}

fn main() {
    var shapes: Shape[>..] = [];
    shapes.push(Shape.Sq { n: 2 });
    shapes.push(Shape.Bar { w: 2, h: 3 });
    for s, i in shapes { print(area(s, i + 1)); } // requires:met
    let fixed: i64[3] = [4, 5, 6];
    var t = early;
    let n = size(fixed); // requires:met
    for i in n { t += pick(fixed, i); } // requires:met
    // Nothing says what a block will be passed.
    each(table.len) { t += look(it); }; // requires:open
    print(t, " ", Name { text: "goose" });

    print(requires_forms_half(9)); // requires:met

    var xs: f32[>..] = [];
    for i in 20 { xs.push(i); }
    scale(xs, 10); // requires:met
    print(total(xs), " ", ends(xs));
    var frame = walk { xs: xs[..4] };
    var sum: f32 = 0.0;
    loop {
        let v, more = resume(frame);
        if !more { break; }
        sum += v;
    }
    print(sum);

    for i in 1..4 {
        fn within(j: i64) -> i64 requires j <= i { i - j }
        print(within(1), within(i)); // requires:met
    }
}
