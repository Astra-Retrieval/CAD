# DECISIONS

Design decisions with rationale and rejected alternatives. Append-only; a
reversed decision gets a new entry that supersedes the old one.

Status values: **proposed** (awaiting your review), **accepted**,
**superseded**. D-001 to D-019 were **accepted** by the owner on 2026-12-10
("All decisions approved, start M0"); their individual status lines predate
that approval. D-020 to D-031 were made during M0 and were **accepted** by
the owner on 2026-12-10 ("D-020 to D-031 approved, start M1"); their status
lines also predate the approval. D-032 to D-040 were made during M1 part 1 and were **accepted**
by the owner on 2026-12-10 ("D-032 to D-040 approved, continue M1"); their
status lines predate the approval. D-041 onward were made during M1 part 2
and are *proposed* until you review them. Entries marked **needs
review** deviate from, or go beyond, the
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

---

## Decisions made during M0

### D-020 M0 server authentication is a single access token (temporary)
Status: proposed, needs review.
Decision: until accounts exist (M1), server mode authenticates the API with
one 256-bit access token read from a file that must have mode 0600. The
browser user pastes it once per page load; it is held only in memory and sent
in `Hello`.
Rationale: M0 must show the cube in a browser against a real server without
shipping an unauthenticated endpoint, and without inventing a throwaway
account system. The same `Hello.token` field carries the desktop per-session
token.
Rejected: no authentication on loopback only (the acceptance test needs TLS
on a real listener); HTTP basic authentication (credentials in every request
and in browser storage).
Superseded by: user accounts, sessions, and one-time WebSocket tickets in M1.

### D-021 The vendored mirror rebuilds GitHub source archives from git
Status: proposed.
Decision: `tools/mirror/vcpkg_asset.py` serves vcpkg downloads from the local
mirror; on a miss it fetches the tagged commit with git, recreates the archive
with `git archive | gzip -n`, and accepts it only if the SHA-512 pinned in the
port matches. Plain HTTPS download is the last resort.
Rationale: it produces byte-identical archives, so the pinned hashes are the
only trust anchor, and it works where archive downloads are blocked but git
access is allowed.
Rejected: trusting unpinned downloads; committing 130 MB of archives to the
repository.

### D-022 vcpkg uses its built-in registry at a pinned commit
Status: proposed.
Decision: no `default-registry` in `vcpkg-configuration.json`. The registry is
the vcpkg checkout itself at `ASTRA_VCPKG_COMMIT`, and `builtin-baseline` in
`vcpkg.json` names the same commit. A lint rule keeps the three in step.
Rationale: a git registry makes vcpkg contact GitHub on every run. The offline
proof caught this.

