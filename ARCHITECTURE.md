# ARCHITECTURE

Status: **design baseline, pre-M0. No application code exists yet.**
This document is the contract for the code that follows. It is updated in the
same pull request as any change that alters it.

"Astra CAD" is a working product name and `.astracad` a working file
extension; both are placeholders until you choose final ones.

Contents

1. Conventions: units, tolerances, identifiers
2. System overview and module map
3. Repository layout
4. Process model and deployment (desktop sidecar, server)
5. Kernel adapter (`astra::geom`)
6. Document model
7. Dependency graph and recompute
8. Topological naming
9. Commands, transactions, undo/redo, macro recording
10. Event stream and Observer API
11. Client/core API (protobuf over WebSocket)
12. Geometry streaming and the mesh format
13. Latency design
14. Selection system
15. Native file format
16. Units, parameters, equations, configurations
17. Threading
18. Security services (policy, audit, keys)
19. Identity
20. Requirements engine
21. Design review provider interface
22. Sketch solver
23. Assembly, drawings, and data exchange
24. UI architecture
25. Extension points for the v1 non-goals
26. Test architecture

---

## 1. Conventions

### 1.1 Units

- Internal length unit: **millimetre**. Internal angle unit: **radian**.
  Internal mass unit: **kilogram**. Density is stored in kg/mm^3 internally and
  shown in user units. Everything inside the core is stored in internal units
  as `double`; units exist only at the boundary (property editing, expressions,
  import/export, display, requirements).
- Millimetres are chosen because OCCT, STEP defaults, and mechanical drawings
  are millimetre-native, which avoids scale factors on every kernel call.

### 1.2 Tolerances

Three distinct tolerances, each with one named constant in
`core/base/tolerance.h`. No bare literals elsewhere.

| Name | Value | Meaning |
|---|---|---|
| `kKernelLinear` | 1e-7 mm | OCCT `Precision::Confusion()`. The B-rep vertex/edge tolerance floor. Never changed. |
| `kModelLinear` | 1e-3 mm (= 1e-6 m, the specified default) | The modeling tolerance: "are these two things the same" for coincidence detection, signature matching, sewing, golden-model comparison, and requirement margins. |
| `kModelAngular` | 1e-9 rad | Parallel/perpendicular/tangent classification above the kernel. OCCT's own `Precision::Angular()` (1e-12) remains in force inside the kernel. |
| `kSolverResidual` | 1e-10 (scaled, see section 22) | Sketch and assembly solver convergence. |

Justification for keeping the kernel at 1e-7 mm rather than forcing 1e-3 mm
into OCCT: raising OCCT's tolerances makes booleans and fillets fuzzier and
grows shape tolerances after every operation. The specified 1e-6 m value is
used where it belongs, in model-level comparisons. Fuzzy booleans use an
explicit per-operation fuzzy value, default `kModelLinear / 10`, recorded on
the feature.

Golden tests compare volume and area with relative tolerance 1e-6 and bounding
boxes with `kModelLinear`.

### 1.3 Identifiers

| ID | Type | Scope | Notes |
|---|---|---|---|
| `DocumentId` | UUIDv4 (128 bit) | global | Generated once at creation, stored in the file header. |
| `ObjectId` | `uint64`, monotonically allocated per document | document | Deterministic allocation so a replayed session yields identical IDs. Never reused. |
| `TopoId` | `uint64` | document | Interned handle for a persistent topological name (section 8). Stable across recompute and across save/load. This is what the client picks and what commands reference. |
| `EntityId` | `uint32` | sketch | Sketch geometry and constraint IDs, allocated per sketch, never reused. |
| `Revision` | `uint64` | document | Incremented by every committed transaction. |
| `SessionId`, `UserId` | UUIDv4 | server | |

### 1.4 Error handling

The core does not use exceptions for expected failures. Every fallible
operation returns `astra::Result<T>` (a small in-house `expected`-like type,
since `std::expected` is C++23). OCCT exceptions (`Standard_Failure`) and
signals are caught **inside the kernel adapter only** and converted to
`KernelError`. Nothing above the adapter can receive an OCCT exception.

---

## 2. System overview

```mermaid
flowchart TB
  subgraph Clients["Thin clients: one TypeScript codebase"]
    UI["UI app (React, TypeScript)"]
    R["Renderer abstraction -> three.js WebGL2"]
    W["Sketch solver (WASM)"]
    UI --- R
    UI --- W
  end
  subgraph Shell["Desktop only"]
    T["Tauri 2 shell (Rust): launches sidecar, passes token"]
  end
  UI <-->|"protobuf over binary WebSocket"| GW
  T -.->|"spawn, token on stdin"| GW
  subgraph Core["CAD core: one C++20 binary, two modes"]
    GW["Broker: transport, sessions, identity"]
    POL["Policy service"]
    AUD["Audit log"]
    KEY["Key service"]
    ENG["Document engine (one per open document)"]
    GW --> POL
    POL --> AUD
    GW --> KEY
    GW <-->|"internal IPC"| ENG
    subgraph EngineMods["Engine modules"]
      DOC["Document model, DAG, transactions"]
      NAM["Topological naming"]
      FEAT["Features: sketch, part, assembly, drawing"]
      SOLV["Sketch and assembly solvers (Eigen)"]
      REQ["Requirements engine"]
      MESH["Tessellation and mesh streaming"]
      GEOM["Kernel adapter astra::geom"]
      OCCT["OCCT (LGPL, dynamic)"]
      DOC --> FEAT --> GEOM --> OCCT
      FEAT --> NAM
      FEAT --> SOLV
      DOC --> REQ
      DOC --> MESH --> GEOM
    end
    ENG --- EngineMods
    PY["Script host (sandboxed process, CPython + pybind11)"]
    REV["Review providers (deterministic, llama.cpp process, remote)"]
    GW <--> PY
    GW <--> REV
  end
```

Dependency rule, enforced by CMake target visibility and an include-path lint
in CI:

```
base  <-  geom(adapter)  <-  naming  <-  doc  <-  features  <-  engine  <-  broker  <-  main
              ^                                      ^
            OCCT (private)                        solver (Eigen only; no geom, no doc)
```

- Only `core/geom/occt/*.cpp` may include OCCT headers. A CI check greps every
  other translation unit's preprocessed include list and fails on any OCCT
  header.
- `solver` depends on nothing but Eigen and `base`, which is what lets it
  compile to WebAssembly unchanged.
- No module depends on the UI. The core runs headless.

---

## 3. Repository layout

```
/
├─ ARCHITECTURE.md  SECURITY.md  COSTS.md  DECISIONS.md  PROGRESS.md
├─ RISKS.md  THIRD_PARTY_LICENSES.md
├─ docs/                    plans, API docs, deployment guides
├─ proto/astra/cad/v1/      the API, single source of truth (*.proto)
├─ core/                    C++20
│  ├─ base/                 Result, ids, tolerance, units, logging (secret-safe), json
│  ├─ geom/                 kernel adapter: public headers (no OCCT) + occt/ (private impl)
│  ├─ solver/               sketch + rigid-body solvers (Eigen); also built to WASM
│  ├─ naming/               persistent topological naming
│  ├─ doc/                  document, objects, properties, DAG, transactions, commands
│  ├─ features/             sketch/, part/, assembly/, drawing/, refgeom/
│  ├─ exchange/             step/ iges/ stl/ threemf/ obj/ dxf/ pdf/
│  ├─ format/               native container, schema migrations
│  ├─ security/             policy, audit, crypto (libsodium wrappers), keystore, pkcs11, licensing
│  ├─ identity/             accounts, sessions, TOTP, (later) OIDC/SAML
│  ├─ requirements/         schema, checker, report
│  ├─ review/               provider interface, deterministic provider, llama provider, remote
│  ├─ scripting/            script host, pybind11 module, sandbox per OS
│  ├─ engine/               document engine process, recompute scheduler, mesh streaming
│  ├─ broker/               transport (HTTP/WS/TLS), session, routing, static file server
│  └─ app/                  main(): mode selection (sidecar | server | engine | script-host | ...)
├─ ui/                      TypeScript: Vite + React
│  ├─ src/api/              generated protobuf-es types + connection
│  ├─ src/render/           Renderer interface, three.js WebGL2 implementation
│  ├─ src/solver/           WASM solver loader + typed wrapper
│  ├─ src/features/         sketch, part, assembly, drawing, requirements, review, admin panels
│  └─ src/shell/            tree, property panel, command manager, viewport, banner
├─ desktop/                 Tauri 2 shell (Rust), installer config
├─ server/                  Containerfile, systemd unit, deployment config
├─ tests/
│  ├─ golden/               golden-model expectations
│  ├─ e2e/                  Playwright (browser engines + desktop)
│  ├─ py/                   pytest (scripting + end-to-end over the API)
│  ├─ fuzz/                 libFuzzer harnesses + corpora
│  └─ security/             negative tests (no-network, token, tamper, policy, headers)
├─ test_models/             scripted real parts + their requirements documents
├─ tools/                   ci/ (orchestrator-agnostic scripts), license-check/, sbom/, sign/
├─ third_party/             vcpkg overlay ports and triplets, vendored mirror index
└─ vcpkg.json  vcpkg-configuration.json  CMakeLists.txt  CMakePresets.json
```

---

## 4. Process model and deployment

### 4.1 One binary, several roles

`astracad-core` is one executable. Its first argument selects a role:

| Role | Purpose | Network | File system |
|---|---|---|---|
| `sidecar` | Broker for the desktop app. One user. | Loopback listener only. | User's files via policy. |
| `server` | Broker for the browser app. Multi-user. | TLS listener. | Project store. |
| `engine` | Document engine: owns one open document, all modeling. Child of a broker. | **None.** | **None** (scratch dir only). |
| `script-host` | Runs Python. Child of a broker. | None unless policy grants. | Approved paths only. |
| `import-worker` | Parses untrusted foreign files. Child of a broker. | None. | Reads one input handle. |
| `review-llm` | Runs llama.cpp. Child of a broker. | None. | Reads the model file. |
| `license-server` | Optional on-prem floating license server. | TLS listener. | License store. |

The broker is the only process that touches the network, the key store, the
audit log, and user-visible storage. Engines, script hosts, import workers,
and the local AI process are **OS-sandboxed children** that receive bytes from
the broker and return bytes to it. This makes "no model data leaves the core
except through a path the policy service approved" a structural property: the
processes holding model data have no way out except through the broker, and
every broker egress path calls the policy service.

