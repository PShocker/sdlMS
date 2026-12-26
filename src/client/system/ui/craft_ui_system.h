#pragma once

#include "src/client/game_instance/craft_game_instance.h"
#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <utility>
#include <vector>

namespace sdlms {

class CraftUiSystem : public UiComponentHost<CraftUiSystem> {
  friend class WindowPositionMemory;
 private:
  static void RenderBackgrnd();
  static void RenderLevel();
  static void RenderCategory();
  static void RenderRecipes();
  static void RenderApprenticePage();
  static void RenderDetail();
  static void RenderBottom();
  static void RenderTooltip();
  static void RenderCraftGauge();

  static bool EventUI(SDL_Event* event);
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void EventCraft(bool all);
  static void EventCountDelta(int delta);
  static bool Run();

  struct PendingCraft {
    uint32_t item_id = 0;
    uint32_t result_count = 0;
    uint32_t exp = 0;
    uint32_t count = 0;
    uint32_t remaining = 0;
    uint32_t process_time = 5000;
    uint32_t meso = 0;
    uint8_t tab = 0;
    // Cooldown identity, captured when the craft starts: the recipe index
    // only means something inside the currently selected tab.
    uint32_t cooldown_key = 0;
    uint32_t cooldown_secs = 0;
    uint32_t additive = 0;
    uint32_t additive_count = 0;
    std::vector<std::pair<uint32_t, uint32_t>> ingredients;
  };
  static inline std::optional<PendingCraft> pending_craft_;
  static inline uint64_t craft_finish_time_ = 0;
  static inline uint64_t craft_next_time_ = 0;
  static inline uint64_t craft_success_time_ = 0;
  // 冷却记录：recipe index → 冷却到期时间（Unix 毫秒）。
  static inline std::flat_map<uint32_t, uint64_t> craft_cooldowns_;

  static SDL_FPoint LoadWh();

  static std::vector<CraftGameInstance::CraftRecipe> LoadRecipes();
  static bool LoadRecipeItem(uint32_t item_id, SDL_Texture*& texture,
                             std::u16string& name, uint32_t& have);
  // maplegd crafting_client.gd::_check 的结果，判定顺序与客户端一致：
  // 材料 → 追加材料 → 金币 → 背包空间 → 技能等级 →（最后）工具距离。
  enum class CraftCheck {
    kOk,
    kMaterials,
    kMeso,
    kRoom,
    kSkill,
    kNotNear,
  };
  static CraftCheck CheckCraft(const CraftGameInstance::CraftRecipe& recipe,
                               uint32_t count);
  // maplegd Crafting.get_max_count：材料/追加材料/金币夹出的最多可制作数量。
  static uint32_t MaxCraftCount(const CraftGameInstance::CraftRecipe& recipe);
  // maplegd _has_room：结果道具所在 tab 有空槽，或已有同类堆未满。
  // count 是这一件成品的数量（>1 时要占的格数会变），默认 1。
  static bool HasRoomForResult(const std::u16string& item_id, int count = 1);
  static bool IsNearCraftTool(uint8_t profession);

  static inline std::optional<SDL_FPoint> drag_;
  static inline uint32_t craft_count_ = 1;
  static inline bool additive_checked_ = false;
  // maplegd REQUEST_GAP_MS：两次制作请求至少间隔 500ms。
  static inline uint64_t last_request_time_ = 0;
  // 制作循环音效的下次播放时间（maplegd：按音频长度循环）。
  static inline uint64_t craft_sound_time_ = 0;
  static inline int drag_scroll_ = -1;
  static inline std::optional<size_t> hover_recipe_;
  static inline std::optional<uint32_t> hover_ingredient_;

 public:
  static UIComponents& GetComponent();
  static inline SDL_FPoint pos_;

  // 结束正在进行的制作（Cancel 按钮 / 切图 / 背包满等）。maplegd 对应
  // crafting_client.gd::cancel 与 on_map_left。
  static void CancelCraft();
  // 制作相关的一次性特效（maplegd play_basic_effect）：学习职业时
  // BasicEff.img/CraftingUnlock，职业升级时 BasicEff.img/CraftingLevelUp。
  static void PlayCraftEffect(const char16_t* effect, const char16_t* sound);

  // 第一次打开 craftUI 默认落在第一个页签（Smithing）。
  static inline uint8_t selected_tab_ = 0;
  static inline uint32_t selected_recipe_ = 0;
  static inline uint32_t recipe_scroll_ = 0;

  static bool Crafting();
  static float CraftProgress();
  static bool CraftSuccess();

  static void Open();
  static void Close();
  // 登录界面选择角色后清空上一角色残留的界面/冷却状态。
  static void Reset();

  static bool Render();
  static bool RenderInfo();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();
};

}  // namespace sdlms
