// lsp: fixture for test/lsp_protocol.py: the in-scope local a "Change to"
// fix offers: a parameter of the enclosing function.
fn tally(counter: i64) -> i64 {
    counter + countr
}

fn main() { print(tally(1)); }

// lsp: error 4
// lsp: action 4 "Change to `counter`" -> "    counter + counter"
