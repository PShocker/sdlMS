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

// 聊天行的文字颜色（maplegd ChatLog.TEXT_COLORS）：私聊绿、组队浅蓝，其余白。
struct GameChatColor {
  uint8_t r = 255;
  uint8_t g = 255;
  uint8_t b = 255;
};

inline GameChatColor ChatColor(GameChatEnum type) {
  switch (type) {
    case GameChatEnum::kWhisper: {
      return {0, 255, 0};
    }
    case GameChatEnum::kParty: {
      // maplegd ChatLog.TEXT_COLORS：Color(0xFF99CCFF)。Godot 的 Color(hex)
      // 是 RGBA，不是 ARGB，所以这是粉红 (255,153,204)，不是浅蓝。
      return {255, 153, 204};
    }
    default: {
      return {};
    }
  }
}

}  // namespace sdlms
