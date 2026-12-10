# Task breakdown: M0 through M3

Status: proposed, awaiting review. No task has started.

Rules that apply to every task:

- A task is done only when its tests were run and passed, and the actual
  output is quoted in PROGRESS.md.
- Every milestone must work in the desktop app and in the browser before it
  is closed, on macOS (Apple Silicon), Windows, and Linux. Sessions run on
  Linux, so macOS and Windows results come from your self-hosted runners; a
  platform without a green runner is reported as "unverified".
- Order within a milestone is the vertical-slice order: geometry core,
  headless tests, API, UI, end-to-end tests.
- Each task lists its acceptance criteria (AC). Security controls list their
  negative tests (NT).

---

## M0: Repository, build, CI, and the orbiting cube

Goal: the whole pipeline exists end to end with the thinnest possible
content, so that every later milestone adds features, not infrastructure.

| ID | Task | Acceptance criteria |
|---|---|---|
| M0-01 | Monorepo layout as in ARCHITECTURE.md 3; root CMake project with presets (`dev`, `asan`, `tsan`, `release`); warnings as errors on GCC, Clang, and MSVC or clang-cl. | AC: `cmake --preset dev && cmake --build` succeeds from a clean checkout on Linux; an introduced warning fails the build. |
| M0-02 | vcpkg manifest with pinned baseline and overrides; custom triplets making OCCT dynamic and everything else static; OCCT built without Visualization, Draw, and application-framework modules. | AC: `ldd`/`otool`/`dumpbin` shows OCCT as shared libraries and no other unexpected dynamic dependency; changing a pinned hash fails the build. |
| M0-03 | Vendored mirror: vcpkg asset and binary caches, npm offline cache, `cargo vendor`; script to populate and verify. | AC: a full build succeeds with the network disabled (run inside a network namespace with loopback only). |
| M0-04 | `core/base`: `Result`, IDs, tolerance constants, secret-safe logging, `Secret<T>` skeleton over libsodium. | AC: unit tests; a test proves `Secret<T>` cannot be streamed or logged (compile-fail test) and is zeroized. |
| M0-05 | Kernel adapter, first slice: `Shape`, `makeBox`, `check`, `boundingBox`, `massProperties`, `tessellate`, with OCCT confined to `core/geom/occt`. | AC: golden test for a 10 x 20 x 30 mm box (volume 6000 mm^3, area 2200 mm^2, 6 faces, 12 edges, 8 vertices, exact bounding box); CI include-lint fails if any non-adapter file includes an OCCT header. |
| M0-06 | Protobuf API skeleton: all `.proto` files from ARCHITECTURE.md 11 with `envelope`, `session`, and `geometry` complete and the rest as reviewed message shapes; C++ and TypeScript generation; `buf lint` and `buf breaking` in CI. | AC: generated code compiles on both sides; a round-trip encode/decode test per message in C++ and TypeScript; a deliberately incompatible change fails `buf breaking`. |
| M0-07 | Broker, first slice: Boost.Beast HTTP and WebSocket server; `sidecar` and `server` roles; `Hello`/`HelloAck`; message size cap and validators for the M0 messages; static file serving of the UI bundle with the full security-header set. | AC: pytest client completes a handshake and receives a cube mesh in both roles. NT: no token, wrong token, wrong `Origin`, oversized message, garbage bytes, and message-before-`Hello` are each refused. NT: `sidecar` refuses a non-loopback bind; `server` refuses a non-loopback bind without a certificate. NT: header test asserts the exact header set. |
| M0-08 | Mesh encoding per ARCHITECTURE.md 12 (face ranges, edge polylines, vertex points, quantization, RAW and ZSTD), with `EngineHost` interface and the in-process host. | AC: decode test in C++ and TypeScript reproduces positions within quantization error; every triangle maps to exactly one face ID; 6 face ranges, 12 edges, 8 vertices for the cube. |
| M0-09 | UI skeleton: Vite, React, TypeScript strict, ESLint strict; connection layer; `Renderer` interface and `ThreeWebGL2Renderer`; orbit, pan, zoom; shaded-with-edges display; hover highlight of a face by ID. | AC: Vitest unit tests for the mesh decoder and the connection state machine; no three.js import outside `ui/src/render` (lint rule); bundle contains no inline script or external URL (build check). |
| M0-10 | Tauri 2 shell: spawn sidecar, token on stdin, port from stdout, connection info to the webview; minimal capability set; sidecar exits when the shell exits. | AC: app launches and shows the cube on Linux. NT: killing the shell terminates the sidecar within 2 seconds; the token never appears in the process list or environment. |
| M0-11 | Packaging: `.deb` and AppImage (Linux), `.dmg` (macOS, Apple Silicon), `.msi` (Windows), each containing the shell, the core, and the OCCT shared libraries; server tarball and `Containerfile`. | AC: each package installs on a clean machine or VM and shows the cube with the network disabled. |
| M0-12 | CI scripts under `tools/ci/` (build, unit, golden, lint, analysis, sanitizers, licence, e2e, no-network, package) plus thin workflow wrappers for three self-hosted runners; runner setup guide. | AC: one command runs the full pipeline locally; the pipeline is green on all three runners. |
| M0-13 | Static analysis and sanitizers: clang-tidy and cppcheck configurations; ASan+UBSan and TSan test presets. | AC: zero findings at the configured level; a seeded defect of each class is caught. |
| M0-14 | Licence gates: npm allowlist check over the transitive tree, cargo-deny, and a vcpkg SPDX check; generated `licenses.txt`. | AC: adding a GPL test package fails CI; THIRD_PARTY_LICENSES.md updated with pinned versions. |
| M0-15 | No-network test for the default desktop configuration (SECURITY.md 12). | NT: test passes on the real app; a seeded outbound connection attempt makes it fail. |
| M0-16 | Playwright end-to-end: cube visible and orbitable (canvas pixel check before and after a drag; hover reports a face ID) in Chromium, Firefox, and WebKit against server mode over TLS with a self-signed CA; desktop coverage per RISKS.md R-12. | AC: suite green in three browser engines and on the desktop targets. NT: a cross-origin request from the page fails the suite. |
| M0-17 | Initial frame-time benchmark on each webview with a 1M-triangle synthetic mesh, to de-risk R-06 early. | AC: numbers recorded in PROGRESS.md; any engine below 60 fps is logged as a known issue with a plan. |
| M0-18 | Documentation: update SECURITY.md, COSTS.md, DECISIONS.md, PROGRESS.md; developer setup guide. | AC: a new machine can be set up from the guide alone. |

