#include "src/client/system/ui/craft_ui_system.h"

#include "src/client/game/game_effect.h"
#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/craft_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <flat_map>
#include <format>
#include <string>
#include <vector>

namespace sdlms {

namespace {

constexpr float kRecipeX = 9.0f;
constexpr float kRecipeY = 124.0f;
constexpr float kRecipeW = 160.0f;
constexpr float kRecipeH = 34.0f;
constexpr float kRecipeScroll =
    269.0f;  // UI/Crafting.img/scroll:recipeScroll/length
constexpr float kRecipeSpan = 235.0f;  // kRecipeScroll - kRecipeH
constexpr float kRecipeRows = 7.0f;

std::u16string Num(uint32_t n) {
  auto s = std::to_string(n);
  return {s.begin(), s.end()};
}

SDL_Texture* GrayIcon(SDL_Texture* source) {
  if (source == nullptr) {
    return nullptr;
  }
  static std::flat_map<SDL_Texture*, SDL_Texture*> cache;
  if (auto it = cache.find(source); it != cache.end()) {
    return it->second;
  }

  float fw = 0;
  float fh = 0;
  if (!SDL_GetTextureSize(source, &fw, &fh)) {
    return source;
  }
  const int w = static_cast<int>(fw);
  const int h = static_cast<int>(fh);
  if (w <= 0 || h <= 0) {
    return source;
  }

  SDL_Texture* target =
      SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_ARGB8888,
                        SDL_TEXTUREACCESS_TARGET, w, h);
  if (target == nullptr) {
    return source;
  }
  SDL_SetRenderTarget(Window::renderer_, target);
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 0);
  SDL_RenderClear(Window::renderer_);
  Window::Render(source, nullptr, nullptr);
  SDL_Surface* raw = SDL_RenderReadPixels(Window::renderer_, nullptr);
  SDL_SetRenderTarget(Window::renderer_, nullptr);
  SDL_DestroyTexture(target);
  if (raw == nullptr) {
    return source;
  }

  SDL_Surface* surface = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888);
  SDL_DestroySurface(raw);
  if (surface == nullptr) {
    return source;
  }
  SDL_LockSurface(surface);
  auto* pixels = static_cast<uint32_t*>(surface->pixels);
  const int pitch = surface->pitch / static_cast<int>(sizeof(uint32_t));
  for (int y = 0; y < surface->h; ++y) {
    for (int x = 0; x < surface->w; ++x) {
      uint32_t& p = pixels[y * pitch + x];
      const uint32_t a = p & 0xff000000u;
      const uint32_t r = (p >> 16) & 0xffu;
      const uint32_t g = (p >> 8) & 0xffu;
      const uint32_t b = p & 0xffu;
      const uint32_t gray = (r * 77 + g * 150 + b * 29) >> 8;
      p = a | (gray << 16) | (gray << 8) | gray;
    }
  }
  SDL_UnlockSurface(surface);

  SDL_Texture* result =
      SDL_CreateTextureFromSurface(Window::renderer_, surface);
  SDL_DestroySurface(surface);
  if (result == nullptr) {
    return source;
  }
  cache[source] = result;
  return result;
}
std::u16string ItemId(uint32_t id) {
  auto s = std::format("{:08d}", id);
  return {s.begin(), s.end()};
}

SDL_Texture* ItemIcon(uint32_t id, std::u16string& name, uint32_t& have) {
  auto sid = ItemId(id);
  have = PackageGameInstance::LoadItemNum(sid);
  if (ItemGameInstance::CheckItem(sid)) {
    auto* info = ItemGameInstance::LoadItemInfo(sid, 0);
    name = ItemGameInstance::LoadItemText(sid, u"name");
    return info == nullptr ? nullptr
                           : WzResource::LoadTexture(info->get_child(u"icon"));
  }
  auto* info = EquipGameInstance::LoadEquipInfo(sid);
  name = EquipGameInstance::LoadEquipName(sid);
  return info == nullptr ? nullptr
                         : WzResource::LoadTexture(info->get_child(u"icon"));
}

void Text(const std::u16string& s, float x, float y, int size = 12,
          uint8_t r = 0, uint8_t g = 0, uint8_t b = 0, bool bold = false) {
  Freetype::LoadSize(size);
  Freetype::LoadBold(bold);
  Freetype::LoadColor(r, g, b, 255);
  Freetype::DrawLine(s, x, y);
}

// maplegd Crafting：职业对应的技能 id = 92000000 + 10000 × 职业下标
// （Smithing 92000000 / Weaponcrafting 92010000 / … / Arcforge 92050000）。
uint32_t CraftSkillId(uint8_t tab) {
  return 92000000u + 10000u * static_cast<uint32_t>(tab);
}

// 专业名/工具名读
// sdlMS.wz（craft/cat/<n>、craft/tool/<n>），数组首次使用时读取。
std::u16string CraftCategoryName(uint8_t tab) {
  static const std::array<std::u16string, 6> names = {
      WzResource::LoadMSString(u"craft/cat/0", u"Smithing"),
      WzResource::LoadMSString(u"craft/cat/1", u"Weaponcrafting"),
      WzResource::LoadMSString(u"craft/cat/2", u"Tailoring"),
      WzResource::LoadMSString(u"craft/cat/3", u"Woodcrafting"),
      WzResource::LoadMSString(u"craft/cat/4", u"Leatherworking"),
      WzResource::LoadMSString(u"craft/cat/5", u"Arcanforge")};
  return names[std::min<size_t>(tab, names.size() - 1)];
}

std::u16string CraftToolName(uint8_t tab) {
  static const std::array<std::u16string, 6> names = {
      WzResource::LoadMSString(u"craft/tool/0", u"Forge"),
      WzResource::LoadMSString(u"craft/tool/1", u"Forge"),
      WzResource::LoadMSString(u"craft/tool/2", u"Tailor Bench"),
      WzResource::LoadMSString(u"craft/tool/3", u"Saw"),
      WzResource::LoadMSString(u"craft/tool/4", u"Tanning Rack"),
      WzResource::LoadMSString(u"craft/tool/5", u"Arcane Station")};
  return names[std::min<size_t>(tab, names.size() - 1)];
}

std::u16string CraftHint(uint8_t tab) {
  if (tab == 5) {
    return WzResource::LoadMSString(
        u"craft/t3",
        u"You can craft them near the Arcane Station in Ellinia and "
        u"Sleepywood.");
  }
  return WzResource::LoadMSString(
      u"craft/t4", u"Craft items using the materials in your inventory");
}

float ButtonW(wz::Node* node) {
  auto* texture = WzResource::LoadTexture(node->find(u"normal/0"));
  return texture == nullptr ? 60.0f : static_cast<float>(texture->w);
}

float ButtonH(wz::Node* node) {
  auto* texture = WzResource::LoadTexture(node->find(u"normal/0"));
  return texture == nullptr ? 18.0f : static_cast<float>(texture->h);
}

// 制作循环音效（maplegd SOUNDS：Crafting<Profession>，Arcforge 在资源里
// 拼作 CraftingArchforge）。
constexpr std::array<const char16_t*, 6> kCraftSounds = {
    u"Game.img/CraftingSmithing", u"Game.img/CraftingWeaponcrafting",
    u"Game.img/CraftingTailoring", u"Game.img/CraftingWoodcrafting",
    u"Game.img/CraftingLeatherworking", u"Game.img/CraftingArchforge"};

// 音效时长（毫秒）：maplegd 用音频长度决定制作音效的重播间隔，
// 拿不到长度时返回 0（调用方按 500ms 下限处理）。
uint64_t SoundLengthMs(const std::u16string& path) {
  const auto& cache = AudioGameInstance::LoadCache(path);
  const int sample_bytes = SDL_AUDIO_BITSIZE(cache.spec.format) / 8;
  const int frame_bytes = sample_bytes * std::max(1, cache.spec.channels);
  if (cache.data.empty() || cache.spec.freq <= 0 || frame_bytes <= 0) {
    return 0;
  }
  const uint64_t frames = cache.data.size() / static_cast<size_t>(frame_bytes);
  return frames * 1000 / static_cast<uint64_t>(cache.spec.freq);
}

}  // namespace

