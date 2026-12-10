// M1-02 to M1-04: document, dependency graph, cycle detection, recompute,
// transactions, undo and redo, provisional transactions.
#include <gtest/gtest.h>

#include <random>

#include "base/tolerance.h"
#include "doc/document.h"
#include "doc_test_types.h"
#include "geom/ops.h"

namespace {

using namespace astra;
using namespace astra::doc;
using namespace astra::doc::testing;

struct Fixture {
  std::shared_ptr<Probe> probe = std::make_shared<Probe>();
  Document doc{testRegistry(probe)};

  // Commits one node and returns its id.
  ObjectId node(std::int64_t value, std::vector<ObjectId> inputs = {}, const PropertyMap& extra = {}) {
    auto tx = doc.begin();
    PropertyMap props = extra;
    props.insert_or_assign("value", intValue(value));
    props.insert_or_assign("inputs", refs(std::move(inputs)));
    const auto id = tx.create("Test.Node", {}, props);
    EXPECT_TRUE(id.ok()) << (id.ok() ? "" : id.error().detail);
    EXPECT_TRUE(doc.commit(std::move(tx), "create").ok());
    return id.ok() ? id.value() : 0;
  }
  Result<CommitInfo> set(ObjectId id, std::string_view property, Value value) {
    auto tx = doc.begin();
    if (auto ok = tx.set(id, property, std::move(value)); !ok) return ok.error();
    return doc.commit(std::move(tx), "set");
  }
  Status status(ObjectId id) const { return doc.snapshot()->state(id)->status; }
  std::uint64_t hash(ObjectId id) const { return doc.snapshot()->state(id)->output->hash; }
};

// --- Objects and the registry ---------------------------------------------
TEST(DocRegistry, BuiltinTypesAreRegistered) {
  const auto r = TypeRegistry::builtin();
  EXPECT_EQ(r->names(), (std::vector<std::string>{"Core.Group", "Core.Parameter", "Part.Box", "Part.Cylinder"}));
  ASSERT_NE(r->find("Part.Box"), nullptr);
  EXPECT_NE(r->find("Part.Box")->property("length"), nullptr);
  EXPECT_EQ(r->find("Part.Nope"), nullptr);
}

TEST(DocRegistry, RejectsBadDescriptors) {
  TypeRegistry r;
  const ExecuteFn noop = [](const ExecuteContext&) -> Result<Output> { return Output{}; };
  EXPECT_FALSE(r.add({"", {}, noop}).ok());
  EXPECT_FALSE(r.add({"T.NoExecute", {}, nullptr}).ok());
  EXPECT_FALSE(r.add({"T.Dup", {{"a", PropertyType::Bool, Value{true}, std::nullopt, {}},
                                {"a", PropertyType::Bool, Value{true}, std::nullopt, {}}}, noop}).ok());
  EXPECT_FALSE(r.add({"T.BadDefault", {{"a", PropertyType::Bool, Value{1.0}, std::nullopt, {}}}, noop}).ok());
  EXPECT_FALSE(r.add({"T.BadEnum", {{"a", PropertyType::Enum, Value{EnumValue{"x"}}, std::nullopt, {"y"}}}, noop}).ok());
  EXPECT_TRUE(r.add({"T.Ok", {}, noop}).ok());
  EXPECT_FALSE(r.add({"T.Ok", {}, noop}).ok());
}

TEST(DocTransaction, CreateFillsDefaultsAndNames) {
  Fixture f;
  auto tx = f.doc.begin();
  const auto box = tx.create("Part.Box");
  const auto named = tx.create("Part.Cylinder", "Bolzen Ø8 — 梁");
  ASSERT_TRUE(box.ok());
  ASSERT_TRUE(named.ok());
  EXPECT_EQ(box.value(), 1U);
  EXPECT_EQ(named.value(), 2U);
  const auto info = f.doc.commit(std::move(tx), "create");
  ASSERT_TRUE(info.ok());
  EXPECT_EQ(info.value().revision, 1U);
  EXPECT_EQ(info.value().created, (std::vector<ObjectId>{1, 2}));
  const auto snap = f.doc.snapshot();
  EXPECT_EQ(snap->find(1)->name, "Box1");
  EXPECT_EQ(snap->find(2)->name, "Bolzen Ø8 — 梁");
  EXPECT_EQ(std::get<Quantity>(snap->find(1)->props.at("length")).value, 10.0);
  EXPECT_EQ(snap->model.order, (std::vector<ObjectId>{1, 2}));
  EXPECT_EQ(snap->state(1)->status, Status::Dirty);
}

TEST(DocTransaction, RejectsInvalidEdits) {
  Fixture f;
  auto tx = f.doc.begin();
  EXPECT_EQ(tx.create("Part.Nope").error().code, ErrorCode::InvalidInput);
  EXPECT_FALSE(tx.create("Part.Box", "bad\nname").ok());
  EXPECT_FALSE(tx.create("Part.Box", {}, {{"nope", Value{true}}}).ok());
  EXPECT_FALSE(tx.create("Part.Box", {}, {{"length", Value{1.0}}}).ok());  // Float, not Quantity
  EXPECT_FALSE(tx.create("Part.Box", {}, {{"length", Value{Quantity{1, Dimension::Angle, "rad", ""}}}}).ok());
  EXPECT_FALSE(tx.create("Part.Box", {}, {{"length", mm(std::numeric_limits<double>::quiet_NaN())}}).ok());
  EXPECT_FALSE(tx.create("Test.Node", {}, {{"mode", Value{EnumValue{"other"}}}}).ok());
  const auto id = tx.create("Part.Box");
  ASSERT_TRUE(id.ok());
  EXPECT_EQ(id.value(), 1U) << "failed creates must not consume ids";
  EXPECT_EQ(tx.set(99, "length", mm(1)).error().code, ErrorCode::NotFound);
  EXPECT_FALSE(tx.set(1, "nope", mm(1)).ok());
  EXPECT_FALSE(tx.set(1, "length", Value{true}).ok());
  EXPECT_FALSE(tx.rename(1, "").ok());
  EXPECT_EQ(tx.remove(99).error().code, ErrorCode::NotFound);
  EXPECT_EQ(tx.setSuppressed(99, true).error().code, ErrorCode::NotFound);
  // The failed edits left the transaction usable and unchanged.
  EXPECT_EQ(std::get<Quantity>(tx.find(1)->props.at("length")).value, 10.0);
  EXPECT_TRUE(f.doc.commit(std::move(tx), "create").ok());
}

TEST(DocTransaction, NothingIsVisibleBeforeCommit) {
  Fixture f;
  const auto before = f.doc.snapshot();
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.create("Part.Box").ok());
  EXPECT_EQ(f.doc.snapshot(), before);
  EXPECT_EQ(f.doc.snapshot()->model.objects.size(), 0U);
}

