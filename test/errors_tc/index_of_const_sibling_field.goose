// error: index_of
struct Container {
    extra: const i64,
    items: i64[4],
}

fn main() {
    var c = Container { extra: 99, items: [10, 20, 30, 40] };
    print(c.items.index_of(c.extra));
}