SDL_FPoint CraftUiSystem::LoadWh() {
  return {545, 409};
}

void CraftUiSystem::RenderBackgrnd() {
  static auto texture =
      WzResource::LoadTexture(WzResource::ui_->find(u"Crafting.img/backgrnd"));
  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(texture->w),
                     static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &pos_rect);
}

std::vector<CraftGameInstance::CraftRecipe> CraftUiSystem::LoadRecipes() {
  static bool recipe_loaded = false;
  if (!recipe_loaded) {
    CraftGameInstance::InitRecipe();
    recipe_loaded = true;
  }
  const uint32_t skill_id = CraftSkillId(selected_tab_);
  auto recipes = CraftGameInstance::LoadSkillRecipes(skill_id);
  if (recipes.empty()) {
    for (const auto& r : CraftGameInstance::recipes_) {
      if (static_cast<uint8_t>(r.type) == selected_tab_) {
        recipes.push_back(r);
      }
    }
  }
  // 按制作等级要求从低到高排序，同等级保持 WZ 原顺序。
  std::ranges::stable_sort(
      recipes, [](const auto& a, const auto& b) { return a.level < b.level; });
  return recipes;
}

bool CraftUiSystem::LoadRecipeItem(uint32_t item_id, SDL_Texture*& texture,
                                   std::u16string& name, uint32_t& have) {
  texture = ItemIcon(item_id, name, have);
  return texture != nullptr;
}

void CraftUiSystem::RenderLevel() {
  auto& craft = CraftGameInstance::datas_[selected_tab_];
  const int level = std::max(1, static_cast<int>(craft.level));
  // maplegd get_progress：进度 = 经验 / 该等级升下一级所需经验；满级(9) 没有
  // 下一级(needed=0)时按 100%。以前这里除以固定 100，1 级需要 50 经验时会显示
  // 50% 而不是 100%。
  const uint32_t needed =
      CraftGameInstance::GetExpNeeded(static_cast<uint8_t>(level));
  const float ratio =
      needed > 0 ? std::clamp(static_cast<float>(craft.exp) /
                                  static_cast<float>(needed),
                              0.0f, 1.0f)
                 : 1.0f;

  static auto gauge0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/gaugeBar:skill/0"));
  static auto gauge1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/gaugeBar:skill/1"));
  static auto gauge2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/gaugeBar:skill/2"));
  const int gx = static_cast<int>(pos_.x) + 107;
  const int gy = static_cast<int>(pos_.y) + 60;
  constexpr int kLevelBarW = 422;
  if (ratio > 0.0f && gauge0 != nullptr && gauge2 != nullptr) {
    const int fill_w = static_cast<int>(std::lround(kLevelBarW * ratio));
    const int left_w = gauge0->w;
    const int right_w = gauge2->w;

    const int draw_left = std::min(fill_w, left_w);
    if (draw_left > 0) {
      SDL_FRect src{0, 0, static_cast<float>(draw_left),
                    static_cast<float>(gauge0->h)};
      SDL_FRect dst{static_cast<float>(gx), static_cast<float>(gy),
                    static_cast<float>(draw_left),
                    static_cast<float>(gauge0->h)};
      Window::Render(gauge0, &src, &dst);
    }

    if (fill_w > left_w) {
      const int right_x = fill_w - right_w;
      const int middle_w = std::max(0, right_x - left_w);
      if (middle_w > 0 && gauge1 != nullptr) {
        SDL_FRect middle{static_cast<float>(gx + left_w),
                         static_cast<float>(gy),
                         static_cast<float>(middle_w),
                         static_cast<float>(gauge1->h)};
        Window::RenderTiled(gauge1, nullptr, 1,
                               &middle);
      }
      if (right_x >= left_w) {
        SDL_FRect dst{static_cast<float>(gx + right_x),
                      static_cast<float>(gy),
                      static_cast<float>(right_w),
                      static_cast<float>(gauge2->h)};
        Window::Render(gauge2, nullptr, &dst);
      }
    }
  }
  Text(WzResource::LoadMSString(u"statLevelUpper") + u" " + Num(level),
       pos_.x + 44, pos_.y + 58, 12);
  auto pct = std::format("{:.2f}%", ratio * 100.0f);
  Text({pct.begin(), pct.end()}, pos_.x + 295, pos_.y + 58, 12);
}

void CraftUiSystem::RenderCategory() {
  static const std::array<const char16_t*, 6> icons = {
      u"smithing",     u"weaponcrafting", u"tailoring",
      u"woodcrafting", u"leatherworking", u"arcforge"};
  SDL_Texture* texture = nullptr;
  if (selected_tab_ == 5) {
    // Arcanforge 等级图标使用 UI/_Canvas 下的原始素材。
    if (auto* node =
            WzResource::ui_->find(u"_Canvas/Crafting.img/Icon/arcforge");
        node != nullptr) {
      texture = WzResource::LoadTexture(node);
    }
  }
  if (texture == nullptr) {
    auto* node = WzResource::ui_->find(std::u16string(u"Crafting.img/Icon/") +
                                       icons[selected_tab_]);
    if (node != nullptr) {
      texture = WzResource::LoadTexture(node);
    }
  }
  if (texture != nullptr) {
    SDL_FRect rect{pos_.x + 19, pos_.y + 57, static_cast<float>(texture->w),
                   static_cast<float>(texture->h)};
    Window::Render(texture, nullptr, &rect);
  }
  Text(CraftHint(selected_tab_), pos_.x + 15, pos_.y + 88, 12, 64, 64, 64);
}

