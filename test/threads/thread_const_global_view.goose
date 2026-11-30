// xfail: typecheck thread programs may access only flat globals
// A `const` global with a compile-time initializer is static data (§1.2):
// A is emitted as `static const`. V's only reference leads to A, so V's
// references all lead to static data, and a worker may read it as its own
// copy (§11.2), as it reads a view of a string literal
// (thread_static_views.goose). The checker roots V at the global A instead
// of at static data, and rejects the worker.
const A = [1, 2];
const V: const i64[:] = A;

thread_fn worker() { print(V[1]); }

fn main() {
    thread_wait(thread_spawn(worker));
    print(V[0]);
}
