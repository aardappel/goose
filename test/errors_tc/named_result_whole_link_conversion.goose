// error: the result of entries, a named Entry[], is received as Entry[>..]
// The resizable receiver keeps the elements without the Entry[] that owner points at (§3.9).
struct Entry { field: i64[1], owner: Entry[]&<u32>? }

fn entries() -> Entry[] {
    var xs: Entry[] = [Entry { field: [42] }];
    xs[0].owner .= xs;
    return xs;
}

fn main() {
    var grown: Entry[>..] = entries();
    print(grown.len);
}
