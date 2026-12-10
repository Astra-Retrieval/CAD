# Developer setup

This guide takes a new machine to a passing build. Everything it installs is
free. Linux is verified end to end; the macOS and Windows sections describe
the intended setup and are **not yet verified** (see PROGRESS.md).

## 1. Prerequisites

| Tool | Version used | Notes |
|---|---|---|
| Git | any recent | |
| CMake | 3.28 or newer | vcpkg also fetches its own CMake for dependency builds |
| Ninja | 1.11 or newer | |
| Clang | 18 or newer | Primary compiler; also provides clang-tidy and libFuzzer |
| GCC | 13 or newer | Second compiler on Linux |
| Python | 3.11 or newer | Test drivers and tooling |
| Node.js | 22 LTS | UI, Tauri CLI, and Playwright |
| Rust | 1.85 or newer (stable) | Desktop shell |

### Linux (Ubuntu 24.04 or Debian 13)

```bash
sudo apt-get install -y build-essential clang clang-tidy libclang-rt-18-dev cppcheck cmake ninja-build git \
  python3 python3-pip pkg-config autoconf autoconf-archive automake libtool patchelf file strace gdb \
  libwebkit2gtk-4.1-dev libgtk-3-dev librsvg2-dev libayatana-appindicator3-dev libssl-dev \
  webkit2gtk-driver xvfb imagemagick iproute2
```

```bash
python3 -m pip install -r tests/py/requirements.txt
```

```bash
cargo install tauri-driver --locked
```

### macOS (Apple Silicon), not yet verified

Install the Xcode Command Line Tools (free), then CMake, Ninja, Node.js, and
Rust from their official installers or any free package manager. Apple Clang
is the compiler.

### Windows, not yet verified

Install the Visual Studio Build Tools (C++ workload), CMake, Ninja, Node.js,
Rust (MSVC toolchain), Python, and Git for Windows. Run the scripts from Git
Bash. See COSTS.md section 4.2 for the Build Tools licence note.

## 2. Dependencies (pinned, hash-verified)

```bash
bash tools/ci/bootstrap.sh --sanitizers
```

This clones vcpkg at the pinned commit into `~/astra-deps` (override with
`ASTRA_DEPS`), then builds every C++ dependency from the manifest. The first
run takes about 25 minutes, most of it OCCT; later runs restore from the local
binary cache in seconds. Every source archive is verified against its pinned
SHA-512 and stored in the vendored mirror (`~/astra-deps/mirror`).

`--sanitizers` additionally builds the sanitizer-instrumented protobuf and
Abseil that the `asan`, `tsan`, and `fuzz` presets require (about 3 minutes).

## 3. Build and test

```bash
bash tools/ci/build.sh
```

```bash
bash tools/ci/test.sh
```

Or run every stage exactly as CI does:

```bash
bash tools/ci/all.sh
```

| Stage | Script | What it does |
|---|---|---|
| lint | `tools/ci/lint.sh` | Architecture and licensing rules a compiler cannot enforce |
| build | `tools/ci/build.sh` | Core, protocol bindings, and UI bundle; warnings are errors |
| test | `tools/ci/test.sh` | C++ unit and golden tests, UI tests, end-to-end and negative tests |
| analysis | `tools/ci/analysis.sh` | clang-tidy and cppcheck |
| sanitizers | `tools/ci/sanitizers.sh` | ASan with UBSan, and TSan, on unit and end-to-end tests |
| fuzz | `tools/ci/fuzz.sh` | Three libFuzzer harnesses, 60 seconds each by default |
| licenses | `tools/ci/licenses.sh` | Licence allowlist over vcpkg, Cargo, and npm; bill of materials |
| package | `tools/ci/package.sh` | Installers, server archive, checksums |
| e2e | `tools/ci/e2e.sh` | Browsers against the server, the packaged desktop app, the no-network gate |

## 4. Run it

Desktop (development build of the shell against a locally built core):

```bash
cd desktop && ASTRA_CORE_PATH="$PWD/../build/dev/core/astracad-core" npx tauri dev
```

Server mode on your own machine:

```bash
openssl rand -hex 32 > /tmp/astra-token && chmod 600 /tmp/astra-token
```

```bash
build/dist-core/astracad-core server --bind 127.0.0.1 --port 8443 --token-file /tmp/astra-token --static-dir ui/dist
```

Then open `http://127.0.0.1:8443` and paste the token. Binding to anything
other than loopback requires `--tls-cert` and `--tls-key`.

## 5. Offline builds

```bash
bash tools/mirror/populate.sh
```

```bash
bash tools/mirror/verify-offline.sh
```

The first command needs the network once. The second proves, inside a network
namespace with no interfaces, that vcpkg, npm, and Cargo can all resolve every
dependency from the mirror. To build offline, set `ASTRA_MIRROR_OFFLINE=1`, use
`npm ci --offline --cache ~/astra-deps/mirror/npm`, and run Cargo with
`CARGO_HOME=~/astra-deps/mirror/cargo-home` and `--offline`.

Known gap: the Tauri bundler fetches three helper tools the first time it
builds an AppImage (see THIRD_PARTY_LICENSES.md section 5). They are cached in
`~/.cache/tauri` afterwards; mirroring them is tracked in PROGRESS.md.

## 6. Regenerating fixtures and seeds

```bash
build/dev/tests/astra_make_fixtures tests/fixtures
```

```bash
python3 tools/ci/make-fuzz-seeds.py
```
