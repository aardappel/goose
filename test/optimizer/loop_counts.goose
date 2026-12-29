// What a loop leaves behind: a counter its body steps by at most one is no
// further along than the loop, and neither is an array it pushes at most one
// element onto each time round, whether or not every iteration does.
fn each(xs: i64[:]) {
    var n = 0;
    var kept: i64[>..] = [];
    var all: i64[>..] = [];
    for x in xs {
        if x > 3 { n++; kept.push(x); }
        all.push(x);
    }
    assert(0 <= n && n <= xs.len); // abort:elide
    assert(kept.len <= xs.len); // abort:elide
    assert(all.len == xs.len); // abort:elide
    print(n, " ", kept, " ", all);
}
fn range(xs: i64[:], n: i64) {
    var past = 5;
    var kept: i64[>..] = [];
    for i in 1..n {
        if i >= xs.len { break; }
        if xs[i] > 3 { past++; kept.push(i); continue; }
    }
    if n > 0 { assert(past < n + 5); } // abort:elide
    if n > 0 { assert(kept.len < n); } // abort:elide
    print(past, " ", kept);
}

// No such bound: the array looped over grows, twice in one iteration, in a
// loop of its own, more than one, by another name, or not one at a time. All
// of it holds as it is run here.
fn unbound(xs: i64[>..]&, ys: i64[>..]&) {
    var n = 0;
    for x in xs { if x > 100 { xs.pop(); } n++; }
    assert(n <= xs.len); // abort:keep
    var twice: i64[>..] = [];
    for x in ys { if x > 0 { twice.push(x); } if x > 1 { twice.push(x); } }
    assert(twice.len <= ys.len * 2); // abort:keep
    var inner: i64[>..] = [];
    for x in ys { for i in x { inner.push(i); } }
    assert(inner.len <= ys.len + 1); // abort:keep
    var from: i64[>..] = [];
    for x in ys { if x > 1 { from.append(ys[..1]); } }
    assert(from.len <= ys.len); // abort:keep
    xs.clear();
    for i in ys.len { if i > 0 { xs.push(i); } more(ys, xs); }
    assert(xs.len <= 7); // abort:keep
    print(n, " ", twice.len, " ", inner.len, " ", from.len, " ", xs.len);
}
fn more(a: i64[>..]&, b: i64[>..]&) { for x in a { b.push(x); } }

fn shrinks(limit: i64) {
    var own: i64[>..<] = [1, 2, 3, 4, 5];
    var n = 0;
    for x in own { if x > limit { own.pop(); } n++; }
    assert(n <= own.len); // abort:keep
    var ones: i64[>..] = [];
    for x in own { for i in x % 2 { ones.push(i); } }
    assert(ones.len <= own.len); // abort:keep
    var either: i64[>..] = [];
    for x in own { if x <= limit { either.push(1); } else { either.push(2); either.push(3); } }
    assert(either.len <= own.len); // abort:keep
    var pushed: i64[>..] = [];
    for x in own { pushed.push(block { if x > limit { pushed.push(1); } x }); }
    assert(pushed.len <= own.len); // abort:keep
    print(n, " ", ones.len, " ", either.len, " ", pushed.len);
}

fn main() {
    each([1, 5, 9]);
    range([1, 5, 9], 9);
    range([1, 5, 9], 2);
    var a: i64[>..] = [1, 2, 3];
    var b: i64[>..] = [2, 1];
    unbound(a, b);
    shrinks(9);
}
