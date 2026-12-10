// PRIVATE to core/geom/occt. The only directory allowed to include OCCT headers.
#pragma once
#include <TopoDS_Shape.hxx>

#include "geom/shape.h"

namespace astra::geom {

struct Shape::Impl {
  TopoDS_Shape shape;
};

inline Shape wrap(const TopoDS_Shape& s) {
  return Shape(std::make_shared<const Shape::Impl>(Shape::Impl{s}));
}
inline const TopoDS_Shape& unwrap(const Shape& s) { return s.impl()->shape; }

}  // namespace astra::geom
