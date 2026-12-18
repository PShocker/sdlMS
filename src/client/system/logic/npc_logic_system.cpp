#include "src/client/system/logic/npc_logic_system.h"

#include "src/client/game/game_chatballoon.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/physic/physic.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <system_error>
#include <vector>

namespace sdlms {
namespace {

constexpr uint64_t kNpcWaitMin = 3000;
constexpr uint64_t kNpcWaitMax = 8999;
// 095 CNpc::Update：move 只走一小段（到边界或短时间到点就重新决策），
// 不能沿用 stand 的 3~9 秒，否则会一直走到边界才停。
constexpr uint64_t kNpcMoveMin = 900;
constexpr uint64_t kNpcMoveMax = 2200;
constexpr float kMoveForce = 1400.0f;

bool IsFrameKey(const std::u16string& key) {
  return !key.empty() &&
         std::ranges::all_of(key, [](char16_t c) {
           return c >= u'0' && c <= u'9';
         });
}

std::vector<std::u16string> LoadFrameKeys(wz::Node* action) {
  std::vector<std::u16string> keys;
  if (action == nullptr || action->get_children() == nullptr) {
    return keys;
  }
  for (const auto& [key, value] : *action->get_children()) {
    if (!value.empty() && value[0] != nullptr && IsFrameKey(key)) {
      keys.push_back(key);
    }
  }
  std::ranges::sort(keys, [](const std::u16string& a,
                             const std::u16string& b) {
    return std::stoul(std::string{a.begin(), a.end()}) <
           std::stoul(std::string{b.begin(), b.end()});
  });
  return keys;
}

uint32_t FrameNumber(const std::u16string& key) {
  return static_cast<uint32_t>(std::stoul(std::string{key.begin(), key.end()}));
}

uint32_t FirstFrameIndex(wz::Node* action) {
  auto keys = LoadFrameKeys(action);
  return keys.empty() ? 0 : FrameNumber(keys.front());
}

uint32_t FrameDelay(wz::Node* action, const std::u16string& key) {
  auto* frame = action == nullptr ? nullptr : action->get_child(key);
  if (frame == nullptr) {
    return 100;
  }
  auto* delay = frame->get_child(u"delay");
  if (delay == nullptr && frame->type == wz::Type::UOL) {
    if (auto* real = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
        real != nullptr) {
      delay = real->get_child(u"delay");
    }
  }
  if (delay == nullptr) {
    return 100;
  }
  if (delay->type == wz::Type::Int) {
    return static_cast<uint32_t>(
        static_cast<wz::Property<int32_t>*>(delay)->get());
  }
  // 部分 095 NPC 帧把 delay 保存为十进制字符串，例如 0000001 的 smile。
  if (delay->type == wz::Type::String) {
    const auto& value =
        static_cast<wz::Property<std::u16string>*>(delay)->get();
    const std::string text{value.begin(), value.end()};
    uint32_t result = 0;
    const auto* first = text.data();
    const auto* last = first + text.size();
    if (auto [ptr, ec] = std::from_chars(first, last, result);
        ec == std::errc{} && ptr == last) {
      return result;
    }
  }
  return 100;
}

uint32_t FrameCycleMs(wz::Node* action) {
  uint32_t total = 0;
  for (const auto& key : LoadFrameKeys(action)) {
    total += FrameDelay(action, key);
  }
  return total;
}

std::vector<std::u16string> LoadSpeakKeys(wz::Node* parent) {
  std::vector<std::u16string> keys;
  if (parent == nullptr) {
    return keys;
  }
  auto* speak = parent->get_child(u"speak");
  if (speak == nullptr || speak->get_children() == nullptr) {
    return keys;
  }
  for (const auto& [key, value] : *speak->get_children()) {
    if (!value.empty() && value[0] != nullptr) {
      // info/speak/0 的值是 "n0"，指向 String.wz/Npc.img/<id>/n0。
      if (value[0]->type == wz::Type::String) {
        keys.push_back(
            static_cast<wz::Property<std::u16string>*>(value[0])->get());
      } else {
        keys.push_back(key);
      }
    }
  }
  return keys;
}

std::vector<std::u16string> LoadGestureActions(wz::Node* npc_node) {
  std::vector<std::u16string> actions;
  if (npc_node == nullptr || npc_node->get_children() == nullptr) {
    return actions;
  }
  for (const auto& [key, value] : *npc_node->get_children()) {
    // 095 CNpc::DoActionOrChat 的 nShop 分支会把 "shop" 从随机动作里跳过：
    // 它只是 614 号 NPC 在商店窗口里站柜台用的动作，不应由地图 NPC 的
    // 状态机抽到（否则 24 小时移动商店在地图上会随机切成 shop 姿态）。
    if (key == u"info" || key == u"stand" || key == u"move" ||
        key == u"hide" || key == u"hideName" || key == u"shop" ||
        value.empty() || value[0] == nullptr) {
      continue;
    }
    if (!LoadFrameKeys(value[0]).empty()) {
      actions.push_back(key);
    }
  }
  return actions;
}

std::u16string LoadIdleAction(wz::Node* npc_node) {
  if (npc_node == nullptr) {
    return u"";
  }
  if (auto* stand = npc_node->get_child(u"stand");
      stand != nullptr && !LoadFrameKeys(stand).empty()) {
    return u"stand";
  }
  if (npc_node->get_children() == nullptr) {
    return u"";
  }
  for (const auto& [key, value] : *npc_node->get_children()) {
    if (key == u"info" || key == u"move" || value.empty() ||
        value[0] == nullptr) {
      continue;
    }
    if (!LoadFrameKeys(value[0]).empty()) {
      return key;
    }
  }
  return u"";
}

bool HasMoveAction(wz::Node* npc_node) {
  if (npc_node == nullptr) {
    return false;
  }
  auto* move = npc_node->get_child(u"move");
  return move != nullptr && !LoadFrameKeys(move).empty();
}

int RandomInt(int min, int max) {
  if (max <= min) {
    return min;
  }
  std::uniform_int_distribution<int> dist(min, max);
  return dist(RandomGameInstance::gen_);
}

uint64_t RandomWait() {
  return Window::dt_now_ +
         static_cast<uint64_t>(RandomInt(static_cast<int>(kNpcWaitMin),
                                         static_cast<int>(kNpcWaitMax)));
}

bool SetChat(GameNpc& g_npc, const std::vector<std::u16string>& keys) {
  // 095：有任务图标的 NPC 不显示说话气泡。
  if (NpcGameInstance::LoadQuestNode(g_npc) != nullptr) {
    return false;
  }
  if (keys.empty()) {
    return false;
  }
  const auto& key = keys[static_cast<size_t>(RandomInt(
      0, static_cast<int>(keys.size()) - 1))];
  auto text = NpcGameInstance::LoadNpcText(g_npc.id, key);
  if (text.empty()) {
    return false;
  }

  GameChatballoon chatballoon;
  chatballoon.text = std::move(text);
  // 095: NPC 使用 ChatBalloon.img/npc，而不是玩家气泡 0。
  chatballoon.path = u"npc";
  chatballoon.pos = {0, 0};
  chatballoon.size = 14;
  chatballoon.color = SDL_Color{156, 91, 97, 255};
  chatballoon.destroy = Window::dt_now_ + 5000;
  g_npc.chatballoon = std::move(chatballoon);
  return true;
}


}  // namespace

bool NpcLogicSystem::RunAnimate(GameNpc& g_npc) {
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto* action_node =
      npc_node == nullptr ? nullptr : npc_node->get_child(g_npc.action);
  auto keys = LoadFrameKeys(action_node);
  if (keys.empty()) {
    return true;
  }

  auto current_key = std::to_string(g_npc.ani_index);
  auto it = std::ranges::find(
      keys, std::u16string{current_key.begin(), current_key.end()});
  if (it == keys.end()) {
    g_npc.ani_index = FirstFrameIndex(action_node);
    it = keys.begin();
  }

  g_npc.ani_time += Window::delta_time_;
  const uint32_t delay = FrameDelay(action_node, *it);
  if (g_npc.ani_time < delay) {
    return false;
  }

  g_npc.ani_time = 0;
  ++it;
  if (it == keys.end()) {
    g_npc.ani_index = FirstFrameIndex(action_node);
    return true;
  }
  g_npc.ani_index = FrameNumber(*it);
  return false;
}

void NpcLogicSystem::ResetAnimate(GameNpc& g_npc) {
  g_npc.ani_time = 0;
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto* action_node =
      npc_node == nullptr ? nullptr : npc_node->get_child(g_npc.action);
  g_npc.ani_index = FirstFrameIndex(action_node);
}

// 095 CNpc::Init 的 bMapleTV 分支：电视不走普通 NPC 状态机（不移动、
// 不做手势、不闲聊），两路独立动画循环播放：
//   机身 UI/MapleTV.img/TVon（帧推进走 g_npc.ani_index/ani_time）；
//   广告 UI/MapleTV.img/TVmedia/<段>（tv_ani_index/tv_ani_time）。
void NpcLogicSystem::RunTvAnimate(GameNpc& g_npc) {
  auto advance = [](wz::Node* action, uint32_t& index, uint32_t& time) {
    if (action == nullptr) {
      return;
    }
    auto keys = LoadFrameKeys(action);
    if (keys.empty()) {
      return;
    }
    auto current_key = std::to_string(index);
    auto it = std::ranges::find(
        keys, std::u16string{current_key.begin(), current_key.end()});
    if (it == keys.end()) {
      index = FrameNumber(keys.front());
      it = keys.begin();
    }
    time += Window::delta_time_;
    if (time < FrameDelay(action, *it)) {
      return;
    }
    time = 0;
    ++it;
    index = it == keys.end() ? FrameNumber(keys.front()) : FrameNumber(*it);
  };
  advance(NpcGameInstance::LoadMapleTVNode(u"TVon"), g_npc.ani_index,
          g_npc.ani_time);
  std::u16string media = u"TVmedia/" + [&] {
    auto s = std::to_string(g_npc.tv_media);
    return std::u16string{s.begin(), s.end()};
  }();
  advance(NpcGameInstance::LoadMapleTVNode(media), g_npc.tv_ani_index,
          g_npc.tv_ani_time);
}

void NpcLogicSystem::EnterStand(GameNpc& g_npc) {
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto idle = LoadIdleAction(npc_node);
  if (!idle.empty() && idle != g_npc.action) {
    g_npc.action = std::move(idle);
    ResetAnimate(g_npc);
  }
  g_npc.state = NpcState::kStand;
  g_npc.duration = RandomWait();
  g_npc.hforce = std::nullopt;
  g_npc.hspeed = 0.0f;
}

void NpcLogicSystem::EnterAction(GameNpc& g_npc,
                                 const std::u16string& action) {
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto* action_node =
      npc_node == nullptr ? nullptr : npc_node->get_child(action);
  if (action_node == nullptr || LoadFrameKeys(action_node).empty()) {
    EnterStand(g_npc);
    return;
  }

  g_npc.action = action;
  g_npc.state = NpcState::kAction;
  ResetAnimate(g_npc);
  g_npc.hforce = std::nullopt;
  g_npc.hspeed = 0.0f;
  // 单个动作最长 30 秒：素材 delay 异常时不能让 NPC 永远停在 kAction
  const uint64_t cycle = std::min<uint64_t>(FrameCycleMs(action_node), 30000);
  g_npc.duration = Window::dt_now_ + std::max<uint64_t>(1000, cycle);
}

void NpcLogicSystem::EnterMove(GameNpc& g_npc) {
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto* move_node = npc_node == nullptr ? nullptr : npc_node->get_child(u"move");
  if (move_node == nullptr || LoadFrameKeys(move_node).empty()) {
    EnterStand(g_npc);
    return;
  }

  const float low = static_cast<float>(std::min(g_npc.rx0, g_npc.rx1));
  const float high = static_cast<float>(std::max(g_npc.rx0, g_npc.rx1));

  if (high - low < 2.0f) {
    EnterStand(g_npc);
    return;
  }

  bool move_right = false;
  if (g_npc.pos.x <= low + 2.0f) {
    move_right = true;
  } else if (g_npc.pos.x >= high - 2.0f) {
    move_right = false;
  } else {
    move_right = RandomInt(0, 1) != 0;
  }

  g_npc.action = u"move";
  g_npc.state = NpcState::kMove;
  ResetAnimate(g_npc);
  g_npc.hforce = move_right ? kMoveForce : -kMoveForce;
  g_npc.hspeed = 0.0f;
  // 与 Mob/Character 一致：flip=true 表示朝右
  g_npc.flip = move_right;
  g_npc.duration =
      Window::dt_now_ + static_cast<uint64_t>(RandomInt(
                            static_cast<int>(kNpcMoveMin),
                            static_cast<int>(kNpcMoveMax)));
}

bool NpcLogicSystem::RunMove(GameNpc& g_npc) {
  if (!g_npc.hforce.has_value() || !g_npc.hspeed.has_value()) {
    return false;
  }

  const float low = static_cast<float>(std::min(g_npc.rx0, g_npc.rx1));
  const float high = static_cast<float>(std::max(g_npc.rx0, g_npc.rx1));
  auto border = MapInfoGameInstance::LoadMrBorder(SceneSystemInstance::map_id_);
  border.x = low;
  border.w = high;

  float vspeed = 0.0f;
  float force = *g_npc.hforce;   // 副本：Walk 会递减它
  // force 用局部副本：Physic::Walk 会按摩擦递减这个引用，
  // 直接传 g_npc.hforce 会让推力被逐帧消耗到 0，NPC 就原地踏步不动了。
  const bool walked =
      Physic::Walk(g_npc.pos, Window::delta_time_ / 1000.0f, *g_npc.hspeed,
                   vspeed, force, -100.0f, 100.0f, 800.0f, false,
                   g_npc.fh, border, FootholdGameInstance::data_);

  if (!walked) {
    return false;
  }

  // 撞到 rx0/rx1 时掉头，避免贴着边界持续播放 move
  if (force < 0.0f && g_npc.pos.x <= low + 0.01f) {
    g_npc.hforce = kMoveForce;
    g_npc.hspeed = 0.0f;
    g_npc.flip = true;
  } else if (force > 0.0f && g_npc.pos.x >= high - 0.01f) {
    g_npc.hforce = -kMoveForce;
    g_npc.hspeed = 0.0f;
    g_npc.flip = false;
  }
  return true;
}

void NpcLogicSystem::UpdateChat(GameNpc& g_npc) {
  // 095：MapleTV 摆设不闲聊（留言由 CMapleTVMan 服务器推送，本服无）。
  if (g_npc.maple_tv) {
    return;
  }
  // 095：NPC 头顶有任务图标时，隐藏说话气泡。
  if (NpcGameInstance::LoadQuestNode(g_npc) != nullptr) {
    g_npc.chatballoon = std::nullopt;
    return;
  }
  if (g_npc.chatballoon.has_value() &&
      g_npc.chatballoon->destroy < Window::dt_now_) {
    g_npc.chatballoon = std::nullopt;
  }

  // 095：说话只由独立计时器控制，和移动路径/动作状态无关。
  if (g_npc.next_chat == 0) {
    g_npc.next_chat = RandomWait();
    return;
  }
  if (Window::dt_now_ < g_npc.next_chat) {
    return;
  }
  g_npc.next_chat = RandomWait();
  if (g_npc.chatballoon.has_value()) {
    return;
  }

  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto* info = npc_node == nullptr ? nullptr : npc_node->get_child(u"info");
  auto root_speak = LoadSpeakKeys(info);
  if (!root_speak.empty()) {
    SetChat(g_npc, root_speak);
  }
}

void NpcLogicSystem::ChooseNext(GameNpc& g_npc) {
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto gestures = LoadGestureActions(npc_node);
  const bool can_move =
      HasMoveAction(npc_node) && std::abs(g_npc.rx1 - g_npc.rx0) >= 2;


  // 095: 说话由 UpdateChat 的独立计时器处理，这里只切换移动/动作/站立。
  if (can_move && RandomInt(0, 1) == 0) {
    EnterMove(g_npc);
    return;
  }

  if (!gestures.empty()) {
    const auto& action = gestures[static_cast<size_t>(
        RandomInt(0, static_cast<int>(gestures.size()) - 1))];
    EnterAction(g_npc, action);
    return;
  }

  EnterStand(g_npc);
}

void NpcLogicSystem::ChooseAfterMove(GameNpc& g_npc) {
  // 095: move 结束后的下一状态不能继续是 move。
  auto* npc_node = NpcGameInstance::LoadLinkNpcNode(g_npc.id);
  auto gestures = LoadGestureActions(npc_node);
  if (!gestures.empty()) {
    const auto& action = gestures[static_cast<size_t>(
        RandomInt(0, static_cast<int>(gestures.size()) - 1))];
    EnterAction(g_npc, action);
    return;
  }
  EnterStand(g_npc);
}
bool NpcLogicSystem::Run() {
  for (auto& page : NpcGameInstance::data_) {
    for (auto& g_npc : page) {
      // 095 bMapleTV：电视旁路普通状态机，只播机身 + 广告双路动画。
      if (g_npc.maple_tv) {
        RunTvAnimate(g_npc);
        continue;
      }
      UpdateChat(g_npc);

      switch (g_npc.state) {
        case NpcState::kMove: {
          if (!RunMove(g_npc)) {
            EnterStand(g_npc);
            break;
          }
          RunAnimate(g_npc);
          if (Window::dt_now_ >= g_npc.duration) {
            // 095: 移动路径结束后重新抽取动作/说话，没有则继续移动。
            ChooseAfterMove(g_npc);
          }
          break;
        }
        case NpcState::kAction: {
          if (RunAnimate(g_npc) || Window::dt_now_ >= g_npc.duration) {
            EnterStand(g_npc);
          }
          break;
        }
        case NpcState::kStand:
        default: {
          RunAnimate(g_npc);
          if (Window::dt_now_ >= g_npc.duration) {
            ChooseNext(g_npc);
          }
          break;
        }
      }
    }
  }
  return true;
}

}  // namespace sdlms
