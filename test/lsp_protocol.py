"""The language server, `goose lsp` (docs/design/language_server.md), driven
over its own protocol: a client of this runner's starts it on a pipe,
initializes with test/lsp/basics.goose as its entry file, opens it, waits
for its diagnostics, and asks what its `// lsp:` lines say to ask, comparing
the answers. Then it edits the document into an error and back, checking the
diagnostics follow, with the edits arriving in a burst so that one analysis
is cancelled by the next, and asks a hover right behind a change, which must
answer from the changed text. It opens the other fixtures of test/lsp/, and
errors_tc/recovery/inside_braces.goose and exemplar_unchecked.goose, waiting
for their diagnostics and asking their queries; opens and closes
roots_lib.goose and the roots_app fixtures importing it as roots come and
go; and closes the entry file while helper.goose, which only it reached,
stays open. It formats documents that are open and not saved: the edits
must turn the text into what `goose format` writes, change only the lines
that change, and be none for a formatted document; a document that does
not parse, or one not open, gets null. A second client, with two_a.goose and two_b.goose as its entry
files, renames a function both import and finds its references and callers
in both programs. Then a client per offer of position encodings opens
encodings.goose and checks its columns are UTF-8 bytes where it offered
those, else UTF-16 units. Each server is seen out. The row of
docs/testing.md on this file has the details."""
import json
import os
import re
import shutil
import subprocess
import tempfile
import time
import urllib.parse
from pathlib import Path

import toolchain as tc

HERE = Path(__file__).resolve().parent
# The features whose workspace/<feature>/refresh the client takes.
REFRESHED = ("codeLens", "semanticTokens", "inlayHint")


def uri_of(path):
    """A path's URI as the server spells one (UriOfPath in src/lsp_rpc.h):
    the drive letter in lower case, and everything but unreserved characters
    escaped, so a `#` or a space in the path matches its replies."""
    p = Path(path).resolve().as_posix()
    if re.match(r"^[A-Za-z]:/", p):
        p = p[0].lower() + p[1:]
    return "file:///" + urllib.parse.quote(p.lstrip("/"), safe="/")


