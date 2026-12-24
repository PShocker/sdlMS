#include "src/client/game/game_effect.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/housing_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_main.h"
#include "src/server/server_system/server_party_quest_system.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 通用对话工具函数（与 transport.cpp / cab_common.h 同模式）。

void CloseDialog() { NpcDlgUiSystem::Close(); }

void ShowScript(
    const std::u16string& npc_id, const std::u16string& text,
    NpcDlgUiSystem::NpcDlgButton btn = NpcDlgUiSystem::NpcDlgButton::kOk,
    std::function<void()> on_ok = CloseDialog,
    std::function<void()> on_yes = nullptr,
    std::function<void()> on_no = nullptr) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = btn;
  NpcDlgUiSystem::on_yes_ = std::move(on_yes);
  NpcDlgUiSystem::on_no_ = std::move(on_no);
  NpcDlgUiSystem::on_ok_ = std::move(on_ok);
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::Open();
}

// 文本里 "#L<n>#" 的个数（最后一个选项的下标）。
// 键鼠都能选到的前提：max_select_ 必须等于它，否则键盘上下键会被
// npc_dlg_ui_system.cpp 的 select_ = min(select_, max_select_) 夹在第 0 项。
int8_t CountSelectItems(const std::u16string& text) {
  int8_t last = -1;
  // 与 npc_dlg_ui_system.cpp 任务 ask 页同一套写法：命中后跳过 "#Lx" 三个字符。
  for (size_t i = 0; i + 1 < text.size(); ++i) {
    if (text[i] == u'#' && text[i + 1] == u'L') {
      ++last;
      i += 3;
    }
  }
  return last < 0 ? 0 : last;
}

// 选项页（kSelect + cb_）。
void ShowSelect(const std::u16string& npc_id, const std::u16string& text,
                std::function<void()> cb) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = CountSelectItems(text);
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = std::move(cb);
  NpcDlgUiSystem::Open();
}

std::u16string Num(uint64_t v) {
  const auto s = std::to_string(v);
  return {s.begin(), s.end()};
}

// 扣金币并传送。
void PayAndWarp(uint64_t cost, uint32_t map, const std::u16string& npc_id) {
  if (PackageGameInstance::meso_ < cost) {
    ShowScript(npc_id, WzResource::LoadMSString(
                           u"PayAndWarp/t0",
                           u"金币好像不够。\n抱歉，没有金币就坐不了这个了。"));
    return;
  }
  PackageGameInstance::meso_ -= cost;
  NpcDlgUiSystem::Close();
  SceneSystemInstance::EnterPrepare(map, u"sp", 0);
}

// ---- 任务/道具/金币小工具（npc_misc 里多个 NPC 共用）----

// QuestData 的键是 "<id>.img"（如 "10509.img"）。
bool QuestStarted(const char16_t* id) {
  return QuestGameInstance::progress_quests_.contains(std::u16string(id) +
                                                      u".img");
}

bool QuestCompleted(const char16_t* id) {
  return QuestGameInstance::complete_quests_.contains(std::u16string(id) +
                                                      u".img");
}

// 发道具；背包满返回 false，**并且在这里弹「格子空间不足」**。
// PackageGameInstance::AddNewItem 本身只返回 nullopt、不会弹任何东西，所以
// 提示统一在这里做：脚本侧大多数调用点都是 `if (!GiveItem(...)) return;`，
// 不在这里弹的话玩家什么都看不到（原来这里的注释写"AddNewItem 自己会弹提示"，
// 是错的）。
bool GiveItem(const std::u16string& id, uint32_t num) {
  auto item = ItemGameInstance::LoadItem(id, num);
  if (PackageGameInstance::AddNewItem(item).has_value()) {
    return true;
  }
  NoticeUiSystem::OpenNoSpace(item->type);
  return false;
}

// 从一组候选里随机挑一个（元素可以是 const char16_t* 或 std::u16string）。
template <typename Text>
const Text& PickRandom(const Text* list, size_t n) {
  std::uniform_int_distribution<size_t> dist(0, n - 1);
  return list[dist(RandomGameInstance::gen_)];
}

// 佛洛里娜海滩（10007000）的返程点：由 Pason 记下出发地图，Pison 送回去。
uint32_t florina_home_ = 10000000;

// ---- 合成类 NPC 的通用交易（Arwen / Eureh 等）----
struct TradeItem {
  const char16_t* id;
  uint32_t count;
};

// 从背包里扣 count 个（跨分页）；调用前用 HasTrade 校验过数量。
void TakeItemCount(const char16_t* id, uint32_t count) {
  const std::u16string key(id);
  uint32_t left = count;
  for (auto& tab : PackageGameInstance::data_) {
    for (auto it = tab.begin(); it != tab.end(); ++it) {
      if ((*it)->id != key) {
        continue;
      }
      const uint32_t have = ItemGameInstance::LoadItemNum(*it);
      const uint32_t take = std::min(have, left);
      ItemGameInstance::DecItemNum(*it, static_cast<int>(take));
      left -= take;
      if (left == 0) {
        return;
      }
    }
  }
}

bool HasTrade(const TradeItem* items, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    if (PackageGameInstance::LoadItemNum(items[i].id) < items[i].count) {
      return false;
    }
  }
  return true;
}

// 扣金币和材料，发成品；任一不足返回 false（此时不改动任何数据）。
bool DoTrade(uint64_t cost, const TradeItem* items, size_t n,
             const char16_t* product, uint32_t product_count) {
  if (PackageGameInstance::meso_ < cost || !HasTrade(items, n)) {
    return false;
  }
  // 先确认成品放得下，再扣金币和材料。原来是先扣再说，背包满时 GiveItem
  // 返回 false 也回不去了 —— 金币和材料白扣、成品没给。
  auto probe = ItemGameInstance::LoadItem(product, product_count);
  if (PackageGameInstance::LoadEmptyIndex(probe).empty()) {
    NoticeUiSystem::OpenNoSpace(probe->type);
    return false;
  }
  PackageGameInstance::meso_ -= cost;
  for (size_t i = 0; i < n; ++i) {
    TakeItemCount(items[i].id, items[i].count);
  }
  return GiveItem(product, product_count);
}

// 把材料表拼成 "#t4010100#×1、…" 的对话文本。
std::u16string TradeList(const TradeItem* items, size_t n) {
  std::u16string text;
  for (size_t i = 0; i < n; ++i) {
    if (i != 0) {
      text += WzResource::LoadMSString(u"TradeList/t0", u"、");
    }
    text += u"#t";
    text += std::u16string(items[i].id).substr(1);
    text += u"#×";
    text += Num(items[i].count);
  }
  return text;
}

// ========================================================================
// 城镇服务 NPC
// ========================================================================

// 城镇公告板 NPC：显示城镇信息。
void TownClerkArthur(std::any) {
  ShowScript(u"0000229", WzResource::LoadMSString(
                             u"TownClerkArthur/t0",
                             u"欢迎来到弓箭手村！\n这里是新手冒险家的起点。\n"
                             u"附近的教官可以帮你转职，加油吧！"));
}
void TownClerkRoxy(std::any) {
  ShowScript(u"0000425",
             WzResource::LoadMSString(
                 u"TownClerkRoxy/t0",
                 u"欢迎来到废弃都市！\n这里到处都是巷子和飞侠的传说。\n"
                 u"小心脚下的路，别迷路了。"));
}

// 宠物训练师（参考 Maple.GD 0000222/0000223.gd）：Bartos 给信，Frod 收信并
// 提升在场宠物 8 点亲密度。
void TrainerBartos(std::any) {
  ShowSelect(
      u"0000222",
      WzResource::LoadMSString(u"TrainerBartos/t0",
                               u"你找我有什么事吗？\n"
                               u"#L0##b请告诉我这里是什么地方。#l\n"
                               u"#L1#我是听#p317#说的……#l#k"),
      [] {
        const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
        if (sel == 1) {
          ShowScript(u"0000222",
                     WzResource::LoadMSString(u"TrainerBartos/t1",
                                              u"你真的见过#b#p317##k吗？\n"
                                              u"没见过的谎可骗不了我！"));
          return;
        }
        if (PackageGameInstance::LoadItemNum(u"04031035") > 0) {
          ShowScript(u"0000222", WzResource::LoadMSString(
                                     u"TrainerBartos/t2",
                                     u"带着那封信，和宠物一起跳过障碍，\n"
                                     u"到最上面把信交给我的兄弟#p223#吧。"));
          return;
        }
        ShowScript(
            u"0000222",
            WzResource::LoadMSString(
                u"TrainerBartos/t3",
                u"这里是能和宠物一起散步的路，也可以训练宠物穿过障碍。\n"
                u"如果和宠物还不够亲近，它可不一定听你的话……\n"
                u"怎么样，要训练宠物吗？"),
            NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
            [] {
              if (!GiveItem(u"04031035", 1)) {
                ShowScript(u"0000222", WzResource::LoadMSString(
                                           u"TrainerBartos/t4",
                                           u"道具栏满了，我没法把信交给你。\n"
                                           u"腾出一个位置再来找我吧。"));
                return;
              }
              ShowScript(u"0000222",
                         WzResource::LoadMSString(
                             u"TrainerBartos/t5",
                             u"好，这是信。带着宠物穿过障碍，到最上面把信交给"
                             u"#p223#。\n祝你好运！"));
            },
            [] {
              ShowScript(u"0000222",
                         WzResource::LoadMSString(
                             u"TrainerBartos/t6",
                             u"现在没空吗？想训练的时候再来找我吧。"));
            });
      });
}

void TrainerFrod(std::any) {
  if (PackageGameInstance::LoadItemNum(u"04031035") == 0) {
    ShowScript(u"0000223", WzResource::LoadMSString(
                               u"TrainerFrod/t0",
                               u"哥哥让我照看宠物障碍训练场……\n"
                               u"不过他离得太远了，我总是忍不住偷懒……嘿嘿。"));
    return;
  }
  ShowScript(
      u"0000223",
      WzResource::LoadMSString(
          u"TrainerFrod/t1",
          u"咦，那是我哥哥的信！\n"
          u"……哦？你听了哥哥的话，带着宠物爬到这里来了？真厉害！\n"
          u"既然你这么努力，我就提升一下你和宠物的亲密度吧。"),
      NpcDlgUiSystem::NpcDlgButton::kOk, [] {
        if (!PetGameInstance::active_ || PetGameInstance::pet_id_.empty()) {
          ShowScript(u"0000223",
                     WzResource::LoadMSString(
                         u"TrainerFrod/t2",
                         u"嗯……你真的带宠物来了吗？\n"
                         u"这里可是宠物障碍训练场，没带宠物来做什么？"));
          return;
        }
        TakeItemCount(u"04031035", 1);
        const auto id = static_cast<uint32_t>(std::stoi(
            std::string{PetGameInstance::pet_id_.begin(),
                        PetGameInstance::pet_id_.end()}));
        auto& state = PetGameInstance::pets_[id];
        state.closeness = std::min(30000, state.closeness + 8);
        ShowScript(u"0000223", WzResource::LoadMSString(
                                   u"TrainerFrod/t3",
                                   u"怎么样？是不是感觉和宠物更亲近了？\n"
                                   u"有空再来训练吧。"));
      });
}

// ---- 工匠大师（参考 Maple.GD 503/504/303/208）：完成见习任务后开放
// 五条问答，回答完返回菜单。----

void CraftMenu(const std::u16string& npc_id, const std::u16string* questions,
               const std::u16string* answers, int count);

void CraftAnswer(const std::u16string& npc_id, const std::u16string* questions,
                 const std::u16string* answers, int count) {
  const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
  if (sel < 0 || sel >= count) {
    return;
  }
  ShowScript(npc_id, answers[sel], NpcDlgUiSystem::NpcDlgButton::kOk,
             [npc_id, questions, answers, count] {
               CraftMenu(npc_id, questions, answers, count);
             });
}

void CraftMenu(const std::u16string& npc_id, const std::u16string* questions,
               const std::u16string* answers, int count) {
  std::u16string text =
      WzResource::LoadMSString(u"CraftMenu/t0", u"想了解什么？");
  for (int i = 0; i < count; ++i) {
    text += u"\n#L" + Num(static_cast<uint64_t>(i)) + u"#" + questions[i] +
            u"#l";
  }
  ShowSelect(npc_id, text, [npc_id, questions, answers, count] {
    CraftAnswer(npc_id, questions, answers, count);
  });
  NpcDlgUiSystem::max_select_ = static_cast<int8_t>(count - 1);
}

// done_quest：见习任务 id；未完成时显示 NPC 的 String d0。
void CraftMaster(std::any, const std::u16string& npc_id,
                 const char16_t* done_quest, const std::u16string& prompt,
                 const std::u16string* questions, const std::u16string* answers,
                 int count) {
  if (!QuestCompleted(done_quest)) {
    std::u16string text = NpcGameInstance::LoadNpcText(npc_id, u"d0");
    if (text.empty()) {
      text = WzResource::LoadMSString(u"CraftMaster/t0",
                                      u"先去完成见习任务，再来找我吧。");
    }
    ShowScript(npc_id, text);
    return;
  }
  ShowScript(npc_id, prompt, NpcDlgUiSystem::NpcDlgButton::kOk,
             [npc_id, questions, answers, count] {
               CraftMenu(npc_id, questions, answers, count);
             });
}