### D-023 Sanitizer builds use sanitizer-instrumented protobuf and Abseil
Status: proposed.
Decision: a second, small vcpkg manifest (`third_party/vcpkg/sanitizer`) and
two triplets build protobuf and Abseil with ASan and with TSan. The `asan`,
`tsan`, and `fuzz` presets refuse to configure without them.
Rationale: those libraries change inline code, and under TSan class layout,
when a sanitizer is active. Mixing was observed to crash inside protobuf.
Rejected: building all dependencies per sanitizer (two more 25-minute OCCT
builds for no benefit, since OCCT's ABI does not depend on the sanitizer);
suppressing the crash.

### D-024 Licence gates are our own scripts, not cargo-deny
Status: proposed. Amends the tooling named in THIRD_PARTY_LICENSES.md.
Decision: `tools/license-check/deps.py` evaluates SPDX expressions for the
vcpkg, Cargo, and npm trees against one allowlist and also writes the
CycloneDX bill of materials and the notice file. The npm tree additionally
goes through `npm-licenses.mjs`.
Rationale: one policy in one place, no extra tool to install or mirror, and
the evaluator has seeded-failure tests. Security advisory scanning
(`cargo audit`, `npm audit`) needs network access to advisory databases and
is scheduled with the supply-chain work in M11.

### D-025 The no-network gate traces system calls
Status: proposed.
Decision: on Linux the gate runs the packaged desktop app and the bare
sidecar under `strace` and fails on any non-loopback address, any name
resolution, or any listener off loopback. The checker has tests that make
each forbidden call for real and require it to be caught.
Rationale: a network namespace only proves the app survives without a
network; tracing proves it never tries. macOS and Windows equivalents
(packet-filter or firewall based) are planned with their runners.
Note: connections to the local D-Bus system bus are local inter-process
communication and are allowed.

### D-026 Desktop tests on Linux use tauri-driver through a small WebDriver client
Status: proposed. Implements D-011 for Linux.
Decision: `tests/desktop` drives the release binary taken from the built
`.deb` through `tauri-driver` with a standard-library WebDriver client. The
browser suite stays in Playwright. Test bodies are not yet shared between the
two; the shared adapter in D-011 is deferred until there are enough tests to
justify it (M2).
Rationale: no test hook exists inside the app, so the tested binary is the
shipped binary.

### D-027 CI is dormant until enabled, and keeps outputs on the runner
Status: proposed.
Decision: the workflow runs only when the repository variable
`ASTRA_CI_ENABLED` is `true`, uses self-hosted runners only, and copies build
outputs to the runner's disk instead of GitHub artifact storage.
Rationale: nothing queues before runners exist, and no metered GitHub
resource (minutes or storage) is used.

### D-028 Only four protocol files exist in M0
Status: proposed. Narrows task M0-06.
Decision: `common`, `session`, `geometry`, and `envelope` are defined. The
document, command, event, requirements, and review messages sketched in
ARCHITECTURE.md are added in the milestone that implements them.
Rationale: an unimplemented message in a versioned API is a promise that
breaking-change checks then defend. `buf lint` runs now; `buf breaking`
starts when M0 merges and there is a baseline to compare against.

### D-029 Shutdown uses Asio signal handling and raw standard-input reads
Status: proposed.
Decision: termination signals are handled by `boost::asio::signal_set`, and
the sidecar watches standard input with raw descriptor reads.
Rationale: two real shutdown hangs were found by the tests. Reading standard
input through C++ streams held a stream lock that process exit then waited
on; and stopping the I/O context from a plain signal handler can deadlock on
the scheduler lock.

### D-030 Allowlist additions: Unicode-3.0 and MPL-2.0 in the Rust tree
Status: proposed, needs review.
Decision: `Unicode-3.0` (permissive, used by the ICU crates Tauri depends on)
is added to the allowlist. Five Rust crates under MPL-2.0 (CSS parsing used by
Tauri) are accepted unmodified under the existing MPL rule.
Rationale: both are free for closed-source commercial use; MPL-2.0 obligations
apply only to modified MPL files, and we modify none.

### D-031 The Linux AppImage is for internal use until its bundled libraries are audited
Status: proposed, needs review. See RISKS.md R-16.
Decision: the `.deb` is the supported Linux package (it uses the system
WebKitGTK and bundles only our binaries and OCCT). The AppImage is built and
tested, but it bundles 200-odd distribution shared libraries chosen by the
Tauri bundler; it must not be distributed outside the company until each has
been checked.

---

## Decisions made during M1

### D-032 M1 starts before M0 is verified on macOS, Windows, Firefox, and Safari
Status: accepted (owner instruction, 2026-12-10: "start M1").
Context: the specification says a milestone must pass on every platform before
the next begins. Only Linux and Chromium can be run from the development
container, and no self-hosted runners are registered yet.
Decision: M1 work proceeds on Linux. M0 and M1 both stay **open** in
PROGRESS.md until the runners have passed them; nothing is reported as passing
on a platform where it has not been run.
Consequence: platform defects will be found later than the specification
intended, and may need rework in M1 code. The M1 code so far (document model)
has no platform-specific parts, which limits that exposure.

### D-033 JSON form of property values; strict JSON reading
Status: proposed.
Decision: a property value is written as `{"type": "<TypeName>", "value": ...}`.
Integers whose magnitude exceeds 2^53, and every object id, are written as
decimal strings, because JavaScript and many other JSON readers silently lose
precision above 2^53. The reader refuses the lossy form (a bare number above
2^53), non-canonical decimal strings, duplicate keys, nesting deeper than 64,
invalid UTF-8, unknown or missing keys, and trailing text. Free-form `Json`
properties are stored as canonical text (sorted keys, no whitespace).
Library: nlohmann/json 3.12.0 (MIT, header-only), already on the approved list
in THIRD_PARTY_LICENSES.md section 2; it is used only inside `core/doc`.
Alternatives rejected: untagged values typed by the descriptor (a recording or
file would not be readable without the exact type registry that wrote it);
Boost.JSON (already in the tree, but it has no strict duplicate-key hook and
does not sort keys).
Note: the canonical form for the *file format* (M1-11) will be specified
there; it must agree with this one.

### D-034 Objects are data plus a type descriptor, not a C++ class per feature (needs review)
Status: proposed.
Decision: an object is `{id, type name, name, properties, suppressed}` and its
behaviour comes from a `TypeDescriptor` (property list with types, defaults,
dimension and enum constraints, and an `execute` function) looked up in a
`TypeRegistry`. ARCHITECTURE.md section 6 sketched an `Object` base class.
Why: every object can be validated, serialized, diffed, hashed, undone, and
replayed by one generic code path; snapshots can share immutable object data;
plug-in and Python-defined types (M9) register descriptors instead of linking
C++ subclasses; and no proprietary feature logic needs virtual dispatch across
a module boundary.
Deferred, and recorded so they are not forgotten:
- `SketchData` is not a property type yet; it arrives with the sketcher (M2).
- `Quantity.expression` is stored as text only. Dependencies created by
  expressions arrive with the parameter engine (M4); until then dependencies
  come only from reference properties.
- The `RolledBack` status exists in the enum but nothing sets it until the
  feature-tree rollback bar (M3).
- `TopoRef` names are opaque strings until topological naming (M3).

### D-035 Snapshots, revisions, and ids
Status: proposed.
Decision: the document publishes an immutable `Snapshot` after every change;
readers and observers hold `shared_ptr<const Snapshot>`. A snapshot copies the
id-to-object map (pointers, not objects), so a commit costs O(number of
objects). The revision increases on every model change, including undo, redo,
and previews. Object ids are never reused: the id counter does not go back on
undo or when a preview is discarded, which is also what makes replay produce
identical ids.
Trade-off: O(n) per commit is simple and correct. It has not been profiled on
large documents yet; the only data point is that creating, committing,
cycle-checking, and recomputing a 20,000-object chain in one transaction takes
about 0.2 s in the unit tests. A persistent map would make a commit O(log n);
that change is internal and will be made if profiling of large assemblies (M5)
calls for it.

### D-036 Provisional transactions
Status: proposed.
Decision: a preview is applied like a commit (visible to observers, recomputed)
but is not an undo step. A new preview replaces the previous one and always
starts from the state before any preview. Accept turns the current preview
into exactly one undo step; discard restores the prior state. While a preview
is active, commits, undo, and redo are refused with a clear message rather
than silently discarding the preview.

### D-037 Change detection compares exactly, not within tolerance (needs review)
Status: proposed.
Context: the engineering rules say "use tolerance-aware comparisons
everywhere".
Decision: geometric comparisons use the named tolerances. *Change detection*
(is this property value the one already stored, did this output change) is
bitwise instead.
Why: with a tolerance, an edit smaller than the tolerance would be silently
ignored (the user types 10.0000001 and the model keeps 10), and the early
cut-off could keep stale geometry. Exact comparison can only cause an
unnecessary recompute, never a wrong result.

### D-038 Recompute scheduling
Status: proposed.
Decision: recompute takes the Dirty objects, orders them into dependency
levels, and runs each level on plain threads (no third-party task library).
An object is re-executed only if its own data changed or the output hash of a
dependency differs from the one it last consumed; otherwise it is marked up to
date without running (early cut-off). A failed or user-suppressed object makes
its dependents `SuppressedByUpstream`. Cancellation keeps finished work and
leaves the rest Dirty. An object whose `execute` throws becomes Failed.
Limitation: parallelism is per level, so a long object delays the next level
even for unrelated branches. A work-stealing scheduler is a later optimization
if profiling shows it matters.

### D-039 Commands, events, recording, and observers
Status: proposed.
Decision: commands are JSON (`{"command", "args", "base_revision"?}`) handled
by a registry inside `core/doc`. Order of checks: size, strict parse, known
command, argument shape, authorization hook, `base_revision`, then the handler.
Authorization is checked before the revision so that a denied caller learns
nothing about document state. Every command yields exactly one event (schema
version 1) with outcome `ok`, `rejected`, `conflict`, or `denied`.
- The recorder receives each event as one JSON line, including the canonical
  request. A request that could not be read is recorded as `null`, never
  verbatim (it may be megabytes of hostile bytes).
- The recording contains model data. The core does not write it anywhere
  itself; the sink that persists it must encrypt it (M1-11 and M1-18).
- Observers get events through per-observer bounded queues on their own
  threads. A full queue drops the notification for that observer only; it
  sees the gap in the sequence number and resynchronizes from the next view.
  This is deliberate: an observer must never be able to stall or exhaust the
  core. The audit log (M1-14) is **not** an observer; it will be a synchronous
  sink that fails closed.
- Not yet done: exposing commands and `Subscribe` over the Protobuf API
  (comes with M1-16 and M1-17, which need authentication first).

### D-040 M1 is delivered in reviewable slices
Status: proposed.
Decision: M1 has 19 tasks. They are delivered as several pull requests, each
green on its own: (1) document model core, M1-01 to M1-08 plus the value and
command fuzzers; (2) cryptography, key service, and file format, M1-10 to
M1-12 and M1-18; (3) policy, audit, identity, and server authentication, M1-13
to M1-16; (4) engine process split and sandbox, M1-09; (5) user interface and
documentation, M1-17 and M1-19. M1 is complete only when all five are merged
and the acceptance tests pass on every platform.

### D-041 Cryptography module and algorithm choices
Status: proposed.
Decision: `core/crypto` is the only code that calls libsodium, and it only
calls high-level libsodium constructions; no primitive is implemented here.
File and key encryption: XChaCha20-Poly1305 (random 192-bit nonce, so nonce
reuse is not a practical concern). Streams: libsodium secretstream. Passphrase
keys: Argon2id, default 3 passes over 256 MiB, with accepted bounds of 2
passes and 64 MiB (minimum) to 10 passes and 1 GiB (maximum); parameters read
from a file outside these bounds are refused, so a crafted file can neither
weaken the derivation nor exhaust memory. Hashing: BLAKE2b-256. Recipient
slots: X25519 sealed boxes. Signatures: Ed25519. Keys live in `Secret<N>`
(locked, guarded memory, zeroed on release).
Limitation: passphrases reach the core as ordinary strings for now and are
not held in guarded memory. This is fixed when the passphrase prompt is built
(M1-17).
Rejected: AES-GCM (needs hardware support for constant-time speed and has a
96-bit nonce); writing any primitive ourselves (forbidden by the
specification).

### D-042 Key service scope in this slice (needs review)
Status: proposed.
Decision: `KeyService` exposes key id, wrap, and unwrap; the key-encryption
key never leaves it. Two backends exist: an in-memory one (tests, and the
engine once the broker hands it a key) and a **sealed key file** protected by
a passphrase (Argon2id plus XChaCha20-Poly1305, parameters authenticated,
file must be owner-only, creation never overwrites).
**Not built yet**: the operating-system keystores (macOS Keychain, Windows
DPAPI, Linux Secret Service) and PKCS#11 (the plan's SoftHSM2 acceptance
test). `openPlatformKeystore()` returns an explicit "not supported" error
that tells the user to choose a passphrase; it never falls back to a
plaintext key file, and a test proves that. Reason: each keystore needs its
platform to test on, and neither a Secret Service daemon nor SoftHSM2 is
installed in the build container. Installing SoftHSM2 (BSD-2-Clause, free) is
a question for you because it changes the build environment. Task M1-10 stays
open until these exist.

