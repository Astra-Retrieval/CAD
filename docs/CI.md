# Continuous integration on self-hosted runners

CI costs nothing: every job runs on your own machines. The workflow in
`.github/workflows/ci.yml` is a thin wrapper around the scripts in `tools/ci`,
which run identically on a developer machine. If you ever prefer another
orchestrator (or none), run `tools/ci/all.sh` from a scheduled task instead;
nothing depends on GitHub Actions.

## 1. The workflow is dormant until you enable it

Jobs run only when the repository variable `ASTRA_CI_ENABLED` is `true`.
Until then every push shows the jobs as skipped, and nothing queues waiting
for a runner that does not exist.

To enable: repository **Settings**, then **Secrets and variables**, then
**Actions**, then the **Variables** tab, then add `ASTRA_CI_ENABLED` with the
value `true`.

## 2. Runners

Register one runner per operating system (repository **Settings**, then
**Actions**, then **Runners**, then **New self-hosted runner**; the page gives
the exact commands). Give each runner the extra label `astra` so jobs only land
on machines you prepared.

| Job | Labels | Machine |
|---|---|---|
| linux | `self-hosted, linux, x64, astra` | Ubuntu 24.04 or Debian 13, x86-64 |
| macos | `self-hosted, macOS, ARM64, astra` | Apple Silicon Mac |
| windows | `self-hosted, windows, x64, astra` | Windows 10 or 11, x86-64, with Git Bash |

Prepare each machine with docs/DEV_SETUP.md sections 1 and 2. Install the
browsers for the end-to-end stage once per machine:

```bash
cd tests/e2e && npm ci && npx playwright install chromium firefox webkit
```

Safari itself is tested through Playwright's WebKit build on the macOS runner
(COSTS.md section 4.4).

## 3. Security of self-hosted runners

- Keep the repository private, and do not enable workflows for pull requests
  from forks: a self-hosted runner executes whatever a workflow says.
- Run the runner service under a dedicated, unprivileged account.
- The workflow requests read-only repository permissions, does not persist
  checkout credentials, and uses one third-party action (`actions/checkout`),
  pinned to a full commit hash.
- No secrets are needed by any job. Release signing with your own key
  (`ASTRA_RELEASE_KEY`) is done by hand on a trusted machine, not in CI.

## 4. Build outputs

Installers, the server archive, the bill of materials, and checksums are
copied to `~/astra-artifacts/<time>-<commit>` on the runner
(`tools/ci/archive.sh`), keeping the ten most recent builds. They are not
uploaded to GitHub artifact storage, which is metered for private
repositories.

## 5. What each platform's job verifies

| Stage | Linux | macOS | Windows |
|---|---|---|---|
| lint, build, test, licenses, package | yes | yes | yes |
| GCC build | yes | no | no |
| clang-tidy, cppcheck | yes | no | no |
| ASan with UBSan, TSan, fuzzing | yes | no | no |
| Browsers | Chromium, Firefox | Chromium, Firefox, WebKit | Chromium, Firefox |
| Packaged desktop app, automated | yes (`tauri-driver`) | planned (DECISIONS.md D-011) | planned (DECISIONS.md D-011) |
| No-network gate | yes (`strace`) | planned | planned |
| Offline mirror proof | yes | no | no |

Status on real hardware: only the Linux column has been executed so far, in a
container. The macOS and Windows jobs have never run; expect first-run fixes.
