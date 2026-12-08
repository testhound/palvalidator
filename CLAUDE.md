# PalValidator — notes for Claude Code

- Current project: a PAL replacement search engine. The full spec is
  docs/pal-replacement/DESIGN.md. Read it before any work on the search engine.
- docs/pal-replacement/reference/ is the executable specification (Python).
  Where DESIGN.md and the reference code disagree, the code reflects what was
  measured; raise the discrepancy instead of guessing.
- docs/pal-replacement/reference/pal_template_catalog.json is the authoritative template catalog
  (per-mode Index numbering; currently 521 of 545 templates).
- libs/pasearchalgo is legacy code. Do not use it, extend it or copy from it.
- Do not change existing backtester or validation behavior without asking.
- Work one implementation-plan step (DESIGN.md §9) at a time, and stop for
  review at the end of each step.
- Build and run the unit tests before reporting a step complete.
- Run the full test-10 grid before committing any change to the search's exit or simulation code
  (`build/libs/palsearch/palsearch_unit_tests "[test10]"`; the default run covers only two of its
  six exit configurations).

Pull requests: I open them manually. After pushing a branch, write the PR description to docs/pr/<branch-name>.md (not committed, or in /tmp only if I say so) and give me the GitHub link to create the PR.

## C++ conventions (new and changed code)

- **Classes, not structs.** Do not use `struct`. Use `class` with explicit `public:` and
  `private:` sections, so data is encapsulated. This applies to small data holders too
  (e.g. a pair of values returned from a function): give them a constructor and getters.
- **No setters.** Objects are fully initialized by their constructors and are not modified
  afterwards. Do not write `setX()` methods. If a different value is needed, construct a
  new object. Optional settings go to the constructor (with defaults, or a separate
  constructor), not to setters called after construction.
- **Formatting:** Allman braces (opening brace on its own line), 2-space indentation, as in
  the existing code.
- **Naming:** data members `mName` (`mPalPattern`); constants `kName` (`kDefaultSeed`).
- **Class documentation:** every class gets a Doxygen comment (`/** ... */`) before it,
  explaining its purpose, how it is meant to be used, and its constructor arguments
  (`@param` for each).
- **Method documentation:** every public method gets a Doxygen comment with `@brief`,
  `@param` for each argument, `@return`, and `@throws` where it throws.
- **Policy classes:** where behavior varies along an independent axis (rounding, shuffling,
  p-value computation, stopping rules), consider a policy class passed as a template
  parameter, as the existing code does (e.g. the permutation-test policies), rather than
  flags or runtime branches.
- Apply these rules to code you write or change. Do not reformat or restructure untouched
  code just to conform; propose that separately.

## Build and test

Build directory: `build/` (already configured with CMake).

```bash
cd build
make -j 10 tests     # build the unit tests
make -j 10           # build everything else
```