void CraftUiSystem::RenderApprenticePage() {
  // 对齐 maplegd crafting_window.gd::_update_apprentice_page：
  //   Crafting.img/Notice/0/0 是真实封面（stub 画布 + _outlink 指向
  //   UI/_Canvas，533x344，origin = (-6,-52)）；画布左上角 = -origin，
  //   封面中心 = -origin + size/2；
  //   师傅 stand 首帧的脚（canvas origin）落在封面中心；
  //   两行 Arial 12 黑字按封面宽度居中，行距 15px。
  if (selected_tab_ >= 6) {
    return;
  }
  static wz::Node* cover_node =
      WzResource::ui_->find(u"Crafting.img/Notice/0/0");
  static auto cover_texture = WzResource::LoadTexture(cover_node);
  if (cover_texture == nullptr) {
    // maplegd：取不到封面时整页不显示。
    return;
  }
  const auto cover_origin =
      WzResource::LoadFpoint(cover_node->get_child(u"origin"));
  const float cover_w = static_cast<float>(cover_texture->w);
  const float cover_h = static_cast<float>(cover_texture->h);
  // 画布左上角 = pos_ - origin；中心 = 左上角 + size/2。
  const float cover_x = pos_.x - cover_origin.x;
  const float cover_y = pos_.y - cover_origin.y;
  const float cx = cover_x + cover_w / 2.0f;
  const float cy = cover_y + cover_h / 2.0f;
  SDL_FRect cover_rect{cover_x, cover_y, cover_w, cover_h};
  Window::Render(cover_texture, nullptr, &cover_rect);

  // maplegd MASTERS / MASTER_TOWNS / Crafting.PROFESSION_NAMES。
  // 师傅名、城镇名、专业名都读 sdlMS.wz，数组首次使用时读取。
  static const std::array<const char16_t*, 6> master_ids = {
      u"0000504", u"0000503", u"0000303", u"0000208", u"0000401", u"0000602"};
  static const std::array<std::u16string, 6> master_names = {
      WzResource::LoadMSString(u"craft/master/0", u"Silas Irons"),
      WzResource::LoadMSString(u"craft/master/1", u"Mr. Thunder"),
      WzResource::LoadMSString(u"craft/master/2", u"Francois"),
      WzResource::LoadMSString(u"craft/master/3", u"Vicious"),
      WzResource::LoadMSString(u"craft/master/4", u"JM From tha Streetz"),
      WzResource::LoadMSString(u"craft/master/5", u"Chrishama")};
  static const std::array<std::u16string, 6> towns = {
      WzResource::LoadMSString(u"craft/town/0", u"Perion"),
      WzResource::LoadMSString(u"craft/town/1", u"Perion"),
      WzResource::LoadMSString(u"craft/town/2", u"Ellinia"),
      WzResource::LoadMSString(u"craft/town/3", u"Henesys"),
      WzResource::LoadMSString(u"craft/town/4", u"Kerning City"),
      WzResource::LoadMSString(u"craft/town/5", u"Sleepywood")};
  static const std::array<std::u16string, 6> professions = {
      WzResource::LoadMSString(u"craft/prof/0", u"Smithing"),
      WzResource::LoadMSString(u"craft/prof/1", u"Weaponcrafting"),
      WzResource::LoadMSString(u"craft/prof/2", u"Tailoring"),
      WzResource::LoadMSString(u"craft/prof/3", u"Woodcrafting"),
      WzResource::LoadMSString(u"craft/prof/4", u"Leatherworking"),
      WzResource::LoadMSString(u"craft/prof/5", u"Arcforge")};

  // 师傅立绘：stand 首帧，脚（帧的 canvas origin）踩在封面中心。
  // NPC img 名是 7 位 id + ".img"（Npc.wz 根节点名形如 0000504.img）。
  auto* npc_node = WzResource::npc_->find(
      std::u16string(master_ids[selected_tab_]) + u".img");
  if (npc_node != nullptr) {
    auto* stand_node = npc_node->get_child(u"stand");
    auto* frame0 = stand_node != nullptr ? stand_node->get_child(u"0") : nullptr;
    if (frame0 != nullptr) {
      auto* texture = WzResource::LoadTexture(frame0);
      if (texture != nullptr) {
        const auto origin =
            WzResource::LoadFpoint(frame0->get_child(u"origin"));
        SDL_FRect rect{cx - origin.x, cy - origin.y,
                       static_cast<float>(texture->w),
                       static_cast<float>(texture->h)};
        Window::Render(texture, nullptr, &rect);
      }
    }
  }

  // SP 6035 / 6034：招募文案 + 等级提示，两行以封面宽度居中。
  const std::array<std::u16string, 2> lines = {
      master_names[selected_tab_] +
          WzResource::LoadMSString(u"craft/in", u" in ") +
          towns[selected_tab_] +
          WzResource::LoadMSString(u"craft/t9",
                                   u" is looking for an apprentice to teach ") +
          professions[selected_tab_] +
          WzResource::LoadMSString(u"craft/sentenceEnd", u"."),
      WzResource::LoadMSString(
          u"craft/t10",
          u"It seems you'll need to be at least level 10 to become his "
          u"apprentice.")};
  Freetype::LoadSize(12);
  Freetype::LoadBold(false);
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto w = static_cast<float>(Freetype::LoadW(lines[i]));
    Text(lines[i], cover_x + std::floor((cover_w - w) / 2.0f),
         cy + 15.0f * i, 12, 0, 0, 0);
  }
}

void CraftUiSystem::RenderRecipes() {
  // 未学习该职业时显示学徒封面，不显示配方列表。
  const uint32_t skill_id = CraftSkillId(selected_tab_);
  if (!JobSkillGameInstance::skill_point_.contains(skill_id)) {
    RenderApprenticePage();
    return;
  }
  const auto recipes = LoadRecipes();
  const auto start = std::min<uint32_t>(recipe_scroll_, recipes.size());
  const auto rows = static_cast<uint32_t>(kRecipeRows);
  const auto end = std::min<uint32_t>(start + rows, recipes.size());

  static auto enabled = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/ItemEntry/enabled"));
  static auto selected = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/ItemEntry/selected"));
  static auto disabled = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/ItemEntry/disabled"));
  static auto unlock = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/Icon/unlock"));

  hover_recipe_ = std::nullopt;
  for (uint32_t i = start; i < end; ++i) {
    const auto row = i - start;
    const int x = pos_.x + kRecipeX;
    const int y =
        pos_.y + kRecipeY + static_cast<float>(static_cast<int>(row) * 235 / 6);
    auto& recipe = recipes[i];
    auto* bg = (i == selected_recipe_) ? selected : enabled;
    const int craft_level =
        std::max(1, (int)CraftGameInstance::datas_[selected_tab_].level);
    if (recipe.level > craft_level) {
      bg = disabled;
    }
    if (bg != nullptr) {
      SDL_FRect r{static_cast<float>(x), static_cast<float>(y), (float)bg->w,
                  (float)bg->h};
      Window::Render(bg, nullptr, &r);
    }
    std::u16string name;
    uint32_t have = 0;
    SDL_Texture* icon = nullptr;
    LoadRecipeItem(recipe.result.item, icon, name, have);
    const bool locked = recipe.level > craft_level;
    const int icon_w = icon != nullptr ? icon->w : 0;
    const int icon_h = icon != nullptr ? icon->h : 0;
    const int icon_x = static_cast<int>(x) + (34 - icon_w) / 2;
    const int icon_y = static_cast<int>(y) + (34 - icon_h) / 2;
    SDL_FRect list_icon{static_cast<float>(icon_x), static_cast<float>(icon_y),
                        static_cast<float>(icon_w), static_cast<float>(icon_h)};
    if (icon != nullptr) {
      SDL_Texture* draw_icon = locked ? GrayIcon(icon) : icon;
      Window::Render(draw_icon, nullptr, &list_icon);
    }
    if (locked && unlock != nullptr) {
      // 锁以配方格子左上角为基准。
      SDL_FRect lr{static_cast<float>(x), static_cast<float>(y),
                   static_cast<float>(unlock->w),
                   static_cast<float>(unlock->h)};
      Window::Render(unlock, nullptr, &lr);
    }
    // maplegd：配方名按像素宽度裁剪（ENTRY_SIZE.x - name_x - 4 = 114），
    // 超出用 "..." 代替；按字符数截断在中文/长名时会顶出格子。
    Freetype::LoadSize(12);
    constexpr float kRecipeNameW = 114.0f;
    if (static_cast<float>(Freetype::LoadW(name)) > kRecipeNameW) {
      while (!name.empty() && static_cast<float>(Freetype::LoadW(name + u"...")) >
                                  kRecipeNameW) {
        name.pop_back();
      }
      name += u"...";
    }
    Text(name, static_cast<float>(static_cast<int>(x) + 42),
         static_cast<float>(static_cast<int>(y) + 1), 12);
    Text(WzResource::LoadMSString(u"statLevelUpper") + u" " + Num(recipe.level),
         static_cast<float>(static_cast<int>(x) + 42),
         static_cast<float>(static_cast<int>(y) + 19), 12, 80, 80, 80);
    SDL_FRect hit{static_cast<float>(x), static_cast<float>(y), kRecipeW,
                  kRecipeH};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &hit)) {
      hover_recipe_ = i;
    }
  }
}

