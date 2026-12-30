// lsp: fixture for test/lsp_protocol.py: no builtin-type or type-suffix
// hover in comments, strings or index expressions. Counts in i64, kept in
// a u8[4] buffer, read as T[0].
/* A block comment naming f32 and Point[>..], /* nested i32[:] */ still. */
struct Point { x: i64, y: i64 }

fn first<T>(xs: T[:]) -> T { xs[0] }

fn main() {
    let M = [[1, 2], [3, 4]];
    let A = [5, 6];
    let note = "an i64 and a T[0] or u8[4]";
    let raw = """i32 and Point[:]""";
    var pts: Point[>..] = [];
    pts.push(Point { x: 1, y: 2 });
    print(M[1][0], A[0], note, raw, first(A[0..2]), pts[0].x);
}

// lsp: nohover 2:63
// lsp: nohover 3:9
// lsp: nohover 3:30
// lsp: nohover 4:27
// lsp: nohover 4:41
// lsp: nohover 4:61
// lsp: nohover 12:20
// lsp: nohover 12:32
// lsp: nohover 12:41
// lsp: nohover 13:18
// lsp: nohover 13:32
// lsp: nohover 16:13
// lsp: nohover 16:16
// lsp: nohover 16:22
// lsp: nohover 16:45
// lsp: nohover 16:57
// lsp: hover 7:19 "type T[:]"
// lsp: hover 14:20 "type Point[>..]"
// lsp: hover 5:19 "type i64"
