// M1-05 to M1-08: command pipeline, events, session recording, replay, and
// observers.
#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "base/tolerance.h"
#include "doc/command.h"
#include "doc_test_types.h"
#include "geom/ops.h"

namespace {

using namespace astra;
using namespace astra::doc;
using namespace astra::doc::testing;

const Actor kAlice{"alice"};

struct Session {
  std::shared_ptr<Probe> probe = std::make_shared<Probe>();
  Document doc{testRegistry(probe)};
  std::string log;
  std::vector<std::string> denied;  // command names the policy hook refuses
  CommandPipeline pipeline{doc, options()};

  PipelineOptions options() {
    PipelineOptions o;
    o.record = [this](std::string_view line) { log.append(line).push_back('\n'); };
    o.authorize = [this](const Actor& actor, std::string_view command) -> Result<void> {
      if (actor.id == "mallory" || std::find(denied.begin(), denied.end(), command) != denied.end()) {
        return Error{ErrorCode::Denied, "no", "test policy"};
      }
      return {};
    };
    o.recompute.threads = 2;
    return o;
  }
  CommandResult run(std::string_view json, const Actor& actor = kAlice) { return pipeline.execute(json, actor); }
  std::size_t lines() const { return static_cast<std::size_t>(std::count(log.begin(), log.end(), '\n')); }
};

std::string createNode(std::int64_t value, const std::string& inputs = "") {
  return R"({"command":"CreateObject","args":{"type":"Test.Node","props":{"value":{"type":"Int","value":)" +
         std::to_string(value) + R"(},"inputs":{"type":"ObjectRefList","value":[)" + inputs + "]}}}}";
}
std::string setValue(ObjectId id, std::int64_t value, const std::string& extra = "") {
  return R"({"command":"SetProperties",)" + extra + R"("args":{"id":")" + std::to_string(id) +
         R"(","props":{"value":{"type":"Int","value":)" + std::to_string(value) + "}}}}";
}

TEST(DocCommand, CreateEditDeleteThroughJson) {
  Session s;
  auto r = s.run(R"({"command":"CreateObject","args":{"type":"Part.Box","name":"Gehäuse",
                    "props":{"length":{"type":"Quantity","value":{"value":25.4,"dimension":"Length","unit":"in","expression":""}}}}})");
  ASSERT_TRUE(r.ok()) << r.error.detail;
  EXPECT_EQ(r.result, R"({"id":"1"})");
  EXPECT_EQ(r.event.sequence, 1U);
  EXPECT_EQ(r.event.command, "CreateObject");
  EXPECT_EQ(r.event.created, (std::vector<ObjectId>{1}));
  EXPECT_EQ(r.event.revisionBefore, 0U);
  EXPECT_EQ(r.event.revisionAfter, 1U);
  auto snap = s.doc.snapshot();
  EXPECT_EQ(snap->find(1)->name, "Gehäuse");
  EXPECT_EQ(snap->state(1)->status, Status::UpToDate) << "commands recompute by default";
  EXPECT_FALSE(snap->state(1)->output->shape.isNull());

  r = s.run(R"({"command":"RenameObject","args":{"id":"1","name":"Deckel"}})");
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.event.changed, (std::vector<ObjectId>{1}));
  r = s.run(R"({"command":"SetSuppressed","args":{"id":"1","suppressed":true}})");
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(s.doc.snapshot()->state(1)->status, Status::SuppressedByUser);
  r = s.run(R"({"command":"DeleteObjects","args":{"ids":["1"]}})");
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.event.removed, (std::vector<ObjectId>{1}));
  EXPECT_TRUE(s.doc.snapshot()->model.objects.empty());
  r = s.run(R"({"command":"Undo"})");
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(s.doc.snapshot()->find(1)->name, "Deckel");
  r = s.run(R"({"command":"Redo"})");
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(s.lines(), 6U);
}