It also contains OCCT crashes. A kernel segfault kills one engine; the broker
reports the failure, restarts the engine, and restores from encrypted
autosave. Other users' documents are unaffected.

Sandbox mechanisms (all free, all OS-provided): Linux seccomp-bpf, Landlock,
and namespaces; macOS `sandbox_init` profiles; Windows restricted tokens, job
objects, and AppContainer. Details in SECURITY.md section 9.

Sequencing: the `EngineHost` interface exists from M0. M0 hosts the engine
in-process (there is no document yet, only a cube). The process split and
sandboxes land in M1 with the document model. This is a scheduling choice,
not a stub: both hosts implement the same interface and run the same tests.

### 4.2 Desktop sidecar deployment

```mermaid
flowchart LR
  subgraph Machine["User's machine, offline"]
    subgraph App["Tauri app"]
      WV["System webview: bundled UI"]
      RS["Rust shell"]
    end
    subgraph CoreP["astracad-core sidecar"]
      B["Broker: 127.0.0.1, ephemeral port"]
      E["Engine child (sandboxed)"]
      S["Script host child (sandboxed)"]
    end
    KS["OS keystore"]
    FS["Local .astracad files (encrypted)"]
    RS -->|"1 spawn; 32-byte token on stdin"| B
    B -->|"2 port on stdout"| RS
    RS -->|"3 port and token via Tauri IPC"| WV
    WV <-->|"4 ws://127.0.0.1:port, token in Hello"| B
    B <--> E
    B <--> S
    B <--> KS
    B <--> FS
  end
```

- The token is 32 random bytes from the OS CSPRNG, generated by the shell per
  launch, passed on stdin (never argv or environment, which other processes
  can read), and compared in constant time.
- The broker binds `127.0.0.1` and `::1` only, on a port chosen by the OS. It
  refuses to start in `sidecar` role with any other bind address.
- The broker checks the WebSocket `Origin` against the Tauri app origin and
  rejects everything else, which blocks other local web pages from connecting
  even if they guess the port.
- The sidecar exits when its stdin closes (the shell died), so no orphaned
  core keeps keys in memory.
- Identity is the OS user name plus possession of the token.
- No updater, no telemetry, no outbound sockets. Enforced by test (SECURITY.md
  section 12).

### 4.3 Server deployment

```mermaid
flowchart LR
  subgraph Browsers["User browsers (Chrome, Edge, Firefox, Safari)"]
    C1["UI bundle + WASM solver"]
  end
  subgraph Host["Self-hosted machine or OCI container"]
    subgraph CoreS["astracad-core server"]
      B["Broker: HTTPS + WSS, static UI, auth, policy, audit"]
      E1["Engine: doc A"]
      E2["Engine: doc B"]
      SH["Script hosts"]
      LLM["review-llm (optional)"]
    end
    PS["Project store: encrypted documents"]
    DB["Server state: accounts, roles, policies (encrypted at rest)"]
    AL["Audit log: append-only, hash-chained"]
    KST["Key store: file-based, OS keystore, or PKCS#11 HSM"]
  end
  C1 <-->|"TLS 1.3"| B
  B <--> E1
  B <--> E2
  B <--> SH
  B <--> LLM
  B <--> PS
  B <--> DB
  B --> AL
  B <--> KST
```

- The broker serves the UI bundle itself, so deployment is one binary plus the
  OCCT shared libraries, or one container image. No reverse proxy is required;
  one may be placed in front.