class Client:
    def __init__(self, exe, cwd, args=()):
        self.p = subprocess.Popen([exe, "lsp", *args], cwd=cwd, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.seq = 0
        self.pending = []    # Notifications read while waiting for a reply.
        self.requests = []   # The methods of the server's requests, each answered with null.
        self.published = {}  # The diagnostics last published for each URI (lower case), as an editor has them.

    def send(self, method, params=None, request=True):
        msg = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        if request:
            self.seq += 1
            msg["id"] = self.seq
        self.write(msg)
        return self.seq if request else None

    def write(self, msg):
        body = json.dumps(msg).encode()
        try:
            self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
            self.p.stdin.flush()
        except OSError:
            raise RuntimeError(f"the server is gone (exit {self.p.wait()}):\n"
                               f"{tc.decode(self.p.stderr.read())}")

    def read(self):
        """The next message from the server other than a request of its."""
        while True:
            m = self.read_one()
            if "method" in m and "id" in m:
                self.requests.append(m["method"])
                self.write({"jsonrpc": "2.0", "id": m["id"], "result": None})
                continue
            if m.get("method") == "textDocument/publishDiagnostics":
                self.published[m["params"]["uri"].lower()] = m["params"]["diagnostics"]
            return m

    def read_one(self):
        headers = {}
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError(f"the server closed its output (exit {self.p.wait()}):\n"
                                   f"{tc.decode(self.p.stderr.read())}")
            line = line.strip()
            if not line:
                break
            name, value = line.decode().split(":", 1)
            headers[name.strip()] = value.strip()
        return json.loads(self.p.stdout.read(int(headers["Content-Length"])))

    def reply(self, rid, timeout=30, raw=False):
        """The reply to request rid; the notifications before it wait in
        `pending`. Raw: the whole message, an error reply included."""
        deadline = time.time() + timeout
        while time.time() < deadline:
            m = self.read()
            if m.get("id") == rid:
                if raw:
                    return m
                if "error" in m:
                    raise RuntimeError(f"request {rid} failed: {m['error']}")
                return m.get("result")
            self.pending.append(m)
        raise RuntimeError(f"no reply to request {rid} in {timeout}s")

    def request(self, method, params, raw=False):
        return self.reply(self.send(method, params), raw=raw)

    def notification(self, method, timeout=30):
        """The next notification of that method, pending or arriving."""
        for i, m in enumerate(self.pending):
            if m.get("method") == method:
                return self.pending.pop(i)["params"]
        deadline = time.time() + timeout
        while time.time() < deadline:
            m = self.read()
            if m.get("method") == method:
                return m["params"]
            self.pending.append(m)
        raise RuntimeError(f"no {method} in {timeout}s")

    def diagnostics_for(self, uri, accept=lambda diags: True, timeout=30):
        """The next diagnostics published for uri that `accept` takes:
        the ones of the text as it stands, after those of the versions a
        burst of changes went through."""
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            params = self.notification("textDocument/publishDiagnostics", timeout)
            if params["uri"].lower() != uri.lower():
                continue
            last = params["diagnostics"]
            if accept(last):
                return last
        raise RuntimeError(f"no accepted diagnostics for {uri} in {timeout}s; the last were\n"
                           f"{json.dumps(last, indent=1)[:2000]}")


def check_builtin_docs_sync(repo):
    """Checks src/builtins.h builtindocs against docs/reference.md and docs/goose_spec.md §12."""
    builtins_text = (repo / "src" / "builtins.h").read_text(encoding="utf-8")
    ref_text = (repo / "docs" / "reference.md").read_text(encoding="utf-8")
    spec_text = (repo / "docs" / "goose_spec.md").read_text(encoding="utf-8")

    m_macro = re.search(r"#define BUILTINS\s*\\\n(.*?)\n\nenum BuiltinKind", builtins_text, re.S)
    if not m_macro:
        raise RuntimeError("cannot find BUILTINS macro in src/builtins.h")
    defs = {}
    for line in m_macro.group(1).splitlines():
        m = re.match(r'\s*F\(\s*(\w+)\s*,\s*"([^"]+)"\s*,[^,]+,[^,]+,[^,]+,[^,]+,[^,]+,[^,]+,\s*([^)\\]+)', line)
        if m:
            kind, name, flags = m.groups()
            defs[kind] = (name, flags.strip())

    m_docs = re.search(r"builtindocs\[\]\s*=\s*\{\n(.*?)\n\};", builtins_text, re.S)
    if not m_docs:
        raise RuntimeError("cannot find builtindocs[] in src/builtins.h")

    def parse_cpp_str(raw):
        return raw.replace('\\"', '"').replace("\\n", "\n")

    def parse_sig(sig, member_recv=None):
        sig = sig.strip().replace("…", "...")
        rets = ""
        if " -> " in sig:
            sig, rets = sig.split(" -> ", 1)
            rets = rets.strip()
        if "(" not in sig:
            # Property access like .len -> i64
            name = sig.lstrip(".")
            return name, None, rets
        head, rest = sig.split("(", 1)
        params_raw = rest.rsplit(")", 1)[0].strip()
        tyargs = ""
        if "<" in head:
            head, tyargs = head.split("<", 1)
            tyargs = "<" + tyargs
        if "." in head:
            recv, name = head.split(".", 1)
            recv = recv.strip() or member_recv
        else:
            recv, name = None, head.strip()
        raw_parts = [p.strip() for p in params_raw.split(",")] if params_raw else []
        # Expand optional `x?` and normalize prose variadics (`a, b, ...` -> `values...`, `x, ...` -> `x...`).
        variants = [[]]
        i = 0
        while i < len(raw_parts):
            p = raw_parts[i]
            if i + 2 == len(raw_parts) - 1 and raw_parts[i] == "a" and raw_parts[i + 1] == "b" and raw_parts[i + 2] == "...":
                for v in variants:
                    v.append("values...")
                break
            if i + 1 == len(raw_parts) - 1 and raw_parts[i + 1] == "...":
                for v in variants:
                    v.append(p + "...")
                break
            if p.endswith("?"):
                base = p[:-1]
                variants = variants + [v + [base] for v in variants]
            else:
                for v in variants:
                    v.append(p)
            i += 1
        forms = []
        for plist in variants:
            norm = []
            if recv is not None:
                norm.append((recv, ""))
            for p in plist:
                variadic = p.endswith("...")
                left, _, ptype = p.partition(":")
                pname = left.removesuffix("...").strip()
                norm.append((pname + ("..." if variadic else ""), ptype.removesuffix("...").strip()))
            forms.append((tyargs, tuple(norm), rets))
        return name, forms, ""

    cpp_docs = {}
    cpp_text_docs = {}
    for line in m_docs.group(1).splitlines():
        m = re.match(r'\s*\{\s*(\w+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\},', line)
        if not m:
            continue
        kind, forms_raw, doc_raw = m.groups()
        name, flags = defs[kind]
        forms_str = parse_cpp_str(forms_raw)
        cpp_text_docs[name] = parse_cpp_str(doc_raw)
        if "BF_PROPERTY" in flags:
            cpp_docs[name] = ("property", [])
        else:
            parsed = []
            for f in forms_str.split("\n"):
                fn, fforms, _ = parse_sig(f)
                if fn != name:
                    raise RuntimeError(f"builtindocs name mismatch for {kind}: {fn} != {name}")
                parsed.extend(fforms)
            cpp_docs[name] = ("fn", parsed)

    if set(cpp_docs) != {n for n, _ in defs.values()}:
        raise RuntimeError(f"builtindocs set mismatch: {set(cpp_docs) ^ {n for n, _ in defs.values()}}")
    if "shrink" not in cpp_text_docs["resize"].lower():
        raise RuntimeError(f"resize doc must reflect shrink-only 2-arg form: {cpp_text_docs['resize']}")

    def section_block(text, start_pat, end_pat):
        m = re.search(start_pat + r"(.*?)" + end_pat, text, re.S)
        if not m:
            raise RuntimeError(f"cannot find section: {start_pat}")
        return m.group(1)

    def table_entries(block, member_recv=None, share_row_ret=False):
        entries = {}
        in_table = False
        for line in block.splitlines():
            if line.startswith("|---"):
                in_table = True
                continue
            if in_table:
                if not line.startswith("|"):
                    in_table = False
                    continue
                col0 = line.split("|")[1]
                codes = re.findall(r"`([^`]+)`", col0)
                row_ret = ""
                if share_row_ret and " or " in col0 and " -> " in col0:
                    row_ret = col0.rsplit(" -> ", 1)[1].rstrip("` ").strip()
                for code in codes:
                    if code.endswith("(...)"):
                        continue
                    if row_ret and " -> " not in code:
                        code = f"{code} -> {row_ret}"
                    name, forms, prop_ret = parse_sig(code, member_recv=member_recv)
                    if forms is None:
                        entries[name] = ("property", prop_ret)
                    else:
                        entries.setdefault(name, ("fn", []))[1].extend(forms)
        return entries

    ref_members = table_entries(section_block(ref_text, r"### Members\n", r"\n### "), member_recv="a")
    pools = section_block(ref_text, r"## 14\. Reusable pools\n", r"\n## ")
    # The linear operations tabled there are the library's, written in Goose, and no builtins.
    pools = re.sub(r"\n### Linear handles\n.*?(?=\n### |\Z)", "\n", pools, flags=re.S)
    ref_pools = table_entries(pools, member_recv="a")
    ref_threads = table_entries(section_block(ref_text, r"## 22\. Threads\n", r"\n---"))
    ref_serial = table_entries(section_block(ref_text, r"## 23\. Serialization\n", r"\n---"))
    sec25 = section_block(ref_text, r"## 25\. Builtins\n", r"\n---")
    ref_sec25 = table_entries(sec25)

    spec_sec12 = section_block(spec_text, r"## 12\. Builtins, the standard library, and what v1 leaves out\n", r"\nFor serialization,")
    spec_fns = table_entries(section_block(spec_sec12, r"The language's own functions:\n", r"\nAnd the array members"), share_row_ret=True)
    spec_members = table_entries(section_block(spec_sec12, r"And the array members.*?:\n", r"\Z"), member_recv="a")
    spec_all = {**spec_fns, **spec_members}

    canonical = {}
    for tbl in (ref_members, ref_pools, ref_threads, ref_serial):
        canonical.update(tbl)
    for name in ("print", "str", "format", "assert", "abort", "exit", "copy", "default",
                 "take", "replace", "resume", "result", "embed_file", "embed_shader", "src_file",
                 "src_line"):
        if name not in ref_sec25:
            raise RuntimeError(f"reference.md §25 missing {name}")
        canonical[name] = ref_sec25[name]

    for name in cpp_docs:
        if not re.search(rf"\b{re.escape(name)}\b", sec25):
            raise RuntimeError(f"reference.md §25 fails to mention builtin {name}")
    if set(canonical) != set(cpp_docs):
        raise RuntimeError(f"reference.md tables vs builtins.h mismatch: {set(canonical) ^ set(cpp_docs)}")
    if set(spec_all) != set(cpp_docs):
        raise RuntimeError(f"goose_spec.md §12 vs builtins.h mismatch: {set(spec_all) ^ set(cpp_docs)}")

    # Parameters whose runtime acceptance is polymorphic / CheckByteOut and must stay untyped.
    must_be_untyped = {
        ("print", 0), ("str", 0), ("format", 0), ("format", 1), ("assert", 0),
        ("thread_spawn", 0), ("thread_spawn", 1), ("thread_spawn_contained", 0), ("thread_spawn_contained", 1),
        ("thread_wait", 1), ("to_bytes", 0), ("to_bytes", 1), ("bytes_of", 0), ("append", 1),
    } | {(n, 0) for n, fl in defs.values() if "BF_MEMBER" in fl and "BF_PROPERTY" not in fl and n != "move_from"}

    def normalize_doc_forms(name, forms, strip_types=True, spec_fallback=None):
        out = []
        for tyargs, params, rets in forms:
            if name == "move_from" and tuple(p for p, _ in params) == ("a", "src"):
                params = (("dst", params[0][1]), params[1])
            if name == "from_bytes":
                tyargs = tyargs.replace("T[>..]", "A")
                rets = rets.replace("T[>..]", "A")
            if spec_fallback and name in spec_fallback:
                rets = spec_fallback[name]
            if strip_types:
                params = tuple((p, "") for p, _ in params)
            out.append((tyargs, params, rets))
        return sorted(out)

    spec_ret_only = {n: spec_all[n][1][0][2] for n in ("embed_file", "src_file", "src_line")}
    for name, (kind, c_forms) in cpp_docs.items():
        r_kind, r_forms = canonical[name]
        s_kind, s_forms = spec_all[name]
        if kind == "property":
            if r_kind != "property" or r_forms != "i64" or s_kind != "property" or s_forms != "i64":
                raise RuntimeError(f"property mismatch for {name}: ref={r_kind}:{r_forms}, spec={s_kind}:{s_forms}")
            continue
        for _ty, params, _ret in c_forms:
            for idx, (_pn, pt) in enumerate(params):
                if (name, idx) in must_be_untyped and pt:
                    raise RuntimeError(f"{name} param {idx} must be untyped in builtindocs, got {pt!r}")
        norm_c_untyped = normalize_doc_forms(name, c_forms, strip_types=True)
        norm_s_untyped = normalize_doc_forms(name, s_forms, strip_types=True)
        if norm_s_untyped != norm_c_untyped:
            raise RuntimeError(f"builtin spec drift for {name}:\n  builtins.h:   {norm_c_untyped}\n  goose_spec:   {norm_s_untyped}")
        if name != "embed_shader":
            norm_r_untyped = normalize_doc_forms(name, r_forms, strip_types=True, spec_fallback=spec_ret_only)
            if norm_r_untyped != norm_c_untyped:
                raise RuntimeError(f"builtin reference drift for {name}:\n  builtins.h:   {norm_c_untyped}\n  reference.md: {norm_r_untyped}")
        # Whenever reference.md or spec states a parameter type (e.g. abort(msg: u8[:]), exit(code: i64), from_bytes(b: u8[:])), verify exact match.
        for doc_src, d_forms in (("reference.md", r_forms), ("goose_spec.md", s_forms)):
            for d_ty, d_params, _ in d_forms:
                for c_ty, c_params, _ in c_forms:
                    if len(d_params) == len(c_params):
                        for idx, ((dp, dt), (cp, ct)) in enumerate(zip(d_params, c_params)):
                            if dt and dt != ct:
                                raise RuntimeError(f"{name} param {idx} ({cp}) type drift vs {doc_src}: {ct!r} != {dt!r}")

def check_lsp_protocol(exe, base):
    """Raises RuntimeError on a failure."""
    check_builtin_docs_sync(HERE.parent)
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    code, out, err = tc.run_capture([exe, "lsp", "--probe"])
    if code != 0 or not out.startswith("goose lsp 3."):
        raise RuntimeError(f"goose lsp --probe (exit {code}):\n{out}{err}")
    fixtures = HERE / "lsp"
    main = fixtures / "basics.goose"
    helper = fixtures / "helper.goose"
    text = main.read_text(encoding="utf-8")
    main_uri, helper_uri = uri_of(main), uri_of(helper)

    def position(spec):
        line, col = (int(x) for x in spec.split(":"))
        return {"line": line - 1, "character": col - 1}

    def fail(what, got):
        raise RuntimeError(f"lsp {what}:\n{json.dumps(got, indent=1)[:3000]}")

    client = Client(exe, fixtures)
    # The client has the commands of the VS Code extension's that code
    # lenses name.
    client.request("initialize", {"processId": None, "rootUri": uri_of(fixtures),
                                  "capabilities": {"workspace": {f: {"refreshSupport": True} for f in REFRESHED}},
                                  "initializationOptions": {"entryFiles": [str(main)],
                                                            "commands": ["goose.run", "goose.showInstantiations"]}})
    client.send("initialized", {}, request=False)

    def open_fixture(path, text):
        """Opens a fixture and returns the diagnostics published for it."""
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri_of(path), "languageId": "goose", "version": 1, "text": text}}, request=False)
        return client.diagnostics_for(uri_of(path))

    def queries(path, text, diags):
        """Asks what the fixture's `// lsp:` lines say to ask, and checks the
        answers; its `error` lines are the lines its diagnostics must be at,
        all of them."""
        uri = uri_of(path)
        doc = {"textDocument": {"uri": uri}}
        errors = []
        lines = text.splitlines()

        def text_at(rng):
            """The fixture's text in a range on one line."""
            s, e = rng["start"], rng["end"]
            if s["line"] != e["line"]:
                return None
            return lines[s["line"]][s["character"]:e["character"]]

        def whole_range():
            return {"start": {"line": 0, "character": 0}, "end": {"line": len(lines), "character": 0}}

        for line in text.splitlines():
            m = re.match(r"// lsp: (\w+) (.*)$", line)
            if not m or line.startswith("// lsp: fixture"):
                continue
            kind, rest = m.groups()
            if kind == "error":
                errors.append(int(rest))
            elif kind == "hover":
                pos, want = rest.split(" ", 1)
                got = client.request("textDocument/hover", {**doc, "position": position(pos)})
                if not got or json.loads(want) not in got["contents"]["value"]:
                    fail(f"hover {pos} lacks {want}", got)
            elif kind == "hoverrange":
                # `hoverrange L:C L2:C2-L3:C3`: the range the hover answers for.
                pos, span = rest.split()
                a_, b_ = span.split("-")
                got = client.request("textDocument/hover", {**doc, "position": position(pos)})
                if not got or got.get("range") != {"start": position(a_), "end": position(b_)}:
                    fail(f"hover {pos} is not for {span}", got)
            elif kind == "nohover":
                # `nohover L:C`: nothing to say there (an index, an operator).
                got = client.request("textDocument/hover", {**doc, "position": position(rest.strip())})
                if got:
                    fail(f"hover {rest.strip()} is not none", got)
            elif kind == "definition":
                # `-> none`: a name that resolves to no declaration.
                pos, _, target = rest.split(" ", 2)
                got = client.request("textDocument/definition", {**doc, "position": position(pos)})
                if target == "none":
                    if got:
                        fail(f"definition {pos} is not none", got)
                    continue
                if not got:
                    fail(f"definition {pos}", got)
                if target.endswith(".goose"):
                    if not got["uri"].lower().endswith(target):
                        fail(f"definition {pos} is not in {target}", got)
                else:
                    want = position(target)
                    if got["uri"].lower() != uri.lower() or got["range"]["start"] != want:
                        fail(f"definition {pos} is not at {target}", got)
            elif kind == "symbol":
                name, symkind = rest.split()
                kinds = {"function": 12, "struct": 23, "enum": 10, "constant": 14, "variable": 13}
                got = client.request("textDocument/documentSymbol", doc)
                if not any(s["name"] == name and s["kind"] == kinds[symkind] for s in got or []):
                    fail(f"symbol {name} ({symkind})", got)
            elif kind == "signature":
                if rest.endswith(" none"):
                    pos = rest[:-5]
                    got = client.request("textDocument/signatureHelp", {**doc, "position": position(pos)})
                    if got:
                        fail(f"signature {pos} is not none", got)
                    continue
                pos, want, active, param_label, only = re.match(
                    r'(\S+) "([^"]*)" (\d+)(?: "([^"]*)")?( only)?$', rest).groups()
                got = client.request("textDocument/signatureHelp", {**doc, "position": position(pos)})
                if (not got or got["signatures"][got["activeSignature"]]["label"] != want or
                        got["activeParameter"] != int(active) or (only and len(got["signatures"]) != 1)):
                    fail(f"signature {pos}", got)
                if param_label is not None:
                    sig = got["signatures"][got["activeSignature"]]
                    if (got["activeParameter"] >= len(sig["parameters"]) or
                            sig["parameters"][got["activeParameter"]]["label"] != param_label or
                            not sig.get("documentation", {}).get("value")):
                        fail(f"signature {pos} param {param_label}", got)
            elif kind == "complete":
                # `has NAME` / `lacks NAME`: labels; optional text checks detail and doc.
                # `inserts NAME`: the item inserts that spelling, as a client would.
                pos, mode, name, detail, doc_sub = re.match(
                    r'(\S+) (has|lacks|inserts) (\S+)(?: "([^"]*)")?(?: "([^"]*)")?$', rest).groups()
                got = client.request("textDocument/completion", {**doc, "position": position(pos)})
                items = {item["label"]: item for item in (got or {}).get("items", [])}
                if mode == "inserts":
                    item = items.get(name, {})
                    insert = item.get("textEdit", {}).get("newText", item.get("insertText", item.get("label")))
                    if insert != name:
                        fail(f"completion {pos} inserts {name}", item)
                elif (name in items) != (mode == "has"):
                    fail(f"completion {pos} {mode} {name}", sorted(items))
                if detail and detail not in items[name].get("detail", ""):
                    fail(f"completion {pos} {name}'s detail lacks {detail}", items[name])
                if doc_sub and doc_sub not in items[name].get("documentation", {}).get("value", ""):
                    fail(f"completion {pos} {name}'s documentation lacks {doc_sub}", items[name])
            elif kind == "token":
                # `none`: no token at the place; `type+mod1+mod2` or `type+none` checks modifiers too.
                pos, want = rest.split()
                got = client.request("textDocument/semanticTokens/full", doc)
                legend = ["namespace", "type", "struct", "enum", "enumMember", "typeParameter",
                          "parameter", "variable", "property", "function", "method"]
                mod_legend = ["declaration", "readonly", "defaultLibrary"]
                data = got["data"]
                tokens = {}
                line = char = 0
                for i in range(0, len(data), 5):
                    dline, dchar, length, ttype, mods = data[i:i + 5]
                    line += dline
                    char = char + dchar if dline == 0 else dchar
                    tokens[(line, char)] = (legend[ttype], [mod_legend[b] for b in range(3) if mods & (1 << b)])
                p = position(pos)
                tok = tokens.get((p["line"], p["character"]))
                if not tok:
                    got_tok = "none"
                elif "+" in want:
                    got_tok = "+".join([tok[0]] + (tok[1] or ["none"]))
                else:
                    got_tok = tok[0]
                if got_tok != want:
                    fail(f"token {pos} is not {want}", {"at": p, "got": tok})
            elif kind == "references":
                pos, want = rest.split()
                got = client.request("textDocument/references",
                                     {**doc, "position": position(pos), "context": {"includeDeclaration": True}})
                if len(got or []) != int(want):
                    fail(f"references {pos} are not {want}", got)
            elif kind == "rename":
                # `rename L:C NAME -> N` renames to NAME with N edits, each
                # replacing the leaf of the name at the position; `-> error`
                # is a refusal.
                pos, name, _, want = rest.split()
                m = client.request("textDocument/rename", {**doc, "position": position(pos), "newName": name}, raw=True)
                if want == "error":
                    if "error" not in m:
                        fail(f"rename {pos} was not refused", m)
                    continue
                if "error" in m:
                    fail(f"rename {pos} was refused", m)
                changes = (m.get("result") or {}).get("changes", {})
                edits = [e for es in changes.values() for e in es]
                p = position(pos)
                leaf = re.match(r"\w+", lines[p["line"]][p["character"]:]).group()
                if len(edits) != int(want) or any(e["newText"] != name for e in edits):
                    fail(f"rename {pos} does not make {want} edits to {name}", m)
                for e in changes.get(uri, changes.get(uri.lower(), [])):
                    if text_at(e["range"]) != leaf:
                        fail(f"rename {pos} edits more than the name {leaf}", m)
            elif kind == "hint":
                pos, want = re.match(r'(\S+) "(.*)"$', rest).groups()
                got = client.request("textDocument/inlayHint", {**doc, "range": whole_range()})
                p = position(pos)
                if not any(h["position"] == p and h["label"] == want for h in got or []):
                    fail(f"hint {pos} is not {want}", got)
            elif kind == "hints":
                # `hints L N`: line L has N hints, no more.
                at, want = (int(x) for x in rest.split())
                got = client.request("textDocument/inlayHint", {**doc, "range": whole_range()})
                if sum(h["position"]["line"] == at - 1 for h in got or []) != want:
                    fail(f"line {at} has not {want} hints", got)
            elif kind == "lens":
                # `lens L "title"`: a lens on line L with that title. A count
                # of instantiations has as many lines as its data, which its
                # command shows; "Run" runs the file.
                at, want = re.match(r'(\d+) "(.*)"$', rest).groups()
                got = client.request("textDocument/codeLens", doc)
                lens = next((x for x in got or [] if x["range"]["start"]["line"] == int(at) - 1 and
                             x["command"]["title"] == want), None)
                if not lens:
                    fail(f"lens {at} {want}", got)
                command = lens["command"]
                count = re.match(r"(\d+) instantiations?$", want)
                if want == "Run":
                    ok = command["command"] == "goose.run" and command["arguments"] == [uri]
                elif count:
                    ok = (len(lens["data"]) == int(count.group(1)) and
                          command["command"] == "goose.showInstantiations" and command["arguments"][1] == lens["data"])
                else:
                    ok = want == "not instantiated" and lens["data"] == [] and command["command"] == ""
                if not ok:
                    fail(f"lens {at} {want}", lens)
            elif kind in ("incoming", "outgoing"):
                # `incoming L:C -> NAME@L,L ...` / `outgoing ...`: the calls
                # of (or made by) the function named at the position, by the
                # function at their other end with the lines of the calls;
                # `-` for none, `none` where no function is named there.
                pos, _, want = rest.split(" ", 2)
                items = client.request("textDocument/prepareCallHierarchy", {**doc, "position": position(pos)})
                if want == "none":
                    if items:
                        fail(f"call hierarchy {pos} is not none", items)
                    continue
                if not items or len(items) != 1:
                    fail(f"call hierarchy {pos}", items)
                calls = client.request(f"callHierarchy/{kind}Calls", {"item": items[0]})
                end = "from" if kind == "incoming" else "to"
                got = sorted(c[end]["name"] + "@" + ",".join(str(r["start"]["line"] + 1) for r in c["fromRanges"])
                             for c in calls or [])
                if got != ([] if want == "-" else sorted(want.split())):
                    fail(f"{kind} calls {pos} are not {want}", got)
            elif kind == "folding":
                a, b = (int(x) for x in rest.split("-"))
                got = client.request("textDocument/foldingRange", doc)
                if not any(r["startLine"] == a - 1 and r["endLine"] == b - 1 for r in got or []):
                    fail(f"folding {a}-{b}", got)
            elif kind == "selection":
                # `selection L:C -> L:C-L:C`: the chain at the position holds
                # that range, and each range holds the one before it.
                pos, _, want = rest.split()
                s, e = want.split("-")
                got = client.request("textDocument/selectionRange", {**doc, "positions": [position(pos)]})
                chain = []
                r = (got or [None])[0]
                while r:
                    chain.append(r["range"])
                    r = r.get("parent")
                before = lambda a, b: (a["line"], a["character"]) <= (b["line"], b["character"])
                nested = all(before(outer["start"], inner["start"]) and before(inner["end"], outer["end"])
                             for inner, outer in zip(chain, chain[1:]))
                if {"start": position(s), "end": position(e)} not in chain or not nested:
                    fail(f"selection {pos} lacks {want}", got)
            elif kind == "highlight":
                # `highlight L:C N`: N highlights of the name at the position,
                # each spelling that name, the declaration's a write.
                # `highlight L:C N W`: and W of them writes (the declaration
                # and assignments); without W, at most the declaration.
                pos, want, *writes = rest.split()
                p = position(pos)
                got = client.request("textDocument/documentHighlight", {**doc, "position": p})
                # The name around the position, or just before it.
                ltext, ch = lines[p["line"]], p["character"]
                while ch > 0 and (ch >= len(ltext) or not re.match(r"\w", ltext[ch])) and re.match(r"\w", ltext[ch - 1]):
                    ch -= 1
                while ch > 0 and re.match(r"\w", ltext[ch - 1]):
                    ch -= 1
                leaf = re.match(r"\w+", ltext[ch:]).group()
                nwrites = sum(h["kind"] == 3 for h in got or [])
                if (len(got or []) != int(want) or any(text_at(h["range"]) != leaf for h in got) or
                        (nwrites != int(writes[0]) if writes else nwrites > 1)):
                    fail(f"highlight {pos} is not {want} of {leaf}", got)
            elif kind == "typedef":
                # `typedef L:C -> L:C` (in this file) or `-> none`.
                pos, _, target = rest.split()
                got = client.request("textDocument/typeDefinition", {**doc, "position": position(pos)})
                if target == "none":
                    if got:
                        fail(f"type definition {pos} is not none", got)
                elif not got or got["uri"].lower() != uri.lower() or got["range"]["start"] != position(target):
                    fail(f"type definition {pos} is not at {target}", got)
            elif kind == "prepare":
                # `prepare L:C NAME`: the range of NAME, with it as the
                # placeholder; `prepare L:C error`: refused.
                pos, want = rest.split()
                m = client.request("textDocument/prepareRename", {**doc, "position": position(pos)}, raw=True)
                if want == "error":
                    if "error" not in m:
                        fail(f"prepare rename {pos} was not refused", m)
                    continue
                r = m.get("result")
                if not r or r["placeholder"] != want or text_at(r["range"]) != want:
                    fail(f"prepare rename {pos} is not {want}", m)
            elif kind == "action":
                # `action L "TITLE" [@D] -> "LINE"`: the published diagnostic on
                # line L has a quick fix titled TITLE, which makes line D (default
                # L) read LINE; `action L none`: it has none.
                m2 = re.match(r'(\d+) (?:none|"([^"]*)"(?: @(\d+))? -> "(.*)")$', rest)
                at, title, target_line, after = int(m2.group(1)), m2.group(2), m2.group(3), m2.group(4)
                edit_line = int(target_line) if target_line else at
                ds = [d for d in diags if d["range"]["start"]["line"] == at - 1]
                if len(ds) != 1:
                    fail(f"action {at}: not one diagnostic on the line", diags)
                got = client.request("textDocument/codeAction", {**doc, "range": ds[0]["range"],
                                                                "context": {"diagnostics": ds, "only": ["quickfix"]}})
                if title is None:
                    if got:
                        fail(f"action {at} is not none", got)
                    continue
                act = next((a for a in got or [] if a["title"] == title and a["kind"] == "quickfix"), None)
                if not act or act["diagnostics"] != ds:
                    fail(f"action {at} lacks {title}", got)
                if target_line and not act.get("isPreferred"):
                    fail(f"action {at} {title} is not preferred", act)
                edits = act["edit"]["changes"].get(uri, act["edit"]["changes"].get(uri.lower(), []))
                line_text = lines[edit_line - 1]
                for e in sorted(edits, key=lambda e: -e["range"]["start"]["character"]):
                    if e["range"]["start"]["line"] != edit_line - 1 or e["range"]["end"]["line"] != edit_line - 1:
                        fail(f"action {at} edits line {e['range']['start']['line'] + 1}, not {edit_line}", act)
                    s_, e_ = e["range"]["start"]["character"], e["range"]["end"]["character"]
                    raw = line_text.encode("utf-16-le")
                    line_text = (raw[:s_ * 2] + e["newText"].encode("utf-16-le") + raw[e_ * 2:]).decode("utf-16-le")
                if line_text != after:
                    fail(f"action {at} {title} makes {line_text!r}, not {after!r}", act)
            else:
                raise RuntimeError(f"lsp: unknown query {kind} in {path.name}")
        got = sorted(d["range"]["start"]["line"] + 1 for d in diags if d["severity"] == 1)
        if got != sorted(errors):
            fail(f"{path.name} has errors at lines {got}, not {sorted(errors)}", diags)

    diags = open_fixture(main, text)
    queries(main, text, diags)
    # The analysis answering the queries asked for the lenses, semantic
    # tokens and inlay hints again, since an editor asks as a file opens.
    for f in REFRESHED:
        if f"workspace/{f}/refresh" not in client.requests:
            fail(f"no workspace/{f}/refresh after an analysis", client.requests)
    doc = {"textDocument": {"uri": main_uri}}
    got = client.request("workspace/symbol", {"query": "twi"})
    if not any(s["name"] == "twice" and s["location"]["uri"].lower() == helper_uri.lower() for s in got):
        fail("workspace symbol twice", got)

    # An edit into an error, and back, as a burst of changes: the server
    # drops the analysis a change interrupts, and the diagnostics that
    # stand are the last text's.
    broken = text.replace("let sum = add(p.x, p.y);", "let sum = add(p.x, p.y) + \"s\";")
    for version, body in ((2, broken), (3, text), (4, broken)):
        client.send("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": version},
                                               "contentChanges": [{"text": body}]}, request=False)
    diags = client.diagnostics_for(main_uri, lambda d: len(d) > 0)
    if len(diags) != 1 or diags[0]["severity"] != 1 or diags[0]["range"]["start"]["line"] != 30:
        fail("diagnostics after an edit into an error", diags)
    client.send("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 5},
                                           "contentChanges": [{"text": text}]}, request=False)
    client.diagnostics_for(main_uri, lambda d: len(d) == 0)
    # The analysis stands again: a query answers as before.
    got = client.request("textDocument/hover", {**doc, "position": position("33:11")})
    if not got or "let sum: i64" not in got["contents"]["value"]:
        fail("hover after the edits", got)
    # A request right behind the change it asks about is answered from the
    # analysis that change made due, not from the one before it: a line put
    # above everything, and the hover asked at once where `sum` now is.
    client.send("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 6},
                                           "contentChanges": [{"text": "// a line above\n" + text}]}, request=False)
    got = client.request("textDocument/hover", {**doc, "position": position("34:11")})
    if not got or "let sum: i64" not in got["contents"]["value"]:
        fail("hover right after an edit", got)
    client.send("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 7},
                                           "contentChanges": [{"text": text}]}, request=False)
    client.diagnostics_for(main_uri, lambda d: len(d) == 0)
    # An incremental edit (a range plus its fragment, as a client with
    # incremental sync sends) applies where the range says, and never
    # reads as the whole file: the line it adds above shifts the hint
    # below it down by one. The sleep lets the debounce and the analysis
    # run, so the hints answer from them rather than from the analysis
    # before the edit (which a client taking the refresh is served).
    client.send("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 8},
                                           "contentChanges": [{"range": {
                                               "start": {"line": 0, "character": 0},
                                               "end": {"line": 0, "character": 0}},
                                               "text": "// a comment above\n"}]}, request=False)
    time.sleep(2)
    got = client.request("textDocument/inlayHint", {**doc, "range": {
        "start": {"line": 0, "character": 0}, "end": {"line": len(text.splitlines()) + 1, "character": 0}}})
    if not any(h["position"] == position("31:10") and h["label"] == ": Point" for h in got or []):
        fail("hint after an incremental edit", got)
    client.send("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 9},
                                           "contentChanges": [{"text": text}]}, request=False)
    client.diagnostics_for(main_uri, lambda d: len(d) == 0)
    # A program with errors in two functions, opened as a root of its own,
    # its symbols asked at once: they are its analysis's, not none from
    # before it. Both errors are published, and the queries answer from
    # what was checked.
    recovery = fixtures / "recovery.goose"
    rtext = recovery.read_text(encoding="utf-8")
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri_of(recovery), "languageId": "goose", "version": 1, "text": rtext}}, request=False)
    got = client.request("textDocument/documentSymbol", {"textDocument": {"uri": uri_of(recovery)}})
    if not got:
        fail("symbols right after opening", got)
    queries(recovery, rtext, client.diagnostics_for(uri_of(recovery)))
    # Declarations with errors inside them, and an import that finds
    # nothing: each published, and the rest of the program checked.
    broken = fixtures / "broken_decls.goose"
    btext = broken.read_text(encoding="utf-8")
    queries(broken, btext, open_fixture(broken, btext))
    # The names as written where the check rewrites a global's initializer
    # in place, the bindings of the arms a const for generates, and the
    # commas in literals and comments, which are no argument's.
    sindex = fixtures / "source_index.goose"
    stext = sindex.read_text(encoding="utf-8")
    queries(sindex, stext, open_fixture(sindex, stext))
    # UFCS calls on a namespaced type, which resolve in its namespace before
    # the global one: signature help, and the hover and definition of a call
    # the check resolved and of one that matched no overload.
    ufcs = fixtures / "ufcs_ns.goose"
    utext = ufcs.read_text(encoding="utf-8")
    queries(ufcs, utext, open_fixture(ufcs, utext))
    # Names spelled through a namespace alias, `g::x` for geo::x: the
    # occurrence is the spelling as written, not the name it is read as.
    alias = fixtures / "ns_alias.goose"
    atext = alias.read_text(encoding="utf-8")
    queries(alias, atext, open_fixture(alias, atext))
    # Globals named where only a constant can stand, or as the array of a
    # type, which the check reads off their declarations.
    constants = fixtures / "constant_names.goose"
    cntext = constants.read_text(encoding="utf-8")
    queries(constants, cntext, open_fixture(constants, cntext))

    # Statements with errors inside the braces of a struct literal or a
    # match they opened: each published where it is, and nothing after
    # them lost to the function it is in.
    braces = HERE / "errors_tc" / "recovery" / "inside_braces.goose"
    ibtext = braces.read_text(encoding="utf-8")
    queries(braces, ibtext, open_fixture(braces, ibtext))
    # Completion, on a program whose last statement is the `p.` an editor
    # has when it asks.
    complete = fixtures / "complete.goose"
    ctext = complete.read_text(encoding="utf-8")
    queries(complete, ctext, open_fixture(complete, ctext))
    # Root structs and the stdlib pools: the generic functions taking an
    # instantiation of a generic struct first are its value's members.
    pools = fixtures / "pools.goose"
    ptext = pools.read_text(encoding="utf-8")
    queries(pools, ptext, open_fixture(pools, ptext))
    # Generic functions nothing calls, which the server checks as exemplars:
    # the queries answer from them, and one whose body no binding could make
    # right reports nothing, as `goose check` does not (its errors_tc
    # recovery fixture, whose one error is main's).
    for exemplar in (fixtures / "exemplar.goose",
                     HERE / "errors_tc" / "recovery" / "exemplar_unchecked.goose"):
        etext = exemplar.read_text(encoding="utf-8")
        queries(exemplar, etext, open_fixture(exemplar, etext))
    # Builtin functions and array properties: hover, definition, signature help,
    # completion, semantic tokens, and inlay hints.
    builtins = fixtures / "builtins.goose"
    buitext = builtins.read_text(encoding="utf-8")
    queries(builtins, buitext, open_fixture(builtins, buitext))
    check_editor_features(client, fixtures, open_fixture, queries, fail)
    # Constant initializer hover values: checker-folded numbers, bool/string
    # literals, let/const keywords, refwrite suppression, and clone agreement.
    const_hover = fixtures / "const_hover.goose"
    chtext = const_hover.read_text(encoding="utf-8")
    queries(const_hover, chtext, open_fixture(const_hover, chtext))
    # Integer generic names denote typed constants rather than types.
    integer_generics = fixtures / "integer_generics.goose"
    igtext = integer_generics.read_text(encoding="utf-8")
    queries(integer_generics, igtext, open_fixture(integer_generics, igtext))

    # Roots as files open and close (docs/design/language_server.md §4),
    # judged by the diagnostics an editor has once a request has had the
    # analyses due run, and by the queries answering. A module with an
    # error, opened alone, is a root of its own; a program opened after it
    # takes it over, and its error stays; the program closed, the module is
    # a root again; two programs reaching it report its error once, and it
    # stays when one stops importing it.
    lib, app, app2 = (fixtures / f"roots_{n}.goose" for n in ("lib", "app", "app2"))

    def close_doc(path):
        client.send("textDocument/didClose", {"textDocument": {"uri": uri_of(path)}}, request=False)

    def change_doc(path, body):
        client.send("textDocument/didChange", {"textDocument": {"uri": uri_of(path), "version": 2},
                                               "contentChanges": [{"text": body}]}, request=False)

    def lib_error(when):
        client.request("workspace/symbol", {"query": "nothing is named this"})
        got = client.published.get(uri_of(lib).lower())
        if [d["range"]["start"]["line"] + 1 for d in got or []] != [6]:
            fail(f"roots_lib.goose's diagnostics {when}", got)

    def hover_has(path, pos, want, when):
        got = client.request("textDocument/hover", {"textDocument": {"uri": uri_of(path)}, "position": position(pos)})
        if not got or want not in got["contents"]["value"]:
            fail(f"hover {pos} in {path.name} {when} lacks {want}", got)

    open_fixture(lib, lib.read_text(encoding="utf-8"))
    lib_error("opened alone")
    open_fixture(app, app.read_text(encoding="utf-8"))
    lib_error("once roots_app.goose, which imports it, is open")
    close_doc(app)
    lib_error("once roots_app.goose closes")
    hover_has(lib, "6:4", "fn roots_lib::helperfn", "once roots_app.goose closes")
    if not client.request("textDocument/documentSymbol", {"textDocument": {"uri": uri_of(lib)}}):
        fail("roots_lib.goose's symbols once roots_app.goose closes", None)
    atext = app.read_text(encoding="utf-8")
    open_fixture(app, atext)
    open_fixture(app2, app2.read_text(encoding="utf-8"))
    lib_error("with two programs importing it")
    change_doc(app, atext.replace("import roots_lib;", "").replace("roots_lib::helperfn(1)", "1"))
    lib_error("once one of the two programs stops importing it")
    # The configured entry goes while a file only it reached is open: the
    # file gets a root of its own.
    open_fixture(helper, helper.read_text(encoding="utf-8"))
    close_doc(complete)
    close_doc(main)
    client.send("workspace/didChangeConfiguration", {"settings": {"goose": {"entryFiles": []}}}, request=False)
    hover_has(helper, "4:4", "fn helper::twice", "once basics.goose is no entry file")

    # Formatting, of the editor's text, which is not on disk.
    def apply(text, edits):
        lines = text.split("\n")
        starts = [0]
        for line in lines:
            starts.append(starts[-1] + len(line) + 1)
        def offset(pos):
            line = pos["line"]
            prefix = (lines[line] if line < len(lines) else "").encode("utf-16-le")[:pos["character"] * 2]
            return min(starts[line] + len(prefix.decode("utf-16-le")), len(text))
        for e in sorted(edits, key=lambda e: offset(e["range"]["start"]), reverse=True):
            text = text[:offset(e["range"]["start"])] + e["newText"] + text[offset(e["range"]["end"]):]
        return text

    unsaved = fixtures / "format_unsaved.goose"
    messy = ("fn  f(a:i64)->i64 {\r\n    a+1\r\n}\r\n\r\n\r\n\r\nfn g() {}\r\n"
             "fn h() {\r\n    let x = 1;\r\n    x\r\n}\r\nfn  k() {}")
    formatted = subprocess.run([str(exe), "format", "-"], input=messy.encode(), capture_output=True).stdout.decode()
    open_fixture(unsaved, messy)
    fmt = lambda: client.request("textDocument/formatting", {"textDocument": {"uri": uri_of(unsaved)},
                                                             "options": {"tabSize": 4, "insertSpaces": True}})
    edits = fmt()
    if not edits or apply(messy, edits).replace("\r\n", "\n") != formatted:
        fail("formatting a document", edits)
    # Only the lines that change: the first two, the blank lines, the last.
    touched = {line for e in edits
               for line in range(e["range"]["start"]["line"],
                                 e["range"]["end"]["line"] + (e["range"]["end"]["character"] > 0))}
    if any(line in touched for line in (2, 6, 7, 8, 9, 10)):
        fail("formatting changes only the lines that change", edits)
    change_doc(unsaved, formatted)
    if fmt() != []:
        fail("formatting a formatted document", fmt())
    change_doc(unsaved, "fn f( {\n")
    if fmt() is not None:
        fail("formatting a document that does not parse", fmt())
    close_doc(unsaved)
    if fmt() is not None:
        fail("formatting a document that is not open", fmt())

    # A lone surrogate is one UTF-16 unit, as is the escape after it, which
    # json.dumps writes as é and which is no low surrogate to pair with.
    surrogates = fixtures / "lone_surrogate.goose"
    line = '    let s = "\ud800é"; let y: i64 = true;'
    diags = open_fixture(surrogates, "fn main() {\n" + line + "\n}\n")
    col = len(line[:line.index("true")].encode("utf-16-le", "surrogatepass")) // 2
    if [d["range"]["start"]["character"] for d in diags] != [col]:
        fail(f"a diagnostic after a lone surrogate is not at column {col}", diags)
    close_doc(surrogates)

    client.request("shutdown", None)
    client.send("exit", request=False)
    code = client.p.wait(timeout=30)
    if code != 0:
        raise RuntimeError(f"goose lsp exited with {code}:\n{tc.decode(client.p.stderr.read())}")

    # Two programs importing one module, both entry files of a client of
    # their own (docs/design/language_server.md §10): the module's twice is
    # renamed, and its references and callers found, in both programs, each
    # place once, though the first program's analysis answers for the
    # module; and its second half, which only a generic function the second
    # program alone instantiates calls, is found called there.
    shared = fixtures / "two_shared.goose"
    two = Client(exe, fixtures)
    two.request("initialize", {"processId": None, "rootUri": uri_of(fixtures), "capabilities": {},
                               "initializationOptions": {"entryFiles": [str(fixtures / "two_a.goose"),
                                                                        str(fixtures / "two_b.goose")]}})
    two.send("initialized", {}, request=False)
    two.send("textDocument/didOpen", {"textDocument": {"uri": uri_of(shared), "languageId": "goose", "version": 1,
                                                       "text": shared.read_text(encoding="utf-8")}}, request=False)
    sdoc = {"textDocument": {"uri": uri_of(shared)}}

    def places(locations):
        """Each location as file:line:column, sorted."""
        return sorted(f"{loc['uri'].rsplit('/', 1)[-1]}:{loc['range']['start']['line'] + 1}:"
                      f"{loc['range']['start']['character'] + 1}" for loc in locations)

    def renamed(pos):
        changes = two.request("textDocument/rename", {**sdoc, "position": position(pos), "newName": "renamed"})
        return places({"uri": uri, "range": e["range"]} for uri, es in changes["changes"].items() for e in es)

    def callers(pos):
        items = two.request("textDocument/prepareCallHierarchy", {**sdoc, "position": position(pos)})
        calls = two.request("callHierarchy/incomingCalls", {"item": items[0]}) if items else None
        return sorted(f"{c['from']['uri'].rsplit('/', 1)[-1]}:{c['from']['name']}@" +
                      ",".join(str(r["start"]["line"] + 1) for r in c["fromRanges"]) for c in calls or [])

    for what, got, want in (
            ("rename 5:4", renamed("5:4"), ["two_a.goose:5:31", "two_b.goose:6:23", "two_shared.goose:5:4"]),
            ("references 5:4", places(two.request("textDocument/references", {
                **sdoc, "position": position("5:4"), "context": {"includeDeclaration": True}})),
             ["two_a.goose:5:19", "two_b.goose:6:11", "two_shared.goose:5:4"]),
            ("incoming 5:4", callers("5:4"), ["two_a.goose:main@5", "two_b.goose:main@6"]),
            ("rename 8:4", renamed("8:4"), ["two_shared.goose:13:44", "two_shared.goose:8:4"]),
            ("incoming 8:4", callers("8:4"), ["two_shared.goose:apply@13"])):
        if got != want:
            fail(f"two entry files: {what} are not {want}", got)
    safety = base / "rename_safety.goose"
    source = ("import std;\nfn main() {\n"
              "    /* 🪿 */ let first = 1; let second = 2;\n"
              "    fn inner(value) { let stop: i64 = value; return capture_name; }\n"
              "    print(first + second);\n}\n"
              "fn unrelated(value) { let stop: i64 = value; return q; }\n")
    safety.write_text(source, encoding="utf-8")
    two.send("textDocument/didClose", sdoc, request=False)
    two.send("workspace/didChangeConfiguration", {"settings": {"goose": {"entryFiles": [str(safety)]}}}, request=False)
    body, uri = "// unsaved\n" + source, uri_of(safety)
    two.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "goose", "version": 1, "text": body}}, request=False)
    if two.diagnostics_for(uri):
        fail("rename safety fixture has diagnostics", two.published.get(uri.lower()))
    before = body[:body.index("first")]
    params = {"textDocument": {"uri": uri}, "position": {
        "line": before.count("\n"), "character": len(before.rsplit("\n", 1)[-1].encode("utf-16-le")) // 2}}
    for name in ("second", "capture_name", "q"):
        result = two.request("textDocument/rename", {**params, "newName": name}, raw=True)
        if (result.get("error", {}).get("code") != -32803 or
                "already used at" not in result.get("error", {}).get("message", "")):
            fail(f"colliding rename to {name} was not refused with its location", result)
    result = two.request("textDocument/rename", {**params, "newName": "renamed_value"})
    edits = result.get("changes", {}).get(uri, [])
    if len(edits) != 2:
        fail("safe Unicode-position rename has wrong edits", result)
    renamed_body = apply(body, edits)
    before = body[:body.index("unrelated")]
    function_params = {"textDocument": {"uri": uri}, "position": {
        "line": before.count("\n"), "character": len(before.rsplit("\n", 1)[-1].encode("utf-16-le")) // 2}}
    result = two.request("textDocument/rename", {**function_params, "newName": "x"})
    function_body = apply(body, result.get("changes", {}).get(uri, []))
    if function_body != body.replace("fn unrelated(", "fn x("):
        fail("function rename to a stdlib parameter name has wrong edits", result)
    result = two.request("textDocument/rename", {**function_params, "newName": "abs"}, raw=True)
    if result.get("error", {}).get("code") != -32803:
        fail("function rename to a stdlib declaration was not refused", result)
    for candidate, expected in ((body, "3\n"), (body.replace("first", "second"), "4\n"),
                               (renamed_body, "3\n"), (function_body, "3\n")):
        safety.write_text(candidate, encoding="utf-8")
        code, out, err = tc.run_capture([exe, "run", str(safety), "--offline"])
        if code or out != expected:
            fail("rename runtime output", {"exit": code, "out": out, "err": err, "expected": expected})
    two.request("shutdown", None)
    two.send("exit", request=False)
    code = two.p.wait(timeout=30)
    if code != 0:
        raise RuntimeError(f"goose lsp exited with {code}:\n{tc.decode(two.p.stderr.read())}")
    check_buffer_imports(exe, base / "buffer_imports")
    check_import_completion(exe, base / "import_completion")
    check_position_encodings(exe, fixtures, fail)
    check_unchanged_and_checkfree(exe, base / "unchanged_and_checkfree", fail)


def check_unchanged_and_checkfree(exe, base, fail):
    """Opening or closing an unchanged file reached by a configured root
    publishes its cached diagnostics without re-analyzing; closing a modified
    unsaved file reverts diagnostics to disk; and a program with a checkfree
    function still runs Optimizer+BCE in lsp."""
    base.mkdir(parents=True, exist_ok=True)
    mod = base / "mod.goose"
    main = base / "main.goose"
    mod_src = "fn helper(x: i64) -> i64 { return x + 1; }\n"
    main_src = ("import mod;\n"
                "checkfree fn hot(xs: i64[:]) -> i64 { return xs[xs[0]]; }\n"
                "fn main() { var xs = [1, 2]; print(hot(xs[..]) + helper(0)); }\n")
    mod.write_text(mod_src, encoding="utf-8", newline="\n")
    main.write_text(main_src, encoding="utf-8", newline="\n")
    client = Client(exe, base)
    client.request("initialize", {"processId": None, "rootUri": uri_of(base),
                                  "capabilities": {"workspace": {"codeLens": {"refreshSupport": True}}},
                                  "initializationOptions": {"entryFiles": [str(main)]}})
    client.send("initialized", {}, request=False)
    main_d = client.diagnostics_for(uri_of(main), lambda d: len(d) > 0)
    if not any("checkfree" in d["message"] for d in main_d):
        fail("checkfree diagnostic missing in lsp", main_d)
    # Drain initial mod.goose diagnostics and the refresh request from the main.goose analysis.
    client.diagnostics_for(uri_of(mod), lambda d: len(d) == 0)
    client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(main)}, "position": {"line": 2, "character": 15}})
    refreshes_before = len(client.requests)
    # Unchanged didOpen: re-publishes cached diagnostics immediately without re-analyzing.
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri_of(mod), "languageId": "goose", "version": 1, "text": mod_src}}, request=False)
    client.diagnostics_for(uri_of(mod), lambda d: len(d) == 0)
    got = client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(mod)}, "position": {"line": 0, "character": 4}})
    if not got or "helper" not in got["contents"]["value"]:
        fail("hover after unchanged didOpen", got)
    if len(client.requests) != refreshes_before:
        fail("unchanged didOpen triggered re-analysis", client.requests[refreshes_before:])
    # No-op didChange: does not dirty or re-analyze.
    client.send("textDocument/didChange", {"textDocument": {"uri": uri_of(mod), "version": 2},
                                          "contentChanges": [{"text": mod_src}]}, request=False)
    got = client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(mod)}, "position": {"line": 0, "character": 4}})
    if not got or "helper" not in got["contents"]["value"]:
        fail("hover after no-op didChange", got)
    if len(client.requests) != refreshes_before:
        fail("no-op didChange triggered re-analysis", client.requests[refreshes_before:])
    # Incremental no-op didChange (with range): does not dirty or re-analyze.
    client.send("textDocument/didChange", {"textDocument": {"uri": uri_of(mod), "version": 3},
                                          "contentChanges": [{
                                              "range": {"start": {"line": 0, "character": 3},
                                                        "end": {"line": 0, "character": 9}},
                                              "text": "helper"}]}, request=False)
    got = client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(mod)}, "position": {"line": 0, "character": 4}})
    if not got or "helper" not in got["contents"]["value"]:
        fail("hover after incremental no-op didChange", got)
    if len(client.requests) != refreshes_before:
        fail("incremental no-op didChange triggered re-analysis", client.requests[refreshes_before:])
    # Unchanged didClose: does not dirty or re-analyze.
    client.send("textDocument/didClose", {"textDocument": {"uri": uri_of(mod)}}, request=False)
    client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(main)}, "position": {"line": 1, "character": 15}})
    if len(client.requests) != refreshes_before:
        fail("unchanged didClose triggered re-analysis", client.requests[refreshes_before:])
    # Re-open with modified text containing a typecheck error, then close to revert to disk.
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri_of(mod), "languageId": "goose", "version": 4,
        "text": "fn helper(x: i64) -> i64 { return missing_sym; }\n"}}, request=False)
    err_d = client.diagnostics_for(uri_of(mod), lambda d: len(d) > 0)
    if not err_d:
        fail("modified didOpen did not produce error", err_d)
    client.send("textDocument/didClose", {"textDocument": {"uri": uri_of(mod)}}, request=False)
    clean_d = client.diagnostics_for(uri_of(mod), lambda d: len(d) == 0)
    if clean_d:
        fail("didClose of modified file did not revert diagnostics to disk", clean_d)
    # Re-open with a lex error (before ParseProgram succeeds), then close to revert to disk.
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri_of(mod), "languageId": "goose", "version": 5,
        "text": "fn helper(x: i64) -> i64 { let s = \"unterminated\n"}}, request=False)
    lex_d = client.diagnostics_for(uri_of(mod), lambda d: len(d) > 0)
    if not lex_d:
        fail("lex-error didOpen did not produce error", lex_d)
    client.send("textDocument/didClose", {"textDocument": {"uri": uri_of(mod)}}, request=False)
    clean_d2 = client.diagnostics_for(uri_of(mod), lambda d: len(d) == 0)
    if clean_d2:
        fail("didClose after lex error did not revert diagnostics to disk", clean_d2)
    # Drain hover/refresh before testing workspace/didChangeWatchedFiles on the closed file.
    client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(main)}, "position": {"line": 1, "character": 15}})
    refreshes_watch = len(client.requests)
    # Unchanged watched file: does not dirty or re-analyze.
    client.send("workspace/didChangeWatchedFiles", {
        "changes": [{"uri": uri_of(mod), "type": 2}]}, request=False)
    client.request("textDocument/hover", {
        "textDocument": {"uri": uri_of(main)}, "position": {"line": 1, "character": 15}})
    if len(client.requests) != refreshes_watch:
        fail("unchanged didChangeWatchedFiles triggered re-analysis", client.requests[refreshes_watch:])
    # Modified watched file on disk: triggers re-analysis and reports error.
    mod.write_text("fn helper(x: i64) -> i64 { return bad_watch_sym; }\n", encoding="utf-8", newline="\n")
    client.send("workspace/didChangeWatchedFiles", {
        "changes": [{"uri": uri_of(mod), "type": 2}]}, request=False)
    watch_err = client.diagnostics_for(uri_of(mod), lambda d: len(d) > 0)
    if not any("bad_watch_sym" in d["message"] for d in watch_err):
        fail("modified didChangeWatchedFiles did not report error", watch_err)
    # Restored watched file on disk: triggers re-analysis and clears diagnostics.
    mod.write_text(mod_src, encoding="utf-8", newline="\n")
    client.send("workspace/didChangeWatchedFiles", {
        "changes": [{"uri": uri_of(mod), "type": 2}]}, request=False)
    clean_watch = client.diagnostics_for(uri_of(mod), lambda d: len(d) == 0)
    if clean_watch:
        fail("restored didChangeWatchedFiles did not clear diagnostics", clean_watch)
    # Deleted watched file on disk: triggers re-analysis and reports import error on main.
    mod.unlink()
    client.send("workspace/didChangeWatchedFiles", {
        "changes": [{"uri": uri_of(mod), "type": 3}]}, request=False)
    del_err = client.diagnostics_for(uri_of(main), lambda d: any("mod" in x["message"] for x in d))
    if not del_err:
        fail("deleted didChangeWatchedFiles did not report import error", del_err)
    # Recreated watched file on disk: clears missing-import error on main even though the
    # failed analysis no longer reached mod.goose.
    mod.write_text(mod_src, encoding="utf-8", newline="\n")
    client.send("workspace/didChangeWatchedFiles", {
        "changes": [{"uri": uri_of(mod), "type": 1}]}, request=False)
    recreated_d = client.diagnostics_for(
        uri_of(main), lambda d: any("checkfree" in x["message"] for x in d) and all("mod" not in x["message"] for x in d))
    if not recreated_d:
        fail("recreated didChangeWatchedFiles did not clear import error", recreated_d)
    # Delete mod.goose again, then recreate without a watch event; opening main.goose
    # must still re-analyze and clear the stale missing-import error.
    mod.unlink()
    client.send("workspace/didChangeWatchedFiles", {
        "changes": [{"uri": uri_of(mod), "type": 3}]}, request=False)
    del_err2 = client.diagnostics_for(uri_of(main), lambda d: any("mod" in x["message"] for x in d))
    if not del_err2:
        fail("second deleted didChangeWatchedFiles did not report import error", del_err2)
    mod.write_text(mod_src, encoding="utf-8", newline="\n")
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri_of(main), "languageId": "goose", "version": 1, "text": main_src}}, request=False)
    reopened_d = client.diagnostics_for(
        uri_of(main), lambda d: any("checkfree" in x["message"] for x in d) and all("mod" not in x["message"] for x in d))
    if not reopened_d:
        fail("reopening main after restoring missing import did not clear import error", reopened_d)
    client.send("textDocument/didClose", {"textDocument": {"uri": uri_of(main)}}, request=False)
    client.request("shutdown", None)
    client.send("exit", request=False)
    code = client.p.wait(timeout=30)
    if code != 0:
        raise RuntimeError(f"goose lsp exited with {code}:\n{tc.decode(client.p.stderr.read())}")


