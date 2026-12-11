// lsp: fixture
fn capacity<i64 N>(a: u8[..N]&) -> i64 { N }
fn main() {
    var a: u8[..7] = [];
    print(capacity(a));
}
// lsp: hover 2:17 "integer generic parameter i64 N"
// lsp: hover 2:42 "integer generic parameter i64 N"
// lsp: definition 2:42 -> 2:17
// lsp: token 2:17 parameter
// lsp: token 2:42 parameter
