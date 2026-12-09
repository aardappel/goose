// A line server on coroutines (docs/design/coroutines.md 5): one frame per
// connection, in a slot_pool beside the connections', and an event loop that
// resumes the frames whose waits are over. The handler, `serve`, reads as
// blocking code -- read a line, answer it, send the answer -- and suspends
// inside `read_line` and `write_all` wherever the network is not ready. A
// frame here is a 4-byte link to its connection, a tag and a few integers;
// nothing in the loop allocates or calls through a pointer.
//
// The standard library has no sockets yet, so the network is the stand-in
// below: each client is a script whose bytes arrive a few a tick, and takes
// a few bytes of reply a tick. The handler and the loop are written as they
// would be over real nonblocking sockets and a readiness poll.
import std;
import slot_pool;

// ---- The stand-in network --------------------------------------------------

struct Peer {
    script:   const u8[:], // What the client sends, start to end.
    opens:    i64,         // The tick it connects at.
    rate:     i64,         // Bytes of it that arrive each tick.
    window:   i64,         // Bytes of reply it takes each tick.
    hangs_up: bool,        // Whether it closes once its script is sent.
    arrived:  i64,
    read:     i64,
    room:     i64,
    reply:    u8[..256],
}

var peers: Peer[>..] = [];

const AGAIN = -1;

// Appends what has arrived and is unread to buf: the count, or AGAIN.
fn recv(fd: i64, buf: u8[..128]&) -> i64 {
    let p .= peers[fd];
    guard p.arrived > p.read else { return AGAIN; }
    let got = p.script[p.read..p.arrived];
    buf.append(got);
    p.read = p.arrived;
    got.len
}

// Sends as much of out as the client takes now: the count, or AGAIN.
fn send(fd: i64, out: const u8[:]) -> i64 {
    let p .= peers[fd];
    guard p.room > 0 else { return AGAIN; }
    let n = if out.len < p.room { out.len } else { p.room };
    p.reply.append(out[..n]);
    p.room -= n;
    n
}

// ---- The protocol between the handlers and the loop --------------------------

enum Wait { Readable { fd: i64 }, Writable { fd: i64 } }
enum Event { Ready, Hangup, Timeout }

struct Conn { fd: i64, inbuf: u8[..128], outbuf: u8[..128], total: i64 }
var conns:       slot_pool<Conn> = slot_pool<Conn> { .. };
var grand_total: i64             = 0;

// Waits until inbuf holds a whole line; false when the client is gone or
// has been silent too long. The yield lists the answers this wait takes: a
// loop that passed another would abort here, not be read as a hangup.
coro fn read_line(c: Conn&<u32 in conns.items>) -> bool resume Event {
    loop {
        if find(c.inbuf[..], "\n") >= 0 { return true; }
        if recv(c.fd, c.inbuf) != AGAIN { continue; }
        match yield (Wait.Readable { fd: c.fd }) as (Ready, Hangup, Timeout) {
            Ready => {},
            Hangup => { return false; },
            Timeout => { return false; },
        }
    }
}

// Sends all of outbuf, however many pieces the client takes it in.
coro fn write_all(c: Conn&<u32 in conns.items>) -> bool resume Event {
    var done = 0;
    while done < c.outbuf.len {
        let n = send(c.fd, c.outbuf[done..]);
        if n != AGAIN {
            done += n;
            continue;
        }
        let ev = yield (Wait.Writable { fd: c.fd }) as (Ready, Hangup);
        if ev == Event.Hangup { return false; }
    }
    c.outbuf.clear();
    true
}

// The protocol itself is an ordinary function over the buffers: it answers
// the first line of inbuf into outbuf and says whether that ends the session.
fn respond(c: Conn&) -> bool {
    let end = find(c.inbuf[..], "\n");
    let line = c.inbuf[..end];
    var quit = false;
    if starts_with(line, "add ") {
        let n, ok = parse_int(line[4..]);
        if ok {
            c.total += n;
            grand_total += n;
            format(c.outbuf, "= ", c.total, "\n");
        } else {
            c.outbuf.append("? not a number\n");
        }
    } else if line == "bye" {
        format(c.outbuf, "bye, ", c.total, " of ", grand_total, "\n");
        quit = true;
    } else {
        c.outbuf.append("? add N, or bye\n");
    }
    // What follows the line stays for the next request.
    let rest = c.inbuf.len - end - 1;
    for i in rest { c.inbuf[i] = c.inbuf[end + 1 + i]; }
    c.inbuf.resize(rest);
    quit
}

