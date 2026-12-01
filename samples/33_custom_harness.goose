// Run setup, an assertion body, and teardown with a standalone testing context.
import testing;

fn setup(ctx: testing::TestContext&) {
    testing::log(ctx, "starting");
}

fn body(ctx: testing::TestContext&) {
    testing::check_eq(ctx, 2 + 2, 4);
    testing::require_case(ctx, testing::near(0.1 + 0.2, 0.3));
}

fn teardown(ctx: testing::TestContext&) {
    testing::log(ctx, "finished");
}

fn main() {
    var ctx = testing::context("arithmetic", 42);
    let result = testing::run_case(ctx, setup, body, teardown);
    if result.status != testing::TestStatus.Passed { exit(1); }
    print("custom harness passed");
}