// 503 Mr. Thunder：武器制作大师（见习任务 80011）。
void MrThunder503(std::any data) {
  static const std::u16string kQuestions[] = {
      WzResource::LoadMSString(u"MrThunder503/t0", u"武器制作到底是什么？"),
      WzResource::LoadMSString(u"MrThunder503/t1", u"怎么提升武器制作等级？"),
      WzResource::LoadMSString(u"MrThunder503/t2", u"武器制作的材料怎么获得？"),
      WzResource::LoadMSString(u"MrThunder503/t3", u"武器制作台是什么？"),
      WzResource::LoadMSString(u"MrThunder503/t4",
                               u"单手武器制作催化剂是什么？"),
  };
  static const std::u16string kAnswers[] = {
      WzResource::LoadMSString(u"MrThunder503/t5",
                               u"武器制作就是用精炼过的金属打造强力武器。\n"
                               u"强大的冒险者，当然要配一把好武器，对吧？"),
      WzResource::LoadMSString(
          u"MrThunder503/t6",
          u"想提升武器制作，道理很简单：不断制作、不断练习、积累经验。\n"
          u"没有什么比反复练习更好的老师。偶尔帮帮村民，也能学到一点知识。"),
      WzResource::LoadMSString(
          u"MrThunder503/t7",
          u"武器制作需要的精炼金属大多来自锻造。\n"
          u"也就是说，武器制作和锻造是相辅相成的。帮村民做事也会得到材料，"
          u"实在懒得收集，也可以找其他冒险者买，哈哈！"),
      WzResource::LoadMSString(
          u"MrThunder503/t8",
          u"要用生产技能做东西，就得有合适的工具。\n"
          u"武器制作需要#b武器制作台#k。记住，维多利亚岛只有勇士部落和废弃"
          u"都市能使用武器制作台。"),
      WzResource::LoadMSString(
          u"MrThunder503/t9",
          u"哦？你已经听说单手武器制作催化剂了？我喜欢这份热情。\n"
          u"它能在制作时改变装备属性，不过很不稳定，结果有时会让人失望——"
          u"但用得好，也许能做出超乎想象的东西。"),
  };
  CraftMaster(data, u"0000503", u"80011",
              WzResource::LoadMSString(
                  u"MrThunder503/t10",
                  u"你一直在练武器制作吧？有什么想知道的，尽管问。"),
              kQuestions, kAnswers, 5);
}

// 504 Silas Irons：锻造大师（见习任务 80008）。
void SilasIrons504(std::any data) {
  static const std::u16string kQuestions[] = {
      WzResource::LoadMSString(u"SilasIrons504/t0", u"锻造到底是什么？"),
      WzResource::LoadMSString(u"SilasIrons504/t1", u"怎么提升锻造等级？"),
      WzResource::LoadMSString(u"SilasIrons504/t2", u"锻造的材料怎么获得？"),
      WzResource::LoadMSString(u"SilasIrons504/t3", u"铁砧是什么？"),
      WzResource::LoadMSString(u"SilasIrons504/t4", u"防具制作催化剂是什么？"),
  };
  static const std::u16string kAnswers[] = {
      WzResource::LoadMSString(u"SilasIrons504/t5",
                               u"锻造就是熔炼原矿石、打造各种防具的技能。\n"
                               u"金属与火焰相遇的时候，简直像魔法一样。"),
      WzResource::LoadMSString(
          u"SilasIrons504/t6",
          u"想提升锻造，基础方法很简单：不断制作，在练习中积累经验。\n"
          u"掌握一门手艺，没有什么比重复更好的方法。帮帮村民，有时也能学到"
          u"一些知识。"),
      WzResource::LoadMSString(
          u"SilasIrons504/t7",
          u"锻造需要的矿石大多来自打怪，帮村民做事也能得到材料。\n"
          u"有些材料还可以通过武器制作获得。如果收集太麻烦，也可以找其他"
          u"冒险者购买。"),
      WzResource::LoadMSString(
          u"SilasIrons504/t8",
          u"要用生产技能制作物品，就需要合适的工具。\n"
          u"锻造需要#b铁砧#k。记住，整个维多利亚岛只有勇士部落这里能用铁砧。"),
      WzResource::LoadMSString(
          u"SilasIrons504/t9",
          u"你已经听说防具制作催化剂了？我喜欢这份热情。\n"
          u"它能在制作时改变装备属性，非常不稳定，结果有时会让人失望——"
          u"但只要运气和手艺够好，也许能做出远超预期的东西。"),
  };
  CraftMaster(
      data, u"0000504", u"80008",
      WzResource::LoadMSString(u"SilasIrons504/t10",
                               u"你一直在练锻造吧？有什么好奇的，尽管问。"),
      kQuestions, kAnswers, 5);
}

// 208 Vicious：木工大师（见习任务 80017）。
void Vicious208(std::any data) {
  static const std::u16string kQuestions[] = {
      WzResource::LoadMSString(u"Vicious208/t0", u"木工到底是什么？"),
      WzResource::LoadMSString(u"Vicious208/t1", u"怎么提升木工等级？"),
      WzResource::LoadMSString(u"Vicious208/t2", u"木工的材料怎么获得？"),
      WzResource::LoadMSString(u"Vicious208/t3", u"木工台是什么？"),
      WzResource::LoadMSString(u"Vicious208/t4", u"双手武器制作催化剂是什么？"),
  };
  static const std::u16string kAnswers[] = {
      WzResource::LoadMSString(
          u"Vicious208/t5",
          u"木工是把加工过的木材做成各种消耗品和武器的技能。\n"
          u"柔软又结实——这里面有种近乎魔法的东西。"),
      WzResource::LoadMSString(
          u"Vicious208/t6",
          u"想提升木工，基础方法很简单：不断制作，在练习中积累经验。\n"
          u"没有什么比重复更可靠的路。偶尔帮帮村民，也能学到一点他们的知识。"),
      WzResource::LoadMSString(
          u"Vicious208/t7",
          u"木工需要的木材大多来自打怪，帮村民做事也能得到材料。\n"
          u"有些材料还能通过裁缝或武器制作获得。如果嫌麻烦，也可以找其他"
          u"冒险者购买。"),
      WzResource::LoadMSString(
          u"Vicious208/t8",
          u"要用生产技能制作物品，就需要合适的工具。\n"
          u"木工需要#b木工台#k。维多利亚岛上，射手村和魔法密林都有木工台。"),
      WzResource::LoadMSString(
          u"Vicious208/t9",
          u"你已经听说双手武器制作催化剂了？消息很灵通啊。\n"
          u"它能在制作时改变装备属性，非常不稳定，结果有时会让人失望——"
          u"但处理得好，也许能做出超乎想象的东西。"),
  };
  CraftMaster(
      data, u"0000208", u"80017",
      WzResource::LoadMSString(u"Vicious208/t10",
                               u"你一直在练木工吧？有什么想知道的，尽管问。"),
      kQuestions, kAnswers, 5);
}

// 303 Francois：裁缝大师（见习任务 80014）。
void Francois303(std::any data) {
  static const std::u16string kQuestions[] = {
      WzResource::LoadMSString(u"Francois303/t0", u"裁缝到底是什么？"),
      WzResource::LoadMSString(u"Francois303/t1", u"怎么提升裁缝等级？"),
      WzResource::LoadMSString(u"Francois303/t2", u"裁缝的材料怎么获得？"),
      WzResource::LoadMSString(u"Francois303/t3", u"缝纫机是什么？"),
      WzResource::LoadMSString(u"Francois303/t4", u"防具制作催化剂是什么？"),
  };
  static const std::u16string kAnswers[] = {
      WzResource::LoadMSString(u"Francois303/t5",
                               u"裁缝是用加工过的纤维制作精致布甲的技能。\n"
                               u"可以说，这是实用与美观相遇的地方。"),
      WzResource::LoadMSString(
          u"Francois303/t6",
          u"想提升裁缝等级，基础方法很简单：不断制作，在稳定练习中积累经验。\n"
          u"掌握一门手艺，没有什么比重复更可靠。偶尔帮帮镇上的居民，也许"
          u"还能分到一点他们的知识。"),
      WzResource::LoadMSString(
          u"Francois303/t7",
          u"裁缝需要的纤维大多来自打怪，帮村民做事也能得到材料。\n"
          u"有些材料还能通过附魔获得。如果这些都太麻烦，找其他冒险者购买"
          u"也是个办法。"),
      WzResource::LoadMSString(
          u"Francois303/t8",
          u"要用生产技能制作物品，就需要合适的工具。\n"
          u"裁缝需要#b缝纫机#k。记住，维多利亚岛上只有魔法密林这里能用"
          u"缝纫机。"),
      WzResource::LoadMSString(
          u"Francois303/t9",
          u"你已经听说过防具制作催化剂了？哼，这份主动倒不坏。\n"
          u"它能在制作时改变装备属性，非常不稳定，结果有时会让人失望——"
          u"但处理得当，也许能做出超乎预期的东西。"),
  };
  CraftMaster(
      data, u"0000303", u"80014",
      WzResource::LoadMSString(u"Francois303/t10",
                               u"你一直在练裁缝吧？有什么想了解的，尽管问。"),
      kQuestions, kAnswers, 5);
}

// 酒店前台：提供桑拿服务。
void HotelReceptionist(std::any) {
  ShowSelect(u"0000606",
             WzResource::LoadMSString(u"HotelReceptionist/t0",
                                      u"欢迎来到密林酒店！\n"
                                      u"狩猎累了的话，来泡个桑拿放松一下吧。\n"
                                      u"#L0#普通桑拿（499 金币）#l\n"
                                      u"#L1#VIP 桑拿（999 金币）#l"),
             [] {
               const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
               if (sel == 0) {
                 PayAndWarp(499, 10005002, u"0000606");
               } else {
                 PayAndWarp(999, 10005003, u"0000606");
               }
             });
}

// 弗洛里娜海滩的返程导游（NPC 801，参考 Maple.GD 0000801.gd）：
// 送玩家回 Pason 记下的出发地图（默认利特港），不是去海滩。
void Pison(std::any) {
  const uint32_t home = florina_home_;
  ShowSelect(u"0000801",
             WzResource::LoadMSString(
                 u"Pison/t0", u"想离开#b#m10007000##k吗？我可以送你回#b#m") +
                 Num(home) +
                 WzResource::LoadMSString(
                     u"Pison/t1",
                     u"##k。\n#L0#现在就回去。#l\n#L1#我想再待一会儿。#l"),
             [] {
               const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
               if (sel != 0) {
                 ShowScript(u"0000801",
                            WzResource::LoadMSString(
                                u"Pison/t2",
                                u"看来你在这里还有事要办。\n"
                                u"在#b#m10007000##k多放松一会儿也不错。"));
                 return;
               }
               ShowScript(
                   u"0000801",
                   WzResource::LoadMSString(u"Pison/t3", u"你确定要回#b#m") +
                       Num(florina_home_) +
                       WzResource::LoadMSString(u"Pison/t4", u"##k吗？"),
                   NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
                   [] {
                     const uint32_t home = florina_home_;
                     NpcDlgUiSystem::Close();
                     SceneSystemInstance::EnterPrepare(home, u"sp", 0);
                   },
                   CloseDialog);
             });
}

// 利特港的旅游向导（NPC 112，参考 Maple.GD 0000112.gd）：
// 10 级以上、付 1500 金币送去弗洛里娜海滩，并记住出发地图。
void Pason(std::any) {
  const auto& self = CharacterGameInstance::self_;
  if (self.level < 10) {
    ShowScript(
        u"0000112",
        WzResource::LoadMSString(
            u"Pason/t0",
            u"你听说过#b#m10007000##k吗？那是利特港附近一片海景绝佳的海滩。\n"
            u"不过……你看起来还太弱了，至少要到 10 级才能撑过这趟旅程。"));
    return;
  }
  ShowSelect(
      u"0000112",
      WzResource::LoadMSString(
          u"Pason/t1",
          u"你听说过#b#m10007000##k吗？那是利特港附近一片海景绝佳的海滩。\n"
          u"只要#b1500 金币#k，我就带你过去。\n"
          u"#L0##b我付 1500 金币。#l\n#L1#没兴趣。#l#k"),
      [] {
        const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
        if (sel != 0) {
          ShowScript(u"0000112",
                     WzResource::LoadMSString(u"Pason/t2",
                                              u"看来你还有事情要办。\n"
                                              u"等你准备好了，再来找我吧。"));
          return;
        }
        ShowScript(
            u"0000112",
            WzResource::LoadMSString(
                u"Pason/t3",
                u"你确定要付#b1500 金币#k去#b#m10007000##k吗？\n"
                u"那里附近的怪物至少 38 级，可要小心。"),
            NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
            [] {
              if (PackageGameInstance::meso_ < 1500) {
                ShowScript(u"0000112", WzResource::LoadMSString(
                                           u"Pason/t4",
                                           u"金币好像不够。\n"
                                           u"卖掉点东西或者去打怪攒钱吧。"));
                return;
              }
              PackageGameInstance::meso_ -= 1500;
              florina_home_ = SceneSystemInstance::map_id_;
              NpcDlgUiSystem::Close();
              SceneSystemInstance::EnterPrepare(10007000, u"sp", 0);
            },
            CloseDialog);
      });
}
void Npc800008(std::any) {
  ShowScript(u"0800008", WzResource::LoadMSString(u"Npc800008/t0",
                                                  u"这里没有你需要做的事。"));
}

// ========================================================================
// 任务/剧情 NPC
// ========================================================================