void CraftUiSystem::RenderDetail() {
  hover_ingredient_ = std::nullopt;
  const auto recipes = LoadRecipes();
  if (recipes.empty() || selected_recipe_ >= recipes.size()) {
    return;
  }
  const auto& recipe = recipes[selected_recipe_];
  const int craft_level = std::max(
      1, static_cast<int>(CraftGameInstance::datas_[selected_tab_].level));
  if (recipe.level > craft_level) {
    return;
  }
  std::u16string result_name;
  uint32_t have = 0;
  SDL_Texture* result_icon = nullptr;
  LoadRecipeItem(recipe.result.item, result_icon, result_name, have);

  if (result_icon != nullptr) {
    // resultIcon 是图标中心点，按中心居中绘制。
    const int center_x = static_cast<int>(pos_.x) + 218;
    const int center_y = static_cast<int>(pos_.y) + 132;
    const int icon_x = center_x + (34 - result_icon->w) / 2;
    const int icon_y = center_y + (34 - result_icon->h) / 2;
    SDL_FRect r{static_cast<float>(icon_x), static_cast<float>(icon_y),
                static_cast<float>(result_icon->w),
                static_cast<float>(result_icon->h)};
    Window::Render(result_icon, nullptr, &r);
    PackageUiSystem::RenderNumber(recipe.result.count,
                                  static_cast<int>(pos_.x) + 218,
                                  static_cast<int>(pos_.y) + 156);
  }
  Text(result_name, pos_.x + 268, pos_.y + 131, 14, 255, 255, 255, true);
  Text(WzResource::LoadMSString(u"craft/t11", u"Craft ") +
           Num(recipe.result.count) + u" " + result_name,
       pos_.x + 268, pos_.y + 150, 12, 225, 225, 225);

  Text(CraftToolName(selected_tab_), pos_.x + 207, pos_.y + 210, 12);

  constexpr float kCellX = 205.0f;
  constexpr float kCellY = 260.0f;
  constexpr float kCellW = 165.0f;
  constexpr float kCellH = 38.0f;
  static auto cell_empty = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/ItemEntry/empty"));
  static auto cell_enabled = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/ItemEntry/enabled"));
  const int filled_slots =
      std::min<int>(static_cast<int>(recipe.ingredients.size()) + 1, 6);
  for (int s = 0; s < 6; ++s) {
    const int x = pos_.x + kCellX + (s % 2) * kCellW + 3;
    const int y = pos_.y + kCellY + (s / 2) * kCellH + 2;
    auto* texture = s < filled_slots ? cell_enabled : cell_empty;
    if (texture != nullptr) {
      SDL_FRect dst{static_cast<float>(x), static_cast<float>(y),
                    static_cast<float>(texture->w),
                    static_cast<float>(texture->h)};
      Window::Render(texture, nullptr, &dst);
    }
  }
  int slot = 0;
  auto draw_slot = [&](uint32_t item_id, uint32_t own, uint32_t need,
                       const std::u16string& label) {
    const float x = pos_.x + kCellX + (slot % 2) * kCellW;
    const float y = pos_.y + kCellY + (slot / 2) * kCellH;
    std::u16string name;
    uint32_t item_have = 0;
    SDL_Texture* icon = nullptr;
    if (item_id == 0) {
      static auto meso_icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"Crafting.img/Icon/meso"));
      icon = meso_icon;
      name = u"mesos";
    } else {
      LoadRecipeItem(item_id, icon, name, item_have);
    }
    SDL_FRect cell{x + 3, y + 2, 160, 34};
    if (item_id != 0 && SDL_PointInRectFloat(&Window::mouse_pos_, &cell)) {
      hover_ingredient_ = item_id;
    }
    if (icon != nullptr) {
      const int icon_x = static_cast<int>(x) + 3 + (34 - icon->w) / 2;
      const int icon_y = static_cast<int>(y) + 2 + (34 - icon->h) / 2;
      SDL_FRect ir{static_cast<float>(icon_x), static_cast<float>(icon_y),
                   static_cast<float>(icon->w), static_cast<float>(icon->h)};
      if (item_id == 0) {
        // 金币阴影使用 UI/_Canvas/Item.img/canvas:shadow 原始素材。
        static auto shadow_texture = WzResource::LoadTexture(
            WzResource::ui_->find(u"_Canvas/Item.img/canvas:shadow"));
        if (shadow_texture != nullptr) {
          const int shadow_x = icon_x + (icon->w - shadow_texture->w) / 2;
          const int shadow_y = icon_y + icon->h - shadow_texture->h + 2;
          SDL_FRect shadow{static_cast<float>(shadow_x),
                           static_cast<float>(shadow_y),
                           static_cast<float>(shadow_texture->w),
                           static_cast<float>(shadow_texture->h)};
          Window::Render(shadow_texture, nullptr,
                            &shadow);
        }
      }
      Window::Render(icon, nullptr, &ir);
    }
    const bool enough = own >= need;
    Text(label.empty() ? name : label,
         static_cast<float>(static_cast<int>(x) + 44),
         static_cast<float>(static_cast<int>(y) + 2), 12, enough ? 0 : 200, 0,
         0);
    Text(Num(own) + u"/" + Num(need),
         static_cast<float>(static_cast<int>(x) + 44),
         static_cast<float>(static_cast<int>(y) + 20), 12, enough ? 0 : 200, 0,
         0);
    ++slot;
  };

  // The detail panel has to use the same multiplier as CheckCraft()/Run(),
  // otherwise it says "5/5 enough" while crafting 10.
  const uint32_t craft_mult = std::max<uint32_t>(1, craft_count_);
  for (const auto& ing : recipe.ingredients) {
    const uint32_t own = PackageGameInstance::LoadItemNum(ItemId(ing.item));
    draw_slot(ing.item, own, ing.count * craft_mult, u"");
    if (slot >= 6) {
      break;
    }
  }
  if (slot < 6) {
    draw_slot(0, static_cast<uint32_t>(PackageGameInstance::meso_),
              recipe.meso * craft_mult, u"mesos");
  }

  // ADDITIVE 空槽
  static auto additive_empty = WzResource::LoadTexture(
      WzResource::ui_->find(u"Crafting.img/ItemEntry/empty"));
  if (additive_empty != nullptr) {
    SDL_FRect dst{pos_.x + 371, pos_.y + 197,
                  static_cast<float>(additive_empty->w),
                  static_cast<float>(additive_empty->h)};
    Window::Render(additive_empty, nullptr, &dst);
  }
}
void CraftUiSystem::RenderBottom() {
  SDL_FPoint count_box{pos_.x + 369, pos_.y + 378};
  // maplegd：制作中数量框显示"还剩几件"（总数 − 已完成），结束后回到输入值。
  const uint32_t shown =
      pending_craft_.has_value() ? pending_craft_->remaining : craft_count_;
  Text(Num(shown), count_box.x, count_box.y, 12);

  static auto check_unchecked =
      WzResource::LoadTexture(WzResource::ui_->find(u"Basic.img/CheckBox/0/0"));
  static auto check_checked =
      WzResource::LoadTexture(WzResource::ui_->find(u"Basic.img/CheckBox/0/1"));
  auto* check_texture = additive_checked_ ? check_checked : check_unchecked;
  if (check_texture != nullptr) {
    SDL_FRect check{pos_.x + 368, pos_.y + 178,
                    static_cast<float>(check_texture->w),
                    static_cast<float>(check_texture->h)};
    Window::Render(check_texture, nullptr, &check);
  }
}
void CraftUiSystem::RenderTooltip() {
  const float mouse_x =
      static_cast<float>(static_cast<int>(Window::mouse_pos_.x));
  const float mouse_y =
      static_cast<float>(static_cast<int>(Window::mouse_pos_.y));
  // maplegd crafting_window.gd::_update_tool_tip：
  //   1) 悬停等级条（未满级）→ 提示升级所需人物等级；
  //   2) 悬停未解锁配方 → 提示该配方要求的职业等级。
  // 这两条命中时不再显示物品 tooltip。
  if (selected_tab_ < 6) {
    const int level = std::max(
        1, static_cast<int>(CraftGameInstance::datas_[selected_tab_].level));
    const SDL_FRect gauge_rect{pos_.x + 107.0f, pos_.y + 60.0f, 422.0f, 12.0f};
    if (level >= 1 && level < CraftGameInstance::kMaxCraftLevel &&
        SDL_PointInRectFloat(&Window::mouse_pos_, &gauge_rect)) {
      const auto text =
          WzResource::LoadMSString(u"craft/t12", u"To level up ") +
          CraftCategoryName(selected_tab_) +
          WzResource::LoadMSString(u"craft/t13",
                                   u" further, your character must be level ") +
          Num(static_cast<uint32_t>(5 * (level + 1))) +
          WzResource::LoadMSString(u"craft/sentenceEnd", u".");
      TooltipUiSystem::RenderStr(text, mouse_x + 15, mouse_y + 15);
      return;
    }
    if (hover_recipe_.has_value()) {
      const auto recipes = LoadRecipes();
      if (*hover_recipe_ < recipes.size() &&
          recipes[*hover_recipe_].level > level) {
        const auto text =
            CraftCategoryName(selected_tab_) +
            WzResource::LoadMSString(u"craft/t14", u" Level ") +
            Num(recipes[*hover_recipe_].level) +
            WzResource::LoadMSString(u"craft/t15",
                                     u" or higher is required to craft.");
        TooltipUiSystem::RenderStr(text, mouse_x + 15, mouse_y + 15);
        return;
      }
    }
  }
  if (hover_ingredient_.has_value()) {
    const auto item_id = ItemId(*hover_ingredient_);
    if (ItemGameInstance::CheckItem(item_id)) {
      auto item = ItemGameInstance::LoadItem(item_id, 1);
      TooltipUiSystem::RenderItem(*item, mouse_x + 15, mouse_y + 15);
    } else {
      GameEquipItem equip;
      equip.id = item_id;
      equip.type = ItemEnum::kEquip;
      TooltipUiSystem::RenderEquip(equip, mouse_x + 15, mouse_y + 15);
    }
    return;
  }
  if (!hover_recipe_.has_value()) {
    return;
  }
  const auto recipes = LoadRecipes();
  if (*hover_recipe_ >= recipes.size()) {
    return;
  }
  auto item_id = ItemId(recipes[*hover_recipe_].result.item);
  if (ItemGameInstance::CheckItem(item_id)) {
    auto item = ItemGameInstance::LoadItem(item_id, 1);
    TooltipUiSystem::RenderItem(*item, mouse_x + 15, mouse_y + 15);
  } else {
    GameEquipItem equip;
    equip.id = item_id;
    equip.type = ItemEnum::kEquip;
    TooltipUiSystem::RenderEquip(equip, mouse_x + 15, mouse_y + 15);
  }
}

