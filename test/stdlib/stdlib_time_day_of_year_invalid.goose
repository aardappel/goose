// day_of_year refuses invalid civil dates.
import time;
fn main() {
    print(time::day_of_year(1900, 2, 29));
}
