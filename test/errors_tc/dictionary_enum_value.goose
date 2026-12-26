// error: default<Option<u64&>>() does not exist: the default of Option<u64&> is its first variant, Some, whose field v has no declared default and u64& is a non-optional reference; None has a default, which would be used if it were declared first
// A dictionary fills its unused slots with default<V>(), which for an enum is
// its first variant (§4.2): the error names it, and the variant that would do
// (#633).
import dictionary;
enum Option<T> { Some { v: T }, None }
fn main() {
    var d = dictionary<const u8[:], Option<u64&>> {};
    d.insert("file path", Option<u64&>.None);
    print(d.count);
}