// maplegd crafting_client.gd::_check：客户端检查顺序
// 材料 → 追加材料 → 金币 → 背包空间 → 技能等级 →（最后）工具距离。
CraftUiSystem::CraftCheck CraftUiSystem::CheckCraft(
    const CraftGameInstance::CraftRecipe& recipe, uint32_t count) {
  const uint32_t wanted = std::max<uint32_t>(count, 1);
  for (const auto& ing : recipe.ingredients) {
    if (PackageGameInstance::LoadItemNum(ItemId(ing.item)) <
        static_cast<uint32_t>(ing.count) * wanted) {
      return CraftCheck::kMaterials;
    }
  }
  // 勾选"追加材料"时才要求催化剂够数量。
  if (additive_checked_ && recipe.additive != 0 &&
      PackageGameInstance::LoadItemNum(ItemId(recipe.additive)) <
          static_cast<uint32_t>(recipe.additiveCount) * wanted) {
    return CraftCheck::kMaterials;
  }
  if (PackageGameInstance::meso_ <
      static_cast<uint64_t>(recipe.meso) * wanted) {
    return CraftCheck::kMeso;
  }
  if (!HasRoomForResult(ItemId(recipe.result.item),
                        static_cast<int>(recipe.result.count) *
                            static_cast<int>(wanted))) {
    return CraftCheck::kRoom;
  }
  // 技能前置检查（095 ServerCrafting：技能等级达标才能制作）。
  if (recipe.conditions.skillID != 0) {
    auto it = JobSkillGameInstance::skill_point_.find(recipe.conditions.skillID);
    if (it == JobSkillGameInstance::skill_point_.end() ||
        it->second < recipe.conditions.reqLevel) {
      return CraftCheck::kSkill;
    }
  }
  // 职业等级不够的配方在列表里点不中，这里再兜一层。
  const int craft_level = std::max(
      1, static_cast<int>(CraftGameInstance::datas_[selected_tab_].level));
  if (craft_level < recipe.level) {
    return CraftCheck::kSkill;
  }
  // 位置：工具 NPC 90x50 内（maplegd Crafting.TOOL_RANGE）。
  if (!IsNearCraftTool(selected_tab_)) {
    return CraftCheck::kNotNear;
  }
  return CraftCheck::kOk;
}

// maplegd Crafting.get_max_count：材料/追加材料/金币能支持的最多制作数。
uint32_t CraftUiSystem::MaxCraftCount(
    const CraftGameInstance::CraftRecipe& recipe) {
  uint32_t most = 9999;
  for (const auto& ing : recipe.ingredients) {
    const uint32_t need = std::max<uint32_t>(ing.count, 1);
    most = std::min<uint32_t>(
        most, PackageGameInstance::LoadItemNum(ItemId(ing.item)) / need);
  }
  if (additive_checked_ && recipe.additive != 0) {
    const uint32_t need = std::max<uint32_t>(recipe.additiveCount, 1);
    most = std::min<uint32_t>(
        most, PackageGameInstance::LoadItemNum(ItemId(recipe.additive)) / need);
  }
  if (recipe.meso > 0) {
    const uint64_t afford = PackageGameInstance::meso_ / recipe.meso;
    most = std::min<uint32_t>(
        most, static_cast<uint32_t>(std::min<uint64_t>(afford, 9999)));
  }
  return most;
}

// maplegd _has_room：结果道具的 tab 有空槽，或已有同 id 的堆未叠满。
bool CraftUiSystem::HasRoomForResult(const std::u16string& item_id, int count) {
  // 判据必须跟真正发货的 PackageGameInstance::AddNewItem 完全一致：容量是
  // GetSlotCount(tab)（普通页 30 / Cash·Deco 150），不是底层 vector 的 150 格。
  // 原来这里扫满 data_[tab] 的 150 格，普通页塞满 30 格后第 31 格永远算"空"，
  // 于是两道闸门全部放行，等 5 秒血条走完才发现放不下 —— 而那时材料已经扣了。
  auto probe = ItemGameInstance::LoadItem(item_id, static_cast<uint32_t>(
                                                      std::max(1, count)));
  return !PackageGameInstance::LoadEmptyIndex(probe).empty();
}

// 检查角色是否在对应职业的工具 NPC 旁边（095：矩形 90×50px）。
// 工具 NPC ID：800010-800015 对应 Smithing→Arcforge。
bool CraftUiSystem::IsNearCraftTool(uint8_t profession) {
  // 地图 life 里的 NPC id 是 7 位字符串（如 0800010），不能用 6 位的 800010。
  static const std::array<std::u16string, 6> station_ids = {
      u"0800010", u"0800011", u"0800012",
      u"0800013", u"0800014", u"0800015"};
  if (profession >= 6) {
    return false;
  }
  const auto& self = CharacterGameInstance::self_;
  for (const auto& page : NpcGameInstance::data_) {
    for (const auto& npc : page) {
      if (npc.id == station_ids[profession]) {
        const float dx = std::abs(self.pos.x - npc.pos.x);
        const float dy = std::abs(self.pos.y - npc.pos.y);
        if (dx <= 90.0f && dy <= 50.0f) {
          return true;
        }
      }
    }
  }
  return false;
}

// 制作相关的一次性特效（maplegd crafting_client.gd::play_basic_effect）。
// 特效挂在角色身上，由角色渲染系统按帧播放一次。
void CraftUiSystem::PlayCraftEffect(const char16_t* effect,
                                    const char16_t* sound) {
  // maplegd crafting_client.gd：制作类 BasicEff 传 in_front = true
  // （character_view.play_basic_effect → FRONT_EFFECT_Z = 1，画在人物前面）。
  GameEffect e = {
      .id = effect,
      .index = 0,
      .time = 0,
      .delay = 0,
      .lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect),
      .type = GameEffect::EffectType::kEffect,
      .pos = SDL_FPoint{0, 0},
      .z = true,
  };
  CharacterGameInstance::self_.effect.emplace_back(e);
  if (sound != nullptr) {
    AudioGameInstance::PlayNow(sound);
  }
}

