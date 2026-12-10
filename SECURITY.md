# SECURITY

Status: **threat model plus the M0 controls.** Updated every milestone. Most
controls described here are still the design. The ones delivered in M0 are
listed in section 16 with the tests that prove them; everything else is not
implemented yet. Each control is listed with the milestone that delivers it
and the negative test that proves it (section 13).

Contents

1. Assets, actors, and assumptions
2. Trust boundaries
3. STRIDE: desktop sidecar deployment
4. STRIDE: server deployment
5. Key management
6. File encryption format
7. Audit log
8. Web security controls (OWASP ASVS Level 2)
9. Process sandboxing and scripting
10. Supply chain, build integrity, and plug-ins
11. Policy model
12. Offline guarantee and network controls
13. Negative-test matrix
14. Product licensing
15. Residual risks and explicit non-claims
16. Implementation status after M0

---

## 1. Assets, actors, and assumptions

**Assets**, in priority order:

1. Model data: geometry, parameters, feature history, drawings, requirements.
2. Keys: document data keys, key-encryption keys, policy signing key, audit
   signing key, license signing key (the last never ships).
3. Credentials and sessions: password hashes, TOTP secrets, session tokens,
   the sidecar token.
4. Integrity of policy, markings, permissions, and the audit log.
5. Our proprietary code and algorithms.
6. Availability of the service to legitimate users.

**Actors**:

| Actor | Description |
|---|---|
| Authorized user | Engineer with a valid account and some permissions. May be careless or malicious (insider). |
| Administrator | Defines policy, users, and keys. Trusted, but every action is audited. |
| Remote attacker | Network position against the server; no account. |
| Authenticated attacker | Has a low-privilege account and wants more. |
| Local attacker | Another process or user on the desktop user's machine. |
| Malicious content | A crafted STEP/IGES/DXF/STL/3MF/OBJ/native file, script, plug-in, or requirements document. |
| Thief | Has a stolen laptop, disk, or backup. |
| Supply-chain attacker | Compromised dependency, build tool, or model file. |

**Assumptions**:

- The operating system kernel and the hardware are trusted.
- On desktop, a process running as the *same OS user* with debugger rights can
  read the core's memory. No user-mode application can prevent that; we raise
  the cost and say so in section 15.
- libsodium, OpenSSL, and the OS keystores are correct.
- The administrator protects the policy signing key and the server host.

---

## 2. Trust boundaries

```mermaid
flowchart TB
  subgraph U["Untrusted"]
    BR["Browser / webview UI"]
    FF["Foreign files, scripts, plug-ins, requirement documents"]
    NET["Network"]
  end
  subgraph B["Broker: trusted computing base"]
    TR["Transport: TLS, token, Origin, rate limits"]
    VAL["Message validation"]
    ID["Identity and sessions"]
    POL["Policy service"]
    AUD["Audit log"]
    KEYS["Key service"]
    STORE["Storage: encrypted documents, server state"]
  end
  subgraph S["Sandboxed, semi-trusted children"]
    ENG["Engine (OCCT)"]
    IMP["Import worker"]
    PY["Script host"]
    LLM["Local AI"]
  end
  subgraph OSB["OS and hardware"]
    KS["OS keystore / HSM via PKCS#11"]
    DISK["Disk"]
  end
  BR -->|"TB1"| TR
  NET -->|"TB1"| TR
  TR --> VAL --> ID --> POL
  POL --> AUD
  POL -->|"TB2"| ENG
  FF -->|"TB3"| IMP
  POL -->|"TB3"| IMP
  POL -->|"TB4"| PY
  POL -->|"TB5"| LLM
  KEYS -->|"TB6"| KS
  STORE -->|"TB7"| DISK
```

| Boundary | Crossing | Controls |
|---|---|---|
| TB1 client to broker | Every API message | TLS (server) or loopback + token + Origin check (desktop); size limits; schema validation; authentication; rate limits. **The client is never trusted to enforce anything.** |
| TB2 broker to engine | Commands in, diffs and meshes out | Engine is sandboxed with no network and no file system; it cannot exfiltrate. The broker validates the engine's output framing. |
| TB3 foreign file to import worker | Untrusted bytes | Sandbox, resource limits, fuzzed parsers, result re-validated before use. |
| TB4 broker to script host | Script text in, API calls out | Sandbox; API calls re-enter through TB1-equivalent validation and policy as the script's user. |
| TB5 broker to review provider | Model summary out, feedback in | Policy gate per provider and document; full request and response audited; response post-validated. |
| TB6 broker to keystore | Key wrap and unwrap | Keys referenced by handle; raw key-encryption keys stay in the keystore or HSM where the backend supports it. |
| TB7 broker to disk | All persistent data | Everything written is encrypted and authenticated; temporary files likewise. |

---

## 3. STRIDE: desktop sidecar deployment

