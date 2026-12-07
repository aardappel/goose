// error: a constant of enum S cannot take a fingerprint covering S's ordinals, which are assigned with its constants
// A fingerprint covers the ordinals, which the enum's constants give.
enum S(ordinal: u8, fp: u64) { A(0, fingerprint<S>()) }
fn main() {}
