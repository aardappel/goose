model-id: Gemini 4 Neon
effort: high
review-model: external orchestrator maintainer review (exact review model ID not exposed to local worker session)
prompt: Add regex::each_split, regex::format_expand, and template regex::format_replaced to stdlib/regex.goose with docs and tests, and address Maintainer Review #2 polish items.

## Summary

Adds three standard-library regex helpers matching Rust `regex` crate semantics (ASCII byte mode):

- [`stdlib/regex.goose`](stdlib/regex.goose):
  - `regex::each_split<F>(re: Regex&, text: u8[:])` — yields each slice of `text` between matches (keeping empty parts at leading, trailing, adjacent, or zero-width matches), with slices rooted in `text`.
  - `regex::format_expand(out: u8[>..]&, caps: Captures, with: u8[:])` — expands `$$`, `$n`, and `${n}` against `caps` (`$0` = full match; unmatched, out-of-range, overflow, or non-numeric names expand to empty; lone `$` and unclosed `${` are emitted literally in linear time).
  - `regex::format_replaced(out: u8[>..]&, re: Regex&, text: u8[:], with: u8[:])` — replaces every match with expanded `with`, using a capture-free fast path when `with` contains no `$`.
- [`docs/stdlib.md`](docs/stdlib.md):
  - Documented `each_split`, `format_expand`, and the four-argument `format_replaced`, their expansion rules, and capture-skipping behavior.
  - Added a runnable example demonstrating `each_split` and template `format_replaced` with expected output.
- [`test/stdlib/stdlib_regex.goose`](test/stdlib/stdlib_regex.goose) and [`test/expected/stdlib_regex.out`](test/expected/stdlib_regex.out):
  - Added tests covering `each_split` (empty/adjacent/zero-width matches, anchors, word boundaries, malformed regex, slice rooting, early `return`), literal and template `format_replaced`, `format_expand` edge cases (empty/odd slots, many unclosed `${`), and a focused set of multiple replacement templates where invalid or unclosed `${...` constructs are followed by valid replacement references.

## Verification

All checks below ran after the final code/test edits on branch `feat/stdlib-regex-split-replace`:

- `cmake --build build --config Debug --parallel` — **exit 0** (`[100%] Built target goose`)
- `build/goose format --check samples stdlib` — **exit 0**
- `python3 scripts/check_doc_examples.py docs/stdlib.md --line 1951 --run --exe build/goose -v` — **exit 0** (`ok line 1951 (as-is, ran, output as shown)`; `docs/stdlib.md: 1 blocks, 1 checked, 1 run, 0 fragments skipped, 0 failures`)
  - Note: `scripts/check_doc_examples.py` requires a markdown file path argument, and `docs/stdlib.md` contains unmarked API signature blocks, so the newly added runnable block at line 1951 was verified directly alongside the full `docs/reference.md` gate.
- `python3 scripts/check_doc_examples.py docs/reference.md --run --exe build/goose` — **exit 0** (`docs/reference.md: 108 blocks, 104 checked, 82 run, 4 fragments skipped, 0 failures`)
- `python3 test/run_tests.py --exe build/goose --nocgen` — **exit 0** (`all tests passed`; 1858 parse/roundtrip/typecheck, 1080 JIT runs, 2242 typecheck errors + 1 XFAIL, 111 parse errors, 63 driver/diagnostics/LSP, 58 samples, 1 `docs/reference.md`)

## Platforms Exercised and Not Exercised

- **Exercised:**
  - Linux x86_64 (`Ubuntu 24.04.5 LTS`, kernel `7.0.0-1018-gcp`, `g++ 13.3.0`), Debug build, baseline profile, TinyCC in-process JIT backend (`--nocgen`).
- **Not exercised locally:**
  - macOS (`macos-latest`, Apple Clang)
  - Windows (`windows-latest`, MSVC / bundled Clang)
  - Generated C backend runs at `-O0` and `-O2` (skipped via `--nocgen`) and native `goose_in_goose` bootstrap
  - Sanitizer profile (`--profile sanitize`)
  - Optional builtin libraries (`audio`, `gfx`, `physics`, `ui` — not built in) and GPU/Vulkan tests (41 tests and 5 samples skipped)
  - 46 thread/queue/backend JIT tests and 2 threaded samples skipped by the TinyCC JIT backend
  - Tree-sitter CI check and VS Code extension test suite (`vscode/`)

## Fork Remote and Push Status

- Verified remotes via `git remote -v`:
  - `fork`: `https://github.com/Fasky05/goose.git` (fetch/push)
  - `origin`: `https://github.com/Fasky05/goose.git` (fetch/push)
  - `upstream`: `https://github.com/aardappel/goose.git` (fetch/push)
- Base commit: `upstream/master` (`b5b45a59e3d06d27eb496a5c4cc8bcf710f7aac6`)
- Branch: `feat/stdlib-regex-split-replace`
- Working tree: clean (`git status --short` empty after final commit)
- Push / PR creation: committed locally only; `git push`, remote SHA verification, and `gh pr create` are handled by supervisor `git_guard`.
