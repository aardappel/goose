// parse-only: functions in an enum dump back inside it, their first
// parameter untyped (docs/design/dispatch_enums.md).
enum Op {
    /// Adds.
    Plus { fn apply(op, x: i64, y: i64) -> i64 { x + y } },
    Minus {
        fn apply(op, x: i64, y: i64) -> i64 { x - y }
        inline fn short(op) -> bool { true }
    },
    fn first(op) -> i64 { 0 }
    Times { v: i64, recursive fn apply(op, x: i64, y: i64) -> i64 { x * y } },
    Point {},
    Dot,
    /// The default.
    deprecated "use apply" fn short(op) -> bool { false }
    checkfree fn last(op) -> i64 { 1 }
    trusted fn other(var op) -> i64 { 2 }
}
