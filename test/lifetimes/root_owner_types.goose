// A holder's references lead to root structs of two types, so a field of one
// is passed beside the other struct, which does not own it: in functions
// nothing calls, whose parameters stand for any argument, and in called ones.
root struct Names { text: u8[>..] }
root struct Lists { a: i64[>..], b: i64[>..], c: i64[>..] }
struct Both { names: Names&, lists: Lists& }

fn add_length(names: Names&, out: i64[>..]&) { out.push(names.text.len); }
fn uncalled(both: Both) { add_length(both.names, both.lists.c); }
fn by_value(both: Both) { add_length(both.names, both.lists.c); }
fn by_reference(both: Both&) { add_length(both.names, both.lists.b); }

fn main() {
    var names = Names { text: [5, 6] };
    var lists = Lists { [], [], [] };
    let both = Both { names, lists };
    by_value(both);
    by_reference(both);
    names.text.push(7);
    by_value(both);
    print(lists.a.len, " ", lists.b[0], " ", lists.c[0], " ", lists.c[1]);
}