TEST(DocCommand, InvalidCommandsAreRejectedAndChangeNothing) {
  Session s;
  ASSERT_TRUE(s.run(createNode(1)).ok());
  const auto before = s.doc.snapshot();
  const std::vector<std::string> bad{
      "",
      "not json",
      "[]",
      R"({"args":{}})",
      R"({"command":5})",
      R"({"command":"Nope"})",
      R"({"command":"Undo","extra":1})",
      R"({"command":"Undo","args":[]})",
      R"({"command":"Undo","args":{"x":1}})",
      R"({"command":"Undo","base_revision":-1})",
      R"({"command":"Undo","base_revision":"1"})",
      R"({"command":"Undo","command":"Redo"})",
      R"({"command":"CreateObject","args":{}})",
      R"({"command":"CreateObject","args":{"type":7}})",
      R"({"command":"CreateObject","args":{"type":"Test.Nope"}})",
      R"({"command":"CreateObject","args":{"type":"Test.Node","props":[]}})",
      R"({"command":"CreateObject","args":{"type":"Test.Node","props":{"value":5}}})",
      R"({"command":"CreateObject","args":{"type":"Test.Node","props":{"value":{"type":"Float","value":1.5}}}})",
      R"({"command":"CreateObject","args":{"type":"Test.Node","props":{"nope":{"type":"Int","value":1}}}})",
      R"({"command":"CreateObject","args":{"type":"Test.Node","props":{"inputs":{"type":"ObjectRefList","value":["99"]}}}})",
      R"({"command":"CreateObject","args":{"type":"Test.Node","name":"a\u0000b"}})",
      R"({"command":"SetProperties","args":{"id":"99","props":{}}})",
      R"({"command":"SetProperties","args":{"id":1,"props":{}}})",
      R"({"command":"SetProperties","args":{"id":"1","props":{"single":{"type":"ObjectRef","value":"1"}}}})",
      R"({"command":"DeleteObjects","args":{"ids":[]}})",
      R"({"command":"DeleteObjects","args":{"ids":["99"]}})",
      R"({"command":"RenameObject","args":{"id":"1"}})",
      R"({"command":"SetSuppressed","args":{"id":"1","suppressed":"yes"}})",
      R"({"command":"AcceptPreview"})",
      R"({"command":"DiscardPreview"})",
      R"({"command":"Redo"})",
  };
  std::uint64_t sequence = 1;
  for (const std::string& text : bad) {
    const auto r = s.run(text);
    EXPECT_EQ(r.outcome, Outcome::Rejected) << text;
    EXPECT_FALSE(r.error.userMessage.empty()) << text;
    EXPECT_EQ(r.event.sequence, ++sequence) << text;
    EXPECT_EQ(r.event.outcome, Outcome::Rejected) << text;
    EXPECT_EQ(r.event.revisionAfter, r.event.revisionBefore) << text;
    EXPECT_EQ(s.doc.snapshot(), before) << text;
  }
  EXPECT_EQ(s.lines(), bad.size() + 1) << "exactly one recorded event per command, failures included";
  const auto tooBig = s.run(std::string(kMaxCommandBytes + 1, ' '));
  EXPECT_EQ(tooBig.error.code, ErrorCode::ResourceLimit);
}

TEST(DocCommand, StaleBaseRevisionIsAConflict) {
  Session s;
  ASSERT_TRUE(s.run(createNode(1)).ok());
  ASSERT_TRUE(s.run(setValue(1, 2, R"("base_revision":1,)")).ok());
  const auto before = s.doc.snapshot();
  const auto r = s.run(setValue(1, 3, R"("base_revision":1,)"));  // the document is at 2 now
  EXPECT_EQ(r.outcome, Outcome::Conflict);
  EXPECT_EQ(r.error.code, ErrorCode::Conflict);
  EXPECT_EQ(r.event.outcome, Outcome::Conflict);
  EXPECT_EQ(r.event.errorCode, "conflict");
  EXPECT_EQ(s.doc.snapshot(), before);
  EXPECT_TRUE(s.run(setValue(1, 3, R"("base_revision":2,)")).ok());
}

TEST(DocCommand, DeniedCommandsDoNotRunAndAreRecorded) {
  Session s;
  ASSERT_TRUE(s.run(createNode(1)).ok());
  const auto before = s.doc.snapshot();
  auto r = s.run(setValue(1, 2), Actor{"mallory"});
  EXPECT_EQ(r.outcome, Outcome::Denied);
  EXPECT_EQ(r.error.code, ErrorCode::Denied);
  EXPECT_EQ(r.event.actor, "mallory");
  EXPECT_EQ(r.event.outcome, Outcome::Denied);
  EXPECT_EQ(s.doc.snapshot(), before);
  s.denied = {"DeleteObjects"};
  r = s.run(R"({"command":"DeleteObjects","args":{"ids":["1"]}})");
  EXPECT_EQ(r.outcome, Outcome::Denied);
  EXPECT_EQ(s.doc.snapshot(), before);
  // Denial is decided before the conflict check: a denied caller learns nothing about the revision.
  r = s.run(setValue(1, 2, R"("base_revision":77,)"), Actor{"mallory"});
  EXPECT_EQ(r.outcome, Outcome::Denied);
  EXPECT_EQ(s.lines(), 4U);
}