void Chunji900014(std::any) {
  ShowScript(u"0900014",
             WzResource::LoadMSString(u"Chunji900014/t0",
                                      u"陌生人……别管我，让我一个人待着。"));
}
void Harry900016(std::any) {
  ShowScript(u"0900016", WzResource::LoadMSString(
                             u"Harry900016/t0",
                             u"哈利在这里等你很久了。\n有什么需要帮忙的吗？"));
}
void Paul900010(std::any) {
  ShowScript(u"0900010",
             WzResource::LoadMSString(
                 u"Paul900010/t0",
                 u"活动还没开始，或者你最近 24 小时内已经参加过这个活动了。\n"
                 u"请稍后再来！"));
}
void Vikoon900011(std::any) {
  ShowScript(u"0900011", WzResource::LoadMSString(
                             u"Vikoon900011/t0",
                             u"你好，我是维克翁。\n你准备好面对挑战了吗？"));
}
void Pietro900012(std::any) {
  ShowScript(u"0900012",
             WzResource::LoadMSString(u"Pietro900012/t0",
                                      u"皮耶特罗在这里。\n需要什么帮助吗？"));
}
void Pietra900013(std::any) {
  ShowScript(u"0900013",
             WzResource::LoadMSString(u"Pietra900013/t0",
                                      u"我是皮耶特拉。\n旅途愉快！"));
}
void Pickall900015(std::any) {
  std::u16string text = NpcGameInstance::LoadNpcText(u"0900015", u"d0");
  if (text.empty()) {
    text = WzResource::LoadMSString(
        u"Pickall900015/t0", u"我是开锁大师皮卡尔。\n需要开锁的话可以找我。");
  }
  ShowScript(u"0900015", text);
}
void Prison800016(std::any) {
  ShowScript(u"0800016", WzResource::LoadMSString(
                             u"Prison800016/t0",
                             u"你被带到监狱来了。\n在这里好好反省一下吧。"));
}

// 耐心森林（Forest of Patience）入口，参考 Maple.GD 0000306 / 0000314 /
// 0000315 / 0000316：按 Sabitrama 的采药任务（10509/10510）收费或免费放行，
// 尽头采到任务道具或随机矿石后送回埃利尼亚。
void PatienceEnter306(std::any) {
  const auto level = CharacterGameInstance::self_.level;
  auto charge = [level](uint64_t per_level, uint32_t map,
                        const std::u16string& question) {
    const uint64_t price = static_cast<uint64_t>(level) * per_level;
    ShowScript(
        u"0000306",
        question +
            WzResource::LoadMSString(u"PatienceEnter306/t0", u"\n需要#r") +
            Num(price) +
            WzResource::LoadMSString(u"PatienceEnter306/t1", u"#k 金币。"),
        NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
        [price, map] {
          if (PackageGameInstance::meso_ < price) {
            ShowScript(
                u"0000306",
                WzResource::LoadMSString(u"PatienceEnter306/t2",
                                         u"金币不够。\n至少要带够#r") +
                    Num(price) +
                    WzResource::LoadMSString(u"PatienceEnter306/t3",
                                             u"#k 金币，别指望我给你打折。"));
            return;
          }
          PackageGameInstance::meso_ -= price;
          NpcDlgUiSystem::Close();
          SceneSystemInstance::EnterPrepare(map, u"sp", 0);
        },
        CloseDialog);
  };
  if (QuestStarted(u"10510")) {
    charge(200, 10002042,
           WzResource::LoadMSString(
               u"PatienceEnter306/t4",
               u"又是你啊……是#b#p603##k又让你来采药吗？\n"
               u"里面很危险，不过付#r金币#k的话，我可以让你进去。"));
  } else if (QuestCompleted(u"10510")) {
    ShowScript(u"0000306",
               WzResource::LoadMSString(u"PatienceEnter306/t5",
                                        u"又是你啊，上次你居然平安通过了。\n"
                                        u"这次免费让你进去，慢慢找吧。"),
               NpcDlgUiSystem::NpcDlgButton::kOk,
               [] { SceneSystemInstance::EnterPrepare(10002042, u"sp", 0); });
  } else if (QuestStarted(u"10509")) {
    charge(100, 10002040,
           WzResource::LoadMSString(
               u"PatienceEnter306/t6",
               u"你是受#b#p603##k所托来采药的吗？\n"
               u"这片地是我父亲留下的，本来不能让外人进……不过付#r金币#k的话，"
               u"就另当别论了。"));
  } else if (QuestCompleted(u"10509")) {
    ShowScript(u"0000306",
               WzResource::LoadMSString(u"PatienceEnter306/t7",
                                        u"又是你啊，上次你居然平安通过了。\n"
                                        u"这次免费让你进去，慢慢找吧。"),
               NpcDlgUiSystem::NpcDlgButton::kOk,
               [] { SceneSystemInstance::EnterPrepare(10002040, u"sp", 0); });
  } else {
    ShowScript(u"0000306",
               WzResource::LoadMSString(
                   u"PatienceEnter306/t8",
                   u"你想进去？你大概是听说里面有珍贵的药草吧。\n"
                   u"可我总不能让你这种连这片地是谁的都不知道的陌生人进去，"
                   u"抱歉。"));
  }
}

void PatienceOut314(std::any) {
  ShowScript(
      u"0000314",
      WzResource::LoadMSString(
          u"PatienceOut314/t0",
          u"想离开这里？这个地方确实很折磨人……\n"
          u"不过记住，从我这里出去的话，任务要重新开始。还要走吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [] {
        NpcDlgUiSystem::Close();
        SceneSystemInstance::EnterPrepare(10002000, u"sp", 0);
      },
      [] {
        ShowScript(u"0000314", WzResource::LoadMSString(
                                   u"PatienceOut314/t1",
                                   u"要从头再来一遍确实很讨厌吧？\n"
                                   u"再坚持一下，越探索就越熟悉这里。"));
      });
}

void PatienceFlower315(std::any) {
  const auto level = CharacterGameInstance::self_.level;
  if (level < 25) {
    ShowScript(u"0000315",
               WzResource::LoadMSString(u"PatienceFlower315/t0",
                                        u"花丛中有几朵散发着神秘气息的花，\n"
                                        u"但那层光晕让你没法摘下来。"));
    return;
  }
  if (QuestStarted(u"10509")) {
    ShowScript(
        u"0000315",
        WzResource::LoadMSString(u"PatienceFlower315/t1",
                                 u"要把#b#t4031025##k带走吗？"),
        NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
        [] {
          if (!GiveItem(u"04031025", 1)) {
            return;
          }
          NpcDlgUiSystem::Close();
          SceneSystemInstance::EnterPrepare(10002000, u"sp", 0);
        },
        CloseDialog);
  } else if (QuestCompleted(u"10509")) {
    static const char16_t* const kOres[] = {
        u"04010000", u"04010001", u"04010002", u"04010003", u"04010004",
        u"04010005", u"04020000", u"04020001", u"04020002", u"04020003",
        u"04020004", u"04020005", u"04020006",
    };
    if (!GiveItem(PickRandom(kOres, std::size(kOres)), 2)) {
      return;
    }
    NpcDlgUiSystem::Close();
    SceneSystemInstance::EnterPrepare(10002000, u"sp", 0);
  } else {
    ShowScript(u"0000315",
               WzResource::LoadMSString(
                   u"PatienceFlower315/t2",
                   u"花丛里有些散发着神秘气息的花，\n"
                   u"但你还没听#b#p603##k说明该采哪些，不能乱摘。"));
  }
}

void PatienceHerb316(std::any) {
  const auto level = CharacterGameInstance::self_.level;
  if (level < 50) {
    ShowScript(u"0000316",
               WzResource::LoadMSString(u"PatienceHerb316/t0",
                                        u"草药丛里有一些带着神秘力量的根，\n"
                                        u"但一层奇怪的光晕让你没法拔出来。"));
    return;
  }
  if (QuestStarted(u"10510")) {
    ShowScript(
        u"0000316",
        WzResource::LoadMSString(u"PatienceHerb316/t1",
                                 u"要把#b#t4031026##k带走吗？"),
        NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
        [] {
          if (!GiveItem(u"04031026", 1)) {
            return;
          }
          NpcDlgUiSystem::Close();
          SceneSystemInstance::EnterPrepare(10002000, u"sp", 0);
        },
        CloseDialog);
  } else if (QuestCompleted(u"10510")) {
    static const char16_t* const kOres[] = {u"04020007", u"04020008",
                                            u"04010006"};
    if (!GiveItem(PickRandom(kOres, std::size(kOres)), 2)) {
      return;
    }
    NpcDlgUiSystem::Close();
    SceneSystemInstance::EnterPrepare(10002000, u"sp", 0);
  } else {
    ShowScript(u"0000316",
               WzResource::LoadMSString(
                   u"PatienceHerb316/t2",
                   u"草药丛里有一些带着神秘力量的根，\n"
                   u"但#b#p603##k什么都没说明，你不知道该拔哪一种。"));
  }
}

// ========================================================================
// 迷宫/副本 NPC
// ========================================================================

// ========================================================================
// 组队任务（Kerning PQ）—— 参考 Maple.GD 的 KerningPartyQuest / 0800000.gd，
// 但阶段判定放在客户端队长的脚本里（本工程服务端不权威）。
// ========================================================================

namespace {

// 背包里某道具的总数（跨所有分页）。
uint32_t PqItemCount(const std::u16string& id) {
  return PackageGameInstance::LoadItemNum(id);
}

// 从背包扣除 count 个道具；不足返回 false。
bool PqTakeItem(const std::u16string& id, uint32_t count) {
  if (count == 0) {
    return true;
  }
  if (PqItemCount(id) < count) {
    return false;
  }
  uint32_t left = count;
  for (auto& tab : PackageGameInstance::data_) {
    for (auto it = tab.begin(); it != tab.end();) {
      if ((*it)->id != id) {
        ++it;
        continue;
      }
      const uint32_t have = ItemGameInstance::LoadItemNum(*it);
      const uint32_t take = std::min(have, left);
      ItemGameInstance::DecItemNum(*it, take);
      left -= take;
      if (ItemGameInstance::LoadItemNum(*it) == 0) {
        it = tab.erase(it);
      } else {
        ++it;
      }
      if (left == 0) {
        return true;
      }
    }
  }
  return left == 0;
}

// 发一个可用道具（客户端结算，服务端不权威）。
// 返回 false = 背包放不下（已弹「格子空间不足」）。调用方必须判返回值：
// 原来这里丢弃了 AddNewItem 的结果，PQ 里"先扣入场券再发通行证"的流程在
// 背包满时会白扣票且没有任何提示。
bool PqAddItem(const std::u16string& id, uint32_t num) {
  auto item = ItemGameInstance::LoadItem(id, num);
  if (PackageGameInstance::AddNewItem(item).has_value()) {
    return true;
  }
  NoticeUiSystem::OpenNoSpace(item->type);
  return false;
}

// 过关/失败的整屏特效（素材在 Map.wz 的 Effect.img/quest/party 下）。
void PqScreenEffect(const std::u16string& path) {
  GameEffect effect;
  effect.id = path;
  effect.type = GameEffect::EffectType::kEffect;
  effect.delay = Window::dt_now_;
  effect.pos = SDL_FPoint{
      static_cast<float>(CameraGameInstance::camera_.x +
                         CameraGameInstance::camera_.w / 2),
      static_cast<float>(CameraGameInstance::camera_.y +
                         CameraGameInstance::camera_.h / 2)};
  effect.z = true;
  EffectGameInstance::data_[7].emplace_back(std::move(effect));
}
// 过关/失败：整屏特效 + 音效一起播（参考项目 field_effect SCREEN + SOUND）。
void PqPlay(const std::u16string& sound) {
  PqScreenEffect(sound == u"Party1/Failed" ? u"Effect.img/quest/party/wrong"
                                          : u"Effect.img/quest/party/clear");
  AudioGameInstance::PlayNow(sound);
}


// 队员当前所在的 area 序号（升序、去重）：队长脚本用自己 + 视野内队员的位置。
std::vector<uint32_t> PqOccupiedAreas(uint32_t map_id,
                                     const std::vector<uint64_t>& members) {
  std::vector<uint32_t> occupied;
  const auto areas = MapInfoGameInstance::LoadAreas(map_id);
  if (areas.empty()) {
    return occupied;
  }
  const auto hit = [&areas](SDL_FPoint pos) -> std::optional<uint32_t> {
    for (uint32_t i = 0; i < areas.size(); ++i) {
      const auto& a = areas[i];
      if (pos.x >= a.x && pos.x <= a.x + a.w && pos.y >= a.y &&
          pos.y <= a.y + a.h) {
        return i;
      }
    }
    return std::nullopt;
  };
  for (uint64_t id : members) {
    SDL_FPoint pos{};
    if (id == ServerMain::local_addr_) {
      pos = CharacterGameInstance::self_.pos;
    } else {
      auto it = CharacterGameInstance::others_.find(id);
      if (it == CharacterGameInstance::others_.end()) {
        continue;  // 不在视野里，无法判定
      }
      pos = it->second.g_character.pos;
    }
    if (auto area = hit(pos); area.has_value()) {
      occupied.push_back(*area);
    }
  }
  std::sort(occupied.begin(), occupied.end());
  occupied.erase(std::unique(occupied.begin(), occupied.end()),
                 occupied.end());
  return occupied;
}

std::vector<uint64_t> PqPartyMembers(uint64_t client_id) {
  const auto party = ServerPartyInstance::LoadClientParty(client_id);
  if (!party.has_value()) {
    return {client_id};
  }
  return party->client_ids;
}

}  // namespace

