# PROGRESS

## Current state

- **Milestone**: **M1 in progress** (started on the owner's instruction, "D-020
  to D-031 approved, start M1"). Part 1 of 5, the document model (tasks M1-01
  to M1-08, and the value and command fuzzers of M1-12), is implemented and
  passing on Linux x86-64. **M1 is not complete**: tasks M1-09 to M1-19 have
  not been started.
- **M0 remains open** on macOS, Windows, Firefox, and Safari: those are still
  **unverified**, because only Linux and Chromium can be run from the
  development container and no self-hosted runner is registered yet
  (DECISIONS.md D-032).
- **What exists**: everything from M0, plus the `astra_doc` library
  (`core/doc`): typed property values with JSON and Protobuf codecs, a type
  registry, the document with immutable snapshots and a dependency graph
  derived from properties, cycle detection, transactions, unlimited undo and
  redo, provisional transactions (previews), the recompute scheduler, the
  command pipeline, versioned events, session recording and replay, and the
  observer bus. The kernel adapter gained a cylinder primitive and rigid
  placement.
- **What a user can do**: nothing new yet. The application still shows the M0
  cube. The document model is a tested library that is **not yet connected**
  to the protocol or the user interface; that connection needs authentication
  and policy first (M1-13 to M1-17, DECISIONS.md D-039).

## M1 task status

| Task | Status |
|---|---|
| M1-01 Property system, codecs, type registry | **Done**, tested (one deferral: `SketchData` arrives with M2, D-034) |
| M1-02 Document, snapshot, derived graph, cycle detection | **Done**, tested |
| M1-03 Recompute scheduler | **Done**, tested, clean under TSan |
| M1-04 Transactions, undo and redo, provisional transactions | **Done**, tested (property-based test included) |
| M1-05 Command pipeline, `base_revision` conflicts | **Done**, tested |
| M1-06 Event bus, versioned events, session recorder | **Done**, tested |
| M1-07 Session replay | **Done**, tested (model, ids, and kernel-measured geometry identical) |
| M1-08 Observer API | **Partly done**: in-process observers and the read-only view are done and tested; the remote `Subscribe` call over the protocol is **not done** (needs M1-16) |
| M1-09 Engine process split and sandbox | Not started |
| M1-10 Cryptography wrappers and key service | Not started |
| M1-11 Native file format | Not started |
| M1-12 Fuzzers | **Partly done**: value and command fuzzers exist; the file-parser fuzzer waits for M1-11 |
| M1-13 Policy service | Not started (the pipeline has the hook it will plug into) |
| M1-14 Audit log | Not started |
| M1-15 Identity | Not started |
| M1-16 Server authentication | Not started |
| M1-17 User interface (tree, properties, undo, open and save, login) | Not started |
| M1-18 Encrypted autosave and recovery | Not started |
| M1-19 ASVS Level 2 document and documentation updates | Not started |

Not yet met from the "every feature" rule, because they need tasks that are not
done: a save, reload, and recompute test (needs the file format, M1-11) and
Playwright tests in the desktop shell and the browser (needs the user
interface, M1-17). Replay equality stands in for save and reload until then.

## Test results (actually run, 2026-12-10, Linux x86-64 container)

From one run of `tools/ci/all.sh` on the final code. Every stage passed except
the last one, `e2e`, which failed **only** because it asks for Firefox by
default and Firefox is not installed in this container (5 Firefox tests could
not launch a browser; the 6 Chromium tests in the same run passed). The `e2e`
stage was then re-run with `ASTRA_E2E_BROWSERS=chromium` and passed in full.
Firefox therefore stays unverified, exactly as in M0.

