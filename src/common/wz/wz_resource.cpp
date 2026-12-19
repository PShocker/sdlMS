#include "src/common/wz/wz_resource.h"

#include "src/client/window/window.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Files.h>
#include <wz/Key.h>
#include <wz/Node.h>
#include <wz/Property.h>
#include <wz/Types.h>
#include <wz/Wz.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <flat_map>
#include <string>
#include <vector>

namespace sdlms {

void WzResource::InitKey() {
  std::array<uint8_t, 4> iv{
      0x4d,
      0x23,
      0xc7,
      0x2b,
  };
  std::vector<uint8_t> aes_key = {
      0x13, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00,
      0x00, 0xB4, 0x00, 0x00, 0x00, 0x1B, 0x00, 0x00, 0x00, 0x0F, 0x00,
      0x00, 0x00, 0x33, 0x00, 0x00, 0x00, 0x52, 0x00, 0x00, 0x00,
  };
  wz::init_key(iv, aes_key);
}

void WzResource::InitFiles() {
  character_ = new CharacterFiles(new wz::Files("Data/", "Character/Character"));
  map_ = new wz::Files("Data/", "Map/Map");
  ui_ = new UiFiles(new wz::Files("Data/", "UI/UI"));
  mob_ = new wz::Files("Data/", "Mob/Mob");
  npc_ = new wz::Files("Data/", "Npc/Npc");
  skill_ = new wz::Files("Data/", "Skill/Skill");
  effect_ = new wz::Files("Data/", "Effect/Effect");
  string_ = new wz::Files("Data/", "String/String");
  item_ = new wz::Files("Data/", "Item/Item");
  etc_ = new wz::Files("Data/", "Etc/Etc");
  sound_ = new wz::Files("Data/", "Sound/Sound");
  quest_ = new wz::Files("Data/", "Quest/Quest");
  reactor_ = new wz::Files("Data/", "Reactor/Reactor");
  morph_ = new wz::Files("Data/", "Morph/Morph");
  taming_mob_ = new wz::Files("Data/", "TamingMob/TamingMob");
  ms_ = new wz::File("Data/sdlMS.wz");
}

void WzResource::Init() {
  InitKey();
  InitFiles();
}

WzResource::CharacterFiles::CharacterFiles(wz::Files* fallback)
    : fallback_(fallback) {}

wz::Node* WzResource::CharacterFiles::find(const std::u16string& path) const {
  // 具体图片（以及图片内的属性路径）优先用 sdlMS.wz 的 Character.img 覆盖；
  // 原 WZ 没有对应图片时也是它兜底。目录名（如 Weapon、Hair）不是 .img
  // 路径，仍先走原 WZ，避免只覆盖一个文件时把整个目录的枚举截断。
  const bool image_path = path.find(u".img") != std::u16string::npos;
  if (image_path && ms_ != nullptr) {
    if (auto* node =
            ms_->get_root()->find(u"Character.img/" + path);
        node != nullptr) {
      return node;
    }
  }
  if (fallback_ != nullptr) {
    if (auto* node = fallback_->find(path); node != nullptr) {
      return node;
    }
  }
  // sdlMS.wz 也可以放原 Character 数据里完全没有的新目录/资源。
  if (!image_path && ms_ != nullptr) {
    return ms_->get_root()->find(u"Character.img/" + path);
  }
  return nullptr;
}

wz::Node* WzResource::CharacterFiles::find(const std::string& path) const {
  return find(std::u16string{path.begin(), path.end()});
}

WzResource::UiFiles::UiFiles(wz::Files* fallback) : fallback_(fallback) {}

wz::Node* WzResource::UiFiles::find(const std::u16string& path) const {
  // UI 优先用 sdlMS.wz 的 UI.img（自定义或覆盖用的 UI 素材放在这里，
  // 路径形如 UI.img/Basic.img/BtClose）；这张图没有这条资源时再回退到
  // 原始的 Data/UI/UI*.wz。
  if (ms_ != nullptr) {
    if (auto* node = ms_->get_root()->find(u"UI.img/" + path);
        node != nullptr) {
      return node;
    }
  }
  return fallback_ != nullptr ? fallback_->find(path) : nullptr;
}

wz::Node* WzResource::UiFiles::find(const std::string& path) const {
  return find(std::u16string{path.begin(), path.end()});
}

wz::Node* WzResource::UiFiles::find_fallback(const std::u16string& path) const {
  return fallback_ != nullptr ? fallback_->find(path) : nullptr;
}

wz::Node* WzResource::UiFiles::find_fallback(const std::string& path) const {
  return find_fallback(std::u16string{path.begin(), path.end()});
}

std::string WzResource::LoadMapPath(uint32_t map_id) {
  auto s = std::to_string(map_id);
  if (s.size() < 9) {
    s.insert(0, 9 - s.size(), '0');
  }
  return s;
}

wz::Node* WzResource::LoadMapNode(uint32_t map_id) {
  if (!map_node_cache_.contains(map_id)) {
    auto s = LoadMapPath(map_id);
    auto dir = std::to_string(map_id / 100000000);
    // 优先用 sdlMS.wz 里的 Map.img（自定义或覆盖用的地图放在这里，
    // 路径形如 Map.img/Map/Map0/010002003.img）；这张图没有时再回退到
    // 原始的 Map.wz。
    wz::Node* node = nullptr;
    if (ms_ != nullptr) {
      std::u16string agg_path = u"Map.img/Map/Map";
      agg_path += std::u16string(dir.begin(), dir.end());
      agg_path += u"/" + std::u16string(s.begin(), s.end()) + u".img";
      node = ms_->get_root()->find(agg_path);
    }
    if (node == nullptr && map_ != nullptr) {
      node = map_->find("Map/Map" + dir + "/" + s + ".img");
    }
    map_node_cache_[map_id] = node;
  }
  return map_node_cache_.at(map_id);
}

wz::Node* WzResource::LoadMapAsset(const std::u16string& path) {
  auto it = map_asset_cache_.find(path);
  if (it != map_asset_cache_.end()) {
    return it->second;
  }
  // 和地图本身一样：sdlMS.wz 的 Map.img 优先（自定义的 Obj/Back/Tile 资源
  // 放在 Map.img/<path>），没有再回退原 Map.wz。
  wz::Node* node = nullptr;
  if (ms_ != nullptr) {
    node = ms_->get_root()->find(u"Map.img/" + path);
  }
  if (node == nullptr && map_ != nullptr) {
    node = map_->find(path);
  }
  map_asset_cache_[path] = node;
  return node;
}

wz::Node* WzResource::LoadStringNode(const std::u16string& path) {
  if (ms_ != nullptr) {
    if (auto* node = ms_->get_root()->find(u"String.img/" + path);
        node != nullptr) {
      return node;
    }
  }
  return string_ != nullptr ? string_->find(path) : nullptr;
}

wz::Node* WzResource::LoadQuestNode(const std::u16string& path) {
  if (ms_ != nullptr &&
      (path == u"QuestData" || path.starts_with(u"QuestData/"))) {
    auto aggregate_path = u"QuestData.img" + path.substr(9);
    if (auto* node = ms_->get_root()->find(aggregate_path); node != nullptr) {
      return node;
    }
  }
  return quest_ != nullptr ? quest_->find(path) : nullptr;
}

wz::Node* WzResource::LoadBallNode(const std::u16string& path) {
  if (path.empty()) {
    return nullptr;
  }
  const bool item_path =
      path.starts_with(u"Consume/") || path.starts_with(u"Cash/");
  wz::Files* files = item_path ? item_ : skill_;
  return files != nullptr ? files->find(path) : nullptr;
}

wz::Node* WzResource::LoadLinkReactorNode(const std::u16string& id) {
  auto node = reactor_->find(id + u".img");
  // 095 的 link 链可能引用另一个 link 反应堆，限制跳转次数并防止空节点。
  for (int depth = 0; node != nullptr && depth < 8; ++depth) {
    auto* link_node = node->find(u"info/link");
    if (link_node == nullptr || link_node->type != wz::Type::String) {
      break;
    }
    node = reactor_->find(
        static_cast<wz::Property<std::u16string>*>(link_node)->get() + u".img");
  }
  return node;
}

SDL_Texture* WzResource::LoadNodeTexture(wz::Node* node) {
  SDL_Texture* texture = nullptr;
  if (node == nullptr) {
    return nullptr;
  }
  if (node->type != wz::Type::Canvas) {
    std::abort();
  }
  auto canvas = static_cast<wz::Property<wz::WzCanvas>*>(node);
  auto raw_data = canvas->get_raw_data();
  auto h = canvas->get().height;
  auto w = canvas->get().width;
  auto format = canvas->get().format + canvas->get().format2;
  std::vector<uint8_t> pixel;
  switch (format) {
    case 1: {
      pixel = raw_data;
      texture = SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_ARGB4444,
                                  SDL_TEXTUREACCESS_STATIC, w, h);
      SDL_UpdateTexture(texture, NULL, pixel.data(), w * sizeof(Uint16));
      break;
    }
    case 2: {
      pixel = raw_data;
      texture = SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STATIC, w, h);
      SDL_UpdateTexture(texture, NULL, pixel.data(), w * sizeof(Uint32));
      break;
    }
    case 517:  // rgb565压缩缩略�?
    {
      pixel.resize(w * h * 2, 0);
      // Format 517: one RGB565 colour per 16x16 block. Block counts round UP
      // per axis; partial right/bottom blocks only fill the pixels they cover
      // (same rule as MapleLib PngUtility.DecompressImage_PixelDataForm517).
      const int blocks_x = (w + 15) / 16;
      const int blocks_y = (h + 15) / 16;
      for (int by = 0; by < blocks_y; by++) {
        const int from_y = by * 16;
        const int copy_h = std::min(16, h - from_y);
        for (int bx = 0; bx < blocks_x; bx++) {
          const size_t coord = static_cast<size_t>(bx + by * blocks_x) * 2;
          if (coord + 1 >= raw_data.size()) {
            continue;
          }
          const unsigned char b0 = raw_data[coord];
          const unsigned char b1 = raw_data[coord + 1];
          const int from_x = bx * 16;
          const int copy_w = std::min(16, w - from_x);
          for (int y = 0; y < copy_h; y++) {
            unsigned char* dst =
                pixel.data() +
                (static_cast<size_t>(from_x) +
                 static_cast<size_t>(from_y + y) * static_cast<size_t>(w)) *
                    2;
            for (int x = 0; x < copy_w; x++) {
              dst[x * 2] = b0;
              dst[x * 2 + 1] = b1;
            }
          }
        }
      }
      texture = SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_RGB565,
                                  SDL_TEXTUREACCESS_STATIC, w, h);
      SDL_UpdateTexture(texture, NULL, pixel.data(), w * sizeof(Uint16));
      break;
    }
    default: {
      return nullptr;
    }
  }
  return texture;
}

