struct Inner {
    tag: u8,
    pad,
    pad 2,
    code: i64,
    tail: i64[>..],
}

struct Outer {
    label: u8[],
    body: Inner,
}

fn make_inner(k: i64) -> Inner {
    var v = Inner { tag: 7, code: k * 10, tail: [] };
    v.tail.push(k);
    v.tail.push(k + 1);
    return v;
}

enum Op { Add { x: i64 }, Mul { x: i64 } }

fn step(o: Op.Add, base: i64) -> u8[>..] { str("add:", base + o.x) }
fn step(o: Op.Mul, base: i64) -> u8[>..] { str("mul:", base * o.x) }

struct Msg { text: u8[] }

fn main() {
    var out = Outer { label: str("pkt-", 42), body: make_inner(5) };
    out.body.tail.push(99);
    print(out.label, " ", out.body.tag, " ", out.body.code, " ", out.body.tail);

    let a: Op = Op.Add { x: 3 };
    let b: Op = Op.Mul { x: 4 };
    var msgs: Msg[>..] = [];
    msgs.push(Msg { text: str("[", step(a, 10), "]") });
    msgs.push(Msg { text: str("[", step(b, 10), "]") });
    for &m in msgs { print(m.text); }
}