| Stage | Result | Detail from the output |
|---|---|---|
| lint | PASS | all structural gates, `buf lint` including the new `document.proto` |
| build | PASS | Clang 18, warnings as errors; UI bundle gate clean |
| test: C++ (Clang) | PASS | `100% tests passed, 0 tests failed out of 103` (38 from M0, 65 new) |
| test: C++ (GCC 13) | PASS | `100% tests passed, 0 tests failed out of 103` (run separately with the `gcc` preset) |
| test: UI | PASS | `Test Files 3 passed (3)`, `Tests 17 passed (17)` (unchanged; no UI work yet) |
| test: end-to-end, negative, and gate self-tests | PASS | `60 passed in 11.45s` |
| analysis | PASS | clang-tidy on 16 files and cppcheck, no findings. Two findings in new code were fixed in the code, not suppressed |
| sanitizers: ASan with UBSan | PASS | unit `103 of 103`; end-to-end against the instrumented core `24 passed` |
| sanitizers: TSan | PASS | unit `103 of 103`; end-to-end against the instrumented core `24 passed` |
| fuzz (60 s each) | PASS | session 1,355,024 runs; mesh decoder 2,417,162; HTTP 1,990,783; **value JSON and Protobuf 1,660,252; command sessions 4,034**; no findings |
| licenses | PASS | `406 cargo, 164 npm, 70 vcpkg; all on the allowlist`; bill of materials with 637 components |
| package | PASS | `.deb` 19.9 MB, AppImage 96.4 MB, server archive 17.9 MB (sizes unchanged: the new library is not linked into the binary yet) |
| e2e (Chromium only, see above) | PASS | browser `6 passed`; desktop through `tauri-driver` `6 passed`; no-network gate `355 address-bearing calls, 0 violations` |

The command fuzzer is slow (about 67 sessions per second) because every input
runs real kernel geometry and is then replayed into a second document. It is
a strong check, but 60 seconds covers little; it should get a longer nightly
budget once runners exist.

The 65 new C++ tests: 12 for values, 32 for the document, graph, recompute,
undo, and previews, 13 for commands, events, replay, and observers, 4 golden
tests for the cylinder and placement, and 4 compile-fail tests.

### What the new tests prove, against the plan's acceptance criteria

| Task | Criterion | Proof |
|---|---|---|
| M1-01 | Round trips for every type with edge values (NaN rejected, large integers, Unicode names) | 33 sample values through JSON and Protobuf, exact; NaN and infinities refused at every entry point; integers at and beyond 2^53; non-ASCII names |
| M1-02 | A cycle-creating change is rejected with the cycle named and nothing committed | The message spells out `"Node1" → "Node3" → "Node2" → "Node1"`; the test checks that the same snapshot object is still current |
| M1-03 | Only dirty nodes execute; a failing node suppresses dependents and the document stays usable; TSan clean | Instrumented objects count executions; early cut-off, failure, recovery, user suppression, parallel execution, and cancellation each have a test; TSan run above |
| M1-04 | Random sequences, full undo returns to the start, redo to the end | 8 seeds, more than 100 (up to 300) committed transactions each, model hash compared at every step in both directions |
| M1-05 | Validate, apply, and invalid-input tests; stale revision gives `CONFLICT` | 31 invalid commands each leave the document untouched; conflict test |
| M1-06 | Exactly one event per command, failures and denials included | Counted in the invalid-command, denial, and concurrency tests, and asserted by the fuzzer |
| M1-07 | Replay gives a geometrically identical model with identical ids | A 24-command session (with a rejection, a denial, a conflict, a failing feature, undo, redo, and previews) replays to the same model, ids, statuses, and kernel-measured volume, area, centroid, counts, and bounding box |
| M1-08 | Observers get all events in order; cannot obtain a mutable document; a slow observer does not delay commands | Order test; 4 compile-fail variants with a compiling control; slow, blocked, and throwing observer tests |

## M0 status (unchanged since M0; still open on other platforms)

### M0 acceptance, item by item