void CraftUiSystem::CancelCraft() {
  if (!pending_craft_.has_value()) {
    return;
  }
  pending_craft_ = std::nullopt;
  craft_next_time_ = 0;
  craft_success_time_ = 0;

  auto& self = CharacterGameInstance::self_;
  self.action = u"stand1";
  self.action_index = 0;
  self.action_time = 0;
  self.action_animate = true;
}

void CraftUiSystem::Reset() {
  pending_craft_ = std::nullopt;
  craft_finish_time_ = 0;
  craft_next_time_ = 0;
  craft_success_time_ = 0;
  craft_cooldowns_.clear();
  drag_.reset();
  craft_count_ = 1;
  additive_checked_ = false;
  last_request_time_ = 0;
  craft_sound_time_ = 0;
  drag_scroll_ = -1;
  hover_recipe_.reset();
  hover_ingredient_.reset();
  pos_ = {0, 0};
  selected_tab_ = 0;
  selected_recipe_ = 0;
  recipe_scroll_ = 0;
}

void CraftUiSystem::EventCountDelta(int delta) {
  // maplegd Crafting.MAX_COUNT = 9999（数量框最多 4 位）。
  const int v = std::clamp<int>(static_cast<int>(craft_count_) + delta, 1, 9999);
  craft_count_ = static_cast<uint32_t>(v);
}

void CraftUiSystem::EventCraft(bool all) {
  // maplegd crafting_client.gd::_on_craft_requested：
  // 已在制作 / 距上次请求不足 500ms → 直接忽略，不提示。
  constexpr uint64_t kRequestGapMs = 500;
  if (pending_craft_.has_value() ||
      Window::dt_now_ - last_request_time_ < kRequestGapMs) {
    return;
  }
  const auto recipes = LoadRecipes();
  if (recipes.empty() || selected_recipe_ >= recipes.size()) {
    return;
  }
  const auto& recipe = recipes[selected_recipe_];
  last_request_time_ = Window::dt_now_;
  // 检查顺序与提示文案对齐 maplegd：材料/追加材料、金币、背包空间、技能等级
  // 弹提示框；工具距离只走聊天栏系统提示（不弹窗）。
  auto show_notice = [](const std::u16string& text) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCraftState;
    NoticeUiSystem::notice_text_ = text;
    NoticeUiSystem::Open();
  };
  // 冷却（maplegd server_crafting.gd::_start：未到冷却时间回 TRY_AGAIN，
  // 客户端按 SP 文本提示）。
  if (recipe.coolTimeSec > 0) {
    const uint32_t cooldown_key = recipe.result.item;
    if (auto it = craft_cooldowns_.find(cooldown_key);
        it != craft_cooldowns_.end()) {
      const uint64_t now_ms =
          static_cast<uint64_t>(std::time(nullptr)) * 1000;
      if (now_ms < it->second) {
        show_notice(WzResource::LoadMSString(
            u"craft/t16", u"An error occurred. Please try again."));
        return;
      }
      craft_cooldowns_.erase(it);
    }
  }
  // "全部制作"的数量 = maplegd get_max_count（材料/追加材料/金币能支持的最多份）；
  // 配方带冷却时一轮只做一件（maplegd FINISH 后 stop）。
  uint32_t count =
      all ? MaxCraftCount(recipe) : std::max<uint32_t>(craft_count_, 1);
  if (recipe.coolTimeSec > 0) {
    count = 1;
  }
  switch (CheckCraft(recipe, count)) {
    case CraftCheck::kOk: {
      break;
    }
    case CraftCheck::kMaterials: {
      show_notice(WzResource::LoadMSString(
          u"craft/t17",
          u"You do not have enough materials to craft this item."));
      return;
    }
    case CraftCheck::kMeso: {
      show_notice(WzResource::LoadMSString(
          u"craft/t18", u"You do not have enough mesos to craft this item."));
      return;
    }
    case CraftCheck::kRoom: {
      show_notice(WzResource::LoadMSString(
          u"craft/t19",
          u"You do not have enough inventory space to craft this item."));
      return;
    }
    case CraftCheck::kSkill: {
      show_notice(WzResource::LoadMSString(
          u"craft/t20",
          u"Your skill level is not high enough to craft this item."));
      return;
    }
    case CraftCheck::kNotNear: {
      // sdlMS 要求所有失败都用 NoticeUi 弹框（maplegd
      // 是走聊天栏，这里按需求改）。
      show_notice(WzResource::LoadMSString(
          u"craft/t21", u"Crafting is only available near crafting tools."));
      return;
    }
  }

  PendingCraft pending;
  pending.item_id = recipe.result.item;
  pending.result_count = recipe.result.count;
  pending.exp = recipe.result.exp;
  pending.count = count;
  pending.remaining = count;
  pending.process_time =
      recipe.processTimeMS > 0 ? recipe.processTimeMS : 5000;
  pending.meso = recipe.meso;
  pending.tab = selected_tab_;
  pending.cooldown_key = recipe.result.item;
  pending.cooldown_secs = recipe.coolTimeSec;
  // 只有勾选了"追加材料"才扣催化剂（maplegd：additive 勾选才参与检查/消耗）。
  pending.additive = additive_checked_ ? recipe.additive : 0;
  pending.additive_count = additive_checked_ ? recipe.additiveCount : 0;
  for (const auto& ing : recipe.ingredients) {
    pending.ingredients.emplace_back(ing.item, ing.count);
  }
  pending_craft_ = pending;
  craft_finish_time_ =
      Window::dt_now_ +
      static_cast<uint64_t>(pending.process_time) * count;
  craft_next_time_ = Window::dt_now_ + pending.process_time;

  // 制作音效：maplegd 在整轮制作期间按音频长度循环播放职业音效，
  // 每做完一件再播一次 Game/CraftingCompleted（见 Run()）。
  if (selected_tab_ < 6) {
    AudioGameInstance::PlayNow(kCraftSounds[selected_tab_]);
    craft_sound_time_ =
        Window::dt_now_ +
        std::max<uint64_t>(500, SoundLengthMs(kCraftSounds[selected_tab_]));
  }

  auto& self = CharacterGameInstance::self_;
  self.action = (CharacterGameInstance::bone_data_.contains(u"craft") ||
                 CharacterGameInstance::extern_action_.contains(u"craft"))
                    ? u"craft"
                    : u"alert";
  self.action_index = 0;
  self.action_time = 0;
  self.action_animate = true;
  self.skill = std::nullopt;

  if (!std::ranges::contains(System::logic_systems_, &Run)) {
    System::logic_systems_.push_back(Run);
  }
}