def check_import_hovers(client, fixtures, fail):
    """Import hovers: a user module named like a standard library one
    (`json`) shows its own leading comment; an import split across lines
    answers for the name alone; and a module's hover has the first paragraph
    of its leading comment, not the rest, with a server whose standard
    library is a scratch one."""
    main = fixtures / "hover_module" / "main.goose"
    text = main.read_text(encoding="utf-8")
    uri = uri_of(main)
    client.send("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "goose", "version": 1,
                                                          "text": text}}, request=False)
    client.diagnostics_for(uri)
    doc = {"textDocument": {"uri": uri}}
    lines = text.split("\n")
    jl = next(i for i, l in enumerate(lines) if l.startswith("import .json"))
    got = client.request("textDocument/hover", {**doc, "position": {"line": jl, "character": 9}})
    value = got["contents"]["value"] if got else ""
    if "My own json module" not in value or "RFC 8259" in value or "parse_it" not in value:
        fail("hover of a user module named json", got)
    sl = next(i for i, l in enumerate(lines) if l.strip() == "std;")
    got = client.request("textDocument/hover", {**doc, "position": {"line": sl, "character": 5}})
    want = {"start": {"line": sl, "character": 4}, "end": {"line": sl, "character": 7}}
    if not got or got.get("range") != want:
        fail("hover range of an import split across lines", got)
    client.send("textDocument/didClose", {"textDocument": {"uri": uri}}, request=False)

    scratch = Path(tempfile.mkdtemp(prefix="goose-lsp-import-"))
    try:
        (scratch / "stdlib").mkdir()
        (scratch / "proj").mkdir()
        (scratch / "stdlib" / "mymod.goose").write_text(
            "// Comment of mymod,\n// on two lines.\n//\n// Its details.\n\nfn mine() -> i64 { 1 }\n")
        prog = scratch / "proj" / "main.goose"
        ptext = "import mymod;\n\nfn main() { print(mine()); }\n"
        prog.write_text(ptext)
        other = Client(client.p.args[0], scratch, ["--stdlib", str(scratch / "stdlib")])
        try:
            other.request("initialize", {"processId": None, "rootUri": uri_of(scratch), "capabilities": {}})
            other.send("initialized", {}, request=False)
            puri = uri_of(prog)
            other.send("textDocument/didOpen", {"textDocument": {"uri": puri, "languageId": "goose", "version": 1,
                                                                 "text": ptext}}, request=False)
            other.diagnostics_for(puri)
            pdoc = {"textDocument": {"uri": puri}, "position": {"line": 0, "character": 8}}
            got = other.request("textDocument/hover", pdoc)
            value = got["contents"]["value"] if got else ""
            if "Comment of mymod, on two lines." not in value or "Its details" in value or "`mine`" not in value:
                fail("hover of a module: its leading comment's first paragraph", got)
            other.request("shutdown", None)
            other.send("exit", request=False)
        finally:
            try:
                other.p.wait(timeout=10)
            except Exception:
                other.p.kill()
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_builtin_type_hovers(client, fixtures, fail):
    """The hover texts of the builtin types and type suffixes, written in the
    server rather than read from the spec, checked against it: each integer
    type's range is the one its width gives, and every section a text cites
    (`§3.1`) is a heading of docs/goose_spec.md."""
    spec = (fixtures.parent.parent / "docs" / "goose_spec.md").read_text(encoding="utf-8")
    sections = set(re.findall(r"^#{2,4} (\d+(?:\.\d+)*)\b", spec, re.MULTILINE))
    lines = ["fn f<T>(a: T[:], b: T?, c: T&) -> i64 { 0 }"]
    probes = []
    for t in ("i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "f32", "f64", "bool", "varint"):
        probes.append((len(lines), 4, t))
        lines.append(f"let {t[0]}_{t}: {t} = 0;" if t not in ("bool", "varint") else f"// {t}")
    suffixes = ["[]", "[4]", "[..4]", "[..]", "[>..]", "[>..<]", "[u16]", "[:]", "&", "?"]
    for sfx in suffixes:
        probes.append((len(lines), len("struct P { x: i64 } fn g(p: P"), sfx))
        lines.append(f"struct P{len(lines)} {{ x: i64 }} fn g{len(lines)}(p: P{len(lines)}{sfx}) {{ }}")
    # The same suffixes after a builtin scalar, whose name ends right
    # before them.
    scalarprobes = []
    for sfx in suffixes:
        scalarprobes.append((len(lines), sfx))
        lines.append(f"fn h{len(lines)}(p: u8{sfx}) {{ }}")
    # The scalar names alone: as types in a signature.
    text = "\n".join(lines) + "\n"
    path = fixtures / "hover_builtin_spec.goose"
    uri = uri_of(path)
    client.send("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "goose", "version": 1,
                                                          "text": text}}, request=False)
    client.diagnostics_for(uri)
    doc = {"textDocument": {"uri": uri}}

    def hover_at(line, ch):
        got = client.request("textDocument/hover", {**doc, "position": {"line": line, "character": ch}})
        return got["contents"]["value"] if got else ""
    texts = []
    for line, _, t in probes:
        ltext = lines[line]
        if t in ("bool", "varint") or t.startswith(("[", "&", "?")):
            continue
        got = hover_at(line, ltext.index(": " + t) + 2)
        texts.append(got)
        bits = int(t[1:])
        lo, hi = (-(1 << (bits - 1)), (1 << (bits - 1)) - 1) if t[0] == "i" else (0, (1 << bits) - 1)
        if t[0] in "iu" and (f"`{lo}`" not in got or f"`{hi}`" not in got):
            fail(f"hover of {t} gives its range {lo} to {hi}", got)
        if t[0] == "f" and f"type {t}" not in got:
            fail(f"hover of {t}", got)
    for line, ch, sfx in probes:
        if not sfx.startswith(("[", "&", "?")):
            continue
        ltext = lines[line]
        got = hover_at(line, ltext.index("(p: ") + 4 + len(f"P{line}"))
        if f"type P{line}{sfx}" not in got:
            fail(f"hover of the suffix {sfx}", got)
        texts.append(got)
    for line, sfx in scalarprobes:
        ltext = lines[line]
        for k in range(len(sfx)):
            if sfx[k].isalnum():
                continue   # A name in it (`[u16]`'s `u16`) is that name's hover.
            got = hover_at(line, ltext.index("(p: u8") + 6 + k)
            if f"type u8{sfx}" not in got:
                fail(f"hover of the suffix {sfx} of u8, at its character {k}", got)
    for got in texts:
        for cited in re.findall(r"§(\d+(?:\.\d+)*)", got):
            if cited not in sections:
                fail(f"hover cites §{cited}, which docs/goose_spec.md has no heading for", got)
    client.send("textDocument/didClose", {"textDocument": {"uri": uri}}, request=False)