TEST(DocTransaction, EmptyCommitChangesNothing) {
  Fixture f;
  const ObjectId a = f.node(1);
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.set(a, "value", intValue(1)).ok());  // identical value
  const auto info = f.doc.commit(std::move(tx), "noop");
  ASSERT_TRUE(info.ok());
  EXPECT_EQ(info.value().revision, 1U);
  EXPECT_EQ(f.doc.undoDepth(), 1U);
}

TEST(DocTransaction, StaleTransactionConflicts) {
  Fixture f;
  const ObjectId a = f.node(1);
  auto first = f.doc.begin();
  auto second = f.doc.begin();
  ASSERT_TRUE(first.set(a, "value", intValue(2)).ok());
  ASSERT_TRUE(second.set(a, "value", intValue(3)).ok());
  ASSERT_TRUE(f.doc.commit(std::move(first), "first").ok());
  const auto before = f.doc.snapshot();
  const auto r = f.doc.commit(std::move(second), "second");
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::Conflict);
  EXPECT_EQ(f.doc.snapshot(), before);
}

// --- Dependency graph ------------------------------------------------------
TEST(DocGraph, DependenciesAreDerivedFromProperties) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(2);
  auto tx = f.doc.begin();
  const auto c = tx.create("Test.Node", {}, {{"inputs", refs({b, a, b})}, {"single", Value{ObjectRef{a}}}});
  ASSERT_TRUE(c.ok());
  ASSERT_TRUE(f.doc.commit(std::move(tx), "c").ok());
  const auto snap = f.doc.snapshot();
  EXPECT_EQ(references(*snap->find(c.value())), (std::vector<ObjectId>{a, b}));
  EXPECT_EQ(snap->dependents.at(a), (std::vector<ObjectId>{c.value()}));
  EXPECT_EQ(snap->dependents.at(b), (std::vector<ObjectId>{c.value()}));
  // Removing the reference removes the edge.
  ASSERT_TRUE(f.set(c.value(), "inputs", refs({b})).ok());
  ASSERT_TRUE(f.set(c.value(), "single", Value{ObjectRef{}}).ok());
  EXPECT_FALSE(f.doc.snapshot()->dependents.contains(a));
}

