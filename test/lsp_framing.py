"""Real LSP exchanges using alternate header casing and split pipe writes."""
import json
from pathlib import Path
import subprocess
import tempfile

from lsp_protocol import uri_of


def check_lsp_framing(exe, base):
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="lsp-framing-", dir=base) as tmp:
        root = Path(tmp)
        source = root / "framing.goose"
        source.write_text("fn disk() {}\nfn main() {}\n", encoding="utf-8")
        uri = uri_of(source)
        text = "fn answer() -> i64 { 42 }\nfn main() { print(answer()); }\n"
        messages = [
            {"id": 1, "method": "initialize", "params": {"capabilities": {},
             "clientInfo": {"name": "KeEp-🪿"},
             "initializationOptions": {"entryFiles": [str(source)]}}},
            {"method": "initialized", "params": {}},
            {"method": "textDocument/didOpen", "params": {"textDocument": {
                "uri": uri, "languageId": "goose", "version": 1, "text": text}}},
            {"id": "HoVeR-🪿", "method": "textDocument/hover", "params": {
                "textDocument": {"uri": uri}, "position": {
                    "line": 1, "character": text.splitlines()[1].index("answer")}}},
            {"id": 3, "method": "shutdown"},
            {"method": "exit"},
        ]
        names = ("Content-Length", "content-length", "CONTENT-LENGTH", "CoNtEnT-LeNgTh")
        for name in (*names, "alternating"):
            for chunk in (None, 7):
                framed = b""
                for i, message in enumerate(messages):
                    body = json.dumps({"jsonrpc": "2.0", **message}, ensure_ascii=False).encode("utf-8")
                    header = names[i % len(names)] if name == "alternating" else name
                    framed += (f"X-Trace: Content-Length: 1\r\n{header}: {len(body)}\r\n"
                               "Content-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n").encode() + body
                p = subprocess.Popen([exe, "lsp"], cwd=root, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
                try:
                    if chunk is None:
                        out, err = p.communicate(framed, timeout=30)
                    else:
                        for at in range(0, len(framed), chunk):
                            p.stdin.write(framed[at:at + chunk])
                        p.stdin.close()
                        p.stdin = None
                        out, err = p.communicate(timeout=30)
                    replies = {}
                    while out:
                        headers, sep, rest = out.partition(b"\r\n\r\n")
                        if not sep:
                            raise RuntimeError(f"lsp framing: incomplete reply: {out!r}")
                        fields = dict(line.split(b":", 1) for line in headers.split(b"\r\n"))
                        length = int(fields[b"Content-Length"])
                        reply = json.loads(rest[:length])
                        if "id" in reply:
                            replies[reply["id"]] = reply
                        out = rest[length:]
                    hover = replies.get("HoVeR-🪿", {}).get("result")
                    if (p.returncode or set(replies) != {1, "HoVeR-🪿", 3} or
                            "error" in replies[1] or not hover or
                            "fn answer() -> i64" not in hover.get("contents", {}).get("value", "") or
                            replies[3].get("result", "missing") is not None):
                        raise RuntimeError(f"lsp framing: {name}, chunk={chunk}: exit {p.returncode}, "
                                           f"replies {replies!r}, stderr {err!r}")
                except BrokenPipeError as e:
                    raise RuntimeError(f"lsp framing: {name}: server closed its input") from e
                finally:
                    if p.poll() is None:
                        p.kill()
                    p.communicate()
