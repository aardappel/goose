// error: an array of fixed length cannot hold linear values (Task)
struct Task { buf: linear u8[:] }
trusted fn release(b: linear u8[:]) {}

fn main() {
    var task = Task { [] };
    let tasks = [task];
    release(take(task.buf));
}