void PQEnter800000(std::any) {
  const uint64_t me = ServerMain::local_addr_;
  uint32_t stage = 0;
  if (!ServerPartyQuestSystem::InRun(me, &stage, nullptr)) {
    // 参考 Maple.GD PartyQuests.start_kpq：队长带队、恰好 4 人、21 级以上。
    const PartyQuestStart result = ServerPartyQuestSystem::TryEnter(me);
    if (result == PartyQuestStart::kStarted) {
      return;
    }
    ShowScript(u"0800000", ServerPartyQuestSystem::ReasonText(result));
    return;
  }
  const auto members = PqPartyMembers(me);
  const uint64_t leader = members.empty() ? me : members.front();
  const bool is_leader = leader == me;

  if (stage == 1) {
    // 第 1 关：收集与本队员问题对应数量的入场券，换一张通行证。
    if (!ServerPartyQuestSystem::IsPassed(me)) {
      const uint32_t question = ServerPartyQuestSystem::LoadQuestion(me);
      const uint32_t need =
          ServerPartyQuestSystem::LoadQuestionAnswer(question);
      const uint32_t have = PqItemCount(u"04001001");
      if (have < need) {
        const std::string need_text = std::to_string(need);
        const std::string have_text = std::to_string(have);
        ShowScript(
            u"0800000",
            ServerPartyQuestSystem::LoadQuestionText(question) +
                WzResource::LoadMSString(u"PQEnter800000/t0", u"\n需要 ") +
                std::u16string(need_text.begin(), need_text.end()) +
                WzResource::LoadMSString(u"PQEnter800000/t1",
                                         u" 张入场券，你带着 ") +
                std::u16string(have_text.begin(), have_text.end()) +
                WzResource::LoadMSString(u"PQEnter800000/t2", u" 张。"));
        return;
      }
      // 先发通行证、再扣入场券：背包 Etc 页满时 PqAddItem 会弹「格子空间不足」
      // 并返回 false，这时绝不能扣票。
      if (!PqAddItem(u"04001002", 1)) {
        return;
      }
      PqTakeItem(u"04001001", need);
      ServerPartyQuestSystem::MarkPassed(me);
      PqPlay(u"Party1/Clear");
      ShowScript(u"0800000",
                 WzResource::LoadMSString(
                     u"PQEnter800000/t3",
                     u"通行证到手了。\n把通行证交给队长，由队长一起交给我。"));
      return;
    }
    if (!is_leader) {
      ShowScript(u"0800000", WzResource::LoadMSString(
                                 u"PQEnter800000/t4",
                                 u"你的通行证已经交过了，等队长统一交给我。"));
      return;
    }
    // 队长交付：全队都拿到通行证；或者在非权威模型下，队长自己带够
    // （队员数 - 1）张通行证，代全队交付。
    const uint32_t member_count =
        static_cast<uint32_t>(members.size() == 0 ? 1 : members.size());
    if (ServerPartyQuestSystem::LoadPassedCount(me) < member_count) {
      const uint32_t need = member_count > 0 ? member_count - 1 : 0;
      if (!PqTakeItem(u"04001002", need)) {
        ServerPartyQuestSystem::MarkPassed(me);
        ShowScript(u"0800000",
                   WzResource::LoadMSString(
                       u"PQEnter800000/t5",
                       u"还差队员的通行证。\n带上通行证的队员先来找我登记。"));
        return;
      }
      for (uint64_t id : members) {
        ServerPartyQuestSystem::MarkPassed(id);
      }
    }
    if (ServerPartyQuestSystem::HandInPasses(me)) {
      PqPlay(u"Party1/Clear");
      ShowScript(u"0800000", WzResource::LoadMSString(
                                 u"PQEnter800000/t6",
                                 u"第 1 关通过！\n从 next00 传送门去下一关。"));
    } else {
      ShowScript(u"0800000", WzResource::LoadMSString(u"PQEnter800000/t7",
                                                      u"通行证还没齐。"));
    }
    return;
  }

  if (stage >= 2 && stage <= 4) {
    // 第 2~4 关：三名队员站到正确的站位上，由队长来核对。
    if (!is_leader) {
      ShowScript(u"0800000",
                 WzResource::LoadMSString(
                     u"PQEnter800000/t8",
                     u"站位解谜由队长来核对。\n先和队友站到三处站位上吧。"));
      return;
    }
    const auto occupied =
        PqOccupiedAreas(SceneSystemInstance::map_id_, members);
    if (occupied.size() != 3) {
      ShowScript(
          u"0800000",
          WzResource::LoadMSString(
              u"PQEnter800000/t9",
              u"需要正好三名队员各站一个站位。\n现在对不上，再调整一下。"));
      return;
    }
    if (ServerPartyQuestSystem::CheckSpots(me, occupied)) {
      PqPlay(u"Party1/Clear");
      ShowScript(u"0800000", WzResource::LoadMSString(
                                 u"PQEnter800000/t10",
                                 u"站位正确！\n从 next00 传送门去下一关。"));
    } else {
      PqPlay(u"Party1/Failed");
      ShowScript(u"0800000",
                 WzResource::LoadMSString(u"PQEnter800000/t11",
                                          u"站位不对。\n再试一次吧。"));
    }
    return;
  }

  if (stage == 5) {
    // 第 5 关：队长交 10 张通行证（boss 掉落）。
    if (!is_leader) {
      ShowScript(u"0800000",
                 WzResource::LoadMSString(u"PQEnter800000/t12",
                                          u"这一关由队长交付 10 张通行证。"));
      return;
    }
    const uint32_t have = PqItemCount(u"04001002");
    if (!ServerPartyQuestSystem::HandInBossPasses(me, have)) {
      ShowScript(u"0800000",
                 WzResource::LoadMSString(u"PQEnter800000/t13",
                                          u"还需要 10 张通行证（首领掉落）。"));
      return;
    }
    PqTakeItem(u"04001002", kKpqBossPasses);
    PqPlay(u"Party1/Clear");
    ShowScript(u"0800000",
               WzResource::LoadMSString(
                   u"PQEnter800000/t14",
                   u"第 5 关通过！\n奖励关在前面，时间到了会送你们出去。"));
    return;
  }

  ShowScript(u"0800000",
             WzResource::LoadMSString(u"PQEnter800000/t15",
                                      u"奖励关。\n时间到了会送你们去出口。"));
}

void PQExit800002(std::any) {
  // 中途放弃：全队送到 80000600。
  ServerPartyQuestSystem::Leave(ServerMain::local_addr_, true);
}

void PQPlay800001(std::any) {
  uint32_t stage = 0;
  uint64_t remain = 0;
  if (!ServerPartyQuestSystem::InRun(ServerMain::local_addr_, &stage,
                                     &remain)) {
    ShowScript(u"0800001",
               WzResource::LoadMSString(u"PQPlay800001/t0",
                                        u"现在没有进行中的组队任务。"));
    return;
  }
  const std::string stage_text = std::to_string(stage == 0 ? 0 : stage);
  const std::string sec_text = std::to_string(remain / 1000);
  ShowScript(
      u"0800001",
      WzResource::LoadMSString(u"PQPlay800001/t1", u"组队任务进行中：第 ") +
          std::u16string(stage_text.begin(), stage_text.end()) +
          WzResource::LoadMSString(u"PQPlay800001/t2", u" 阶段，剩余 ") +
          std::u16string(sec_text.begin(), sec_text.end()) +
          WzResource::LoadMSString(
              u"PQPlay800001/t3",
              u" 秒。\n过关后从 next00 传送门进入下一阶段。"));
}

// 地铁施工工地的宝箱（参考 Maple.GD subway_chest.gd / 0000420-422）：
// 对应 Shumi 任务进行中给任务物品，任务完成后给 2 个随机矿石，未接任务给 1 个，
// 拿完送回售票处 10003060。
namespace {

struct SubwayChestCfg {
  const char16_t* npc;
  const char16_t* quest;
  const char16_t* item;
  const char16_t* const* ores;
  size_t ore_count;
};

void SubwayChest(const SubwayChestCfg& cfg) {
  auto warp = [] {
    NpcDlgUiSystem::Close();
    SceneSystemInstance::EnterPrepare(10003060, u"sp", 0);
  };
  if (PackageGameInstance::LoadItemNum(cfg.item) >= 1) {
    ShowScript(cfg.npc,
               WzResource::LoadMSString(
                   u"SubwayChest/t0",
                   u"你已经拿到了那件东西……\n再往里翻，什么也没有了。"),
               NpcDlgUiSystem::NpcDlgButton::kOk, warp);
    return;
  }
  if (QuestStarted(cfg.quest)) {
    if (!GiveItem(cfg.item, 1)) {
      return;
    }
    ShowScript(
        cfg.npc,
        WzResource::LoadMSString(u"SubwayChest/t1",
                                 u"往宝箱里仔细一看，有件闪闪发光的东西。\n"
                                 u"你伸手把它拿了出来。"),
        NpcDlgUiSystem::NpcDlgButton::kOk, warp);
    return;
  }
  if (!GiveItem(PickRandom(cfg.ores, cfg.ore_count),
                QuestCompleted(cfg.quest) ? 2 : 1)) {
    return;
  }
  ShowScript(cfg.npc,
             WzResource::LoadMSString(u"SubwayChest/t2",
                                      u"往宝箱里仔细一看，找到了几块矿石。\n"
                                      u"你伸手把它们拿了出来。"),
             NpcDlgUiSystem::NpcDlgButton::kOk, warp);
}

}  // namespace

void TreasureChest420(std::any) {
  static const char16_t* const kOres[] = {
      u"04010000", u"04010001", u"04010002",
      u"04010003", u"04010004", u"04010005",
  };
  SubwayChest({u"0000420", u"10312", u"04031039", kOres, std::size(kOres)});
}
void TreasureChest421(std::any) {
  static const char16_t* const kOres[] = {
      u"04020000", u"04020001", u"04020002", u"04020003",
      u"04020004", u"04020005", u"04020006",
  };
  SubwayChest({u"0000421", u"10313", u"04031040", kOres, std::size(kOres)});
}
void TreasureChest422(std::any) {
  static const char16_t* const kOres[] = {u"04010006", u"04020007",
                                          u"04020008"};
  SubwayChest({u"0000422", u"10314", u"04031041", kOres, std::size(kOres)});
}

// 深林耐心（Deep Forest of Patience）的花丛：参考 Maple.GD
// deep_forest_flower.gd。任务进行中给任务花，完成后给随机矿石，然后回
// 沉睡森林（10005000）。
void DeepForestFlower(const std::u16string& npc_id, const char16_t* quest,
                      const std::u16string& flower, uint32_t count,
                      const char16_t* const* rewards, size_t reward_count) {
  const std::u16string flower_text = flower.substr(1);
  if (QuestCompleted(quest)) {
    if (!GiveItem(PickRandom(rewards, reward_count), 2)) {
      return;
    }
    NpcDlgUiSystem::Close();
    SceneSystemInstance::EnterPrepare(10005000, u"sp", 0);
    return;
  }
  if (!QuestStarted(quest)) {
    ShowScript(npc_id,
               WzResource::LoadMSString(u"DeepForestFlower/t0",
                                        u"这里开满了花，唯独不见#b#t") +
                   flower_text +
                   WzResource::LoadMSString(u"DeepForestFlower/t1", u"##k。"));
    return;
  }
  if (PackageGameInstance::LoadItemNum(flower) > 0) {
    ShowScript(
        npc_id,
        WzResource::LoadMSString(u"DeepForestFlower/t2", u"这里开满了#b#t") +
            flower_text +
            WzResource::LoadMSString(
                u"DeepForestFlower/t3",
                u"##k，\n"
                u"但你已经带着一些了，先送去给利特港的约翰吧。"));
    return;
  }
  if (!GiveItem(flower, count)) {
    return;
  }
  NpcDlgUiSystem::Close();
  SceneSystemInstance::EnterPrepare(10005000, u"sp", 0);
}

void Flowers611(std::any) {
  static const char16_t* const kOres[] = {
      u"04010000", u"04010001", u"04010002",
      u"04010003", u"04010004", u"04010005",
  };
  DeepForestFlower(u"0000611", u"10006", u"04031042", 10, kOres,
                   std::size(kOres));
}

void Flowers612(std::any) {
  static const char16_t* const kOres[] = {
      u"04020000", u"04020001", u"04020002", u"04020003",
      u"04020004", u"04020005", u"04020006",
  };
  DeepForestFlower(u"0000612", u"10007", u"04031043", 20, kOres,
                   std::size(kOres));
}

void Flowers613(std::any) {
  static const char16_t* const kOres[] = {u"04010006", u"04020007",
                                          u"04020008"};
  DeepForestFlower(u"0000613", u"10008", u"04031044", 30, kOres,
                   std::size(kOres));
}

// 沉睡森林的入口/出口雕像（参考 Maple.GD 0000609/0000610）。
struct FlowerPath {
  const char16_t* quest;
  const char16_t* flower;
  uint32_t map;
};

const FlowerPath kFlowerPaths[] = {
    {u"10008", u"04031044", 10005044},
    {u"10007", u"04031043", 10005042},
    {u"10006", u"04031042", 10005040},
};

void CrumblingStatue610(std::any) {
  ShowScript(
      u"0000610",
      WzResource::LoadMSString(u"CrumblingStatue610/t0",
                               u"我把手放在雕像上，奇异的光芒包围了我，\n"
                               u"好像要被送回#b#m10005000##k。要回去吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [] {
        NpcDlgUiSystem::Close();
        SceneSystemInstance::EnterPrepare(10005000, u"sp", 0);
      },
      [] {
        ShowScript(u"0000610",
                   WzResource::LoadMSString(u"CrumblingStatue610/t1",
                                            u"我把手拿开，雕像又恢复了平静，\n"
                                            u"好像什么都没发生。"));
      });
}

