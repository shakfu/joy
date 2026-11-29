# TODO

## Critical

## High

## Medium

- [ ] **include in joy_eval_string** - An included file is read after the rest of the string: the string is in the pushback, which `getch` reads first. Documented in `joy.h`; `joy_load_stdlib` and `joy_eval_file` are not affected.

- [x] **let scope is dynamic** - `let`, `match` and `cases` bindings overwrote the global symbol table entry until the body returned (`symbol.c:251`, `combinators.c:404`). Called definitions saw them: with `DEFINE ff == vv 1 +.`, `5 [vv] [ff] let` gave 6. A quotation that escaped the body lost the binding: `5 [vv] [[vv]] let i` pushed nothing, since `undeferror` is off by default (`interp.c:359`). Done: all three now substitute values into the body (lexical scope); see `doc/dev/lexical-let.md`.

- [ ] **Warnings bypass on_error** - `warning: overwriting inbuilt` and `warning: empty compound definition` (`symbol.c:133, 198`), the shell-command warning (`scan.c:97`) and `exec_term`'s bad-node message (`interp.c:349`) write to stderr directly.

- [ ] **Binary output through write_string** - `write_string` takes a C string, so `fwrite` to `stdout` under a callback stops at the first NUL byte (`iolib.c` `joy_fwrite`). A length-taking callback would fix it; it changes `JoyIO`.

- [ ] **LSP positions** - Columns are bytes, sent and received unchanged (`diagnostics.c:29`, `document.c:131, 242`). There is no `positionEncoding` negotiation, so non-ASCII lines are off.

- [ ] **Tree-sitter grammar** - Diverges from `scan.c`:
  - Unknown escapes: `scan.c` keeps the character; the grammar gives ERROR.

  - Numeric escapes: `scan.c` reads 3 decimal digits; the grammar expects 1-3 octal.

  - `1.5e3`: `scan.c` reads a float; the grammar reads float then symbol `e3`. The grammar also rejects `1e3`, which `scan.c` reads as a float.

  - Hex integers: `scan.c` accepts them (`strtoll` base 0); the grammar does not.

  - `END` ends a definition in `scan.c:17`; the grammar reports MISSING ".".

  - `[IN]`: the grammar accepts it; the runtime rejects it.

- [ ] **Tree-sitter vendoring** - `tree-sitter-joy/src` and `ext/tree-sitter-joy` are identical copies. `CMakeLists.txt:146` builds only `ext/`, so a regenerated grammar is not used until copied.

- [ ] **CI lint** - The `lint` job in `.github/workflows/cmake.yml` cannot fail: `|| echo`, `continue-on-error`, and stderr to `/dev/null`. It checks only the first 20 files. There is no `.clang-format`, and `src/` does not pass the default style (374 diagnostics in `compiler.c` alone), so making it blocking needs a style file and a reformat. `ext/` and the generated parsers should be excluded.

- [ ] **argv.joy** - Not registered and never run: the runner includes tests from stdin, so `argv 0 at` is not the file name.

- [ ] **lib/ test outputs** - `lib/CMakeLists.txt` writes `jp-joytst`, `laztst`, `grmtst` and 13 others to the build directory at build time. Nothing checks them.

- [ ] **Shell-dependent output** - `tests/test4/scan1.joy` has no `.out`: `$ ls` lists a directory other tests write to, and `$ TECO`'s error differs between macOS `sh` and dash.

- [ ] **HTTP client** - Basic HTTP requests
  - `"https://api.example.com" http-get` -> response

  - `url headers body http-post` -> response

  - Enables web integration

- [ ] **Persistent sessions: Lazy loading** - Load symbols on demand
  - Add `heap` table for chunked storage of large structures

  - Modify symbol lookup: check cache, then SQLite on miss

  - LRU cache eviction when over limit

- [ ] **Futures/async** - Asynchronous computation
  - `[expensive-computation] future` -> future-handle

  - `future-handle await` -> result (blocks until ready)

- [ ] **String interning** - Deduplicate strings
  - Identical strings share storage

  - Faster string comparison (pointer equality)

- [ ] **Persistent sessions: Utilities** - Additional operators
  - `session-keep`, `session-info`, `session-gc`, `session-export`, `session-clone`

## Low

- [ ] **GC stress runtime** - Under `-DJOY_GC_STRESS=ON`, `test2_dict_gc` takes 900 s and `parallel_semantics` 250 s; everything else finishes in seconds. A CI stress job would need a longer timeout or to skip both.

- [ ] **Compare** - Orders `FILE_`/`DICT_` pointers with `<` (`builtin_macros.h:280-289`). UB by C11 6.5.8p5, benign on flat-memory targets; compare via `uintptr_t`.

- [ ] **equal** - `equal_aux` (`comparison.c:34-51`) recurses on depth and list length. Not reproduced in isolation: other paths overflow first at 100k depth.

- [ ] **fopen** - A failed `fopen` pushes a NULL `FILE_` (documented, `io.c:117`). `ISFILE` rejects it, but compiles to nothing under `NCHECK`, so the NULL is dereferenced.

- [ ] **gen_builtins.py** - The regexes at `tools/gen_builtins.py:64, 69` do not skip comments or `#if 0`. No current source triggers it; a match adds an unused prototype, not a builtin. `gen_table.py` not checked.

### Unverified (in CI, not run locally)

- [ ] `JOY_BLAS` build: no BLAS headers on the dev machine.

- [ ] The `JOY_PARALLEL` job now blocks CI. It passes locally with clang and with GCC 16 on macOS, not yet on `ubuntu-latest`.

- [ ] Windows: `run_test.sh` and the session scripts need bash, so the Windows test step is still `continue-on-error`.

### Research Needed

- [ ] **Channels/CSP** - Communicating Sequential Processes
  - `chan` creates channel, `send`/`recv` for message passing

- [ ] **Effect system** - Algebraic effects
  - Track side effects in types

  - Enable effect handlers
