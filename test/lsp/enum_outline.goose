// lsp: fixture for test/lsp_protocol.py: the outline lists an enum's
// constants, its variants with their cases, and its defaults under the enum
// (docs/design/dispatch_enums.md), not after it.
enum Op(sign: u8[:]) {
    Plus("+") { fn apply(op, x: i64, y: i64) -> i64 { x + y } },
    Minus("-") {
        fn apply(op, x: i64, y: i64) -> i64 { x - y }
        fn exact(op) -> bool { false }
    },
    Mod("%"),

    fn apply(op, x: i64, y: i64) -> i64 { x % y }
    fn exact(op) -> bool { true }
}

fn main() {
    let op = Op.Minus;
    print(op.sign, " ", op.apply(7, 2), " ", op.exact());
}
// lsp: symbol Op enum
// lsp: symbol Op.sign constant
// lsp: symbol Op.Plus enumMember
// lsp: symbol Op.Plus.apply function
// lsp: symbol Op.Minus.exact function
// lsp: symbol Op.Mod enumMember
// lsp: symbol Op.Mod.apply none
// lsp: symbol Op.apply function
// lsp: symbol Op.exact function
// lsp: symbol apply none
// lsp: symbol exact none
// lsp: symbol main function