wz::Node* WzResource::LoadRealNodeTexture(wz::Node* node) {
  if (node == nullptr) {
    return nullptr;
  }
  if (node->type == wz::Type::UOL) {
    node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
  }
  // _inlink：同一张 .img 内部的帧复用（新版资源把重复帧压成 1x1 占位画布 +
  // _inlink 路径，例如 "stand/0"）。路径相对所属 .img 根节点解析。
  if (auto* inlink = node->get_child("_inlink"); inlink != nullptr) {
    if (inlink->type == wz::Type::String) {
      auto path = static_cast<wz::Property<std::u16string>*>(inlink)->get();
      // 从当前节点逐层向上找，哪一层能解析这个相对路径就用哪一层
      wz::Node* target = nullptr;
      for (auto* cur = node->get_parent(); cur != nullptr;
           cur = cur->get_parent()) {
        if (auto* t = cur->find(path); t != nullptr) {
          target = t;
          break;
        }
      }
      if (target != nullptr) {
        node = target;
        if (node->type == wz::Type::UOL) {
          node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
        }
        if (node == nullptr) {
          return nullptr;
        }
      }
    }
  }
  auto outlink = node->get_child("_outlink");
  if (outlink != nullptr) {
    auto outlink2 = static_cast<wz::Property<std::u16string>*>(outlink)->get();
    const static std::flat_map<std::u16string, wz::Files*> root_map = {
        {u"Effect", effect_},
        {u"Etc", etc_},
        {u"Item", item_},
        {u"Map", map_},
        {u"Mob", mob_},
        {u"Morph", morph_},
        {u"Npc", npc_},
        {u"Quest", quest_},
        {u"Reactor", reactor_},
        {u"Skill", skill_},
        {u"Sound", sound_},
        {u"String", string_},
        {u"TamingMob", taming_mob_},
    };
    size_t pos = outlink2.find_first_of(u'/');
    if (pos == std::string::npos) {
      std::abort();
    }
    auto first = outlink2.substr(0, pos);
    auto second = outlink2.substr(pos + 1);
    if (first == u"UI") {
      // UI 的 outlink 也按 UI.img 优先、原 UI.wz 兜底的规则解析。
      node = ui_ != nullptr ? ui_->find(second) : nullptr;
    } else if (first == u"Character") {
      // Character 的 outlink 走同一套 sdlMS.wz 覆盖 + 原 WZ 兜底。
      node = character_ != nullptr ? character_->find(second) : nullptr;
    } else {
      node = root_map.at(first)->find(second);
    }
  }
  return node;
}