TEST(DocGraph, DanglingReferenceIsRejected) {
  Fixture f;
  const auto before = f.doc.snapshot();
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.create("Test.Node", "Lonely", {{"inputs", refs({42})}}).ok());
  const auto r = f.doc.commit(std::move(tx), "dangling");
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::InvalidInput);
  EXPECT_NE(r.error().userMessage.find("Lonely"), std::string::npos);
  EXPECT_EQ(f.doc.snapshot(), before);
}

TEST(DocGraph, DeletingAReferencedObjectIsRejectedAndNamesBoth) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(2, {a});
  const auto before = f.doc.snapshot();
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.remove(a).ok());
  const auto r = f.doc.commit(std::move(tx), "delete");
  ASSERT_FALSE(r.ok());
  EXPECT_NE(r.error().userMessage.find("Node1"), std::string::npos) << r.error().userMessage;
  EXPECT_NE(r.error().userMessage.find("Node2"), std::string::npos) << r.error().userMessage;
  EXPECT_EQ(f.doc.snapshot(), before);
  // Deleting both together is fine.
  auto both = f.doc.begin();
  ASSERT_TRUE(both.remove(a).ok());
  ASSERT_TRUE(both.remove(b).ok());
  const auto ok = f.doc.commit(std::move(both), "delete both");
  ASSERT_TRUE(ok.ok());
  EXPECT_EQ(ok.value().removed, (std::vector<ObjectId>{a, b}));
  EXPECT_TRUE(f.doc.snapshot()->model.objects.empty());
  EXPECT_TRUE(f.doc.snapshot()->states.empty());
}

TEST(DocGraph, CycleIsRejectedNamedAndNothingIsCommitted) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(2, {a});
  const ObjectId c = f.node(3, {b});
  const auto before = f.doc.snapshot();
  const std::size_t undoBefore = f.doc.undoDepth();
  const auto r = f.set(a, "inputs", refs({c}));
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::InvalidInput);
  // The cycle is spelled out with the object names, in dependency order.
  EXPECT_NE(r.error().userMessage.find("\"Node1\" → \"Node3\" → \"Node2\" → \"Node1\""), std::string::npos)
      << r.error().userMessage;
  EXPECT_EQ(f.doc.snapshot(), before) << "the snapshot object itself must be unchanged";
  EXPECT_EQ(f.doc.snapshot()->revision, before->revision);
  EXPECT_EQ(f.doc.undoDepth(), undoBefore);
}

TEST(DocGraph, SelfReferenceIsACycle) {
  Fixture f;
  const ObjectId a = f.node(1);
  const auto r = f.set(a, "single", Value{ObjectRef{a}});
  ASSERT_FALSE(r.ok());
  EXPECT_NE(r.error().userMessage.find("\"Node1\" → \"Node1\""), std::string::npos) << r.error().userMessage;
}

TEST(DocGraph, CycleCreatedInsideOneTransactionIsRejected) {
  Fixture f;
  auto tx = f.doc.begin();
  const auto a = tx.create("Test.Node");
  const auto b = tx.create("Test.Node", {}, {{"inputs", refs({a.value()})}});
  ASSERT_TRUE(tx.set(a.value(), "inputs", refs({b.value()})).ok());
  EXPECT_FALSE(f.doc.commit(std::move(tx), "cycle").ok());
  EXPECT_EQ(f.doc.snapshot()->revision, 0U);
}

TEST(DocGraph, DiamondIsNotACycle) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(2, {a});
  const ObjectId c = f.node(3, {a});
  const ObjectId d = f.node(4, {b, c});
  f.doc.recompute();
  EXPECT_EQ(f.status(d), Status::UpToDate);
  EXPECT_EQ(f.hash(d), 4U + (2U + 1U) + (3U + 1U));
}

TEST(DocGraph, LongChainDoesNotOverflowTheStack) {
  Fixture f;
  auto tx = f.doc.begin();
  ObjectId previous = 0;
  for (int i = 0; i < 20000; ++i) {
    const auto id = tx.create("Test.Node", {}, {{"inputs", refs(previous == 0 ? std::vector<ObjectId>{}
                                                                             : std::vector<ObjectId>{previous})}});
    ASSERT_TRUE(id.ok());
    previous = id.value();
  }
  ASSERT_TRUE(f.doc.commit(std::move(tx), "chain").ok());
  EXPECT_FALSE(f.set(1, "inputs", refs({previous})).ok());  // closes a 20000-object cycle
  const auto report = f.doc.recompute();
  EXPECT_EQ(report.executed.size(), 20000U);
}

