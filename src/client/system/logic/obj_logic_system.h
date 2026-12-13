#pragma once

#include "src/client/game/game_obj.h"
#include "src/common/wz/wz_resource.h"

#include <flat_map>
#include <string>

namespace sdlms {

// obj 资源节点查找缓存：Files::find 每次调用都要拆分路径字符串再逐级
// 查表，而动画 / 透明度 / 陷阱碰撞每帧每个对象都要查一遍节点，
// 路径 → 节点的映射又是不变的，这里直接缓存（inline 函数内的局部
// static 跨翻译单元唯一）。
inline wz::Node* LoadObjNode(const std::u16string& path) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (auto it = cache.find(path); it != cache.end()) {
    return it->second;
  }
  // 和 ObjGameInstance::Load 走同一条查找链（sdlMS.wz 的自定义覆盖优先，
  // 找不到再回退原 Map.wz），否则两边可能拿到不同的节点。
  auto* node = WzResource::LoadMapAsset(path);
  cache.emplace(path, node);
  return node;
}

class ObjLogicSystem {
 public:
  static void RunAnimate(GameObj& g_obj);
  static void RunAlpha(GameObj& g_obj);
  static bool Run();
};

}  // namespace sdlms
