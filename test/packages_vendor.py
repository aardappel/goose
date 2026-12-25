"""Export a local Git package and build it on a simulated disconnected machine."""
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path


def check_vendoring(exe, base, *, cc, jit):
    git = shutil.which("git")
    if not git:
        return "no git on PATH"
    exe = str(Path(exe).resolve())

    def run(argv, cwd, env, *, error=None):
        r = subprocess.run(argv, cwd=cwd, env=env, capture_output=True, text=True,
                           errors="replace", timeout=120)
        text = r.stdout + r.stderr
        if (r.returncode != 0 if error is None else r.returncode == 0 or error not in text):
            raise RuntimeError(f"{argv} (exit {r.returncode}, expected {error or 'success'}):\n{text}")
        return r.stdout.strip()

    with tempfile.TemporaryDirectory(prefix="vendor-", dir=base) as tmp:
        root = Path(tmp).resolve()
        source, sub, project = (root / n for n in ("upstream", "submodule", "project"))
        for d in (source, sub, project):
            d.mkdir()
        home = root / "warm"
        env = dict(os.environ, GOOSE_HOME=str(home), GIT_ALLOW_PROTOCOL="file")
        def vcs(repo, *args):
            return run([git, "-c", "user.name=Goose", "-c", "user.email=goose@example.com",
                        "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", *args], repo, env)
        def goose(*args, env=env, cwd=project, error=None):
            return run([exe, *map(str, args)], cwd, env, error=error)

        vcs(sub, "init", "-q")
        (sub / "answer.c").write_text("int vendored_answer(void) { return 42; }\n")
        (sub / "license text").write_bytes(b"binary\x00\xff")
        vcs(sub, "add", ".")
        vcs(sub, "commit", "-qm", "Record native library")
        vcs(source, "init", "-q")
        vcs(source, "submodule", "add", "-q", sub.as_uri(), "native")
        (source / "dep.goose").write_text(
            'namespace dep;\nextern fn answer() -> i32 = "vendored_answer";\n')
        (source / "dep.build").write_text('c_sources = ["native/answer.c"];\n')
        try:
            (source / "credit").symlink_to("native/license text")
            links = True
        except OSError:   # Windows without symbolic-link permission.
            links = False
        vcs(source, "add", ".")
        vcs(source, "commit", "-qm", "Record package")
        commit = vcs(source, "rev-parse", "HEAD")
        vcs(source, "tag", "v1")
        url = source.as_uri()
        (project / "local").mkdir()
        (project / "local" / "local.goose").write_text(
            f'namespace local;\nimport dep from "{url}@v1";\nfn result() -> i32 {{ dep::answer() }}\n')
        main = project / "app.goose"
        main.write_text(f'import dep from "{url}@v1";\nimport local from "./local";\n'
                        'fn main() { print(local::result()); }\n')

        bundle = project / "vendor"
        goose("vendor", main, "--offline", error="--offline")
        if bundle.exists():
            raise RuntimeError("failed resolution left a vendor directory")
        goose("fetch", main)
        cached, = (home / "pkg").rglob("dep.goose")
        (cached.parent / "private.txt").write_text("untracked")
        goose("vendor", main, "--offline")
        m = bundle / "goose-vendor.json"
        manifest = {"version": 1, "packages": [{"name": "dep", "url": url, "ref": "v1", "commit": commit}]}
        if json.loads(m.read_bytes()) != manifest:
            raise RuntimeError(f"unexpected vendor manifest: {m.read_text()}")
        if (list(bundle.rglob(".git")) or (bundle / "local").exists() or
                (bundle / "dep/private.txt").exists() or
                (bundle / "dep/native/license text").read_bytes() != b"binary\x00\xff"):
            raise RuntimeError("incorrect vendor tree")
        if links and not (bundle / "dep/credit").is_symlink():
            raise RuntimeError("vendor silently replaced a symbolic link")
        goose("vendor", main, "-o", cached.parent / "export", error="outside the Git package cache")
        # A first fetch must not populate an entire private Git cache inside
        # what appears to be a portable export.
        enclosing = project / "enclosing"
        goose("vendor", main, "-o", enclosing,
              env=dict(env, GOOSE_HOME=str(enclosing / "home")), error="must not contain")
        if enclosing.exists():
            raise RuntimeError("created a vendor directory enclosing the Git package cache")
        goose("vendor", main, "-o", bundle, error="cannot create new vendor directory")
        goose("vendor", main, "--update", "--offline", error="--update")
        # A dirty cached checkout is neither silently recorded nor left in a partial bundle.
        cached.write_text(cached.read_text() + "// local edit\n")
        goose("vendor", main, "--offline", "-o", "partial", error="modified checkout")
        if (project / "partial").exists():
            raise RuntimeError("failed export left a partial vendor directory")

        vcs(cached.parent, "restore", "dep.goose")

        # A clean checkout can still be the wrong revision for an immutable
        # pin. Do not claim that it satisfies the original declaration.
        pinned = project / "pinned.goose"
        pinned.write_text(f'import dep from "{url}@{commit}";\n')
        goose("fetch", pinned)
        pinfile, = (home / "pkg").rglob(commit[:12] + "/dep.goose")
        vcs(source, "commit", "--allow-empty", "-qm", "Another clean revision")
        second = vcs(source, "rev-parse", "HEAD")
        vcs(pinfile.parent, "fetch", "-q", "--depth", "1", url, second)
        vcs(pinfile.parent, "checkout", "-q", "--detach", "FETCH_HEAD")
        goose("vendor", pinned, "--offline", "-o", "wrong-pin", error="does not match its commit pin")
        if (project / "wrong-pin").exists():
            raise RuntimeError("failed commit pin validation left a partial export")
        if links:
            (source / "credit").unlink()
            (source / "credit").symlink_to("../outside")
            vcs(source, "add", "credit")
            vcs(source, "commit", "-qm", "Test an unrelocatable link")
            vcs(source, "tag", "v-bad")
            bad = project / "bad.goose"
            bad.write_text(main.read_text().replace("@v1", "@v-bad"))
            goose("vendor", bad, "-o", "bad-link", error="must resolve inside")
            if (project / "bad-link").exists():
                raise RuntimeError("failed link validation left a partial export")

        # A package may accidentally import an untracked file in a warm cache.
        # The export must resolve the runnable snapshot, not the original tree.
        (source / "dep.goose").write_text("namespace dep;\nimport .forgotten;\n")
        if links:
            (source / "credit").unlink()
        vcs(source, "add", "-A")
        vcs(source, "commit", "-qm", "Test an untracked dependency")
        vcs(source, "tag", "v-missing")
        missing = project / "missing.goose"
        missing.write_text(f'import dep from "{url}@v-missing";\n')
        goose("fetch", missing, error="forgotten")
        other, = (home / "pkg").rglob("v-missing/dep.goose")
        (other.parent / "forgotten.goose").write_text("namespace dep;\n")
        goose("fetch", missing, "--offline")
        goose("vendor", missing, "--offline", "-o", "missing-output", error="forgotten")
        if (project / "missing-output").exists():
            raise RuntimeError("exported an incomplete package")

        # An implicit blessed alias is a dependency too. Rewrite only the
        # fixture process's Git URL, so this never contacts its real remote.
        gfx = root / "gfx-upstream"
        gfx.mkdir()
        vcs(gfx, "init", "-q")
        (gfx / "gfx.goose").write_text("namespace gfx;\n")
        (gfx / "audio.goose").write_text("namespace audio;\nfn answer() -> i64 { 42 }\n")
        vcs(gfx, "add", ".")
        vcs(gfx, "commit", "-qm", "Record blessed alias")
        vcs(gfx, "tag", "v5")
        blessed = project / "sound.goose"
        blessed.write_text("import audio;\nfn main() { print(audio::answer()); }\n")
        gfxurl = "https://github.com/aardappel/goose_gfx"
        gitlocal = dict(env, GIT_CONFIG_COUNT="1",
                        GIT_CONFIG_KEY_0=f"url.{gfx.as_uri()}.insteadOf", GIT_CONFIG_VALUE_0=gfxurl)
        goose("vendor", blessed, "-o", "blessed", env=gitlocal)
        data = json.loads((project / "blessed/goose-vendor.json").read_bytes())
        if [p["name"] for p in data["packages"]] != ["gfx"]:
            raise RuntimeError("blessed alias did not bundle its owning Git package")

        moved = root / "copied project"
        shutil.copytree(project, moved, symlinks=True)
        source.rename(root / "upstream-moved")
        sub.rename(root / "submodule-moved")
        cold = dict(env, GOOSE_HOME=str(root / "cold"), GIT_ALLOW_PROTOCOL="")
        # With no Git or compiler on PATH, check and doc must still resolve the
        # package graph. An empty cache alone would not detect calls to Git.
        nobin = root / "empty-path"
        nobin.mkdir()
        isolated = dict(cold, PATH=str(nobin))
        def offline(*args, env=isolated, error=None):
            return goose(*args, env=env, cwd=moved, error=error)
        args = ["app.goose", "--vendor-dir", "vendor"]
        offline("check", *args)
        offline("check", "sound.goose", "--vendor-dir", "blessed")
        offline("-o", "app.c", "--depfile", "app.d", *args)
        if "goose-vendor.json" not in (moved / "app.d").read_text():
            raise RuntimeError("depfile did not track the vendor manifest")
        offline("doc", *args)
        offline("fetch", *args)
        offline("check", "--offline", "app.goose", error="not fetched")
        if cc:
            binary = moved / ("app.exe" if os.name == "nt" else "app")
            offline("build", *args, "-o", binary, env=cold)
            if run([str(binary)], moved, cold) != "42":
                raise RuntimeError("vendored native binary returned the wrong answer")
            if jit and offline("run", *args, env=cold) != "42":
                raise RuntimeError("vendored native JIT returned the wrong answer")
        if (Path(cold["GOOSE_HOME"]) / "pkg").exists():
            raise RuntimeError("consumer created a Git package cache")

        # The original checkout is still warm. Selecting the bundle must
        # never fall back to it for a missing or differently sourced package.
        m = moved / "vendor/goose-vendor.json"
        rows = manifest["packages"]
        high = dict(rows[0], ref=commit.upper())
        (moved / "pinned.goose").write_text(f'import dep from "{url}@{commit.upper()}";\n')
        m.write_text(json.dumps(dict(manifest, packages=[high])))
        offline("check", "pinned.goose", "--vendor-dir", "vendor")
        m.write_text(json.dumps(dict(manifest, packages=[dict(high, commit=second)])))
        offline("check", "pinned.goose", "--vendor-dir", "vendor", error="does not match its commit pin")
        for changed, error in [([], "missing"), ([dict(rows[0], ref="v2")], "not"),
                               ([dict(rows[0], url=url + ".git")], "not"),
                               (rows * 2, "duplicate")]:
            m.write_text(json.dumps(dict(manifest, packages=changed)))
            offline("check", *args, env=env, error=error)
        m.write_text("{")
        offline("check", *args, error="malformed JSON")
        m.unlink()
        offline("check", *args, error="cannot read vendor manifest")
    return None
