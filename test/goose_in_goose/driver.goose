// Files are loaded iteratively: import cycles do not recurse or reload files.
fn directory(path: const u8[:]) -> const u8[:] {
    var last = 0;
    for c, i in path { if c == '/' || c == '\\' { last = i + 1; } }
    return path[..last];
}
fn normalized(path: const u8[:]) -> u8[>..] {
    var result: u8[>..] = [];
    var components: i64[>..<] = [];
    var i = 0;
    if path.len >= 2 && path[1] == ':' { result.append(path[..2]); i = 2; }
    let absolute = path.len > i && (path[i] == '/' || path[i] == '\\');
    if absolute { result.push('/'); }
    while i < path.len {
        while i < path.len && (path[i] == '/' || path[i] == '\\') { i++; }
        let start = i;
        while i < path.len && path[i] != '/' && path[i] != '\\' { i++; }
        let part = path[start..i];
        if part.len == 0 || part == "." { continue; }
        if part == ".." && components.len > 0 {
            var previous = components[components.len - 1];
            if previous < result.len && result[previous] == '/' { previous++; }
            let parent = result.len - previous == 2 && result[previous] == '.' && result[previous + 1] == '.';
            if !parent { let p = components.pop(); result.resize(p); continue; }
        }
        if part == ".." && components.len == 0 && absolute { continue; }
        let base = result.len;
        if result.len > 0 && result[result.len - 1] != '/' { result.push('/'); }
        components.push(base); result.append(part);
    }
    return result;
}
fn load_file(path: const u8[:]) -> SourceId {
    let clean = normalized(path);
    for s, i in ctx.sources { if s.path == clean { return i as SourceId; } }
    let name = own_text(clean);
    let begin = ctx.text_storage.len;
    if !read_file(name, ctx.text_storage) { write_stderr(str("cannot read ", name, "\n")); exit(1); }
    ctx.sources.push(Source { path: name, text: ctx.text_storage[begin..] });
    let id = (ctx.sources.len - 1) as SourceId;
    lex(id);
    return id;
}
fn import_file(n: NodeId, stdlib_path: const u8[:]) -> SourceId {
    var relative: u8[>..] = [];
    let x = ctx.nodes[n];
    var e = x.first.past;
    while e > 0 {
        if relative.len > 0 { relative.push('/'); }
        relative.append(ctx.tokens[ctx.nodes[ctx.edges[e - 1].value].token].text);
        e = ctx.edges[e - 1].next.past;
    }
    relative.append(".goose");
    // A path that starts with a dot is of the importing file, any other of
    // the program's first.
    var base = 0 as SourceId;
    if x.flags & 1 != 0 { base = ctx.tokens[x.token].file; }
    let local = str(directory(ctx.sources[base].path), relative);
    if file_exists(local) { return load_file(local); }
    if x.flags & 1 == 0 {
        let library = str(stdlib_path, "/", relative);
        if file_exists(library) { return load_file(library); }
    }
    error_at(x.token, str("cannot find import ", relative));
    return base;
}
fn load_program(path: const u8[:], stdlib_path: const u8[:]) {
    load_file(path);
    var file = 0;
    while file < ctx.sources.len {
        let start = ctx.declarations.len;
        parse(file as SourceId);
        let limit = ctx.declarations.len;
        for i in start..limit {
            let n = ctx.declarations[i];
            if ctx.nodes[n].tag == N_IMPORT { let to = import_file(n, stdlib_path); ctx.imports.push(Import { from: file as SourceId, to: to }); }
        }
        file++;
    }
}