// --- Recompute -------------------------------------------------------------
TEST(DocRecompute, ExecutesOnlyDirtyObjectsInDependencyOrder) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(10, {a});
  const ObjectId c = f.node(100, {b});
  const ObjectId x = f.node(5);
  const ObjectId y = f.node(50, {x});
  auto report = f.doc.recompute();
  EXPECT_EQ(report.executed.size(), 5U);
  EXPECT_EQ(f.hash(c), 111U);
  EXPECT_EQ(f.hash(y), 55U);
  EXPECT_EQ(f.probe->total(), 5);

  ASSERT_TRUE(f.set(a, "value", intValue(2)).ok());
  EXPECT_EQ(f.status(a), Status::Dirty);
  EXPECT_EQ(f.status(b), Status::Dirty);
  EXPECT_EQ(f.status(c), Status::Dirty);
  EXPECT_EQ(f.status(x), Status::UpToDate);
  EXPECT_EQ(f.status(y), Status::UpToDate);
  report = f.doc.recompute();
  EXPECT_EQ(report.executed, (std::vector<ObjectId>{a, b, c}));
  EXPECT_EQ(f.hash(c), 112U);
  EXPECT_EQ(f.probe->count(x), 1);
  EXPECT_EQ(f.probe->count(y), 1);
  EXPECT_TRUE(f.doc.recompute().executed.empty()) << "nothing is dirty";
  EXPECT_EQ(f.probe->total(), 8);
}

TEST(DocRecompute, EarlyCutOffStopsPropagationWhenAnOutputIsUnchanged) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(7, {a}, {{"mode", Value{EnumValue{"constant"}}}});
  const ObjectId c = f.node(100, {b});
  const ObjectId d = f.node(1000, {c});
  f.doc.recompute();
  ASSERT_TRUE(f.set(a, "value", intValue(2)).ok());
  const auto report = f.doc.recompute();
  EXPECT_EQ(report.executed, (std::vector<ObjectId>{a, b})) << "b must run: its input changed";
  EXPECT_EQ(report.cutOff, (std::vector<ObjectId>{c, d})) << "b's output did not change";
  EXPECT_EQ(f.probe->count(c), 1);
  EXPECT_EQ(f.probe->count(d), 1);
  EXPECT_EQ(f.status(d), Status::UpToDate);
  EXPECT_EQ(f.hash(d), 1107U);
}

TEST(DocRecompute, FailureSuppressesDependentsAndRecovers) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(10, {a});
  const ObjectId c = f.node(100, {b});
  const ObjectId other = f.node(5);
  f.doc.recompute();
  ASSERT_TRUE(f.set(b, "fail", Value{true}).ok());
  auto report = f.doc.recompute();
  EXPECT_EQ(report.failed, (std::vector<ObjectId>{b}));
  EXPECT_EQ(report.suppressed, (std::vector<ObjectId>{c}));
  const auto snap = f.doc.snapshot();
  EXPECT_EQ(snap->state(a)->status, Status::UpToDate);
  EXPECT_EQ(snap->state(b)->status, Status::Failed);
  EXPECT_EQ(snap->state(b)->error, "The node was told to fail.");
  EXPECT_EQ(snap->state(b)->output, nullptr);
  EXPECT_EQ(snap->state(c)->status, Status::SuppressedByUpstream);
  EXPECT_EQ(snap->state(c)->output, nullptr);
  EXPECT_EQ(snap->state(other)->status, Status::UpToDate);

  ASSERT_TRUE(f.set(b, "fail", Value{false}).ok());
  report = f.doc.recompute();
  EXPECT_EQ(report.executed, (std::vector<ObjectId>{b, c}));
  EXPECT_EQ(f.status(c), Status::UpToDate);
  EXPECT_EQ(f.hash(c), 111U);
}

TEST(DocRecompute, AThrowingObjectBecomesFailedNotACrash) {
  Fixture f;
  const ObjectId a = f.node(1, {}, {{"throws", Value{true}}});
  const ObjectId b = f.node(2, {a});
  const auto report = f.doc.recompute();
  EXPECT_EQ(report.failed, (std::vector<ObjectId>{a}));
  EXPECT_EQ(f.status(a), Status::Failed);
  EXPECT_EQ(f.status(b), Status::SuppressedByUpstream);
}

TEST(DocRecompute, UserSuppressionSuppressesDependents) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(10, {a});
  f.doc.recompute();
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.setSuppressed(a, true).ok());
  ASSERT_TRUE(f.doc.commit(std::move(tx), "suppress").ok());
  f.doc.recompute();
  EXPECT_EQ(f.status(a), Status::SuppressedByUser);
  EXPECT_EQ(f.status(b), Status::SuppressedByUpstream);
  EXPECT_EQ(f.probe->count(a), 1);
  ASSERT_TRUE(f.doc.undo().ok());
  f.doc.recompute();
  EXPECT_EQ(f.status(a), Status::UpToDate);
  EXPECT_EQ(f.status(b), Status::UpToDate);
  EXPECT_EQ(f.hash(b), 11U);
}