### D-043 Native file container, as built
Status: proposed.
Decision: the file is `magic | container version | header length | canonical
JSON header | encrypted stream`. The header holds the document id, schema
version, cipher name, chunk size, key slots, and the hash of the payload
manifest. Everything before the stream is authenticated as associated data of
the first chunk, and the header must be byte-for-byte canonical, so no header
bit can change without detection. The payload is compressed entries (zstd)
inside 64 KiB secretstream chunks; the last chunk carries the final tag, so
truncation, reordering, duplication, and removal of chunks are all detected.
Slot types: keystore, passphrase, and recipient (public key).
Deviations from ARCHITECTURE.md section 15, for you to confirm:
1. **Every save uses a fresh random document key.** Adding or removing a slot
   therefore rewrites the file, where section 15 said it would not
   re-encrypt. This is simpler, removes any nonce or key reuse question across
   saves, and means a removed recipient cannot open later versions. Cost: a
   full rewrite, which a save does anyway.
2. **Files are read and written whole, in memory**, capped at 1 GiB.
   Streaming input and output is deferred until documents are large enough to
   need it.
3. **Required entries only.** `document.json` is real; `naming.json`,
   `requirements.json`, and `security.json` are empty placeholders until the
   features that own them exist (M3, M10, and M1-13). `security.json` is not
   yet signed by a policy key. Cache entries (B-rep, meshes, thumbnail) are
   not written; a reopened document recomputes its geometry.