**M0 acceptance (from the specification)**: the same UI shows an
OCCT-tessellated cube that can be orbited in the Tauri app on all three
operating systems (packaged as `.dmg`, `.msi`, `.deb`, and AppImage) and in
Chrome, Firefox, and Safari against the core in server mode.

---

## M1: Document model, transactions, persistence, and security foundations

| ID | Task | Acceptance criteria |
|---|---|---|
| M1-01 | Property system: all property types with JSON and protobuf codecs; type registry and `TypeDescriptor`. | AC: round-trip tests for every type including edge values (NaN rejected, large integers, Unicode names). |
| M1-02 | `Document`, `Object`, `Snapshot`; derived dependency graph; incremental cycle detection. | AC: unit tests for graph construction from properties; a cycle-creating change is rejected with the cycle named and nothing committed. |
| M1-03 | Recompute scheduler: dirty propagation, topological execution of dirty nodes only, early cut-off, failure and upstream-suppression states, parallel independent subgraphs, cancellation. | AC: instrumented test objects prove only dirty nodes execute; a failing node marks dependents `SuppressedByUpstream` and the document remains usable; TSan clean. |
| M1-04 | Transactions and unlimited undo/redo; provisional transactions for previews. | AC: property-based test: random command sequences followed by full undo return to a state equal to the start; redo returns to the end state. |
| M1-05 | Command pipeline: handler registry, validation, generic object commands, optimistic concurrency with `base_revision`. | AC: every command type has validate and apply tests and an invalid-input test; stale revision returns `CONFLICT`. |
| M1-06 | Event bus, versioned event schema, command log, session recorder. | AC: every command (including failures and denials) emits exactly one event with all required fields. |
| M1-07 | Session replay. | AC: replaying a recorded session into a fresh document yields a geometrically identical model (volume, area, centroid, counts, bounding box); identical object IDs. Uses primitive box/cylinder features as stand-ins for real features until M3. |
| M1-08 | Observer API: `DocumentView`, registry, remote `Subscribe`. | AC: observers receive all events in order. NT: compile-fail test shows an observer cannot obtain a mutable document; a slow observer does not delay commands. |
| M1-09 | Engine process split: `engine` role, IPC framing, supervisor with restart; Linux sandbox first, then macOS and Windows. | AC: all M1 tests pass with the out-of-process engine. NT: sandboxed engine cannot open a socket or a file outside its scratch directory; killing the engine mid-recompute is reported and recovered without taking down the broker. |
| M1-10 | Crypto wrappers over libsodium; `KeyService` with OS keystore backends, sealed server key file, passphrase, and PKCS#11. | AC: known-answer tests against libsodium vectors (wrappers only); PKCS#11 wrap/unwrap test against SoftHSM2. NT: no keystore available results in an explicit prompt, never a plaintext key file. |
| M1-11 | Native file format: container, key slots, payload archive, canonical JSON, atomic save, schema version, migration framework with a first no-op-plus-one real fixture. | AC: save, reload, recompute equality; caches deleted then reopened gives the same model; required entries byte-identical between `sidecar` and `server` saves. NT: full tamper matrix of SECURITY.md 13 (bit flips in header, slots, each chunk; truncation; reordering; header swap; wrong key). |
| M1-12 | libFuzzer harness for the native file parser and for API message validators. | AC: harnesses run in CI for a fixed time budget with a seed corpus; clean under ASan and UBSan. |
| M1-13 | Policy service skeleton: `Request`, `Decision`, `Permit`, signed bundle loading, built-in defaults, obligations framework; open and save routed through it. | AC: unit tests for rule evaluation order and deny-overrides. NT: tampered or unsigned bundle rejected; save and open denied by policy are refused and audited; storage API cannot be called without a `Permit` (compile-fail test). |
| M1-14 | Audit log: hash chain, signed checkpoints, `audit verify`, fail-closed writes. | AC: chain verifies after 100,000 records. NT: edit, delete, insert, and truncate are each detected at the right record; unwritable log blocks sensitive actions. |
| M1-15 | Identity: `IdentityProvider` interface, `LocalAccounts` (Argon2id), `SidecarIdentity`, `SessionManager`, first-admin bootstrap token. | AC: login, logout, session expiry, and rotation tests. NT: rate limiting and lockout trigger; responses do not distinguish unknown user from wrong password; unauthenticated API calls are rejected. |
| M1-16 | Server HTTP auth surface: login and logout endpoints, cookies, CSRF token, one-time WebSocket ticket. | NT: CSRF, cross-site WebSocket, ticket reuse, and cookie-attribute tests. |
| M1-17 | UI: feature tree and property panel driven by `DocumentDiff`; undo/redo; open/save (desktop dialogs; server project list); login screen; marking banner. | AC: Vitest for the store's diff application; Playwright: create objects, edit a property, undo, redo, save, reopen, in browsers and desktop. |
| M1-18 | Encrypted autosave skeleton and recovery prompt. | AC: kill the engine and the app; reopening offers recovery and restores the last autosaved revision. NT: autosave file is ciphertext. |
| M1-19 | Start `docs/security/asvs-l2.md`; update SECURITY.md and other documents. | AC: checklist rows for everything M1 touched are filled in with test references. |

