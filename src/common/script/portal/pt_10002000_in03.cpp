#include "src/common/script/script.h"

#include <any>

namespace sdlms {

// 010002000（魔法密林）的 in03 隐藏传送门暂时屏蔽：触发脚本后不做任何
// 传送，也不播放传送门音效。
static void DisabledPortal(std::any) {}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"pt_10002000_in03"] = DisabledPortal;
  return true;
}();

}  // namespace sdlms
