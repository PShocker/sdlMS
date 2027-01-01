#pragma once

#include <wz/Node.h>

#include <string>

namespace sdlms {

class TextGameInstance {
 private:
  static std::u16string ReplaceN(std::u16string str);

 public:
  static std::u16string LoadRstr(wz::Node* node);
  // 替换富文本里的名字引用指令（#t 道具名、#p NPC 名、#m 地图名等）。
  // 脚本直接拼出来的文本不经过 LoadRstr，绘制前也需要走这里。
  static std::u16string ReplaceR(std::u16string text);

  static std::u16string LoadU16str(const char* text);
  static std::string LoadU8str(const std::u16string& str);
  static std::string FormatWithCommas(uint64_t value);
};

}  // namespace sdlms
