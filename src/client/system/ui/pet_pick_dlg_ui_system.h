#pragma once

#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sdlms {

// 宠物技能道具（0519000x）的选宠框，照 maplegd PetPickDialog
// （maplegd-main/src/ui/pet_pick_dialog.gd + pet_client.gd:207-228）：
//
//   素材 UI/UtilDlgEx.img/UtilDlgEx_Pet（095 本地有这张图，12 个子节点）：
//     backgrnd 419x297 做背景；textbox_lt/textbox_rb 定文本窗；
//     BtPrev/BtNext/BtOK/BtCancel 四颗按钮，位置 = 各自 normal/0 的 -origin；
//   左栏是说话 NPC 9010000 的 stand 首帧（feet 在 (53,113)，maplegd 的假定值）；
//   中间是选中宠物的 stand0 首帧（feet 在 (216,214)）；
//   下面三行文字统一 12 号：名字白（中心 211,221）、等级与亲密度黑
//   （中心 182,241 / 275,241）——这些坐标都读 WZ 的 vector:*，缺失才用上面的默认值。
//
// Prev/Next 始终显示，候选只有一只时按钮置灰（disabled）；OK 交回选中宠物的
// 道具 id 和**宠物自己的流水号**（PetSaveData::serial，同 id 两件宠物靠它区分
// —— 照 maplegd _add_skill 用 state["serial"] 认哪一只），Cancel / ESC 交回
// 空串和 0。候选只有一只也弹（maplegd 如此）。
class PetPickDlgUiSystem : public UiComponentHost<PetPickDlgUiSystem> {
 public:
  using PickCallback = std::function<void(const std::u16string& pet_item_id,
                                          uint32_t pet_serial)>;

  static UIComponents& GetComponent();
  // 打开选宠框。skill_item_id 用来取道具名拼提示文本；on_pick 在 OK 时收到
  // 选中宠物的 8 位道具 id + 宠物流水号，在 Cancel / ESC 时收到空串和 0。
  static bool Open(const std::u16string& skill_item_id,
                   std::vector<PetGameInstance::PetSkillCandidate> cands,
                   PickCallback on_pick);
  static void Close();
  static bool IsOpen();
  static bool Render();
  static bool Event(SDL_Event* event);
  static bool CursorIn();

 private:
  static void RenderBackgrnd();
  static void RenderSpeaker();
  static void RenderText();
  static void RenderPet();
  static void RenderCounters();

  static void Step(int delta);
  static void EventPrev();
  static void EventNext();
  static void EventOk();
  static void EventCancel();
  static void Answer(bool picked);
  static void EventUI(SDL_Event* event);
  static void RestoreKeyboard();
  // 读 UtilDlgEx_Pet 下的一个 Vec2D 属性，缺失时用 [param fallback]。
  static SDL_FPoint LayoutVec(const char16_t* key, SDL_FPoint fallback);
  // 把 6 个布局向量一次读出来（Open 里调一次）。WZ 里的坐标不会变，渲染路径
  // 不再每帧查 WZ。
  static void LoadLayout();

  static inline std::vector<PetGameInstance::PetSkillCandidate> cands_;
  static inline PickCallback on_pick_;
  static inline std::u16string prompt_;
  static inline size_t index_ = 0;
  static inline float win_w_ = 419.0f;
  static inline float win_h_ = 297.0f;
  static inline SDL_FPoint pos_{};
  // Open() 里由 LoadLayout() 填好（默认值只是兜底，渲染时一定已经打开过框）。
  static inline SDL_FPoint text_lt_{};
  static inline SDL_FPoint text_rb_{};
  static inline SDL_FPoint pet_feet_{};
  static inline SDL_FPoint name_center_{};
  static inline SDL_FPoint level_center_{};
  static inline SDL_FPoint closeness_center_{};
};

}  // namespace sdlms
