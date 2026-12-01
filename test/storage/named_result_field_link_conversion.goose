// Converting a returned named array to resizable storage moves its elements together,
// which keeps their links to their own fields and to one another (§§3.9, 4.3, 7.3).
struct Entry { field: i64[1], inner: i64[1]&<u32>?, prev: Entry&<u32>? }
struct Held { entries: Entry[>..] }

fn entries() -> Entry[] {
    var xs: Entry[] = [Entry { field: [42] }, Entry { field: [43] }];
    xs[0].inner .= xs[0].field;
    xs[1].prev .= xs[0];
    return xs;
}

// A resizable named result is built in the receiver's run itself.
fn grown_entries() -> Entry[] {
    var xs: Entry[>..] = [];
    xs.push(Entry { field: [44] });
    xs.push(Entry { field: [45] });
    xs[1].inner .= xs[1].field;
    xs[1].prev .= xs[0];
    return xs;
}

fn first(e: Entry&?) -> i64 {
    if e { return e.field[0]; }
    return -1;
}

fn main() {
    var grown: Entry[>..] = entries();
    grown.push(Entry { field: [46] });
    assert(grown[0].inner .== grown[0].field && first(grown[1].prev) == 42);
    var shrinking: Entry[>..<] = grown_entries();
    assert(shrinking[1].inner .== shrinking[1].field && first(shrinking[1].prev) == 44);
    var held = Held { entries: entries() };
    assert(first(held.entries[1].prev) == 42);
    let value = entries();
    assert(value[0].inner .== value[0].field && first(value[1].prev) == 42);
    print(grown.len, " ", shrinking.len, " ", held.entries.len, " ", value.len);
}
