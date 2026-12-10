# THIRD-PARTY LICENSES

Status: **planned dependencies, pre-M0.** Nothing is vendored or linked yet.
Exact versions are pinned in M0 (`vcpkg.json` baseline, `package-lock.json`,
`Cargo.lock`), and at that point every row is re-verified against the
upstream licence file of the pinned version and this document is updated with
the version and the licence text location. A dependency whose licence cannot
be verified as free for commercial, closed-source use is not added.

## 1. Policy

**Allowed without review**: MIT, BSD-2-Clause, BSD-3-Clause, ISC, Apache-2.0
(with or without LLVM exception), BSL-1.0, Zlib, libpng, 0BSD, Unlicense, CC0,
public domain, Python-2.0 (PSF), BlueOak-1.0.0, SIL OFL 1.1 (fonts only),
CC-BY-4.0 (data and documentation only).

**Allowed with conditions**:

- LGPL-2.1 / LGPL-3.0: only as an unmodified, **dynamically linked** shared
  library that the user can replace; never compiled to WebAssembly; never
  statically linked.
- MPL-2.0: only unmodified. If we ever modify an MPL file, that file's source
  is published; our own files are unaffected.

**Forbidden**: GPL, AGPL, SSPL, EUPL, CC-BY-SA, CC-BY-NC, "source available"
and non-commercial licences, and any licence with a field-of-use restriction.
GPL-licensed *tools* that are merely executed and contribute no code to our
binaries or bundles (for example cppcheck) are permitted and listed in
section 6.

**Enforcement**: CI runs allowlist checks over the full transitive npm tree,
the Cargo tree (cargo-deny), and the vcpkg manifest (SPDX data emitted by
vcpkg). Any licence outside the allowlist fails the build. Dual-licensed
packages are recorded with the licence we elect.

## 2. Core (C++), shipped in the desktop sidecar and server

| Dependency | Purpose | Licence | Linkage | How obligations are met |
|---|---|---|---|---|
| Open CASCADE Technology (OCCT) | B-rep kernel, HLR, STEP/IGES/STL/OBJ | LGPL-2.1 with OCCT exception | **Dynamic** | See section 3. |
| Eigen 3 | Linear algebra for solvers | MPL-2.0 | Header-only | Used unmodified; built with `EIGEN_MPL2_ONLY` so no LGPL-licensed Eigen code can be included; notice shipped. |
| Protocol Buffers | API messages | BSD-3-Clause | Static | Notice shipped. |
| Abseil (protobuf dependency) | Utilities | Apache-2.0 | Static | Notice and licence shipped. |
| Boost (Asio, Beast, and supporting headers) | HTTP, WebSocket, async I/O | BSL-1.0 | Static / header | No binary attribution required; notice shipped anyway. |
| OpenSSL 3 | TLS; HMAC-SHA1 for TOTP | Apache-2.0 | Dynamic or static | Notice and licence shipped. |
| libsodium | All application cryptography | ISC | Static | Notice shipped. |
| zstd | Compression | BSD-3-Clause (elected from BSD/GPL-2.0 dual licence) | Static | Notice shipped. |
| SQLite | Server state | Public domain | Static | None. |
| nlohmann/json | JSON | MIT | Header-only | Notice shipped. |
| yaml-cpp | Requirements YAML | MIT | Static | Notice shipped. |
| libharu | PDF export | Zlib/libpng | Static | Notice shipped. |
| zlib, libpng (libharu dependencies) | Compression, images | Zlib, libpng | Static | Notice shipped. |
| lib3mf | 3MF export | BSD-2-Clause | Static | Notice shipped. |
| pybind11 | Python bindings | BSD-3-Clause | Header-only | Notice shipped. |
| CPython 3 | Embedded scripting runtime | Python-2.0 (PSF) | Dynamic | Licence shipped with the bundled runtime; standard library pruned, not modified. |
| llama.cpp | Local AI provider | MIT | Static, in the `review-llm` role | Notice shipped. |
| plutovg | Software rasterizer for review images | MIT | Static | Notice shipped. |
| PKCS#11 headers (from p11-kit) | HSM interface definitions | BSD-3-Clause | Header-only | Notice shipped. |
| libsecret (Linux only) | Secret Service keystore | LGPL-2.1 | **Dynamic**, system library | Not bundled or modified; loaded from the system. |
| GLib (libsecret dependency, Linux) | | LGPL-2.1 | **Dynamic**, system library | As above. |

