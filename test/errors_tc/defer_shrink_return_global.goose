// error: cannot return a value that may point into g: the defer at
// A holder returned while a defer clears the global its slice views.
struct View { s: const i64[:] }

var g: i64[>..] = [1, 2];

fn view() -> View {
    defer { g.clear(); g.push(666); }
    return View { g[..] };
}

fn main() {
    print(view().s[0]);
}
