#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace sdlms {

// 屏幕上方居中的任务进度提示（maplegd QuestProgressNotices）：
// 最多 5 个槽位，黄字 #FFC600 + 1px 黑描边，出现后 3000ms 线性淡出。
// 一条是 "名字 当前 / 总数"（像 "蜗牛 1 / 10"），道具提示文字左边还带
// 道具的 iconRaw 图标。槽位按 maplegd 的规则复用：同一个 (任务, 怪) 一直
// 复用原槽位，同一个 (任务, 道具) 只在 3 秒内复用；没有空位就丢掉。
class QuestProgressNoticeUiSystem {
 public:
  // 打怪进度：mob_id 是 7 位怪 id，count / needed 是当前 / 需要数。
  static void ShowMob(const std::u16string& quest_id,
                      const std::u16string& mob_id, int count, int needed);
  // 道具进度：item_id 是 8 位道具 id。
  static void ShowItem(const std::u16string& quest_id,
                       const std::u16string& item_id, int count, int needed);
  static bool Render();
  static void Clear();

 private:
  static constexpr int kSlots = 5;
  struct Slot {
    std::u16string key;
    bool is_mob = false;
    uint64_t shown_ms = 0;
    std::u16string text;
    std::u16string icon_id;
  };
  static std::array<Slot, kSlots> slots_;
  static void Show(const std::u16string& key, bool is_mob,
                   std::u16string text, const std::u16string& icon_id);
  static bool ScreenMessageDisabled(const std::u16string& quest_id);
};

}  // namespace sdlms