void MysteriousStatue609(std::any) {
  for (const auto& path : kFlowerPaths) {
    if (!QuestStarted(path.quest) && !QuestCompleted(path.quest)) {
      continue;
    }
    if (PackageGameInstance::LoadItemNum(path.flower) > 0) {
      ShowScript(
          u"0000609",
          WzResource::LoadMSString(u"MysteriousStatue609/t0",
                                   u"我把手放在雕像上，但什么都没发生。\n"
                                   u"大概是身上的#t") +
              std::u16string(path.flower).substr(1) +
              WzResource::LoadMSString(u"MysteriousStatue609/t1",
                                       u"#在和雕像的力量冲突。"));
      return;
    }
    ShowScript(
        u"0000609",
        WzResource::LoadMSString(
            u"MysteriousStatue609/t2",
            u"我把手放在雕像上，奇异的光芒包围了我，\n"
            u"好像要被吸到某个地方去。真的要被传送到未知的地方吗？"),
        NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
        [map = path.map] {
          NpcDlgUiSystem::Close();
          SceneSystemInstance::EnterPrepare(map, u"sp", 0);
        },
        [] {
          ShowScript(u"0000609", WzResource::LoadMSString(
                                     u"MysteriousStatue609/t3",
                                     u"我把手拿开，雕像又恢复了平静，\n"
                                     u"好像什么都没发生。"));
        });
    return;
  }
  ShowScript(u"0000609",
             WzResource::LoadMSString(u"MysteriousStatue609/t4",
                                      u"我把手放在雕像上，但什么都没发生。"));
}

// ========================================================================
// 其他功能 NPC
// ========================================================================

void Alcaster1111(std::any) {
  ShowScript(u"0001111",
             WzResource::LoadMSString(u"Alcaster1111/t0",
                                      u"我是阿尔卡斯。\n有什么可以帮你的吗？"));
}
// 妖精炼金术师 Arwen（参考 Maple.GD 0000304.gd）：40 级以上且已转职的
// 玩家可以用材料 + 金币合成月石 / 星石 / 黑羽。
namespace {

const TradeItem kMoonItems[] = {
    {u"04010100", 1}, {u"04010101", 1}, {u"04010102", 1}, {u"04010103", 1},
    {u"04010104", 1}, {u"04010105", 1}, {u"04010106", 1},
};
const TradeItem kStarItems[] = {
    {u"04020100", 1}, {u"04020101", 1}, {u"04020102", 1}, {u"04020103", 1},
    {u"04020104", 1}, {u"04020105", 1}, {u"04020106", 1}, {u"04020107", 1},
    {u"04020108", 1},
};
const TradeItem kFeatherItems[] = {
    {u"04001008", 1}, {u"04010107", 1}, {u"04020108", 1},
};

struct ArwenRecipe {
  const char16_t* product;
  uint64_t cost;
  const TradeItem* items;
  size_t count;
};

const ArwenRecipe kArwenRecipes[] = {
    {u"04010107", 10000, kMoonItems, std::size(kMoonItems)},
    {u"04020109", 15000, kStarItems, std::size(kStarItems)},
    {u"04031033", 30000, kFeatherItems, std::size(kFeatherItems)},
};

void ArwenTrade(int index) {
  if (index < 0 || index >= static_cast<int>(std::size(kArwenRecipes))) {
    return;
  }
  const ArwenRecipe& recipe = kArwenRecipes[index];
  std::u16string offer =
      WzResource::LoadMSString(u"ArwenTrade/t0", u"要制作#b#t") +
      std::u16string(recipe.product).substr(1) +
      WzResource::LoadMSString(u"ArwenTrade/t1", u"##k吗？\n需要") +
      TradeList(recipe.items, recipe.count) +
      WzResource::LoadMSString(u"ArwenTrade/t2", u"，再加#b") +
      Num(recipe.cost) +
      WzResource::LoadMSString(u"ArwenTrade/t3", u" 金币#k。");
  ShowScript(
      u"0000304", offer, NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [recipe] {
        if (!DoTrade(recipe.cost, recipe.items, recipe.count, recipe.product,
                     1)) {
          ShowScript(u"0000304",
                     WzResource::LoadMSString(
                         u"ArwenTrade/t4",
                         u"材料或金币不够呢。\n先把东西准备齐了再来找我吧。"));
          return;
        }
        ShowScript(u"0000304", WzResource::LoadMSString(
                                   u"ArwenTrade/t5", u"做好了，拿去吧——#b#t") +
                                   std::u16string(recipe.product).substr(1) +
                                   WzResource::LoadMSString(
                                       u"ArwenTrade/t6",
                                       u"##k。\n材料果然还是得用好的才行。"));
      },
      [] {
        ShowScript(u"0000304",
                   WzResource::LoadMSString(u"ArwenTrade/t7",
                                            u"这可不好做，先把材料准备齐吧。"));
      });
}

void ArwenMenu() {
  ShowSelect(
      u"0000304",
      WzResource::LoadMSString(
          u"ArwenMenu/t0",
          u"要做什么？\n#L0##t4010107##l\n#L1##t4020109##l\n"
          u"#L2##t4031033##l"),
      [] { ArwenTrade(static_cast<int>(NpcDlgUiSystem::LoadSelect())); });
}

}  // namespace

void Arwen304(std::any) {
  const auto& self = CharacterGameInstance::self_;
  if (self.job.empty() || self.job == u"0" || self.job == u"000" ||
      self.level < 40) {
    ShowScript(u"0000304",
               WzResource::LoadMSString(
                   u"Arwen304/t0",
                   u"我是妖精们的首席炼金术师。\n"
                   u"妖精本来不该和人类长时间接触……不过我可以给你做点东西，"
                   u"等你足够强了再来吧。"));
    return;
  }
  ShowScript(u"0000304",
             WzResource::LoadMSString(
                 u"Arwen304/t1",
                 u"我是妖精们的首席炼金术师。妖精本来不该和人类长时间接触……\n"
                 u"不过像你这样强的人应该没关系。只要带来材料，我就帮你做特别的"
                 u"道具。"),
             NpcDlgUiSystem::NpcDlgButton::kOk, ArwenMenu);
}

// 药剂师 Eureh（参考 Maple.GD 0000605.gd）：5000 金币 + 两份怪物掉落 +
// 一颗宝石/矿石，一次做 5 个魔法石 / 召唤石。
namespace {

const TradeItem kEurehRecipes[2][4][3] = {
    {
        {{u"04000047", 20}, {u"04000045", 20}, {u"04020101", 1}},
        {{u"04000044", 20}, {u"04000125", 20}, {u"04020106", 1}},
        {{u"04000060", 15}, {u"04000124", 15}, {u"04020105", 1}},
        {{u"04000136", 10}, {u"04000133", 10}, {u"04020103", 1}},
    },
    {
        {{u"04000046", 20}, {u"04000045", 20}, {u"04010101", 1}},
        {{u"04000036", 20}, {u"04000056", 20}, {u"04010103", 1}},
        {{u"04000060", 15}, {u"04000118", 15}, {u"04010104", 1}},
        {{u"04000141", 10}, {u"04000130", 10}, {u"04010105", 1}},
    },
};

const char16_t* const kEurehRocks[] = {u"04006000", u"04006001"};

void EurehConfirm(int rock, int recipe) {
  const auto& items = kEurehRecipes[rock][recipe];
  std::u16string offer =
      WzResource::LoadMSString(u"EurehConfirm/t0", u"要制作#b5 个 #t") +
      std::u16string(kEurehRocks[rock]).substr(1) +
      WzResource::LoadMSString(u"EurehConfirm/t1", u"##k吗？\n需要") +
      TradeList(items, 3) +
      WzResource::LoadMSString(u"EurehConfirm/t2", u"，再加#b5000 金币#k。");
  ShowScript(
      u"0000605", offer, NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [rock, recipe, items] {
        if (!DoTrade(5000, items, 3, kEurehRocks[rock], 5)) {
          ShowScript(u"0000605",
                     WzResource::LoadMSString(u"EurehConfirm/t3",
                                              u"请确认材料是否齐全，\n"
                                              u"或者道具栏是不是已经满了。"));
          return;
        }
        ShowScript(
            u"0000605",
            WzResource::LoadMSString(u"EurehConfirm/t4", u"给，5 个#b#t") +
                std::u16string(kEurehRocks[rock]).substr(1) +
                WzResource::LoadMSString(
                    u"EurehConfirm/t5",
                    u"##k。\n就算是我做的，也不得不承认这是杰作。"));
      },
      [] {
        ShowScript(u"0000605", WzResource::LoadMSString(
                                   u"EurehConfirm/t6",
                                   u"材料不够吗？没关系，凑齐了再来找我。"));
      });
}

void EurehRecipeMenu(int rock) {
  const auto& recipes = kEurehRecipes[rock];
  std::u16string text =
      std::u16string(u"#b#t") + std::u16string(kEurehRocks[rock]).substr(1) +
      WzResource::LoadMSString(u"EurehRecipeMenu/t0",
                               u"##k有 4 种做法，你想用哪一种？\n");
  for (int i = 0; i < 4; ++i) {
    text += u"\n#L" + Num(i) +
            WzResource::LoadMSString(u"EurehRecipeMenu/t1", u"#用 ") +
            TradeList(recipes[i], 3) + u"#l";
  }
  ShowSelect(u"0000605", text, [rock] {
    EurehConfirm(rock, static_cast<int>(NpcDlgUiSystem::LoadSelect()));
  });
}

void EurehMenu() {
  ShowSelect(
      u"0000605",
      WzResource::LoadMSString(
          u"EurehMenu/t0",
          u"如你所见，我只是个云游的炼金术师。\n"
          u"虽然还在修行，但也能做点你可能用得上的东西。要看看吗？\n"
          u"#L0#制作#t4006000##l\n#L1#制作#t4006001##l"),
      [] { EurehRecipeMenu(static_cast<int>(NpcDlgUiSystem::LoadSelect())); });
}

}  // namespace

void EurehAlchemist605(std::any) {
  ShowScript(u"0000605",
             WzResource::LoadMSString(
                 u"EurehAlchemist605/t0",
                 u"把青蛙舌头和松鼠牙齿混在一起……啊，忘了放闪亮的白色粉末！！\n"
                 u"天哪，还好没出事……哇！你什么时候站在那儿的？\n"
                 u"我只是稍微太投入了一点……嘿嘿。"),
             NpcDlgUiSystem::NpcDlgButton::kOk, EurehMenu);
}
void Bluebell321(std::any) {
  ShowScript(u"0000321",
             WzResource::LoadMSString(u"Bluebell321/t0",
                                      u"蓝铃在这里。\n有什么需要帮忙的吗？"));
}
void Bluebell616(std::any) {
  ShowScript(u"0000616", WzResource::LoadMSString(
                             u"Bluebell616/t0",
                             u"（这里有一株蓝铃芽，但碰它什么也没发生。）"));
}
// 遗忘山谷的蓝铃花：参考 Maple.GD hollow_bluebell.gd / 0000705、0000706，
// 选 Yes 传送到另一端的同族蓝铃（NPC 321 / 616 所在的地图）。
void Bluebell705(std::any) {
  ShowScript(
      u"0000705",
      WzResource::LoadMSString(u"Bluebell705/t0",
                               u"是一朵盛开的蓝铃花。\n要靠近看看吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [] {
        NpcDlgUiSystem::Close();
        SceneSystemInstance::EnterPrepare(10002050, u"sp", 0);
      },
      CloseDialog);
}
void Bluebell706(std::any) {
  ShowScript(
      u"0000706",
      WzResource::LoadMSString(u"Bluebell706/t0",
                               u"是一朵蓝铃花苞。\n要靠近看看吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [] {
        NpcDlgUiSystem::Close();
        SceneSystemInstance::EnterPrepare(10005050, u"sp", 0);
      },
      CloseDialog);
}
// 小游戏管理员 Casey（参考 Maple.GD 0000228.gd）：讲规则，或在对应任务
// 完成后以 1000 金币再卖一套五子棋/配对卡。
namespace {

// 多页对话的公共实现：页数组放静态存储，cb_ 负责翻页时更新 text_。
const std::u16string* g_pages = nullptr;

void PageState() {
  NpcDlgUiSystem::text_ = g_pages[NpcDlgUiSystem::index_];
  NpcDlgUiSystem::time_ = Window::dt_now_;
}

void ShowPages(const std::u16string& npc_id, const std::u16string* pages,
               size_t count) {
  g_pages = pages;
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kTalk;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = static_cast<int8_t>(count - 1);
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kOk;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::cb_ = PageState;
  PageState();
  NpcDlgUiSystem::Open();
}

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* OmokRules() {
  static const std::u16string kOmokRules[] = {
      WzResource::LoadMSString(
          u"OmokRules/t0",
          u"五子棋的规则很简单：双方轮流在棋盘上落子，先连成五子的人获胜，"
          u"横、竖、斜都算。\n只有持有#b五子棋套件#k的人才能开房间。"),
      WzResource::LoadMSString(
          u"OmokRules/t1",
          u"开好房间后点 Ready，访客也点 Ready，房主就可以按开始。房主先手；"
          u"每步都有时间限制，超时会失去回合。\n三三只有在无路可走时才算允许；"
          u"连成六子或七子不算赢，只有正好五子才算。"),
      WzResource::LoadMSString(
          u"OmokRules/t2",
          u"走投无路时可以请求#b悔棋#k，对手同意的话，双方各退回一步。\n"
          u"想休息一下可以请求#b平局#k，对手同意就平局结束。"
          u"中途离开会被判负，请小心。"),
  };
  return kOmokRules;
}

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* MatchRules() {
  static const std::u16string kMatchRules[] = {
      WzResource::LoadMSString(
          u"MatchRules/t0",
          u"配对卡片是翻开卡片找相同的一对，全部配对完成后，"
          u"配对数多的人获胜。\n同样需要#b配对卡套件#k才能开房间。"),
      WzResource::LoadMSString(u"MatchRules/t1",
                               u"开房时可以选 3x4、4x5、5x6 三种牌数（12/20/30 "
                               u"张），开局后不能改。\n"
                               u"房主先手；翻到对子可以继续翻。"),
      WzResource::LoadMSString(u"MatchRules/t2",
                               u"配对数相同的话，连续配对次数多的人获胜。\n"
                               u"想休息可以请求#b平局#k，对手同意就平局结束。"),
  };
  return kMatchRules;
}

void CaseySell(int which, int index) {
  static const char16_t* const kOmokSets[] = {
      u"04080000", u"04080001", u"04080002",
      u"04080003", u"04080004", u"04080005",
  };
  // 参考 Maple.GD 0000228.gd：用选项下标前先确认在套件表范围内。
  if (which == 0 &&
      (index < 0 || index >= static_cast<int>(std::size(kOmokSets)))) {
    return;
  }
  const char16_t* item = which == 0 ? kOmokSets[index] : u"04080100";
  const std::u16string quest =
      which == 0
          ? std::u16string(u"8000") + static_cast<char16_t>(u'2' + index)
          : std::u16string(u"80001");
  if (!QuestCompleted(quest.c_str())) {
    ShowScript(u"0000228",
               WzResource::LoadMSString(
                   u"CaseySell/t0",
                   u"得先在我这里拿到第一个，我才好再卖给你第二个。"));
    return;
  }
  std::u16string name = item;
  ShowScript(
      u"0000228",
      WzResource::LoadMSString(u"CaseySell/t1", u"你还想要#b#t") +
          name.substr(1) +
          WzResource::LoadMSString(u"CaseySell/t2",
                                   u"##k对吧？\n"
                                   u"那就特别给你 1000 金币的优惠价，要买吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [item] {
        if (!DoTrade(1000, nullptr, 0, item, 1)) {
          ShowScript(u"0000228",
                     WzResource::LoadMSString(
                         u"CaseySell/t3",
                         u"请确认道具栏有空位，而且身上至少有#r1000#k 金币。"));
          return;
        }
        ShowScript(u"0000228",
                   WzResource::LoadMSString(u"CaseySell/t4", u"给你#b#t") +
                       std::u16string(item).substr(1) +
                       WzResource::LoadMSString(
                           u"CaseySell/t5",
                           u"##k。\n找个喜欢的地方开房间，和大家一起玩吧。"));
      },
      [] {
        ShowScript(u"0000228",
                   WzResource::LoadMSString(u"CaseySell/t6",
                                            u"嗯，需要的时候再来找我吧。"));
      });
}

void CaseySetMenu() {
  ShowSelect(
      u"0000228",
      WzResource::LoadMSString(u"CaseySetMenu/t0",
                               u"想要小游戏道具？小游戏可不是说玩就能玩的，"
                               u"得先有对应的套件。\n你要哪种小游戏的道具？\n"
                               u"#L0##b五子棋套件#l\n#L1#配对卡套件#l#k"),
      [] {
        const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
        if (sel == 1) {
          CaseySell(1, 0);
          return;
        }
        ShowSelect(u"0000228",
                   WzResource::LoadMSString(u"CaseySetMenu/t1",
                                            u"想要哪一种五子棋套件？\n"
                                            u"#L0##b五子棋套件（1 号）#l\n"
                                            u"#L1#五子棋套件（2 号）#l\n"
                                            u"#L2#五子棋套件（3 号）#l\n"
                                            u"#L3#五子棋套件（4 号）#l\n"
                                            u"#L4#五子棋套件（5 号）#l\n"
                                            u"#L5#五子棋套件（6 号）#l#k"),
                   [] {
                     CaseySell(0, static_cast<int>(
                                      NpcDlgUiSystem::LoadSelect()));
                   });
      });
}

void CaseyRulesMenu() {
  ShowSelect(u"0000228",
             WzResource::LoadMSString(u"CaseyRulesMenu/t0",
                                      u"想了解小游戏的规则？好啊，想听哪个？\n"
                                      u"#L0##b五子棋#l\n#L1#配对卡片#l#k"),
             [] {
               const int sel =
                   static_cast<int>(NpcDlgUiSystem::LoadSelect());
               if (sel == 1) {
                 ShowPages(u"0000228", MatchRules(), 3);
               } else {
                 ShowPages(u"0000228", OmokRules(), 3);
               }
             });
}

}  // namespace

