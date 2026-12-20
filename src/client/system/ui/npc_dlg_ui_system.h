#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/common/freetype/freetype.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <functional>
#include <string>
#include <vector>

namespace sdlms {

class NpcDlgUiSystem : public UiComponentHost<NpcDlgUiSystem> {
 private:
  static inline int8_t select_mouse_ = -1;
  static void ResetPos();

  static void RenderBackgrnd();
  static void RenderNpc();
  static void RenderText();
  static void RenderList();
  static void RenderObtain();
  static void RenderInput();
  static void RenderTip();
  static void RenderFocusFrame();

  static SDL_FPoint LoadWh();
  static void UpdateScrollLayout();
  static bool IsInputDialog();
  static void PrepareInput();
  static void SubmitInput();
  static std::u16string CutToWidth(const std::u16string& str, float max_w);
  static std::vector<wz::Node*> FocusOrder();
  static void MoveFocus(int step);
  static void ActivateFocused();
  static void ShowInputNotice(const std::u16string& text);

  static void EventMotionBtAudio(SDL_Event* event);

  static void EventList();

  static void EventButtonClose();
  static void EventButtonOk();
  // 调脚本选项回调。回调里通常会 Close() 当前对话框；先把回调本体拷到
  // 局部再执行，避免 Close() 清空 cb_ 时把正在运行的闭包（及其捕获的
  // npc_id 等）一起析构。
  static void InvokeCallback();

  static void EventButtonPrev();
  static void EventButtonNext();

  static void EventButtonYes();
  static void EventButtonNo();

  static void EventButtonQuestYes();
  static void EventButtonQuestNo();

  // 095 CQuest::AskQuestion：确认 ask 选项，答对进入完成页，答错显示提示。
  static void ConfirmSelect();

  static bool EventUI(SDL_Event* event);
  static void EventButtonUpdate();

  static bool StartNextQuest();

  // 发放 Act/<index> 的奖励。背包不足时会提示并返回 false。
  static bool SettleAct();


 public:
  static UIComponents& GetComponent();
  static bool Render();

  static void Open();
  static void Close();

  // 选项页（kSelect）当前选中项：优先鼠标悬停（渲染选项列表时更新），
  // 没有悬停时退回键盘选择的 select_。脚本回调用它取玩家选的选项。
  static int8_t LoadSelect();
  // AskText / AskNumber 通过校验后的文本（数值型为十进制字符串）。
  static std::u16string LoadInput();

  // 脚本（startscript / endscript）接管交任务流程时调用：结算当前任务
  // （quest_id_）的 Act 奖励并标记完成。成功返回 true。
  static bool FinishQuest();

  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();

  static inline SDL_FPoint pos_;

  static inline std::u16string npc_id_;
  static inline std::u16string text_;
  static inline std::u16string quest_id_;
  static inline std::u16string quest_index_;
  static inline std::u16string script_id_;

  // 脚本对话底部按钮布局：
  //   kDefault: 上一页 / 下一页 / OK
  //   kYesNo:   只有 Yes / No（选择确认页）
  //   kOk:      只有 OK，且不允许关闭（不可回退的结果页）
  enum class NpcDlgButton {
    kDefault,
    kYesNo,
    kOk,
  };
  static inline NpcDlgButton buttons_ = NpcDlgButton::kDefault;

  // maplegd NpcDialog 的 param 位：
  //   0x01  不显示 End Chat 关闭按钮
  //   0x400 菜单（AskMenu / kSelect）不显示 Next 按钮
  static constexpr uint32_t kParamNoEndChat = 0x01;
  static constexpr uint32_t kParamNoMenuNext = 0x400;
  static inline uint32_t param_ = 0;

  static inline std::function<void()> on_yes_;
  static inline std::function<void()> on_no_;
  static inline std::function<void()> on_ok_;

  static inline int8_t index_;
  static inline int8_t max_index_;

  static inline int8_t select_;
  static inline int8_t max_select_;

  static inline std::flat_map<std::u16string, int> act_item_;
  static inline std::flat_map<std::u16string, int> act_random_item_;
  static inline int32_t act_meso_;
  static inline uint32_t act_exp_;
  // Act/<idx>/pop：人气奖励。
  static inline int32_t act_pop_ = 0;
  // Act/<idx>/skill：授予技能（技能 id → 等级）。
  static inline std::flat_map<uint32_t, uint8_t> act_skill_;
  // 交任务需求不满足时的对白路径（相对 Say/<idx>），
  // 如 "stop/level" / "stop/item" / "lost"。
  static inline std::u16string stop_say_path_;

  // ask 问答：问题页文本、已答错次数（对应 Say/<idx>/stop/<attempt>）、
  // 以及当前是否停留在答错提示页。
  static inline std::u16string select_text_;
  static inline int8_t select_attempt_ = 0;
  static inline bool select_retry_ = false;

  // AskText / AskNumber（maplegd 4 / 5）：调用方在 Open 前设置默认值、上下限；
  // 校验通过后从 input_ 或 LoadInput() 读取结果。
  static inline std::u16string input_;
  static inline std::u16string input_default_;
  static inline int64_t input_min_ = 0;
  static inline int64_t input_max_ = 0;

  // 长文本滚动（maplegd：文本区最高 240px，VScr4 滚动条）。
  static inline float text_height_ = 0;
  static inline float visible_text_height_ = 0;
  // 供说话人立绘居中使用的文本/列表内容总高度（含任务列表、奖励行，
  // 不含按钮区和底部留白）。普通对话等于 visible_text_height_。
  static inline float speaker_height_ = 0;
  static inline bool scrolled_ = false;
  static inline int32_t scroll_step_ = 0;
  static inline int32_t scroll_max_step_ = 0;

  enum class NpcDlgEnum {
    kQuest,
    kTalk,
    kSelect,
    kScript,
    kAskText,
    kAskNumber,

    kQuestAvaliable,

    kQuestStopItem,
    kQuestStopMob,
    kQuestStopLost,
    kQuestStopNpc,

    kQuestYes,
    kQuestNo,

    kQuestComplete,
  };
  static inline NpcDlgEnum type_;

  static inline uint64_t time_;
  static inline std::function<void()> cb_;

  static inline TextInput input_text_{};
  static inline std::vector<RichPiece> text_pieces_;
  static inline wz::Node* focused_node_ = nullptr;
};

}  // namespace sdlms