def check_editor_features(client, fixtures, open_fixture, queries, fail):
    """Document highlights, type definitions, prepare rename and quick fixes
    (the queries of editor.goose and the editor_unknown fixtures); the fix-all
    action; and formatting of a range and on a keystroke, which change only
    the lines asked about."""
    editor = fixtures / "editor.goose"
    etext = editor.read_text(encoding="utf-8")
    uri = uri_of(editor)
    doc = {"textDocument": {"uri": uri}}
    queries(editor, etext, open_fixture(editor, etext))
    for name in ("editor_highlight_writes.goose", "hover_builtin_scalar.goose"):
        f = fixtures / name
        ftext = f.read_text(encoding="utf-8")
        queries(f, ftext, open_fixture(f, ftext))
    check_import_hovers(client, fixtures, fail)
    ed = fixtures / "editor_edges.goose"
    edtext = ed.read_text(encoding="utf-8")
    queries(ed, edtext, open_fixture(ed, edtext))
    hbt = fixtures / "hover_builtin_text.goose"
    hbttext = hbt.read_text(encoding="utf-8")
    queries(hbt, hbttext, open_fixture(hbt, hbttext))
    check_builtin_type_hovers(client, fixtures, fail)
    hb = fixtures / "hover_builtin.goose"
    hbtext = hb.read_text(encoding="utf-8")
    queries(hb, hbtext, open_fixture(hb, hbtext))
    for n in ("", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13"):
        f = fixtures / f"editor_unknown{n}.goose"
        ftext = f.read_text(encoding="utf-8")
        queries(f, ftext, open_fixture(f, ftext))
    qf = fixtures / "editor_quickfixes.goose"
    qftext = qf.read_text(encoding="utf-8")
    queries(qf, qftext, open_fixture(qf, qftext))

    # Cross-file `let` -> `var` quick fix + applying the edit clears the error.
    with tempfile.TemporaryDirectory() as qdir:
        qroot = Path(qdir)
        lib_p, app_p = qroot / "qf_lib.goose", qroot / "qf_app.goose"
        lib_src = "let shared_count = 1;\n"
        app_src = "import qf_lib;\nfn main() {\n    shared_count = 2;\n    print(shared_count);\n}\n"
        lib_p.write_text(lib_src, encoding="utf-8")
        app_p.write_text(app_src, encoding="utf-8")
        lib_uri, app_uri = uri_of(lib_p), uri_of(app_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": lib_uri, "languageId": "goose", "version": 1,
                                                              "text": lib_src}}, request=False)
        client.send("textDocument/didOpen", {"textDocument": {"uri": app_uri, "languageId": "goose", "version": 1,
                                                              "text": app_src}}, request=False)
        adiags = client.diagnostics_for(app_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": app_uri}, "range": adiags[0]["range"],
            "context": {"diagnostics": adiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Change `let` to `var`" and a.get("isPreferred")), None)
        if not act:
            fail("cross-file let -> var quick fix missing", got)
        changes = act["edit"]["changes"]
        ledits = changes.get(lib_uri, changes.get(lib_uri.lower(), []))
        if len(ledits) != 1 or ledits[0]["range"] != {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 3}} \
                or ledits[0]["newText"] != "var":
            fail("cross-file let -> var edit wrong", act)
        new_lib = "var" + lib_src[3:]
        client.send("textDocument/didChange", {"textDocument": {"uri": lib_uri, "version": 2},
                                               "contentChanges": [{"text": new_lib}]}, request=False)
        client.diagnostics_for(app_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": app_uri}}, request=False)
        client.send("textDocument/didClose", {"textDocument": {"uri": lib_uri}}, request=False)

        # Relative-reference pool declared as `let` -> `var`, plus applying the edit clears the error.
        pool_p = qroot / "qf_pool.goose"
        pool_src = "root struct PoolState { items: i32[>..] = [] }\nlet pool_state = PoolState {};\ntype Link = i32&<u32 in pool_state.items>;\nfn main() {}\n"
        pool_p.write_text(pool_src, encoding="utf-8")
        pool_uri = uri_of(pool_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": pool_uri, "languageId": "goose", "version": 1,
                                                              "text": pool_src}}, request=False)
        pdiags = client.diagnostics_for(pool_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": pool_uri}, "range": pdiags[0]["range"],
            "context": {"diagnostics": pdiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Change `let` to `var`" and a.get("isPreferred")), None)
        if not act:
            fail("pool let -> var quick fix missing", got)
        pedits = act["edit"]["changes"].get(pool_uri, act["edit"]["changes"].get(pool_uri.lower(), []))
        if len(pedits) != 1 or pedits[0]["range"] != {"start": {"line": 1, "character": 0}, "end": {"line": 1, "character": 3}} \
                or pedits[0]["newText"] != "var":
            fail("pool let -> var edit wrong", act)
        new_pool = pool_src.replace("let pool_state", "var pool_state", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": pool_uri, "version": 2},
                                               "contentChanges": [{"text": new_pool}]}, request=False)
        client.diagnostics_for(pool_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": pool_uri}}, request=False)

        # Module-qualified relative-reference pool (`mod::pool_state.items`) declared
        # as `let` in another file -> `var`, plus applying the edit clears the error.
        pmod_p, papp_p = qroot / "qf_pool_mod.goose", qroot / "qf_pool_app.goose"
        pmod_src = "namespace qf_pool_mod;\nroot struct PoolState { items: i32[>..] = [] }\nlet pool_state = PoolState {};\n"
        papp_src = "import qf_pool_mod;\ntype Link = i32&<u32 in qf_pool_mod::pool_state.items>;\nfn main() {}\n"
        pmod_p.write_text(pmod_src, encoding="utf-8")
        papp_p.write_text(papp_src, encoding="utf-8")
        pmod_uri, papp_uri = uri_of(pmod_p), uri_of(papp_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": pmod_uri, "languageId": "goose", "version": 1,
                                                              "text": pmod_src}}, request=False)
        client.send("textDocument/didOpen", {"textDocument": {"uri": papp_uri, "languageId": "goose", "version": 1,
                                                              "text": papp_src}}, request=False)
        padiags = client.diagnostics_for(papp_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": papp_uri}, "range": padiags[0]["range"],
            "context": {"diagnostics": padiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Change `let` to `var`" and a.get("isPreferred")), None)
        if not act:
            fail("module-qualified pool let -> var quick fix missing", got)
        pmedits = act["edit"]["changes"].get(pmod_uri, act["edit"]["changes"].get(pmod_uri.lower(), []))
        if len(pmedits) != 1 or pmedits[0]["range"] != {"start": {"line": 2, "character": 0}, "end": {"line": 2, "character": 3}} \
                or pmedits[0]["newText"] != "var":
            fail("module-qualified pool let -> var edit wrong", act)
        new_pmod = pmod_src.replace("let pool_state", "var pool_state", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": pmod_uri, "version": 2},
                                               "contentChanges": [{"text": new_pmod}]}, request=False)
        client.diagnostics_for(papp_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": papp_uri}}, request=False)
        client.send("textDocument/didClose", {"textDocument": {"uri": pmod_uri}}, request=False)

        # Nested mutable field inside a `let` field (§4.4): applying `&p` clears the error.
        nested_p = qroot / "qf_nested_let.goose"
        nested_src = (
            "struct Inner { id: i64 }\n"
            "struct Outer { let inner: Inner }\n"
            "fn main() {\n"
            "    var ps: Outer[>..] = [Outer { inner: Inner { id: 1 } }];\n"
            "    for p in ps { p.inner.id = 2; }\n"
            "}\n"
        )
        nested_p.write_text(nested_src, encoding="utf-8")
        nested_uri = uri_of(nested_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": nested_uri, "languageId": "goose", "version": 1,
                                                              "text": nested_src}}, request=False)
        ndiags = client.diagnostics_for(nested_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": nested_uri}, "range": ndiags[0]["range"],
            "context": {"diagnostics": ndiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Bind `p` by reference (`&p`)" and a.get("isPreferred")), None)
        if not act:
            fail("nested let-intermediate &p quick fix missing", got)
        nedits = act["edit"]["changes"].get(nested_uri, act["edit"]["changes"].get(nested_uri.lower(), []))
        if len(nedits) != 1 or nedits[0]["range"] != {"start": {"line": 4, "character": 8}, "end": {"line": 4, "character": 8}} \
                or nedits[0]["newText"] != "&":
            fail("nested let-intermediate &p edit wrong", act)
        new_nested = nested_src.replace("for p in ps", "for &p in ps", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": nested_uri, "version": 2},
                                               "contentChanges": [{"text": new_nested}]}, request=False)
        client.diagnostics_for(nested_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": nested_uri}}, request=False)

        # Self-relative match payload: arm-body-anchored diagnostic across lines
        # produces `&c`, and applying `&c` clears the error.
        rel_p = qroot / "qf_match_relref.goose"
        rel_src = (
            "enum Rel { Nil, Cons { v: i64, next: Rel..&<u32>? } }\n"
            "fn main() {\n"
            "    var ss: Rel..[>..] = [];\n"
            "    let s0 .= ss.push(Rel.Nil);\n"
            "    let s1 .= ss.push(Rel.Cons { v: 1, next: s0 });\n"
            "    match s1 {\n"
            "        Cons c =>\n"
            "            print(c.v),\n"
            "        Nil => {},\n"
            "    }\n"
            "}\n"
        )
        rel_p.write_text(rel_src, encoding="utf-8")
        rel_uri = uri_of(rel_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": rel_uri, "languageId": "goose", "version": 1,
                                                              "text": rel_src}}, request=False)
        rdiags = client.diagnostics_for(rel_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": rel_uri}, "range": rdiags[0]["range"],
            "context": {"diagnostics": [rdiags[0]], "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Bind `c` by reference (`&c`)" and a.get("isPreferred")), None)
        if not act:
            fail("self-relative match payload &c quick fix missing", got)
        redits = act["edit"]["changes"].get(rel_uri, act["edit"]["changes"].get(rel_uri.lower(), []))
        if len(redits) != 1 or redits[0]["range"] != {"start": {"line": 6, "character": 13}, "end": {"line": 6, "character": 13}} \
                or redits[0]["newText"] != "&":
            fail("self-relative match payload &c edit wrong", act)
        new_rel = rel_src.replace("Cons c =>", "Cons &c =>", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": rel_uri, "version": 2},
                                               "contentChanges": [{"text": new_rel}]}, request=False)
        client.diagnostics_for(rel_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": rel_uri}}, request=False)

        # Library `let` binding (stdlib/math.goose): must offer no edit to stdlib.
        math_p = qroot / "qf_stdlib_pi.goose"
        math_src = "import math;\nfn main() { PI = 3.0; print(PI); }\n"
        math_p.write_text(math_src, encoding="utf-8")
        math_uri = uri_of(math_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": math_uri, "languageId": "goose", "version": 1,
                                                              "text": math_src}}, request=False)
        mdiags = client.diagnostics_for(math_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": math_uri}, "range": mdiags[0]["range"],
            "context": {"diagnostics": mdiags, "only": ["quickfix"]}})
        if any(a.get("kind") == "quickfix" for a in got or []):
            fail("stdlib PI = 3.0 must not offer a quick fix editing stdlib", got)
        client.send("textDocument/didClose", {"textDocument": {"uri": math_uri}}, request=False)

        # `const for` body writing a `let` local -> `Change `let` to `var``, clearing the error.
        cf_p = qroot / "qf_const_for_let.goose"
        cf_src = "fn main() {\n    let total = 0;\n    const for <C> in [1, 2, 3] { total += C; }\n    print(total);\n}\n"
        cf_p.write_text(cf_src, encoding="utf-8")
        cf_uri = uri_of(cf_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": cf_uri, "languageId": "goose", "version": 1,
                                                              "text": cf_src}}, request=False)
        cfdiags = client.diagnostics_for(cf_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": cf_uri}, "range": cfdiags[0]["range"],
            "context": {"diagnostics": cfdiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Change `let` to `var`" and a.get("isPreferred")), None)
        if not act:
            fail("const for let -> var quick fix missing", got)
        cfedits = act["edit"]["changes"].get(cf_uri, act["edit"]["changes"].get(cf_uri.lower(), []))
        if len(cfedits) != 1 or cfedits[0]["range"] != {"start": {"line": 1, "character": 4}, "end": {"line": 1, "character": 7}} \
                or cfedits[0]["newText"] != "var":
            fail("const for let -> var edit wrong", act)
        new_cf = cf_src.replace("let total", "var total", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": cf_uri, "version": 2},
                                               "contentChanges": [{"text": new_cf}]}, request=False)
        client.diagnostics_for(cf_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": cf_uri}}, request=False)

        # `const rs: Pt&[1] = [a]; for r in rs { r.x = 2; }` -> `&r`, clearing the error.
        cr_p = qroot / "qf_const_ref_array.goose"
        cr_src = (
            "struct Pt { x: i64, y: i64 }\n"
            "fn main() {\n"
            "    var a = Pt { x: 1, y: 2 };\n"
            "    const rs: Pt&[1] = [a];\n"
            "    for r in rs { r.x = 2; }\n"
            "}\n"
        )
        cr_p.write_text(cr_src, encoding="utf-8")
        cr_uri = uri_of(cr_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": cr_uri, "languageId": "goose", "version": 1,
                                                              "text": cr_src}}, request=False)
        crdiags = client.diagnostics_for(cr_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": cr_uri}, "range": crdiags[0]["range"],
            "context": {"diagnostics": crdiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Bind `r` by reference (`&r`)" and a.get("isPreferred")), None)
        if not act:
            fail("const Pt&[1] &r quick fix missing", got)
        credits = act["edit"]["changes"].get(cr_uri, act["edit"]["changes"].get(cr_uri.lower(), []))
        if len(credits) != 1 or credits[0]["range"] != {"start": {"line": 4, "character": 8}, "end": {"line": 4, "character": 8}} \
                or credits[0]["newText"] != "&":
            fail("const Pt&[1] &r edit wrong", act)
        new_cr = cr_src.replace("for r in rs", "for &r in rs", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": cr_uri, "version": 2},
                                               "contentChanges": [{"text": new_cr}]}, request=False)
        client.diagnostics_for(cr_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": cr_uri}}, request=False)

        # `for x in xs { p.to_bytes(x); }` -> `&x`, clearing the error.
        tb_p = qroot / "qf_to_bytes.goose"
        tb_src = (
            "struct Pt { x: i64, y: i64 }\n"
            "fn main() {\n"
            "    var p = [Pt { x: 1, y: 2 }];\n"
            "    var xs: u8[..16][>..] = [];\n"
            "    for x in xs { p.to_bytes(x); }\n"
            "}\n"
        )
        tb_p.write_text(tb_src, encoding="utf-8")
        tb_uri = uri_of(tb_p)
        client.send("textDocument/didOpen", {"textDocument": {"uri": tb_uri, "languageId": "goose", "version": 1,
                                                              "text": tb_src}}, request=False)
        tbdiags = client.diagnostics_for(tb_uri, lambda d: len(d) > 0)
        got = client.request("textDocument/codeAction", {
            "textDocument": {"uri": tb_uri}, "range": tbdiags[0]["range"],
            "context": {"diagnostics": tbdiags, "only": ["quickfix"]}})
        act = next((a for a in got or [] if a["title"] == "Bind `x` by reference (`&x`)" and a.get("isPreferred")), None)
        if not act:
            fail("to_bytes &x quick fix missing", got)
        tbedits = act["edit"]["changes"].get(tb_uri, act["edit"]["changes"].get(tb_uri.lower(), []))
        if len(tbedits) != 1 or tbedits[0]["range"] != {"start": {"line": 4, "character": 8}, "end": {"line": 4, "character": 8}} \
                or tbedits[0]["newText"] != "&":
            fail("to_bytes &x edit wrong", act)
        new_tb = tb_src.replace("for x in xs", "for &x in xs", 1)
        client.send("textDocument/didChange", {"textDocument": {"uri": tb_uri, "version": 2},
                                               "contentChanges": [{"text": new_tb}]}, request=False)
        client.diagnostics_for(tb_uri, lambda d: len(d) == 0)
        client.send("textDocument/didClose", {"textDocument": {"uri": tb_uri}}, request=False)

    nowhere = {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 0}}
    got = client.request("textDocument/codeAction", {**doc, "range": nowhere,
                                                    "context": {"diagnostics": [], "only": ["source.fixAll"]}})
    fixall = [a for a in got or [] if a["kind"] == "source.fixAll.goose"]
    if len(fixall) != 1 or len(fixall[0]["edit"]["changes"][uri]) != 2:
        fail("fix-all of the redundant &s", got)
    got = client.request("textDocument/codeAction", {**doc, "range": nowhere,
                                                    "context": {"diagnostics": [], "only": ["refactor"]}})
    if got:
        fail("code actions of a kind not offered", got)

    # Two functions unformatted: a range over the second changes only its
    # lines, a keystroke on a line only that line.
    unformatted = "fn a()  ->  i64 {\n  return   1;\n}\n\nfn b()  ->  i64 {\n  return   2;\n}\n"
    path = fixtures / "editor_unformatted.goose"
    furi = uri_of(path)
    client.send("textDocument/didOpen", {"textDocument": {"uri": furi, "languageId": "goose", "version": 1,
                                                          "text": unformatted}}, request=False)
    client.diagnostics_for(furi)
    fdoc = {"textDocument": {"uri": furi}, "options": {"tabSize": 4, "insertSpaces": True}}
    lines_of = lambda edits: sorted({l for e in edits for l in range(e["range"]["start"]["line"], e["range"]["end"]["line"])})
    got = client.request("textDocument/rangeFormatting", {**fdoc, "range": {
        "start": {"line": 4, "character": 0}, "end": {"line": 7, "character": 0}}})
    if lines_of(got or []) != [4, 5] or "fn b() -> i64 {" not in got[0]["newText"]:
        fail("range formatting", got)
    got = client.request("textDocument/onTypeFormatting", {**fdoc, "position": {"line": 1, "character": 13}, "ch": ";"})
    if lines_of(got or []) != [1] or got[0]["newText"] != "    return 1;\n":
        fail("on-type formatting", got)
    got = client.request("textDocument/rangeFormatting", {**fdoc, "range": {
        "start": {"line": 2, "character": 0}, "end": {"line": 4, "character": 0}}})
    if got != []:
        fail("range formatting of formatted lines", got)
    client.send("textDocument/didClose", {"textDocument": {"uri": furi}}, request=False)

    # The same document with \r\n line endings: every formatting edit keeps
    # them, for the whole document, a range and a keystroke alike, so the
    # result never mixes line endings.
    crlf = unformatted.replace("\n", "\r\n")
    path = fixtures / "editor_unformatted_crlf.goose"
    curi = uri_of(path)
    client.send("textDocument/didOpen", {"textDocument": {"uri": curi, "languageId": "goose", "version": 1,
                                                          "text": crlf}}, request=False)
    client.diagnostics_for(curi)
    cdoc = {"textDocument": {"uri": curi}, "options": {"tabSize": 4, "insertSpaces": True}}

    def apply(text, edits):
        starts = [0] + [i + 1 for i, ch in enumerate(text) if ch == "\n"]
        off = lambda p: starts[p["line"]] + p["character"]
        for e in sorted(edits, key=lambda e: (e["range"]["start"]["line"], e["range"]["start"]["character"]),
                        reverse=True):
            text = text[:off(e["range"]["start"])] + e["newText"] + text[off(e["range"]["end"]):]
        return text
    for what, method, extra in (
            ("whole", "textDocument/formatting", {}),
            ("range", "textDocument/rangeFormatting",
             {"range": {"start": {"line": 4, "character": 0}, "end": {"line": 7, "character": 0}}}),
            ("keystroke", "textDocument/onTypeFormatting", {"position": {"line": 1, "character": 13}, "ch": ";"})):
        got = client.request(method, {**cdoc, **extra}) or []
        after = apply(crlf, got)
        if not got or "\n" in after.replace("\r\n", ""):
            fail(f"{what} formatting of a \\r\\n document", {"edits": got, "after": after})
    after = apply(crlf, client.request("textDocument/rangeFormatting", {**cdoc, "range": {
        "start": {"line": 4, "character": 0}, "end": {"line": 7, "character": 0}}}))
    if "fn b() -> i64 {\r\n    return 2;\r\n}" not in after or "fn a()  ->  i64 {\r\n  return   1;" not in after:
        fail("range formatting of a \\r\\n document changes only its range", after)
    client.send("textDocument/didClose", {"textDocument": {"uri": curi}}, request=False)

    # A range next to lines the formatter would join or drop (the blank
    # lines it collapses): only the range's own line changes. A document
    # with no final newline: a range on the line before the last leaves the
    # last alone. Positions past the end, or negative, are no crash: past
    # the end is the end; a range wholly before the start has no edits.
    for text, rng, want in (
            ("fn main() {\n  let a = 1;\n\n\n\n      let b = 2;\n        let c = 3;\n    print(a, b, c);\n}\n",
             ((5, 0), (6, 0)), {5: "    let b = 2;\n"}),
            ("fn main() {\n  let a = 1;\n  print(a);\n}", ((1, 0), (2, 0)), {1: "    let a = 1;\n"}),
            ("fn main() {\n  let a = 1;\n    print(a);\n}\n", ((0, 0), (2147483647, 5)), {1: "    let a = 1;\n"}),
            ("fn main() {\n  let a = 1;\n    print(a);\n}\n", ((-5, 0), (-1, 0)), {})):
        path = fixtures / "editor_unformatted_edge.goose"
        euri = uri_of(path)
        client.send("textDocument/didOpen", {"textDocument": {"uri": euri, "languageId": "goose", "version": 1,
                                                              "text": text}}, request=False)
        client.diagnostics_for(euri)
        edoc = {"textDocument": {"uri": euri}, "options": {"tabSize": 4, "insertSpaces": True}}
        got = client.request("textDocument/rangeFormatting", {**edoc, "range": {
            "start": {"line": rng[0][0], "character": rng[0][1]}, "end": {"line": rng[1][0], "character": rng[1][1]}}},
            raw=True)
        edits = got.get("result") or []
        have = {e["range"]["start"]["line"]: e["newText"] for e in edits}
        if "error" in got or have != want or any(e["range"]["end"]["line"] != e["range"]["start"]["line"] + 1
                                                 for e in edits):
            fail(f"range formatting of {rng} in {text!r}", got)
        if rng[0][0] >= 0:
            got = client.request("textDocument/onTypeFormatting", {**edoc, "position": {
                "line": rng[0][0], "character": rng[0][1]}, "ch": ";"}, raw=True)
            have = {e["range"]["start"]["line"]: e["newText"] for e in got.get("result") or []}
            if "error" in got or any(l != rng[0][0] for l in have):
                fail(f"on-type formatting on line {rng[0][0]} of {text!r}", got)
        got = client.request("textDocument/onTypeFormatting", {**edoc, "position": {"line": -3, "character": 0},
                                                               "ch": ";"}, raw=True)
        if "error" in got or got.get("result"):
            fail("on-type formatting at a negative line", got)
        client.send("textDocument/didClose", {"textDocument": {"uri": euri}}, request=False)
        client.diagnostics_for(euri)



def check_buffer_imports(exe, base):
    """Unsaved modules take the same import precedence as saved ones."""
    base = Path(base).resolve()
    for case, name in (("plain", "buffer_module"), ("local", "math"), ("blessed", "gfx"),
                       ("stdlib", "math"), ("empty", "math"), ("package", "buffer_pkg")):
        directory = base / case
        directory.mkdir(parents=True, exist_ok=True)
        root = directory / "main.goose"
        libdir = directory / "stdlib" if case == "stdlib" else directory
        libdir.mkdir(exist_ok=True)
        module = libdir / f"{name}.goose"
        if module.exists():
            raise RuntimeError(f"buffer import fixture must not exist on disk: {module}")
        options = {"entryFiles": [str(root)]}
        if case == "stdlib":
            options["stdlib"] = str(libdir)
        declaration = f"namespace {name};\nfn buffered_value() -> i64 {{ 42 }}\n"
        text = f"import {name};\nfn main() {{ let value = {name}::buffered_value(); }}\n"
        if case == "empty":
            declaration = ""
            text = f"import {name};\nfn main() {{}}\n"
        if case == "package":
            package = directory / "package"
            package.mkdir(exist_ok=True)
            (package / f"{name}.goose").write_text(declaration, encoding="utf-8")
            text = f'import {name} from "./package";\nimport {name};\nfn main() {{}}\n'
        client = Client(exe, directory)
        try:
            client.request("initialize", {"capabilities": {}, "initializationOptions": options})
            client.send("initialized", {}, request=False)
            for path, body in ((module, declaration), (root, text)):
                client.send("textDocument/didOpen", {"textDocument": {
                    "uri": uri_of(path), "languageId": "goose", "version": 1, "text": body}}, request=False)
            doc = {"textDocument": {"uri": uri_of(root)}}
            target = client.request("textDocument/definition", {**doc, "position": {"line": 0, "character": 7}})
            errors = [d for d in client.published.get(uri_of(root).lower(), []) if d.get("severity") == 1]
            if case == "package":
                if not any("is both a file of this package" in d["message"] for d in errors):
                    raise RuntimeError(f"unsaved package conflict was not diagnosed: {errors}")
            elif errors or not target or target["uri"].lower() != uri_of(module).lower():
                raise RuntimeError(f"{case} buffer import: errors={errors}, definition={target}")
        finally:
            client.request("shutdown", None)
            client.send("exit", request=False)
            code = client.p.wait(timeout=30)
            if code != 0:
                raise RuntimeError(f"buffer import server exited with {code}:\n{tc.decode(client.p.stderr.read())}")


def check_import_completion(exe, base):
    """Module completion in `import` directives: the modules of the standard
    library (as the configured directory holds them), the file's package, its
    relative directory and the packages the root declared; filtering by the
    typed prefix, the edit that replaces it, incomplete directives, files that
    cannot be named by an import, missing package directories, and changes to
    the files and buffers the modules come from."""
    base = Path(base).resolve()
    if base.exists():
        shutil.rmtree(base)
    project = base / "project"
    project.mkdir(parents=True)
    (project / "sub").mkdir()
    (project / "sub" / "graphics").mkdir()
    (project / "bad-dir").mkdir()
    deps = project / "deps"
    deps.mkdir()
    other = project / "other"
    other.mkdir()
    extra_dir = base / "project_extra"
    extra_dir.mkdir()
    stdlib = base / "stdlib"
    stdlib.mkdir()
    (stdlib / "custom_only.goose").write_text("fn custom_only() -> i64 { 1 }\n", encoding="utf-8")
    main = project / "main.goose"
    main.write_text("fn main() {}\n", encoding="utf-8")
    (project / "helper.goose").write_text("fn helper() -> i64 { 1 }\n", encoding="utf-8")
    (project / "sub" / "nested.goose").write_text("fn nested() -> i64 { 1 }\n", encoding="utf-8")
    (project / "sub" / "graphics" / "renderer.goose").write_text(
        "fn renderer() -> i64 { 1 }\n", encoding="utf-8")
    (project / "MixedCase.goose").write_text("fn mixed() -> i64 { 1 }\n", encoding="utf-8")
    for name in ("bad-name", "2bad", "fn"):
        (project / f"{name}.goose").write_text("fn invalid() -> i64 { 1 }\n", encoding="utf-8")
    (project / "bad-dir" / "module.goose").write_text("fn invalid() -> i64 { 1 }\n", encoding="utf-8")
    (deps / "tool.goose").write_text("fn tool() -> i64 { 1 }\n", encoding="utf-8")
    (deps / "util.goose").write_text("fn util() -> i64 { 1 }\n", encoding="utf-8")
    (other / "other.goose").write_text("fn other() -> i64 { 1 }\n", encoding="utf-8")
    (other / "util.goose").write_text("fn util() -> i64 { 1 }\n", encoding="utf-8")
    (extra_dir / "leak.goose").write_text("fn leak() -> i64 { 1 }\n", encoding="utf-8")
    spaced = base / "проект с пробелами"
    spaced.mkdir()
    (spaced / "spaced_main.goose").write_text("fn main() {}\n", encoding="utf-8")
    (spaced / "spaced_helper.goose").write_text("fn helper() -> i64 { 1 }\n", encoding="utf-8")
    buffer = project / "buffer_only.goose"
    added = project / "added.goose"
    client = Client(exe, project)
    try:
        client.request("initialize", {
            "capabilities": {},
            "initializationOptions": {"entryFiles": [str(main)], "stdlib": str(stdlib)}})
        client.send("initialized", {}, request=False)
        uri = uri_of(main)
        version = [0]
        opened = [False]

        def ask(text, line, character=None):
            if character is None:
                character = len(text.splitlines()[line])
            if not opened[0]:
                client.send("textDocument/didOpen", {"textDocument": {
                    "uri": uri, "languageId": "goose", "version": 1, "text": text}}, request=False)
                opened[0] = True
            else:
                version[0] += 1
                client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version[0]},
                                                       "contentChanges": [{"text": text}]}, request=False)
            got = client.request("textDocument/completion", {
                "textDocument": {"uri": uri}, "position": {"line": line, "character": character}})
            return {item["label"]: item for item in got["items"]}

        def apply_edit(text, item):
            """The text with a completion's textEdit applied, one line only."""
            edit = item["textEdit"]
            rng = edit["range"]
            if rng["start"]["line"] != rng["end"]["line"]:
                raise RuntimeError(f"module completion edit spans lines: {item}")
            lines = text.split("\n")
            line = lines[rng["start"]["line"]]
            lines[rng["start"]["line"]] = (line[:rng["start"]["character"]] + edit["newText"] +
                                            line[rng["end"]["character"]:])
            return "\n".join(lines)

        # Empty input: the standard library, the configured stdlib directory's
        # modules, the local modules and the nested ones; no file an import
        # cannot name, and not the importing file itself.
        items = ask("import \nfn main() {}\n", 0, 7)
        for name in ("std", "json", "custom_only", "helper", "sub.nested", "sub.graphics.renderer",
                     "MixedCase"):
            if name not in items:
                raise RuntimeError(f"module completion after `import ` lacks {name}: {sorted(items)}")
        for name in ("bad-name", "2bad", "fn", "bad-dir.module", "main", "leak", "_extra.leak"):
            if name in items:
                raise RuntimeError(f"module completion after `import ` offers {name}: {sorted(items)}")
        if items["std"].get("kind") != 9 or "standard library" not in items["std"].get("detail", ""):
            raise RuntimeError(f"the std item is not a module of the standard library: {items['std']}")

        # Filtering, ignoring case, and the edit that replaces the typed name.
        for typed in ("js", "JS"):
            items = ask(f"import {typed}", 0, len(f"import {typed}"))
            if set(items) != {"json"}:
                raise RuntimeError(f"module completion after `import {typed}` is not just json: {sorted(items)}")
        item = items["json"]
        if item.get("textEdit", {}).get("range") != {
                "start": {"line": 0, "character": 7}, "end": {"line": 0, "character": 9}}:
            raise RuntimeError(f"json completion replaces the wrong range: {item}")
        if apply_edit("import JS", item) != "import json":
            raise RuntimeError(f"json completion does not replace the typed name: {item}")
        items = ask("import st;", 0, 9)
        if "std" not in items:
            raise RuntimeError(f"module completion before `;` lacks std: {sorted(items)}")
        if apply_edit("import st;", items["std"]) != "import std;":
            raise RuntimeError(f"std completion does not replace the typed name of `import st;`: {items['std']}")
        items = ask("import sub.\nfn main() {}\n", 0, 11)
        if set(items) != {"sub.nested", "sub.graphics.renderer"}:
            raise RuntimeError(f"module completion after `import sub.` is wrong: {sorted(items)}")
        # The spelling of a module that exists in another case inserts the
        # file's own case, which is the one the language's import resolves.
        items = ask("import mixed", 0, len("import mixed"))
        if set(items) != {"MixedCase"}:
            raise RuntimeError(f"case-insensitive module completion after `import mixed` is wrong: {sorted(items)}")
        if apply_edit("import mixed", items["MixedCase"]) != "import MixedCase":
            raise RuntimeError(f"the case-insensitive match does not insert the module's case: {items['MixedCase']}")
        # The suggestion is only a filter: the language still resolves the
        # name as written, so `import mixed;` does not find MixedCase.goose.
        text = "import mixed;\nfn main() {}\n"
        items = ask(text, 0, len("import mixed"))
        if "MixedCase" not in items:
            raise RuntimeError(f"module completion before `;` lost MixedCase: {sorted(items)}")
        diags = client.diagnostics_for(uri, lambda ds: any(
            d.get("severity") == 1 and "cannot find the module mixed" in d.get("message", "") for d in ds))
        if not any("cannot find the module mixed" in d.get("message", "") for d in diags):
            raise RuntimeError(f"`import mixed;` unexpectedly resolved to MixedCase.goose: {diags}")
        # The cursor in the middle of a name still replaces the whole name.
        items = ask("import jso", 0, 8)
        if set(items) != {"json"}:
            raise RuntimeError(f"module completion in the middle of `import jso` is wrong: {sorted(items)}")
        if apply_edit("import jso", items["json"]) != "import json":
            raise RuntimeError(f"completion in the middle of a name does not replace the whole name: {items['json']}")

        # Relative imports name the importing file's directory, with the dot.
        items = ask("import .\nfn main() {}\n", 0, 8)
        for name in (".helper", ".sub.nested", ".sub.graphics.renderer"):
            if name not in items:
                raise RuntimeError(f"relative module completion after `import .` lacks {name}: {sorted(items)}")
        for name in ("helper", "custom_only", ".main"):
            if name in items:
                raise RuntimeError(f"relative module completion offers {name}: {sorted(items)}")
        items = ask("import .he", 0, len("import .he"))
        if set(items) != {".helper"}:
            raise RuntimeError(f"relative module completion after `import .he` is not just .helper: {sorted(items)}")
        if apply_edit("import .he", items[".helper"]) != "import .helper":
            raise RuntimeError(f"relative module completion does not replace the typed name: {items['.helper']}")

        # Incomplete directives, and the declarations after them, are still
        # import context; the name is filtered and the edit is on that line.
        for text, line, character, want in (
                ("import \nfn main() {}\n", 0, 7, "std"),
                ("import \nfn main() {}\n", 0, 6, "std"),
                ("import st\nfn main() {}\n", 0, 9, "std"),
                ("import sub.\nfn main() {}\n", 0, 11, "sub.nested"),
                ("import sub.graphics.\nfn main() {}\n", 0, len("import sub.graphics."),
                 "sub.graphics.renderer")):
            items = ask(text, line, character)
            if want not in items:
                raise RuntimeError(f"incomplete import completion lacks {want}: {sorted(items)}")
        items = ask("import ", 0, 7)
        if not items or "std" not in items:
            raise RuntimeError(f"module completion at the end of an unfinished import is empty: {sorted(items)}")

        # Declared packages: their entry and their modules, alongside the
        # local modules of the program the root declares them for.
        text = 'import tool from "./deps";\nimport other from "./other";\nimport \nfn main() {}\n'
        items = ask(text, 2, 7)
        for name in ("tool", "tool.util", "other", "other.util", "helper"):
            if name not in items:
                raise RuntimeError(f"package module completion lacks {name}: {sorted(items)}")
        if "package tool" not in items["tool"].get("detail", ""):
            raise RuntimeError(f"the tool item is not the declared package's entry: {items['tool']}")

        # Several imports in one file: the one at the cursor is filtered and
        # edited, not its neighbour.
        text = "import he\nimport js\nfn main() {}\n"
        items = ask(text, 0, len("import he"))
        if "helper" not in items or "json" in items:
            raise RuntimeError(f"the first of two imports is not the one completed: {sorted(items)}")
        items = ask(text, 1, len("import js"))
        if set(items) != {"json"}:
            raise RuntimeError(f"the second of two imports is not the one completed: {sorted(items)}")
        if apply_edit("import he\nimport js", items["json"]) != "import he\nimport json":
            raise RuntimeError(f"completing the second import edits the wrong line: {items['json']}")

        # A missing package directory does not stop the modules that are there.
        text = 'import missing from "./does-not-exist";\nimport \nfn main() {}\n'
        items = ask(text, 1, 7)
        for name in ("std", "helper"):
            if name not in items:
                raise RuntimeError(f"completion with a missing package directory lacks {name}: {sorted(items)}")

        # Outside an import name, including a comment and a keyword in a
        # function, no module is offered, and the ordinary names still are.
        text = "import std;\nfn main() {\n    let value = 1;\n    let x = va\n}\n"
        items = ask(text, 3, len(text.splitlines()[3]))
        if "value" not in items:
            raise RuntimeError(f"ordinary completion after an import no longer offers value: {sorted(items)}")
        for name in ("std", "json", "helper", "custom_only"):
            if name in items:
                raise RuntimeError(f"completion outside an import offers the module {name}: {sorted(items)}")
        comment = "// import \nfn main() {}\n"
        items = ask(comment, 0, len(comment.splitlines()[0]))
        for name in ("std", "json", "helper"):
            if name in items:
                raise RuntimeError(f"completion in a comment offers the module {name}: {sorted(items)}")
        inside = "fn main() {\n    import \n}\n"
        items = ask(inside, 1, len(inside.splitlines()[1]))
        for name in ("std", "json", "helper"):
            if name in items:
                raise RuntimeError(f"completion of an import inside a function offers {name}: {sorted(items)}")

        # Watched-file changes and open buffers update the modules offered,
        # without an analysis of the buffer asking for them.
        items = ask("import \nfn main() {}\n", 0, 7)
        if "added" in items:
            raise RuntimeError("module completion offers a file before it exists")
        added.write_text("fn added() -> i64 { 1 }\n", encoding="utf-8")
        client.send("workspace/didChangeWatchedFiles", {"changes": [
            {"uri": uri_of(added), "type": 1}]}, request=False)
        items = ask("import \nfn main() {}\n", 0, 7)
        if "added" not in items:
            raise RuntimeError(f"module completion did not learn the new file: {sorted(items)}")
        added.unlink()
        client.send("workspace/didChangeWatchedFiles", {"changes": [
            {"uri": uri_of(added), "type": 3}]}, request=False)
        items = ask("import \nfn main() {}\n", 0, 7)
        if "added" in items:
            raise RuntimeError(f"module completion kept the deleted file: {sorted(items)}")
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri_of(buffer), "languageId": "goose", "version": 1,
            "text": "fn buffered() -> i64 { 1 }\n"}}, request=False)
        items = ask("import \nfn main() {}\n", 0, 7)
        if "buffer_only" not in items:
            raise RuntimeError(f"module completion lacks the open unsaved module: {sorted(items)}")
        client.send("textDocument/didChange", {"textDocument": {
            "uri": uri_of(buffer), "version": 2},
            "contentChanges": [{"text": "fn buffered() -> i64 { 2 }\n"}]}, request=False)
        items = ask("import \nfn main() {}\n", 0, 7)
        if "buffer_only" not in items:
            raise RuntimeError(f"module completion lost the changed open buffer: {sorted(items)}")
        client.send("textDocument/didClose", {"textDocument": {"uri": uri_of(buffer)}}, request=False)
        items = ask("import \nfn main() {}\n", 0, 7)
        if "buffer_only" in items:
            raise RuntimeError(f"module completion kept the closed unsaved module: {sorted(items)}")

        # A buffer in a sibling directory with the same prefix is not under
        # the importing file's package.
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri_of(extra_dir / "leak.goose"), "languageId": "goose", "version": 1,
            "text": "fn leak() -> i64 { 1 }\n"}}, request=False)
        items = ask("import \nfn main() {}\n", 0, 7)
        if "leak" in items or "_extra.leak" in items:
            raise RuntimeError(f"module completion offers a buffer from a sibling directory: {sorted(items)}")

        # A project path with spaces and non-ASCII characters still resolves
        # its modules.
        spaced_main = spaced / "spaced_main.goose"
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri_of(spaced_main), "languageId": "goose", "version": 1,
            "text": "import \n"}}, request=False)
        got = client.request("textDocument/completion", {
            "textDocument": {"uri": uri_of(spaced_main)},
            "position": {"line": 0, "character": 7}})
        labels = {item["label"] for item in got["items"]}
        if "spaced_helper" not in labels:
            raise RuntimeError(f"module completion in a path with spaces and Unicode lacks its module: {sorted(labels)}")
    finally:
        client.request("shutdown", None)
        client.send("exit", request=False)
        code = client.p.wait(timeout=30)
        if code != 0:
            raise RuntimeError(f"module completion server exited with {code}:\n{tc.decode(client.p.stderr.read())}")

    # A nested directory that cannot be read is skipped while its readable
    # siblings still contribute, and the incomplete scan is not cached: once
    # access returns the module appears without a watched-file notification.
    if hasattr(os, "geteuid") and os.geteuid() != 0:
        locked_base = base / "locked"
        locked_base.mkdir()
        locked_main = locked_base / "main.goose"
        locked_main.write_text("fn main() {}\n", encoding="utf-8")
        (locked_base / "visible.goose").write_text("fn visible() -> i64 { 1 }\n", encoding="utf-8")
        locked = locked_base / "secret"
        locked.mkdir()
        (locked / "hidden.goose").write_text("fn hidden() -> i64 { 1 }\n", encoding="utf-8")
        locked.chmod(0)
        client = Client(exe, locked_base)
        try:
            client.request("initialize", {
                "capabilities": {},
                "initializationOptions": {"entryFiles": [str(locked_main)]}})
            client.send("initialized", {}, request=False)
            uri = uri_of(locked_main)
            client.send("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "goose", "version": 1, "text": "import \n"}}, request=False)

            def locked_completion():
                got = client.request("textDocument/completion", {
                    "textDocument": {"uri": uri}, "position": {"line": 0, "character": 7}})
                return {item["label"] for item in got["items"]}

            labels = locked_completion()
            if "visible" not in labels:
                raise RuntimeError(f"an unreadable nested directory lost the readable module: {sorted(labels)}")
            if "secret.hidden" in labels:
                raise RuntimeError(f"an unreadable nested directory still offered its module: {sorted(labels)}")
            locked.chmod(0o755)
            labels = locked_completion()
            if "secret.hidden" not in labels:
                raise RuntimeError(f"an incomplete module scan was cached: {sorted(labels)}")
        finally:
            locked.chmod(0o755)
            client.request("shutdown", None)
            client.send("exit", request=False)
            code = client.p.wait(timeout=30)
            if code != 0:
                raise RuntimeError(f"unreadable-directory server exited with {code}:\n{tc.decode(client.p.stderr.read())}")

    # A standard library directory that does not exist is simply empty; the
    # completion still answers from the directories that are there.
    empty = base / "empty"
    empty.mkdir()
    root = empty / "main.goose"
    root.write_text("import \n", encoding="utf-8")
    client = Client(exe, empty)
    try:
        client.request("initialize", {
            "capabilities": {},
            "initializationOptions": {"entryFiles": [str(root)],
                                      "stdlib": str(base / "no-such-stdlib")}})
        client.send("initialized", {}, request=False)
        uri = uri_of(root)
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "goose", "version": 1, "text": "import \n"}}, request=False)
        got = client.request("textDocument/completion", {
            "textDocument": {"uri": uri}, "position": {"line": 0, "character": 7}})
        labels = {item["label"] for item in got["items"]}
        if "std" not in labels:
            raise RuntimeError(f"completion with a missing stdlib directory lost the fallback modules: {sorted(labels)}")
    finally:
        client.request("shutdown", None)
        client.send("exit", request=False)
        code = client.p.wait(timeout=30)
        if code != 0:
            raise RuntimeError(f"missing-stdlib server exited with {code}:\n{tc.decode(client.p.stderr.read())}")


