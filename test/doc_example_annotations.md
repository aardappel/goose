The checker must compile this example: none of its comments mark live code as
an expected error.

```goose
fn main() {
    print("say \"// error\""); /* // error */
    print('"', """literal // error""");
    print("""
        raw // error
        """);
    /* /* nested */ still a comment: // error
    */ // error: no code on this line
    // invalid(); // error
    print("ok"); // An ordinary note mentioning // error
}
```

Conversely, a trailing annotation after a literal or a block comment still
marks a genuinely invalid example.

```goose
fn main() {
    missing("/*"); /* note */ // error: unknown function
}
```