bool CraftUiSystem::Run() {
  if (!pending_craft_.has_value()) {
    return true;
  }
  {
    auto& self = CharacterGameInstance::self_;
    const auto craft_action =
        (CharacterGameInstance::bone_data_.contains(u"craft") ||
         CharacterGameInstance::extern_action_.contains(u"craft"))
            ? u"craft"
            : u"alert";
    if (self.action != craft_action) {
      self.action = craft_action;
      self.action_index = 0;
      self.action_time = 0;
      self.action_animate = true;
      self.skill = std::nullopt;
    }
  }
  // maplegd：整轮制作期间按音频长度循环播放职业音效（第二件起在 Run 里补）。
  if (pending_craft_.has_value() && pending_craft_->tab < 6 &&
      Window::dt_now_ >= craft_sound_time_) {
    AudioGameInstance::PlayNow(kCraftSounds[pending_craft_->tab]);
    craft_sound_time_ =
        Window::dt_now_ +
        std::max<uint64_t>(500, SoundLengthMs(kCraftSounds[pending_craft_->tab]));
  }
  while (pending_craft_.has_value() && Window::dt_now_ >= craft_next_time_) {
    auto& pending = *pending_craft_;

    // maplegd server_crafting.gd::_finish：先给成品，放不下 → INVENTORY 错误并
    // 整轮停止，此时不扣材料。
    const auto result_id = ItemId(pending.item_id);
    if (!HasRoomForResult(result_id, pending.result_count)) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCraftState;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"craft/t22",
          u"You do not have enough inventory space to craft this item.");
      NoticeUiSystem::Open();
      CancelCraft();
      return true;
    }

    // maplegd server_crafting.gd::_finish 每件都会重新 _check：材料/追加材料/
    // 金币中途不够 → 回错误码并整轮 stop（这里对应弹框 + CancelCraft）。
    if (PackageGameInstance::meso_ < pending.meso) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCraftState;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"craft/t23", u"You do not have enough mesos to craft this item.");
      NoticeUiSystem::Open();
      CancelCraft();
      return true;
    }
    bool lacking_materials = false;
    for (const auto& [ingredient_id, ingredient_count] : pending.ingredients) {
      if (PackageGameInstance::LoadItemNum(ItemId(ingredient_id)) <
          ingredient_count) {
        lacking_materials = true;
        break;
      }
    }
    if (!lacking_materials && pending.additive != 0 &&
        PackageGameInstance::LoadItemNum(ItemId(pending.additive)) <
            pending.additive_count) {
      lacking_materials = true;
    }
    if (lacking_materials) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCraftState;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"craft/t24",
          u"You do not have enough materials to craft this item.");
      NoticeUiSystem::Open();
      CancelCraft();
      return true;
    }

    // 制作音效（maplegd：每个物品完成播 Game/CraftingCompleted）。
    AudioGameInstance::PlayNow(u"Game.img/CraftingCompleted");

    // maplegd server_crafting.gd::_finish：**先给成品**，放不下就回 INVENTORY
    // 错误并整轮停止，此时不扣材料。原来这里是先扣金币/材料再发货，兜底的
    // AddNewItem 一旦失败，材料就白扣了（弹了 craft/t25 但没有任何回滚）。
    std::polymorphic<GameItem> item =
        ItemGameInstance::CheckItem(result_id)
            ? ItemGameInstance::LoadItem(result_id, pending.result_count)
            : EquipGameInstance::LoadItem(result_id);
    if (!PackageGameInstance::AddNewItem(item).has_value()) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCraftState;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"craft/t25",
          u"You do not have enough inventory space to craft this item.");
      NoticeUiSystem::Open();
      CancelCraft();
      return true;
    }

    // 成品已经进包，再消耗这一次的材料与金币（每完成一个 5 秒血条扣一次）。
    PackageGameInstance::meso_ -= pending.meso;
    for (const auto& [ingredient_id, ingredient_count] : pending.ingredients) {
      PackageGameInstance::DecItemNumById(ItemId(ingredient_id),
                                          static_cast<int>(ingredient_count));
    }
    // Additive/催化剂扣除（maplegd：勾选后扣催化剂）。
    if (pending.additive != 0) {
      PackageGameInstance::DecItemNumById(
          ItemId(pending.additive), static_cast<int>(pending.additive_count));
    }

    auto& craft = CraftGameInstance::datas_[pending.tab];
    craft.exp += pending.exp;
    // maplegd: EXP_TABLE + MAX_LEVEL=9 + 人物等级检查。
    while (CraftGameInstance::CanLevelUp(craft.level, craft.exp,
                                          CharacterGameInstance::self_.level)) {
      craft.exp -= CraftGameInstance::GetExpNeeded(craft.level);
      craft.level = static_cast<uint8_t>(std::min<int>(
          craft.level + 1, CraftGameInstance::kMaxCraftLevel));
      // 升级特效 + 音效（maplegd：play_basic_effect("CraftingLevelUp", …)）。
      PlayCraftEffect(u"BasicEff.img/CraftingLevelUp",
                      u"Game.img/CraftingLevelUp");
    }
    // 经验钳位到当前等级所需值。
    if (craft.level >= CraftGameInstance::kMaxCraftLevel) {
      craft.exp = 0;
    } else {
      craft.exp = std::min(craft.exp, CraftGameInstance::GetExpNeeded(craft.level));
    }

    if (pending.remaining > 0) {
      --pending.remaining;
    }
    if (pending.remaining == 0) {
      // pending is a reference into pending_craft_, so snapshot first.
      const uint32_t cooldown_key = pending.cooldown_key;
      const uint32_t cooldown_secs = pending.cooldown_secs;
      pending_craft_ = std::nullopt;
      craft_success_time_ = Window::dt_now_ + 100;
      // 冷却写入（maplegd：完成后记录冷却时间）。
      const auto recipes = LoadRecipes();
      if (cooldown_key != 0 && cooldown_secs > 0) {
        craft_cooldowns_[cooldown_key] =
            static_cast<uint64_t>(std::time(nullptr)) * 1000 +
            static_cast<uint64_t>(cooldown_secs) * 1000;
      }
      auto& self = CharacterGameInstance::self_;
      self.action = u"stand1";
      self.action_index = 0;
      self.action_time = 0;
      self.action_animate = true;
      break;
    }
    craft_next_time_ += pending.process_time;
  }
  return true;
}
bool CraftUiSystem::Crafting() {
  return pending_craft_.has_value();
}
bool CraftUiSystem::CraftSuccess() {
  return craft_success_time_ != 0 && Window::dt_now_ <= craft_success_time_;
}
float CraftUiSystem::CraftProgress() {
  if (!pending_craft_.has_value()) {
    return 0.0f;
  }
  const uint64_t process = pending_craft_->process_time;
  const uint64_t total = process * pending_craft_->count;
  const uint64_t remain = craft_finish_time_ > Window::dt_now_
                              ? craft_finish_time_ - Window::dt_now_
                              : 0;
  if (remain == 0) {
    return 1.0f;
  }
  const uint64_t elapsed = total > remain ? total - remain : 0;
  // 血条按当前配方的 ProcessTimeMS 循环播放。
  return static_cast<float>(elapsed % process) /
         static_cast<float>(process);
}
UIComponents& CraftUiSystem::GetComponent() {
  components_.clear();
  const static auto tab_node =
      WzResource::ui_->find(u"Crafting.img/tab:category");
  std::vector<SDL_FRect> rects;
  for (uint8_t i = 0; i <= 5; i++) {
    rects.push_back(
        SDL_FRect{pos_.x + 9.0f + i * 88.0f, pos_.y + 23.0f, 88.0f, 21.0f});
  }
  components_.push_back(
      Tab{tab_node, u"selected", u"normal", rects, selected_tab_});

  const auto focused = CursorGameInstance::cursor_ui_ == Render;
  auto add_button = [&](const char16_t* path, float x, float y,
                        Button::Callback cb, bool enabled = true) {
    auto* node = WzResource::ui_->find(path);
    const int button_x = static_cast<int>(std::lround(pos_.x + x));
    const int button_y = static_cast<int>(std::lround(pos_.y + y));
    const int button_w = static_cast<int>(std::lround(ButtonW(node)));
    const int button_h = static_cast<int>(std::lround(ButtonH(node)));
    components_.push_back(Button{
        .node = node,
        .rect = {static_cast<float>(button_x), static_cast<float>(button_y),
                 static_cast<float>(button_w), static_cast<float>(button_h)},
        .callback = std::move(cb),
        .enable = enabled,
        .focused = focused,
    });
  };
  // 未学习该职业时只留页签和关闭按钮（maplegd 的"未学习"页）：
  // 数量框、加号/减号、Craft/Cancel、配方滚动条都属于列表/详情，既不画也不响应。
  const bool learned =
      JobSkillGameInstance::skill_point_.contains(CraftSkillId(selected_tab_));
  if (learned) {
    add_button(u"Crafting.img/button:minus", 339, 381,
               [] { EventCountDelta(-1); });
    add_button(u"Crafting.img/button:plus", 394, 381,
               [] { EventCountDelta(1); });
    add_button(
        u"Crafting.img/button:craft", 414, 379, [] { EventCraft(false); },
        !Crafting());
    add_button(
        u"Crafting.img/button:cancel", 482, 379, [] { CancelCraft(); },
        Crafting());
  }
  add_button(u"Basic.img/BtClose", 526, 6, [] { Close(); });

  if (learned) {
    const auto recipes = LoadRecipes();
    const auto visible = static_cast<uint32_t>(kRecipeRows);
  // 7 个 34px 条目 + 6 个 4px 间距 = 262，与最后一个配方底部对齐。
    Scroll scroll{recipe_scroll_, static_cast<uint32_t>(recipes.size()),
                  static_cast<int32_t>(kRecipeScroll), visible};
    scroll.pos = {pos_.x + 173, pos_.y + 124};
    scroll.top = focused;
    components_.push_back(scroll);
  }
  return components_;
}

