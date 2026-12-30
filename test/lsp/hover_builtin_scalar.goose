// lsp: fixture for test/lsp_protocol.py: a suffix right after a builtin
// scalar's name is the suffix's hover, not the scalar's; `k:i64` is i64's;
// what follows a scalar that is no suffix (`,`, ` `, `=`) has none.
struct Node { v: i64 }

fn f(a: i64[:], b: i64&, c: u8?, v: i64[u8], n: Node&<u8>?) -> i64 { 0 }

fn main() {
    let w: i64 = 0;
    print(w);
}

fn g(k:i64) -> i64 { k }

// lsp: hover 6:12 "type i64[:]"
// lsp: hover 6:14 "type i64[:]"
// lsp: hover 6:23 "type i64&"
// lsp: hover 6:31 "type u8?"
// lsp: hover 6:40 "type i64[u8]"
// lsp: hover 6:43 "type i64[u8]"
// lsp: hover 6:53 "relative reference"
// lsp: hover 6:58 "type Node&<u8>?"
// lsp: hover 6:9 "type i64"
// lsp: hover 6:64 "type i64"
// lsp: nohover 9:15
// lsp: nohover 9:16
// lsp: nohover 6:67
// lsp: hover 13:8 "type i64"
