// error: fn f's requires clause: `on` is not a comparison; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn assert(cond: bool) { print(cond); }
fn f(on: bool) requires on { print(on); }
fn main() { f(true); }