| Acceptance item | Status |
|---|---|
| Same UI shows an OCCT-tessellated cube that can be orbited, Tauri app on Linux | **Verified.** Packaged app driven through `tauri-driver` (6 tests) and by screenshot under a virtual display; both `.deb` and AppImage launched and rendered the cube |
| Tauri app on macOS (`.dmg`) | **Unverified.** Configuration and scripts exist; never built or run |
| Tauri app on Windows (`.msi`) | **Unverified.** Configuration and scripts exist (the Windows branch of `dist-core.sh` has never executed); never built or run |
| Packaged as `.deb` and AppImage | **Verified** (18.9 MiB and 91.9 MiB) |
| Chrome against the core in server mode | **Verified in Chromium 158** (Playwright's build), over TLS, 6 tests |
| Firefox | **Unverified.** The suite is configured for it; the browser is not installed in this container |
| Safari | **Unverified.** To be run as Playwright WebKit on the macOS runner |
| CI on self-hosted runners with static analysis, sanitizers, the npm licence check, and the no-network test | Scripts **verified on Linux**; the workflow file exists but has never executed on a runner (it is dormant until you enable it) |
| Dependency pinning and vendored mirror | **Verified**, including the offline proof |
| Protobuf API skeleton | **Done** (four files; see DECISIONS.md D-028) |
| Initial SECURITY.md and COSTS.md | **Done** and updated for M0 |

### Render benchmark (task M0-17, risk R-06)

One million triangles, 1280 x 800, headless Chromium 158 on **SwiftShader
(software rendering, no GPU)**: median 267 ms between frames (3.8 frames per
second), upload 148 ms, pick 45 ms. This number describes the container's
CPU, not the product: no GPU is available here. Real numbers from each
runner's GPU, and from WebKitGTK and WKWebView, are still owed (RISKS.md
R-17). Below 60 frames per second on a real GPU would be a known issue with
a plan; that cannot be judged yet.

## What changed from the plan

- M0-06: four protocol files instead of the full set (D-028).
- M0-14: licence gating by our own scripts instead of cargo-deny (D-024).
- M0-15: the no-network gate uses a system-call trace (D-025), Linux only so far.
- M0-16: desktop tests use a small WebDriver client rather than shared
  Playwright test bodies (D-026).
- Server mode has a temporary access token until M1 accounts (D-020).
- Not done in M0: `buf breaking` (needs a merged baseline), advisory scanning
  (`cargo audit`, `npm audit` in CI), a reproducible-build check, and the
  macOS and Windows no-network gates.

## Known bugs and limitations

1. **Picking is slow on very large meshes**: about 45 ms per pick at one
   million triangles, because there is no acceleration structure yet. Not
   noticeable on the cube. Fix planned with M3 (BVH).
2. **AppImage licence inventory is incomplete** (RISKS.md R-16): internal use
   only for now. The `.deb` is unaffected.
3. **The Tauri bundler downloads three helper tools** on the first AppImage
   build and a small GStreamer plug-in for Linux packages; these are not yet
   in the vendored mirror, so a first-ever package build needs the network.
   Core, UI, and shell builds are fully offline-capable.
4. **OCCT builds more modules than we link** (48 libraries built, 11 shipped).
   Harmless, but it lengthens the first dependency build (about 25 minutes).
5. **Server mode in M0 is for internal evaluation only**: one shared access
   token, no accounts, no audit log (SECURITY.md section 16).
6. The UI bundle is one 852 kB JavaScript file; code splitting is deferred.

7. **One unexplained test failure, seen once, not reproduced.** At the start
   of this session, the first run of the end-to-end suite after the container
   had been idle for about 7.5 hours failed
   `test_nt_server_refuses_cross_site_websocket` with `TimeoutError: timed out
   while waiting for handshake response` (`1 failed, 59 passed`). It then
   passed in 2 full-suite runs, 25 runs of that test alone, 12 runs of its
   test directory, and every pipeline run since. The cause is **not known**
   and nothing was changed for it. If it recurs on a runner it must be
   investigated, not retried away.
8. **The document model is not reachable from the application yet** (see
   "Current state"). No user-visible feature of M1 exists.
9. **A commit costs time proportional to the number of objects** in the
   document (DECISIONS.md D-035). Fine for now; not yet profiled on large
   documents.
