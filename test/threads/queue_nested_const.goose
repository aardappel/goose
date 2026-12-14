// Queue identity ignores constness inside arrays and generic arguments too.
// Each receive must find its send, without an unsent-queue warning (§11.2).
struct Box<T> { value: T }
enum Event<T> { Data { value: T }, Stop }

fn receive<T>() -> T {
    let value, ok = qget<T>(0);
    assert(ok);
    return value;
}

thread_fn send() {
    let fixed: Box<const i64>[1] = [Box<const i64> { value: 7 }];
    qput(fixed);
    let limited: Box<const i64>[..2] = [Box<const i64> { value: 8 }];
    qput(limited);
    let sized: Box<const i64>[] = [Box<const i64> { value: 9 }];
    qput(sized);
    let nested: Box<const i64>[1][1] = [[Box<const i64> { value: 10 }]];
    qput(nested);
    let boxed: Box<Box<const i64>[1]> = Box { value: fixed };
    qput(boxed);
    let events: Event<const i64>[1] = [Event<const i64>.Data { value: 11 }];
    qput(events);
    let variable: Box<const i64>[varint] = [Box<const i64> { value: 12 }];
    qput(variable);
    var grow: Box<const i64>[>..] = [Box<const i64> { value: 13 }];
    qput(grow);
    var shrink: Box<const i64>[>..<] = [Box<const i64> { value: 14 }];
    qput(shrink);
    let variant: Event<const i64>.Data[1] = [Event<const i64>.Data { value: 15 }];
    qput(variant);
    // The default sized-array length and an explicit u32 have one queue.
    let explicit: Box<const i64>[u32] = [Box<const i64> { value: 16 }];
    qput(explicit);
}

fn main() {
    // Join first so the nonblocking receives don't depend on scheduling.
    thread_wait(thread_spawn(send));
    let fixed = receive<Box<i64>[1]>();
    let limited = receive<Box<i64>[..2]>();
    let sized = receive<Box<i64>[]>();
    let nested = receive<Box<i64>[1][1]>();
    let boxed = receive<Box<Box<i64>[1]>>();
    let events = receive<Event<i64>[1]>();
    let variant = receive<Event<i64>.Data[1]>();
    let variable = receive<Box<i64>[varint]>();
    let grow = receive<Box<i64>[>..]>();
    let shrink = receive<Box<i64>[>..<]>();
    let explicit = receive<Box<i64>[u32]>();
    // Constness can differ in the other direction as well, including qpoll.
    let reverse: Box<i32>[1] = [Box<i32> { value: 17 }];
    qput(reverse);
    let back, ok = qpoll<Box<const i32>[1]>();
    assert(ok && back[0].value == 17);
    print(fixed[0].value, " ", limited[0].value, " ", sized[0].value, " ",
          nested[0][0].value, " ", boxed.value[0].value, " ", events[0]);
    print(variable[0].value, " ", grow[0].value, " ", shrink[0].value, " ",
          variant[0].value, " ", explicit[0].value);
}
