// error: embed_file: NUL character in file path
let path = "../codegen/embed_file.txt\0ignored";
fn main() { print(embed_file(path).len); }
