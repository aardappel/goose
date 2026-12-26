// particles.goose's update in ISPC: the array of structs as it is in memory,
// each particle loaded, stepped and stored back, a foreach per time step.
struct vec { float x, y, z; };
struct Particle { vec pos; vec vel; };

static const uniform float DT = 0.0009765625f;
static const uniform float GRAVITY = 9.8125f;
static const uniform float BOX = 10.0f;
static const uniform float DAMP = 0.75f;

export void simulate_ispc(uniform Particle ps[], uniform int n, uniform int steps) {
    for (uniform int s = 0; s < steps; s++) {
        foreach (i = 0 ... n) {
            Particle p = ps[i];
            p.vel.y -= GRAVITY * DT;
            p.pos.x = p.pos.x + p.vel.x * DT;
            p.pos.y = p.pos.y + p.vel.y * DT;
            p.pos.z = p.pos.z + p.vel.z * DT;
            if (p.pos.x < -BOX) {
                p.pos.x = -2.0f * BOX - p.pos.x;
                p.vel.x = -p.vel.x * DAMP;
            } else if (p.pos.x > BOX) {
                p.pos.x = 2.0f * BOX - p.pos.x;
                p.vel.x = -p.vel.x * DAMP;
            }
            if (p.pos.y < -BOX) {
                p.pos.y = -2.0f * BOX - p.pos.y;
                p.vel.y = -p.vel.y * DAMP;
            }
            if (p.pos.z < -BOX) {
                p.pos.z = -2.0f * BOX - p.pos.z;
                p.vel.z = -p.vel.z * DAMP;
            } else if (p.pos.z > BOX) {
                p.pos.z = 2.0f * BOX - p.pos.z;
                p.vel.z = -p.vel.z * DAMP;
            }
            ps[i] = p;
        }
    }
}
