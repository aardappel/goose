// lsp: fixture for test/lsp_protocol.py: per-variant constants
// (docs/design/dispatch_enums.md) read like read-only properties.
enum Coin(
    // What it is called.
    label: u8[:],
    cents: i64,
) {
    Penny("penny", 1),
    Dime("dime", 10),
}

fn main() {
    let c = Coin.Dime;
    print(c.label, " ", c.cents);
}
// lsp: hover 14:13 "constant label: "
// lsp: hover 14:13 "What it is called."
// lsp: hover 14:27 "constant cents: i64"
// lsp: token 14:13 property+readonly
