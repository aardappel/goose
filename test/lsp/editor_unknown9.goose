// lsp: fixture for test/lsp_protocol.py: a struct literal's unknown field
// ("P has no field cuont") offers the struct's fields.
struct P { count: i64, total: i64 }

fn main() {
    let p = P { cuont: 1, total: 2 };
    print(p.total);
}

// lsp: error 6
// lsp: action 6 "Change to `count`" -> "    let p = P { count: 1, total: 2 };"