SDL_Texture* WzResource::LoadTexture(wz::Node* node) {
  if (node == nullptr) {
    return nullptr;
  }
  if (!texture_cache_.contains(node)) {
    auto real_node = LoadRealNodeTexture(node);
    auto texture = LoadNodeTexture(real_node);
    texture_cache_[node] = texture;
  }
  return texture_cache_.at(node);
}

// 跟完 _inlink / _outlink / UOL 之后还剩一块真的有像素的画布吗。
// 1x1（含 0 宽高）的画布是资源转换时给「没有图」的槽位留的占位，
// 直接画出来就是一块空白，调用方据此把这种商品挡在门外。
bool WzResource::HasCanvasArt(wz::Node* node) {
  if (node == nullptr) {
    return false;
  }
  auto* real = LoadRealNodeTexture(node);
  if (real == nullptr || real->type != wz::Type::Canvas) {
    return false;
  }
  auto canvas = static_cast<wz::Property<wz::WzCanvas>*>(real)->get();
  return canvas.width > 1 && canvas.height > 1;
}

SDL_Texture* WzResource::LoadTextureAlphaSquared(wz::Node* node) {
  if (node == nullptr) {
    return nullptr;
  }
  if (auto it = alpha_squared_cache_.find(node);
      it != alpha_squared_cache_.end()) {
    return it->second;
  }
  alpha_squared_cache_[node] = nullptr;
  auto* real = LoadRealNodeTexture(node);
  if (real == nullptr || real->type != wz::Type::Canvas) {
    return nullptr;
  }
  auto* canvas = static_cast<wz::Property<wz::WzCanvas>*>(real);
  const auto info = canvas->get();
  auto pixel = canvas->get_raw_data();
  const int format = info.format + info.format2;
  SDL_Texture* texture = nullptr;
  if (format == 1 &&
      pixel.size() >= static_cast<size_t>(info.width) * info.height * 2) {
    // ARGB4444：alpha 是每个 16 位像素的高 4 位。
    for (size_t i = 0; i + 1 < pixel.size(); i += 2) {
      uint16_t value = static_cast<uint16_t>(pixel[i] | (pixel[i + 1] << 8));
      uint16_t alpha = static_cast<uint16_t>((value >> 12) & 0x0F);
      alpha = static_cast<uint16_t>((alpha * alpha + 7) / 15);
      value = static_cast<uint16_t>((value & 0x0FFF) | (alpha << 12));
      pixel[i] = static_cast<uint8_t>(value & 0xFF);
      pixel[i + 1] = static_cast<uint8_t>(value >> 8);
    }
    texture =
        SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_ARGB4444,
                          SDL_TEXTUREACCESS_STATIC, info.width, info.height);
    if (texture != nullptr) {
      SDL_UpdateTexture(texture, nullptr, pixel.data(), info.width * 2);
    }
  } else if (format == 2 && pixel.size() >= static_cast<size_t>(info.width) *
                                                info.height * 4) {
    // ARGB8888（小端内存序 B,G,R,A）。
    for (size_t i = 3; i < pixel.size(); i += 4) {
      const uint32_t alpha = pixel[i];
      pixel[i] = static_cast<uint8_t>((alpha * alpha) / 255);
    }
    texture =
        SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_ARGB8888,
                          SDL_TEXTUREACCESS_STATIC, info.width, info.height);
    if (texture != nullptr) {
      SDL_UpdateTexture(texture, nullptr, pixel.data(), info.width * 4);
    }
  }
  alpha_squared_cache_[node] = texture;
  return texture;
}

