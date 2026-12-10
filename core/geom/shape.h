// Shape: an immutable, cheaply copyable handle to a kernel B-rep shape.
// The representation is private to core/geom/occt (ARCHITECTURE.md 5).
#pragma once
#include <cstdint>
#include <memory>

#include "geom/types.h"

namespace astra::geom {

class Shape {
 public:
  Shape();
  bool isNull() const;
  ShapeKind kind() const;
  // Number of distinct sub-shapes of the given kind (canonical map size).
  std::uint32_t count(ShapeKind sub) const;
  // Hash of topology and geometry; equal shapes built the same way hash equally.
  std::uint64_t contentHash() const;

  struct Impl;
  explicit Shape(std::shared_ptr<const Impl> impl);
  const Impl* impl() const { return impl_.get(); }

 private:
  std::shared_ptr<const Impl> impl_;
};

}  // namespace astra::geom
