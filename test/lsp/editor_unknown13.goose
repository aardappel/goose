// lsp: fixture for test/lsp_protocol.py: an unknown function's fix is a
// function: not `total`, a local `i64`, which is no call.
fn main() {
    let total = 1;
    print(totl(3) + total);
}

// lsp: error 5
// lsp: action 5 none