bool CraftUiSystem::EventUI(SDL_Event* event) {
  for (auto& component : GetComponent()) {
    if (auto* tab = std::get_if<Tab>(&component)) {
      if (auto i = tab->Click()) {
        selected_tab_ = *i;
        selected_recipe_ = 0;
        recipe_scroll_ = 0;
        craft_count_ = 1;
        additive_checked_ = false;
        const int craft_level = std::max(
            1,
            static_cast<int>(CraftGameInstance::datas_[selected_tab_].level));
        const auto recipes = LoadRecipes();
        for (size_t n = 0; n < recipes.size(); ++n) {
          if (recipes[n].level <= craft_level) {
            selected_recipe_ = n;
            break;
          }
        }
        return true;
      }
    }
  }
  if (DispatchButtonClick(components_, true)) {
    return true;
  }

  const auto mouse = SDL_FPoint{event->button.x, event->button.y};
  SDL_FRect scroll_area{pos_.x + 173, pos_.y + 124, 15, kRecipeScroll};
  if (SDL_PointInRectFloat(&mouse, &scroll_area)) {
    for (auto& component : components_) {
      if (auto* scroll = std::get_if<Scroll>(&component)) {
        recipe_scroll_ = scroll->Click(mouse);
        return true;
      }
    }
  }
  SDL_FRect additive{pos_.x + 365, pos_.y + 183, 11, 11};
  if (SDL_PointInRectFloat(&mouse, &additive)) {
    additive_checked_ = !additive_checked_;
    return true;
  }

  SDL_FRect list{pos_.x + kRecipeX, pos_.y + kRecipeY, kRecipeW, kRecipeScroll};
  if (SDL_PointInRectFloat(&mouse, &list)) {
    // 未学习该职业时配方列表区是学徒封面，点击无效。
    const uint32_t skill_id = CraftSkillId(selected_tab_);
    if (!JobSkillGameInstance::skill_point_.contains(skill_id)) {
      return true;
    }
    const int rel = static_cast<int>(mouse.y - list.y);
    for (int r = 0; r < 7; ++r) {
      const int top = r * 235 / 6;
      if (rel >= top && rel < top + 34) {
        const auto index = recipe_scroll_ + static_cast<uint32_t>(r);
        const auto recipes = LoadRecipes();
        if (index < recipes.size()) {
          const int craft_level = std::max(
              1,
              static_cast<int>(CraftGameInstance::datas_[selected_tab_].level));
          // 不可制作的配方点击无效，右侧不显示其详情。
          if (recipes[index].level > craft_level) {
            return true;
          }
          selected_recipe_ = index;
          craft_count_ = 1;
          additive_checked_ = false;
          return true;
        }
        break;
      }
    }
  }
  return false;
}

bool CraftUiSystem::Render() {
  // 所有 UI 渲染坐标强制取整，避免浮点坐标导致像素模糊。
  pos_.x = static_cast<float>(static_cast<int>(std::lround(pos_.x)));
  pos_.y = static_cast<float>(static_cast<int>(std::lround(pos_.y)));
  RenderBackgrnd();
  // maplegd：未学习该职业时隐藏表头（等级图标 / 等级条 / 提示文案）和详情面板。
  const uint32_t skill_id = CraftSkillId(selected_tab_);
  const bool learned = JobSkillGameInstance::skill_point_.contains(skill_id);
  if (learned) {
    RenderLevel();
    RenderCategory();
  }
  RenderRecipes();
  if (learned) {
    RenderDetail();
    // 数量框和"追加材料"勾选框属于详情/底部，未学习时不显示。
    RenderBottom();
  }
  RenderUI();
  return true;
}

bool CraftUiSystem::RenderInfo() {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return true;
  }
  if (CursorGameInstance::modal_overlay_) {
    return true;
  }
  RenderTooltip();
  return true;
}

void CraftUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }
    System::render_systems_.insert(it, Render);
    // 工具提示始终绘制在最后，避免被后打开的 UI 遮挡。
    System::render_systems_.push_back(RenderInfo);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void CraftUiSystem::Close() {
  // Closing the window must abort an in-flight craft: otherwise Run() keeps
  // consuming materials while the character stays input-locked.
  CancelCraft();
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderInfo);
  std::erase(System::event_systems_, Event);
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void CraftUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderInfo);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::render_systems_.push_back(RenderInfo);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void CraftUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}

void CraftUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
}

void CraftUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    const auto [w, h] = LoadWh();
    pos_ = WindowPositionMemory::Drag(
        &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w,
        h);
    WindowPositionMemory::Save(&Render, pos_);
  }
}

void CraftUiSystem::Toggle() {
  if (std::ranges::contains(System::render_systems_, &Render)) {
    Close();
  } else {
    Open();
  }
}

bool CraftUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

bool CraftUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        Close();
        return false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      if (CursorGameInstance::cursor_ui_ == Render) {
        const SDL_FPoint mouse = Window::mouse_pos_;
        SDL_FRect list{pos_.x + kRecipeX, pos_.y + kRecipeY, 160,
                       kRecipeScroll};
        SDL_FRect track{pos_.x + 173, pos_.y + 124, 16, kRecipeScroll};
        if (SDL_PointInRectFloat(&mouse, &list) ||
            SDL_PointInRectFloat(&mouse, &track)) {
          const auto recipes = LoadRecipes();
          const int max_scroll =
              recipes.size() > 7 ? static_cast<int>(recipes.size()) - 7 : 0;
          const int delta = event->wheel.y > 0 ? -1 : 1;
          recipe_scroll_ = static_cast<uint32_t>(std::clamp(
              static_cast<int>(recipe_scroll_) + delta, 0, max_scroll));
          return false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          const SDL_FPoint mouse{event->button.x, event->button.y};
          auto& components = GetComponent();
          for (auto& component : components) {
            if (auto* scroll = std::get_if<Scroll>(&component);
                scroll != nullptr && scroll->InTrack(mouse)) {
              drag_scroll_ = 0;
              recipe_scroll_ = scroll->Drag(mouse);
              EventTop();
              return false;
            }
          }
          EventTop();
          EventDragStart(event);
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (drag_scroll_ >= 0) {
          drag_scroll_ = -1;
          EventDragEnd();
          return false;
        }
        if (CursorGameInstance::cursor_ui_ == Render) {
          r = !EventUI(event);
        }
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (drag_scroll_ >= 0) {
        const SDL_FPoint mouse{event->motion.x, event->motion.y};
        auto& components = GetComponent();
        for (auto& component : components) {
          if (auto* scroll = std::get_if<Scroll>(&component)) {
            const auto recipes = LoadRecipes();
            const int max_scroll =
                recipes.size() > 7 ? static_cast<int>(recipes.size()) - 7 : 0;
            recipe_scroll_ = static_cast<uint32_t>(std::clamp(
                static_cast<int>(scroll->Drag(mouse)), 0, max_scroll));
            break;
          }
        }
        return false;
      }
      EventDragMove(event);
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

}  // namespace sdlms
