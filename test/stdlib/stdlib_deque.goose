// runtime-debug: ring growth while wrapped, both ends, slot reuse and copy semantics.
import deque;
import std;

fn verify(q: deque<i64>&, model: i64[:]) {
    let a, b = q.as_slices();
    assert(q.count == model.len && a.len + b.len == model.len);
    for i in model.len { assert(q.at(i) == model[i]); }
    for i in a.len { assert(a[i] == model[i]); }
    for i in b.len { assert(b[i] == model[a.len + i]); }
}

fn wrap_and_grow() {
    var q = deque<i64> {};
    block {
        let a, b = q.as_slices();
        assert(a.len == 0 && b.len == 0);
    }
    for n in 8 { q.push_back(n); }
    for n in 5 { assert(q.pop_front() == n); }
    for n in 8..13 { q.push_back(n); }
    block {
        let a, b = q.as_slices();
        assert(a.len == 3 && b.len == 5);
        a[0] += 100;
        b[4] += 100;
    }
    q.push_front(4);
    q.push_back(13);
    assert(q.pop_front() == 4 && q.pop_front() == 105);
    assert(q.pop_back() == 13 && q.pop_back() == 112);
    for n in 6..12 { assert(q.pop_front() == n); }
    assert(q.count == 0);
    for n in 20000 { q.push_front(n); assert(q.pop_back() == n); }
    assert(q.slots.len == 16);
    q.clear();
    assert(q.count == 0 && q.slots.len == 0);
    for n in 8 { q.push_back(n); }
    for n in 100000 {
        assert(q.pop_front() == n);
        q.push_back(n + 8);
    }
    assert(q.count == 8 && q.slots.len == 8);
    assert(q.at(0) == 100000 && q.at(7) == 100007);
}

// A deterministic mixed workload checked against a plain, shifted array.
fn differential() {
    var q = deque<i64> {};
    var model: i64[>..<] = [];
    var state = 509;
    for i in 4096 {
        state = (state * 25173 + 13849) % 65536;
        let op = state / 16384;
        if op == 0 || model.len == 0 {
            q.push_front(i); model.insert_at(0, i);
        } else if op == 1 {
            q.push_back(i); model.push(i);
        } else if op == 2 {
            assert(q.pop_front() == model[0]); model.remove_at(0);
        } else {
            assert(q.pop_back() == model[model.len - 1]); model.pop();
        }
        verify(q, model);
    }
}

struct Cell { n: i64 }
struct Job { id: i64, cell: Cell& }

fn worklist() {
    var cells: Cell[4] = [Cell { n: 0 }, Cell { n: 0 }, Cell { n: 0 }, Cell { n: 0 }];
    var jobs = deque<Job> {};
    for i in 4 { jobs.push_back(Job { id: i, cell: cells[i] }); }
    let urgent = Job { id: 4, cell: cells[1] };
    jobs.push_front(urgent);
    while jobs.count != 0 {
        let job = jobs.pop_front();
        job.cell.n += job.id + 1;
    }
    assert(cells[0].n == 1 && cells[1].n == 7 && cells[2].n == 3 && cells[3].n == 4);
    var refs = deque<Cell&> {};
    for i in 4 { refs.push_front(cells[i]); }
    for i in 4 {
        let cell .= refs.pop_back();
        assert(cell .== cells[i]);
    }
}

fn main() {
    wrap_and_grow();
    differential();
    worklist();
    print("deque ok");
}
