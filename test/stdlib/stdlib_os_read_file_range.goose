// runtime-debug: bounded file reads, including binary data and short reads.
import os;

fn main() {
    let path = "gs_os_range_test_é.bin";
    assert(write_file(path, "A\0BCDE"));
    var out: u8[>..] = [];
    out.append("prefix");
    print(read_file(path, 1, 3, out), " ", out == "prefix\0BC");
    print(read_file(path, 4, 10, out), " ", out == "prefix\0BCDE");
    print(read_file(path, 6, 10, out), " ", read_file(path, 30, 10, out));
    print(read_file(path, 0, 0, out), " ", read_file(path, -1, 2, out), " ", read_file(path, 0, -1, out));
    assert(delete_file(path));
    print(read_file(path, 0, 2, out), " ", out == "prefix\0BCDE");

    var data: u8[>..] = [];
    data.resize(65539, 'x');
    data.append("end");
    assert(write_file(path, data));
    out.clear();
    print(read_file(path, 2, 65538, out), " ", out == data[2..65540]);
    out.clear();
    print(read_file(path, 65537, 9223372036854775807, out), " ", out == "xxend");
    assert(delete_file(path));

    // A nonaligned prefix, a regular file spanning several direct-read
    // chunks, and a bounded read across a chunk boundary.
    data.clear();
    data.resize(2 * 1024 * 1024 + 37, 0);
    for i in data.len { data[i] = (i % 251) as u8; }
    assert(write_file(path, data));
    out.clear();
    out.append("prefix");
    // Reuse the builder after returning its unused pages to the OS.
    assert(trim_memory());
    print(read_file(path, out), " ", out[0..6] == "prefix", " ", out[6..] == data);
    out.clear();
    out.append("P");
    assert(trim_memory());
    let start = 1048573;
    let count = 1048583;
    print(read_file(path, start, count, out), " ", out[0] == 'P', " ", out[1..] == data[start..start + count]);
    out.clear();
    out.append("kept");
    print(read_file(path, data.len - 65537, 100000, out), " ", out[0..4] == "kept",
          " ", out[4..] == data[data.len - 65537..]);
    assert(delete_file(path));

    out.clear();
    out.append("kept");
    assert(write_file(path, ""));
    print(read_file(path, out), " ", read_file(path, 0, 100000, out), " ", out == "kept");
    assert(delete_file(path));
    let dir = "gs_os_range_test_dir";
    assert(make_dir(dir));
    print(read_file(dir, out), " ", read_file(dir, 0, 100000, out), " ", out == "kept");
    assert(delete_dir(dir));
}