TEST(DocRecompute, IndependentObjectsRunInParallel) {
  Fixture f;
  std::vector<ObjectId> leaves;
  for (int i = 0; i < 8; ++i) leaves.push_back(f.node(i, {}, {{"sleepMs", intValue(60)}}));
  const ObjectId top = f.node(0, leaves);
  RecomputeOptions options;
  options.threads = 8;
  const auto report = f.doc.recompute(options);
  EXPECT_EQ(report.executed.size(), 9U);
  EXPECT_GE(f.probe->maxActive.load(), 2) << "the eight leaves never overlapped";
  EXPECT_EQ(f.hash(top), 0U + 1 + 2 + 3 + 4 + 5 + 6 + 7);

  // With one thread nothing overlaps.
  Fixture g;
  for (int i = 0; i < 4; ++i) g.node(i, {}, {{"sleepMs", intValue(5)}});
  options.threads = 1;
  g.doc.recompute(options);
  EXPECT_EQ(g.probe->maxActive.load(), 1);
}

TEST(DocRecompute, CancellationLeavesTheRestDirtyAndALaterRunFinishes) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(10, {a});
  const ObjectId c = f.node(100, {b});
  std::atomic<bool> cancel{false};
  f.probe->cancelOnRun = &cancel;  // the first object that runs requests cancellation
  RecomputeOptions options;
  options.cancel = &cancel;
  options.threads = 1;
  auto report = f.doc.recompute(options);
  EXPECT_TRUE(report.cancelled);
  EXPECT_EQ(report.executed, (std::vector<ObjectId>{a})) << "work already finished is kept";
  EXPECT_EQ(f.status(a), Status::UpToDate);
  EXPECT_EQ(f.status(b), Status::Dirty);
  EXPECT_EQ(f.status(c), Status::Dirty);
  EXPECT_EQ(f.probe->total(), 1);

  f.probe->cancelOnRun = nullptr;
  cancel = false;
  report = f.doc.recompute(options);
  EXPECT_FALSE(report.cancelled);
  EXPECT_EQ(report.executed, (std::vector<ObjectId>{b, c}));
  EXPECT_EQ(f.hash(c), 111U);
}

TEST(DocRecompute, CancelledBeforeStartExecutesNothing) {
  Fixture f;
  f.node(1);
  std::atomic<bool> cancel{true};
  RecomputeOptions options;
  options.cancel = &cancel;
  const auto report = f.doc.recompute(options);
  EXPECT_TRUE(report.cancelled);
  EXPECT_EQ(f.probe->total(), 0);
  EXPECT_EQ(f.status(1), Status::Dirty);
}

TEST(DocRecompute, ReadersSeeConsistentSnapshotsWhileTheWriterWorks) {
  Fixture f;
  const ObjectId a = f.node(0);
  const ObjectId b = f.node(0, {a});
  f.doc.recompute();
  std::atomic<bool> stop{false};
  std::atomic<int> reads{0};
  std::thread reader([&] {
    while (!stop.load()) {
      const auto snap = f.doc.snapshot();
      const ObjectState* sa = snap->state(a);
      const ObjectState* sb = snap->state(b);
      // In any snapshot where both are up to date, b reflects a.
      if (sa->status == Status::UpToDate && sb->status == Status::UpToDate) {
        ASSERT_EQ(sb->output->hash, sa->output->hash);
      }
      ++reads;
    }
  });
  while (reads.load() == 0) std::this_thread::yield();  // the reader is running before the writer starts
  for (int i = 1; i <= 200; ++i) {
    ASSERT_TRUE(f.set(a, "value", intValue(i)).ok());
    f.doc.recompute();
  }
  stop = true;
  reader.join();
  EXPECT_GT(reads.load(), 0);
  EXPECT_EQ(f.hash(b), 200U);
}

