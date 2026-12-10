// M1-08: an observer cannot change the document through the view it is given.
// Built twice by tests/CMakeLists.txt: once as is (must compile: the control),
// once with ASTRA_TRY_TO_MUTATE defined (must fail to compile).
#include "doc/command.h"

namespace {

[[maybe_unused]] void observer(const astra::doc::Notification& n) {
  const astra::doc::DocumentView& view = n.view;
  (void)view->revision;
  (void)view->find(1);
#if defined(ASTRA_TRY_TO_MUTATE_REVISION)
  view->revision = 7;
#elif defined(ASTRA_TRY_TO_MUTATE_OBJECT)
  view->model.objects.begin()->second->name = "changed";
#elif defined(ASTRA_TRY_TO_MUTATE_STATE)
  view->states.clear();
#elif defined(ASTRA_TRY_TO_MUTATE_FOUND)
  view->find(1)->props.clear();
#endif
}

}  // namespace