void Casey228(std::any) {
  ShowSelect(u"0000228",
             WzResource::LoadMSString(
                 u"Casey228/t0",
                 u"嗨，狩猎累了就出来透透气吧，像我这样享受生活。\n"
                 u"带点东西来的话，我可以和你换能玩小游戏的道具。\n"
                 u"#L0##b给我讲讲小游戏的规则。#l\n"
                 u"#L1#我想要小游戏套件。#l#k"),
             [] {
               const int sel =
                   static_cast<int>(NpcDlgUiSystem::LoadSelect());
               if (sel == 1) {
                 CaseySetMenu();
               } else {
                 CaseyRulesMenu();
               }
             });
}
// ---- 219 克鲁伊（参考 Maple.GD 0000219.gd）：宠物问答 + 能力转移卷轴 ----
namespace {

constexpr uint64_t kCloyTransferPrice = 250000;

void CloyMenu();

void CloyTransfer() {
  ShowScript(
      u"0000219",
      WzResource::LoadMSString(
          u"CloyTransfer/t0",
          u"宠物能力转移卷轴……可以把一只宠物的能力转到另一只"
          u"身上。\n价格是 #b250,000 金币#k，要买吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [] {
        if (PackageGameInstance::meso_ < kCloyTransferPrice) {
          ShowScript(u"0000219",
                     WzResource::LoadMSString(
                         u"CloyTransfer/t1",
                         u"金币好像不够。\n凑够 250,000 金币再来吧。"));
          return;
        }
        // 先发货再扣钱：GiveItem 放不下会弹「格子空间不足」并返回 false，
        // 原来丢弃返回值 + 先扣 250,000 金币，背包满就是白扣钱、拿不到卷轴。
        if (!GiveItem(u"04160000", 1)) {
          return;
        }
        PackageGameInstance::meso_ -= kCloyTransferPrice;
        ShowScript(u"0000219",
                   WzResource::LoadMSString(
                       u"CloyTransfer/t2",
                       u"给你卷轴。把它用在想继承能力的宠物身上吧。"));
      },
      [] {
        ShowScript(u"0000219", WzResource::LoadMSString(u"CloyTransfer/t3",
                                                        u"想好了再来找我。"));
      });
}

// Cloy 的「宠物命令」问答（菜单 3~10）：词表直接取 tooltip 那一份数据
// （PetGameInstance::LoadPetCommandLines），NPC 文案与 tooltip 永远不会漂移。
// 每组只保留开头一句（CloyAnswer/t3..t10），词表由数据生成。
// 用「每组一个取文案的函数」而不是把 key 塞进表结构，是为了让
// .temp/verify_keys.py、check_remaining.py、check_dup_keys.py 仍能扫到
// 「LoadMSString(键, 兜底)」的形态（不要在这里写出真实调用样子，会被当成键名）。
std::u16string CloyIntroT3() {
  return WzResource::LoadMSString(u"CloyAnswer/t3",
                                  u"#t5000000# 和 #t5000004# 的常用命令：");
}
std::u16string CloyIntroT4() {
  return WzResource::LoadMSString(u"CloyAnswer/t4",
                                  u"#t5000001# 的命令和其它宠物一样：");
}
std::u16string CloyIntroT5() {
  return WzResource::LoadMSString(
      u"CloyAnswer/t5",
      u"#t5000002# 和 #t5000005# 的命令：\n"
      u"不同宠物只是动作和叫声不同，命令是一样的。");
}
std::u16string CloyIntroT6() {
  return WzResource::LoadMSString(u"CloyAnswer/t6", u"#t5000003# 的命令：");
}
std::u16string CloyIntroT7() {
  return WzResource::LoadMSString(
      u"CloyAnswer/t7",
      u"#t5000007# 的命令：\n宠物等级越高，能学会的动作越多。");
}
std::u16string CloyIntroT8() {
  return WzResource::LoadMSString(
      u"CloyAnswer/t8", u"#t5000008# 的命令：\n喂食和玩耍都能提升亲密度。");
}
std::u16string CloyIntroT9() {
  return WzResource::LoadMSString(
      u"CloyAnswer/t9",
      u"#t5000006# 的命令：\n如果它不听话，先看看亲密度是不是太低了。");
}
std::u16string CloyIntroT10() {
  return WzResource::LoadMSString(
      u"CloyAnswer/t10",
      u"#t5000009# 和 #t5000010# 的命令：\n"
      u"这两只宠物比较特别，动作也更丰富。");
}

struct CloyCommandGroup {
  std::u16string (*intro)();
  const char16_t* pets[3];  // 宠物道具 id，nullptr 结尾
};

const CloyCommandGroup kCloyCommandGroups[] = {
    {CloyIntroT3, {u"05000000", u"05000004", nullptr}},
    {CloyIntroT4, {u"05000001", nullptr}},
    {CloyIntroT5, {u"05000002", u"05000005", nullptr}},
    {CloyIntroT6, {u"05000003", nullptr}},
    {CloyIntroT7, {u"05000007", nullptr}},
    {CloyIntroT8, {u"05000008", nullptr}},
    {CloyIntroT9, {u"05000006", nullptr}},
    {CloyIntroT10, {u"05000009", u"05000010", nullptr}},
};

// 同组几只宠物的命令常常完全相同（如 5000000/5000004），重复的行只列一次。
std::u16string BuildCloyCommandAnswer(const CloyCommandGroup& group) {
  std::u16string text = group.intro();
  // 和 tooltip 共用同一句用法（现在只有 ! 开头才是指令，否则会发到聊天里）。
  text += u"\n" +
          WzResource::LoadMSString(
              u"petCommand/usage",
              u"在聊天框里以 ! 开头再输入这些词，才能指挥宠物。");
  std::vector<std::u16string> shown;
  for (size_t i = 0; group.pets[i] != nullptr; ++i) {
    for (const auto& line :
         PetGameInstance::LoadPetCommandLines(group.pets[i])) {
      if (std::ranges::find(shown, line) != shown.end()) {
        continue;
      }
      shown.push_back(line);
      text += u"\n" + line;
    }
  }
  return text;
}

void CloyAnswer(int sel) {
  if (sel == 11) {
    ShowScript(u"0000219",
               WzResource::LoadMSString(
                   u"CloyAnswer/t11",
                   u"能力转移就是把一只宠物的能力转到另一只身上。\n"
                   u"需要一张 #t04160000#，价格 250,000 金币。"),
               NpcDlgUiSystem::NpcDlgButton::kOk, CloyTransfer);
    return;
  }
  if (sel >= 3 && sel <= 10) {
    ShowScript(u"0000219",
               BuildCloyCommandAnswer(kCloyCommandGroups[sel - 3]),
               NpcDlgUiSystem::NpcDlgButton::kOk, CloyMenu);
    return;
  }
  // 0~2：宠物介绍 / 怎么养 / 会不会死，文案固定。
  static const std::u16string kAnswers[] = {
      WzResource::LoadMSString(
          u"CloyAnswer/t0",
          u"宠物是用 #t5180000# 的魔法让玩偶活过来的生命。\n它们会陪着你、帮你"
          u"捡东西，还能学会各种动作。"),
      WzResource::LoadMSString(
          u"CloyAnswer/t1",
          u"宠物需要喂食、陪它玩，亲密度和等级会慢慢提高。\n亲密度越高，宠物"
          u"越听话，捡东西也越积极。"),
      WzResource::LoadMSString(
          u"CloyAnswer/t2",
          u"宠物不会真的死亡。\n体力耗尽时它只会回到玩偶状态，休息一会儿就能"
          u"重新召唤。"),
  };
  if (sel < 0 || sel >= static_cast<int>(std::size(kAnswers))) {
    CloyMenu();
    return;
  }
  ShowScript(u"0000219", kAnswers[sel], NpcDlgUiSystem::NpcDlgButton::kOk,
             CloyMenu);
}

void CloyMenu() {
  ShowSelect(
      u"0000219",
      WzResource::LoadMSString(
          u"CloyMenu/t0",
          u"你想了解什么？\n#L0#告诉我更多关于宠物的事。#l\n#L1#宠物要怎么养？#"
          u"l\n"
          u"#L2#宠物也会死吗？#l\n#L3##t5000000#和#t5000004#的命令是什么？#l\n"
          u"#L4##t5000001#的命令是什么？#l\n#L5##t5000002#和#t5000005#的命令是"
          u"什么？#l\n#L6##t5000003#的命令是什么？#l\n#L7##t5000007#的命令是"
          u"什么？#l\n#L8##t5000008#的命令是什么？#l\n#L9##t5000006#的命令是"
          u"什么？#l\n#L10##t5000009#和#t5000010#的命令是什么？#l\n"
          u"#L11#请教我宠物能力转移。#l"),
      [] { CloyAnswer(static_cast<int>(NpcDlgUiSystem::LoadSelect())); });
}

}  // namespace

