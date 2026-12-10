# PROGRESS

## Current state

- **Milestone**: **M0, implemented and passing on Linux x86-64. Not yet
  complete**, because the specification requires every milestone to work on
  all three desktop operating systems and in Chrome, Firefox, and Safari, and
  only Linux and Chromium could be run from this session (a Linux container).
  macOS, Windows, Firefox, and Safari are **unverified**, not passing.
- **What exists**: the monorepo, build system, pinned dependencies and
  vendored mirror, the C++ core (kernel adapter over OCCT, in-process engine,
  broker with sidecar and server roles), the Protobuf API skeleton, the React
  and three.js viewer, the Tauri shell, Linux packaging (`.deb`, AppImage,
  server archive), and the full CI pipeline as scripts.
- **What a user can do**: start the desktop app or open the server in a
  browser, see a 40 mm cube built and tessellated by OCCT, orbit, pan, and
  zoom it, and see the face, edge, or vertex under the pointer identified.
  There are no CAD features yet.
- **Next milestone (M1) must not start** until the M0 acceptance tests have
  passed on your macOS and Windows runners and in Firefox and Safari.

## Test results (actually run, 2026-12-10, Linux x86-64 container)

All from one run of `tools/ci/all.sh` on the final code, which ended with
`all stages: PASS`. The package and e2e stages were also run a second time on
their own and passed again.

| Stage | Result | Detail from the output |
|---|---|---|
| lint | PASS | OCCT containment, private OCCT linkage, deferred features off, empty desktop capability set, desktop CSP, no remote URLs in shipped sources, manifests in step, every version pinned, `buf lint` |
| build | PASS | Clang 18, warnings as errors; UI bundle gate: "no inline code, no source maps, no third-party origins" |
| test: C++ (Clang) | PASS | `100% tests passed, 0 tests failed out of 38` |
| test: C++ (GCC 13) | PASS | `100% tests passed, 0 tests failed out of 38` (run separately with the `gcc` preset) |
| test: UI | PASS | `Test Files 3 passed (3)`, `Tests 17 passed (17)`; type check and ESLint clean |
| test: end-to-end, negative, and gate self-tests | PASS | `60 passed` (24 against the real core binary, 12 network-checker, 24 licence-policy) |
| analysis | PASS | clang-tidy on 11 files and cppcheck, no findings; 3 narrow suppressions, each with its reason in the code |
| sanitizers: ASan with UBSan | PASS | unit `38 of 38`; end-to-end against the instrumented core `24 passed` |
| sanitizers: TSan | PASS | unit `38 of 38`; end-to-end against the instrumented core `24 passed` |
| fuzz (60 s each) | PASS | session 1,551,635 runs; mesh decoder 1,684,295 runs; HTTP path and origin 2,282,518 runs; no findings |
| licenses | PASS | `406 cargo, 164 npm, 69 vcpkg; all on the allowlist`; bill of materials with 636 components |
| package | PASS | see "Package and end-to-end" below |
| e2e | PASS | see "Package and end-to-end" below |
| offline mirror proof | PASS | inside a network namespace with no interfaces: 67 of 67 archives in the mirror, `npm ci --offline` for all three trees, `cargo fetch --offline` |

### Package and end-to-end

Outputs in `build/dist` (not committed):

| File | Size |
|---|---|
| `Astra CAD_0.1.0_amd64.deb` | 19.9 MB |
| `Astra CAD_0.1.0_amd64.AppImage` | 96.4 MB |
| `astracad-server-0.1.0-linux-x86_64.tar.gz` | 17.9 MB |
| `astra-cad.cdx.json` (CycloneDX bill of materials) | 242 kB |
| `licenses.txt`, `SHA256SUMS` | |

The package stage also checks that the core is stripped, has no debug
sections, loads no shared library other than OCCT and the C and C++ runtimes,
and that the UI bundle has no source maps. Release signing was skipped because
no key was supplied (by design).

End-to-end output:

- Browser (Chromium, server mode over TLS): `6 passed` (cube shown and
  orbited, hover reports a face, every request stays on the serving origin
  with no CSP violation, full security header set, wrong token refused,
  malformed token rejected before any connection).
- Desktop (the binary from the built `.deb`, through `tauri-driver`):
  `6 passed` (cube shown from the sidecar, hover reports a face, orbit changes
  the picture, no global Tauri object in the webview, sidecar listens on
  loopback only and the token is in neither its command line nor its
  environment, sidecar exits when the app closes).
- No-network gate: checker self-tests `12 passed`; bare sidecar
  `1 address-bearing calls, 0 violations`; packaged desktop app with the cube
  on screen (`28.9% of the window is lit`)
  `350 address-bearing calls, 0 violations`; `no-network: PASS`.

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

No test is failing, skipped, or disabled.

## Session log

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

1. **Owner**: review the M0 pull request and decisions D-020 to D-031.
2. **Owner**: register the three self-hosted runners (docs/CI.md) and set
   `ASTRA_CI_ENABLED`. This is the only way M0 can be completed.
3. First runner results: fix whatever the macOS and Windows jobs turn up
   (expect packaging and path issues), run Firefox and WebKit, record GPU
   benchmark numbers.
4. When all three runners are green: declare M0 done and begin M1 at task
   M1-01.

## Open questions for the owner

1. Runners: when will the Mac, Windows, and Linux machines be available?
2. D-031: is an internal-only AppImage acceptable for now, with `.deb` as the
   supported Linux package?
3. D-030: are Unicode-3.0 and unmodified MPL-2.0 Rust crates (pulled in by
   Tauri) acceptable? They are free for closed-source commercial use.
4. The open cost questions in COSTS.md section 4 still stand.