Considered and rejected on licence grounds: SolveSpace solver and
libdxfrw (GPL), CGAL (GPL/commercial for most packages), PoDoFo (LGPL with
static-link friction; libharu is simpler), QCAD libraries (GPL), and
planegcs (LGPL, and the specification requires our own solver).

## 3. OCCT and the LGPL: how each obligation is met

| LGPL-2.1 obligation | How we meet it |
|---|---|
| The library stays under the LGPL; users are told it is used. | The About dialog, the installer, and the shipped `licenses/` directory state that the product uses OCCT under LGPL-2.1 with the OCCT exception, and include the full licence texts. |
| Users can obtain the library's source. | We ship unmodified upstream OCCT. The notice names the exact upstream version and URL, and we keep a copy of that exact source archive in our vendored mirror and provide it on request (written offer included in the notices). |
| Users can replace the library with a modified version (section 6). | OCCT is built as shared libraries (`.so`, `.dylib`, `.dll`) placed in a documented directory next to the core and loaded dynamically. A custom vcpkg triplet forces dynamic linkage for the `opencascade` port. A CI test swaps in an independently rebuilt OCCT of the same version and runs the golden suite, proving replaceability. No licensing or integrity check prevents loading a user-replaced OCCT; release-signature verification covers our binaries, and an OCCT replacement is reported as a notice, not blocked. |
| Modifications to the library must be released. | Policy is zero modifications. If a patch becomes unavoidable it lives as a tracked patch file in `third_party/vcpkg-overlay/opencascade/`, is listed in this document, and is published with the corresponding source. |
| No further restrictions on reverse engineering for debugging such modifications. | Our end-user licence will include the standard LGPL carve-out permitting reverse engineering solely for debugging modifications to the LGPL library. |
| Our own code remains proprietary. | Our code only links to OCCT through its public API from the kernel adapter. The OCCT exception additionally clarifies that using headers, templates, and inline functions does not extend the LGPL to our object code. |
| Not applicable to the browser. | OCCT is **never** compiled to WebAssembly or shipped to the browser. The only core code in the browser bundle is our own sketch solver plus Eigen (MPL-2.0, unmodified). |

OCCT is built without its Visualization, Draw, and application-framework
modules, which removes Tcl/Tk, OpenGL, and several other transitive
dependencies. Remaining transitive dependencies of the pinned port are
enumerated in M0.

## 4. Browser and UI bundle (TypeScript and WASM)

| Dependency | Purpose | Licence | Obligations |
|---|---|---|---|
| React, React DOM | UI framework | MIT | Notices bundled in `licenses.txt`, linked from About. |
| Zustand | State store | MIT | Same. |
| three.js | WebGL2 rendering | MIT | Same. |
| three-mesh-bvh | Picking acceleration | MIT | Same. |
| @bufbuild/protobuf (protobuf-es) | API messages in TypeScript | Apache-2.0 AND BSD-3-Clause | Same. |
| fzstd | zstd decoding in the browser | MIT | Same. |
| Our sketch solver compiled with Emscripten | Client-side solving | Ours; Emscripten runtime MIT/NCSA; musl libc MIT; LLVM libc++ Apache-2.0 with LLVM exception | Runtime notices bundled. The LLVM exception removes attribution requirements for compiled-in runtime code; we include the notice regardless. |
| Eigen (inside the WASM solver) | Linear algebra | MPL-2.0 | Unmodified; notice bundled. |
| Inter | UI font | SIL OFL 1.1 | Bundled unmodified with its licence; the font is not sold by itself. |

