# PROGRESS

## Current state

- **Milestone**: none started. The First Task (design documents) is complete
  and **awaiting your review**. M0 will not start until you approve.
- **Application code**: none. By instruction, no application code has been
  written.
- **Test suite**: does not exist yet. Nothing has been built or run, so there
  is no test output to report.

## Session log

### 2026-12-10, session 1: First Task

Done:

- ARCHITECTURE.md: all 16 required architecture topics, module and deployment
  diagrams, core C++ interfaces, protobuf API, event schema, requirements
  schema, review provider interface, and mesh streaming format.
- SECURITY.md: STRIDE threat models for desktop and server, trust boundaries,
  key management, file encryption format, policy model, audit log design, web
  controls, and the negative-test matrix.
- COSTS.md: free-tool confirmation and ten deferred paid steps.
- docs/PLAN_M0_M3.md: task breakdown with acceptance criteria.
- RISKS.md: 15 risks with mitigations.
- THIRD_PARTY_LICENSES.md: every planned dependency and its obligations.
- DECISIONS.md: 19 proposed decisions.

Not verified in this session (stated so nothing is mistaken for a tested
fact):

- No dependency has been downloaded, built, or pinned. Licences in
  THIRD_PARTY_LICENSES.md are from prior knowledge and are re-verified against
  the pinned versions in M0.
- Mermaid diagrams: all seven were rendered with mermaid-cli and parse without errors; layout on GitHub was not inspected.
- Current GitHub billing terms for self-hosted runners and the Microsoft
  Build Tools licence position (COSTS.md section 4).

Environment notes for the next session (Linux container): CMake 3.28, Ninja,
GCC 13, Clang 18, Node 22, Python 3.13, and Rust 1.97 are present. Emscripten,
`protoc`, vcpkg, and all C++ libraries are not installed and must come through
vcpkg and the mirror in M0.

## Next steps

1. Your review of the First Task documents, especially the "needs review"
   entries in DECISIONS.md and the four requests at the end of
   docs/PLAN_M0_M3.md.
2. On approval: begin M0 at task M0-01.

## Known bugs

None (no code).

## Open questions for the owner

See docs/PLAN_M0_M3.md, "What I need from you before M0 starts".
