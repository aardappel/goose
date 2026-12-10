// error: variable LABEL may be used before it is assigned: globals initialize in declaration order, imported files first
// error: so LABEL has no value until its initializer at
// A constant of literals is typed ahead of the other globals, for the frames
// laid out among them, and still assigned only at its own declaration
// (§11.1): GV's initializer reads LABEL before LABEL's has run.
var GV: const u8[:] = LABEL;
const LABEL = "late";
fn main() { print(GV); }
