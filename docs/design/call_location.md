# Call location: `src_file()` and `src_line()`

A log line wants the file and the line of the call that wrote it.
`src_file()` and `src_line()` give them
([reference](../reference.md#src_file-and-src_line), spec §12): both are
constants the compiler takes from the call it parsed, so there is no macro and
no stack walk, and inlining cannot move them. As the default of a parameter
they name the call that left the argument out:

```goose
fn info(text: u8[:], file: u8[:] = src_file(), row: i64 = src_line()) {}
```

Nothing further is planned. This note records what was left out on purpose,
for whoever wants to extend it.

* **The path.** `src_file()` is the last segment of the source file's path.
  A runtime abort prints the path the compiler loaded, which may be a home
  directory or a checkout. In a log line that path would be baked into every
  binary that logs. The price is that two source files with the same base name
  cannot be told apart.
* **The column.** It stays in the compiler. A diagnostic shows it, a program
  cannot ask for it.
* **The library's own failures** do not use these builtins. A check that fails
  inside a standard library function reports the program's call into the
  library through a hidden parameter
  ([implementation §6.4](../implementation.md#64-the-calling-convention-c3)).
  That location is not available to a program.
