// error: variants Dup.Ok and Dup.Also have the same ordinal, 200
// error: ordinal -1 of Neg.Ok is negative: ordinals are 0 or more
// error: variant Full.B leaves its ordinal off, and the next free one does not fit u8
// Ordinals are unique, 0 or more, and fit their type, the ones assigned too.
enum Dup(ordinal: u16) { Ok(200), Also(200) }
enum Neg(ordinal: i16) { Ok(-1) }
enum Full(ordinal: u8) { A(255), B }
fn main() {}
