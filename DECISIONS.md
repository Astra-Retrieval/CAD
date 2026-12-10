# DECISIONS

Design decisions with rationale and rejected alternatives. Append-only; a
reversed decision gets a new entry that supersedes the old one.

Status values: **proposed** (awaiting your review), **accepted**,
**superseded**. Everything below is *proposed* until you review the first-task
documents. Entries marked **needs review** deviate from, or go beyond, the
literal specification and should be looked at first.

---

### D-001 Internal units are millimetres, radians, and kilograms
Status: proposed.
Rationale: OCCT, STEP, and mechanical drawings are millimetre-native; a single
internal unit system removes conversion from every kernel call.
Rejected: SI metres internally (every kernel call and every tolerance would be
scaled by 1000, and OCCT's absolute tolerances assume millimetre-scale
models).

### D-002 Three named tolerances instead of one (needs review)
Status: proposed.
Decision: kernel precision stays at OCCT's 1e-7 mm; the specified modeling
tolerance of 1e-6 m (1e-3 mm) is used for model-level comparison; angular
1e-9 rad above the kernel.
Rationale: forcing 1e-3 mm into OCCT as its working precision degrades
booleans and blends and inflates shape tolerances with every operation.
Rejected: a single global 1e-6 m tolerance applied to the kernel.

### D-003 Broker and sandboxed engine processes (needs review)
Status: proposed.
Decision: the one core binary runs as a broker (network, identity, policy,
audit, keys, storage) and as sandboxed child roles (document engine, import
worker, script host, local AI). The engine process split lands in M1; M0 hosts
the engine in-process behind the same interface.
Rationale: makes "no model data leaves except through the policy service"
structural, contains OCCT crashes and parser exploits, and isolates users from
each other in server mode. Still "one binary, two modes".
Cost: IPC overhead for meshes (mitigated with shared memory or pipes on the
same host) and more work in M1.
Rejected: a single process with in-process modules (a kernel crash takes down
every user; a parser exploit has the keys and the network); separate binaries
per role (more artifacts to sign and ship).

### D-004 UI framework: React
Status: proposed.
Rationale: the viewport is rendered imperatively outside the framework, so the
framework's job is panels, trees, dialogs, and the admin console. For that,
React offers the largest pool of security-reviewed, MIT-licensed tooling and
test support (Vitest, Playwright, ESLint rules that ban unsafe HTML), long-term
API stability, and escape-by-default rendering. Performance-sensitive paths do
not go through it.
Rejected: Solid (MIT; faster fine-grained updates and a smaller runtime, but a
smaller ecosystem and fewer maintainers, which matters for a long-lived
security-sensitive product); Svelte (MIT; compiler-centred, smaller pool of
strict-TypeScript lint tooling); no framework (too much bespoke UI code).
State store: Zustand (MIT), because the store is a thin mirror of core state.

### D-005 Python runs out of process as an API proxy (needs review)
Status: proposed.
Decision: CPython with pybind11 is embedded in the sandboxed `script-host`
role of the core binary. The `astracad` module forwards every call to the
broker as a command or query.
Rationale: CPython cannot be sandboxed in-process; any in-process embedding
gives scripts the memory of the whole core, including keys. The proxy design
also guarantees that the documented public API is the only API.
Rejected: in-process embedding with restricted builtins (known to be
escapable); a non-Python scripting language.

### D-006 Network stack: Boost.Asio/Beast with OpenSSL
Status: proposed.
Rationale: Boost licence, mature, handles HTTP and WebSocket in one library,
available in vcpkg, sanitizer-friendly.
Rejected: uWebSockets (Apache-2.0, fast, but a less conventional API and its
own TLS and event-loop layers to audit); libwebsockets (LGPL-2.1 with
exceptions in older versions, MIT in newer; more C-style surface); gRPC (heavy,
and browsers cannot speak native gRPC).

### D-007 Native file container: custom chunked AEAD stream, not ZIP
Status: proposed.
Rationale: libsodium's secretstream authenticates chunk order and truncation,
which ZIP-level encryption does not; the plaintext header leaks nothing about
the design; the format is small enough to fuzz thoroughly.
Rejected: encrypted ZIP (weak or non-standard encryption, plaintext file
names); SQLite with an encryption extension (the standard one is paid).