Errors: a failed authentication reports "damaged or modified" (code
Tampered); a wrong passphrase reports "not correct, or the file has been
modified" (code Denied), because the two cannot be told apart for a
passphrase slot; an unknown container version, cipher, or slot type, and a
newer schema, report "not supported" before any key is tried.

### D-044 Schema versions and migrations
Status: proposed.
Decision: the document schema version is in the clear header and in the
manifest. Opening an older file runs registered migrations one version at a
time on the decrypted JSON; a newer file is refused. The current version is
2. Version 1 existed only during development (objects had `label` and no
`suppressed`); it is kept as a real migration, with a committed fixture file
(`tests/fixtures/format/schema1.astracad`) that must open forever. A fixture
is added for every future schema version.

### D-045 Atomic save and backup
Status: proposed.
Decision: save writes a new owner-only temporary file in the same directory,
flushes it to disk, keeps the previous file as `<name>.bak` (hard link, or a
copy where links are unavailable), renames over the target, and flushes the
directory. A failed save leaves the previous file untouched. The Windows
code path is written but **has never been compiled or run**.

### D-046 Autosave store
Status: proposed.
Decision: autosave files are ordinary native files (same encryption, same
tamper detection) in an owner-only directory, one per document id, protected
by a keystore slot and carrying the revision they were taken at. Recovery
returns the model and revision; a damaged autosave file is reported, never
silently ignored. **Not built yet**: the timer that calls it, the recovery
prompt in the user interface, and the kill-and-recover acceptance test
(M1-17 and M1-09). Task M1-18 stays open.
