fn main() {
    let a: i64[] = [10, 20];
    let bounds: i64[] = [0, 1, 2];
    print(a.chunk_at(bounds, 0));
    print(a.chunk_at(bounds, 9223372036854775807));
}