**M1 acceptance**: all of the above green on three platforms; replay
equality demonstrated; every M1 negative test in SECURITY.md 13 passing.

---

## M2: Sketcher

Headless first, then WASM, then UI.

| ID | Task | Acceptance criteria |
|---|---|---|
| M2-01 | Solver core: variable and residual model, analytic Jacobians, substitution pass, component decomposition, scaling, LM with dogleg fallback. | AC: Jacobian of every constraint matches central finite differences to 1e-6 relative; known-answer problems converge to 1e-10. |
| M2-02 | Entities: point, line, polyline, circle, three arc types (centre-start-end, three-point, tangent), ellipse, B-spline, and construction flag; composite tools as generators (rectangle, slot, polygon). | AC: unit tests per entity for parameterization and evaluation. |
| M2-03 | Constraints: coincident, horizontal, vertical, parallel, perpendicular, tangent, equal, symmetric, midpoint, point-on-object, fix; dimensions: distance, angle, radius, diameter; driving and reference modes. | AC: known-answer library (minimum 60 problems): triangles from three sides, tangent circles, the classic over- and under-constrained cases, each with expected coordinates, DOF, and status. |
| M2-04 | DOF analysis per sketch and per entity; redundancy and conflict detection with minimal conflicting sets. | AC: tests assert the exact DOF and the exact named offending constraints for each seeded conflict; fully constrained rectangle reports 0 DOF; removing one dimension reports 1 DOF on the right entities. |
| M2-05 | Robustness suite: randomized perturb-and-resolve, large sketches (1,000 entities), degenerate inputs (zero-length lines, coincident centres). | AC: 99% or better convergence on the perturbation suite with no branch flips; 1,000-entity solve under 50 ms native; no NaN ever leaves the solver. |
| M2-06 | Sketch object in the document: `SketchData` property, support plane or face reference, profile extraction (closed-loop detection, nesting, per-segment source tags) producing `geom::Profile`. | AC: profile tests for nested loops, shared vertices, open profiles, and self-intersection reported as an error; save/reload test. |
| M2-07 | Sketch tools: trim, extend, offset, fillet, chamfer, mirror, linear and circular pattern, with constraint preservation rules. | AC: unit tests per tool, including constraint survival; golden profiles. |
| M2-08 | Sketch API: `SketchEdit`, `SketchDragCommit`, `SketchState`; libFuzzer harness for sketch messages. | AC: pytest end-to-end over WebSocket; fuzz clean. |
| M2-09 | WASM build of the solver with Emscripten; flat C ABI; TypeScript wrapper; equivalence tests. | AC: the full known-answer library passes in WASM under Node; native and WASM results agree to 1e-9; drag frame under 4 ms for a 200-entity sketch; the WASM link contains no OCCT and no non-solver core code (CI check). |
| M2-10 | Sketch UI: drawing tools, constraint and dimension tools, local drag-solving with reconciliation, live DOF count, fully-constrained colouring, conflict reporting naming the constraints, auto-constraint inference while drawing (with a modifier key to suppress). | AC: Vitest for inference rules and reconciliation; Playwright: draw a rectangle, dimension it, observe colour change at 0 DOF, add a conflicting dimension and see the named conflict, drag a vertex of an under-constrained sketch; in browsers and desktop. |
| M2-11 | Projected and converted model edges into sketches. | AC: scheduled for the end of M3 because it needs feature geometry and topology IDs; listed here so the dependency is explicit. |
| M2-12 | DXF import into sketches (entities subset: LINE, ARC, CIRCLE, LWPOLYLINE, ELLIPSE, SPLINE). | AC: moved to M6 with the other importers and their fuzzing harnesses; listed here for traceability. |

