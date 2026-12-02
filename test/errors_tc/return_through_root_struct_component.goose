// error: returning a reference rooted
root struct Owner { items: i64[>..] }

fn pass_owner<F: fn(Owner&)>(o: Owner&) { F(o); }

fn with_local<F: fn(Owner&)>() {
    var local_owner = Owner { items: [42] };
    pass_owner(local_owner, F);
}

fn bad() -> i64[:] {
    with_local() { o: Owner& => return o.items[..]; };
    return [];
}

fn main() {
    print(bad()[0]);
}