- TLS is mandatory on every non-loopback listener. The server refuses to start
  without a certificate unless bound to loopback. Certificates: an ACME client
  is out of scope for the binary; the deployment guide covers `certbot`
  (Let's Encrypt, free) and a self-signed private CA for LAN use.
- Server state uses SQLite (public domain) with application-level encryption
  of sensitive columns under a key from the key store.
- One engine process per open document. An engine is shared by every session
  viewing that document, with a single writer at a time (real-time co-editing
  is a v1 non-goal; additional sessions are read-only observers).

---

## 5. Kernel adapter (`astra::geom`)

The adapter is the only code that knows OCCT exists. Its public headers use
only standard types and our own value types.

Design rules:

1. `Shape` is an immutable, cheaply copyable value (pimpl over a shared
   `TopoDS_Shape`). Operations return new shapes.
2. Every operation returns `Result<OpResult>`, where `OpResult` carries the
   output shape **and its evolution** (which input sub-shape each output
   sub-shape was generated or modified from). Naming depends on this, so an
   operation cannot be added to the adapter without supplying evolution.
3. Every result is validated with `BRepCheck_Analyzer` before it is returned.
   An invalid result is first passed through a bounded heal attempt
   (`ShapeFix`); if still invalid the operation returns
   `KernelError::InvalidResult` with a user-facing message. Healing is
   reported in `OpResult::diagnostics`, never silent.
4. Every long operation takes a `CancelToken` and a progress sink, bridged to
   OCCT's `Message_ProgressRange`.
5. The adapter is deterministic for a given input: OCCT parallel flags are set
   explicitly per operation, and sub-shape enumeration order is the canonical
   `TopExp::MapShapes` order.

```cpp
// core/geom/shape.h : no OCCT includes
namespace astra::geom {

enum class ShapeKind : uint8_t { Compound, CompSolid, Solid, Shell, Face, Wire, Edge, Vertex };

// Index of a sub-shape in the canonical indexed map of its owning shape.
struct SubShape {
  ShapeKind kind;
  uint32_t  index;            // 1-based, canonical map order
  auto operator<=>(const SubShape&) const = default;
};

class Shape {                  // immutable value; null-able
 public:
  Shape();
  bool      isNull() const;
  ShapeKind kind() const;
  uint32_t  count(ShapeKind sub) const;
  Shape     sub(SubShape s) const;
  std::optional<SubShape> find(const Shape& subShape) const;
  uint64_t  contentHash() const;   // hash of geometry+topology; cache key for meshes
 private:
  struct Impl; std::shared_ptr<const Impl> impl_;
  friend struct Access;            // adapter-internal
};

struct Diagnostic { enum class Level { Info, Warning, Error } level; std::string message; };

enum class KernelErrorCode {
  InvalidInput, OperationFailed, InvalidResult, Cancelled, Unsupported, ResourceLimit
};
struct KernelError { KernelErrorCode code; std::string userMessage; std::string detail; };

// How output sub-shapes relate to input sub-shapes. Normalized from
// BRepTools_History / BRepBuilderAPI_MakeShape::Modified/Generated/IsDeleted.
enum class Relation : uint8_t { Modified, Generated, Deleted };
struct EvolutionRecord {
  uint32_t  input;               // which input shape (index into the op's inputs)
  SubShape  from;                // sub-shape of that input
  Relation  relation;
  std::vector<SubShape> to;      // sub-shapes of the output (empty when Deleted)
};
struct Evolution {
  std::vector<EvolutionRecord> records;
  // Output sub-shapes with no ancestor at all (pure creations, e.g. caps).
  std::vector<SubShape> created;
};

struct OpResult {
  Shape shape;
  Evolution evolution;
  std::vector<Diagnostic> diagnostics;
};

}  // namespace astra::geom
```

```cpp
// core/geom/ops.h : excerpt; one free function per kernel operation
namespace astra::geom {

struct OpContext { CancelToken cancel; ProgressSink* progress = nullptr; };

// 2D profile description produced by the sketcher (exact curves, no OCCT types).
struct Profile;          // closed loops of Curve2d segments on a Plane, with per-segment source tags
struct Plane { Vec3 origin, xAxis, normal; };

struct ExtrudeParams {
  Vec3 direction; double depth1; double depth2 = 0;   // two-direction / midplane resolved by caller
  double draftAngle = 0; std::optional<Shape> upToFace;
};
Result<OpResult> extrude(const Profile&, const ExtrudeParams&, const OpContext&);
Result<OpResult> revolve(const Profile&, const Axis&, double angle, const OpContext&);
Result<OpResult> sweep(const Profile&, const Shape& path, const SweepParams&, const OpContext&);
Result<OpResult> loft(std::span<const Profile>, const LoftParams&, const OpContext&);

enum class BoolOp { Union, Subtract, Intersect };
Result<OpResult> boolean(BoolOp, const Shape& target, std::span<const Shape> tools,
                         double fuzzy, const OpContext&);

struct FilletEdge { SubShape edge; std::vector<std::pair<double,double>> radiusLaw; }; // (param, r)
Result<OpResult> fillet(const Shape&, std::span<const FilletEdge>, const OpContext&);
Result<OpResult> chamfer(const Shape&, std::span<const ChamferEdge>, const OpContext&);
Result<OpResult> shell(const Shape&, std::span<const SubShape> openFaces, double thickness, const OpContext&);
Result<OpResult> draft(const Shape&, std::span<const SubShape> faces, const Plane& neutral, double angle, const OpContext&);
Result<OpResult> transform(const Shape&, const Transform&, bool copy);

// Queries
struct MassProps { double volume, area; Vec3 centroid; Mat3 inertiaAboutCentroid; };
Result<MassProps> massProperties(const Shape&);            // unit density; caller scales
Box3 boundingBox(const Shape&, bool precise);
struct SurfaceInfo { SurfaceType type; Vec3 origin, axis; double r1, r2; double area; Vec3 centroid; };
struct CurveInfo   { CurveType type; Vec3 origin, axis, start, end; double radius, length; };
SurfaceInfo surfaceInfo(const Shape& face);
CurveInfo   curveInfo(const Shape& edge);
Result<double> minDistance(const Shape&, const Shape&, Vec3* p1, Vec3* p2);
std::vector<SubShape> adjacentFaces(const Shape& owner, SubShape edgeOrVertex);
Result<CheckReport> check(const Shape&);                    // BRepCheck + small-edge/gap analysis

// Tessellation
struct MeshParams { double linearDeflection; double angularDeflection; bool relative; };
Result<TessellatedBody> tessellate(const Shape&, const MeshParams&, const OpContext&);

// Hidden-line removal for drawings (HLRBRep, exact)
Result<HlrResult> hiddenLines(const Shape&, const Projector&, const OpContext&);

// Serialization (BREP blobs for caches; versioned by OCCT format id)
Result<std::vector<std::byte>> toBrep(const Shape&);
Result<Shape> fromBrep(std::span<const std::byte>);

}  // namespace astra::geom
```

`TessellatedBody` is defined in section 12. Data exchange (STEP, IGES, STL,
OBJ) lives in `core/exchange` and reaches OCCT's translators through a small
second adapter surface, `geom/exchange_backend.h`, with the same rule: no OCCT
types in the header.

---

## 6. Document model

> **As built in M1** (`core/doc`): objects are data plus a registered
> `TypeDescriptor` rather than C++ subclasses (DECISIONS D-034); `SketchData`,
> expression-driven dependencies, and the `RolledBack` status are deferred as
> recorded there. Snapshots, revisions, and ids follow D-035; previews D-036.

A `Document` owns `Object`s. An object has a type, a stable `ObjectId`, a
user-visible name, and a set of typed, serializable `Property` values. All
state that defines the model lives in properties; everything else (shapes,
meshes, solver state) is derived and can be discarded and recomputed.

Object type hierarchy (single inheritance, registered in a type registry so
files and commands refer to types by stable string name):

```
Object
├─ Parameter            global named quantity or equation
├─ Material             density and descriptive data (library entry or document-local)
├─ ReferenceGeometry    Plane | Axis | Point | CoordinateSystem
├─ Sketch               entities, constraints, support (plane or face reference)
├─ Feature              anything that produces or modifies a body
│  ├─ Extrude, Revolve, Sweep, Loft, Rib
│  ├─ Fillet, Chamfer, Shell, Draft, Hole
│  ├─ LinearPattern, CircularPattern, CurvePattern, Mirror
│  ├─ Boolean
│  └─ Import            dumb solid from a foreign file
├─ Body                 a named solid; result of the last feature that targets it
├─ Part                 container: bodies, features, sketches, material assignment
├─ Assembly             Component instances (external references), Mates, exploded views
├─ Drawing              Sheets, Views, Dimensions, Annotations, Tables
├─ RequirementsSet      requirements and their bindings
└─ Configuration        named set of parameter/suppression overrides
```

Property types (closed set; each has a JSON codec and a protobuf codec):

`Bool`, `Int`, `Float`, `String`, `Enum`, `Quantity` (value in internal units
plus display unit, optionally driven by an expression), `Vec3`, `Placement`,
`ObjectRef`, `ObjectRefList`, `TopoRef` / `TopoRefList` (references to faces,
edges, and vertices by persistent name), `SketchData` (entities and
constraints), `Table`, and `Json` (schema-validated, for requirements).

```cpp
// core/doc/object.h : excerpt
namespace astra::doc {

enum class Status : uint8_t {
  UpToDate, Dirty, Failed, SuppressedByUser, SuppressedByUpstream, RolledBack
};
struct ObjectState { Status status; std::string message; std::vector<Diagnostic> diagnostics; };

class Object {
 public:
  virtual ~Object() = default;
  ObjectId           id() const;
  std::string_view   typeName() const;          // stable, e.g. "Part.Extrude"
  const PropertyMap& properties() const;
  ObjectState        state() const;

  // Declares which properties exist. Called once per type by the registry.
  static void describe(TypeDescriptor&);

  // Dependencies are derived, never stored separately: every ObjectRef,
  // TopoRef, and expression reference in the properties is an edge.
  void collectDependencies(std::vector<ObjectId>& out) const;

 protected:
  // Recompute. Pure function of own properties and the outputs of
  // dependencies, read through ctx. Must not touch other objects' properties.
  virtual Result<void> execute(ExecContext& ctx) = 0;
  friend class Recompute;
};

class Feature : public Object {
 public:
  // Derived output, not a property: the body shape after this feature, plus
  // the naming table for its sub-shapes.
  const geom::Shape&         shape() const;
  const naming::NameTable&   names() const;
};

class Document {
 public:
  DocumentId id() const;
  Revision   revision() const;

  const Object* find(ObjectId) const;
  // All mutation goes through a Transaction (section 9). There is no other
  // mutating API on Document.
  Transaction begin(std::string_view label, const Actor&);

  // Read-only consistent view for API threads while a recompute runs.
  std::shared_ptr<const Snapshot> snapshot() const;
};

}  // namespace astra::doc
```

Feature order. Within a Part, features form an ordered list (the feature
tree). A feature's implicit input is the output of the previous non-suppressed
feature targeting the same body; this is a dependency edge like any other. The
rollback bar is a per-part index: features after it take status `RolledBack`
and contribute nothing.

---

## 7. Dependency graph and recompute

> **As built in M1**: level-parallel recompute with early cut-off by output
> hash (DECISIONS D-037, D-038); commands, events, recording, replay, and
> observers follow D-039.

- **Graph**: nodes are objects. Edges are derived from properties (object
  references, topological references, expression references, and feature
  order). The graph is rebuilt incrementally when a transaction changes a
  link-bearing property.
- **Cycle detection**: performed inside the transaction, before commit, with
  an incremental check from the changed node. A transaction that would create
  a cycle fails with an error naming the objects on the cycle, and nothing is
  committed. The graph therefore never contains a cycle.
- **Dirty propagation**: committing a transaction marks the touched objects
  `Dirty` and propagates along outgoing edges. A changed `Parameter` dirties
  exactly the objects whose expressions reference it.
- **Recompute**: topological order over dirty nodes only. Each node's
  `execute` runs with read access to its dependencies' outputs. Independent
  subgraphs (different bodies, different parts) run in parallel on the worker
  pool.
- **Early cut-off**: after `execute`, the output `contentHash` is compared
  with the previous one. If unchanged, dependents that were dirty only because
  of this node are marked clean without executing.
- **Failure semantics**: a failing `execute` sets `Failed` with a user message
  and keeps the object's previous output out of circulation. Every transitive
  dependent becomes `SuppressedByUpstream`. For features in a body chain, the
  body displays the output of the last successful feature before the failure.
  The document stays open and editable; nothing throws past the recompute
  scheduler.
- **Result**: each recompute produces a `RecomputeReport` (per-object status,
  timings, changed bodies) that drives the state diff and mesh streaming
  (sections 11 and 12) and the requirements checker (section 20).

```mermaid
stateDiagram-v2
  [*] --> Dirty: created or input changed
  Dirty --> UpToDate: execute ok
  Dirty --> Failed: execute error
  Dirty --> SuppressedByUpstream: a dependency failed
  UpToDate --> Dirty: input changed
  Failed --> Dirty: input changed
  SuppressedByUpstream --> Dirty: upstream fixed
  UpToDate --> SuppressedByUser: suppress
  SuppressedByUser --> Dirty: unsuppress
  UpToDate --> RolledBack: rollback bar moved above
  RolledBack --> Dirty: rollback bar moved below
```

---

## 8. Topological naming

The requirement: a reference to a face, edge, or vertex made at one point in
history must keep pointing at the same *logical* element after upstream edits
change the number, order, and geometry of sub-shapes. OCCT's own sub-shape
indices are not stable, so no stored reference ever contains one.

### 8.1 Names

Every face, edge, and vertex of every feature output has a **persistent
name**: a structured value describing how the element came to exist.

```cpp
// core/naming/name.h
namespace astra::naming {

enum class Role : uint16_t {         // role within the creating feature
  None, StartCap, EndCap, Side, RevolveSide, SweepSide, LoftSide,
  FilletSurface, ChamferSurface, ShellInner, ShellRim, DraftFace,
  HoleWall, HoleBottom, HoleCounterbore, HoleCountersink, ImportedFace, /* ... */
};

struct SourceTag {                   // what in the feature's input generated this element
  ObjectId  sketch = 0;              // sketch that owns the generating entity, if any
  EntityId  entity = 0;              // sketch entity (line, arc, ...) or 0
  uint8_t   entityEnd = 0;           // 0 = curve, 1 = start point, 2 = end point
};

struct Name;
using NameRef = std::shared_ptr<const Name>;   // hash-consed

struct Name {
  enum class Kind : uint8_t {
    Primitive,     // created by `feature` from nothing or from a sketch entity (source, role)
    Generated,     // created by `feature` from parent element(s), e.g. fillet surface from an edge
    Modified,      // parent element survived `feature` with changed geometry
    Split,         // parent was split by `feature`; `disambiguator` orders the pieces
    Merged,        // several parents merged into one by `feature`
    Intersection,  // edge = intersection of faces; vertex = intersection of edges/faces
    PatternInstance// instance `index` of parent produced by a pattern/mirror feature
  } kind;
  geom::ShapeKind element;           // Face, Edge, or Vertex
  ObjectId   feature;                // feature that produced this name
  Role       role;
  SourceTag  source;
  std::vector<NameRef> parents;      // sorted canonically
  uint32_t   disambiguator = 0;      // see 8.3
};

}  // namespace astra::naming
```

**Faces** are named from history. **Edges** are named primarily as the
`Intersection` of their adjacent faces' names, and **vertices** as the
intersection of their incident edges' names. This is the key robustness
choice: a face's identity is anchored in what generated it (a sketch line, an
edge that was filleted), and an edge is "the edge between this face and that
face", which survives re-tessellation, reordering, and most geometry changes.
Edges and vertices that the history tracks directly (for example a sketch
vertex swept into an edge) also carry the history-derived name as an alias, so
either route can resolve them.

### 8.2 Building names during recompute

Each feature's `execute` receives the previous body's `NameTable` (sub-shape
to name) and the `Evolution` returned by the kernel adapter, and produces the
new table:

1. For each `Generated` record from a sketch entity: `Primitive(feature, role,
   source)`. The adapter's `Profile` carries a `SourceTag` on every segment,
   and extrude/revolve/sweep/loft report which segment generated which side
   face and which vertex generated which edge.
2. For each `Modified` record with one output: the output inherits the
   parent's name unchanged (geometry changed, identity did not). This keeps
   names short and stable through long histories.
3. `Modified` with several outputs: `Split(parent, feature, disambiguator)`.
4. Several inputs mapping to one output: `Merged(parents, feature)`.
5. `Generated` from existing topology: `Generated(feature, role, parents)`.
6. Elements in `Evolution::created`: `Primitive(feature, role)` with role
   assigned by the feature (caps, for example).
7. Edges and vertices then receive their `Intersection` names from the face
   names, with a disambiguator when two faces share several edges.
8. Pattern and mirror features wrap the seed's names in
   `PatternInstance(index)`.

Invariant, asserted in debug builds and tested on every golden model: within
one feature output every sub-shape has exactly one primary name, and no two
sub-shapes share one.

### 8.3 Disambiguators

