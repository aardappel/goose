// runtime-debug: recursive named-result placement builds a tree
enum Json {
    Null,
    Num { v: f64 },
    Arr { children: Json..[] },
}

fn count_children(j: Json..&) -> i64 {
    match j {
        Null => 0,
        Num n => 0,
        Arr a => a.children.len,
    }
}

recursive fn total(j: Json..&) -> f64 {
    match j {
        Null => 0.0,
        Num &n => n.v,
        Arr &a => {
            var t = 0.0;
            for c in a.children { t += total(c); };
            return t;
        },
    }
}

fn main() {
    // Build a tree with two Num children inline (FEAT-001: recursive type compiles).
    let arr: Json.. = Json.Arr { children: [Json.Num { v: 1.0 }, Json.Num { v: 2.0 }] };
    print(count_children(arr));
    let leaf: Json.. = Json.Null;
    print(count_children(leaf));
    // FEAT-002: recursive traversal using match &-binders.
    let arr2: Json.. = Json.Arr { children: [Json.Num { v: 3.0 }, Json.Num { v: 5.0 }] };
    print(total(arr2));
}
