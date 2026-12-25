"""Packages from git sources (docs/design/packages.md §4.6), offline: a bare
repository this runner makes, declared by its file:// URL at a tag and at a
commit, fetched into GOOSE_HOME (which run_tests.py points under build/),
fetched again by `goose fetch --update` after the tag moved, rejected under
`--offline` until fetched, and a library requiring the package at another ref
than the root declares. Concurrent fetches share a cold cache, including a
submodule and an abandoned checkout. A .. in a repository's path stays in the
cache's pkg/."""
import os
import shutil
import subprocess
from pathlib import Path

import toolchain as tc


def check_git_packages(exe, base, *, jit):
    """Returns why it was skipped, or None when every check passed; raises
    RuntimeError on a failure."""
    git = shutil.which("git")
    if not git:
        return "no git on PATH"
    home = os.environ.get("GOOSE_HOME")
    if not home:
        return "GOOSE_HOME not set"

    def rmtree(path):
        # A git checkout holds read-only files, which Windows will not
        # delete until they are writable.
        if not path.exists():
            return
        for p in path.rglob("*"):
            try:
                p.chmod(0o777)
            except OSError:
                pass
        shutil.rmtree(path)

    base = (Path(base) / "git-packages").resolve()
    rmtree(base)
    # What an earlier run left in the cache, so that this one fetches.
    for cached in (Path(home) / "pkg").glob("gitpkg-*"):
        rmtree(cached)
    for cached in (Path(home) / "pkg").glob("mylib-*"):
        rmtree(cached)
    work = base / "work"
    work.mkdir(parents=True)

    def run_git(*args, cwd=work):
        r = subprocess.run([git, "-c", "user.name=goose", "-c", "user.email=goose@example.com",
                            "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", *args],
                           cwd=cwd, capture_output=True, text=True, errors="replace")
        if r.returncode != 0:
            raise RuntimeError(f"git {' '.join(args)} failed:\n{r.stdout}{r.stderr}")
        return r.stdout.strip()

    def entry(code):
        tc.write_text(work / "gitpkg.goose",
                      "namespace gitpkg;\nimport .sub.helper;\n"
                      f"fn code() -> i64 {{ helper() + {code} }}\n")

    sub = base / "subrepo"
    sub.mkdir()
    tc.write_text(sub / "helper.goose", "namespace gitpkg;\nfn helper() -> i64 { 0 }\n")
    run_git("init", "-q", "-b", "main", ".", cwd=sub)
    run_git("add", ".", cwd=sub)
    run_git("commit", "-q", "-m", "submodule", cwd=sub)

    entry(5)
    run_git("init", "-q", "-b", "main", ".")
    run_git("-c", "protocol.file.allow=always", "submodule", "add", "-q", sub.as_uri(), "sub")
    run_git("add", ".")
    run_git("commit", "-q", "-m", "one")
    run_git("tag", "v1")
    entry(6)
    run_git("commit", "-q", "-am", "two")
    run_git("tag", "v2")
    run_git("tag", "feature/x", "v1")
    run_git("tag", "feature_x", "v2")
    run_git("tag", "release.tmp", "v1")
    run_git("tag", "release", "v2")
    second = run_git("rev-parse", "HEAD")
    bare = base / "gitpkg.git"
    run_git("clone", "-q", "--bare", str(work), str(bare))
    # Fetching one commit by its hash is what GitHub allows; a bare
    # repository of our own has to be told to.
    run_git("config", "uploadpack.allowAnySHA1InWant", "true", cwd=bare)
    url = "file:///" + bare.as_posix().lstrip("/")

    def program(name, lines):
        path = base / f"{name}.goose"
        tc.write_text(path, "\n".join(lines) + "\n")
        return path

    use_tag = program("use_tag", [f'import gitpkg from "{url}@v1";',
                                  "fn main() { print(gitpkg::code()); }"])
    use_hash = program("use_hash", [f'import gitpkg from "{url}@{second}";',
                                    "fn main() { print(gitpkg::code()); }"])
    lib = base / "lib"
    lib.mkdir()
    tc.write_text(lib / "lib.goose",
                  f'namespace lib;\nimport gitpkg from "{url}@v2";\n'
                  "fn code() -> i64 { gitpkg::code() }\n")
    use_lib = program("use_lib", ['import lib from "./lib";',
                                  f'import gitpkg from "{url}@v1";',
                                  "fn main() { print(lib::code()); }"])

    # These repositories and their submodule are local; allow Git's file
    # transport only in these test processes, without changing user config.
    env = dict(os.environ, GIT_ALLOW_PROTOCOL="file")

    def goose(*args):
        r = subprocess.run([exe, *args], cwd=base, env=env, capture_output=True, timeout=60)
        out, err = tc.decode(r.stdout), tc.decode(r.stderr)
        if r.returncode != 0 or tc.sanitizer_failure(err):
            raise RuntimeError(f"goose {' '.join(str(a) for a in args)} "
                               f"(exit {r.returncode}):\n{out}{err}")
        return out, err

    def concurrent_fetch(path):
        workers = []
        outputs = []
        try:
            for _ in range(8):
                workers.append(subprocess.Popen([exe, "fetch", path], cwd=base, env=env,
                                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
            for worker in workers:
                output, _ = worker.communicate(timeout=60)
                output = tc.decode(output)
                outputs.append(output)
                if worker.returncode != 0 or tc.sanitizer_failure(output):
                    raise RuntimeError(f"concurrent fetch {path.name} "
                                       f"(exit {worker.returncode}):\n{output}")
        finally:
            for worker in workers:
                if worker.poll() is None:
                    worker.kill()
                worker.communicate()
        fetches = sum(output.count("fetching the package gitpkg") for output in outputs)
        if fetches != 1:
            raise RuntimeError(f"concurrent fetch {path.name}: fetched {fetches} times, not once")

    def expect(path, want, warning=None):
        """The program prints `want` under the JIT, or typechecks where
        there is none; `warning` is a text its compile must warn with."""
        if jit:
            out, err = goose("run", path)
            if out.strip() != want:
                raise RuntimeError(f"{path.name} printed {out!r}, not {want!r}\n{err}")
        else:
            out, err = goose("check", path)
        if warning and warning not in err:
            raise RuntimeError(f"{path.name}: no warning with {warning!r} in:\n{err}")
        if not warning and "warning:" in err:
            raise RuntimeError(f"{path.name}: unexpected warning:\n{err}")

    # Under --offline nothing is fetched: a package not in the cache is an
    # error at its import, naming goose fetch; a fetched one is used.
    offline = subprocess.run([exe, "check", "--offline", use_tag], cwd=base, env=env,
                             capture_output=True, timeout=60)
    err = tc.decode(offline.stderr)
    if (offline.returncode != 1 or "use_tag.goose:1: error: the package gitpkg from" not in err
            or "is not fetched" not in err or "`goose fetch` fetches it" not in err or
            tc.sanitizer_failure(err)):
        raise RuntimeError(f"expected --offline to reject the unfetched package "
                           f"(exit {offline.returncode}):\n{err}")
    if list((Path(home) / "pkg").glob("gitpkg-*")):
        raise RuntimeError("--offline fetched the package")
    dry = subprocess.run([exe, "build", "--dry-run", use_tag], cwd=base, env=env,
                         capture_output=True, timeout=60)
    if (dry.returncode != 1 or "is not fetched" not in tc.decode(dry.stderr) or
            any((Path(home) / "pkg").glob("gitpkg-*"))):
        raise RuntimeError(f"dry run of an unfetched package: {tc.decode(dry.stderr)}")
    concurrent_fetch(use_tag)
    expect(use_tag, "5")
    goose("check", "--offline", use_tag)
    # Simulate an interrupted commit fetch. Only the lock holder may clean
    # this up, and the waiting processes must use its completed checkout.
    caches = list((Path(home) / "pkg").glob("gitpkg-*/v1"))
    if len(caches) != 1:
        raise RuntimeError(f"expected one cached v1 checkout, found {caches}")
    stale = caches[0].parent / f"{second[:12]}.tmp"
    stale.mkdir()
    tc.write_text(stale / "unfinished", "interrupted fetch\n")
    concurrent_fetch(use_hash)
    if stale.exists():
        raise RuntimeError("commit fetch left its temporary checkout behind")
    expect(use_hash, "6")
    expect(use_lib, "5", warning="declares at v1")
    # A checkout must be distinct from other refs and their temporary directories.
    probes = []
    for ref, want in (("feature/x", "5"), ("feature_x", "6"),
                      ("release.tmp", "5"), ("release", "6")):
        probe = program(f"ref_{len(probes)}", [f'import gitpkg from "{url}@{ref}";',
                                               "fn main() { print(gitpkg::code()); }"])
        probes.append(probe)
        concurrent_fetch(probe)
        expect(probe, want)
    for probe in probes:
        goose("check", "--offline", probe)
    # A failed clone must release the lock and leave the ref retryable.
    use_retry = program("use_retry", [f'import gitpkg from "{url}@retry";',
                                      "fn main() { print(gitpkg::code()); }"])
    failed = subprocess.run([exe, "fetch", use_retry], cwd=base, env=env,
                            capture_output=True, timeout=60)
    err = tc.decode(failed.stderr)
    if (failed.returncode != 1 or "cannot fetch the package gitpkg" not in err or
            tc.sanitizer_failure(err)):
        raise RuntimeError(f"expected a failed package fetch (exit {failed.returncode}):\n{err}")
    if any((caches[0].parent / name).exists() for name in ("retry", "retry.tmp")):
        raise RuntimeError("failed fetch left a checkout behind")
    run_git("tag", "retry", "HEAD", cwd=bare)
    concurrent_fetch(use_retry)
    expect(use_retry, "6")
    # A . or .. in a repository's path does not move its checkout out of
    # pkg/: GIT_ALLOW_PROTOCOL refuses the https fetch, after the lock beside
    # the checkout is taken.
    escaped = Path(home) / "gitpkg-escape.lock"
    escaped.unlink(missing_ok=True)
    use_escape = program("use_escape", [
        'import gitpkg from "https://host.invalid/../..@gitpkg-escape";', "fn main() {}"])
    failed = subprocess.run([exe, "fetch", use_escape], cwd=base, env=env,
                            capture_output=True, timeout=60)
    err = tc.decode(failed.stderr)
    if failed.returncode != 1 or "cannot fetch the package gitpkg" not in err:
        raise RuntimeError(f"expected a failed package fetch (exit {failed.returncode}):\n{err}")
    if escaped.exists():
        raise RuntimeError(f"a .. in the repository's path placed its checkout at {escaped}")
    # The tag moves; the cached checkout stays until --update.
    run_git("tag", "-f", "v1", "HEAD")
    run_git("fetch", "-q", "--tags", "--force", str(work), cwd=bare)
    expect(use_tag, "5")
    out, err = goose("fetch", "--update", use_tag)
    if "updating the package gitpkg" not in err:
        raise RuntimeError(f"goose fetch --update did not report the update:\n{out}{err}")
    expect(use_tag, "6")

    # An initialized submodule's URL is cached in .git/config. Move its
    # repo and record a commit only the new repo can serve.
    moved_sub = base / "moved-subrepo"
    run_git("clone", "-q", str(sub), str(moved_sub))
    tc.write_text(moved_sub / "helper.goose", "namespace gitpkg;\nfn helper() -> i64 { 7 }\n")
    run_git("commit", "-q", "-am", "new submodule revision", cwd=moved_sub)
    moved_commit = run_git("rev-parse", "HEAD", cwd=moved_sub)
    run_git("submodule", "set-url", "sub", moved_sub.as_uri())
    run_git("-c", "protocol.file.allow=always", "submodule", "update", "-q", "--remote", "sub")
    run_git("add", ".gitmodules", "sub")
    run_git("commit", "-q", "-m", "move submodule")
    run_git("tag", "-f", "v1", "HEAD")
    run_git("fetch", "-q", "--tags", "--force", str(work), cwd=bare)
    expect(use_tag, "6")
    goose("fetch", "--update", use_tag)
    if run_git("rev-parse", "HEAD", cwd=caches[0] / "sub") != moved_commit:
        raise RuntimeError("the updated package did not check out the moved submodule commit")
    expect(use_tag, "13")
    goose("check", "--offline", use_tag)

    # A fetched package's deprecated calls are its authors' to change; a
    # pinned version builds without warnings the importing program cannot fix.
    mylib_source = base / "mylib-source"
    mylib_source.mkdir()
    tc.write_text(mylib_source / "mylib.goose",
                  "namespace mylib;\nimport std;\n"
                  "fn code() -> i64 { var d = [0]; copy_into(d, [7]); return d[0]; }\n")
    run_git("init", "-q", "-b", "main", ".", cwd=mylib_source)
    run_git("add", ".", cwd=mylib_source)
    run_git("commit", "-q", "-m", "mylib", cwd=mylib_source)
    run_git("tag", "v1", cwd=mylib_source)
    mylib_bare = base / "mylib.git"
    run_git("clone", "-q", "--bare", str(mylib_source), str(mylib_bare))
    mylib_url = "file:///" + mylib_bare.as_posix().lstrip("/")
    use_mylib = program("use_mylib", [f'import mylib from "{mylib_url}@v1";',
                                       "fn main() { print(mylib::code()); }"])
    expect(use_mylib, "7")
    return None