TEST(DocRecompute, BuiltinPrimitivesProduceValidKernelGeometry) {
  Document doc{TypeRegistry::builtin()};
  auto tx = doc.begin();
  const auto box = tx.create("Part.Box", {}, {{"length", mm(10)}, {"width", mm(20)}, {"height", mm(30)}});
  const auto cyl = tx.create("Part.Cylinder", {}, {{"radius", mm(5)}, {"height", mm(40)}});
  const auto bad = tx.create("Part.Box", "Flat", {{"height", mm(0)}});
  const auto group = tx.create("Core.Group", {}, {{"members", refs({box.value(), cyl.value()})}});
  const auto param = tx.create("Core.Parameter", "wall", {{"value", mm(2.5)}});
  ASSERT_TRUE(doc.commit(std::move(tx), "primitives").ok());
  const auto report = doc.recompute();
  EXPECT_EQ(report.failed, (std::vector<ObjectId>{bad.value()}));
  auto snap = doc.snapshot();
  EXPECT_EQ(snap->state(bad.value())->status, Status::Failed);
  EXPECT_FALSE(snap->state(bad.value())->error.empty());
  EXPECT_EQ(snap->state(param.value())->status, Status::UpToDate);
  EXPECT_EQ(snap->state(group.value())->status, Status::UpToDate);

  const geom::Shape& boxShape = snap->state(box.value())->output->shape;
  const geom::Shape& cylShape = snap->state(cyl.value())->output->shape;
  ASSERT_TRUE(geom::check(boxShape).value().valid);
  ASSERT_TRUE(geom::check(cylShape).value().valid);
  EXPECT_NEAR(geom::massProperties(boxShape).value().volume, 6000.0, 6000.0 * tol::kGoldenRelative);
  const double cylVolume = 3.14159265358979323846 * 25.0 * 40.0;
  EXPECT_NEAR(geom::massProperties(cylShape).value().volume, cylVolume, cylVolume * tol::kGoldenRelative);
  EXPECT_EQ(cylShape.count(geom::ShapeKind::Face), 3U);

  // Moving the box changes its output (and so the group), not its volume.
  const std::uint64_t boxHash = snap->state(box.value())->output->hash;
  const std::uint64_t groupHash = snap->state(group.value())->output->hash;
  auto move = doc.begin();
  ASSERT_TRUE(move.set(box.value(), "placement",
                       Value{Placement{{100, 0, 0}, {0, 0, 0.7071067811865476, 0.7071067811865476}}}).ok());
  ASSERT_TRUE(doc.commit(std::move(move), "move").ok());
  doc.recompute();
  snap = doc.snapshot();
  EXPECT_NE(snap->state(box.value())->output->hash, boxHash);
  EXPECT_NE(snap->state(group.value())->output->hash, groupHash);
  const auto moved = geom::massProperties(snap->state(box.value())->output->shape).value();
  EXPECT_NEAR(moved.volume, 6000.0, 6000.0 * tol::kGoldenRelative);
  // Rotated 90 degrees about Z, then moved: centroid (5,10,15) -> (-10,5,15) -> (90,5,15).
  EXPECT_NEAR(moved.centroid.x, 90.0, tol::kModelLinear);
  EXPECT_NEAR(moved.centroid.y, 5.0, tol::kModelLinear);
  EXPECT_NEAR(moved.centroid.z, 15.0, tol::kModelLinear);
}

// --- Undo and redo ---------------------------------------------------------
TEST(DocUndo, UndoAndRedoRestoreTheModelExactly) {
  Fixture f;
  const ObjectId a = f.node(1);
  const Model afterCreate = f.doc.snapshot()->model;
  ASSERT_TRUE(f.set(a, "value", intValue(2)).ok());
  const Model afterSet = f.doc.snapshot()->model;
  EXPECT_FALSE(sameModel(afterCreate, afterSet));

  ASSERT_TRUE(f.doc.undo().ok());
  EXPECT_TRUE(sameModel(f.doc.snapshot()->model, afterCreate));
  EXPECT_EQ(f.status(a), Status::Dirty);
  ASSERT_TRUE(f.doc.undo().ok());
  EXPECT_TRUE(f.doc.snapshot()->model.objects.empty());
  EXPECT_FALSE(f.doc.canUndo());
  EXPECT_EQ(f.doc.undo().error().code, ErrorCode::InvalidInput);

  ASSERT_TRUE(f.doc.redo().ok());
  ASSERT_TRUE(f.doc.redo().ok());
  EXPECT_TRUE(sameModel(f.doc.snapshot()->model, afterSet));
  EXPECT_FALSE(f.doc.canRedo());
  EXPECT_FALSE(f.doc.redo().ok());
  EXPECT_EQ(f.doc.snapshot()->revision, 6U) << "every model change, undo and redo included, is a new revision";
}

TEST(DocUndo, ANewCommitClearsRedoAndIdsAreNeverReused) {
  Fixture f;
  const ObjectId a = f.node(1);
  ASSERT_TRUE(f.doc.undo().ok());
  EXPECT_TRUE(f.doc.canRedo());
  const ObjectId b = f.node(2);
  EXPECT_FALSE(f.doc.canRedo());
  EXPECT_EQ(a, 1U);
  EXPECT_EQ(b, 2U) << "the id of an undone object must not be handed out again";
}

