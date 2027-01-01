// A double-ended queue of normally copyable, fixed-size elements. The live
// sequence starts at head and wraps within slots (whose nonzero length is a
// power of two). Treat head and slots as bookkeeping and count as read-only.
struct deque<T> {
    head:  i64     = 0,
    count: i64     = 0,
    slots: T[>..<] = [],
}

fn deque_detail::grow<T>(q: deque<T>&, value: T) {
    if q.count == 0 {
        q.slots.push(value);
    } else {
        q.slots.check_length(q.count * 2, "deque: queue would outgrow its data stack");
        // In a full ring only [0..head) wraps. Place a second copy of the
        // ring immediately after the first; [head..head+count) is now linear.
        q.slots.append(q.slots[..]);
    }
}

inline fn push_back<T>(q: deque<T>&, value: T) {
    if q.count == q.slots.len { deque_detail::grow(q, value); }
    q.slots[(q.head + q.count) & (q.slots.len - 1)] .= value;
    q.count++;
}

inline fn push_front<T>(q: deque<T>&, value: T) {
    if q.count == q.slots.len { deque_detail::grow(q, value); }
    q.head = (q.head - 1) & (q.slots.len - 1);
    q.slots[q.head] .= value;
    q.count++;
}

inline fn pop_front<T>(q: deque<T>&) -> T {
    if q.count == 0 { abort("deque.pop_front: empty queue"); }
    let i = q.head;
    q.head = (q.head + 1) & (q.slots.len - 1);
    q.count--;
    return q.slots[i];
}

inline fn pop_back<T>(q: deque<T>&) -> T {
    if q.count == 0 { abort("deque.pop_back: empty queue"); }
    q.count--;
    return q.slots[(q.head + q.count) & (q.slots.len - 1)];
}

// Read without consuming a value, including the front (i=0) or back.
inline fn at<T>(q: deque<T>&, i: i64) -> T {
    if i < 0 || i >= q.count { abort("deque.at: index out of range"); }
    return q.slots[(q.head + i) & (q.slots.len - 1)];
}

// Two views in front-to-back order. No allocation, copying or rotation.
fn as_slices<T>(q: deque<T>&) -> T[:], T[:] {
    let tail = q.slots.len - q.head;
    let n = if tail < q.count { tail } else { q.count };
    return q.slots[q.head..q.head + n], q.slots[..q.count - n];
}

fn clear<T>(q: deque<T>&) {
    q.head = 0;
    q.count = 0;
    q.slots.clear();
}
