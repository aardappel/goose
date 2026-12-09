var nodes: i64[>..] = [100, 200];

struct Record {
    idx: u32 in nodes,
    raw: u32,
}

fn format(out: u8[>..]&, id: u32 in nodes) {
    out.append("#");
    out.format(nodes[id]);
}

struct NodeItem {
    val: i64,
    selfref: NodeItem&?,
}

root struct GraphState {
    items: NodeItem[>..],
    tag: i64,
}

var gstate = GraphState { items: [], tag: 7 };

struct Badge {
    code: i64,
}

fn format(out: u8[>..]&, b: const Badge&) {
    out.append("[");
    out.format(b.code);
    out.append("]");
}

fn main() {
    let r = Record { idx: 1 as (u32 in nodes), raw: 999 };
    print(r);

    gstate.items.push(NodeItem { val: 10, selfref: null });
    gstate.items[0].selfref .= gstate.items[0];
    gstate.items.clear();
    print(gstate.items.len, " ", gstate.tag);

    var scratch: u8[>..<] = [];
    scratch.format(Badge { code: 42 }, ":", 5);
    print(scratch);
}
