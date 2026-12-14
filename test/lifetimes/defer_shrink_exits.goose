// Values that leave a scope whose defers shrink an array: a copy, or a view
// of an array no defer shrinks, is complete and valid when the defers have
// run (§5.1, §6.6).
struct Item { v: i64 }

var log: Item[>..] = [];

fn copied(xs: i64[>..]&) -> i64 {
    defer { xs.pop(); xs.push(9); }
    let r = &xs[1];
    return r;
}

// The defer shrinks an array of another element type.
fn other_type(xs: i64[>..]&) -> i64& {
    defer { log.clear(); }
    return xs[0];
}

// The defer grows the array, which moves none of its elements.
fn grows(xs: i64[>..]&) -> const i64[:] {
    defer { xs.push(8); }
    return xs[0..2];
}

// The defer shrinks an array of its own.
fn own_array(xs: i64[>..]&) -> i64& {
    defer {
        var tmp: i64[>..] = [1, 2];
        tmp.pop();
        print("tmp ", tmp.len);
    }
    return xs[0];
}

fn main() {
    var xs: i64[>..] = [7, 2];
    log.push(Item { 1 });
    print(copied(xs), " ", xs[1]);
    print(other_type(xs), " ", log.len);
    let s = grows(xs);
    print(s[1], " ", xs.len);
    print(own_array(xs));
    let n: i64 = {
        defer { xs.pop(); }
        xs[0]
    };
    let t: const i64[:] = {
        defer { log.clear(); }
        xs[..]
    };
    print(n, " ", t.len);
}
