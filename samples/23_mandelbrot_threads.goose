// The Mandelbrot set, rendered three ways: on one thread, by a pool of
// worker threads fed through queues, and by a `par for` over the rows.
// Goose threads share no memory: a worker is a separate program that
// receives flat values through typed queues and sends flat values back.
// Here the main program queues one job per row, spawns as many workers as
// the machine has hardware threads, and collects the finished rows -- a
// row is a struct holding its index and its pixels as an inline byte array
// -- in whatever order they arrive, then prints them in order. A `par for`
// (spec 11.3) is the other way to use the cores: its iterations run on a
// pool of threads inside the same program, over the program's own memory,
// each writing the row it owns as a chunk of one output array, with
// nothing copied and nothing to spawn; the compiler checks that the
// iterations touch only what they own. The rows pay for a fork because each
// is hundreds of microseconds of arithmetic at this iteration count;
// 22_image_filters.goose has a row loop too small to fork. All three renders
// are timed, for the comparison.
//
// Build and run (from this directory):
//   goose build -o mandelbrot_threads 23_mandelbrot_threads.goose && mandelbrot_threads

import std;
import os;

let W = 78;
let H = 36;
let MAXITER = 20000;

struct Job { y: i32 }                    // -1: no more work, exit
struct Row { y: i32, cells: u8[] }        // a flat value: it crosses the queue as one copy

// Iterations until |z| > 2, or MAXITER.
fn iterate(cx: f64, cy: f64) -> i64 {
    var x = 0.0;
    var y = 0.0;
    var i = 0;
    while i < MAXITER && x * x + y * y <= 4.0 {
        let nx = x * x - y * y + cx;
        y = 2.0 * x * y + cy;
        x = nx;
        i++;
    }
    return i;
}

let RAMP = " .:-=+*#%@";

fn cell(x: i64, y: i64) -> u8 {
    let cx = -2.2 + 3.0 * x as f64 / W;
    let cy = -1.2 + 2.4 * y as f64 / H;
    let n = iterate(cx, cy);
    return if n == MAXITER { '@' } else { RAMP[(n * 3) % (RAMP.len - 1)] };
}

fn render_row(y: i64) -> u8[>..] {
    var cells: u8[>..] = [];
    for x in W { cells.push(cell(x, y)); }
    return cells;
}

// A worker: take a job, render it, send the row back; stop on y == -1.
thread_fn worker() {
    loop {
        let job = qget<Job>();
        guard job.y >= 0 else { break; }
        qput(Row { y: job.y, cells: render_row(job.y) });   // one flat value, copied once into the queue
    }
}

// The rows on the program's thread pool: iteration y owns row y of `out`,
// its chunk, and reads nothing the other iterations write.
fn render_par(out: u8[:]) {
    assert(out.len == W * H);
    par for y in H {
        let row = out.chunk(y, H);
        for &c, x in row { c = cell(x, y); }
    }
}

fn main() {
    // Single-threaded first.
    let t0 = clock();
    var serial: u8[>..] = [];
    for y in H { serial.append(render_row(y)); }   // rows back to back, W bytes each
    let t1 = clock();

    // Then the pool. Jobs are queued before the workers start, one quit
    // job per worker after them, so every worker exits when the rows run out.
    let n = max(1, hardware_threads());
    for y in H { qput(Job { y: y as i32 }); }
    for i in n { qput(Job { y: -1 }); }
    var ids: i64[>..] = [];
    for i in n { ids.push(thread_spawn(worker)); }
    // Finished rows land in one byte buffer as they arrive; `order` maps a
    // row index to where its bytes went.
    var rows:  u8[>..]  = [];
    var order: i64[>..] = [];
    order.resize(H, -1);
    for done in H {
        let row = qget<Row>();
        order[row.y] = rows.len;
        rows.append(row.cells);
    }
    for id in ids { thread_wait(id); }
    let t2 = clock();

    // Then the par for, into one array the rows are written to in place.
    var par: u8[>..] = [];
    par.resize(W * H, 0);
    render_par(par);
    let t3 = clock();

    // Rows arrived in whatever order the workers finished; print them in order.
    var same = true;
    for y in H {
        let k = order[y];
        let line = rows[k..k + W];
        print(line);
        if line != serial[y * W..(y + 1) * W] { same = false; }
    }
    print("rows match the serial render: ", same);
    print("par for rows match the serial render: ", par == serial);
    var note: u8[>..] = [];
    format(note, "serial ");
    format_flt(note, (t1 - t0) * 1000.0, 1);
    format(note, " ms, ", n, " threads through queues ");
    format_flt(note, (t2 - t1) * 1000.0, 1);
    format(note, " ms, par for ");
    format_flt(note, (t3 - t2) * 1000.0, 1);
    format(note, " ms\n");
    write_stderr(note);
}
