// error: a package source is a path or a git repository
// error: NUL character in package source
import std from "";
import tools from "./pkg_other_tools\0suffix";
fn main() {}
