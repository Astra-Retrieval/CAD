# Astra CAD (working name)

History-based parametric 3D CAD for desktop and browser. Proprietary and
confidential.

Status: milestone M0 (foundation) is implemented and verified on Linux;
macOS, Windows, Firefox, and Safari are not yet verified. There are no CAD
features yet: M0 proves the whole path once, with an OCCT-built cube that is
tessellated in the C++ core and orbited in the same UI in the desktop app and
in a browser. See [PROGRESS.md](PROGRESS.md) for exactly what was run.

## Layout

| Path | Contents |
|---|---|
| `core/` | C++20 core: `base`, `geom` (kernel adapter; only `geom/occt` touches OCCT), `engine`, `broker`, and the `astracad-core` executable |
| `proto/` | Versioned Protobuf API (`astra.cad.v1`) |
| `ui/` | React and TypeScript UI, three.js renderer behind an interface; `ui/bench` is the render benchmark |
| `desktop/` | Tauri 2 shell that runs the core as a loopback-only sidecar |
| `packaging/server/` | Self-hosted server archive contents: container file, systemd unit, instructions |
| `tests/` | `unit` (GoogleTest), `py` (end-to-end and negative tests against the real binary), `e2e` (Playwright), `desktop` (packaged app through WebDriver), `security` (gate self-tests), `fuzz` (libFuzzer) |
| `tools/ci/` | Every CI stage as a script; `all.sh` runs them in order |
| `tools/mirror/`, `tools/license-check/` | Vendored mirror, offline proof, licence gates, bill of materials |
| `third_party/vcpkg/` | Pinned triplets, the OCCT overlay port, and the sanitizer dependency manifest |

## Start here

- Build and test: [docs/DEV_SETUP.md](docs/DEV_SETUP.md)
- CI on your own machines: [docs/CI.md](docs/CI.md)
- Design: [ARCHITECTURE.md](ARCHITECTURE.md), [SECURITY.md](SECURITY.md),
  [DECISIONS.md](DECISIONS.md), [RISKS.md](RISKS.md)
- Money and licences: [COSTS.md](COSTS.md),
  [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)
- Plan: [docs/PLAN_M0_M3.md](docs/PLAN_M0_M3.md)
