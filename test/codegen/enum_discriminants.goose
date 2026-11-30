// dump-runtime
// Explicit integer discriminants (§3.5): tag widths, implicit +1, constant
// expressions, fixed & variable payloads, equality, serialization/verify,
// and default<T>() when variant 0 has a non-zero discriminant.

const BASE = 10;

enum SmallU8 {
    A = 5,
    B,
    C = 255,
}

enum SmallI8 {
    Lo = -128,
    Hi = 127,
}

enum WideU16 {
    Lo = 256,
    Next,
}

enum WideI16 {
    Neg = -129,
    Pos = 128,
}

enum ExtremeI32 {
    Min = -2147483647 - 1,
    Mid = BASE * 2 - 5,
    Max = 2147483647,
}

enum Shape {
    Circle { r: i32 } = -10,
    Rect { w: i32, h: i32 } = 1000,
    Dot,
}

enum Msg {
    Ping = 70000,
    Text { body: u8[] } = -500,
}

enum Node {
    Leaf { v: i32 } = -5,
    Link { target: Node.Leaf&<u16>? } = 10,
}

struct Holder {
    s: SmallU8,
    n: i32,
}

fn describe_shape(s: Shape) -> i32 {
    match s {
        Circle c => c.r,
        Rect r => r.w * r.h,
        Dot => -1,
    }
}

fn describe_msg(m: Msg..&) -> i64 {
    match m {
        Ping => -1,
        Text &t => t.body.len,
    }
}

fn main() {
    // Tag sizes and encoded tag bytes via bytes_of on 1-element arrays.
    let au8: SmallU8[1] = [SmallU8.B];
    let bu8 = bytes_of(au8);
    print("u8 ", bu8.len, " ", bu8[0]);

    let ai8: SmallI8[1] = [SmallI8.Lo];
    let bi8 = bytes_of(ai8);
    print("i8 ", bi8.len, " ", bi8[0]);

    let au16: WideU16[1] = [WideU16.Next];
    let bu16 = bytes_of(au16);
    print("u16 ", bu16.len, " ", bu16[0], " ", bu16[1]);

    let ai16: WideI16[1] = [WideI16.Neg];
    let bi16 = bytes_of(ai16);
    print("i16 ", bi16.len, " ", bi16[0], " ", bi16[1]);

    // i32 extremes: match, equality, and 4-byte tag width.
    let e_min: ExtremeI32 = ExtremeI32.Min;
    let e_mid: ExtremeI32 = ExtremeI32.Mid;
    let e_max: ExtremeI32 = ExtremeI32.Max;
    let ai32: ExtremeI32[1] = [e_mid];
    let bm = match e_min { Min => 1, Mid => 2, Max => 3 };
    let bx = match e_max { Min => 1, Mid => 2, Max => 3 };
    print("i32 ", bytes_of(ai32).len, " ", bm, " ", bx, " ", e_min == ExtremeI32.Min, " ", e_min == e_max);

    // Payload-bearing fixed-mode enum: match, equality, implicit +1 (1001).
    let c1: Shape = Shape.Circle { r: 7 };
    let c2: Shape = Shape.Circle { r: 7 };
    let r1: Shape = Shape.Rect { w: 3, h: 4 };
    let d1: Shape = Shape.Dot;
    print("shape ", describe_shape(c1), " ", describe_shape(r1), " ", describe_shape(d1), " ", c1 == c2, " ", c1 == r1);

    // Serialization + verification (valid tag accepted, unassigned tag 0 rejected).
    var shapes: Shape[>..] = [];
    shapes.push(d1);
    let d_bytes = to_bytes(shapes);
    let d_back, d_ok = from_bytes<Shape[>..]>(d_bytes);
    var bad_bytes: u8[>..] = [];
    for b in d_bytes { bad_bytes.push(b); }
    // Overwrite the tag bytes of element 0 (after the 1-byte varint length) with 0.
    bad_bytes[1] = 0;
    bad_bytes[2] = 0;
    let _, bad_ok = from_bytes<Shape[>..]>(bad_bytes);
    print("verify ", d_ok, " ", d_back.len == 1 && d_back[0] == d1, " ", bad_ok);

    // Variable-mode enum with dynamic payload (size walk, eq walk, verify walk).
    let m1: Msg.. = Msg.Text { body: [65, 66, 67] };
    let m2: Msg.. = Msg.Text { body: [65, 66, 67] };
    let m3: Msg.. = Msg.Ping;
    var msgs: Msg..[>..] = [];
    msgs.push(Msg.Text { body: [65, 66, 67] });
    let m_bytes = to_bytes(msgs);
    let m_back, m_ok = from_bytes<Msg..[>..]>(m_bytes);
    var m_eq = false;
    for x in m_back { m_eq = x == m1; }
    print("var ", describe_msg(m1), " ", describe_msg(m3), " ", m1 == m2, " ", m1 == m3, " ", m_ok, " ", m_back.len == 1 && m_eq);

    // Variant-typed self-relative reference through to_bytes / from_bytes (EmitVerifyLink).
    var nodes: Node..[>..] = [];
    let leaf = nodes.push(Node.Leaf { v: 42 });
    match leaf {
        Leaf &lf => { nodes.push(Node.Link { target: lf }); },
        Link &lk => {},
    };
    let n_bytes = to_bytes(nodes);
    let n_back, n_ok = from_bytes<Node..[>..]>(n_bytes);
    var linked_v: i32 = 0;
    for nd in n_back {
        match nd {
            Leaf &lf => {},
            Link &lk => {
                let t = lk.target;
                if t != null { linked_v = t.v; }
            },
        }
    }
    print("rellink ", n_ok, " ", linked_v);

    // default<T>() when variant 0 has a non-zero discriminant (direct & nested).
    let def_e = default<SmallU8>();
    let def_arr_1: SmallU8[1] = [def_e];
    let def_h = default<Holder>();
    let def_arr = default<SmallU8[2]>();
    print("default ", def_e == SmallU8.A, " ", bytes_of(def_arr_1)[0], " ", def_h.s == SmallU8.A, " ", def_arr[1] == SmallU8.A);
}
