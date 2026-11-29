# Lexical scope for let

Design options for making `let`, `match` and `cases` bindings lexical.
Status: option A implemented for `let`, `match` and `cases`, on main
since `a7c26ac`. TODO.md: "let scope is dynamic". Both open questions
are closed; see "Resolved questions".

## Dynamic behaviour (before `a7c26ac`)

- Names resolve at read time. `readfactor` (`src/factor.c:85`) turns a
  user name into a symbol table index and a builtin into a function
  pointer.
- `let`, `match` and `cases` bind through `exec_with_bindings`
  (`src/symbol.c:251`). It overwrites the global symbol table entries,
  runs the body, and restores them on exit or error.
- The table writes make it parallel-unsafe (`PARALLEL_UNSAFE`,
  `src/symbol.c:266`). `[[n] [n n *] let] pmap` aborts in the worker and
  replays sequentially (`tests/parallel_semantics.joy:36`).

Two effects follow, verified with `build/joy`:

- Callees see the bindings. With `DEFINE ff == vv 1 +.`,
  `5 [vv] [ff] let` gives 6.
- A quotation that escapes the body loses them. `5 [vv] [[vv]] let i`
  pushes nothing: `undeferror` is off by default (`src/interp.c:359`).

### Example: `5 [vv] [ff] let`

`let` takes `X1 ... Xn [name1 ... namen] [body]`. It pops the n values,
binds each to its name, and runs the body.

| Part | Role |
|-|-|
| `5` | the value |
| `[vv]` | the names: one name, `vv` |
| `[ff]` | the body: call the definition `ff` |

With `DEFINE ff == vv 1 +.`:

1. `5` is pushed.
2. `let` binds `vv` to 5 and pops it.
3. The body runs `ff`.
4. `ff` runs `vv 1 +`. `vv` resolves to 5, so the result is 6.

`ff` is defined outside the body, yet it sees `vv`. Names resolve
wherever the code runs, not where it was defined. Under lexical scope
`vv` is undefined at the definition of `ff`, and the result is not 6.

Python equivalent, with a global for the symbol table entry:

```python
def ff():
    return vv + 1   # vv is a global

vv = 5              # let binds vv
print(ff())         # 6
del vv              # let restores vv on exit
```

### Example: `5 [vv] [[vv]] let i`

The body is `[[vv]]`. Running it pushes the quotation `[vv]` as data;
nothing executes `vv` yet.

1. `5` is pushed.
2. `let` binds `vv` to 5 and pops it.
3. The body pushes `[vv]`.
4. `let` exits and restores `vv`, which was undefined.
5. `i` runs `[vv]`. `vv` is undefined, so it does nothing.

The stack ends empty. With `undeferror` off, step 5 reports no error.
Under lexical scope `[vv]` keeps the binding, and the result is 5.

Python equivalent:

```python
def body():
    return lambda: vv  # quotation refers to global vv

vv = 5                 # let binds vv
q = body()             # body pushes [vv]
del vv                 # let restores vv on exit
q()                    # i: NameError
```

Python raises `NameError` at the last line. Joy pushes nothing and
continues.

## Requirements

Lexical scope here means:

1. A definition called from the body does not see the bindings.
2. A quotation that escapes the body keeps them.

## Options

| | A: substitute values | B: rename to fresh symbols | C: closure node type | D: read-time binding |
|-|-|-|-|-|
| Mechanism | Copy the body, replacing bound names with their values | Rename bound names to fresh symbols (`n#17`), bind those | New node type holding bindings plus body | An `IMMEDIATE` word (`src/factor.c:93`) renames at read time, as `HIDE` does (`src/module.c:105`) |
| Property 1 | yes | yes | yes | yes |
| Property 2 | yes | only if bindings are never removed | yes | partly; values exist only at run time |
| Parallel-safe | yes, no table writes | no | yes | depends on the run-time half |
| Cost per call | copy of the whole body, nested lists included | n table entries, never freed | one node | none at run time |
| Size | about 50 lines in `combinators.c`; node counting can reuse `pattern_nodes` (`pattern.c:236`) | small | 240 `LIST_` uses in 31 files, 41 quotation-check macros, printer, equality, compiler | new syntax; `let` stops being a plain combinator |

### Failure modes

- **A, nested binders.** The copy also rewrites an inner `let`'s name
  list. Test 6 in `tests/test2/let.joy`
  (`10 [num] [20 [num] [num] let] let`) becomes `20 [10] [10] let` and
  fails with "symbols as names". The fix is to skip names rebound by an
  inner literal `[names] [body] let`. It still fails when the names
  list is computed (`[num] dup ...`).
- **A, quoted names become values.** `5 [n] [[n] first] let` returns 5,
  not the symbol `n`. Code that builds code from names changes meaning.
