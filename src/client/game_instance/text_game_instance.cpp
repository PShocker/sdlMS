#include "src/client/game_instance/text_game_instance.h"

#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/ui/minimap_ui_system.h"

#include <SDL3/SDL_stdinc.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <cstddef>
#include <cstring>
#include <flat_map>
#include <string>

namespace sdlms {

std::u16string TextGameInstance::ReplaceN(std::u16string str) {
  std::u16string_view pattern = u"\\n";
  std::u16string_view replacement = u"\n";
  size_t pos = 0;
  while ((pos = str.find(pattern, pos)) != std::u16string::npos) {
    str.replace(pos, pattern.size(), replacement);
    pos += replacement.size();  // 跳过替换后的内容
  }
  pattern = u"\\r";
  replacement = u"";
  pos = 0;
  while ((pos = str.find(pattern, pos)) != std::u16string::npos) {
    str.replace(pos, pattern.size(), replacement);
    pos += replacement.size();  // 跳过替换后的内容
  }
  return str;
}

std::u16string TextGameInstance::ReplaceR(std::u16string text) {
  std::u16string result = text;
  size_t pos = 0;

  while (true) {
    // 查找 '#'
    size_t start = result.find(u'#', pos);
    if (start == std::u16string::npos)
      break;

    // 检查是否是 #m 或 #p
    if (start + 2 >= result.length())
      break;

    char type = result[start + 1];
    if (type != u'm' && type != u'p' && type != u'o' && type != u't' &&
        type != u'h' && type != u'q' && type != u'y' && type != u'z' &&
        type != u'a' && type != u'u') {
      pos = start + 1;
      continue;
    }

    // 查找结束的 '#'
    size_t end = result.find(u'#', start + 2);
    if (end == std::u16string::npos)
      break;

    // 提取数字
    std::u16string num_str = result.substr(start + 2, end - start - 2);

    // 检查是否全是数字
    bool is_number = true;
    for (char16_t c : num_str) {
      if (!std::isdigit(c)) {
        is_number = false;
        break;
      }
    }

    if (!is_number || num_str.empty()) {
      pos = start + 1;
      continue;
    }

    // 获取替换文本
    std::u16string replacement;
    switch (type) {
      case u'm': {
        // get map name
        int id = std::stoi(std::string{num_str.begin(), num_str.end()});
        auto MapName = MinimapUiSystem::LoadMapName(id).map_name;
        replacement = MapName;
        break;
      }
      case u'p': {
        auto npc_name = NpcGameInstance::LoadNpcText(num_str, u"name");
        replacement = npc_name;
        break;
      }
      case u'o': {
        // mob
        auto mob_name = MobGameInstance::LoadMobName(num_str);
        replacement = mob_name;
        break;
      }
      case u't': {
        std::u16string item_name;
        // item(equip)
        if (num_str.length() < 8) {
          num_str.insert(0, 8 - num_str.length(), u'0');
        }
        if (EquipGameInstance::CheckEquip(num_str)) {
          item_name = EquipGameInstance::LoadEquipName(num_str);
        } else {
          item_name = ItemGameInstance::LoadItemText(num_str, u"name");
        }
        replacement = item_name;
        break;
      }
      case u'z': {
        // #z is an item name with the full tooltip attached by the dialog
        // renderer (#i/#v carries the tooltip hit area). Name text is the same.
        std::u16string id_text = num_str;
        if (id_text.length() < 8) {
          id_text.insert(0, 8 - id_text.length(), u'0');
        }
        replacement = ItemGameInstance::LoadItemText(id_text, u"name");
        if (replacement.empty()) {
          replacement = EquipGameInstance::LoadEquipName(id_text);
        }
        break;
      }
      case u'h': {
        replacement = CharacterGameInstance::self_.name;
        break;
      }
      case u'q': {
        auto id_text = num_str;
        if (id_text.length() < 7) {
          id_text.insert(0, 7 - id_text.length(), u'0');
        }
        replacement = SkillGameInstance::LoadSkiName(id_text).name;
        break;
      }
      case u'y': {
        auto id_text = num_str;
        // QuestData keys are the decimal id followed by ".img".
        auto* q = QuestGameInstance::LoadQuestNode(id_text + u".img");
        if (q != nullptr) {
          if (auto* name = q->find(u"QuestInfo/name");
              name != nullptr && name->type == wz::Type::String) {
            replacement =
                static_cast<wz::Property<std::u16string>*>(name)->get();
          }
        }
        break;
      }
      case u'a': {
        // #a<quest id * 10 + entry> is "killed / need" for a quest's mob.
        const auto token = std::stoll(std::string{num_str.begin(),
                                                  num_str.end()});
        if (token % 10 != 0) {
          const auto qid =
              std::to_string(token / 10) + ".img";
          std::u16string qkey{qid.begin(), qid.end()};
          auto* q = QuestGameInstance::LoadQuestNode(qkey);
          if (q != nullptr) {
            const auto entry = (token % 10) - 1;
            const auto entry_text = std::to_string(entry);
            std::u16string entry16(entry_text.begin(), entry_text.end());
            auto* mob = q->find(u"Check/1/mob/" + entry16);
            if (mob != nullptr) {
              int mob_id = 0;
              int need = 0;
              if (auto* id_node = mob->get_child(u"id");
                  id_node != nullptr && id_node->type == wz::Type::Int) {
                mob_id =
                    static_cast<wz::Property<int>*>(id_node)->get();
              }
              if (auto* count_node = mob->get_child(u"count");
                  count_node != nullptr &&
                  count_node->type == wz::Type::Int) {
                need =
                    static_cast<wz::Property<int>*>(count_node)->get();
              }
              unsigned killed = 0;
              if (auto it = QuestGameInstance::progress_quests_.find(qkey);
                  it != QuestGameInstance::progress_quests_.end()) {
                auto id_text = std::to_string(mob_id);
                if (id_text.size() < 7) {
                  id_text.insert(0, 7 - id_text.size(), '0');
                }
                std::u16string mid{id_text.begin(), id_text.end()};
                if (auto m = it->second.mob.find(mid);
                    m != it->second.mob.end()) {
                  killed = m->second.count;
                }
              }
              const auto count_str =
                  std::to_string(killed) + " / " + std::to_string(need);
              replacement = LoadU16str(count_str.c_str());
            }
          }
        }
        break;
      }
      case u'u': {
        const auto qid = std::to_string(std::stoll(
                             std::string{num_str.begin(), num_str.end()})) +
                         ".img";
        std::u16string qkey{qid.begin(), qid.end()};
        if (QuestGameInstance::progress_quests_.contains(qkey)) {
          replacement = u"进行中";
        } else if (QuestGameInstance::complete_quests_.contains(qkey)) {
          replacement = u"已完成";
        } else {
          replacement = u"未开始";
        }
        break;
      }
    }

    // 执行替换
    result.replace(start, end - start + 1, replacement);
    pos = start + replacement.length();
  }

  return result;
}

std::u16string TextGameInstance::LoadRstr(wz::Node* node) {
  // 数据缺条目时调用方可能传空指针（例如没有 String 条目的道具名），
  // 这里防御一下，避免直接解空。
  if (node == nullptr || node->type != wz::Type::String) {
    return u"";
  }
  static std::flat_map<wz::Node*, std::u16string> cache;
  std::u16string r;
  if (!cache.contains(node)) {
    r = static_cast<wz::Property<std::u16string>*>(node)->get();
    r = ReplaceN(r);
    // #h / #a / #u depend on the current character/quest state, so their
    // resolved text must not be cached across a character switch or progress.
    const bool dynamic =
        r.find(u"#h") != std::u16string::npos ||
        r.find(u"#a") != std::u16string::npos ||
        r.find(u"#u") != std::u16string::npos;
    r = ReplaceR(r);
    size_t pos = 0;
    const std::u16string tok = u"#c";
    const auto is_digits = [](const std::u16string& s) {
      if (s.empty())
        return false;
      for (char16_t c : s)
        if (c < u'0' || c > u'9')
          return false;
      return true;
    };
    bool replace = dynamic;
    while ((pos = r.find(tok, pos)) != std::u16string::npos) {
      auto itm_id = r.substr(pos + 2, 7);
      if (!is_digits(itm_id)) {
        pos += tok.size();  // 关键：跳过整个 tok，避免重复/死循环
        continue;
      }
      itm_id = u"0" + itm_id;
      auto num = PackageGameInstance::LoadItemNum(itm_id);
      auto tmp = std::to_string(num);
      std::u16string tmp2{tmp.begin(), tmp.end()};
      r.replace(pos, 10, tmp2);
      replace = true;
      pos += tmp2.size();
    }
    if (!replace) {
      cache[node] = r;
    } else {
      return r;
    }
  }
  return cache.at(node);
}

std::u16string TextGameInstance::LoadU16str(const char* text) {
  size_t utf8_len = std::strlen(text);
  char* utf16_data = SDL_iconv_string("UTF-16LE", "UTF-8", text, utf8_len);
  // 直接构造,SDL已经添加了null终止符
  auto u16_ptr = reinterpret_cast<const char16_t*>(utf16_data);
  std::u16string result(u16_ptr);  // 自动查找null终止符
  SDL_free(utf16_data);
  return result;
}

std::string TextGameInstance::LoadU8str(const std::u16string& str) {
  size_t in_bytes = str.length() * sizeof(char16_t);
  char* utf8_text =
      SDL_iconv_string("UTF-8", "UTF-16LE", (const char*)str.c_str(), in_bytes);
  std::string result(utf8_text);
  SDL_free(utf8_text);
  return result;
}

std::string TextGameInstance::FormatWithCommas(uint64_t value) {
  char buf[32];
  auto [ptr, ec] = std::to_chars(buf, buf + 32, value);
  std::string s(buf, ptr);
  for (int i = s.size() - 3; i > 0; i -= 3)
    s.insert(i, ",");
  return s;
}

}  // namespace sdlms