When history alone leaves several candidates (a face split into three pieces,
two faces sharing two edges), the pieces are ordered by a geometric key that
is stable under small edits: the element's centroid expressed in the *parent
element's own parametric space* (for faces, the UV centroid on the parent
surface; for edges, the parameter along the parent curve or the position along
the intersection curve), quantized to `kModelLinear`. Ordering in parametric
space rather than world space means moving or rotating the feature does not
reorder the pieces.

### 8.4 Interning: `TopoId`

The document holds a `NameRegistry` mapping `Name` to `TopoId` (a `uint64`).
The registry is append-only and is saved in the native file, so `TopoId`s are
stable across recompute, undo, and sessions. The client only ever sees
`TopoId`s: in mesh data, in selection, and in commands. A `TopoRef` property
stores `{ObjectId body-or-feature, TopoId}` plus a **signature snapshot**
(8.5) taken when the reference was made.

### 8.5 Resolution with fallback

Resolving a `TopoRef` against the current output of its target runs a fixed
ladder. The rung that succeeded is recorded on the reference and surfaced in
the UI when it is not rung 1.

1. **Exact**: the name exists in the current `NameTable`.
2. **History-follow**: the name does not exist, but names derived from it do
   (`Split`, `Merged`, or `Modified` descendants). A reference to a split face
   resolves to all pieces or to the best-matching piece, depending on the
   consuming feature's declared policy (fillet takes all resulting edges; a
   sketch support takes the best match).
3. **Relaxed adjacency** (edges and vertices): match on a subset of the
   intersecting faces when one neighbour was replaced, choosing the candidate
   whose remaining neighbours match.
4. **Geometric signature**: score every candidate of the same element kind
   against the stored signature: surface or curve type, axis or normal
   direction, radius, area or length, centroid, and the names of neighbours.
   Accept only if the best score clears a threshold **and** beats the runner
   up by a margin; otherwise treat as ambiguous.
5. **Fail**: the consuming feature goes to `Failed` with the message
   "reference to <kind> lost after <feature> changed", and the UI offers
   re-selection. A fallback never silently picks a doubtful match.

### 8.6 Testing

`tests/naming/` holds the 50-case regression suite required for M4 (fillet,
chamfer, shell, hole, and sketch-on-face references under upstream edits that
add, remove, split, merge, and reorder faces). Each case records the expected
logical element by an independent geometric predicate, not by name, so the
suite cannot pass by construction. Golden models additionally assert the
uniqueness invariant and that names are identical across two independent
recomputes and across save/load with caches deleted.

---

## 9. Commands, transactions, undo/redo, macro recording

### 9.1 Commands

Every change to a document is a **command**: a protobuf message
(`astra.cad.v1.Command`, section 11) that is complete, self-describing, and
free of references to client state. A command contains IDs and values only;
no screen coordinates, no pointers, no "current selection". The client
resolves selection into `TopoRef`s before sending.

Commands are executed by handlers registered per command type:

```cpp
// core/doc/command.h
namespace astra::doc {

struct Actor { UserId user; SessionId session; std::string displayName; };

struct CommandContext {
  Document&            doc;
  Transaction&         tx;
  const Actor&         actor;
  sec::PolicyService&  policy;     // handlers for sensitive commands must consult it
};

class CommandHandler {
 public:
  virtual ~CommandHandler() = default;
  virtual std::string_view type() const = 0;                       // "part.create_extrude"
  virtual Result<void> validate(const pb::Command&, const Document&) const = 0;
  virtual Result<pb::CommandResult> apply(const pb::Command&, CommandContext&) const = 0;
  // Python source that reproduces this command through the public API.
  virtual std::string toPython(const pb::Command&) const = 0;
};

}  // namespace astra::doc
```

Pipeline for every command, with no alternative entry point:

```
receive -> schema validation -> authenticate session -> policy check
        -> validate() -> begin transaction -> apply() -> cycle check
        -> commit (revision++) -> append to command log -> emit event
        -> schedule recompute -> stream diffs and meshes
```

### 9.2 Transactions and undo

A `Transaction` records, for each touched object, the property values before
and after, plus object creation and deletion. Commit is atomic; any failure
rolls back and leaves the document untouched. The undo stack is a list of
committed transactions; undo applies the inverse as a new revision and marks
affected objects dirty. Undo depth is unlimited in memory terms because
transactions store property deltas, not shapes; derived shapes are recomputed
(and usually served from the content-hash cache).

Undo and redo are themselves commands, so they appear in the command log and
replay correctly. Live-preview edits (dragging a dimension) use a *provisional*
transaction that is replaced in place until the user confirms, so a drag
produces one undo step.

### 9.3 Command log and replay

The engine appends every committed command, with its actor and resulting
revision, to the session's command log. Replay feeds a log to a fresh
document through the same pipeline. Determinism rules that make replay exact:

- `ObjectId`, `EntityId`, and `TopoId` allocation is sequential and depends
  only on document state.
- No handler reads the clock, the locale, random numbers, or the environment.
  Timestamps live in the event envelope, not in document state.
- Kernel operations are deterministic (section 5, rule 5).
- Floating-point: the core is built without `-ffast-math`; replay equality is
  asserted by geometric comparison (volume, area, centroid, face/edge/vertex
  counts, bounding box, and the multiset of persistent names), not bitwise.

### 9.4 Macro recording

Recording is a filter over the command log: each handler's `toPython` emits a
call into the public scripting API. Because scripts can only issue the same
commands as the UI (section 18.5), a recorded macro replays through the
identical pipeline, including policy checks.

---

## 10. Event stream and Observer API

Every command, successful or not, and every security-relevant action emits one
event on the internal bus. The schema is versioned; consumers ignore unknown
fields and reject unknown major versions.

```proto
// proto/astra/cad/v1/events.proto
syntax = "proto3";
package astra.cad.v1;

message Event {
  uint32 schema_version = 1;           // currently 1
  uint64 sequence = 2;                 // strictly increasing per document
  string document_id = 3;
  google.protobuf.Timestamp time = 4;
  Actor actor = 5;                     // who
  string kind = 6;                     // what: "command", "recompute", "security", "session"
  string command_type = 7;             // e.g. "part.create_extrude"
  Command command = 8;                 // full parameters; sufficient for replay
  repeated uint64 affected_objects = 9;
  EventResult result = 10;
  uint64 revision_before = 11;
  uint64 revision_after = 12;
}

message Actor { string user_id = 1; string session_id = 2; string display_name = 3; ActorKind kind = 4; }
enum ActorKind { ACTOR_KIND_UNSPECIFIED = 0; USER = 1; SCRIPT = 2; SYSTEM = 3; REPLAY = 4; }

message EventResult {
  Outcome outcome = 1;
  string message = 2;                  // user-facing on failure or denial
  repeated ObjectStatus object_status = 3;
  enum Outcome { OUTCOME_UNSPECIFIED = 0; OK = 1; FAILED = 2; DENIED_BY_POLICY = 3; INVALID = 4; }
}
```

Bus consumers inside the broker: the audit log (security-relevant subset,
SECURITY.md section 7), the macro recorder, the session recorder, connected
clients (as state diffs), and Observers.

**Observer API.** An observer subscribes to the event stream and may query
read-only snapshots. It is read-only by construction, not by convention:

```cpp
// core/doc/observer.h
namespace astra::doc {

class DocumentView {                       // const-only facade over a Snapshot
 public:
  Revision revision() const;
  const Object* find(ObjectId) const;
  std::vector<const Object*> objectsOfType(std::string_view) const;
  ModelSummary summary() const;           // feature tree, parameters, mass props, bboxes
};

class Observer {
 public:
  virtual ~Observer() = default;
  virtual void onEvent(const pb::Event&, const DocumentView&) = 0;
};

class ObserverRegistry {
 public:
  Subscription subscribe(DocumentId, std::shared_ptr<Observer>, const Actor&);  // policy-checked
};

}  // namespace astra::doc
```

`DocumentView` exposes no mutating member and holds a `shared_ptr<const
Snapshot>`; an observer never receives a `Document&` or a `Transaction`.
Observers run on their own strand, so a slow observer cannot stall modeling.
Review providers (section 21) are observers. Remote observers use the
`Subscribe` API message and receive the same events, filtered by policy.

---

## 11. Client/core API

Transport: one binary WebSocket per client. Each frame is one serialized
`ClientMessage` or `ServerMessage`. Desktop and browser use the identical
protocol; only the authentication step differs. HTTP is used only for the UI
bundle, login/logout, health, and file upload/download bodies (which carry a
one-time ticket issued over the WebSocket after a policy check).

The API is defined before any UI code and is the only way a client talks to
the core. Files under `proto/astra/cad/v1/`:

`envelope.proto`, `session.proto`, `document.proto`, `command.proto`,
`sketch.proto`, `geometry.proto`, `events.proto`, `selection.proto`,
`requirements.proto`, `review.proto`, `security.proto`, `admin.proto`.

```proto
// envelope.proto
syntax = "proto3";
package astra.cad.v1;

message ClientMessage {
  uint64 request_id = 1;               // echoed in the response; 0 for one-way
  oneof body {
    Hello hello = 10;                  // must be first
    OpenDocument open_document = 11;
    CloseDocument close_document = 12;
    SaveDocument save_document = 13;
    ExecuteCommand execute_command = 14;
    PreviewCommand preview_command = 15;   // provisional transaction (live preview)
    CancelOperation cancel_operation = 16;
    Query query = 17;                  // measure, mass props, property read, snap points
    SetViewHints set_view_hints = 18;  // LOD wishes: pixel size, visible bodies
    Subscribe subscribe = 19;          // observer stream
    RequestTransfer request_transfer = 20; // import/export/print ticket, policy-checked
    AdminRequest admin = 30;           // server mode, admin role only
    ReviewRequest review = 31;
    RunScript run_script = 32;
    Ping ping = 99;
  }
}

message ServerMessage {
  uint64 request_id = 1;               // 0 for unsolicited pushes
  oneof body {
    HelloAck hello_ack = 10;
    Error error = 11;
    CommandResult command_result = 12;
    QueryResult query_result = 13;
    DocumentDiff document_diff = 14;   // push: object tree and property changes
    MeshUpdate mesh_update = 15;       // push: section 12
    Progress progress = 16;            // push: long operation progress
    Event event = 17;                  // push: observer stream
    SketchState sketch_state = 18;     // push: authoritative solve result
    RequirementsState requirements_state = 19;
    ReviewFeedback review_feedback = 20;
    TransferTicket transfer_ticket = 21;
    AdminResponse admin = 30;
    SecurityNotice security_notice = 31;   // e.g. "export blocked by policy"
    Pong pong = 99;
  }
}

message Error {
  Code code = 1; string message = 2; string detail_id = 3;   // detail_id correlates with logs
  enum Code {
    CODE_UNSPECIFIED = 0; INVALID_MESSAGE = 1; UNAUTHENTICATED = 2; DENIED_BY_POLICY = 3;
    NOT_FOUND = 4; CONFLICT = 5; FAILED = 6; CANCELLED = 7; RATE_LIMITED = 8;
    UNSUPPORTED_VERSION = 9; LICENSE = 10;
  }
}
```