| # | Category | Threat | Mitigation | Milestone |
|---|---|---|---|---|
| D-S1 | Spoofing | Another local process connects to the sidecar's port. | Loopback bind only; 32-byte random per-session token passed on stdin, compared in constant time; connection dropped on first invalid message; `Origin` allowlist. | M0 |
| D-S2 | Spoofing | A malicious web page in the user's browser connects to `ws://127.0.0.1:<port>`. | `Origin` check rejects non-app origins; token is unknown to the page; ephemeral port. | M0 |
| D-S3 | Spoofing | A fake sidecar binary is placed next to the app. | Shell verifies the sidecar's Ed25519 signature (our key, embedded in the shell) before launch. | M11 |
| D-T1 | Tampering | A native file is modified on disk. | Authenticated encryption over every chunk and the header; open fails with a clear tamper error. | M1 |
| D-T2 | Tampering | A user strips a document marking or edits its ACL offline. | Security metadata is signed by the organization policy key; when policy requires signed metadata the core refuses unsigned or mis-signed documents. See residual risk 15.2. | M1, M8 |
| D-T3 | Tampering | Local policy file is edited to loosen restrictions. | Policy bundles are signed (Ed25519) by the administrator's policy key; the core verifies before applying and falls back to the built-in restrictive default on failure, reporting it. | M1 |
| D-T4 | Tampering | Audit log is edited or truncated. | Hash chain plus periodic signed checkpoints; verification tool; see section 7. | M1 |
| D-R1 | Repudiation | A user denies exporting a design. | Export cannot occur without a `Permit`, and issuing a `Permit` writes the audit record first. | M1, M6 |
| D-I1 | Information disclosure | Laptop or disk theft. | Files, autosave, crash data, and temp files encrypted at rest; key-encryption keys in the OS keystore, which is locked with the user's login. | M1 |
| D-I2 | Information disclosure | Secrets in logs, console, or crash dumps. | Secret-bearing types are non-printable (`Secret<T>` has no stream operator, zeroizes on destruction, memory locked with `sodium_mlock`); log API accepts only allow-listed field types; core dumps disabled (`RLIMIT_CORE=0`, `MADV_DONTDUMP`, Windows error-reporting opt-out); our own crash handler writes an encrypted minidump locally only. | M1, M11 |
| D-I3 | Information disclosure | The app phones home. | No telemetry or updater code exists in the default build; outbound sockets are denied in the broker unless a `Permit` for `NetworkAccess` exists; CI no-network test. | M0 |
| D-I4 | Information disclosure | Geometry leaves through the clipboard, print, or export. | Each is a policy action enforced in the core. The client can only obtain exportable bytes by presenting a transfer ticket that the broker issues after `authorize()`. | M1, M6, M8 |
| D-I5 | Information disclosure | A script reads files or opens sockets. | Script host sandbox (section 9): no network, approved paths only. | M9 |
| D-D1 | Denial of service | A crafted import file crashes or hangs the app. | Import worker with CPU, memory, and wall-clock limits; fuzzing; a crash loses only the import. | M6 |
| D-D2 | Denial of service | A kernel crash loses work. | Engine process isolation; encrypted autosave; crash recovery on restart. | M1, M11 |
| D-E1 | Elevation of privilege | Memory corruption in OCCT or an importer via crafted input. | Parsing happens in sandboxed children with no network, no keys, and no file system; hardened build flags (PIE, RELRO, stack protector, CFI where available, `_FORTIFY_SOURCE`); sanitizers and fuzzing in CI. | M0, M6 |
| D-E2 | Elevation of privilege | A malicious plug-in or script runs with app privileges. | Plug-in signatures verified before load; scripts disabled, or restricted to signed scripts, by policy; script host has no privileges to elevate into. | M9, M11 |
| D-E3 | Elevation of privilege | Webview content escapes into the Rust shell. | Tauri capabilities restricted to the minimum (get connection info, file dialogs); no shell `execute`, no arbitrary file-system API exposed; strict CSP in the webview; no remote content ever loaded. | M0 |

---

## 4. STRIDE: server deployment

| # | Category | Threat | Mitigation | Milestone |
|---|---|---|---|---|
| S-S1 | Spoofing | Credential stuffing or brute force. | Argon2id hashes; per-account and per-IP rate limits with exponential back-off; temporary lockout; optional TOTP; generic failure messages; every attempt audited. | M1, M12 |
| S-S2 | Spoofing | Session hijack. | 256-bit random session IDs; cookies `Secure`, `HttpOnly`, `SameSite=Strict`, `__Host-` prefix; idle and absolute timeouts; rotation on login and privilege change; server-side revocation. | M1 |
| S-S3 | Spoofing | Cross-site WebSocket hijacking. | `Origin` must equal the server's own origin; the WebSocket additionally requires a one-time, short-lived ticket obtained over an authenticated, CSRF-protected request. | M1 |
| S-S4 | Spoofing | Server impersonation / man in the middle. | TLS 1.3 (1.2 minimum, AEAD suites only) mandatory off-loopback; HSTS; the server will not start on a non-loopback address without a certificate. | M0 |
| S-T1 | Tampering | CSRF on state-changing HTTP endpoints. | `SameSite=Strict` plus a synchronizer token header on every non-GET request; state changes are never GET. | M1 |
| S-T2 | Tampering | Malformed or hostile API messages. | Size cap before parse; protobuf parse; per-message validator; fuzzed. Unknown or invalid input closes the request with `INVALID_MESSAGE`. | M0+ |
| S-T3 | Tampering | One user alters another's document. | Every command passes `authorize()` with the document's ACL; engines are per document. | M1 |
| S-T4 | Tampering | Stored XSS through object names, requirement text, annotations, or AI feedback. | React escapes by default; `dangerouslySetInnerHTML` banned by ESLint; SVG built from typed geometry, never from strings; CSP without `unsafe-inline` or `unsafe-eval`; Trusted Types where supported. | M0+ |
| S-R1 | Repudiation | An administrator denies changing a permission. | Permission, role, policy, and key operations are audited with before and after values; administrators cannot edit the log; checkpoints are signed. | M1, M12 |
| S-I1 | Information disclosure | Broken access control (IDOR) on documents, projects, or transfers. | Authorization on every request by server-side lookup, never by client-supplied role; transfer tickets are single-use, short-lived, and bound to session, document, and action. | M1, M6 |
| S-I2 | Information disclosure | Server disk or backup theft. | Documents encrypted with per-document keys wrapped by a key held in the key store or HSM; server state encrypted; backups contain only ciphertext. | M1 |
| S-I3 | Information disclosure | Model data sent to an AI provider without approval. | Review service is the only caller; policy gate per provider, per document marking; remote provider compiled out by default; requests and responses audited. | M10 |
| S-I4 | Information disclosure | B-rep or algorithms leak to the browser. | The API has no message that carries B-rep; clients get meshes, polylines, and 2D curves. Only the sketch solver ships as WASM. Production bundles are minified without source maps. | M0+ |
| S-I5 | Information disclosure | Verbose errors, stack traces, or version banners. | Errors carry a code, a user message, and an opaque correlation ID; details go to the server log only. | M0 |
| S-I6 | Information disclosure | Referenced parts in an assembly bypass per-file permissions. | Each referenced file is authorized individually as the requesting user; denied references render as locked placeholders. | M7 |
| S-D1 | Denial of service | Resource exhaustion through huge uploads, expensive recomputes, or many connections. | Upload size and type limits; per-user quotas on engines, CPU time, and memory (cgroups or job objects); connection limits; back-pressure on mesh streams; cancellation. | M6, M12 |
| S-D2 | Denial of service | One user's kernel crash affects others. | One sandboxed engine process per document. | M1 |
| S-E1 | Elevation of privilege | A user grants themselves admin through the admin API. | Admin API requires the `admin` role re-checked server-side per request, recent re-authentication for sensitive operations, and TOTP if the policy demands it. | M12 |
| S-E2 | Elevation of privilege | Script or import escapes into the server. | Sandboxed children as on desktop, plus resource limits; in the container image the broker runs as a non-root user with a read-only root file system and no added capabilities. | M6, M9, M12 |
| S-E3 | Elevation of privilege | Path traversal through project or file names. | Storage addresses objects by ID, never by client-supplied path; names are metadata. | M1 |
| S-E4 | Elevation of privilege | Malicious requirements YAML (anchors, bombs, tags). | Parsed with tags and custom types disabled, alias expansion and document size capped, then validated against the JSON Schema; fuzzed. | M9 |

