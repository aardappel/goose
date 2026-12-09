// Entity scripts as coroutines: each guard of a small map runs a `coro fn`
// written as the straight-line story of what it does -- walk the route, look
// around at each stop, chase the intruder when one shows, give up and go
// back -- and the game loop resumes every script once a tick.
//
// A script never moves its guard. It yields what it wants to do (an Act)
// and is resumed with what the guard senses next tick (a Sense); the world
// applies the acts. The protocol between scripts and the loop is those two
// types, and the loop is an ordinary function over an array of frames.
//
// A frame is a value: the loop keeps a copy of every script beside a copy
// of the world, and replays from that checkpoint with another intruder.
import std;

const W = 16;
const H = 5;

struct Point { x: i64, y: i64 }
struct Guard { name: u8, at: Point, alerts: i64 }

enum Act { Step { dx: i64, dy: i64 }, Idle, Shout }
struct Sense { seen: bool, target: Point }

fn sign(v: i64) -> i64 { if v > 0 { 1 } else if v < 0 { -1 } else { 0 } }

// One step a tick toward (x, y), along x first; false if the intruder came
// into view on the way.
coro fn walk_to(g: Guard&, x: i64, y: i64) -> bool yield Act resume Sense {
    while g.at.x != x || g.at.y != y {
        let dx = sign(x - g.at.x);
        let s = yield Act.Step { dx: dx, dy: if dx == 0 { sign(y - g.at.y) } else { 0 } };
        if s.seen { return false; }
    }
    true
}

// Stands for n ticks; false if the intruder came into view.
coro fn look_around(n: i64) -> bool yield Act resume Sense {
    for i in n {
        let s = yield Act.Idle;
        if s.seen { return false; }
    }
    true
}

// Shouts once, then follows the intruder until it is out of view for
// `patience` ticks in a row.
coro fn chase(g: Guard&, patience: i64) yield Act resume Sense {
    var s = yield Act.Shout;
    var lost = 0;
    while lost < patience {
        if s.seen { lost = 0; } else { lost += 1; }
        let dx = sign(s.target.x - g.at.x);
        s = yield Act.Step { dx: dx, dy: if dx == 0 { sign(s.target.y - g.at.y) } else { 0 } };
    }
}

// The whole behaviour: the route, forever. The calls run the scripts above
// to their ends, each of their yields being one of this script's.
coro fn patrol(g: Guard&, route: const Point[:], rest: i64) yield Act resume Sense {
    loop {
        for p in route {
            if walk_to(g, p.x, p.y) && look_around(rest) { continue; }
            g.alerts += 1;
            chase(g, 3);
        }
    }
}

struct World { guards: Guard[2], intruder: Point, tick: i64 }

fn sense(w: World&, g: Guard&) -> Sense {
    let near = abs(w.intruder.x - g.at.x) <= 2 && abs(w.intruder.y - g.at.y) <= 1;
    Sense { seen: near, target: w.intruder }
}

fn draw(w: World&) {
    print("tick ", w.tick);
    for y in H {
        var row: u8[..W] = [];
        for x in W {
            var ch: u8 = '.';
            if w.intruder.x == x && w.intruder.y == y { ch = '@'; }
            for &g in w.guards {
                if g.at.x == x && g.at.y == y { ch = if ch == '@' { '*' } else { g.name }; }
            }
            row.push(ch);
        }
        print("  ", row);
    }
}

// Runs the world for `ticks` ticks, the intruder walking `path` one step a
// tick and standing still after it.
fn run(w: World&, scripts: patrol[:], path: const Point[:], ticks: i64) {
    for t in ticks {
        if w.tick < path.len {
            w.intruder.x += path[w.tick].x;
            w.intruder.y += path[w.tick].y;
        }
        for &s, i in scripts {
            let act, more = resume(s, sense(w, w.guards[i]));
            match act {
                Step m => {
                    w.guards[i].at.x += m.dx;
                    w.guards[i].at.y += m.dy;
                },
                Idle => {},
                Shout => { print("tick ", w.tick, ": ", [w.guards[i].name][..], " shouts"); },
            }
        }
        w.tick += 1;
    }
}

fn main() {
    var world = World {
        guards: [Guard { name: 'A', at: Point { x: 1, y: 0 }, alerts: 0 },
                 Guard { name: 'B', at: Point { x: 14, y: 4 }, alerts: 0 }],
        intruder: Point { x: 8, y: -4 },
        tick:     0,
    };
    let route_a = [Point { x: 6, y: 0 }, Point { x: 6, y: 4 }, Point { x: 1, y: 4 }, Point { x: 1, y: 0 }];
    let route_b = [Point { x: 9, y: 4 }, Point { x: 14, y: 4 }];
    var scripts = [patrol { world.guards[0], route_a[..], 2 },
                   patrol { world.guards[1], route_b[..], 4 }];
    // The intruder drops in from the north and walks west along the middle.
    let south = [Point { x: 0, y: 1 }; 6];
    var path: Point[>..] = [];
    path.append(south[..]);
    for i in 6 { path.push(Point { x: -1, y: 0 }); }

    run(world, scripts[..], path[..], 6);
    draw(world);
    // A checkpoint: the world, and every script where it stands.
    let saved_world = world;
    let saved_scripts = scripts;
    run(world, scripts[..], path[..], 10);
    draw(world);
    print("alerts: A ", world.guards[0].alerts, ", B ", world.guards[1].alerts);

    // Back to the checkpoint, with an intruder that goes east instead, along
    // the row neither guard looks into.
    world = saved_world;
    scripts = saved_scripts;
    let east = [Point { x: 1, y: 0 }; 6];
    var other: Point[>..] = [];
    other.append(south[..]);
    other.append(east[..]);
    print("replay from tick ", world.tick);
    run(world, scripts[..], other[..], 10);
    draw(world);
    print("alerts: A ", world.guards[0].alerts, ", B ", world.guards[1].alerts);
}