SDL_FPoint WzResource::LoadFpoint(wz::Node* node) {
  if (node == nullptr) {
    return SDL_FPoint{0.0f, 0.0f};
  }
  if (node->type == wz::Type::UOL) {
    node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
  }
  if (node == nullptr || node->type != wz::Type::Vector2D) {
    return SDL_FPoint{0.0f, 0.0f};
  }
  auto v = static_cast<wz::Property<wz::WzVec2D>*>(node)->get();
  return SDL_FPoint{static_cast<float>(v.x), static_cast<float>(v.y)};
}

void WzResource::SetLanguage(WzLanguage language) {
  language_ = language;
}

WzLanguage WzResource::GetLanguage() {
  return language_;
}

wz::Node* WzResource::LoadMSNode(const std::u16string& key) {
  if (ms_ == nullptr) {
    return nullptr;
  }
  const auto* image_name =
      language_ == WzLanguage::kEnglish ? u"String_en.img/" : u"String_cn.img/";
  auto* node = ms_->get_root()->find(std::u16string(image_name) + key);
  // 兼容尚未迁移到双语 IMG 的旧键。
  if (node == nullptr) {
    node = ms_->get_root()->find(u"String.img/" + key);
  }
  return node;
}

std::u16string WzResource::LoadMSString(const std::u16string& key,
                                        const std::u16string& fallback) {
  auto* node = LoadMSNode(key);
  if (node == nullptr) {
    return fallback;
  }
  if (node->type == wz::Type::UOL) {
    node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
  }
  if (node == nullptr || node->type != wz::Type::String) {
    return fallback;
  }
  return static_cast<wz::Property<std::u16string>*>(node)->get();
}

}  // namespace sdlms
