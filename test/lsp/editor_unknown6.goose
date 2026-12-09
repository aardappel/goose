// lsp: fixture for test/lsp_protocol.py: a "Change to" fix offers only the
// names in scope where the unknown one is: not `counter`, a local of
// another function, nor `later`, declared after it.
fn tally() -> i64 {
    var counter = 0;
    counter += 1;
    counter
}

fn main() {
    let total = 1;
    print(countr + total);
    let later = 2;
    print(later);
}

// lsp: error 12
// lsp: action 12 none
