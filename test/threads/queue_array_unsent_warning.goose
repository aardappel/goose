// warning: no qput sends Box<i64>[2], so qget<Box<i64>[2]> receives nothing (§11.2)
// warning: no qput sends Box<i64>[..3], so qget<Box<i64>[..3]> receives nothing (§11.2)
// warning: no qput sends Box<i64>[u16], so qget<Box<i64>[u16]> receives nothing (§11.2)
// warning: no qput sends Box<i64>[varint], so qget<Box<i64>[varint]> receives nothing (§11.2)
// warning: no qput sends Box<i64>[>..], so qget<Box<i64>[>..]> receives nothing (§11.2)
// warning: no qput sends Box<i32>[1], so qget<Box<i32>[1]> receives nothing (§11.2)
// Ignoring nested constness must still distinguish array shapes, length
// storage and generic arguments. No receive may match these sends.
struct Box<T> { value: T }

fn missing<T>() {
    let value, ok = qget<T>(0);
    assert(!ok);
}

fn main() {
    let fixed: Box<const i64>[1] = [Box<const i64> { value: 7 }];
    qput(fixed);
    let limited: Box<const i64>[..2] = [Box<const i64> { value: 8 }];
    qput(limited);
    let sized: Box<const i64>[] = [Box<const i64> { value: 9 }];
    qput(sized);
    missing<Box<i64>[2]>();
    missing<Box<i64>[..3]>();
    missing<Box<i64>[u16]>();
    missing<Box<i64>[varint]>();
    missing<Box<i64>[>..]>();
    missing<Box<i32>[1]>();
    print("distinct array queues receive nothing");
}