def check_position_encodings(exe, fixtures, fail):
    """Position encodings (docs/design/language_server.md §10): a client
    offering UTF-8 gets byte columns, and one that does not, UTF-16 units,
    in what it asks and in what it is told. Each client opens
    encodings.goose, whose names follow characters that differ in the two."""
    path = fixtures / "encodings.goose"
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines()
    uri = uri_of(path)
    doc = {"textDocument": {"uri": uri}}

    def line_of(needle):
        """The 1-based line holding needle."""
        return next(i + 1 for i, line in enumerate(lines) if needle in line)

    for offered, want in ((None, "utf-16"), (["utf-16"], "utf-16"), (["utf-32"], "utf-16"),
                          (["utf-8", "utf-16"], "utf-8"), (["utf-32", "utf-16", "utf-8"], "utf-8")):
        what = f"offering {offered}"

        def col(line, needle, nth=0):
            """needle's 0-based column on the 1-based line, in the encoding."""
            at = -1
            for _ in range(nth + 1):
                at = lines[line - 1].index(needle, at + 1)
            prefix = lines[line - 1][:at]
            return len(prefix.encode()) if want == "utf-8" else len(prefix.encode("utf-16-le")) // 2

        def pos(line, needle, nth=0):
            return {"line": line - 1, "character": col(line, needle, nth)}

        caps = {} if offered is None else {"general": {"positionEncodings": offered}}
        client = Client(exe, fixtures)
        init = client.request("initialize", {"processId": None, "rootUri": uri_of(fixtures), "capabilities": caps,
                                             "initializationOptions": {"entryFiles": [str(path)]}})
        got = init["capabilities"].get("positionEncoding")
        if got != want:
            fail(f"{what}: the position encoding is not {want}", init["capabilities"])
        client.send("initialized", {}, request=False)
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "goose", "version": 1, "text": text}}, request=False)
        diags = client.diagnostics_for(uri, lambda d: len(d) > 0)

        # The error at `missing`, after é and 🦆 on its line.
        bad = line_of("missing")
        errors = [d for d in diags if d["severity"] == 1]
        if (len(errors) != 1 or errors[0]["range"]["start"] != pos(bad, "missing") or
                errors[0]["range"]["end"] != {"line": bad - 1, "character": col(bad, "missing") + len("missing")}):
            fail(f"{what}: the error is not at `missing` in {want} columns", diags)

        # A use after 🦆🦆, and its declaration after é∑🦆: the position
        # asked is read in the encoding, and the place answered written in it.
        decl, use = line_of("let total"), line_of("print(")
        got = client.request("textDocument/definition", {**doc, "position": pos(use, "total")})
        if not got or got["range"]["start"] != pos(decl, "total"):
            fail(f"{what}: the definition of total is not at {decl}:{col(decl, 'total')}", got)
        got = client.request("textDocument/hover", {**doc, "position": pos(use, "total")})
        if not got or "total" not in got["contents"]["value"]:
            fail(f"{what}: no hover of total", got)
        got = client.request("textDocument/references", {**doc, "position": pos(decl, "total"),
                                                         "context": {"includeDeclaration": True}})
        if sorted((r["range"]["start"]["line"], r["range"]["start"]["character"]) for r in got or []) != \
                sorted([(decl - 1, col(decl, "total")), (use - 1, col(use, "total"))]):
            fail(f"{what}: the references of total", got)

        # Semantic tokens: total's at its use starts where it does in the
        # encoding and is five units long in both.
        got = client.request("textDocument/semanticTokens/full", doc)
        data, tokens, line, char = got["data"], {}, 0, 0
        for i in range(0, len(data), 5):
            dline, dchar, length = data[i:i + 3]
            line += dline
            char = char + dchar if dline == 0 else dchar
            tokens[(line, char)] = length
        if tokens.get((use - 1, col(use, "total"))) != len("total"):
            fail(f"{what}: no five-unit token for total at {use}:{col(use, 'total')}", tokens)

        # A UTF-8 column inside 🦆 is taken back to the duck's start, which
        # holds no name; in UTF-16 the same number is a column of its own.
        if want == "utf-8":
            inside = {"line": use - 1, "character": col(use, "🦆") + 2}
            got = client.request("textDocument/hover", {**doc, "position": inside})
            if got:
                fail(f"{what}: a hover inside 🦆", got)

        client.request("shutdown", None)
        client.send("exit", request=False)
        code = client.p.wait(timeout=30)
        if code != 0:
            raise RuntimeError(f"goose lsp exited with {code}:\n{tc.decode(client.p.stderr.read())}")
