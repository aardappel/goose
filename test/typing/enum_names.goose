// Names, ordinals and fingerprints (docs/design/dispatch_enums.md §5).

enum Status(ordinal: u16) {
    Ok(200),
    Created(201),
    NotFound(404),
    Gone,   // 405

    fn is_error(s) -> bool { s.ordinal >= 400 }
}

// JEnum's rule: the ordinals written are reserved, and the rest count on
// from the previous variant's: A=1 B=0 C=2 D=10 E=11.
enum Jumpy(ordinal: u8) { A, B(0), C, D(10), E }

// `ordinal` anywhere in the list, left off with the values after it.
enum Level(label: u8[:], ordinal: i32, loud: bool = false) {
    Low("low"),
    High("high", 7, true),
    Max("max"),
}

enum Shape { Dot, Circle { r: f64 }, Rect { w: f64, h: f64 } }

enum Big(ordinal: u64) { Top(18446744073709551615), Five(5) }

// A fingerprint stays for a renamed type, other constants and functions, and
// changes for another order, name, ordinal or payload.
enum Dir { North, South }
enum Heading(deg: i32) {
    North(0) { fn back(h) -> Heading { Heading.South } },
    South(180),

    fn back(h) -> Heading { Heading.North }
}
enum Swapped { South, North }
enum Renamed { North, Sud }
enum Numbered(ordinal: u8) { North, South }
enum Renumbered(ordinal: u8) { North, South(5) }
enum Carrying { North, South { by: u8 } }

struct Node { val: i32, next: Node&<u16>? }

struct Save {
    level: i32,
    status: Status,
    shape: Shape..,
    tags: u8[varint],
    hist: i64[4],
    pad 2,
}

let STATUS_FP = fingerprint<Status>();

fn ordinal_of(j: Jumpy&) -> u8 { j.ordinal }

fn kind(c: Shape.Circle) { print(name_of(c), " ", c.r) }

fn main() {
    // Names, in both modes, of a variant type and through references.
    let s, ok = from_name<Status>("NotFound");
    print(ok, " ", name_of(s), " ", s.ordinal, " ", s.is_error());
    var c = Shape.Circle { r: 1.0 };
    let cr = &c;
    var v: Shape.. = Shape.Rect { w: 1.0, h: 2.0 };
    print(name_of(c), " ", name_of(cr), " ", name_of(v), " ", name_of(Shape.Dot), " ", v.name_of());
    kind(Shape.Circle { r: 2.0 });
    // Ordinals, assigned and written.
    for j in [Jumpy.A, Jumpy.B, Jumpy.C, Jumpy.D, Jumpy.E] { print(name_of(j), "=", ordinal_of(j)) }
    for l in [Level.Low, Level.High, Level.Max] { print(l.label, " ", l.ordinal, " ", l.loud) }
    // Lookups that find a variant, and that give the first and false.
    let t, found = from_ordinal<Status>(405);
    let u, known = from_name<Status>("Teapot");
    let w, gone = from_ordinal<Status>(-1);
    print(found, " ", t, " ", known, " ", u, " ", gone, " ", w);
    var name: u8[>..] = "D";
    let d, okd = from_name<Jumpy>(name);
    let top, oktop = from_ordinal<Big>(18446744073709551615);
    let k, okk = from_ordinal<Jumpy>(11 as u8);
    let e, oke = from_name<Jumpy>("");
    print(okd, " ", d, " ", oktop, " ", top, " ", okk, " ", k, " ", oke, " ", e);
    // Fingerprints that agree, and that differ.
    let fp = fingerprint<Dir>();
    print(fp == fingerprint<Heading>(), " ", fp == fingerprint<Swapped>(), " ",
          fp == fingerprint<Renamed>(), " ", fp == fingerprint<Dir..>());
    print(fingerprint<Numbered>() == fp, " ", fingerprint<Numbered>() == fingerprint<Renumbered>(),
          " ", fp == fingerprint<Carrying>());
    // Pinned: Appendix F's canonical texts, hashed.
    const assert fingerprint<Status>() == 8338470697840260806, "Status's fingerprint changed";
    const assert STATUS_FP == fingerprint<Status>(), "a let keeps the constant";
    print(STATUS_FP, " ", fingerprint<Shape..>(), " ", fingerprint<Node>(), " ", fingerprint<Save>());
}