// One connection, from its first byte to its last: the requests served.
coro fn serve(c: Conn&<u32 in conns.items>) -> i64 resume Event {
    var served = 0;
    while read_line(c) {
        let quit = respond(c);
        guard write_all(c) else { break; }
        served += 1;
        if quit { break; }
    }
    served
}

// ---- The loop ----------------------------------------------------------------

// A task: its frame's slot in the pool, and what it waits for since when.
struct Task { live: bool, conn: i64, on: Wait, since: i64 }

var frames: slot_pool<serve> = slot_pool<serve> { .. };
var tasks:  Task[>..]        = [];

const IDLE = 6;

// The answer to a task's wait at tick `now`, where there is one yet.
fn answer(t: Task&, now: i64) -> Event, bool {
    match t.on {
        Readable r => {
            let p .= peers[r.fd];
            if p.arrived > p.read { return Event.Ready, true; }
            if p.hangs_up && p.read == p.script.len { return Event.Hangup, true; }
            if now - t.since >= IDLE { return Event.Timeout, true; }
        },
        Writable w => {
            if peers[w.fd].room > 0 { return Event.Ready, true; }
        },
    }
    return Event.Ready, false;
}

fn main() {
    peers.push(Peer { script: "add 5\nadd 7\nbye\n", opens: 0, rate: 4, window: 64, hangs_up: false,
                      arrived: 0, read: 0, room: 0, reply: [] });
    peers.push(Peer { script: "add 100\nadd x\nadd 1\nbye\n", opens: 1, rate: 9, window: 3,
                      hangs_up: false, arrived: 0, read: 0, room: 0, reply: [] });
    peers.push(Peer { script: "add 3\nadd 4\n", opens: 3, rate: 5, window: 64, hangs_up: true,
                      arrived: 0, read: 0, room: 0, reply: [] });
    peers.push(Peer { script: "add 1\nad", opens: 4, rate: 2, window: 64, hangs_up: false,
                      arrived: 0, read: 0, room: 0, reply: [] });

    var now = 0;
    var open = 0;
    var most = 0;
    var resumes = 0;
    var requests = 0;
    var finished = 0;
    while finished < peers.len {
        // The network moves on.
        for &p in peers {
            guard now >= p.opens else { continue; }
            p.arrived = if p.arrived + p.rate < p.script.len { p.arrived + p.rate } else { p.script.len };
            p.room = p.window;
        }
        // New connections: a Conn and a frame each, in slots the pools reuse.
        for &p, fd in peers {
            guard p.opens == now else { continue; }
            let ci = conns.alloc_index(Conn { fd: fd, inbuf: [], outbuf: [], total: 0 });
            let slot = frames.alloc_index(serve { conns.items[ci] });
            if slot == tasks.len { tasks.push(Task { live: false, conn: 0, on: Wait.Readable { fd: fd }, since: 0 }); }
            // A new frame is resumed once to start it; what that passes is not seen.
            tasks[slot] = Task { live: true, conn: ci, on: Wait.Readable { fd: fd }, since: now - IDLE };
            open += 1;
            if open > most { most = open; }
            print("tick ", now, ": client ", fd, " connects, task ", slot);
        }
        // Every task whose wait is over runs to its next one.
        for &t, slot in tasks {
            guard t.live else { continue; }
            let ev, due = answer(t, now);
            guard due else { continue; }
            let w, more = resume(frames.items[slot], ev);
            resumes += 1;
            if more {
                t.on = w;
                t.since = now;
                continue;
            }
            let served = result(frames.items[slot]);
            let fd = conns.items[t.conn].fd;
            print("tick ", now, ": client ", fd, " done, ", served, " served",
                  if ev == Event.Timeout { ", timed out" } else if ev == Event.Hangup { ", hung up" } else { "" });
            requests += served;
            finished += 1;
            open -= 1;
            t.live = false;
            conns.free(t.conn);
            frames.free(slot);
        }
        now += 1;
    }
    for &p, fd in peers {
        for line in split(p.reply[..], '\n') {
            if line.len > 0 { print("client ", fd, " got: ", line); }
        }
    }
    print(requests, " requests on ", peers.len, " connections in ", now, " ticks and ", resumes,
          " resumes, at most ", most, " at once in ", frames.items.len, " frames");
}