No dependency is loaded from a CDN. The production bundle embeds a generated
`licenses.txt` built from the lockfile.

## 5. Desktop shell (Rust)

| Dependency | Purpose | Licence | Obligations |
|---|---|---|---|
| Tauri 2 and its crates | Desktop shell, bundler | MIT OR Apache-2.0 | Notices shipped; full Cargo tree checked by cargo-deny against the allowlist. |
| WebKitGTK (Linux) | System webview | LGPL-2.1 | **System shared library**, not bundled in `.deb`. The AppImage question (bundling LGPL libraries as replaceable shared objects with notices) is settled in M0 packaging. |
| WKWebView (macOS) | System webview | Part of macOS | None. |
| WebView2 runtime (Windows) | System webview | Microsoft redistributable, free | Redistribution terms followed if the fixed runtime is bundled (COSTS.md 4.3). |

Explicitly **not** used: the Tauri updater plug-in, any telemetry crate.

## 6. Build, test, and analysis tools (not shipped)

| Tool | Licence | Notes |
|---|---|---|
| CMake | BSD-3-Clause | |
| Ninja | Apache-2.0 | |
| vcpkg | MIT | |
| Clang/LLVM, clang-tidy, libFuzzer, sanitizers | Apache-2.0 with LLVM exception | Sanitizer runtimes are linked only into test builds. |
| GCC | GPL-3.0 with GCC Runtime Library Exception | The exception permits proprietary binaries; libstdc++ and libgcc carry the same exception. |
| Emscripten | MIT / NCSA | |
| Rust toolchain | MIT OR Apache-2.0 | |
| Node.js, npm | MIT, Artistic-2.0 (npm CLI) | Tools only. |
| TypeScript | Apache-2.0 | |
| Vite (with Rollup and esbuild) | MIT | Injected helper code is MIT. |
| ESLint, typescript-eslint | MIT (with BSD-2-Clause portions) | |
| Vitest | MIT | |
| Playwright | Apache-2.0 | |
| GoogleTest | BSD-3-Clause | Linked into test binaries only. |
| pytest | MIT | |
| cppcheck | **GPL-3.0** | Executed as a standalone analysis tool. No cppcheck code is linked, bundled, or injected into any artifact. |
| buf | Apache-2.0 | Protobuf lint and breaking-change detection. |
| protoc-gen-es | Apache-2.0 | Generated code carries no licence obligation beyond the runtime's. |
| SoftHSM2 | BSD-2-Clause | PKCS#11 tests only. |
| cargo-deny, cargo-audit | MIT OR Apache-2.0 | |
| CycloneDX generators (npm, Cargo, CLI) | Apache-2.0 | |
| WiX Toolset (via Tauri, Windows .msi) | MS-RL | Build tool only; version and terms re-verified in M0 (newer WiX releases changed their maintenance terms). Fallback: Tauri's NSIS bundler (zlib licence). |
| Podman | Apache-2.0 | |
| GnuPG | GPL-3.0 | Standalone signing tool; nothing linked. |

## 7. Data and models

| Item | Licence | Notes |
|---|---|---|
| Local AI model (GGUF) | Must be Apache-2.0 or MIT | Not distributed with the product. Chosen and licence-verified in M10; the administrator supplies the file and its hash is pinned. |
| Hole-size and thread tables | Compiled by us from published dimensional data | Dimensional facts are not copyrightable; no standards document text is reproduced. |
| Material library | Compiled by us from public-domain property data | Sources recorded per entry. |
| Breached-password list (server) | To be selected in M12 under a permissive or public-domain licence | Optional; the check is skipped with a notice if no list is installed. |

## 8. Change log

| Date | Change |
|---|---|
| 2026-12-10 | Initial planned list. |