### D-008 "Identical file from desktop or browser" means identical plaintext
Status: proposed, needs review.
Decision: the decrypted required entries are byte-identical for the same
document state; ciphertext differs per save because keys and nonces are
random.
Rejected: deterministic encryption (nonce reuse is a cryptographic defect).

### D-009 Edges are named as intersections of named faces
Status: proposed.
Rationale: face identity anchored in generating history is the most stable
thing available; edge identity derived from it survives re-tessellation and
reordering. History-derived edge names are kept as aliases.
Rejected: index-based or purely geometric naming (the classic failure mode);
purely history-based edge names (OCCT history for edges is incomplete in
several algorithms).

### D-010 Mesh compression: quantization plus zstd, off on loopback
Status: proposed.
Rationale: quantization gives most of the size win at trivial cost; zstd is
far faster than deflate; loopback transfer is a memory copy, so compressing
there only adds latency.
Rejected: Draco (Apache-2.0, but a larger WASM decoder and slower encode for
frequently changing meshes); deflate via the browser's `DecompressionStream`
(no extra dependency, but slower to encode in the core).

### D-011 Desktop end-to-end testing approach (needs review)
Status: proposed. See RISKS.md R-12.
Decision: Playwright over CDP on Windows; `tauri-driver` on Linux with shared
test bodies; on macOS the full suite in Playwright WebKit against the real
sidecar plus a packaged-app smoke test through accessibility automation.
Rationale: no tool can attach Playwright to WKWebView or WebKitGTK.
Rejected: shipping a test-only remote-control bridge inside the app (adds
attack surface, and release builds would differ from tested builds);
replacing Tauri with Electron (bundles Chromium, larger, and diverges from
the specified stack).

### D-012 CI is orchestrator-agnostic scripts
Status: proposed.
Rationale: protects the zero-cost constraint against changes in any CI
vendor's pricing and lets the same commands run on a developer machine.
Rejected: logic embedded in workflow YAML.

### D-013 Imports run in a sandboxed worker process
Status: proposed.
Rationale: STEP, IGES, and mesh parsers are the largest untrusted-input
surface; fuzzing reduces bugs, sandboxing contains the ones that remain.
Rejected: in-engine import guarded only by fuzzing.

### D-014 In-house DXF reader and writer
Status: proposed.
Rationale: the widely used C++ DXF library is GPL. The needed subset is small
and well suited to fuzzing.
Rejected: libdxfrw (GPL); converting through an external tool.

### D-015 PDF through libharu; drawings rendered in the core
Status: proposed.
Rationale: OCCT has no suitable vector PDF writer for drawing sheets; libharu
is zlib-licensed and small. Rendering in the core means export does not
depend on any browser and is covered by the same policy path.
Rejected: browser print-to-PDF (bypasses core policy enforcement and varies
by browser).

### D-016 Review images are software-rendered hidden-line views
Status: proposed.
Rationale: keeps the core headless (no GPU or display on servers) and makes
images deterministic.
Rejected: client screenshots (client is untrusted and output varies by GPU);
OCCT's OpenGL visualization (requires a GL context and pulls in modules we
exclude).

### D-017 Expression language is an in-house parser
Status: proposed.
Rationale: a few hundred lines, fully fuzzable, unit-aware, and no
code-execution surface.
Rejected: evaluating expressions with Python (would make every dimension a
script-policy decision); third-party expression libraries (most lack unit
awareness).

### D-018 Server state in SQLite with application-level encryption
Status: proposed.
Rationale: public domain, single file, no service to run, fits the
single-binary deployment.
Rejected: PostgreSQL (free, but a second service to deploy and secure);
SQLite Encryption Extension (paid).

### D-019 Working names
Status: proposed, needs review.
"Astra CAD", binary `astracad-core`, extension `.astracad`, proto package
`astra.cad.v1`, C++ namespace `astra`. Placeholders until you choose.
