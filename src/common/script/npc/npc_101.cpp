// NPC 101（利特港的出租车司机 Phil）的脚本实现在 npc_misc.cpp：
//   Script::fns()[u"npc_101"] = Npc101;
// 这里不再注册占位函数，避免静态初始化顺序覆盖真实实现。
#include "src/common/script/script.h"

namespace sdlms {}
