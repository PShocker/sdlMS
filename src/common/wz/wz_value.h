#pragma once

#include <wz/Node.h>
#include <wz/Property.h>
#include <wz/Types.h>

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sdlms {

// 095/CW 的地图素材里同类数值字段的类型并不统一：obj 帧的 a0 常是 Int，
// 而 a1/delay 有时被存成 String（"125"）。直接 static_cast 成
// Property<int>* 会按字符串对象的内部字节读，得到垃圾值（医院灯光的
// 透明度就是这样变成随机闪烁的）。这里统一按数值解析，和 maplegd 的
// WzNode.get_int（Int / Float / String 都能读）保持一致。
inline std::optional<int32_t> WzParseInt(std::u16string_view text) {
  std::string ascii;
  ascii.reserve(text.size());
  for (char16_t c : text) {
    if (c > 0x7F) {
      return std::nullopt;
    }
    ascii.push_back(static_cast<char>(c));
  }
  size_t begin = 0;
  size_t end = ascii.size();
  while (begin < end && (ascii[begin] == ' ' || ascii[begin] == '\t')) {
    begin++;
  }
  while (end > begin && (ascii[end - 1] == ' ' || ascii[end - 1] == '\t' ||
                         ascii[end - 1] == '\r' || ascii[end - 1] == '\n')) {
    end--;
  }
  int32_t value = 0;
  auto [ptr, ec] =
      std::from_chars(ascii.data() + begin, ascii.data() + end, value);
  if (ec != std::errc() || ptr != ascii.data() + end) {
    return std::nullopt;
  }
  return value;
}

inline std::optional<double> WzParseFloat(std::u16string_view text) {
  std::string ascii;
  ascii.reserve(text.size());
  for (char16_t c : text) {
    if (c > 0x7F) {
      return std::nullopt;
    }
    ascii.push_back(static_cast<char>(c));
  }
  try {
    return std::stod(ascii);
  } catch (...) {
    return std::nullopt;
  }
}

// 数值字段（Int / UnsignedShort / Float / Double / String）统一读成 double。
inline std::optional<double> WzGetNumber(wz::Node* node) {
  if (node == nullptr) {
    return std::nullopt;
  }
  switch (node->type) {
    case wz::Type::Int:
      return static_cast<double>(
          static_cast<wz::Property<int32_t>*>(node)->get());
    case wz::Type::UnsignedShort:
      return static_cast<double>(
          static_cast<wz::Property<uint16_t>*>(node)->get());
    case wz::Type::Float:
      return static_cast<double>(
          static_cast<wz::Property<float>*>(node)->get());
    case wz::Type::Double:
      return static_cast<wz::Property<double>*>(node)->get();
    case wz::Type::String:
      return WzParseFloat(
          static_cast<wz::Property<std::u16string>*>(node)->get());
    default:
      return std::nullopt;
  }
}

inline std::optional<int32_t> WzGetInt(wz::Node* node) {
  auto number = WzGetNumber(node);
  if (!number.has_value()) {
    return std::nullopt;
  }
  return static_cast<int32_t>(*number);
}

inline int32_t WzGetInt(wz::Node* node, int32_t fallback) {
  auto value = WzGetInt(node);
  return value.has_value() ? *value : fallback;
}

inline std::optional<float> WzGetFloat(wz::Node* node) {
  auto number = WzGetNumber(node);
  if (!number.has_value()) {
    return std::nullopt;
  }
  return static_cast<float>(*number);
}

inline float WzGetFloat(wz::Node* node, float fallback) {
  auto value = WzGetFloat(node);
  return value.has_value() ? *value : fallback;
}

// 字符串字段（有些字符串字段也存成 Int）。
inline std::optional<std::u16string> WzGetString(wz::Node* node) {
  if (node == nullptr) {
    return std::nullopt;
  }
  if (node->type == wz::Type::String) {
    return static_cast<wz::Property<std::u16string>*>(node)->get();
  }
  if (node->type == wz::Type::Int) {
    auto text = std::to_string(static_cast<wz::Property<int32_t>*>(node)->get());
    return std::u16string{text.begin(), text.end()};
  }
  return std::nullopt;
}

// 帧节点：可能是 UOL，要解析到真实节点。
inline wz::Node* WzResolveFrame(wz::Node* frame) {
  for (int depth = 0; depth < 16 && frame != nullptr; ++depth) {
    if (frame->type != wz::Type::UOL) {
      break;
    }
    frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
  }
  return frame;
}

inline wz::Node* WzGetFrame(wz::Node* art, uint32_t index) {
  if (art == nullptr) {
    return nullptr;
  }
  return WzResolveFrame(art->get_child(std::to_string(index)));
}

}  // namespace sdlms
