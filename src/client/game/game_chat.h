#pragma once

#include <cstdint>
#include <string>

namespace sdlms {

enum class GameChatEnum {
  kMap,
  kWhisper,
  kParty,
  kGuild,
  // 095 CHATLOG_ADD 的 type 7：系统提示。显示在状态栏聊天记录里，
  // 不带“名字:”前缀（怪物技能 debuff 提示等）。
  kSystem,
};

struct GameChat {
  uint64_t client_id;
  GameChatEnum type;
  std::u16string owner;
  std::u16string text;

  uint64_t time;
};

}  // namespace sdlms