**M2 acceptance**: known-answer suite green natively and in WASM; sketch UI
end-to-end tests green in three browser engines and on desktop.

---

## M3: Extrude, revolve, feature tree, recompute, streaming, and picking

| ID | Task | Acceptance criteria |
|---|---|---|
| M3-01 | Adapter: `extrude` (blind, through all, up to face, midplane, two directions, draft), `revolve`, and `boolean`, each returning complete `Evolution` with per-segment source tags; result validation and heal reporting. | AC: golden tests per option; evolution completeness test (every output face, edge, and vertex is accounted for); invalid input returns an error, not a crash. |
| M3-02 | Naming foundation: `Name`, hash-consing, `NameRegistry`, `NameTable` construction for extrude, revolve, and boolean; `TopoRef` with exact and history-follow resolution. (Signature fallback and the 50-case suite are M4.) | AC: uniqueness invariant on all golden models; names identical across two recomputes and across save/load with caches deleted. |
| M3-03 | Features: `Extrude`, `CutExtrude`, `Revolve`, `CutRevolve`; `Body` and `Part`; reference planes (three default planes plus offset plane); sketch on plane and on face. | AC: unit and golden tests; save/reload/recompute test per feature. |
| M3-04 | Feature tree semantics: ordered features, edit any feature or sketch dimension, suppress and unsuppress, rollback bar, delete with dependents check, reorder with cycle check. | AC: tests for each operation including failure states: a failing feature shows `Failed`, downstream shows `SuppressedByUpstream`, the body shows the last good shape. |
| M3-05 | Units and parameters, first slice: `Quantity`, unit registry, expression parser, `Parameter` objects driving dimensions. (Configurations are M9.) | AC: parser tests including unit errors and cyclic expressions; a parameter change recomputes exactly the dependents; libFuzzer harness for the expression parser. |
| M3-06 | Incremental mesh streaming: per-session last-sent hashes, changed-bodies-only updates, tessellation cache, LOD 0 then LOD 1, back-pressure. | AC: test proves an edit to one body of a two-body part sends one body; undo is served from cache; superseded updates are dropped under back-pressure. |
| M3-07 | Selection and picking in the client: BVH picking, pre-selection highlight, face/edge/vertex/body filters, box selection, selection stable across recompute; snap descriptors. | AC: Vitest for pick-to-`TopoId` mapping and box selection; Playwright: select a face, edit an upstream dimension, the same face is still selected. |
| M3-08 | UI: feature tree with status colours, edit-feature dialogs with live preview (provisional commands), rollback bar, sketch-on-face workflow, display modes, view cube, standard views, perspective/orthographic. | AC: Playwright flows in browsers and desktop. |
| M3-09 | Projected and converted edges into sketches (from M2-11). | AC: a sketch referencing a model edge updates when the edge moves. |
| M3-10 | `test_models/bracket`: built by script through the public command API, with `bracket.requirements.yaml` (checked from M9; schema-validated now). | AC: golden values for volume, area, face count, and bounding box recorded and checked in CI. |
| M3-11 | Latency and performance benchmarks: feature edit to viewport on localhost; rebuild time; frame time. | AC: bracket dimension edit to updated viewport under 200 ms on localhost on the reference machine, measured and recorded; regressions fail CI above a threshold. |
| M3-12 | Golden-model, persistence, and replay coverage for all M3 features; documents updated. | AC: replay of a recorded bracket modeling session yields an identical model. |

**M3 acceptance (from the specification)**: build a bracket, edit the base
sketch dimension, and the model rebuilds correctly in both desktop and
browser. Demonstrated by a Playwright test on every target that builds the
bracket through the UI, edits the base dimension, and asserts the core's
reported volume, bounding box, and face count against the golden values for
the new dimension.

---

## Dependencies between milestones

```mermaid
flowchart LR
  M0 --> M1 --> M2 --> M3 --> M4
  M1 -. "policy, audit, files" .-> M6
  M2 -. "solver core reused" .-> M7
  M3 -. "naming hooks" .-> M4
```

## What I need from you before M0 starts

1. Review and approve (or change) the decisions marked "needs review" in
   DECISIONS.md.
2. Self-hosted runners: an Apple Silicon Mac, a Windows machine, and a Linux
   machine registered against the repository, or agreement that macOS and
   Windows remain "unverified" until they exist.
3. Answers to the open cost questions in COSTS.md section 4.
4. Final product name and file extension, or agreement to keep the working
   names for now.