- **B, unbounded table growth.** Without unbinding, 10^6 calls add 10^6
  entries, and nothing frees them. One fresh name per call site instead
  makes recursive activations share it, which is dynamic scope again.
- **C, invasiveness.** Every list operation (`first`, `size`, `concat`,
  `equal`, the printer) must define its behaviour on closures.
  Quotations stop being plain lists.
- **D, late values.** Read time can rename but not bind, so D needs A
  or C underneath. It adds variable syntax to a language that has none.

## Benefits

Measured against the option A prototype (branch
`worktree-lexical-let`). Both failures below are silent. Neither occurs
in `lib/` or `tests/`.

### 1. Returned quotations keep their values

```
DEFINE adder == [k] [[k +]] let.
```

| Input | Dynamic | Lexical |
|-|-|-|
| `10 adder` | `[k +]` | `[10 +]` |
| `3 10 adder i` | error: two parameters needed for `+` | `13` |
| `[1 2 3] 10 adder map` | `[4 5 6]`, no error | `[11 12 13]` |

Joy already builds such quotations with `cons`: `10 [+] cons` gives
`[10 +]` under either scope. This benefit is convenience only.

### 2. Bindings cannot break library code

`let` accepts any user-defined name, library definitions included.
`putln` is `put newline` (`lib/inilib.joy:11`).

```
"x" [newline] [newline putln] let
```

- Dynamic: `putln` calls the bound `newline`. No newline is printed,
  and an extra `"x"` stays on the stack.
- Lexical: prints `"x"` and a newline.

Under dynamic scope, every bound name rebinds every callee that uses
it, at any depth. Safe names cannot be known without reading the call
tree. `undeferror` does not catch this: no name is undefined. joy-max
fixed the same class of bug in `dsp_graph.c`.

### 3. Minor

- Speed, Debug builds, 10^6 calls: `[n] [n n * pop]` 0.57s to 0.30s;
  a 25-node body 0.93s to 1.32s. Release builds not measured.
- No sequential replay under `pmap`. With `-DJOY_PARALLEL=ON`, 8 tasks
  of `[n] [n 300000 [1 +] times] let`: dynamic 0.12s wall, 0.11s CPU;
  lexical 0.04s wall, 0.16s CPU, the same as without `let`.

## Costs

- Breaks code where a callee reads its caller's bindings. None in
  `lib/` or `tests/`; C API embedders are unchecked.
- A quoted name in the body becomes its value: `[n] first` no longer
  gives the symbol `n`. `[n] first name` gives `" integer type"`
  without an error.
- Shadowing works only for a literal inner `let`, `match` or `cases`.
  A computed names list or pattern is substituted.
- `src/symbol.c`: 228 lines added, 69 removed. Body copy cost grows
  with body size.
- Joy has no named variables; `let`, `match` and `cases` are additions.
  Lexical capture moves further from that design. Inference, not
  checked against von Thun's papers.

## Decisions

- **Option A for all three forms.** `let`, `match` and `cases` share
  one substitution (`exec_substituted`, `src/symbol.c`). The dynamic
  binding code is removed.
- **Shadowing over pinning.** A name an inner literal binder reuses is
  a fresh binding in that inner body. Pinning would make
  `1 [n] [7 [n] [n] match] let` fail to match, as in Erlang; it changes
  the meaning of existing patterns. Shadowing keeps the dynamic result.
- **Quoted names via `intern`.** Inside a body, `"n" intern` gives the
  symbol `n`, since substitution does not touch strings. No quote word:
  `lib/` and `tests/` have no use for one. A word that substitution
  skips, such as `[n] sym`, needs the same check as the binder skip if
  one is wanted later.

Rejected: documenting dynamic scope and enabling `undeferror` in
bodies. It makes escaping quotations fail loudly, but does not catch
benefit 2, where no name is undefined.

## Resolved questions

1. **Do embedders rely on callees seeing bindings?** Unknowable from
   the code. The CHANGELOG marks the change as breaking; a tagged
   release after `1.38` would let embedders pin the old behaviour.
2. **Should `let` reject user-defined names, as it rejects builtins?**
   No. Lexical scope already removes the benefit 2 failure:
   `"x" [newline] [newline putln] let` prints `"x"` and a newline.
   Rejection would make every new definition a breaking change: a
   library that adds `n` breaks every `[n] [...] let`, far from the
   cause. The builtin rejection is not a precedent. `readfactor` turns
   a builtin into a function pointer, so there is no `USR_` symbol to
   substitute (`src/builtin/combinators.c:418`). A warning through
   `on_error` remains possible once warnings use it (TODO.md:
   "Warnings bypass on_error").
