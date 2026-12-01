#pragma once

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Files.h>
#include <wz/Node.h>

#include <any>
#include <cstdint>
#include <flat_map>
#include <string>

namespace sdlms {

class WzResource {
 public:
  static inline wz::Files* character_;
  static inline wz::Files* effect_;
  static inline wz::Files* etc_;
  static inline wz::Files* item_;
  static inline wz::Files* map_;
  static inline wz::Files* mob_;
  static inline wz::Files* morph_;
  static inline wz::Files* npc_;
  static inline wz::Files* quest_;
  static inline wz::Files* reactor_;
  static inline wz::Files* skill_;
  static inline wz::Files* sound_;
  static inline wz::Files* string_;
  static inline wz::Files* taming_mob_;
  static inline wz::Files* ui_;

  // patch
  static inline wz::File* ms_;

  static void Init();
  static std::string LoadMapPath(uint32_t map_id);
  static wz::Node* LoadMapNode(uint32_t map_id);
  // 反应堆模板查找：沿 info/link 链解析到真实模板（095 的复用型反应堆，
  // 如 0000002/0000008 link 到 0000001，link 目标可能再 link，限跳 8 层防环）。
  static wz::Node* LoadLinkReactorNode(const std::u16string& id);
  static SDL_Texture* LoadTexture(wz::Node* node);
  static SDL_FPoint LoadFpoint(wz::Node* node);
  // String.img 根节点下的界面文案；缺失时返回 fallback。
  static std::u16string LoadMSString(const std::u16string& key,
                                     const std::u16string& fallback = u"");

 private:
  static void InitKey();
  static void InitFiles();
  static wz::Node* LoadRealNodeTexture(wz::Node* node);
  static SDL_Texture* LoadNodeTexture(wz::Node* node);

  static inline std::flat_map<wz::Node*, SDL_Texture*> texture_cache_;
  static inline std::flat_map<uint32_t, wz::Node*> map_node_cache_;
};

}  // namespace sdlms
