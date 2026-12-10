// Test-only object types with observable execution, shared by the document
// and command tests.
#pragma once
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>

#include "doc/document.h"

namespace astra::doc::testing {

// Records how often each object executed and how many ran at once.
struct Probe {
  std::mutex mutex;
  std::map<ObjectId, int> runs;
  std::atomic<int> active{0};
  std::atomic<int> maxActive{0};
  std::atomic<bool>* cancelOnRun = nullptr;  // set by a test to cancel from inside execute

  int count(ObjectId id) {
    const std::scoped_lock lock(mutex);
    return runs[id];
  }
  int total() {
    const std::scoped_lock lock(mutex);
    int n = 0;
    for (const auto& [id, c] : runs) n += c;
    return n;
  }
};

// Test.Node: output = value + sum of input hashes ("sum"), or value alone
// ("constant", which makes its dependents candidates for early cut-off).
inline std::shared_ptr<const TypeRegistry> testRegistry(const std::shared_ptr<Probe>& probe) {
  TypeRegistry r = *TypeRegistry::builtin();
  TypeDescriptor node;
  node.name = "Test.Node";
  node.properties = {
      {"value", PropertyType::Int, Value{std::int64_t{0}}, std::nullopt, {}},
      {"inputs", PropertyType::ObjectRefList, Value{ObjectRefList{}}, std::nullopt, {}},
      {"single", PropertyType::ObjectRef, Value{ObjectRef{}}, std::nullopt, {}},
      {"mode", PropertyType::Enum, Value{EnumValue{"sum"}}, std::nullopt, {"sum", "constant"}},
      {"fail", PropertyType::Bool, Value{false}, std::nullopt, {}},
      {"throws", PropertyType::Bool, Value{false}, std::nullopt, {}},
      {"sleepMs", PropertyType::Int, Value{std::int64_t{0}}, std::nullopt, {}},
      {"size", PropertyType::Quantity, Value{Quantity{1, Dimension::Length, "mm", ""}}, Dimension::Length, {}},
  };
  node.execute = [probe](const ExecuteContext& ctx) -> Result<Output> {
    const int now = ++probe->active;
    int seen = probe->maxActive.load();
    while (now > seen && !probe->maxActive.compare_exchange_weak(seen, now)) {}
    {
      const std::scoped_lock lock(probe->mutex);
      ++probe->runs[ctx.self.id];
    }
    if (probe->cancelOnRun != nullptr) probe->cancelOnRun->store(true);
    const auto& p = ctx.self.props;
    const auto sleepMs = std::get<std::int64_t>(p.find("sleepMs")->second);
    if (sleepMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
    --probe->active;
    if (std::get<bool>(p.find("throws")->second)) throw std::runtime_error("boom");
    if (std::get<bool>(p.find("fail")->second)) {
      return Error{ErrorCode::OperationFailed, "The node was told to fail.", "test failure"};
    }
    auto hash = static_cast<std::uint64_t>(std::get<std::int64_t>(p.find("value")->second));
    if (std::get<EnumValue>(p.find("mode")->second).value == "sum") {
      for (const ObjectId id : references(ctx.self)) {
        const Output* in = ctx.input(id);
        hash += in != nullptr ? in->hash : 0;
      }
    }
    return Output{{}, hash};
  };
  if (!r.add(std::move(node)).ok()) return nullptr;
  return std::make_shared<const TypeRegistry>(std::move(r));
}

inline Value intValue(std::int64_t v) { return Value{v}; }
inline Value refs(std::vector<ObjectId> ids) { return Value{ObjectRefList{std::move(ids)}}; }
inline Value mm(double v) { return Value{Quantity{v, Dimension::Length, "mm", ""}}; }

}  // namespace astra::doc::testing