TEST(DocCommand, EventsRoundTripThroughJson) {
  Session s;
  ASSERT_TRUE(s.run(createNode(1)).ok());
  const auto r = s.run(setValue(1, 5));
  const std::string line = r.event.toJson();
  const auto back = Event::fromJson(line);
  ASSERT_TRUE(back.ok()) << back.error().detail;
  EXPECT_EQ(back.value().toJson(), line);
  EXPECT_EQ(back.value().schemaVersion, kEventSchemaVersion);
  EXPECT_EQ(back.value().changed, (std::vector<ObjectId>{1}));
  EXPECT_NE(line.find(R"("v":1)"), std::string::npos);

  std::string future = line;
  future.replace(future.find(R"("v":1)"), 5, R"("v":2)");
  EXPECT_EQ(Event::fromJson(future).error().code, ErrorCode::Unsupported);
  for (const char* bad : {"", "{}", R"({"v":1})", "[1]", R"({"v":"1"})"}) EXPECT_FALSE(Event::fromJson(bad).ok()) << bad;
}

TEST(DocCommand, PreviewAcceptAndDiscard) {
  Session s;
  ASSERT_TRUE(s.run(createNode(1)).ok());
  ASSERT_TRUE(s.run(createNode(10, R"("1")")).ok());
  const std::string preview = R"({"command":"Preview","args":{"id":"1","props":{"value":{"type":"Int","value":)";
  for (const int v : {5, 6, 7}) ASSERT_TRUE(s.run(preview + std::to_string(v) + "}}}}").ok());
  EXPECT_EQ(s.doc.snapshot()->state(2)->output->hash, 17U);
  EXPECT_EQ(s.run(setValue(1, 9)).outcome, Outcome::Rejected) << "edits are refused during a preview";
  ASSERT_TRUE(s.run(R"({"command":"AcceptPreview"})").ok());
  EXPECT_EQ(s.doc.undoDepth(), 3U);
  ASSERT_TRUE(s.run(preview + "50}}}}").ok());
  ASSERT_TRUE(s.run(R"({"command":"DiscardPreview"})").ok());
  EXPECT_EQ(s.doc.snapshot()->state(2)->output->hash, 17U);
  EXPECT_EQ(s.doc.undoDepth(), 3U);
}

// M1-07: replaying a recorded session reproduces the model, the object ids,
// and the computed outputs, including through failures, undo, and previews.
std::string scriptedSession(Session& s) {
  s.run(R"({"command":"CreateObject","args":{"type":"Part.Box","name":"Grundkörper"}})");
  s.run(R"({"command":"CreateObject","args":{"type":"Part.Cylinder","props":{"radius":{"type":"Quantity","value":{"value":3,"dimension":"Length","unit":"mm","expression":""}}}}})");
  s.run(R"({"command":"CreateObject","args":{"type":"Core.Group","props":{"members":{"type":"ObjectRefList","value":["1","2"]}}}})");
  s.run(createNode(1));
  s.run(createNode(10, R"("4")"));
  s.run("garbage");                                                  // rejected, still an event
  s.run(R"({"command":"DeleteObjects","args":{"ids":["1"]}})");      // rejected: the group uses it
  s.run(setValue(4, 2), Actor{"mallory"});                           // denied
  s.run(setValue(4, 3, R"("base_revision":1,)"));                    // conflict
  s.run(R"({"command":"SetProperties","args":{"id":"1","props":{"height":{"type":"Quantity","value":{"value":-1,"dimension":"Length","unit":"mm","expression":""}}}}})");  // box fails
  s.run(R"({"command":"Undo"})");
  s.run(R"({"command":"Undo"})");                                    // removes object 5
  s.run(createNode(20, R"("4")"));                                   // id 6: ids are not reused
  s.run(R"({"command":"Preview","args":{"id":"4","props":{"value":{"type":"Int","value":7}}}})");
  s.run(R"({"command":"Preview","args":{"id":"4","props":{"value":{"type":"Int","value":8}}}})");
  s.run(R"({"command":"AcceptPreview"})");
  s.run(R"({"command":"Preview","args":{"id":"2","props":{"height":{"type":"Quantity","value":{"value":99,"dimension":"Length","unit":"mm","expression":""}}}}})");
  s.run(R"({"command":"DiscardPreview"})");
  s.run(R"({"command":"RenameObject","args":{"id":"6","name":"Summe Σ"}})");
  s.run(R"({"command":"SetSuppressed","args":{"id":"2","suppressed":true}})");
  s.run(R"({"command":"Undo"})");
  s.run(R"({"command":"Redo"})");
  s.run(R"({"command":"Undo"})");                                    // the cylinder is active again
  s.run(R"({"command":"DeleteObjects","args":{"ids":["3","1"]}})");
  return s.log;
}