---

## 5. Key management

### 5.1 Key hierarchy

```
Organization policy signing key (Ed25519)       admin-held; public half in policy trust store
Audit checkpoint signing key (Ed25519)          per installation; private half in key store
Installation KEK (256-bit)                      in OS keystore / server key store / HSM
  └─ wraps: Document data keys (DEK, 256-bit, random per document, rotated on re-key)
              └─ encrypts: document payload (XChaCha20-Poly1305 secretstream)
  └─ wraps: Autosave/temp keys (random per session, held in memory only)
  └─ wraps: Server state key (accounts DB sensitive columns, TOTP secrets)
User passphrase -> Argon2id -> passphrase KEK   optional per-document slot for portability
Recipient key pairs (X25519)                    per user and per server; for sharing documents
License signing key (Ed25519)                   vendor-held, offline; public half compiled in
Script signing keys (Ed25519)                   organization-held; public halves in policy
Release signing key (Ed25519 / GPG)             vendor-held; public half in shell and docs
```

### 5.2 Document key slots

A document has one DEK and one or more **key slots** in its header. Each slot
holds the DEK wrapped for one unlock method:

| Slot type | Wrap | Use |
|---|---|---|
| `keystore` | XChaCha20-Poly1305 under the installation KEK | Default on the machine that created the file. |
| `recipient` | libsodium sealed box to an X25519 public key | Moving a file between desktop and server, or between users, without a shared secret. |
| `passphrase` | XChaCha20-Poly1305 under Argon2id(passphrase, salt), with parameters stored in the slot | Portable or archival copies. |
| `pkcs11` | Wrapped by a key inside the HSM; slot stores the key label and the wrapped blob | Organizations with an HSM. |

This is how one file opens in both the desktop and the browser version: the
file carries a slot each party can unlock. Adding or removing a slot does not
re-encrypt the payload. Re-keying (new DEK) rewrites the file.

### 5.3 Key service backends

| Backend | Platform | Notes |
|---|---|---|
| macOS Keychain | macOS | `Security.framework` generic password item, access restricted to the app. |
| DPAPI + Credential Manager | Windows | KEK protected by `CryptProtectData` under the user's logon. |
| Secret Service | Linux desktop | Through `libsecret` (LGPL, dynamically linked). If no Secret Service is running, the app says so and offers the passphrase backend; it does not silently store keys in a plain file. |
| Server key file | Server | KEK sealed under Argon2id of an operator passphrase supplied at start (stdin, or a file descriptor from the service manager). Never an environment variable. |
| PKCS#11 | Any | Loads a vendor module chosen by the administrator. CI tests wrap, unwrap, and sign against SoftHSM2. |

### 5.4 Handling rules

- Keys exist in memory only inside `Secret<T>`: locked pages, zeroized on
  destruction, excluded from core dumps, not copyable, not loggable.
- DEKs and KEKs never cross to an engine, script host, import worker, AI
  process, or client. The broker decrypts and hands plaintext over the IPC
  channel to the sandboxed engine.
- All randomness comes from `randombytes_buf`.
- Rotation: KEK rotation re-wraps slots without touching payloads. A
  compromised DEK requires re-keying that document.
- Lost-key policy is stated plainly in the UI: without a working slot the
  file cannot be recovered by anyone, including us. Administrators can require
  an escrow `recipient` slot for an organization recovery key on every save.

---

## 6. File encryption format

Layout and payload are specified in ARCHITECTURE.md section 15. Security
properties:

| Property | Mechanism |
|---|---|
| Confidentiality | XChaCha20-Poly1305 (`crypto_secretstream`), 256-bit random DEK per document. |
| Integrity of content | Poly1305 tag on every 64 KiB chunk. |
| Integrity of order and length | Secretstream chaining plus `TAG_FINAL`; a truncated file fails. |
| Integrity of the plaintext header | Header bytes are the additional data of the first chunk; any header change fails decryption. |
| Slot integrity | Each slot is itself an AEAD ciphertext; slot metadata is inside the authenticated header. |
| Downgrade resistance | Cipher ID and container version are in the authenticated header; unknown values are refused. |
| Authorship and marking integrity | `security.json` carries an Ed25519 signature by the policy key over the marking, the ACL, and the document ID. |
| Metadata minimization | The plaintext header reveals the document ID, versions, and slot types only. |