void Cloy219(std::any) {
  ShowScript(
      u"0000219",
      WzResource::LoadMSString(
          u"Cloy219/t0",
          u"嗯……你该不会正好在养我的孩子吧？\n我用 #t5180000# 的魔法让"
          u"玩偶活了过来，人们叫它 #b宠物#k。如果你带着宠物，有什么想问的"
          u"尽管问。"),
      NpcDlgUiSystem::NpcDlgButton::kOk, CloyMenu);
}
// ---- 101 利特港的出租车司机（参考 Maple.GD 0000101.gd）----
namespace {

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* Npc101LithPages() {
  static const std::u16string kNpc101LithPages[] = {
      WzResource::LoadMSString(
          u"Npc101LithPages/t0",
          u"你现在所在的地方就是利特港。\n从枫之岛坐船来到维多利亚岛的人，最先"
          u"踏上的就是这里。很多刚出道的初心者都是从这儿开始冒险的。"),
      WzResource::LoadMSString(
          u"Npc101LithPages/t1",
          u"利特港位于岛的西端，所以镇子后面就是一大片海。\n这里的居民大多是"
          u"渔夫，看起来有点凶，但聊起来都很亲切。\n镇外是平缓的草原，怪物又小"
          u"又温顺，很适合新手练级。"),
  };
  return kNpc101LithPages;
}

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* Npc101PerionPages() {
  static const std::u16string kNpc101PerionPages[] = {
      WzResource::LoadMSString(
          u"Npc101PerionPages/t0",
          u"勇士部落位于维多利亚岛的最北端，是战士们聚集的城镇。\n周围全是险峻"
          u"的岩石山，气氛不太友好，只有强者才能在这里生存。"),
      WzResource::LoadMSString(
          u"Npc101PerionPages/t1",
          u"高地附近有瘦骨嶙峋的树、到处乱跑的野猪，还有满山遍野的猴子。\n"
          u"山谷深处住着一头和山一样大的龙，没有实力千万别靠近。\n"
          u"想成为#b战士#k的话，就去找部落酋长 #bDances with Balrog#k，"
          u"10 级以上他才会考虑你。"),
  };
  return kNpc101PerionPages;
}

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* Npc101ElliniaPages() {
  static const std::u16string kNpc101ElliniaPages[] = {
      WzResource::LoadMSString(
          u"Npc101ElliniaPages/t0",
          u"魔法密林位于岛的最东边，是座被高大神秘树木包围的魔法师城镇。\n"
          u"这里还住着妖精，她们不太喜欢人类，最好保持礼貌、安静一点。"),
      WzResource::LoadMSString(
          u"Npc101ElliniaPages/t1",
          u"森林附近有绿水灵、蘑菇、猴子，深处还有骑着扫帚的魔女。\n"
          u"想成为#b魔法师#k的话，就去找 #bGrendel the Really Old#k，"
          u"10 级以上他才会收你。"),
  };
  return kNpc101ElliniaPages;
}

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* Npc101HenesysPages() {
  static const std::u16string kNpc101HenesysPages[] = {
      WzResource::LoadMSString(
          u"Npc101HenesysPages/t0",
          u"射手村位于岛的最南端，建在森林和草原之间的平地上。\n气候宜人、物产"
          u"丰富，是个很适合居住的地方。"),
      WzResource::LoadMSString(
          u"Npc101HenesysPages/t1",
          u"草原上都是蜗牛、蘑菇和猪之类的小怪物。\n听说猪猪公园深处偶尔会"
          u"出现巨大的蘑菇王。\n想成为#b弓箭手#k的话，就去找 #bAthena "
          u"Pierce#k，"
          u"10 级以上她才会考虑你。"),
  };
  return kNpc101HenesysPages;
}

// 文案在 sdlMS.wz 的 String_cn/String_en.img；首次读取，避免静态
// 初始化早于 WZ 加载。
const std::u16string* Npc101KerningPages() {
  static const std::u16string kNpc101KerningPages[] = {
      WzResource::LoadMSString(
          u"Npc101KerningPages/t0",
          u"废弃都市位于岛的西北部，是盗贼聚集的城镇。\n这里有些建筑总让人觉得"
          u"怪怪的，天上多半压着黑云；爬到很高的地方能看到很美的夕阳。"),
      WzResource::LoadMSString(
          u"Npc101KerningPages/t1",
          u"从废弃都市可以进入好几个地下城：有鳄鱼和蛇出没的沼泽，也有满是幽灵"
          u"和蝙蝠的地铁。\n地下最深处住着和龙一样巨大的 Lace。\n"
          u"想成为#b盗贼#k的话，就去找 #bDark Lord#k，10 级以上他才会收你。"),
  };
  return kNpc101KerningPages;
}

void Npc101Menu();

void Npc101TownGuide() {
  ShowSelect(u"0000101",
             WzResource::LoadMSString(
                 u"Npc101TownGuide/t0",
                 u"维多利亚岛上有 5 座大城镇，你想了解哪一座？\n"
                 u"#L0#利特港#l\n#L1#勇士部落#l\n#L2#魔法密林#l\n#L3#射手村#l\n"
                 u"#L4#废弃都市#l"),
             [] {
               switch (NpcDlgUiSystem::LoadSelect()) {
                 case 0:
                   ShowPages(u"0000101", Npc101LithPages(), 2);
                   break;
                 case 1:
                   ShowPages(u"0000101", Npc101PerionPages(), 2);
                   break;
                 case 2:
                   ShowPages(u"0000101", Npc101ElliniaPages(), 2);
                   break;
                 case 3:
                   ShowPages(u"0000101", Npc101HenesysPages(), 2);
                   break;
                 case 4:
                   ShowPages(u"0000101", Npc101KerningPages(), 2);
                   break;
                 default:
                   Npc101Menu();
                   break;
               }
             });
}

void Npc101Ride() {
  static const uint32_t kMaps[] = {10004000, 10002000, 10001000, 10003000};
  static const uint64_t kFares[] = {1200, 1200, 800, 1000};
  static const std::u16string kNames[] = {
      WzResource::LoadMSString(u"Npc101Ride/t0", u"勇士部落"),
      WzResource::LoadMSString(u"Npc101Ride/t1", u"魔法密林"),
      WzResource::LoadMSString(u"Npc101Ride/t2", u"射手村"),
      WzResource::LoadMSString(u"Npc101Ride/t3", u"废弃都市")};
  const auto& self = CharacterGameInstance::self_;
  const bool beginner =
      self.job.empty() || self.job == u"0" || self.job == u"000";
  std::u16string text =
      beginner ? WzResource::LoadMSString(u"Npc101Ride/t4",
                                          u"新手可以享受一折优惠。要去哪里？")
               : WzResource::LoadMSString(
                     u"Npc101Ride/t5",
                     u"你不是新手了吧？那就要付全价了。要去哪里？");
  for (int i = 0; i < 4; ++i) {
    const uint64_t fare = beginner ? kFares[i] / 10 : kFares[i];
    text += u"\n#L" + Num(static_cast<uint64_t>(i)) + u"#" + kNames[i] + u"(" +
            Num(fare) + WzResource::LoadMSString(u"Npc101Ride/t6", u" 金币)#l");
  }
  ShowSelect(u"0000101", text, [] {
    static const uint32_t kMaps2[] = {10004000, 10002000, 10001000, 10003000};
    static const uint64_t kFares2[] = {1200, 1200, 800, 1000};
    const auto& sf = CharacterGameInstance::self_;
    const bool is_beginner =
        sf.job.empty() || sf.job == u"0" || sf.job == u"000";
    const int sel = NpcDlgUiSystem::LoadSelect();
    if (sel < 0 || sel > 3) {
      Npc101Menu();
      return;
    }
    const uint64_t fare = is_beginner ? kFares2[sel] / 10 : kFares2[sel];
    PayAndWarp(fare, kMaps2[sel], u"0000101");
  });
}

void Npc101JobGuide() {
  const auto& self = CharacterGameInstance::self_;
  if (self.level < 10) {
    ShowScript(u"0000101",
               WzResource::LoadMSString(
                   u"Npc101JobGuide/t0",
                   u"要转职至少得达到 10 级。\n先把自己练强一点再来吧。"));
    return;
  }
  ShowSelect(
      u"0000101",
      WzResource::LoadMSString(
          u"Npc101JobGuide/t1",
          u"10 级以后就可以在维多利亚岛的村庄里转职了。\n想了解哪个职业？"
          u"\n#L0#战士#l\n#L1#魔法师#l\n#L2#弓箭手#l\n#L3#盗贼#l"),
      [] {
        static const std::u16string kJobs[] = {
            WzResource::LoadMSString(
                u"Npc101JobGuide/t2",
                u"想成为战士的话，去勇士部落找 #bDances with Balrog#k。"),
            WzResource::LoadMSString(
                u"Npc101JobGuide/t3",
                u"想成为魔法师的话，去魔法密林找 #bGrendel the Really Old#k。"),
            WzResource::LoadMSString(
                u"Npc101JobGuide/t4",
                u"想成为弓箭手的话，去射手村找 #bAthena Pierce#k。"),
            WzResource::LoadMSString(
                u"Npc101JobGuide/t5",
                u"想成为盗贼的话，去废弃都市找 #bDark Lord#k。"),
        };
        const int sel = NpcDlgUiSystem::LoadSelect();
        if (sel < 0 || sel > 3) {
          Npc101Menu();
          return;
        }
        ShowScript(u"0000101", kJobs[sel]);
      });
}

void Npc101Menu() {
  ShowSelect(u"0000101",
             WzResource::LoadMSString(
                 u"Npc101Menu/t0",
                 u"有什么需要吗？\n#L0#维多利亚岛都有哪些城镇？#l\n"
                 u"#L1#请送我去别的地方。#l\n#L2#我想转职。#l"),
             [] {
               switch (NpcDlgUiSystem::LoadSelect()) {
                 case 0:
                   Npc101TownGuide();
                   break;
                 case 1:
                   Npc101Ride();
                   break;
                 case 2:
                   Npc101JobGuide();
                   break;
                 default:
                   NpcDlgUiSystem::Close();
                   break;
               }
             });
}

}  // namespace

void Npc101(std::any) {
  ShowScript(u"0000101",
             WzResource::LoadMSString(
                 u"Npc101/t0",
                 u"我是利特港的出租车司机。\n要安全又快速地往返各城镇，坐我的车"
                 u"就对了。"),
             NpcDlgUiSystem::NpcDlgButton::kOk, Npc101Menu);
}

// 艾尔纳斯三转教官（1104 Tylus / 1105 Robeira / 1106 Rene / 1107 Arec）
// 的脚本在 job_advance_3rd.cpp 里注册。