```proto
// session.proto
message Hello {
  uint32 protocol_major = 1; uint32 protocol_minor = 2;
  string client_kind = 3;              // "desktop" | "browser"
  oneof credential {
    bytes sidecar_token = 4;           // desktop: per-session token
    string ws_ticket = 5;              // browser: one-time ticket bound to the cookie session
  }
  repeated string compression = 6;     // client-supported codecs: "zstd", "none"
}
message HelloAck {
  uint32 protocol_major = 1; uint32 protocol_minor = 2;
  string session_id = 3; UserInfo user = 4;
  string compression = 5;
  Capabilities capabilities = 6;       // what policy allows this session to attempt
  string core_version = 7;
}
```

```proto
// command.proto : excerpt. One oneof arm per command; arms are never renumbered.
message ExecuteCommand { string document_id = 1; uint64 base_revision = 2; Command command = 3; }

message Command {
  oneof kind {
    // generic object commands
    CreateObject create_object = 1;        // type name + initial properties
    DeleteObjects delete_objects = 2;
    SetProperties set_properties = 3;      // object id + map<name, PropertyValue>
    RenameObject rename_object = 4;
    ReorderFeature reorder_feature = 5;
    SetSuppressed set_suppressed = 6;
    SetRollback set_rollback = 7;
    Undo undo = 8; Redo redo = 9;
    // sketch
    SketchEdit sketch_edit = 20;           // batched add/remove/modify of entities and constraints
    SketchDragCommit sketch_drag_commit = 21;
    // parameters, configurations
    SetParameter set_parameter = 30; ActivateConfiguration activate_configuration = 31;
    // assembly
    InsertComponent insert_component = 40; AddMate add_mate = 41; MoveComponent move_component = 42;
    // drawing, requirements, security metadata, ... added per milestone
    SetDocumentMarking set_document_marking = 80;   // policy: admin only to remove
  }
}

message PropertyValue {
  oneof v {
    bool b = 1; sint64 i = 2; double f = 3; string s = 4; Quantity q = 5; Vec3 vec3 = 6;
    Placement placement = 7; uint64 object_ref = 8; ObjectRefList object_refs = 9;
    TopoRefList topo_refs = 10; string enum_value = 11; bytes json = 12; SketchData sketch = 13;
  }
}
message Quantity { double value = 1; string unit = 2; string expression = 3; }  // expression optional
message TopoRef { uint64 owner = 1; uint64 topo_id = 2; }

message CommandResult {
  uint64 revision = 1; repeated uint64 created = 2; string message = 3;
}
```

```proto
// document.proto : excerpt
message DocumentDiff {
  string document_id = 1; uint64 from_revision = 2; uint64 to_revision = 3;
  repeated ObjectState upserted = 4;       // full property set of changed objects
  repeated uint64 removed = 5;
  repeated uint64 tree_order = 6;          // present only when order changed
  UndoState undo = 7;
  DocumentSecurity security = 8;           // marking, effective permissions; present when changed
}
message ObjectState {
  uint64 id = 1; string type = 2; string name = 3; uint64 parent = 4;
  map<string, PropertyValue> properties = 5;
  Status status = 6; string status_message = 7;
  enum Status { STATUS_UNSPECIFIED = 0; UP_TO_DATE = 1; DIRTY = 2; FAILED = 3;
                SUPPRESSED_BY_USER = 4; SUPPRESSED_BY_UPSTREAM = 5; ROLLED_BACK = 6; }
}
```

Rules:

- **Versioning**: `protocol_major` must match; minor differences are tolerated
  through proto3 unknown-field rules. Field numbers are never reused. A CI
  check (`buf breaking`, Apache 2.0) fails on wire-incompatible changes.
- **Validation**: every inbound message is size-limited before parsing,
  parsed, then validated by a per-message validator (ranges, lengths, ID
  existence, finite doubles) before any handler runs. Validators are fuzzed.
- **Optimistic concurrency**: commands carry `base_revision`. A stale command
  is rejected with `CONFLICT` and the client re-syncs.
- **Client is untrusted**: `Capabilities` exists only so the UI can grey out
  buttons. Enforcement is always in the core.
- The proto files are compiled to C++ (protobuf) and TypeScript
  (protobuf-es). The generated TypeScript contains message shapes only, no
  proprietary logic.

---

## 12. Geometry streaming and the mesh format

### 12.1 What is sent

The client never receives B-rep. It receives, per body:

- a triangle mesh with a **face range table** mapping index ranges to
  `TopoId`s,
- edge polylines, each tagged with its edge `TopoId`,
- vertex points, each tagged with its vertex `TopoId`,
- and, for analytic faces and edges, a small **snap descriptor** (plane,
  cylinder axis and radius, circle centre, line endpoints) so the client can
  highlight and snap exactly without knowing the surface.

Picking is exact because the client ray-casts triangles, finds the triangle
index, and binary-searches the face range table to get the `TopoId`; edges and
vertices are picked with screen-space tolerance against their tagged
polylines and points, with priority vertex over edge over face.

### 12.2 Message

```proto
// geometry.proto (as implemented in M0)
message MeshUpdate {
  string document_id = 1; uint64 revision = 2;
  repeated BodyMesh upserted = 3;
  repeated uint64 removed_bodies = 4;
  bool final = 5;                         // false while finer LODs are still coming
}

message BodyMesh {
  uint64 body_id = 1;
  fixed64 content_hash = 2;               // geom::Shape::contentHash; client cache key
  uint32 lod = 3;                         // 0 = coarse preview, 1 = standard, 2 = fine
  Box3 bounds = 4;                        // dequantization frame
  Appearance appearance = 5;
  BufferCodec codec = 6;                  // RAW or ZSTD, applied to every bytes field
  PositionFormat position_format = 7;     // QUANTIZED_U16 or FLOAT32
  uint32 vertex_count = 8;
  bytes positions = 9;
  bytes normals = 10;
  IndexFormat index_format = 11;          // U16 or U32
  uint32 index_count = 12;
  bytes indices = 13;
  repeated FaceRange faces = 14;
  uint32 edge_point_count = 15;
  bytes edge_positions = 16;              // float32 xyz, all edge polylines concatenated
  repeated EdgeRange edges = 17;
  repeated VertexPoint vertices = 18;
}
message FaceRange { uint64 topo_id = 1; uint32 first_index = 2; uint32 index_count = 3; }
message EdgeRange { uint64 topo_id = 1; uint32 first_point = 2; uint32 point_count = 3; }
message VertexPoint { uint64 topo_id = 1; Vec3 position = 2; }
```

Formats and element counts are explicit fields rather than a flag byte inside
a buffer, so a decoder can validate every buffer length before reading it
(both decoders do, and the C++ one is fuzzed). Snap descriptors on face and
edge ranges are added with the sketcher in M2, with new field numbers.

In M0 the `topo_id` values are provisional: `(kind << 32) | canonical index`.
Persistent names replace them in M3; clients treat the value as opaque either
way.

### 12.3 Buffer encoding

| Buffer | Encoding |
|---|---|
| `positions` | `POSITION_FORMAT_QUANTIZED_U16`: `uint16` x 3 per vertex, quantized to `bounds` (65,535 steps per axis; `value = min + q / 65535 * (max - min)`). `POSITION_FORMAT_FLOAT32`: `float32` x 3, used for bodies whose largest dimension exceeds 65,535 x the LOD's linear deflection. |
| `normals` | Octahedral encoding, `int8` x 2 per vertex. |
| `indices` | `INDEX_FORMAT_U16` when the vertex count is below 65,536, otherwise `INDEX_FORMAT_U32`. Triangles are grouped by face (one contiguous range per face). |
| `edge_positions` | `float32` x 3. Edges are not quantized so that silhouette and snapping stay crisp. |

Vertices are not shared across faces (each face owns its vertices), which
keeps hard edges correct and makes per-face ranges trivial. All buffers are
little-endian. The client reads them through a `DataView`, so no alignment is
assumed. Decoded sizes are capped, and a compressed buffer must decompress to
exactly the size its count field implies.

A cross-language fixture produced by the core
(`tests/fixtures/cube_10x20x30_lod1_zstd.bin`) is decoded by the TypeScript
unit tests, and a C++ test fails if the committed fixture no longer matches
what the core produces.

### 12.4 Incremental updates and LOD

- After each recompute, the engine compares each body's `contentHash` with
  what each session last received. Only changed bodies are tessellated and
  sent. Unchanged bodies cost nothing.
- Tessellation is cached per `(contentHash, lod)`. Undo and redo usually hit
  the cache.
- **LOD 0** (coarse deflection, relative to body size) is sent first so the
  viewport updates within the latency target. **LOD 1** follows and replaces
  it. **LOD 2** is produced on request (`SetViewHints`) when a body is large on
  screen. The client swaps LODs per body by `content_hash`.
- Deflections are relative to bounding-box diagonal with absolute clamps:
  LOD 0 = 0.5%, LOD 1 = 0.1%, LOD 2 = 0.02%, angular 28, 12, and 6 degrees.
  Values are tuning parameters recorded in DECISIONS.md once measured.
- **Compression**: negotiated in `Hello`. Loopback (desktop) defaults to `RAW`
  because compression costs more than it saves on a memory copy. Server mode
  defaults to `ZSTD` level 3 per buffer. The browser decodes with a small
  permissively licensed decoder bundled with the app.
- Back-pressure: if a client's socket buffer is above a threshold, the engine
  drops superseded mesh updates for that client (only the latest revision
  matters) rather than queueing them.

---

## 13. Latency design

