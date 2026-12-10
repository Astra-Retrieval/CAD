# COSTS

Status: pre-M0 baseline. Rule: the build, test, and internal-release pipeline
costs **$0**. Anything with a price is optional, off by default, isolated
behind a build flag or configuration setting, and listed in section 3. Nothing
with a cost will be added without asking first.

Licence terms for each dependency are in THIRD_PARTY_LICENSES.md. Versions and
licences are re-verified when each dependency is pinned in M0; anything that
fails verification is replaced, not paid for.

## 1. What is assumed to exist already

These are not purchases made for this project, but the plan depends on them:

- Your own machines to act as CI runners: one Apple Silicon Mac, one Windows
  machine, and one Linux machine (the Linux one can also host the browser
  version on your network).
- Electricity and your existing network.
- A private Git repository (this one).

## 2. Free components

| Area | Tool or service | Cost | Notes |
|---|---|---|---|
| Compilers | Clang/LLVM, GCC, MSVC Build Tools, Apple Command Line Tools | $0 | MSVC Build Tools are free of charge for building; see open question 4.2. Clang on Windows is the fallback. |
| Build | CMake, Ninja, vcpkg, Emscripten, Rust/Cargo, Node.js/npm, Vite | $0 | |
| Geometry kernel | Open CASCADE Technology | $0 | LGPL 2.1 with exception, dynamically linked. |
| Core libraries | Eigen, Protocol Buffers, Boost (Asio, Beast), OpenSSL, libsodium, pybind11, CPython, zstd, SQLite, nlohmann/json, yaml-cpp, libharu, lib3mf, llama.cpp | $0 | |
| UI libraries | React, Zustand, three.js, three-mesh-bvh, protobuf-es, fzstd | $0 | |
| Desktop shell | Tauri 2; system webviews (WKWebView, WebView2, WebKitGTK) | $0 | |
| Tests | GoogleTest, pytest, Vitest, Playwright, libFuzzer, SoftHSM2 | $0 | |
| Analysis | clang-tidy, cppcheck, ESLint, typescript-eslint, ASan/UBSan/TSan, `npm audit`, `cargo audit`, `buf` | $0 | |
| Licence and SBOM | licence allowlist scripts, cargo-deny, CycloneDX generators | $0 | |
| Packaging | Tauri bundler (.dmg, .msi via WiX, .deb, AppImage), Podman or Docker Engine | $0 | Docker **Engine** is free; Docker **Desktop** is not free for larger companies, so the guides use Podman on macOS and Windows. |
| Signing (ours) | GnuPG, Ed25519 via libsodium | $0 | Our own keys. |
| TLS certificates | Self-signed private CA for LAN; Let's Encrypt | $0 | Let's Encrypt needs a public DNS name; see 3. |
| Local AI model | An openly licensed GGUF model (Apache 2.0 or MIT) | $0 | Not bundled; the administrator supplies the file. Candidates are evaluated in M10 and the licence is verified before one is recommended. |
| Fonts | Inter (SIL OFL 1.1), bundled | $0 | |
| CI orchestration | Self-hosted runners executing scripts in `tools/ci/` | $0 | See open question 4.1. |
| Hosting the browser version | The core binary on your own machine or LAN | $0 | |

## 3. Deferred paid steps (all optional, all off by default)

The product builds, installs, and runs fully without every item below.

