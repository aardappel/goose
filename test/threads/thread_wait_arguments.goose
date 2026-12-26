// Both arguments are evaluated left to right on every wait (§2, §11.2).
thread_fn done() {}
thread_fn fail() { abort("failed"); }

fn main() {
    var out: u8[..512][2] = ["", ""];
    var id = thread_spawn(done);
    let failed = thread_spawn_contained(fail);
    var calls = 0;
    fn choose() -> i64 {
        id = failed;
        calls++;
        1
    }
    print(thread_wait(id, out[choose()]), " ", calls, " ", out[1].len);
    print(thread_wait(failed, out[choose()]), " ", calls, " ", out[1].len > 0);
    print(thread_wait(failed, out[choose()]), " ", calls, " ", out[0].len);
}