TEST(DocUndo, DeleteIsUndoneWithOrderAndReferences) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(2, {a});
  const ObjectId c = f.node(3);
  const Model before = f.doc.snapshot()->model;
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.remove(b).ok());
  ASSERT_TRUE(tx.remove(a).ok());
  ASSERT_TRUE(f.doc.commit(std::move(tx), "delete").ok());
  EXPECT_EQ(f.doc.snapshot()->model.order, (std::vector<ObjectId>{c}));
  ASSERT_TRUE(f.doc.undo().ok());
  EXPECT_TRUE(sameModel(f.doc.snapshot()->model, before));
  EXPECT_EQ(f.doc.snapshot()->model.order, (std::vector<ObjectId>{a, b, c}));
  EXPECT_EQ(f.doc.snapshot()->dependents.at(a), (std::vector<ObjectId>{b}));
  f.doc.recompute();
  EXPECT_EQ(f.hash(b), 3U);
}

// Property-based: any sequence of valid transactions can be undone step by
// step back to the empty document and redone to the end, passing through
// exactly the same models. 300 undo levels show there is no fixed limit.
TEST(DocUndo, RandomSequencesUndoAndRedoExactly) {
  for (const unsigned seed : {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U}) {
    std::mt19937 rng(seed);
    Fixture f;
    std::vector<std::uint64_t> hashes{modelHash(f.doc.snapshot()->model)};
    const auto pick = [&](const std::vector<ObjectId>& from) { return from[rng() % from.size()]; };
    int committed = 0;
    for (int step = 0; step < 600 && committed < 300; ++step) {
      const auto snap = f.doc.snapshot();
      const std::vector<ObjectId>& ids = snap->model.order;
      auto tx = f.doc.begin();
      const int edits = 1 + static_cast<int>(rng() % 3);
      for (int e = 0; e < edits; ++e) {
        const auto kind = static_cast<unsigned>(rng() % 10);
        if (ids.empty() || kind < 3) {
          std::vector<ObjectId> inputs;
          for (int k = 0; k < 2 && !ids.empty(); ++k) {
            const ObjectId in = pick(ids);
            if (tx.find(in) != nullptr) inputs.push_back(in);
          }
          (void)tx.create("Test.Node", {}, {{"value", intValue(static_cast<std::int64_t>(rng() % 100))},
                                            {"inputs", refs(inputs)}});
        } else if (kind < 6) {
          (void)tx.set(pick(ids), "value", intValue(static_cast<std::int64_t>(rng() % 100)));
        } else if (kind < 7) {
          (void)tx.rename(pick(ids), "renamed" + std::to_string(rng() % 1000));
        } else if (kind < 8) {
          (void)tx.setSuppressed(pick(ids), rng() % 2 == 0);
        } else if (kind < 9) {
          (void)tx.remove(pick(ids));  // rejected at commit when still referenced
        } else {
          (void)tx.set(pick(ids), "inputs", refs({pick(ids)}));  // may be a cycle: rejected at commit
        }
      }
      const std::uint64_t before = modelHash(f.doc.snapshot()->model);
      const std::size_t depth = f.doc.undoDepth();
      const auto r = f.doc.commit(std::move(tx), "step");
      if (!r.ok() || f.doc.undoDepth() == depth) {
        ASSERT_EQ(modelHash(f.doc.snapshot()->model), before) << "a rejected commit changed the model";
        continue;
      }
      ++committed;
      hashes.push_back(modelHash(f.doc.snapshot()->model));
      if (rng() % 4 == 0) f.doc.recompute();
    }
    ASSERT_GT(committed, 100) << "seed " << seed;
    ASSERT_EQ(f.doc.undoDepth(), static_cast<std::size_t>(committed));
    const Model finalModel = f.doc.snapshot()->model;
    for (int i = committed - 1; i >= 0; --i) {
      ASSERT_TRUE(f.doc.undo().ok());
      ASSERT_EQ(modelHash(f.doc.snapshot()->model), hashes[static_cast<std::size_t>(i)]) << "seed " << seed << " undo " << i;
    }
    EXPECT_TRUE(f.doc.snapshot()->model.objects.empty());
    for (int i = 1; i <= committed; ++i) {
      ASSERT_TRUE(f.doc.redo().ok());
      ASSERT_EQ(modelHash(f.doc.snapshot()->model), hashes[static_cast<std::size_t>(i)]) << "seed " << seed << " redo " << i;
    }
    EXPECT_TRUE(sameModel(f.doc.snapshot()->model, finalModel));
    // After all that the graph is still consistent and computable.
    const auto report = f.doc.recompute();
    EXPECT_FALSE(report.cancelled);
    for (const auto& [id, state] : f.doc.snapshot()->states) EXPECT_NE(state.status, Status::Dirty);
  }
}