| Interaction | Where it runs | Round trip to core? |
|---|---|---|
| Orbit, pan, zoom, view cube, standard views | Client | No |
| Pre-selection highlight, selection, box selection | Client (topology IDs in the mesh) | No |
| Section-plane dragging in the viewport | Client (clip planes; capping is client-side stencil) | No |
| Sketch drag | Client WASM solver at pointer rate | Reconciled: throttled `PreviewCommand`, then `SketchDragCommit` |
| Dimension edit, feature edit | Core | Yes, target < 200 ms to updated viewport |
| Measure with exact values | Core (`Query`) | Yes; client shows the snap-descriptor estimate immediately |

Budget for a feature edit on localhost, typical part: client encode and send
2 ms; validation, policy, and transaction 3 ms; recompute of the dirty tail
60 to 120 ms; LOD 0 tessellation of changed bodies 20 ms; encode, send, decode
10 ms; GPU upload and frame 16 ms. The levers when over budget: incremental
recompute with early cut-off, tessellation cache, LOD 0 first, and coalescing
(a newer preview cancels an in-flight recompute via its `CancelToken`).

Sketch reconciliation: the WASM solver and the core solver are the same C++
source. The client drags against its local copy for immediate feedback. On
pointer-up the client sends `SketchDragCommit` with the dragged entity and
target; the core solves authoritatively and returns `SketchState`, which
replaces the client's state. The two normally agree to solver tolerance; if
they differ the core wins and the sketch settles to the core's solution.

---

## 14. Selection system

- **Selection set**: an ordered list of `SelectionItem { owner ObjectId,
  TopoId (0 for whole body/object), pick point }`. It lives in the client;
  commands carry the resolved `TopoRef`s they need.
- **Filters**: face, edge, vertex, body, sketch entity, reference geometry,
  and component. Tools set the filter they need (fillet sets edge and face).
- **Pre-selection**: on pointer move the client picks against a BVH
  (three-mesh-bvh, MIT) and highlights the face range, edge polyline, or
  vertex under the cursor by drawing just that range with an overlay
  material. No core involvement.
- **Box selection**: left-to-right selects elements fully inside, right-to-left
  selects elements crossing. Computed client-side by projecting the tagged
  ranges.
- **Stability across recompute**: because selection is `TopoId`-based and
  `TopoId`s are persistent names, a selected face stays selected after a
  rebuild. After each `MeshUpdate` the client re-validates the selection set
  and drops only items whose `TopoId` no longer appears in the new mesh.
- **Select-other**: a pick returns the depth-sorted list of hits so the UI can
  cycle through hidden elements.

---

## 15. Native file format

> **As built in M1** (`core/format`, DECISIONS.md D-043 to D-046): the
> container, key slots, payload archive, schema version, migration framework,
> atomic save, and autosave store exist and are tested. Differences from the
> design below: every save uses a fresh document key, so changing slots
> rewrites the file; files are processed whole in memory (1 GiB cap); only
> the required entries are written (`naming.json`, `requirements.json`, and
> `security.json` are placeholders, and `security.json` is unsigned); cache
> entries are not written yet.

### 15.1 Goals

Versioned, encrypted, tamper-evident; caches are disposable; the same bytes
are valid on desktop and server; forward migration from day one.

### 15.2 Container

```
+--------------------------------------------------------------+
| magic "ASTRACAD\0" | container_version u16 | header_len u32  |
+--------------------------------------------------------------+
| header (canonical JSON, plaintext, authenticated)            |
|   document_id, schema_version, created_with, cipher id,      |
|   key_slots[], chunk_size, payload manifest hash             |
+--------------------------------------------------------------+
| secretstream header (24 bytes)                               |
| encrypted chunk 0 | chunk 1 | ... | final chunk (TAG_FINAL)  |
+--------------------------------------------------------------+
```

- Encryption: libsodium `crypto_secretstream_xchacha20poly1305`, 64 KiB
  chunks. The stream authenticates every chunk, their order, and the end of
  the stream, so truncation, reordering, and bit-flips are all detected. The
  plaintext header is bound in as additional data on the first chunk.
- The plaintext header contains nothing about the design: no names, no
  marking, no thumbnails.
