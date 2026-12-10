// PRIVATE to core/geom/occt. Converts kernel exceptions into Result errors so
// nothing above the adapter can ever receive an OCCT exception.
#pragma once
#include <Standard_Failure.hxx>

#include <exception>
#include <string>
#include <utility>

#include "base/result.h"

namespace astra::geom {

template <class F>
auto guarded(const char* what, F&& f) -> decltype(f()) {
  try {
    return std::forward<F>(f)();
  } catch (const Standard_Failure& e) {
    const char* msg = e.what();
    return Error{ErrorCode::OperationFailed, std::string(what) + " failed in the geometry kernel.",
                 msg != nullptr ? msg : "Standard_Failure"};
  } catch (const std::exception& e) {
    return Error{ErrorCode::OperationFailed, std::string(what) + " failed.", e.what()};
  }
}

}  // namespace astra::geom