// --- Provisional transactions ----------------------------------------------
TEST(DocPreview, ReplaceThenAcceptIsOneUndoStep) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(10, {a});
  f.doc.recompute();
  const Model base = f.doc.snapshot()->model;
  const std::size_t depth = f.doc.undoDepth();

  for (const std::int64_t v : {5, 6, 7}) {  // a drag: each preview replaces the last
    auto tx = f.doc.begin();
    EXPECT_EQ(std::get<std::int64_t>(tx.find(a)->props.at("value")), 1) << "previews start from the base state";
    ASSERT_TRUE(tx.set(a, "value", intValue(v)).ok());
    ASSERT_TRUE(f.doc.preview(std::move(tx)).ok());
    f.doc.recompute();
    EXPECT_EQ(f.hash(b), static_cast<std::uint64_t>(10 + v));
    EXPECT_EQ(f.doc.undoDepth(), depth) << "a preview is not an undo step";
  }
  ASSERT_TRUE(f.doc.acceptPreview("drag").ok());
  EXPECT_FALSE(f.doc.previewActive());
  EXPECT_EQ(f.doc.undoDepth(), depth + 1);
  ASSERT_TRUE(f.doc.undo().ok());
  EXPECT_TRUE(sameModel(f.doc.snapshot()->model, base));
  ASSERT_TRUE(f.doc.redo().ok());
  f.doc.recompute();
  EXPECT_EQ(f.hash(b), 17U);
}

TEST(DocPreview, DiscardRestoresTheBaseState) {
  Fixture f;
  const ObjectId a = f.node(1);
  const ObjectId b = f.node(10, {a});
  f.doc.recompute();
  const Model base = f.doc.snapshot()->model;
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.set(a, "value", intValue(9)).ok());
  const auto extra = tx.create("Test.Node");
  ASSERT_TRUE(f.doc.preview(std::move(tx)).ok());
  EXPECT_NE(f.doc.snapshot()->find(extra.value()), nullptr);
  // A second preview that touches a different object: the first one's edits vanish.
  auto second = f.doc.begin();
  ASSERT_TRUE(second.set(b, "value", intValue(20)).ok());
  ASSERT_TRUE(f.doc.preview(std::move(second)).ok());
  EXPECT_EQ(f.doc.snapshot()->find(extra.value()), nullptr);
  EXPECT_EQ(std::get<std::int64_t>(f.doc.snapshot()->find(a)->props.at("value")), 1);
  f.doc.recompute();
  EXPECT_EQ(f.hash(b), 21U);

  ASSERT_TRUE(f.doc.discardPreview().ok());
  EXPECT_TRUE(sameModel(f.doc.snapshot()->model, base));
  EXPECT_EQ(f.doc.undoDepth(), 2U);
  f.doc.recompute();
  EXPECT_EQ(f.hash(b), 11U);
  // The id shown during the preview is not handed out again.
  EXPECT_GT(f.node(0), extra.value());
}

TEST(DocPreview, OtherChangesAreRefusedWhileAPreviewIsActive) {
  Fixture f;
  const ObjectId a = f.node(1);
  EXPECT_FALSE(f.doc.acceptPreview("none").ok());
  EXPECT_FALSE(f.doc.discardPreview().ok());
  auto tx = f.doc.begin();
  ASSERT_TRUE(tx.set(a, "value", intValue(2)).ok());
  ASSERT_TRUE(f.doc.preview(std::move(tx)).ok());
  auto other = f.doc.begin();
  ASSERT_TRUE(other.set(a, "value", intValue(3)).ok());
  EXPECT_FALSE(f.doc.commit(std::move(other), "commit").ok());
  EXPECT_FALSE(f.doc.undo().ok());
  EXPECT_FALSE(f.doc.redo().ok());
  EXPECT_EQ(std::get<std::int64_t>(f.doc.snapshot()->find(a)->props.at("value")), 2);
  // An invalid preview leaves the current preview in place.
  auto bad = f.doc.begin();
  ASSERT_TRUE(bad.set(a, "single", Value{ObjectRef{a}}).ok());
  EXPECT_FALSE(f.doc.preview(std::move(bad)).ok());
  EXPECT_TRUE(f.doc.previewActive());
  EXPECT_EQ(std::get<std::int64_t>(f.doc.snapshot()->find(a)->props.at("value")), 2);
  ASSERT_TRUE(f.doc.discardPreview().ok());
}

}  // namespace
