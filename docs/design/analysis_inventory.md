# Simplifying the compiler's analyses

<details>
<summary>Table of contents</summary>

- [The analyses today](#the-analyses-today)
- [One place that applies a callee's record](#one-place-that-applies-a-callees-record)
- [One summary for a recursive cycle](#one-summary-for-a-recursive-cycle)
- [A deferred body's effects at its exits](#a-deferred-bodys-effects-at-its-exits)
- [The names a function mentions, collected once](#the-names-a-function-mentions-collected-once)
- [By value or by reference, decided once](#by-value-or-by-reference-decided-once)
- [Smaller items](#smaller-items)
- [Lifetime analysis as a pass of its own](#lifetime-analysis-as-a-pass-of-its-own)
- [Validating a change](#validating-a-change)
- [Open questions](#open-questions)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

The checker's lifetime analyses change often: 224 of the 495 commits that
touched the checker since 2026-09-26 touched one of them. Many of the fixes
among those cover a construct that one of the analyses did not know of. This
note is about changes to the structure of the analyses that would make such
holes less likely, or remove code that exists only because of how the checker
is organized. It does not describe the analyses:
[implementation.md](../implementation.md) does, and its
[§10](../implementation.md#10-where-the-compiler-is-more-conservative-than-the-specification)
lists where they refuse more than the spec does, which is another subject.

## The analyses today

A body is checked once for each specialization, inside the call that first
reaches it
([§3.1](../implementation.md#31-whole-program-checking-in-call-graph-order)).
Types and lifetimes are checked in the same walk. What a body does to its
caller's storage is left on a record (`FnRecord`, and more fields of
`FnSpec`), and every call that uses the specialization applies the record to
its own arguments. Three choices keep this in one shape:

* A value carries the set of places it may point (`Roots`), so a merge is a
  union and a rule asks its question of every alternative
  ([§3.4](../implementation.md#34-roots-and-provenance)).
* A loop's body and a recursive cycle's bodies are checked again until nothing
  that is fed back changes
  ([§3.7](../implementation.md#37-reference-variables-commit-to-a-root),
  [§3.11](../implementation.md#311-recursion)).
* What a statement still holds, and what runs later in it, is read off the
  tree (`HeldOperands`, `LaterOperands`,
  [§3.3](../implementation.md#33-values-lvalues-and-reference-transparency)).

The table shows where the code is and where it changes. Lines are of function
bodies in `src/typecheck*.h`, attributed by function name. "Then" is master
`bfea86b` of 2026-09-24, just before these three choices were made, and "now"
is `62df51da` of 2026-12-28. "Commits" counts those since 2026-09-26 that
touch a function of the group, out of 495 that touch the checker at all. All
of it was counted by a script, so it is rough.

| Analysis | Then | Now | Commits |
|---|---:|---:|---:|
| Specialization keys, and what a reused check needs | 560 | 1,298 | 80 |
| Where a reference points | 398 | 874 | 68 |
| Stores, and the record of them | 473 | 1,461 | 63 |
| Shrinks, within a body | 320 | 922 | 50 |
| Shrinks, through calls | 581 | 886 | 42 |
| What a call's results point to | 362 | 608 | 42 |
| References read back out of storage | 202 | 524 | 42 |
| Marked loops (`par for`, `simd for`) | 0 | 1,132 | 29 |
| Recursion | 746 | 505 | 27 |
| Copies, and arguments by reference | 106 | 230 | 26 |
| Growth during construction | 283 | 458 | 20 |
| `defer` | 0 | 297 | 17 |
| Coroutines | 0 | 947 | 11 |
| Linear values | 0 | 661 | 9 |

Bounds-check elimination (`bce.h`, about 6,000 lines), the optimizer's facts
and codegen's analyses work on the checked tree, each with a domain of its
own. Only the two smaller items below are about any of them.

All function bodies of the checker together went from about 9,500 lines to
23,200. Two things stand out in that. One is *calls*: the functions, spread
over several groups, that apply a record, map it to the arguments, or replay
it for a check that is reused went from about 700 lines to 1,970. The other
is that the new features (marked loops, coroutines, `defer`, linear values)
add to the older groups as well as to their own, because each is a new way
for a store, a shrink or a use to happen.

## One place that applies a callee's record

There are three kinds of call that reach a named function: an ordinary call
(`ResolveCall`), tag dispatch, which reaches one function per variant
(`TryDispatch`), and the `format` overload that `print`, `str` or `format`
calls (`UserFormatIn`). Each of them has its own list of what to do with the
callee's record:

| Step | Call | Dispatch | Format overload |
|---|---|---|---|
| Fills of linear storage (`NoteLinearFill`) | yes | per case | yes |
| Stores and shrinks (`ApplyCalleeShrinks`) | yes | per case | yes |
| Growth (`ApplyCalleeGrows`) | yes | per case | yes |
| Returns past a held handle (`CallMayPropagate`) | yes | per case | yes |
| Effects for marked loops (`PropagateEffects`) | yes | per case | yes |
| A call no inliner removes (`NoteOpaque`) | if recursive or `simd` | always | no |
| Optionals the callee rebinds (`ApplyCalleeRebinds`) | yes | per case | yes |
| Whether the call returns | yes | join of the cases | no |
| Relative links (`CheckCalleeRelative`) | yes | per case | no |

Some of the differences are meant. A case of a dispatch is one of several
alternatives, so its flow is joined with the others'. A builder that a format
overload appends to has no expression of its own. But nothing says which of
the differences are meant, and a step that is added to one list has to be
added to the others by hand. Two fixes of 2026-12-21 are the same line added
to one of these lists each: `NoteLinearFill` was missing in the dispatch
(`b4c5cdae`) and in the format overload (`90cea84b`). `CallMayPropagate` was
added to both later than to the ordinary call (`f4a584b5`).

A second pair of lists is inside `GetOrCreateSpec`. When the body is checked
for the call, its effects on the variables around it happen as it is checked.
When a finished check is reused, they are replayed from the record
(`ReplayOuterExits`, `ReplayEnvExits`), and what is replayed has to be kept
equal to what the check does. A function value has no record. Its body is
checked in place at every call, and what it does is done directly.

The change would be one function that applies the record of a callee at a
call. It takes the call, the specialization, the argument values and the
nodes they came from (null for a builder). A dispatch calls it per case and
joins the flows, as it does now. The steps that a kind of call leaves out are
then left out by a parameter, with the reason beside it. This is a small
change that should not change any verdict. Where it does, one of the three
lists was wrong.

## One summary for a recursive cycle

What a body does to its caller is in two places. `FnRecord` has the stores,
shrinks, growth, results and rebinds. Beside it, `FnSpec` has the summary that
the marked loops ask for: `effects`, `opaque`, and the sets `outerwrites`,
`outerreads`, `outerloads`, `outerbounds`, `classwrites` and
`classloadwrites`. The two describe the same code at a different grain.

They settle differently in a recursive cycle. The record is replaced each
round and compared with the previous one (`SameRecord`). The summary is kept,
only grows, and is shared between all members by a function of its own
(`ShareCycleEffects`), which notices growth by a count. The variables that a
body reads around it have a third (`ShareCycleEnvReads`).

If the summary were part of the record, the rounds would settle it as they
settle the rest. That may take one round more in a cycle where a write is only
found late. The union over all members can be more than one of them does, so
the results could become more exact. This has not been tried. What has to be
checked first is whether a marked loop inside a cycle ever judges a member by
its summary before the cycle has settled, which is what the union protects
against today.

Deriving the marked loops' sets from the store record itself would go
further, and is not proposed. The record leaves out stores of plain values,
which are writes for a marked loop.

## A deferred body's effects at its exits

A `defer` body is checked where it is written, and only some of its shrinks
are judged again at the exits that run it. The checker accepts programs that
it should not, because of what is stored or re-pointed in between. The design
that would close the hole also replaces separate mechanisms
(`DeferShrinksLeaving`, `DeferShrinksAtExit`, and what `CheckDefers` does
about named results) by one function that every exit calls.
[scope_exit_cleanup.md](scope_exit_cleanup.md) has the programs and the
design. Of everything named in this note, it is the change to make first.

## The names a function mentions, collected once

Whether a variable is still used after a shrink is a question about names
(spec [§5.1](../goose_spec.md#51-grow-only-)). `UsedAfter` answers it by
walking the statements that are still to run in each open block and loop, and
the body of every local function that they name (`MentionsName`). It does so
anew for each variable at each shrink, except that one call's replayed
shrinks share their answers (`UsedAfterCache`).

For ordinary programs this is fast enough. It is quadratic where many local
functions name each other: 16 of them with 24 views in scope take 0.1 s, and
64 take 2.2 s ([issue #657](https://github.com/aardappel/goose/issues/657)).
The fix that fits is one set of names per function body, filled when the body
is first walked. A function's source body does not change while the function
around it is checked, so nothing has to be invalidated, and a debug build can
compare the set's answer with the walk.

A table of later uses for every position of a body, computed once by a
backward pass, was the original idea. It would replace the walks altogether.
But the statements of the body being checked do change, by expansion and by
the removal of statements that cannot be reached, so the table would have to
follow them. A lifetime check that reads a stale answer accepts an unsafe
program. The cost of the walks does not justify that risk today.

## By value or by reference, decided once

A call checks its arguments twice: once without a parameter type, to find
the overload, and once against the parameter it chose. Whether an argument is
copied, bound by reference or viewed as a slice is decided in between, from
marks that the first check leaves on the value and that the second has to
agree with: `Val::storagebranches`, `implicitcopy`, `refcopies` and
`joinslice`, the calls that wait for an enclosing one's second check
(`phase2waits`), and the checks of a construct's branches again as references
(`BindBranchesByRef`, `RecheckArgs`, `CheckWaitingArg`, `TakeArgsAsChecked`).
See [§3.12](../implementation.md#312-calls-generics-literal-parameters-dispatch-function-values).

The suggestion is one function that decides this for an argument, before the
second check, from the type of the parameter and the shape of the argument
(storage, a reference, a construct of either, a fresh value). It records the
decision on the node, and the second check and the optimizer read it there.
The marks become locals of that function.

The reason to do it is that this code keeps getting fixes (26 commits in
three months for 230 lines), not that it is slow. Of the time spent checking,
the second checks take about 4% in the larger samples and 19% in
`test/goose_in_goose`. The risk is the wording and place of errors, since
many fixtures pin what is reported about a construct as an argument.

## Smaller items

* **Say on the node that a value is a temporary copy.** The checker roots the
  value of a call, or of a construct whose branches name storage, at a
  temporary of its own (`TempCopy`). When the optimizer folds such a
  construct to the branch taken, it has to put the copy back, and it
  recognizes the case from the shape of the tree (`OptViewed`,
  `NamesStorage`). The shape has always agreed with the checker, because
  folding only rewrites a node that was a construct or a call. A mark on the
  node would make that hold by construction.
* **Place the flushes of cached stack tops in a list of statements.** Codegen
  keeps a stack's top in a local where it can, and decides where to flush and
  reload it by a pass over the finished C text of the body, in which it
  recognizes labels and `goto`s
  ([§6.10](../implementation.md#610-loop-invariant-views-and-stack-top-caching),
  `ExpandTopMarkers`). A list of statements with loops and flushes as nodes
  would be the sound form. The pass is isolated and correct, so the time to
  do this is when something else needs the list as well.

## Lifetime analysis as a pass of its own

The larger alternative is to take lifetimes out of the type checking walk. The
type checker would make the specializations, on types and bindings alone. A
second pass would then go over the finished call graph, callees first, and
iterate over the bodies of a cycle until their summaries settle. BCE and
codegen compute their summaries that way (`ComputeEffects`, `CollectSpecs`).

The main argument for it used to be the code that predicted what an
unfinished check would find. That code is gone: checking a cycle in rounds
gives the same fixpoint without the split. What is left as an argument is
this:

* **Depth.** The native stack is as deep as the program's chain of calls,
  because a body is checked inside its caller. The compile thread has a stack
  of 128 MB for that, and a program past it gets an error. Generated
  programs are the ones that get near.
* **Repeated work.** Rounds repeat type checking, which would have been
  finished. In `test/goose_in_goose`, a compiler with cycles of up to 11
  functions, the rounds after the first are 48% of the time spent checking
  (73 of 151 ms, clang, WSL). In `30_mini_minecraft` and `31_mini_doom` they
  are nothing that can be measured.
* **Order.** A nested function, a block or a reused check depends on what the
  variables around it held when it was checked. `envreads`, `envexits`,
  `openargs` and `storesout` say when a check may be reused, and a pass over
  finished bodies would compute a summary in terms of those variables
  instead.

Against it stands the size of the change. The lifetime rules are spread over
the `Check` functions of every node, and narrowing, assignment, fills and
linear values use the same flow state in the same walk. The new pass would
need a walk of its own over checked bodies, with everything that evaluation
order means for it. Errors would be reported in another order.

So this is not worth starting for its own sake. What it would help are
programs with large recursive cycles or very deep chains of calls, if those
become common.

## Validating a change

Every rule is pinned by fixtures: about 2,600 programs in `test/errors_tc`
that must be refused, with their messages, and the programs that must be
accepted and run in `test/lifetimes`, `test/storage` and `test/codegen`
([testing.md](../testing.md)). For a change that is meant to be a
simplification, that is not enough, because a fixture covers the construct it
was written for. What has worked:

* Keep a build of the compiler from before the change, and compare the
  verdicts, messages and generated C of both over all fixtures, samples and
  the library. A simplification should change nothing, and each difference
  should be explained.
* Look at every program that the new compiler accepts and the old one
  refused. It is either a restriction that was lifted, or a hole.
* Generate small programs that bind, store, grow and shrink over a few arrays
  and holders, let a simulation of each decide whether it reads memory that
  was freed or used again, and compare that with the verdict. An unsafe
  program that is accepted is a hole. This has found holes that written
  tests missed. The scripts used so far are not in the repository.

## Open questions

* Is the specialization key still as harmless as it was? When it was last
  measured, in September 2026, the parts of the key that only serve lifetime
  rules split one to four specializations per program, 12 of 847 in a
  physics program. Since then the key has gained which field of a root struct
  an argument is (`ownerparam`, `ownerfield`), the element types it may lead
  to (`gselems`, `onearray`), `slotread` and `bytefields`, and a check is
  reused only if the variables it read are as it found them. It is the
  group with the most commits. The count should be repeated before anything
  is added to the key.
* Should holders keep what is stored in each of their fields apart? A local
  holder has one set of contents for all its fields, so a view that is read
  out of one field may point at what was stored in another. With
  `let h = H { a: x[..], b: y[..] }`, clearing `y` while a view read from
  `h.a` is still used is an error, and so is storing `h.a` where it outlives
  `y`. Finer contents would accept both, at the price of a larger record. The
  fields of a root struct that is named exactly are told apart already.

## What was considered and not chosen

* **One root per value, with bits for what the root does not say.** This was
  the first representation. Each bit had to be passed on at some 25 places,
  and each place that forgot one was a hole. The set of alternatives replaced
  it.
* **Predicting what a recursive call returns** from the text of the
  functions, and taking the prediction back when the check disagreed. The
  rounds replaced it, and deleted more than they added. Two programs that the
  prediction refused for its own imprecision are now accepted.
* **Scanning a loop's body for the names it assigns**, before the body is
  checked. Checking the body again replaced it.
* **One model of storage and effects for the checker, BCE and codegen.** Each
  of the three asks what a call may reach or change, with a traversal of its
  own. But BCE and codegen ask it of the tree after inlining and folding, and
  records made before the optimizer runs cannot answer for that tree. What the
  three can share is the vocabulary, and they do: a place is a `VarDef`,
  whether it is a variable, a parameter's class, a temporary or static data.
* **Obligations in place of parts of the key.** A body would record what it
  needs of its parameters (that one outlives another, that two are different
  arrays), and each call would check that, as calls do now for pairs of a
  shrunk array and a view that is still used (`liveshrinks`). By the
  measurement above it would have saved about 2% of the bodies, for moving
  many checks and their errors to the calls.