| # | Item | Why it costs money | Typical cost | How it is isolated | Impact of not paying |
|---|---|---|---|---|---|
| P1 | Apple Developer ID signing and notarization | Requires Apple Developer Program membership | About $99 per year | CMake/CI option `ASTRA_SIGN_APPLE=OFF`; a separate optional pipeline stage | macOS Gatekeeper warns on first launch; users right-click Open or clear the quarantine attribute. Our own signature is still verifiable. |
| P2 | Windows Authenticode signing | Requires a certificate from a commercial CA or a paid signing service | Roughly $100 to $600 per year | `ASTRA_SIGN_WINDOWS=OFF`; separate optional stage | SmartScreen warns on download and install. |
| P3 | Public cloud hosting | Compute, storage, and egress | Varies | Not built; the server runs anywhere a Linux binary or OCI image runs | Browser version is reachable only where you host it. |
| P4 | Public domain name | Needed for Let's Encrypt and public access | About $10 to $20 per year | Configuration only | LAN deployments use the self-signed private CA; browsers need that CA installed once. |
| P5 | Remote AI review APIs | Per-token billing by the provider | Varies | Compile-time `ASTRA_ENABLE_REMOTE_REVIEW=OFF` and a runtime policy rule, both default off | Review uses the deterministic checker and the local model only. |
| P6 | Hardware security module | Hardware purchase | Hundreds to thousands of dollars | PKCS#11 backend selected by configuration; tested with SoftHSM | Keys live in the OS keystore or the sealed server key file. |
| P7 | Hosted CI minutes | Billed beyond free tiers | Varies | CI is scripts on self-hosted runners | None. |
| P8 | Commercial-CA TLS certificates | Sold by CAs | Varies | Configuration only | Use Let's Encrypt or the private CA. |
| P9 | Larger AI hardware (GPU) | Hardware purchase | Varies | Local provider runs on CPU by default | Slower local AI review. |
| P10 | Third-party penetration test or certification | Professional services | Varies | Not part of the build | M12 security review is performed internally against SECURITY.md and ASVS Level 2. |

## 4. Open questions that could affect the $0 guarantee

These need your confirmation or a check from a machine with normal internet
access. Each has a free fallback already designed in.

### 4.1 GitHub Actions with self-hosted runners

Self-hosted runners have historically consumed no billed minutes. In December
2025 GitHub announced a per-minute platform charge for self-hosted runners on
private repositories and then postponed it. I could not confirm the current
status from this environment.

Design response: CI is implemented as plain scripts under `tools/ci/` that
take no dependency on any CI product. The GitHub workflow files are thin
wrappers. If GitHub charges for orchestration, the same scripts run unchanged
under a free self-hosted orchestrator (Forgejo Actions or Woodpecker CI) or
from a scheduled job. **Please confirm the current GitHub billing terms for
your plan before M0 CI is switched on.**

### 4.2 Microsoft Visual C++ Build Tools licence

The Build Tools are free to download, but their licence ties use to Visual
Studio licence terms, and Visual Studio Community is restricted for
organizations above certain size or revenue thresholds. A small company is
normally within the Community terms. Fallback with no Microsoft licence
dependency for the compiler: build the Windows target with Clang (LLVM,
Apache 2.0) against the freely redistributable Windows SDK, or cross-compile.
**Please confirm which applies to Astra Retrieval.**

### 4.3 WebView2 on Windows

The WebView2 runtime is free and preinstalled on Windows 11. For offline
installation on machines without it, the fixed-version runtime can be bundled
at no cost; it enlarges the installer by roughly 150 MB. Decision deferred to
M0 packaging.

### 4.4 Safari testing

Playwright's WebKit build is free and runs on all three operating systems,
but it is not identical to shipping Safari. Real-Safari smoke tests run on
your Mac runner through `safaridriver`, which is free and included with
macOS.

### 4.5 GitHub artifact and cache storage

GitHub meters artifact and cache storage for private repositories beyond a
free allowance. The workflow uses neither: outputs are copied to the runner's
own disk (`tools/ci/archive.sh`), and dependency caches live in
`~/astra-deps` on the runner. If you later want downloadable artifacts on
GitHub, that is a deferred, optional step and would be listed in section 3.

## 5. Change log

| Date | Change |
|---|---|
| 2026-12-10 | Initial version. No paid item is in use. |
| 2026-12-10 | M0 complete on Linux. Still no paid item in use. Confirmed in practice: every dependency came through vcpkg, npm, Cargo, pip, or the distribution's package manager at no cost; CI uses self-hosted runners only and is dormant until enabled; build outputs stay on the runner instead of GitHub artifact storage (metered for private repositories); no platform signing is attempted; the release signature step is off unless you supply your own Ed25519 key. |
| 2026-12-10 | M1 part 1 (document model). Still no paid item in use. One dependency added: nlohmann/json 3.12.0 (MIT, header-only, free for closed-source commercial use), fetched through the pinned vcpkg registry and the vendored mirror. No new service, tool, or CI requirement. |
| 2026-12-10 | M1 part 2 (cryptography, key service, file format, autosave). Still no paid item in use. No dependency added: libsodium and zstd were already in the manifest from M0. Operating-system keystores and PKCS#11 are not built yet; when they are, they use free system interfaces and, for tests, SoftHSM2 (BSD-2-Clause, free). |