- Key handling (data key, key slots, keystores, PKCS#11) is specified in
  SECURITY.md section 5.

### 15.3 Payload

The decrypted stream is a simple archive: a table of contents followed by
entries, each zstd-compressed.

| Entry | Content | Required |
|---|---|---|
| `manifest.json` | schema version, entry list with BLAKE2b hashes, writer version | yes |
| `document.json` | object tree: types, names, properties, feature order, parameters, configurations | yes |
| `naming.json` | `NameRegistry` (name to `TopoId`), reference signature snapshots | yes |
| `requirements.json` | requirements sets and bindings | yes (may be empty) |
| `security.json` | marking, per-document ACL, policy bindings, signature by the policy key | yes |
| `cache/brep/<ObjectId>.brep` | BREP blob of each feature output, keyed by input hash | no |
| `cache/mesh/<hash>.bin` | LOD 1 mesh per body | no |
| `cache/thumb.png` | thumbnail | no |

Properties are the source of truth. Opening a file whose `cache/` entries are
missing, stale (input-hash mismatch), or written by a different OCCT version
triggers a recompute and yields the same model. A CI test deletes caches from
every golden model file and asserts geometric equality after reopening.

**Desktop/browser identity.** Saving is performed only by the core, by the
same code, in both modes. JSON entries are written in canonical form (sorted
keys, fixed number formatting, UTF-8, no insignificant whitespace). Ciphertext
necessarily differs per save because nonces and data keys are random, so
"identical" is defined and tested as: the decrypted required entries are
byte-identical for the same document state regardless of which mode saved it.

### 15.4 Schema versioning and migration

- `schema_version` is an integer in the header and the manifest. Each object
  type additionally carries a per-type version.
- `core/format/migrations/` contains one pure function per step
  (`migrate_N_to_N+1(json) -> json`). Opening applies the chain. Migrations
  are never edited after release; a new step is added instead.
- A file with a **newer** schema than the running core is refused with a clear
  message; it is never partially loaded.
- `tests/format/fixtures/` keeps one saved file per released schema version
  forever, and CI opens every one of them with the current build.
- Saving is atomic: write to a temporary file in the same directory, `fsync`,
  rename over the original, and keep the previous version as an encrypted
  backup until the next successful save.

---

## 16. Units, parameters, equations, configurations

- `Quantity` = value in internal units + dimension (length, angle, mass, area,
  volume, density, dimensionless, and derived) + preferred display unit.
  Dimension checking is done on every assignment: assigning an angle to a
  length property is a validation error, not a silent conversion.
- **Unit registry**: mm, cm, m, in, ft, deg, rad, kg, g, lb, and compound
  units. Conversion factors are exact rationals where the definition is exact
  (1 in = 25.4 mm).
- **Parameters** are document objects with a name and either a literal
  quantity or an expression.
- **Expressions**: a small in-house recursive-descent parser and evaluator
  (no `eval`, no embedded scripting language). Grammar: numbers with optional
  units, parameter names, object-property references (`Extrude1.depth`),
  `+ - * / ^`, parentheses, and a fixed function list (`sin`, `cos`, `tan`,
  `sqrt`, `abs`, `min`, `max`, `floor`, `ceil`, `if`). Evaluation is
  unit-aware: `2*thickness + 0.5 in` works; `thickness + 30 deg` is an error.
- Any `Quantity` property can be driven by an expression. Expression
  references are dependency edges, so the DAG orders evaluation and the cycle
  check catches `a = b`, `b = a`.
- **Configurations / design tables**: a `Configuration` object holds overrides
  (parameter values and suppression states). Exactly one is active. Activating
  one is a command that applies the overrides in a transaction and recomputes.
  A design table is the tabular editor over all configurations and imports or
  exports CSV.

---

## 17. Threading

```mermaid
flowchart LR
  IO["I/O threads: WebSocket and HTTP (asio)"] --> SS["Session strands: parse, validate, auth"]
  SS --> POL["Policy check"]
  POL --> Q["Per-document command queue"]
  Q --> DS["Document strand: single writer; transactions"]
  DS --> SCH["Recompute scheduler"]
  SCH --> WP["Worker pool: feature execute, tessellation, HLR"]
  WP --> DS
  DS --> SNAP["Immutable snapshot published"]
  SNAP --> OUT["Diff and mesh encoders -> session send queues"]
  SNAP --> OBS["Observer strands"]
```

- **The API never blocks on recompute.** Committing a transaction publishes a
  new immutable `Snapshot` of properties immediately and returns
  `CommandResult`. Recompute then runs on the worker pool and publishes
  derived results as they complete. Queries are answered from the latest
  snapshot and carry the revision they reflect.
- **Single writer per document**: all property mutation happens on the
  document strand, so the document model needs no locks. Workers receive
  immutable inputs (values and `Shape`s) and return results as messages to the
  strand.
- **Progress and cancellation**: every job has a `CancelToken` and reports
  progress, which the broker streams as `Progress` messages. `CancelOperation`
  sets the token; OCCT operations poll it through the progress bridge. A
  cancelled recompute leaves the affected objects `Dirty`, never
  half-computed.
- **Coalescing**: a new command that invalidates an in-flight recompute
  cancels the affected jobs and restarts only those.
- **OCCT thread safety**: shapes shared across threads are treated as
  read-only; operations that mutate shared sub-shapes (incremental mesh
  writing triangulations into faces) operate on per-job copies. TSan runs the
  recompute and streaming test suites in CI.
- **Isolation**: the engine is a separate process (section 4.1), so the
  broker's I/O threads stay responsive even if an engine is saturated or
  crashes.

---

## 18. Security services

SECURITY.md is the authoritative specification. This section fixes the
architectural shape.

### 18.1 Policy service

One `PolicyService` in the broker. Every sensitive action calls
`authorize()` and acts only on `Allow`. There is no other route to the
resources involved, because the resources (files, sockets, clipboard payload
generation, provider channels, the script host) are owned by broker modules
whose only constructors take a `Permit` returned by the policy service.

```cpp
// core/security/policy.h
namespace astra::sec {

enum class Action : uint16_t {
  DocumentOpen, DocumentSave, DocumentExport, DocumentPrint, DocumentShareLink,
  ClipboardCopyGeometry, ScriptExecute, NetworkAccess, ReviewProviderSend,
  MarkingSet, MarkingRemove, PermissionChange, PluginLoad, ObserverSubscribe,
  ImportFile, AdminOperation,
};

struct Request {
  Action action;
  Subject subject;                // user, roles, session, client kind, auth strength
  Resource resource;              // document id, marking, project, target format/provider/host
  Context context;                // mode (sidecar/server), time, script signature state
};

struct Decision {
  enum class Effect { Allow, Deny } effect;
  std::string ruleId;             // which rule decided
  std::string userMessage;        // shown in the UI on Deny
  Obligations obligations;        // e.g. stamp marking, watermark, require audit, redact
};

// Unforgeable proof of an Allow decision. Move-only, private constructor,
// single use, bound to the request it was issued for.
class Permit;

class PolicyService {
 public:
  Result<Permit> authorize(const Request&);      // always writes an audit record
  Decision       explain(const Request&) const;  // for Capabilities; never grants access
};

}  // namespace astra::sec
```

Default is deny: an action with no matching allow rule is denied. A denial is
returned to the client as `DENIED_BY_POLICY` with the user message and is
written to the audit log. No silent fallback exists.

### 18.2 Audit log

Append-only, hash-chained records written by the broker; format, anchoring,
and verification are in SECURITY.md section 7.

### 18.3 Key service

`KeyService` abstracts where keys live behind one interface with four
backends: OS keystore (Keychain, DPAPI/Credential Manager, Secret Service),
server key file sealed under a passphrase or TPM-less machine secret, PKCS#11
(tested with SoftHSM), and passphrase (Argon2id). Document data keys never
leave the broker.

### 18.4 Document security metadata

Marking and per-document ACL live in `security.json` inside the encrypted
payload, signed with the organization's policy key. The marking is pushed to
clients in `DocumentDiff.security`, shown as a persistent banner, and applied
as an **obligation** by the policy service on every drawing sheet and export.

### 18.5 Scripting

Python runs in the `script-host` child process. The pybind11 module in that
process is a **proxy**: every call becomes a command or query sent to the
broker over the inherited IPC channel, passing through the same policy and
validation as UI commands. Python therefore has no in-process access to the
document, the kernel, or keys, and the public API is the only API there is.

---

## 19. Identity

```cpp
// core/identity/identity.h
namespace astra::identity {

struct Principal {
  UserId id; std::string userName; std::string displayName;
  std::vector<RoleId> roles; AuthStrength strength;     // Token, Password, PasswordAndTotp, Sso
};

class IdentityProvider {                     // one interface; all auth goes through it
 public:
  virtual ~IdentityProvider() = default;
  virtual std::string_view id() const = 0;   // "local", later "oidc", "saml"
  virtual Result<AuthStep> begin(const AuthRequest&) = 0;       // may require a second step
  virtual Result<Principal> complete(const AuthStepResponse&) = 0;
};

class SessionManager {
 public:
  Result<Session> create(const Principal&, const ClientInfo&);
  Result<Session> validate(SessionToken) const;
  void revoke(SessionId);
  std::vector<SessionInfo> active() const;
};

}  // namespace astra::identity
```

- v1 providers: `LocalAccounts` (server; Argon2id via libsodium
  `crypto_pwhash`, optional TOTP per RFC 6238) and `SidecarIdentity` (desktop;
  OS user name plus the per-session token).
- `AuthStep` is a small state machine (`NeedPassword`, `NeedTotp`,
  `Redirect{url}`, `Done`), which is exactly the shape OIDC and SAML need, so
  adding them means adding a provider class and its configuration, with no
  change outside `core/identity`.
- Roles map to policy subjects. Built-in roles: `admin`, `engineer`,
  `reviewer`, and `viewer`; administrators can define more.

---

## 20. Requirements engine

### 20.1 Document format

Versioned YAML or JSON (same schema; YAML is parsed to the JSON model and
validated against a JSON Schema shipped in `core/requirements/schema/`).

```yaml
schema: astra.requirements/1
id: BRKT-REQ
title: Mounting bracket requirements
revision: C
requirements:
  - id: BRKT-001
    text: The bracket mass shall not exceed 0.250 kg.
    type: mass                       # informational category
    check:
      quantity: mass
      of: { body: Bracket }
      op: "<="
      value: 0.250 kg
  - id: BRKT-002
    text: The bracket shall fit within a 120 x 80 x 40 mm envelope.
    type: envelope
    check:
      quantity: bounding_box
      of: { part: Bracket }
      frame: { coordinate_system: Origin }
      op: within
      value: [120 mm, 80 mm, 40 mm]
  - id: BRKT-003
    text: Mounting holes shall be 6.6 mm diameter, +0.2/-0.0.
    type: hole
    check:
      quantity: hole_diameter
      of: { features: [MountHoles] }
      op: in_range
      value: [6.6 mm, 6.8 mm]
      quantifier: all
  - id: BRKT-004
    text: Minimum wall thickness shall be 2.0 mm.
    type: wall_thickness
    check: { quantity: min_wall_thickness, of: { body: Bracket }, op: ">=", value: 2.0 mm }
  - id: BRKT-005
    text: Clearance between bracket and cover shall be at least 1.5 mm.
    type: clearance
    check: { quantity: clearance, between: [{ body: Bracket }, { body: Cover }], op: ">=", value: 1.5 mm }
  - id: BRKT-006
    text: Material shall be aluminium 6061-T6.
    type: material
    check: { quantity: material, of: { body: Bracket }, op: "==", value: "AL-6061-T6" }
  - id: BRKT-007
    text: Edges shall be free of burrs.
    type: workmanship               # no formal check: always reported unverified
```

Checkable quantities in v1: `mass`, `volume`, `center_of_mass`, `inertia`,
`bounding_box`, `clearance`, `hole_diameter`, `hole_depth`,
`min_wall_thickness`, `material`, `parameter`, `feature_count`, and
`interference` (boolean). Operators: `<`, `<=`, `>`, `>=`, `==`, `!=`,
`in_range`, `within`. Targets bind by object name in the file and are resolved
to `ObjectId`/`TopoId` bindings on import; bindings are stored in the document
so renames do not break them.

### 20.2 Checker

```cpp
// core/requirements/checker.h
namespace astra::req {

enum class Verdict : uint8_t { Pass, Fail, Unverified };

struct Evidence {                     // traceability
  std::vector<ObjectId> objects;
  std::vector<TopoRef>  geometry;     // faces/edges that satisfy or violate
  std::string           note;
};

struct CheckResult {
  std::string requirementId;
  Verdict     verdict;
  std::optional<Quantity> measured;
  std::optional<Quantity> limit;
  std::optional<Quantity> margin;     // signed; negative means violated
  std::string reason;                 // why Unverified, when applicable
  Evidence    evidence;
  Revision    evaluatedAt;
};

class Checker {
 public:
  // Deterministic. Same snapshot, same results.
  std::vector<CheckResult> evaluate(const RequirementsSet&, const DocumentView&) const;
};

}  // namespace astra::req
```

Rules, each covered by a test:

- A requirement **without** a `check` is always `Unverified`.
- A `check` whose target cannot be resolved, whose feature is failed or
  suppressed, or whose measurement fails is `Unverified` with the reason. It
  is never `Pass`.
- Comparisons use `kModelLinear` (or the analogous unit tolerance); a value
  within tolerance of the limit passes and the margin is shown as zero.
- Evidence always names the geometry: for wall thickness the two closest
  faces, for clearance the closest face pair and points, for holes each
  offending hole wall, for envelope the faces at the violated extent.
- The checker runs after every recompute for requirements whose bound objects
  were affected (it is a DAG node per requirement), and pushes
  `RequirementsState`.
- Only the checker can set a verdict. No API, script, or review provider can
  write one.

The verification report is generated from `CheckResult`s as PDF and as JSON
with the same content, stamped with the document marking, the document
revision, and the requirements document revision.

---

## 21. Design review provider interface

```cpp
// core/review/provider.h
namespace astra::review {

struct ModelSummary {                       // (a) semantic summary; no B-rep
  std::vector<FeatureSummary>   featureTree;
  std::vector<ParameterSummary> parameters;
  std::vector<BodySummary>      bodies;     // mass props, bounding boxes, material
  std::vector<req::CheckResult> requirementResults;
  std::string requirementsText;             // the requirement texts and ids
};

struct RenderedView { std::string name; int width, height; std::vector<std::byte> png; };  // (b) optional

struct ReviewInput {
  DocumentId document; Revision revision;
  ModelSummary summary;
  std::vector<RenderedView> views;          // empty unless policy allows images
  std::span<const pb::Event> recentEvents;  // (c) event stream window
};

enum class Severity : uint8_t { Info, Suggestion, Concern };

struct FeedbackItem {
  std::string text;
  Severity severity;
  std::vector<std::string> requirementIds;  // must reference existing ids
  std::vector<ObjectId>    objects;         // must reference existing objects
  std::vector<TopoRef>     geometry;
  bool advisory;                            // true for every non-deterministic provider
};

struct ProviderInfo {
  std::string id, displayName;
  bool deterministic;                       // only the built-in checker provider
  bool sendsDataOffHost;                    // true for remote providers
  bool wantsImages;
};

class ReviewProvider {
 public:
  virtual ~ReviewProvider() = default;
  virtual ProviderInfo info() const = 0;
  virtual Result<std::vector<FeedbackItem>> review(const ReviewInput&, const CancelToken&) = 0;
};

}  // namespace astra::review
```

The **review service** in the broker is the only caller of providers:

1. `PolicyService::authorize(ReviewProviderSend, document, provider)`. Admin
   policy decides which providers may receive which documents (by marking,
   project, and role). Denied calls are reported in the review panel.
2. Builds `ReviewInput`, applying obligations (strip images, redact names).
3. Writes the full request to the audit log, calls the provider, and writes
   the full response to the audit log.
4. **Post-validates** the response: every item must link to at least one
   existing requirement ID or object; unknown IDs are removed; items with no
   valid link are dropped and counted. `advisory` is forced to `true` for
   every provider where `deterministic` is false.
5. Publishes `ReviewFeedback`. The feedback type has no verdict field, and the
   requirements engine has no input from the review service, so AI output
   cannot mark a requirement passed.

Providers:

| Provider | Process | Default | Notes |
|---|---|---|---|
| `deterministic` | in broker | on | Wraps the checker: fails and low-margin passes as structured feedback. |
| `local-llm` | `review-llm` child, sandboxed, no network | off until a model file is configured | llama.cpp with grammar-constrained JSON output so responses always parse. The model file is supplied by the administrator and pinned by hash. |
| `remote` | broker HTTPS client | **compiled out by default** (`ASTRA_ENABLE_REMOTE_REVIEW=OFF`) and also disabled in configuration | Interface only. A deferred paid option; see COSTS.md. |

Rendered views are produced in the core without a GPU: hidden-line views from
the drawing pipeline rasterized by a small software rasterizer. This keeps the
core headless and the images deterministic.

Third-party providers load as signed plug-ins; the signature is verified
before `dlopen` (SECURITY.md section 10).

---

## 22. Sketch solver

`core/solver` is self-contained C++20 with Eigen as its only dependency. It is
compiled twice: natively into the core (authoritative) and with Emscripten
into `solver.wasm` for the client.

**Model.** Unknowns are entity parameters: point `(x, y)`; line = two points;
circle = centre + radius; arc = centre, radius, start angle, end angle (with
endpoint points tied by internal constraints); ellipse = centre, major-axis
vector, minor radius; B-spline = control points (weights and knots fixed
during a solve). Each constraint contributes one or more scalar residuals
`f_i(x) = 0` with analytic Jacobian rows. Analytic derivatives are required
for every constraint and verified against finite differences in unit tests.

**Pipeline per solve.**

1. **Substitution pass**: coincident points are merged by union-find,
   horizontal/vertical and fixed constraints eliminate variables directly.
   This shrinks the system and removes a major source of ill-conditioning.
2. **Decomposition**: the bipartite constraint-variable graph is split into
   connected components, solved independently (and cheaply when the user
   drags one corner of a large sketch).
3. **Scaling**: lengths are normalized by the sketch's characteristic size so
   residual tolerance is scale-independent; angular residuals are formulated
   to be well-conditioned (using `atan2`-free forms such as cross and dot
   products where possible).
4. **Solve**: Levenberg-Marquardt with adaptive damping on the sparse
   least-squares system, using sparse QR or Cholesky from Eigen; falls back to
   dogleg trust-region steps when LM stalls. Initial guess is the current
   geometry, which keeps the solution near what the user sees and avoids
   branch flips; chirality-preserving checks reject steps that flip an arc or
   mirror a tangent.
5. **DOF and diagnostics**: rank-revealing QR of the Jacobian at the solution
   gives rank `r`; DOF = unknowns minus `r`. Free directions are attributed to
   entities to drive fully-constrained colouring per entity.
6. **Redundancy and conflict detection**: constraints are added incrementally
   to a rank test. A constraint whose rows are linearly dependent on earlier
   ones is *redundant* if its residual is already satisfied and *conflicting*
   if not. For a conflict the solver reports a minimal conflicting set (by
   deletion filtering over the dependent group) so the UI can name the
   offending constraints.

**Dragging.** A drag adds a soft "pull toward cursor" objective for the
dragged point with low weight, solved from the previous frame's solution, so
constraints stay hard and motion is smooth. Typical sketches solve in well
under a millisecond per frame in WASM.

**Interface** (shared by native and WASM builds; the WASM build exports a flat
C ABI over the same structures):

```cpp
namespace astra::solver {
struct SolveOptions { int maxIterations = 100; double tolerance = 1e-10; bool diagnose = true; };
enum class SolveStatus { Converged, NotConverged, Inconsistent };
struct SolveReport {
  SolveStatus status; int iterations; double residualNorm;
  int dof; std::vector<EntityDof> perEntity;
  std::vector<ConstraintId> redundant; std::vector<std::vector<ConstraintId>> conflicts;
};
class Sketch2D;      // entities, constraints, parameters
SolveReport solve(Sketch2D&, const SolveOptions&);
SolveReport drag(Sketch2D&, EntityId point, Vec2 target, const SolveOptions&);
}
```

The assembly solver reuses the same numerical core with rigid-body unknowns
(position plus unit quaternion with a normalization constraint) and mate
residuals, and the same DOF, redundancy, and conflict analysis.

---

## 23. Assembly, drawings, and data exchange

**Assembly.** A `Component` references a part or subassembly in another file
by `DocumentId` plus a path hint, and stores a placement. Opening an assembly
asks the policy service for `DocumentOpen` on **each** referenced file as the
current user; a file the user may not open appears as a locked placeholder
(bounding box only if policy grants that, otherwise nothing) and is excluded
from mass properties with an explicit warning. Mates reference `TopoRef`s
inside components, so they survive part edits through topological naming.
Interference and clearance use the kernel's boolean-common and minimum
distance; the BOM is a query over the component tree.

**Drawings.** Views are DAG nodes depending on a body or assembly and a
projection. The core computes exact visible and hidden edges with HLRBRep and
sends 2D curves (lines, arcs, ellipses, B-splines) which the client draws as
SVG. Each projected edge keeps the `TopoId` of its source edge, which is what
makes dimensions associative: a dimension references `TopoRef`s and is
re-evaluated when the view recomputes. PDF, DXF, and SVG are produced in the
core from the same 2D curve model, so export does not depend on any browser.
Markings are stamped as a policy obligation.

**Data exchange.**

| Format | Import | Export | Implementation |
|---|---|---|---|
| STEP AP242/AP214 | yes | yes | OCCT XDE (`STEPCAFControl`) with colours and names |
| IGES | yes | yes | OCCT XDE (`IGESCAFControl`) |
| STL | yes (mesh to dumb solid where closed) | yes | OCCT `RWStl`, tolerance controls |
| 3MF | no (v1) | yes | lib3mf (BSD) |
| OBJ | yes | yes | OCCT `RWObj` |
| DXF | yes, into sketches | yes, from drawings | in-house reader/writer (no free permissive library exists; the common one is GPL) |
| PDF | no | yes | libharu (zlib licence) |

All imports run in the sandboxed `import-worker` with CPU, memory, and time
limits, because foreign-file parsers are the largest untrusted-input surface.
The worker returns a BREP blob plus metadata; the engine re-validates it with
`check()` before it becomes an `Import` feature. Every importer has a
libFuzzer harness.

---

## 24. UI architecture

- **Framework**: React with TypeScript strict mode; rationale in DECISIONS.md
  (D-004). State is held in a small store (Zustand, MIT) that mirrors the
  core's document state from `DocumentDiff`s. The store is a cache of the
  core's truth; the UI never invents model state.
- **Layers**: `api` (connection, protobuf, request/response correlation,
  reconnect) -> `model` (mirrored document, selection, sketch session) ->
  `shell` and feature panels (React) and `render` (imperative, outside React's
  render cycle, so viewport frame rate is independent of UI re-renders).
- **Renderer abstraction**:

```ts
// ui/src/render/Renderer.ts
export interface Renderer {
  attach(canvas: HTMLCanvasElement): void;
  upsertBody(mesh: DecodedBodyMesh): void;      // by body id + content hash
  removeBody(bodyId: bigint): void;
  setCamera(c: CameraState): void;
  setDisplayMode(m: 'shaded' | 'shadedEdges' | 'wireframe' | 'hiddenLine'): void;
  setSectionPlanes(planes: Plane[]): void;
  setHighlight(pre: TopoKey | null, selected: readonly TopoKey[]): void;
  pick(x: number, y: number, filter: PickFilter): PickHit[];
  pickBox(rect: Rect, mode: 'inside' | 'crossing', filter: PickFilter): TopoKey[];
  renderOnce(): void;
  dispose(): void;
}
```

  The only implementation in v1 is `ThreeWebGL2Renderer`. Nothing outside
  `ui/src/render` imports three.js, so a WebGPU renderer can be added without
  touching the rest of the UI.
- **Desktop vs browser**: one bundle. A tiny `platform` module provides
  `getConnectionInfo()`, file-dialog, and clipboard adapters with a Tauri
  implementation and a browser implementation. No feature code branches on
  platform.
- **No CDNs**: fonts, icons, the WASM solver, and all scripts are bundled.
  CSP forbids every external origin (SECURITY.md section 8).
- **Shortcuts**: a central keymap with a browser-reserved denylist (Ctrl+W,
  Ctrl+T, Ctrl+N, Ctrl+R, F5, and so on) checked by a unit test.

---

## 25. Extension points for the v1 non-goals

| Future module | How it attaches |
|---|---|
| FEA, CFD | New object types depending on bodies; solvers as sandboxed worker roles like `import-worker`; results streamed as mesh attributes. |
| CAM | New object types depending on bodies and `TopoRef`s; toolpaths streamed as polylines. |
| Sheet metal, weldments | New `Feature` subclasses registered with the type registry; no core change. |
| Class-A surfacing | New adapter operations and features; the adapter boundary already isolates the kernel. |
| Real-time co-editing | The single-writer document strand plus serializable commands and `base_revision` are the foundation; multi-writer would add command rebasing in the engine. |
| Multi-tenant SaaS | Broker already separates identity, policy, storage, and engines per document; tenancy is an additional `Resource` attribute in policy. |
| WebGPU | A second `Renderer` implementation. |
| SSO | A new `IdentityProvider`. |

---

## 26. Test architecture

| Layer | Tool | What it proves |
|---|---|---|
| Unit | GoogleTest, Vitest | Solver known-answer problems, Jacobians vs finite differences, expression parser, units, property codecs, policy rules, UI logic |
| Golden model | GoogleTest | Volume, area, face count, and bounding box of every feature and every `test_models/` part within tolerance |
| Persistence | GoogleTest | Save, reload, recompute equality; cache-deleted reopen; every historical schema fixture opens |
| Naming | GoogleTest | 50-case regression suite; uniqueness and determinism invariants |
| Replay | GoogleTest | Recorded session replays to a geometrically identical model |
| API | pytest | End-to-end over the real WebSocket protocol against a real core |
| UI end-to-end | Playwright | Chromium, Firefox, and WebKit against server mode; the Tauri app per OS (approach and limits in RISKS.md R-12) |
| Security negatives | GoogleTest, pytest, Playwright | Every control blocks what it should (matrix in SECURITY.md section 13) |
| Fuzzing | libFuzzer | Importers, native file parser, API message validators, expression parser |
| Static and dynamic analysis | clang-tidy, cppcheck, ESLint, ASan, UBSan, TSan | No high-severity findings at release |
| Supply chain | license allowlist checks (npm, Cargo, vcpkg), `npm audit`, SBOM diff | No disallowed licence, no unpinned dependency |

CI is defined as scripts under `tools/ci/` that any orchestrator can call;
the workflow files are thin wrappers. See COSTS.md for why.