Tamper handling: any authentication failure aborts the open before a single
byte of plaintext is parsed, shows "This file is damaged or has been modified
and cannot be opened", and writes an audit record. There is no "open anyway".

Autosave, crash-recovery data, upload spools, and export staging use the same
container with a per-session key. They are deleted on clean shutdown by
discarding the key (crypto-erase) and then unlinking; overwrite-in-place is
not relied on because SSDs and copy-on-write file systems do not honour it.

---

## 7. Audit log

**Events recorded**: login success and failure, logout, session revocation,
document open, save, export, print, clipboard copy of geometry, import, script
execution (with script hash and signer), review-provider request and response
(full content), policy decision denials, permission and role changes, marking
changes, key operations, policy bundle changes, license events, and
administrative actions.

**Record format** (canonical JSON, one record per line):

```json
{
  "v": 1,
  "seq": 1842,
  "time": "2026-12-10T03:21:07.114Z",
  "actor": { "user": "…", "session": "…", "kind": "user", "client": "browser", "addr": "…" },
  "action": "document.export",
  "resource": { "document": "…", "marking": "PROPRIETARY", "format": "step" },
  "decision": { "effect": "allow", "rule": "export.engineers" },
  "result": "ok",
  "detail": { "bytes": 482113, "sha256": "…" },
  "prev": "<BLAKE2b-256 of the previous record's bytes>",
  "hash": "<BLAKE2b-256 of this record with 'hash' omitted>"
}
```

**Tamper evidence**:

- Each record includes the hash of its predecessor, so any edit, insertion,
  deletion, or reordering breaks the chain from that point on.
- Every N records and every T minutes the broker writes a **checkpoint**:
  the sequence number and chain head, signed with the audit signing key.
  Truncating the tail is detectable against the last checkpoint an auditor
  holds, and checkpoints can be exported to a separate machine or write-once
  medium on a schedule.
- The log file is opened append-only (`O_APPEND`; on Linux the deployment
  guide adds the append-only file attribute; in the container the log volume
  is separate).
- `astracad-core audit verify` re-computes the chain and checks signatures.
  The admin console's log viewer runs the same verification and shows the
  result.
- Write failure is fail-closed: if a record cannot be appended, the action it
  describes is not performed.

**Content rules**: records never contain keys, passwords, tokens, or geometry.
Review-provider requests and responses, which do contain model summaries, are
stored in a separate encrypted audit payload store and referenced from the
record by hash.

On desktop the log is per user and local. It is tamper-evident, not
tamper-proof, against the user who owns the machine (section 15.2).

---

## 8. Web security controls (OWASP ASVS Level 2)

A full requirement-by-requirement ASVS 4.0.3 Level 2 checklist is kept in
`docs/security/asvs-l2.md` from M1 and completed in M12. Principal controls:

