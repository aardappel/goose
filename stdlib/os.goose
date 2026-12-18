// The Goose standard library: `os` (docs/stdlib.md): a thin layer over the
// C in src/runtime/runtime_os.h (spec §7.10) -- enough to write tools and
// benchmarks. Text goes into builders the caller passes (§2.2 of the
// design); two-outcome calls return a trailing bool.

import std;

// Return unused complete pages of this thread program's data stacks to the
// OS. Live values, limited-array capacity and virtual reservations remain;
// future growth still works. Call after a large workload, not for every
// temporary. False means an OS request failed.
extern fn trim_memory() -> bool = "gs_trim_memory";

// Files. Paths are UTF-8 everywhere, Windows included.
extern fn read_file(path: const u8[:], out: u8[>..]&) -> bool = "gs_os_read_file";    // appends the whole file
// Appends up to max bytes starting at a byte offset. Returns -1 on error.
extern fn read_file(path: const u8[:], offset: i64, max: i64, out: u8[>..]&) -> i64 = "gs_os_read_file_range";
extern fn write_file(path: const u8[:], data: const u8[:]) -> bool = "gs_os_write_file";
// All or nothing: a new file beside `path`, flushed to disk and renamed over it.
extern fn write_file_atomic(path: const u8[:], data: const u8[:]) -> bool = "gs_os_write_file_atomic";
extern fn append_file(path: const u8[:], data: const u8[:]) -> bool = "gs_os_append_file";
extern fn file_exists(path: const u8[:]) -> bool = "gs_os_file_exists";    // a file, not a directory
extern fn delete_file(path: const u8[:]) -> bool = "gs_os_remove_file";
// Replaces `to`, if there is one, in a single step.
extern fn rename_file(from: const u8[:], to: const u8[:]) -> bool = "gs_os_rename_file";

// Directories.
extern fn make_dir(path: const u8[:]) -> bool = "gs_os_make_dir";         // true if one is there afterwards
extern fn is_dir(path: const u8[:]) -> bool = "gs_os_is_dir";
extern fn delete_dir(path: const u8[:]) -> bool = "gs_os_remove_dir";     // an empty one
// Appends each entry's name and a '\n', sorted bytewise, "." and ".." left out.
extern fn list_dir(path: const u8[:], out: u8[>..]&) -> bool = "gs_os_list_dir";

// Standard streams.
extern fn read_line(out: u8[>..]&) -> bool = "gs_os_read_line";  // one line of stdin, no newline; false at end
extern fn read_stdin(out: u8[>..]&) = "gs_os_read_stdin";        // everything until end of input
extern fn read_stdin(out: u8[>..]&, max: i64) -> bool = "gs_os_read_stdin_max";  // up to max bytes; false at end
extern fn write_stdout(s: const u8[:]) = "gs_os_write_stdout";
extern fn write_stderr(s: const u8[:]) = "gs_os_write_stderr";
extern fn flush_stdout() = "gs_os_flush_stdout";

// Arguments and environment.
extern fn arg_count() -> i64 = "gs_os_arg_count";
extern fn arg(i: i64, out: u8[>..]&) = "gs_os_arg";            // appends argument i (0 = the program)
extern fn env(name: const u8[:], out: u8[>..]&) -> bool = "gs_os_getenv";

// Application resources: the entry source's directory in JIT, the executable's
// directory in AOT (Contents/Resources/ in a macOS .app). Absolute UTF-8 with
// a trailing separator, ready to concatenate. Ordinary file paths still use cwd.
// The builder form appends nothing on failure; the string form aborts on failure.
extern fn resource_dir(out: u8[>..]&) -> bool = "gs_os_resource_dir";
fn resource_dir() -> u8[>..] {
    var out: u8[>..] = [];
    if !resource_dir(out) { abort("cannot locate the application resource directory"); }
    return out;
}

// Paths as the platform writes them: the separator of a path's parts ('\\'
// on Windows, which takes '/' too, else '/') and of the entries of a list
// such as PATH's (';' on Windows, where ':' belongs to drive letters, else
// ':'), as Go's os.PathSeparator and os.PathListSeparator.
extern fn path_sep() -> u8 = "gs_os_path_sep";
extern fn list_sep() -> u8 = "gs_os_list_sep";

// The entries of a list such as PATH's, split at list_sep(): none for an
// empty list, an empty entry where two separators meet (Go's
// filepath.SplitList, less its quoting on Windows).
fn split_list(list: u8[:]) -> const u8[:][>..] {
    if list.len == 0 {
        var none: const u8[:][>..] = [];
        return none;
    }
    return split(list, list_sep());
}

// The directory for temporary files, with no trailing separator unless it
// is a root: $TMPDIR, else /tmp; on Windows GetTempPathW's (TMP, TEMP, ...).
// The builder form appends nothing on failure; the string form aborts.
extern fn temp_dir(out: u8[>..]&) -> bool = "gs_os_temp_dir";
fn temp_dir() -> u8[>..] {
    var out: u8[>..] = [];
    if !temp_dir(out) { abort("cannot locate the temporary directory"); }
    return out;
}

// The user's home directory: $HOME, %USERPROFILE% on Windows; false, with
// nothing appended, where it is not set.
extern fn home_dir(out: u8[>..]&) -> bool = "gs_os_home_dir";

// The bytes behind args(): grow-only, so the slices handed out stay valid
// however many times it is called.
var argv_text: u8[>..] = [];

fn args() -> u8[:][>..] {
    var out: u8[:][>..] = [];
    for i in arg_count() {
        let start = argv_text.len;
        arg(i, argv_text);
        out.push(argv_text[start..]);
    }
    return out;
}

// Time.
extern fn time_ns() -> i64 = "gs_os_time_ns";    // wall clock, nanoseconds since the epoch
extern fn clock_ns() -> i64 = "gs_os_clock_ns";  // monotonic, high resolution
extern fn sleep_ms(ms: i64) = "gs_os_sleep_ms";

// A nanosecond count past 2^53 rounds to the nearest f64. A sleep is whole
// milliseconds, truncated: `as!`, since that drops the fraction on purpose.
fn time() -> f64 { time_ns() / 1000000000.0 }
fn clock() -> f64 { clock_ns() / 1000000000.0 }
fn sleep(seconds: f64) { sleep_ms((seconds * 1000.0) as! i64) }

// Entropy, for seeding an rng.
extern fn random_seed() -> u64 = "gs_os_random_u64";

// Fills out with cryptographically secure random bytes from the OS, for
// keys and nonces: getentropy(3), or ProcessPrng on Windows. False if the OS
// gives none, and then out is not to be used.
extern fn random_bytes(out: u8[:]) -> bool = "gs_os_random_bytes";
