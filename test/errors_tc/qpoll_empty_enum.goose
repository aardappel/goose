// error: which are no value of type Job: Never has no variants
enum Never {}
struct Job { id: i32, value: Never }
fn main() {
    let job, ok = qpoll<Job>();
    print(ok);
}