| ASVS area | Control |
|---|---|
| V1 Architecture | Central policy enforcement point; trust boundaries documented here; components isolated by process. |
| V2 Authentication | Argon2id (`crypto_pwhash`, `MODERATE` or stronger, calibrated at install); minimum length 12, no composition rules, breached-list check against a bundled offline list; TOTP (RFC 6238) with recovery codes; rate limiting and lockout; no default accounts (the first admin is created by a one-time bootstrap token printed to the operator's console). |
| V3 Session | Server-side sessions; `__Host-` cookie with `Secure; HttpOnly; SameSite=Strict; Path=/`; idle timeout 30 minutes and absolute 12 hours (configurable); rotation; logout invalidates server-side; active-session list and revocation. |
| V4 Access control | Deny by default; enforced only in the core; per-request authorization; admin functions re-authenticated. |
| V5 Validation and encoding | Protobuf schema plus per-message validators; output encoding by the framework; no HTML from strings; strict upload type sniffing by magic number and size caps. |
| V6 Cryptography | libsodium and OpenSSL only; no custom primitives; keys per section 5. |
| V7 Errors and logging | No sensitive data in logs; correlation IDs; audit per section 7. |
| V8 Data protection | No model data in browser storage (`localStorage`, IndexedDB, Cache API) by default; `Cache-Control: no-store` on API and transfer responses; clipboard under policy. |
| V9 Communications | TLS 1.3 preferred, 1.2 minimum; HSTS `max-age=63072000; includeSubDomains`; secure WebSocket only off-loopback. |
| V10 Malicious code | No dynamic code loading in the UI; no `eval`; dependency pinning and review. |
| V12 Files | Uploads streamed to encrypted spool, never executed or served back; downloads via single-use tickets with `Content-Disposition: attachment` and `X-Content-Type-Options: nosniff`. |
| V13 API | Same validation for every transport; `Origin` checks; CSRF token on HTTP. |
| V14 Configuration | Security headers below; hardened build flags; no debug endpoints in release; SBOM. |

**Response headers** on every HTTP response, verified by an automated test:

```
Content-Security-Policy: default-src 'none'; script-src 'self' 'wasm-unsafe-eval';
  style-src 'self'; img-src 'self' blob: data:; font-src 'self'; connect-src 'self';
  worker-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self';
  require-trusted-types-for 'script'
Strict-Transport-Security: max-age=63072000; includeSubDomains
X-Content-Type-Options: nosniff
Referrer-Policy: no-referrer
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
Cross-Origin-Resource-Policy: same-origin
Permissions-Policy: camera=(), microphone=(), geolocation=(), usb=(), serial=(), payment=()
Cache-Control: no-store            (API and transfers; hashed static assets are immutable-cached)
```

Notes: `'wasm-unsafe-eval'` is required to instantiate the bundled sketch
solver and permits WebAssembly compilation only, not JavaScript `eval`. No
inline scripts or styles exist; the build fails if the bundle contains any.
`connect-src 'self'` covers same-origin `wss:`. In the desktop webview the
equivalent CSP allows `connect-src ws://127.0.0.1:*` only.

---

## 9. Process sandboxing and scripting

| Child role | Network | File system | Other |
|---|---|---|---|
| `engine` | none | private scratch directory (encrypted contents) | memory and CPU limits in server mode |
| `import-worker` | none | read the one input descriptor passed by the broker | memory, CPU, and wall-clock limits |
| `script-host` | none by default; specific hosts only if policy grants `NetworkAccess` | read-only Python runtime; approved paths from policy | limits as above |
| `review-llm` | none | read-only model file | memory and CPU limits |

Mechanisms, all free and OS-provided:

- **Linux**: new user, mount, PID, IPC, and network namespaces where
  available; `no_new_privs`; seccomp-bpf allowlist; Landlock path rules;
  cgroup v2 limits in server deployments.
- **macOS**: `sandbox_init` with a deny-default profile per role;
  `setrlimit`.
- **Windows**: restricted token, low integrity level, job object limits, and
  AppContainer with no network capability.

If a sandbox cannot be established the child refuses to run and the user is
told why. There is no unsandboxed fallback.

**Python specifics** (M9):

- The interpreter is embedded with `PyConfig` isolated mode: no user site, no
  environment variables, a fixed read-only standard-library path, and a
  pruned module set (`ctypes`, `subprocess`, `socket`, `multiprocessing`, and
  similar are removed from the runtime, as defence in depth; the OS sandbox
  is the actual boundary).
- A PEP 578 audit hook reports attempted file, socket, and process operations
  to the broker's audit log.
- The `astracad` module is a proxy over IPC. It exposes only the documented
  public API. Each call is validated and authorized in the broker as the user
  who ran the script.
- Policy modes for `ScriptExecute`: `disabled`, `signed_only`, and `allowed`.
  In `signed_only`, the broker verifies a detached Ed25519 signature over the
  script bytes against the organization's trusted script keys before the
  script host ever sees the text.
- Execution is audited with the script's hash, signer, and outcome.

---

## 10. Supply chain, build integrity, and plug-ins

- **Pinning**: vcpkg manifest with a fixed baseline commit and explicit
  version overrides; vcpkg verifies SHA-512 of every source archive. npm uses
  `package-lock.json` with integrity hashes and `npm ci`. Cargo uses
  `Cargo.lock` and `--locked`. CI fails if any lockfile changes during a
  build.
- **Vendored mirror**: vcpkg asset cache and binary cache, an npm offline
  cache, and `cargo vendor`, stored on our own machine. A CI job builds with
  the network disabled to prove the mirror is complete.
- **Install scripts**: `npm ci --ignore-scripts` by default; the few packages
  that need a build step are allow-listed explicitly.
- **Licence gates**: allowlist checks for npm, Cargo, and vcpkg dependencies
  fail CI on any licence not on the list (THIRD_PARTY_LICENSES.md).
- **Vulnerability gates**: `npm audit`, `cargo audit`, and a scheduled check
  of C++ dependencies against the OSV database export. A release cannot ship
  with an open high-severity finding.
- **SBOM**: CycloneDX per release covering C++, npm, and Cargo.
- **Reproducibility**: release builds run from a clean checkout in a pinned
  toolchain; `SOURCE_DATE_EPOCH` set; build provenance (commit, toolchain
  hashes, SBOM hash) recorded and signed alongside the artifacts.
- **Signing**: installers, the sidecar binary, container images, and the SBOM
  are signed with our own Ed25519/GPG release key. The private key stays off
  CI runners where possible (signing is a separate, manual or HSM-backed
  stage). Platform signing (Authenticode, Developer ID, notarization) is an
  optional stage, off by default (COSTS.md).
- **Runtime verification**: the shell verifies the sidecar's signature before
  launching it. The core verifies a plug-in's detached signature against the
  trusted plug-in keys **before** loading the library, and refuses unsigned
  or mis-signed plug-ins with an audit record. AI model files are pinned by
  SHA-256 in configuration and verified before load.
- **CI runners**: self-hosted runners execute only for branches in the private
  repository, never for forks; runners are dedicated, non-admin accounts;
  secrets are not available to pull-request jobs.
- **Release hardening**: LTO, stripped symbols (debug symbols archived
  privately), hidden symbol visibility by default, minified UI without source
  maps.

---

## 11. Policy model

A **policy bundle** is a signed JSON document: metadata, role definitions,
ordered rules, and defaults. Evaluation is deny-by-default with explicit deny
overriding allow.

```json
{
  "schema": "astra.policy/1",
  "version": 12,
  "issued": "2026-12-10T00:00:00Z",
  "defaults": { "require_signed_security_metadata": true, "scripts": "signed_only" },
  "roles": { "engineer": {}, "reviewer": {}, "viewer": {}, "admin": {} },
  "rules": [
    { "id": "open.members", "effect": "allow", "actions": ["document.open"],
      "subject": { "roles": ["engineer", "reviewer", "viewer"] },
      "resource": { "acl": "view" } },
    { "id": "export.engineers", "effect": "allow", "actions": ["document.export"],
      "subject": { "roles": ["engineer"] },
      "resource": { "acl": "export", "formats": ["step", "pdf", "dxf"] },
      "obligations": ["stamp_marking", "audit_content_hash"] },
    { "id": "no-export-confidential", "effect": "deny", "actions": ["document.export", "clipboard.copy_geometry"],
      "resource": { "marking_in": ["CONFIDENTIAL"] },
      "message": "Export of CONFIDENTIAL documents is disabled by your administrator." },
    { "id": "ai.local-only", "effect": "allow", "actions": ["review.send"],
      "resource": { "provider_in": ["deterministic", "local-llm"], "marking_not_in": ["CONFIDENTIAL"] } },
    { "id": "marking.remove.admin", "effect": "allow", "actions": ["marking.remove"],
      "subject": { "roles": ["admin"] } }
  ],
  "signature": { "key_id": "…", "alg": "ed25519", "sig": "…" }
}
```

- **Two layers of permission**: the document ACL (view, edit, export, print
  per user or role, stored in the document's signed security metadata) and the
  organization policy (rules above). An action needs both.
- **Obligations** are executed by the enforcement point, not requested of the
  client: stamping the marking on sheets and exports, hashing exported bytes
  into the audit record, stripping images from review input, and so on.
- **Markings**: any editor may set or raise a marking; only `admin` may lower
  or remove one. The marking travels inside the file and applies wherever the
  file is opened.
- **Distribution**: server mode stores the active bundle in server state;
  desktop mode loads a bundle file installed by the administrator, verified
  against a policy public key provisioned at install. Without a bundle the
  desktop app runs the built-in single-user default: local open and save
  allowed, network denied, scripts allowed for the local user, remote review
  providers denied.
- **Enforcement point**: `PolicyService::authorize()` returning a `Permit`
  (ARCHITECTURE.md section 18.1). Sensitive resources can only be constructed
  from a `Permit`, which is how "no module may bypass it" is made a
  compile-time property; a CI lint additionally forbids the underlying
  primitives (raw sockets, raw file writes of model data) outside the modules
  that take permits.

---

## 12. Offline guarantee and network controls

- The default desktop build contains no updater, telemetry, crash uploader,
  or remote provider code (`ASTRA_ENABLE_REMOTE_REVIEW`, `ASTRA_ENABLE_UPDATER`
  default `OFF`; the Tauri updater plug-in is not a dependency).
- The broker is the only process able to create sockets, and its socket
  factory requires a `Permit` for anything other than the loopback listener.
- **CI no-network test** (M0, as implemented on Linux): `tools/ci/no-network.sh`
  runs the bare sidecar and the packaged desktop app under a system-call trace
  (`strace -f -e trace=network`), drives the app until the cube is on screen,
  shuts it down, and passes the trace to `tools/ci/netcheck.py`. The check
  fails on any `connect`, `bind`, `sendto`, or `sendmsg` to a non-loopback
  address (including attempts that fail), any use of port 53 even on loopback,
  any name-service socket, any listener on a wildcard address, and any raw or
  packet socket. The checker itself is tested by making each forbidden call
  for real and requiring it to be caught, and it refuses empty or foreign
  input rather than reporting it clean. The scripted session grows with the
  product (model, save, export) in later milestones. Equivalent harnesses
  using the platform packet filter on macOS and Windows Filtering Platform
  auditing on Windows are planned with those runners and do not exist yet.
- Fonts and assets are bundled; the UI makes no third-party requests, proven
  by the CSP and by a Playwright test that fails on any request to another
  origin.

---

## 13. Negative-test matrix

Every control ships with a test proving it blocks what it should. The list
grows with each milestone.

| Control | Negative test | Milestone |
|---|---|---|
| Sidecar token | Connect without a token, with a wrong token, and with a correct token from a disallowed `Origin`; all refused and logged (the tamper-evident audit log arrives in M1). | M0, done |
| Loopback bind | Start `sidecar` with a bind address, port, or any server option: refuses to start. The kernel socket table shows the listener on `127.0.0.1` only. | M0, done |
| No network | Packaged desktop session produces zero non-loopback connection attempts (section 12). | M0, done on Linux |
| TLS required | Start `server` on a non-loopback address without a certificate: refuses to start. Plain `ws://` off-loopback: refused. | M0, done |
| Security headers | Every response carries the exact header set in section 8. | M0, done |
| No third-party requests | Playwright fails on any cross-origin request. | M0, done in Chromium |
| Unauthenticated API | Any message before `Hello`, or with an invalid session: `UNAUTHENTICATED`, connection closed. | M1 |
| File tamper | Flip one bit in the header, a slot, each chunk; truncate; reorder chunks; swap headers between files: every case refuses to open. | M1, done at the file layer (`format_test`, plus every single-bit flip and every truncation of a whole file) |
| Wrong key | Open with no matching slot or wrong passphrase: clear error, no plaintext. | M1, done at the file layer |
| Audit chain | Edit, delete, insert, and truncate records: `audit verify` fails at the right position. | M1 |
| Fail-closed audit | Make the log unwritable: sensitive actions are refused. | M1 |
| Policy signature | Altered or unsigned policy bundle is rejected; restrictive default applies and is reported. | M1 |
| Login protection | Rate limit and lockout trigger; responses do not reveal whether the user exists. | M1 |
| CSRF | State-changing request without the token, or from another origin: refused. | M1 |
| Cross-site WebSocket | Upgrade with a foreign `Origin` or a reused ticket: refused. | M1 |
| Access control | User without `view` cannot open; without `edit` cannot execute commands; cannot address another user's document by ID. | M1 |
| Command validation | Malformed, oversized, duplicate-key, over-nested, unknown, and wrongly typed commands and values are rejected with no change to the document and exactly one recorded event; fuzzed. | M1, done |
| Stale edits | A command carrying an out-of-date `base_revision` is refused with `CONFLICT`. | M1, done |
| Command authorization hook | A command refused by the hook does not run, is recorded as `denied`, and is refused before the revision check (no state disclosure). The real policy service behind the hook arrives with M1-13. | M1, hook done |
| Observer isolation | An observer cannot modify the document (compile-fail test, four variants); a slow, blocked, or throwing observer does not delay or break commands. | M1, done |
| Replay integrity | A recording with a missing line does not replay; the divergence is reported at the first differing event. | M1, done |
| Export denied | Export without permission or blocked by marking: denied in the core, no bytes produced, audited; forging the client request does not help. | M6 |
| Importer robustness | Fuzz corpora and crash regressions run clean under ASan and UBSan for every importer. | M6 |
| Referenced-part permission | Assembly referencing a part the user cannot open: part withheld, not leaked through mesh, BOM, or mass properties. | M7 |
| Print and marking | Print denied by policy is refused; marking appears on every sheet and export; non-admin cannot remove a marking. | M8 |
| Script sandbox | Script attempts to open a file outside approved paths, open a socket, spawn a process, and import a removed module: all blocked and audited. | M9 |
| Signed scripts | Unsigned, tampered, and wrongly signed scripts refused under `signed_only`; all scripts refused under `disabled`. | M9 |
| Requirements integrity | A requirement with no formal check is never reported as pass; no API can set a verdict. | M9 |
| Review provider gate | Provider blocked by policy receives nothing; remote provider absent from the default build; AI feedback cannot change a verdict; request and response are in the audit log. | M10 |
| Plug-in signature | Unsigned or tampered plug-in is not loaded. | M11 |
| Crash data | Crash dump and autosave on disk are ciphertext; no plaintext geometry in temp directories after a session. | M11 |
| License | Tampered license, wrong machine fingerprint, and expired license are rejected. | M12 |

---

## 14. Product licensing

- A license is a canonical JSON document (licensee, product, features, seat
  type, expiry, machine fingerprint or server ID) signed with Ed25519. The
  public key is compiled into the core. Verification is fully offline.
- **Machine fingerprint**: a salted hash over several stable identifiers, with
  tolerance for one component changing, so routine hardware changes do not
  lock out a user. Raw identifiers never leave the machine.
- **Floating licenses**: an on-prem `license-server` role holds a signed pool
  license and issues short-lived signed leases over TLS inside the customer's
  network. No vendor cloud is involved.
- Licensing is an anti-casual-copying control, not a security boundary for
  customer data, and is kept strictly separate from document keys: a license
  problem never makes a customer's data unreadable. An expired license drops
  to a read-and-export-permitted mode rather than locking data in.

---

## 15. Residual risks and explicit non-claims

1. **Same-user local attacker on desktop.** Malware running as the user, with
   debugging rights, can read decrypted model data from the core's memory or
   wait for the user to unlock the keystore. No desktop application can
   prevent this. Mitigations are limited to raising cost and to OS-level
   controls.
2. **Desktop policy is tamper-evident, not tamper-proof.** A determined user
   with full control of their own offline machine and a valid key can
   eventually defeat local enforcement of export restrictions and markings
   (for example with a modified binary). Signed policy and signed security
   metadata detect ordinary tampering, and server mode, where the user never
   holds the keys or the binary, is the deployment that gives strong
   enforcement. Organizations that need strong export control should keep
   controlled documents on the server.
3. **What a viewer can see, a viewer can capture.** Screenshots, photographs,
   and scraping of display meshes cannot be prevented for a user with view
   permission. Display meshes are not B-rep, but they are geometry.
4. **OCCT is a large C++ code base parsing complex formats.** Sandboxing
   contains exploitation; it does not eliminate bugs.
5. **TOTP secrets** are necessarily recoverable by the server; they are
   encrypted under the server state key.
6. **AI output is not trustworthy.** It is labelled advisory, post-validated,
   and structurally unable to change requirement verdicts, but its text can
   still be wrong or misleading to a reader.
7. **Unsigned platform installers** (until the deferred paid signing steps are
   taken) trigger OS warnings and require users to verify our own signature
   manually. See COSTS.md.

---

## 16. Implementation status after M0

What exists, and the test that proves each item. "Negative" means the test
demonstrates the control refusing something.

| Control | Where | Proof |
|---|---|---|
| Sidecar binds to `127.0.0.1` on an OS-chosen port and has no option to bind elsewhere | `core/app/main.cpp`, `core/broker/server.cpp` | `tests/py`: `test_nt_sidecar_is_loopback_only`, `test_nt_sidecar_cannot_be_told_to_bind_elsewhere`; `tests/desktop`: kernel socket table of the packaged app |
| Per-session 256-bit token from the OS random source, passed on standard input, compared in constant time, held in guarded memory | `desktop/src-tauri/src/main.rs`, `core/base/secret.*`, `core/broker/session.cpp` | Negative: missing, wrong, short, and malformed tokens refused; token absent from the process list and environment; errors never echo it |
| First message must be `Hello`; unauthenticated connections are dropped after 10 seconds; inbound frames are capped at 1 MiB; text frames are refused; at most 64 connections | `core/broker/session.cpp`, `server.cpp` | Negative tests in `tests/py`, and the session fuzzer's invariant that no mesh is ever returned before authentication |
| `Origin` allowlist (desktop) and same-origin check (server) on the WebSocket upgrade | `core/broker/http.cpp` | Negative: foreign and missing origins refused in both modes; fuzzed |
| TLS 1.2 or newer is mandatory on any non-loopback listener; the server refuses to start without a certificate and key | `core/broker/server.cpp` | Negative: start-up refused off loopback without TLS; plaintext and TLS 1.1 refused by a TLS listener |
| Exact security header set, strict Content Security Policy with no inline or evaluated script, Trusted Types required | `core/broker/http.cpp` | Unit test, HTTP test against the binary, and a Playwright test; the UI bundle gate rejects inline scripts, source maps, and remote URLs |
| Static files cannot escape the served directory, including through symbolic links and encodings | `core/broker/http.cpp` | Negative tests and a fuzzer whose property is exactly this |
| Access-token file must be private (mode 0600) and well formed | `core/app/main.cpp` | Negative: group- or world-readable, missing, and malformed files refused |
| The sidecar exits when the shell goes away; no core dumps | `core/app/main.cpp` | Tests in `tests/py` and `tests/desktop` |
| Desktop webview: empty capability set, one command, no global Tauri object, no plug-ins, no updater | `desktop/src-tauri` | Lint gate and a WebDriver test on the packaged app |
| Offline by default | whole product | Section 12 |
| OCCT stays inside the kernel adapter and out of the browser | `core/geom/occt` | Lint gate with a seeded-violation check |
| Pinned, hash-verified dependencies; vendored mirror; bill of materials; licence allowlist | `vcpkg.json`, lockfiles, `tools/mirror`, `tools/license-check` | Lint gate, offline proof inside an empty network namespace, licence tests with seeded failures |
| Memory-safety and concurrency testing | `tools/ci/sanitizers.sh`, `tools/ci/fuzz.sh` | ASan with UBSan and TSan over unit and end-to-end tests; three fuzzers |

Findings during M0, all fixed, each with a regression test or gate:

1. Shutdown could hang with a connection open: a thread reading standard
   input through a C++ stream held the stream lock while process exit waited
   on it. A hung sidecar would have kept the session token in memory after the
   shell had gone.
2. Shutdown could hang intermittently on `SIGTERM`: the I/O context was
   stopped from a plain signal handler, which is not safe. Same consequence.
3. The guarded-memory allocator could be used before libsodium was
   initialized, which crashed.
4. vcpkg contacted GitHub on every build because of a git registry setting,
   which contradicted the offline-build requirement.
5. Sanitized test code was linked against unsanitized protobuf, which hid real
   findings behind a crash inside the library.

Not yet delivered (and therefore not claimed): accounts and sessions, the
policy service, the audit log, key management, file encryption, process
sandboxing of the engine, and every control marked M1 or later in section 13.
In M0 the engine runs inside the broker process. Until M1 the only thing
protecting a server-mode deployment is the access token and TLS, so M0 server
builds are for development and internal evaluation only.

---

## 17. Implementation status after M1, part 1 (document model)

This part of M1 adds the document model, recompute, undo and redo, the command
pipeline, events, recording, replay, and observers (tasks M1-01 to M1-08). It
adds **no** new network surface: commands are not yet reachable from the
protocol, so the M0 attack surface is unchanged.

| Control | Where | Proof |
|---|---|---|
| Every value entering the document is validated: finite numbers, unit quaternions, well-formed UTF-8, size limits (1 MiB per string, 65,536 list items, 256-byte names), rectangular tables, canonical JSON | `core/doc/value.cpp` | `doc_value_test`; negative cases for each rule in both the JSON and the Protobuf decoder |
| Strict JSON reading: duplicate keys, nesting beyond 64 levels, trailing text, and precision-losing integers are refused | `core/doc/value.cpp` | Negative tests, including 100,000 nested brackets; `value_json_fuzz` |
| A change is checked as a whole before anything becomes visible: unknown types and properties, type and dimension mismatches, dangling references, deletion of a referenced object, and dependency cycles are refused and leave the document untouched | `core/doc/document.cpp` | `doc_document_test`: each refusal asserts that the very same snapshot object is still current |
| Commands are size-limited (4 MiB), strictly parsed, argument-checked, authorized, and revision-checked, in that order; exactly one event per command | `core/doc/command.cpp` | `doc_command_test` (31 invalid commands, conflict, denial); `command_fuzz` asserts one event per command and that every recording replays to the identical model |
| A failing or throwing object cannot take the core down; it becomes a Failed state with a user-facing message | `core/doc/document.cpp` | `doc_document_test` |
| Observers receive read-only views and cannot stall the core | `core/doc/command.cpp` | Compile-fail tests; slow, blocked, and throwing observer tests |

Rules that later M1 work must keep:

1. The session recording and the event stream contain model data. The core
   hands them to a sink and never writes them itself. Any sink that persists
   them must encrypt them (M1-11, M1-18), and they must never be logged.
2. Error `detail` strings in this layer contain object ids and rule names
   only, never property values or object names. User-facing messages may
   contain object names; they go to the user who issued the command and into
   the event, not into the log.
3. The authorization hook defaults to allow-all only because the policy
   service does not exist yet. Commands must not be exposed over the protocol
   before M1-13 to M1-16 replace that default (D-039).
4. Hashes in this layer (FNV-1a) are for change detection only and must not be
   used for integrity or authentication.

## 18. Implementation status after M1, part 2 (cryptography, file format)

What now exists, and what does not. Nothing here is reachable from the
application yet: there is no open or save command in the protocol or the user
interface until the policy service and audit log exist (M1-13, M1-14).

**Built and tested**

- Cryptography wrappers over libsodium only (DECISIONS.md D-041), checked
  against published known-answer vectors: XChaCha20-Poly1305, BLAKE2b,
  Ed25519 (RFC 8032), Argon2id.
- Key service interface with an in-memory backend and a passphrase-sealed key
  file (D-042). The key file is refused if it is readable by other users, if
  its parameters are out of bounds, or if any byte was changed.
- Native file container (D-043): header fully authenticated, chunked
  authenticated encryption, keystore, passphrase, and recipient slots.
- Negative tests that pass: every single-bit flip of a file; every
  truncation; appended data; chunk reorder, removal, duplication, and
  truncation at a chunk boundary; header and slot swapped between two files;
  wrong keystore key, wrong passphrase, wrong recipient key; unknown version,
  cipher, and slot type; out-of-bounds Argon2id parameters; malformed archive
  and document content behind a valid key; newer schema refused before a key
  is tried.
- The clear header reveals the document id, schema version, and slot
  metadata, and nothing about the model: a test searches the file for object
  names and type names.
- Atomic save with a backup (D-045); autosave files are ciphertext (D-046).
- Two more fuzz harnesses: the file reader on raw bytes, and the parsers that
  run on decrypted content.

**Not built, and therefore not claimed**

- Operating-system keystores and PKCS#11. Until they exist the only way to
  hold a key at rest is the passphrase-sealed key file.
- Signing of `security.json` by a policy key, and any use of the embedded
  security metadata (M1-13).
- Policy checks and audit records on open, save, and export (M1-13, M1-14).
  The file functions are library calls with no caller yet.
- Passphrases in guarded memory (D-041).
- Plaintext is held in ordinary process memory while a document is open and
  while a file is being written or read. Only keys are in guarded memory.
- The backup file `<name>.bak` and the autosave file are encrypted with the
  same slots as the file they came from; they are not removed automatically.
- Windows and macOS: none of this has been compiled or run there.

