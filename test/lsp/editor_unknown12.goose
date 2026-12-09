// lsp: fixture for test/lsp_protocol.py: a generic struct's type parameter
// is a candidate for an unknown type in its fields.
struct Box<Elem> { v: Elme }

fn main() { print(1); }

// lsp: error 3
// lsp: action 3 "Change to `Elem`" -> "struct Box<Elem> { v: Elem }"
