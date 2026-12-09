// lsp: fixture for test/lsp_protocol.py: an unknown member's fix is a
// builtin member: `psh` is `push`.
fn main() {
    var xs: i64[>..] = [];
    xs.psh(1);
    print(xs.len);
}

// lsp: error 5
// lsp: action 5 "Change to `push`" -> "    xs.push(1);"
