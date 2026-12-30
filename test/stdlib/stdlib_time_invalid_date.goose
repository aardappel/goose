// The civil calendar helpers refuse invalid dates.
import time;
fn main() {
    print(time::days_from_civil(1900, 2, 29));
}
