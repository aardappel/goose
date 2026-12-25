// An assert, a capacity, pop_n and resize check that the bounds facts already
// settle is left out (Call::nobc), and one they do not is kept. Arrays and
// counts come from loaded values, so each function proves only what its own body
// states.

fn implied(xs: i64[:], i: i64) -> i64 {
    guard i >= 0 && i < xs.len else { return 0; }
    assert(i >= 0);                           // abort:elide
    assert(i < xs.len && xs.len > 0);         // abort:elide
    assert(!(i > xs.len) || i == 7);          // abort:elide (the first side holds)
    assert(i != xs.len);                      // abort:elide
    assert(i > 0);                            // abort:keep
    assert(i + 1 < xs.len);                   // abort:keep
    return xs[i];                             // bce:elide
}

fn stated_once(xs: i64[:], n: i64) -> i64 {
    assert(n >= 1 && n <= xs.len);            // abort:keep
    assert(n <= xs.len);                      // abort:elide (the first one stated it)
    var s = 0;
    for i in n {
        assert(i < n);                        // abort:elide
        assert(i < xs.len);                   // abort:elide
        s += xs[i];                           // bce:elide
    }
    return s;
}

fn after_write(n: i64) -> i64 {
    var m = n;
    assert(m > 3);                            // abort:keep
    m -= 1;
    assert(m > 2);                            // abort:elide
    assert(m > 3);                            // abort:keep
    return m;
}

var calls = 0;

fn counted(x: u8) -> u8 {
    calls++;
    return x;
}

// A condition that changes tracked state states and proves nothing.
fn condition_effects(x: u8) -> i64 {
    assert((counted(x) & 15) < 16);           // abort:keep
    assert((x & 15) < 16);                    // abort:elide
    return calls;
}

fn wrapped(x: u32) -> bool {
    assert(x - 1 < x || x == 0);              // abort:keep (0 - 1 wraps)
    return true;
}

// The right operand may never have run. Proving it must not give the
// following code a nonzero divisor or a non-null index.
fn short_count(a: i64, b: i64) -> i64 {
    assert(b >= 0);
    assert(b == 0 || a % b < b);              // abort:elide
    assert((b == 0 || a % b < b) && b != 0);  // abort:keep
    return b;
}

var items: i32[>..] = [];
type Item = u32 in items;
type MaybeItem = u32 in? items;

fn short_index(m: MaybeItem, other: MaybeItem) -> Item {
    assert(!m || m == other);
    return m as Item;                         // bce:keep
}

fn fill_small(xs: i64[:]) -> i64 {
    var a: i64[..8] = [];
    for x in xs {
        if a.len < 8 { a.push(x); }           // abort:elide
    }
    var b: i64[..4] = [];
    b.push(1);                                // abort:elide
    b.push(2);                                // abort:elide
    b.append([3, 4]);                         // abort:elide
    guard a.len <= 3 else { return a.len + b.len; }
    b.pop_n(4);                               // abort:elide
    b.append(a);                              // abort:elide
    return b.len;
}

fn fill_unknown(a: i64[..4]&, x: i64) -> i64 {
    a.push(x);                                // abort:keep
    a.push(x);                                // abort:keep
    return a.pop();                           // abort:elide
}

fn shrink(l: i64[>..<]&, n: i64) -> i64 {
    l.pop_n(n);                               // abort:keep
    guard n <= l.len else { return l.len; }
    l.pop_n(n);                               // abort:elide (0 <= n since the first)
    return l.len;
}

fn sizes(l: i64[>..<]&, s: i64[..8]&, n: i64) -> i64 {
    l.resize(n, 0);                           // abort:keep (n may be negative)
    l.resize(n + 1, 0);                       // abort:elide
    l.resize(n);                              // abort:elide (one less than it holds)
    s.resize(n, 5);                           // abort:keep (n may exceed 8)
    s.resize(n, 5);                           // abort:elide
    return l.len + s.len;
}

fn divisors(a: i64, b: i64, c: u32, d: u32) -> i64 {
    guard b > 0 && d > 0 else { return 0; }
    return a / b + a % b + (c / d + c % d);
}

// 0, 1, 2 and so on, as elements, whose values the analysis does not know.
fn filled(n: i64) -> i64[>..<] {
    var a: i64[>..<] = [];
    for i in n { a.push(i); }
    return a;
}

fn main() {
    let k = filled(20);
    let xs = [5, 6, 7, 8, 9, 10, 11, 12, 13, 14];
    print(implied(xs[..], k[3]), " ", implied(xs[..k[4]], k[2]), " ", implied(xs[..], k[10]));
    print(stated_once(xs[..], k[10]), " ", stated_once(xs[k[1]..k[5]], k[2]));
    print(after_write(k[5]), " ", after_write(k[9]));
    print(condition_effects(k[3] as u8), " ", condition_effects(k[19] as u8));
    print(wrapped(k[0] as u32), " ", wrapped(k[9] as u32));
    items.push(1);
    let ids: MaybeItem[2] = [0 as Item, null];
    print(short_count(k[5], k[2]), " ", short_index(ids[k[0]], ids[k[0]]));
    print(fill_small(xs[..k[9]]), " ", fill_small(xs[..k[3]]));
    var a: i64[..4] = [];
    a.append(xs[..k[1]]);
    print(fill_unknown(a, k[3]), " ", fill_unknown(a, k[4]), " ", a.len);
    var l = filled(k[10]);
    print(shrink(l, k[2]), " ", shrink(l, k[4]));
    var s: i64[..8] = [];
    print(sizes(l, s, k[7]), " ", sizes(l, s, k[2]));
    print(divisors(-k[7], k[2], k[9] as u32, k[4] as u32), " ",
          divisors(k[7], k[3], k[0] as u32, k[1] as u32), " ",
          divisors(k[7], k[0], k[0] as u32, k[1] as u32));
}