// ---- 房屋系统（参考 Maple.GD housing_npc_script.gd / server_housing.gd）----
// 本地只有弓箭手村的房屋地图 088000000，废弃都市的房屋地图缺失。
// 价格取 ServerHousing.PRICE = 15000 金币。房屋归属目前只保存在本次会话
// （存档表没有对应字段，跨重启会重置）。
namespace {

constexpr uint64_t kHousePrice = 15000;
constexpr uint32_t kHenesysHouse = 88000000;

// g_house_town 改为 HousingGameInstance::house_town_，随存档保存。

void HouseEnter() {
  SceneSystemInstance::EnterPrepare(kHenesysHouse, u"sp", 0);
}

void HouseBuyConfirm() {
  if (PackageGameInstance::meso_ < kHousePrice) {
    ShowScript(u"0000230", WzResource::LoadMSString(
                               u"HouseBuyConfirm/t0",
                               u"金币不够。\n攒够 15,000 金币再来吧。"));
    return;
  }
  PackageGameInstance::meso_ -= kHousePrice;
  HousingGameInstance::house_town_ = 1;
  ShowScript(
      u"0000230",
      WzResource::LoadMSString(u"HouseBuyConfirm/t1",
                               u"恭喜，房子是你的了！\n要现在去看看吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr, [] { HouseEnter(); },
      CloseDialog);
}

void HouseAgent(const std::u16string& npc_id, bool supported) {
  if (!supported) {
    ShowScript(npc_id, WzResource::LoadMSString(u"HouseAgent/t0",
                                                u"这个城镇的房屋还没有开放。"));
    return;
  }
  if (HousingGameInstance::house_town_ == 1) {
    ShowScript(
        npc_id,
        WzResource::LoadMSString(u"HouseAgent/t1",
                                 u"你已经在弓箭手村有房子了。\n要回去看看吗？"),
        NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr, [] { HouseEnter(); },
        CloseDialog);
    return;
  }
  ShowScript(npc_id,
             WzResource::LoadMSString(u"HouseAgent/t2",
                                      u"想在弓箭手村拥有一套自己的房子吗？\n价"
                                      u"格是 #b15,000 金币#k。要买吗？"),
             NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr, HouseBuyConfirm,
             CloseDialog);
}

void HouseRegistrar(const std::u16string& npc_id, bool supported) {
  if (!supported) {
    ShowScript(npc_id, WzResource::LoadMSString(u"HouseRegistrar/t0",
                                                u"这个城镇的房屋还没有开放。"));
    return;
  }
  if (HousingGameInstance::house_town_ != 1) {
    ShowScript(npc_id, WzResource::LoadMSString(u"HouseRegistrar/t1",
                                                u"你在这个城镇没有房子。"));
    return;
  }
  ShowSelect(
      npc_id,
      WzResource::LoadMSString(u"HouseRegistrar/t2",
                               u"我负责管理城镇的房屋记录。\n你想做什么？\n"
                               u"#L0#我想放弃我的房子。#l"),
      [npc_id] {
        ShowScript(
            npc_id,
            WzResource::LoadMSString(u"HouseRegistrar/t3",
                                     u"确定要放弃房子吗？这无法撤销。"),
            NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
            [npc_id] {
              HousingGameInstance::house_town_ = 0;
              ShowScript(npc_id, WzResource::LoadMSString(
                                     u"HouseRegistrar/t4",
                                     u"你的房子已经归还给城镇了。"));
            },
            CloseDialog);
      });
  NpcDlgUiSystem::max_select_ = 0;
}

}  // namespace

void EstateAlice230(std::any) { HouseAgent(u"0000230", true); }
void EstateJack426(std::any) { HouseAgent(u"0000426", false); }
void EstateRegistrar231(std::any) { HouseRegistrar(u"0000231", true); }
void EstateRegistrar427(std::any) { HouseRegistrar(u"0000427", false); }

// 地铁售票员 Jake（参考 Maple.GD 0000417.gd）：20 级起可买 B1，30 级 B2，
// 40 级 B3；票价 500/1200/2000，收走金币并发对应施工证。
namespace {

struct SubwayTicket {
  const char16_t* item;
  const char16_t* name_key;  // sdlMS.wz String_*.img 的键
  const char16_t* name;      // 兜底文案（WZ 缺键时用）
  uint64_t price;
  uint32_t level;
};

const SubwayTicket kSubwayTickets[] = {
    {u"04031036", u"subway/B1", u"施工工地 B1", 500, 20},
    {u"04031037", u"subway/B2", u"施工工地 B2", 1200, 30},
    {u"04031038", u"subway/B3", u"施工工地 B3", 2000, 40},
};

// 车票名按当前语言读取。
std::u16string SubwayTicketName(const SubwayTicket& ticket) {
  return WzResource::LoadMSString(ticket.name_key, ticket.name);
}

void BuySubwayTicket(int index) {
  if (index < 0 || index >= static_cast<int>(std::size(kSubwayTickets))) {
    return;
  }
  const auto& ticket = kSubwayTickets[index];
  ShowScript(
      u"0000417",
      WzResource::LoadMSString(u"BuySubwayTicket/t0", u"要买去#b") +
          SubwayTicketName(ticket) +
          WzResource::LoadMSString(u"BuySubwayTicket/t1",
                                   u"#k的车票吗？\n"
                                   u"票价#b") +
          Num(ticket.price) +
          WzResource::LoadMSString(u"BuySubwayTicket/t2",
                                   u" 金币#k。买之前请确认道具栏有空位。"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [ticket] {
        if (PackageGameInstance::meso_ < ticket.price ||
            !GiveItem(ticket.item, 1)) {
          ShowScript(u"0000417",
                     WzResource::LoadMSString(u"BuySubwayTicket/t3",
                                              u"金币不够吗？\n"
                                              u"再看看道具栏里有没有空位。"));
          return;
        }
        PackageGameInstance::meso_ -= ticket.price;
        ShowScript(u"0000417",
                   WzResource::LoadMSString(
                       u"BuySubwayTicket/t4",
                       u"把票插进右边的#b#p418##k就能进去了。\n"
                       u"听说里面有珍贵的道具，不过机关也很多，祝你好运。"));
      },
      [] {
        ShowScript(u"0000417",
                   WzResource::LoadMSString(
                       u"BuySubwayTicket/t5",
                       u"买好票才能进去哦。\n改变主意了再来找我吧。"));
      });
}

}  // namespace

void Jake417(std::any) {
  const auto level = CharacterGameInstance::self_.level;
  if (level < 20) {
    ShowScript(u"0000417",
               WzResource::LoadMSString(
                   u"Jake417/t0",
                   u"买了票才能进地下工地，不过看你现在还应付不了里面的机关。\n"
                   u"先练练再来吧。"));
    return;
  }
  std::u16string menu = WzResource::LoadMSString(
      u"Jake417/t1",
      u"要买票才能进去。买好票就可以从右边的#p418#进入。\n要买哪一张？");
  bool any = false;
  for (size_t i = 0; i < std::size(kSubwayTickets); ++i) {
    if (level < kSubwayTickets[i].level) {
      continue;
    }
    any = true;
    menu += u"\n#L" + Num(i) + u"##b" + SubwayTicketName(kSubwayTickets[i]) +
            WzResource::LoadMSString(u"Jake417/t2", u"（") +
            Num(kSubwayTickets[i].price) +
            WzResource::LoadMSString(u"Jake417/t3", u" 金币）#l#k");
  }
  if (!any) {
    ShowScript(u"0000417",
               WzResource::LoadMSString(u"Jake417/t4", u"你还没有能买的票。"));
    return;
  }
  ShowSelect(u"0000417", menu, [] {
    BuySubwayTicket(static_cast<int>(NpcDlgUiSystem::LoadSelect()));
  });
}
void Jeff1115(std::any) {
  ShowScript(u"0001115",
             WzResource::LoadMSString(u"Jeff1115/t0", u"杰夫在这里。\n欢迎。"));
}
void JmStreet401(std::any) {
  ShowScript(u"0000401",
             WzResource::LoadMSString(u"JmStreet401/t0",
                                      u"街角的家伙。\n小心点，别迷路了。"));
}
void Lisa1010(std::any) {
  ShowScript(u"0001010", WzResource::LoadMSString(
                             u"Lisa1010/t0", u"丽莎在这里。\n旅途顺利吗？"));
}
void MagicSpot1028(std::any) {
  ShowScript(u"0001028",
             WzResource::LoadMSString(u"MagicSpot1028/t0",
                                      u"魔法点。\n在这里可以学到新的东西。"));
}
void MagicSpot1029(std::any) {
  ShowScript(u"0001029",
             WzResource::LoadMSString(u"MagicSpot1029/t0",
                                      u"另一个魔法点。\n继续探索吧。"));
}
void MarFairy317(std::any) {
  ShowScript(u"0000317",
             WzResource::LoadMSString(
                 u"MarFairy317/t0",
                 u"你好！我是 #p317#，在 #m10002000# 研究各种魔法。\n"
                 u"我尤其着迷于生命的魔法——生命这个没有尽头的谜题，"
                 u"我一直想弄清它到底是怎么诞生的。"),
             NpcDlgUiSystem::NpcDlgButton::kOk, [] {
               ShowScript(u"0000317",
                          WzResource::LoadMSString(
                              u"MarFairy317/t1",
                              u"如果你的宠物变回了玩偶，只要把 #b#t5180000##k "
                              u"倒在它身上，它就会重新活过来。"));
             });
}
void Mike513(std::any) {
  ShowScript(u"0000513",
             WzResource::LoadMSString(
                 u"Mike513/t0",
                 u"从这里进去就是维多利亚岛中央地下城。\n请务必小心……"));
}
void Shuri1005(std::any) {
  ShowScript(u"0001005",
             WzResource::LoadMSString(u"Shuri1005/t0",
                                      u"修丽在这里。\n欢迎来到奥比斯。"));
}
void Spiruna1023(std::any) {
  ShowScript(u"0001023",
             WzResource::LoadMSString(u"Spiruna1023/t0",
                                      u"斯皮鲁娜。\n风之精灵为你指引方向。"));
}

// 活动/特殊 NPC。
void InternalPlaytest900000(std::any) {
  ShowScript(u"0900000",
             WzResource::LoadMSString(u"InternalPlaytest900000/t0",
                                      u"内部测试区域。\n仅供测试使用。"));
}
void PhotoEvent900003(std::any) {
  ShowScript(u"0900003",
             WzResource::LoadMSString(u"PhotoEvent900003/t0",
                                      u"拍照活动！\n在这里拍张照留念吧。"));
}
void PhotoEvent900004(std::any) {
  ShowScript(u"0900004",
             WzResource::LoadMSString(u"PhotoEvent900004/t0",
                                      u"另一个拍照点。\n风景不错。"));
}

// 蚂蚁洞回程 VIP 出租车（NPC 601 不在地图中，按缺数据不注册）。
// job_change_100 / maplecon_job_change_50：NPC 0900001/0900002 不在任何地图中，不注册。

// 沉睡森林的 Arcforge 大师 Chrishrama（参考 Maple.GD 0000602.gd）：
// 学徒任务 80023 完成前只说 String d0，之后回答 5 个 Arcforge 问题。
void Chrishrama602(std::any) {
  if (!QuestCompleted(u"80023")) {
    auto text = NpcGameInstance::LoadNpcText(u"0000602", u"d0");
    if (text.empty()) {
      text = u"……";
    }
    ShowScript(u"0000602", text);
    return;
  }
  ShowSelect(
      u"0000602",
      WzResource::LoadMSString(u"Chrishrama602/t0",
                               u"Arcforge 的修行还顺利吗？有问题尽管问。\n"
                               u"#L0##b什么是 Arcforge？#l\n"
                               u"#L1#怎么提升 Arcforge 技能等级？#l\n"
                               u"#L2#Arcforge 需要的材料从哪里来？#l\n"
                               u"#L3#请说说 Arcane Station。#l\n"
                               u"#L4#请说说 Scroll Crafting Catalyst。#l#k"),
      [] {
        static const std::u16string kAnswers[] = {
            WzResource::LoadMSString(u"Chrishrama602/t1",
                                     u"Arcforge 是与宝石之力共鸣的工艺。\n"
                                     u"通过它，可以做出带有魔力的装备，以及赋予"
                                     u"装备特殊能力的卷轴。"),
            WzResource::LoadMSString(
                u"Chrishrama602/t2",
                u"想提升 Arcforge 技能等级，方法很简单：\n"
                u"不断制作、不断积累经验。有时帮助村民也会得到他们的指点。"),
            WzResource::LoadMSString(
                u"Chrishrama602/t3",
                u"Arcforge 用的宝石大多可以从怪物身上获得，\n"
                u"也可能是帮助村民的报酬。实在嫌麻烦的话，也可以向其他冒险家购"
                u"买。"),
            WzResource::LoadMSString(
                u"Chrishrama602/t4",
                u"任何工艺都需要合适的工具。\n"
                u"Arcforge 需要 Arcane "
                u"Station，维多利亚岛的沉睡森林里就有一座。"),
            WzResource::LoadMSString(
                u"Chrishrama602/t5",
                u"你居然已经知道卷轴制作催化剂了。\n"
                u"它能做出比普通作品强得多的卷轴，但很不稳定——\n"
                u"卷轴越强，成功率越低。"),
        };
        const int sel = std::clamp(
            static_cast<int>(NpcDlgUiSystem::LoadSelect()), 0,
            static_cast<int>(std::size(kAnswers)) - 1);
        ShowScript(u"0000602", kAnswers[sel]);
      });
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();

  // 城镇服务
  fns[u"town_clerk_arthur_229"] = TownClerkArthur;
  fns[u"town_clerk_roxy_425"] = TownClerkRoxy;
  fns[u"trainer_bartos_222"] = TrainerBartos;
  fns[u"trainer_frod_223"] = TrainerFrod;
  fns[u"hotel_receptionist_606"] = HotelReceptionist;
  fns[u"pison_801"] = Pison;
  fns[u"pason_112"] = Pason;
  // npc_227 / npc_319 / npc_424 / npc_514（三转教官）在
  // job_advance_3rd.cpp 里注册。
  fns[u"npc_800008"] = Npc800008;

  // 任务/剧情
  fns[u"chunji_900014"] = Chunji900014;
  fns[u"harry_900016"] = Harry900016;
  fns[u"paul_900010"] = Paul900010;
  fns[u"vikoon_900011"] = Vikoon900011;
  fns[u"pietro_900012"] = Pietro900012;
  fns[u"pietra_900013"] = Pietra900013;
  fns[u"pickall_900015"] = Pickall900015;
  fns[u"prison_800016"] = Prison800016;

  // 耐心任务
  fns[u"patience_enter_306"] = PatienceEnter306;
  fns[u"patience_flower_315"] = PatienceFlower315;
  fns[u"patience_herb_316"] = PatienceHerb316;
  fns[u"patience_out_314"] = PatienceOut314;

  // 迷宫/副本
  fns[u"PQ_01_enter_800000"] = PQEnter800000;
  fns[u"PQ_01_exit_800002"] = PQExit800002;
  fns[u"PQ_01_play_800001"] = PQPlay800001;
  fns[u"treasure_chest_420"] = TreasureChest420;
  fns[u"treasure_chest_421"] = TreasureChest421;
  fns[u"treasure_chest_422"] = TreasureChest422;
  fns[u"crumbling_statue_610"] = CrumblingStatue610;
  fns[u"mysterious_statue_609"] = MysteriousStatue609;

  // 其他功能 NPC
  fns[u"alcaster_1111"] = Alcaster1111;
  fns[u"arwen_304"] = Arwen304;
  fns[u"bluebell_321"] = Bluebell321;
  fns[u"bluebell_616"] = Bluebell616;
  fns[u"bluebell_705"] = Bluebell705;
  fns[u"bluebell_706"] = Bluebell706;
  fns[u"casey_228"] = Casey228;
  fns[u"chrishrama_602"] = Chrishrama602;
  fns[u"cloy_219"] = Cloy219;
  fns[u"npc_101"] = Npc101;
  // cot2_*（艾尔纳斯三转教官）在 job_advance_3rd.cpp 注册。
  fns[u"estate_agent_alice_230"] = EstateAlice230;
  fns[u"estate_agent_jack_426"] = EstateJack426;
  fns[u"housing_register_bianca_231"] = EstateRegistrar231;
  fns[u"housing_register_scarlett_427"] = EstateRegistrar427;
  fns[u"eureh_the_alchemist_605"] = EurehAlchemist605;
  fns[u"flowers_611"] = Flowers611;
  fns[u"flowers_612"] = Flowers612;
  fns[u"flowers_613"] = Flowers613;
  fns[u"francois_303"] = Francois303;
  fns[u"jake_417"] = Jake417;
  fns[u"jeff_1115"] = Jeff1115;
  fns[u"jm_from_tha_streetz_401"] = JmStreet401;
  fns[u"lisa_1010"] = Lisa1010;
  fns[u"magicSpot_1028"] = MagicSpot1028;
  fns[u"magicSpot_1029"] = MagicSpot1029;
  fns[u"mar_the_pairy_317"] = MarFairy317;
  fns[u"mike_513"] = Mike513;
  fns[u"mr_thunder_503"] = MrThunder503;
  fns[u"shuri_1005"] = Shuri1005;
  fns[u"silas_irons_504"] = SilasIrons504;
  fns[u"spiruna_1023"] = Spiruna1023;
  fns[u"vicious_208"] = Vicious208;

  // 活动/特殊
  fns[u"internal_playtest_900000"] = InternalPlaytest900000;
  fns[u"photo_event_900003"] = PhotoEvent900003;
  fns[u"photo_event_900004"] = PhotoEvent900004;

  return true;
}();

}  // namespace sdlms
