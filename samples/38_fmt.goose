// Printf-style strings. The pattern is copied, and each % conversion takes
// the next value. format returns a fresh string; format_to appends to a
// builder, so a line can grow around the formatted piece.
//
// Build and run (from this directory):
//   goose 38_fmt.goose

import fmt;

fn main() {
    print(fmt::format("%s %d", "goose", 3));
    print(fmt::format("id=%x  pct=%d%%", 255, 100));
    print(fmt::format("%.2f", 1.25));

    var line: u8[>..] = [];
    line.append("log ");
    fmt::format_to(line, "%s n=%d", "ready", -2);
    print(line);
}