TEST(DocReplay, ReplayReproducesModelIdsAndOutputs) {
  Session original;
  const std::string log = scriptedSession(original);
  ASSERT_EQ(original.lines(), 24U);
  const auto want = original.doc.snapshot();
  ASSERT_EQ(want->model.order, (std::vector<ObjectId>{2, 4, 6}));

  Session second;
  const auto report = replay(log, second.pipeline);
  ASSERT_TRUE(report.ok()) << report.error().detail;
  EXPECT_EQ(report.value().commands, 24U);
  const auto got = second.doc.snapshot();
  EXPECT_TRUE(sameModel(got->model, want->model));
  EXPECT_EQ(modelHash(got->model), modelHash(want->model));
  EXPECT_EQ(got->model.nextId, want->model.nextId);
  EXPECT_EQ(got->revision, want->revision);
  ASSERT_EQ(got->states.size(), want->states.size());
  int shapesCompared = 0;
  for (const auto& [id, state] : want->states) {
    const ObjectState* other = got->state(id);
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(other->status, state.status) << id;
    EXPECT_EQ(other->error, state.error) << id;
    ASSERT_EQ(other->output == nullptr, state.output == nullptr) << id;
    if (!state.output) continue;
    EXPECT_EQ(other->output->hash, state.output->hash) << id;
    const geom::Shape& a = state.output->shape;
    const geom::Shape& b = other->output->shape;
    ASSERT_EQ(a.isNull(), b.isNull()) << id;
    if (a.isNull()) continue;
    // Geometric identity, measured through the kernel rather than by hash.
    ++shapesCompared;
    for (const auto kind : {geom::ShapeKind::Solid, geom::ShapeKind::Face, geom::ShapeKind::Edge, geom::ShapeKind::Vertex}) {
      EXPECT_EQ(a.count(kind), b.count(kind)) << id;
    }
    const auto ma = geom::massProperties(a).value();
    const auto mb = geom::massProperties(b).value();
    EXPECT_NEAR(ma.volume, mb.volume, ma.volume * tol::kGoldenRelative) << id;
    EXPECT_NEAR(ma.area, mb.area, ma.area * tol::kGoldenRelative) << id;
    EXPECT_NEAR(ma.centroid.x, mb.centroid.x, tol::kModelLinear) << id;
    EXPECT_NEAR(ma.centroid.y, mb.centroid.y, tol::kModelLinear) << id;
    EXPECT_NEAR(ma.centroid.z, mb.centroid.z, tol::kModelLinear) << id;
    const auto ba = geom::boundingBox(a).value();
    const auto bb = geom::boundingBox(b).value();
    EXPECT_NEAR(ba.min.x, bb.min.x, tol::kModelLinear) << id;
    EXPECT_NEAR(ba.min.y, bb.min.y, tol::kModelLinear) << id;
    EXPECT_NEAR(ba.min.z, bb.min.z, tol::kModelLinear) << id;
    EXPECT_NEAR(ba.max.x, bb.max.x, tol::kModelLinear) << id;
    EXPECT_NEAR(ba.max.y, bb.max.y, tol::kModelLinear) << id;
    EXPECT_NEAR(ba.max.z, bb.max.z, tol::kModelLinear) << id;
  }
  EXPECT_GE(shapesCompared, 1) << "the session must end with real geometry to compare";
  EXPECT_EQ(second.log, log) << "the replay records the very same session";
  EXPECT_EQ(second.doc.undoDepth(), original.doc.undoDepth());
}

TEST(DocReplay, ATamperedRecordingIsDetected) {
  Session original;
  const std::string log = scriptedSession(original);
  // Change the value written by the first Test.Node command: later hashes and
  // nothing else in the events differ, but dropping a line changes revisions.
  std::string dropped = log;
  dropped.erase(0, dropped.find('\n') + 1);
  Session a;
  const auto r = replay(dropped, a.pipeline);
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::InvalidResult);
  EXPECT_NE(r.error().detail.find("line 1"), std::string::npos) << r.error().detail;

  Session b;
  EXPECT_FALSE(replay("{\"v\":1}\n", b.pipeline).ok());
  Session c;
  EXPECT_FALSE(replay("not json\n", c.pipeline).ok());
  Session d;
  EXPECT_TRUE(replay("", d.pipeline).ok());
}