10. **Recompute parallelism is per dependency level** (D-038): one slow object
    delays the next level of unrelated branches.
11. `tools/ci/all.sh` needs `ASTRA_E2E_BROWSERS=chromium` in this container
    because Firefox is not installed; on a runner the default (Chromium and
    Firefox, plus WebKit on macOS) is the right one.

No test is failing, skipped, or disabled in the configuration that can be run
here.

## Session log

### 2026-12-10, session 3: M1 part 1 (document model)

Session start: read the five documents; ran the suite on merged `main`
(lint PASS, C++ 38 of 38, UI 17 of 17, end-to-end 59 of 60 on the first run
with the unreproduced failure in "Known bugs" item 7, then 60 of 60).

Done: tasks M1-01 to M1-08 as listed above, two new fuzzers, the cylinder and
placement operations in the kernel adapter, decisions D-032 to D-040,
SECURITY.md section 17, and the licence record for nlohmann/json.

Found and fixed while testing:
- Cycle detection was cubic in the worst case (it searched again from every
  changed object); a 20,000-object chain test exposed it. It is now one linear
  search.
- A test could finish before its reader thread started (seen once under
  load); the test now waits for the reader.
- GCC rejected a narrowing conversion in a test that Clang accepted.
- clang-tidy: one needless copy and one analyser false alarm, both resolved by
  rewriting the code rather than suppressing.

### 2026-12-10, session 2: M0

Done: everything under "Current state". Five defects were found by the tests
and fixed, each with a regression test or gate (SECURITY.md section 16): two
shutdown hangs, a use of guarded memory before initialization, a network
access hidden in the vcpkg configuration, and a sanitizer ABI mismatch.
clang-tidy and cppcheck findings (about a dozen, mostly unchecked return
values) were fixed rather than suppressed.

Environment notes for the next session (Linux container, environment
"cad"): system packages are listed in docs/DEV_SETUP.md; dependencies live in
`~/astra-deps`, which does **not** survive a new container, so the first
command of a session is `bash tools/ci/bootstrap.sh --sanitizers` (about 25
minutes without the binary cache). Only Chromium is installed for Playwright.

### 2026-12-10, session 1: First Task

Design documents written, reviewed, and merged
(ARCHITECTURE.md, SECURITY.md, COSTS.md, docs/PLAN_M0_M3.md, RISKS.md,
THIRD_PARTY_LICENSES.md, DECISIONS.md). All 19 decisions approved by the
owner.

## Next steps

1. **Owner**: review the M1 part 1 pull request and decisions D-032 to D-040
   (D-034 and D-037 are marked "needs review").
2. **Owner**: register the three self-hosted runners (docs/CI.md) and set
   `ASTRA_CI_ENABLED`. M0 and M1 cannot be completed without them.
3. M1 part 2: cryptography wrappers and key service (M1-10), native file
   format with the tamper matrix (M1-11), the file-parser fuzzer (M1-12), and
   encrypted autosave (M1-18).
4. M1 part 3: policy service, audit log, identity, and server authentication
   (M1-13 to M1-16); then expose commands and `Subscribe` over the protocol.
5. M1 part 4: engine process split and sandbox (M1-09).
6. M1 part 5: user interface (M1-17) and the ASVS document (M1-19).
7. Still owed from M0: `buf breaking` in the lint stage (a baseline now exists
   on `main`), advisory scanning, macOS and Windows no-network gates,
   mirroring the Tauri bundler tools, the AppImage licence inventory.

## Open questions for the owner

1. Runners: when will the Mac, Windows, and Linux machines be available?
2. D-034: is a data-driven object model (type descriptors instead of a C++
   class per feature) acceptable? It differs from the sketch in
   ARCHITECTURE.md section 6.
3. D-037: is exact (not tolerance-based) comparison acceptable for change
   detection only?
4. D-040: is delivering M1 as five pull requests acceptable?
5. The open cost questions in COSTS.md section 4 still stand.
