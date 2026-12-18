// A pattern that ends in a single % is not a conversion.
import fmt;
fn main() {
    print(fmt::format("100%"));
}