// --- Observers -------------------------------------------------------------
TEST(DocObserver, ObserversGetEveryEventInOrderWithAConsistentView) {
  Session s;
  std::mutex m;
  std::vector<std::pair<std::uint64_t, std::uint64_t>> seen;  // sequence, view revision
  s.pipeline.events().subscribe([&](const Notification& n) {
    const std::scoped_lock lock(m);
    seen.emplace_back(n.event.sequence, n.view->revision);
    EXPECT_EQ(n.view->revision, n.event.revisionAfter);
  });
  ASSERT_TRUE(s.run(createNode(1)).ok());
  for (int i = 0; i < 50; ++i) s.run(setValue(1, i + 2));
  s.run("garbage");
  s.pipeline.events().flush();
  const std::scoped_lock lock(m);
  ASSERT_EQ(seen.size(), 52U);
  for (std::size_t i = 0; i < seen.size(); ++i) EXPECT_EQ(seen[i].first, i + 1);
  EXPECT_EQ(seen.back().second, 51U);
}

TEST(DocObserver, ASlowObserverDoesNotDelayCommands) {
  Session s;
  std::atomic<int> handled{0};
  s.pipeline.events().subscribe([&](const Notification&) {
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    ++handled;
  });
  ASSERT_TRUE(s.run(createNode(1)).ok());
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < 25; ++i) ASSERT_TRUE(s.run(setValue(1, i + 2)).ok());
  const auto elapsed = std::chrono::steady_clock::now() - start;
  // The observer needs 25 x 40 ms = 1 s for these; the commands must not wait for it.
  EXPECT_LT(elapsed, std::chrono::milliseconds(500));
  EXPECT_LT(handled.load(), 26);
  s.pipeline.events().flush();
  EXPECT_EQ(handled.load(), 26);
}

TEST(DocObserver, AFullQueueDropsAndTheObserverSeesTheGap) {
  Session s;
  std::mutex m;
  std::condition_variable cv;
  bool release = false;
  std::vector<std::uint64_t> sequences;
  const std::size_t id = s.pipeline.events().subscribe(
      [&](const Notification& n) {
        std::unique_lock lock(m);
        sequences.push_back(n.event.sequence);
        cv.wait(lock, [&] { return release; });
      },
      2);
  ASSERT_TRUE(s.run(createNode(1)).ok());
  for (int i = 0; i < 20; ++i) ASSERT_TRUE(s.run(setValue(1, i + 2)).ok());
  EXPECT_GT(s.pipeline.events().dropped(id), 0U);
  {
    const std::scoped_lock lock(m);
    release = true;
  }
  cv.notify_all();
  s.pipeline.events().flush();
  const std::scoped_lock lock(m);
  EXPECT_LT(sequences.size(), 21U);
  EXPECT_EQ(sequences.size() + s.pipeline.events().dropped(id), 21U);
  EXPECT_TRUE(std::is_sorted(sequences.begin(), sequences.end()));
}

TEST(DocObserver, AThrowingObserverIsContainedAndUnsubscribeStopsDelivery) {
  Session s;
  std::atomic<int> good{0};
  const std::size_t bad = s.pipeline.events().subscribe([](const Notification&) { throw std::runtime_error("observer"); });
  const std::size_t counter = s.pipeline.events().subscribe([&](const Notification&) { ++good; });
  ASSERT_TRUE(s.run(createNode(1)).ok());
  ASSERT_TRUE(s.run(setValue(1, 2)).ok());
  s.pipeline.events().flush();
  EXPECT_EQ(good.load(), 2);
  s.pipeline.events().unsubscribe(counter);
  s.pipeline.events().unsubscribe(bad);
  s.pipeline.events().unsubscribe(12345);  // unknown ids are ignored
  ASSERT_TRUE(s.run(setValue(1, 3)).ok());
  s.pipeline.events().flush();
  EXPECT_EQ(good.load(), 2);
}

TEST(DocCommand, ConcurrentCallersAreSerialized) {
  Session s;
  ASSERT_TRUE(s.run(createNode(0)).ok());
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&s, t] {
      for (int i = 0; i < 50; ++i) EXPECT_TRUE(s.run(createNode(t * 100 + i, R"("1")")).ok());
    });
  }
  for (auto& t : threads) t.join();
  const auto snap = s.doc.snapshot();
  EXPECT_EQ(snap->model.objects.size(), 201U);
  EXPECT_EQ(snap->revision, 201U);
  EXPECT_EQ(s.lines(), 201U);
  for (const auto& [id, state] : snap->states) EXPECT_EQ(state.status, Status::UpToDate);
}

}  // namespace
