// Growing and shrinking a resizable that has no header of its own, laid out in its holder's run,
// through a reference variable that can be rebound (§§3.9, 5.1).
struct List { focus: i64&<u32>?, values: i64[>..] }
struct Doc { name: u8[], values: i64[>..] }
struct Tag { v: i64 }
struct Inner { tag: Tag, focus: i64&<u32>?, values: i64[>..] }
struct Outer { n: i64, inner: Inner }

fn format(out: u8[>..]&, t: Tag) { out.append("T"); }

fn after_self_relative_field() {
    var list = List { values: [11, 22, 33] };
    var other = List { values: [44] };
    var selected .= list;
    selected.values.push(44);
    print(list.values);
    selected.values.pop();
    selected.values.resize(2, 0);
    print(list.values);
    // The receiver is the array selected named before its argument rebinds selected.
    selected.values.resize(block { selected .= other; break 1; }, 0);
    print(list.values, " ", other.values);
    selected.values.clear();
    print(list.values.len, " ", other.values.len);
}

fn after_variable_prefix() {
    var doc = Doc { name: "ab", values: [1, 2] };
    var selected .= doc;
    selected.values.push(3);
    selected.values.pop_n(2);
    print(doc.name, " ", doc.values);
}

fn nested_tail() {
    var outer = Outer { n: 1, inner: Inner { tag: Tag { v: 5 }, values: [1, 2] } };
    var selected .= outer;
    selected.inner.values.push(3);
    // A format overload in the call pins Inner, which has no header of its own either.
    print(selected.inner);
}

fn main() {
    after_self_relative_field();
    after_variable_prefix();
    nested_tail();
}
