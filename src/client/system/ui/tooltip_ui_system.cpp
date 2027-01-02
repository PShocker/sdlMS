#include "src/client/system/ui/tooltip_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <ctime>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

static SDL_FPoint FitHoverTooltip(float x, float y, float w, float h);

// 装备 info 里可能缺 reqSTR/reqDEX 之类的字段（宠物装备只有 reqLevel/tuc），
// 缺失时按 0 处理。
static int LoadEquipReqInt(wz::Node* info, const char16_t* key) {
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(key);
  if (node == nullptr || node->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int>*>(node)->get();
}

// 带性别限制的装备（id 千位 0/5 男、1/6 女，和 FitsGender 同一条规则）
// 在名字后加 "(男)"/"(女)"，对应 095 GetItemName 的性别后缀。
static std::u16string EquipGenderSuffix(const std::u16string& id) {
  int value = 0;
  try {
    value = std::stoi(std::string{id.begin(), id.end()});
  } catch (...) {
    return {};
  }
  if (value <= 0) {
    return {};
  }
  const int digit = (value / 1000) % 10;
  int gender = -1;
  if (digit == 0 || digit == 5) {
    gender = 0;
  } else if (digit == 1 || digit == 6) {
    gender = 1;
  }
  if (gender < 0) {
    return {};
  }
  if (WzResource::GetLanguage() == WzLanguage::kEnglish) {
    return gender == 0 ? u"(M)" : u"(F)";
  }
  return gender == 0 ? u"(男)" : u"(女)";
}

// 装备 tooltip 的标题：名字后面带性别标签。强化后缀 "(+n)" 由调用方
// 在这个结果之后追加（maplegd：性别后缀在强化后缀之前）。
static std::u16string LoadEquipTooltipName(const std::u16string& id) {
  auto name = EquipGameInstance::LoadEquipName(id);
  if (name.empty()) {
    return name;
  }
  return name + EquipGenderSuffix(id);
}

static std::u16string FormatUtcDateTime(uint64_t unix_ms) {
  std::time_t seconds = static_cast<std::time_t>(unix_ms / 1000);
  std::tm tm{};
  if (auto* g = std::gmtime(&seconds); g != nullptr) {
    tm = *g;
  }
  char buf[32]{};
  std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
  const std::string date{buf};
  return std::u16string{date.begin(), date.end()};
}

// 非装备道具的 flag / 到期 / 冷却行（maplegd ItemToolTip.FLAGS、USABLE_UNTIL、
// COOLDOWN_LINE）。sdlMS 的 Item 提示是“描述 + 附加行”，这里把它们接在描述
// 后面，同时让 LoadItemWh 一起量高度。
static std::u16string BuildItemExtraText(const GameItem& item) {
  auto* info = ItemGameInstance::LoadItemInfo(item.id, 0);
  auto read_int = [info](const char16_t* key) {
    if (info == nullptr) {
      return 0;
    }
    auto* node = info->get_child(key);
    return node != nullptr && node->type == wz::Type::Int
               ? static_cast<wz::Property<int>*>(node)->get()
               : 0;
  };
  std::u16string text;
  auto append = [&text](const std::u16string& line) {
    if (!text.empty()) {
      text += u"\n";
    }
    text += line;
  };
  if (read_int(u"only") != 0) {
    append(WzResource::LoadMSString(u"tooltip2/t0", u"One-of-a-kind Item"));
  }
  // 其他栏（Etc）的任务道具不显示额外的“任务道具”说明。
  if (read_int(u"quest") != 0 && item.type != ItemEnum::kEtc) {
    append(WzResource::LoadMSString(u"tooltip2/t1", u"Quest Item"));
  }
  // 不显示 tradeBlock 对应的 “Untradable” 行。
  if (read_int(u"onlyEquip") != 0) {
    append(WzResource::LoadMSString(u"tooltip2/t2", u"Unique Equipped Item"));
  }
  if (read_int(u"accountSharable") != 0) {
    append(WzResource::LoadMSString(
        u"tooltip2/t3", u"Account-bound. Transferable within world."));
  }
  const int cooldown = read_int(u"useCooldown");
  if (cooldown > 0) {
    const auto s = std::to_string(cooldown);
    append(WzResource::LoadMSString(u"tooltip2/t4", u"Cooldown: ") +
           std::u16string{s.begin(), s.end()} + u" sec");
  }
  if (item.expire != 0) {
    append(WzResource::LoadMSString(u"tooltip2/t5", u"Usable Until: ") +
           FormatUtcDateTime(item.expire) + u" UTC");
  }
  return text;
}

static constexpr uint32_t kPetSkillNameOrder[] = {
    PetGameInstance::kSkillPickupItem,
    PetGameInstance::kSkillLongRange,
    PetGameInstance::kSkillDropSweep,
    PetGameInstance::kSkillIgnoreItem,
    PetGameInstance::kSkillPickupAll,
    PetGameInstance::kSkillConsumeHP,
    PetGameInstance::kSkillConsumeMP,
    PetGameInstance::kSkillAutoBuff,
    PetGameInstance::kSkillSmart,
    PetGameInstance::kSkillGiant,
    PetGameInstance::kSkillShop,
};
static constexpr uint32_t kPetSkillLineOrder[] = {
    PetGameInstance::kSkillPickupItem,
    PetGameInstance::kSkillConsumeHP,
    PetGameInstance::kSkillLongRange,
    PetGameInstance::kSkillDropSweep,
    PetGameInstance::kSkillConsumeMP,
    PetGameInstance::kSkillIgnoreItem,
    PetGameInstance::kSkillAutoBuff,
    PetGameInstance::kSkillSmart,
    PetGameInstance::kSkillGiant,
    PetGameInstance::kSkillShop,
};

struct PetTooltipRow {
  std::u16string text;
  bool orange = false;
};

struct PetTooltipInfo {
  bool is_pet = false;
  std::u16string title;
  std::u16string description;
  std::vector<PetTooltipRow> rows;
  float shift = 0.0f;
};

// maplegd ItemToolTip 的宠物说明（pets.md "The pet tooltip"）：
//   标题（自定义名字时 "名字（道具名）"）
//   居中行：无法交易（已召唤/模板 tradeBlock）、生命之水/魔力持续时间
//   描述 + "技能：金币磁铁、..." + (已学习/未登记) + [可用命令] + 提示 + 例
// 非售卖（背包页）才显示记录里的名字/技能差异；Cash Shop 售卖列表只显示
// 模板技能、命令和魔力持续时间。
static PetTooltipInfo BuildPetTooltipInfo(const GameItem& item, bool sale) {
  PetTooltipInfo result;
  if (!PetGameInstance::IsPetItem(item.id)) {
    return result;
  }
  result.is_pet = true;
  const auto item_name = ItemGameInstance::LoadItemText(item.id, u"name");
  // 宠物状态挂在道具自己身上（GameCashItem::pet，maplegd 的库存条目第三元）：
  // 同 id 的两件宠物各看各的状态，商城售卖列表里的临时对象没有状态。
  const PetSaveData* record = nullptr;
  if (item.type == ItemEnum::kCash) {
    const auto& cash = static_cast<const GameCashItem&>(item);
    if (cash.pet.has_value()) {
      record = &cash.pet.value();
    }
  }
  const bool has_record = !sale && record != nullptr;

  result.title = item_name;
  if (has_record && !record->name.empty() && record->name != item_name) {
    // maplegd PET_NAME_LINE = "%s (%s)"；中文用全角括号，英文用半角。
    result.title =
        record->name + WzResource::LoadMSString(u"petName/openParen", u"（") +
        item_name + WzResource::LoadMSString(u"petName/closeParen", u"）");
  }

  int trade_block = 0;
  if (auto* info = ItemGameInstance::LoadItemInfo(item.id, 0);
      info != nullptr) {
    if (auto* node = info->get_child(u"tradeBlock");
        node != nullptr && node->type == wz::Type::Int) {
      trade_block = static_cast<wz::Property<int32_t>*>(node)->get();
    }
  }
  // maplegd _is_untradable：模板 tradeBlock 或已经召唤过（sdlMS 里宠物
  // 记录在第一次召唤时建立，所以记录存在即近似 summoned）。
  if (trade_block != 0 || has_record) {
    result.rows.push_back(
        {WzResource::LoadMSString(u"tradeBlock", u"无法交易"), true});
  }

  if (sale) {
    const auto days = PetGameInstance::LoadPetLifeDays(item.id);
    const auto days_text = std::to_string(days);
    result.rows.push_back(
        {WzResource::LoadMSString(u"petLife/durationPrefix",
                                  u"魔力持续时间：") +
             std::u16string{days_text.begin(), days_text.end()} +
             WzResource::LoadMSString(u"petLife/durationSuffix", u" 天"),
         false});
  } else if (record == nullptr || record->expire == 0) {
    result.rows.push_back(
        {WzResource::LoadMSString(u"petLife/never",
                                  u"这只神奇的宠物永远不会消失！"),
         false});
  } else if (PetGameInstance::IsPetDead(*record)) {
    result.rows.push_back(
        {WzResource::LoadMSString(u"petLife/dried", u"生命之水已经耗尽了。"),
         false});
  } else {
    result.rows.push_back(
        {WzResource::LoadMSString(u"petLife/expirePrefix",
                                  u"生命之水耗尽时间：") +
             FormatUtcDateTime(record->expire) +
             WzResource::LoadMSString(u"petLife/utcSuffix", u" UTC"),
         false});
  }

  const bool dead =
      !sale && record != nullptr && PetGameInstance::IsPetDead(*record);
  auto desc = ItemGameInstance::LoadItemText(item.id, u"desc");
  if (dead) {
    auto dead_desc = ItemGameInstance::LoadItemText(item.id, u"descD");
    if (!dead_desc.empty()) {
      desc = std::move(dead_desc);
    }
  }

  const uint32_t defaults =
      PetGameInstance::LoadTemplateDefaultSkills(item.id);
  const auto sep = WzResource::LoadMSString(u"petListSep", u"、");
  std::u16string skill_text =
      WzResource::LoadMSString(u"petSkill/linePrefix", u"技能：金币磁铁");
  for (const uint32_t flag : kPetSkillNameOrder) {
    if ((defaults & flag) == 0) {
      continue;
    }
    auto name = PetGameInstance::LoadPetSkillName(flag);
    if (!name.empty()) {
      skill_text += sep + name;
    }
  }
  if (!desc.empty()) {
    desc += u"\n";
  }
  desc += u"#Y" + skill_text + u"#l";

  if (has_record) {
    for (const uint32_t flag : kPetSkillLineOrder) {
      auto name = PetGameInstance::LoadPetSkillName(flag);
      if (name.empty()) {
        continue;
      }
      const bool in_template = (defaults & flag) != 0;
      const bool in_record = (record->skill & flag) != 0;
      if (in_record && !in_template) {
        desc += u"\n#Z" + name +
                WzResource::LoadMSString(u"petSkill/learnedSuffix",
                                         u"（已学习）") +
                u"#l";
      } else if (in_template && !in_record) {
        desc += u"\n#Z" + name +
                WzResource::LoadMSString(u"petSkill/unregisteredSuffix",
                                         u"（该宠物未登记此技能）") +
                u"#l";
      }
    }
  }

  const auto command_lines = PetGameInstance::LoadPetCommandLines(item.id);
  if (!command_lines.empty()) {
    desc += u"\n" +
            WzResource::LoadMSString(u"petCommand/header", u"[可用命令]");
    // 参考实现（095/CW）只列词表，从没说这些词要在哪里输入；这里补一句，
    // 否则玩家看到「等级 1 以上：坐下、便便」也不知道怎么用。
    // 别名汉化成中文常用词后，裸词会误吞聊天，所以规定只有 ! 开头才是指令。
    desc += u"\n" +
            WzResource::LoadMSString(
                u"petCommand/usage",
                u"在聊天框里以 ! 开头再输入这些词，才能指挥宠物。");
    for (const auto& line : command_lines) {
      desc += u"\n" + line;
    }
    // 工程按要求去掉了 /pet 的 15 级门槛，且气泡会广播给同地图玩家，
    // 所以这里不再写参考实现（095）那句「15 级才能控制、别人看不到」。
    desc += u"\n" +
            WzResource::LoadMSString(
                u"petCommand/hint",
                u"提示：用 /Pet 可以让宠物复述你说的话，同地图的其他玩家也能看到。");
  }
  desc += u"\n" +
          WzResource::LoadMSString(u"petCommand/example",
                                   u"#Z例) /Pet [想说的话]#l");
  result.description = std::move(desc);

  if (!result.rows.empty()) {
    result.shift = 6.0f + 16.0f * static_cast<float>(result.rows.size());
  }
  return result;
}

static std::u16string CombineItemText(std::u16string desc,
                                      const GameItem& item) {
  auto extra = BuildItemExtraText(item);
  if (!extra.empty()) {
    if (!desc.empty()) {
      desc += u"\n";
    }
    desc += extra;
  }
  return desc;
}

int TooltipUiSystem::LoadEquipWidth(const std::u16string& id) {
  Freetype::LoadSize(15);
  auto equip_name = LoadEquipTooltipName(id);
  int w = Freetype::LoadW(equip_name);
  return std::max(w + 60, 238);
}

float TooltipUiSystem::LoadDecoBottomH(GameDecoItem& deco) {
  auto id = deco.id;
  auto desc = CombineItemText(EquipGameInstance::LoadEquipDesc(id), deco);
  if (desc.empty()) {
    return 20;
  }
  const auto width = LoadEquipWidth(id) - 24;
  Freetype::LoadSize(12);
  auto h = Freetype::LoadRh(desc, width, 1.3, std::nullopt);
  return h + 18;
}

float TooltipUiSystem::LoadEquipBottomH(GameEquipItem& equip) {
  auto& id = equip.id;
  // LoadEquipWidth 内部用 15 号字量标题，必须在切回 12 号之前取宽度；
  // 否则 args 求值会把 LoadRh 的字号改成 15（渲染时同理）。
  const auto desc_width = LoadEquipWidth(id) - 24;
  auto equip_inc = EquipGameInstance::LoadEquipInc(id);
  for (const auto& scroll : equip.scroll) {
    if (scroll.success) {
      auto scroll_inc = EquipGameInstance::LoadScrollInc(scroll.id);
      equip_inc.insert_range(scroll_inc);
    }
  }
  Freetype::LoadSize(12);
  auto h = Freetype::LoadLh();
  float desc_h = 0.0f;
  // 装备描述 / flag / 到期行（maplegd 装备 tooltip 的描述区和 flag 行）。
  auto desc = CombineItemText(EquipGameInstance::LoadEquipDesc(id), equip);
  if (!desc.empty()) {
    // 描述在 RenderEquipBottom 中画在最后一行下方 +4px；基础高度 180
    // 已经包含底部边框和间距，这里只补这 4px，避免 desc 下多空出一行。
    desc_h = Freetype::LoadRh(desc, desc_width, 1.3, std::nullopt) + 4.0f;
  }
  // RenderEquipBottomInc 每画一行 y 前进 h + 1，旧公式按 h 算每条属性，
  // 属性越多就少算越多（1002999 有 10 条属性，少 10px 被底框压住）。
  // 基础 180 + 一行字高已经覆盖 Type 和 Remaining Enhancements 两行；
  // 这里只补每条属性多出来的 1px 行距，不能给所有装备硬加一整行 14px。
  return h * (equip_inc.size() + 1) +
         static_cast<float>(equip_inc.size()) + desc_h;
}

void TooltipUiSystem::RenderEquipBottomInc(std::u16string label,
                                           std::u16string val, float x,
                                           float& y) {
  static auto dot1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Tooltip.img/Equip/Dot/1"));
  SDL_FRect pos_rect{
      x - 10,
      y + 9,
      static_cast<float>(dot1->w),
      static_cast<float>(dot1->h),
  };
  Window::Render(dot1, nullptr, &pos_rect);
  // static auto
  Freetype::LoadColor(240, 224, 104, 255);
  label += u":";
  Freetype::DrawLine(label, x, y);
  auto w = Freetype::LoadW(label);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(val, x + w + 2, y);
  auto h = Freetype::LoadLh();
  y += h + 1;
}

void TooltipUiSystem::RenderDecoBottom(GameDecoItem& deco, float x, float y) {
  auto id = deco.id;
  auto equip_inc = EquipGameInstance::LoadEquipInc(id);
  Freetype::LoadSize(12);
  auto h = Freetype::LoadLh();
  //   type
  auto equip_type = EquipGameInstance::LoadEquipTypeName(id);
  auto type_str = WzResource::LoadMSString(u"type");
  RenderEquipBottomInc(type_str, equip_type, x, y);

  auto w = LoadEquipWidth(deco.id);
  Freetype::LoadSize(12);

  auto desc = CombineItemText(EquipGameInstance::LoadEquipDesc(deco.id), deco);
  if (!desc.empty()) {
    x -= 10;
    y += 4;
    Freetype::DrawRstr(desc, x, y, w - 24, 1.3, std::nullopt);
  }
}

void TooltipUiSystem::RenderEquipBottom(GameEquipItem& equip, float x,
                                        float y) {
  auto id = equip.id;
  auto equip_inc = EquipGameInstance::LoadEquipInc(id);
  std::flat_map<EquipGameInstance::IncType, int> scroll_inc;
  for (const auto& scroll : equip.scroll) {
    if (scroll.success) {
      auto scroll_inc2 = EquipGameInstance::LoadScrollInc(scroll.id);
      for (auto [k, v] : scroll_inc2) {
        scroll_inc[k] += v;
      }
    }
  }

  Freetype::LoadSize(12);
  auto h = Freetype::LoadLh();
  //   type
  auto equip_type = EquipGameInstance::LoadEquipTypeName(id);
  auto type_str = WzResource::LoadMSString(u"type");
  RenderEquipBottomInc(type_str, equip_type, x, y);
  // weapon speed
  if (equip_inc.contains(EquipGameInstance::IncType::kWeaponSpeed)) {
    auto spd_str = WzResource::LoadMSString(u"attackSpeed");
    std::u16string val_str;
    auto val = equip_inc.at(EquipGameInstance::IncType::kWeaponSpeed);
    if (val >= 6) {
      // slow
      val_str = WzResource::LoadMSString(u"weapon/speed/slow");
    } else if (val > 4) {
      // Normal
      val_str = WzResource::LoadMSString(u"weapon/speed/normal");
    } else {
      // Fast
      val_str = WzResource::LoadMSString(u"weapon/speed/fast");
    }
    auto speed_val_str = std::to_string(val);
    auto speed_val_str2 =
        std::u16string{speed_val_str.begin(), speed_val_str.end()};
    val_str = val_str + u"(" + speed_val_str2 + u")";
    RenderEquipBottomInc(spd_str, val_str, x, y);
  }

  // 属性行按 maplegd ItemToolTip.STAT_LINES 的顺序显示：基础值 + 已成功卷轴
  // 的累计值。以前漏了 LUK / MaxHP / MaxMP / Magic Def / Evasion / Critical
  // Rate / Critical Damage，回避卷轴的 +EVA 不进列表，看起来就只剩鞋子本体
  // 的物理防御。
  struct StatLine {
    EquipGameInstance::IncType type;
    const char16_t* label;
  };
  static constexpr StatLine kStatLines[] = {
      {EquipGameInstance::IncType::kStr, u"str"},
      {EquipGameInstance::IncType::kDex, u"dex"},
      {EquipGameInstance::IncType::kInt, u"int"},
      {EquipGameInstance::IncType::kLuk, u"luk"},
      {EquipGameInstance::IncType::kMhp, u"mhp"},
      {EquipGameInstance::IncType::kMmp, u"mmp"},
      {EquipGameInstance::IncType::kWeaponPad, u"weaponAttack"},
      {EquipGameInstance::IncType::kWeaponMad, u"weaponMagic"},
      {EquipGameInstance::IncType::kPdd, u"pdd"},
      {EquipGameInstance::IncType::kMdd, u"mdd"},
      {EquipGameInstance::IncType::kAcc, u"acc"},
      {EquipGameInstance::IncType::kEva, u"eva"},
      {EquipGameInstance::IncType::kCrtr, u"crtr"},
      {EquipGameInstance::IncType::kCrtd, u"crtd"},
      {EquipGameInstance::IncType::kSpeed, u"speed"},
      {EquipGameInstance::IncType::kJump, u"jump"},
  };
  for (const auto& line : kStatLines) {
    const bool in_equip = equip_inc.contains(line.type);
    const bool in_scroll = scroll_inc.contains(line.type);
    if (!in_equip && !in_scroll) {
      continue;
    }
    const int base = in_equip ? equip_inc.at(line.type) : 0;
    std::string val_str = "+" + std::to_string(base);
    if (in_scroll) {
      const int added = scroll_inc.at(line.type);
      val_str = std::format("+{}({}+{})", base + added, base, added);
    }
    RenderEquipBottomInc(
        WzResource::LoadMSString(line.label),
        std::u16string{val_str.begin(), val_str.end()}, x, y);
  }
  // enh
  auto enh_str = WzResource::LoadMSString(u"remainingEnhancements");
  // 剩余强化次数 = 总次数 tuc − 已用掉的次数（成功失败都占 1 次）。
  // 旧存档里可能存在超过 tuc 的记录，这里夹到 0，避免显示成负数。
  const int enh_used = static_cast<int>(equip.scroll.size());
  const int val =
      std::max(0, static_cast<int>(EquipGameInstance::LoadEquipTuc(id)) -
                      enh_used);
  auto val_str = std::to_string(val);
  RenderEquipBottomInc(enh_str, std::u16string{val_str.begin(), val_str.end()},
                       x, y);

  // 描述 + flag/到期行（之前装备 tooltip 完全没有描述区）。
  auto desc = CombineItemText(EquipGameInstance::LoadEquipDesc(id), equip);
  if (!desc.empty()) {
    // 先取宽度（LoadEquipWidth 会把字号改成 15），再切回 12 号画描述。
    const auto desc_width = LoadEquipWidth(id) - 24;
    Freetype::LoadSize(12);
    Freetype::DrawRstr(desc, x - 10, y + 4, desc_width, 1.3,
                       std::nullopt);
  }
}

// req 属性素材优先读 sdlMS.wz 的 UI.img（新路径 Tooltip.img/Equip），
// 其次兼容旧的 UIToolTip.img/Item/Equip；都没有时再回退原 UI.wz。
static wz::Node* FindEquipReqAsset(const std::u16string& state,
                                   const std::u16string& key) {
  if (auto* node =
          WzResource::ui_->find(u"Tooltip.img/Equip/" + state + u"/" + key)) {
    return node;
  }
  return WzResource::ui_->find(
      u"UIToolTip.img/Item/Equip/" + state + u"/" + key);
}

void TooltipUiSystem::RenderEquipReq(uint32_t req, uint32_t val,
                                     const std::u16string& path, float x,
                                     float y) {
  const std::u16string state =
      req == 0 ? u"Disabled" : (req > val ? u"Cannot" : u"Can");
  auto* label_node = FindEquipReqAsset(state, path);
  if (label_node == nullptr) {
    return;
  }
  SDL_Texture* texture = WzResource::LoadTexture(label_node);
  if (texture == nullptr) {
    return;
  }
  SDL_FRect pos_rect = {
      x,
      y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);

  auto req_str = std::to_string(req);
  uint32_t w = 0;
  for (auto c : req_str) {
    auto* num_node =
        FindEquipReqAsset(state, std::u16string(1, static_cast<char16_t>(c)));
    if (num_node == nullptr) {
      continue;
    }
    auto* num_texture = WzResource::LoadTexture(num_node);
    if (num_texture == nullptr) {
      continue;
    }
    auto num_origin = WzResource::LoadFpoint(num_node->get_child(u"origin"));
    // 中文标签比旧英文标签高，数字按左侧标签画布高度垂直居中。
    const float num_y =
        pos_rect.y +
        (pos_rect.h - static_cast<float>(num_texture->h)) * 0.5f;
    SDL_FRect r = {
        x + 54 + w - num_origin.x,
        num_y,
        static_cast<float>(num_texture->w),
        static_cast<float>(num_texture->h),
    };
    Window::Render(num_texture, nullptr, &r);
    w += num_texture->w + 1 - num_origin.x;
  }
}

void TooltipUiSystem::RenderEquipJob(const std::u16string& id, float x,
                                     float y) {
  // 职业限制标签按职业名查 Tooltip.img/Equip/{Can,Cannot}/<name>：sdlMS.wz 的
  // UI.img 覆盖会优先命中。dx 沿用原 Job 行（enable/disable 的 origin）的位置，
  // 让这一行仍然落在同一段宽度里。
  struct JobLabel {
    JobType type;
    const char16_t* name;
    float dx;
  };
  static const JobLabel kJobLabels[] = {
      {JobType::kBeginner, u"beginner", 1},
      {JobType::kWarrior, u"warrior", 50},
      {JobType::kMagician, u"magician", 95},
      {JobType::kBowman, u"bowman", 142},
      {JobType::kThief, u"thief", 187},
  };

  auto jobs = EquipGameInstance::LoadEquipJob(id);
  for (const auto& job : kJobLabels) {
    std::u16string path = u"Tooltip.img/Equip/";
    path += jobs.contains(job.type) ? u"Can" : u"Cannot";
    path += u"/";
    path += job.name;

    auto* node = WzResource::ui_->find(path);
    if (node == nullptr) {
      continue;
    }
    auto origin = WzResource::LoadFpoint(node->get_child(u"origin"));
    auto texture = WzResource::LoadTexture(node);
    if (texture == nullptr) {
      continue;
    }
    SDL_FRect pos_rect{
        x + job.dx - origin.x,
        y + 10 - origin.y,
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &pos_rect);
  }
}

void TooltipUiSystem::RenderDeco(GameDecoItem& deco, float x, float y) {
  // backgrnd
  auto w = LoadEquipWidth(deco.id);
  // RenderBackgrnd 的 Skill/Frame 九宫格底框占 11px；原基准 160 少算 4px，
  // 带 desc 的点券装备最后一行会顶到底框。补到 164 后：无 desc 184px，
  // 有 desc 时总高 182 + LoadRh(desc)。
  const auto h = 164 + LoadDecoBottomH(deco);
  auto p = FitHoverTooltip(x, y, w, h);
  x = p.x;
  y = p.y;
  RenderBackgrnd(x, y, w, h);

  //   render
  Freetype::LoadColor(255, 255, 255, 255);

  static auto dot0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Tooltip.img/Equip/Dot/0"));

  SDL_FRect pos_rect = {
      x + 10,
      y + 20,
      static_cast<float>(dot0->w),
      static_cast<float>(dot0->h),
  };
  Window::Render(dot0, nullptr, &pos_rect);

  auto equip_name = LoadEquipTooltipName(deco.id);
  Freetype::LoadBold(true);
  Freetype::LoadSize(15);
  Freetype::DrawLine(equip_name, x + 20, y + 10);
  Freetype::LoadBold(false);

  static auto item_base = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/base"));
  SDL_FPoint base{10, 35};
  pos_rect = {x + base.x, y + base.y, static_cast<float>(item_base->w),
              static_cast<float>(item_base->h)};
  Window::Render(item_base, nullptr, &pos_rect);

  static auto item_cover = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/cover"));
  pos_rect = {
      x + base.x + 4,
      y + base.y + 4,
      static_cast<float>(item_cover->w),
      static_cast<float>(item_cover->h),
  };
  Window::Render(item_cover, nullptr, &pos_rect);

  auto equip_info = EquipGameInstance::LoadEquipInfo(deco.id);
  auto* equip_icon =
      equip_info == nullptr ? nullptr : equip_info->get_child(u"icon");
  if (auto* eqp_texture = WzResource::LoadTexture(equip_icon);
      eqp_texture != nullptr) {
    pos_rect.w = eqp_texture->w * 2;
    pos_rect.h = eqp_texture->h * 2;
    auto dx = 74 - pos_rect.w;
    auto dy = 74 - pos_rect.h;
    pos_rect.x += dx / 2;
    pos_rect.y += dy / 2;
    Window::Render(eqp_texture, nullptr, &pos_rect);
  }

  // 现金道具标记：Item.img/Cash，13x13（这里按 2 倍宽高画）。
  auto cash_icon =
      WzResource::LoadTexture(WzResource::ui_->find(u"Item.img/Cash"));
  if (cash_icon != nullptr) {
    pos_rect = {
        x + base.x + 4 + 46,
        y + base.y + 4 + 46,
        static_cast<float>(cash_icon->w) * 2,
        static_cast<float>(cash_icon->h) * 2,
    };
    Window::Render(cash_icon, nullptr, &pos_rect);
  }

  auto req = LoadEquipReqInt(equip_info, u"reqLevel");
  auto val = CharacterGameInstance::self_.level;
  RenderEquipReq(req, val, u"reqLEV", x + base.x + 95, y + base.y + 6);

  req = LoadEquipReqInt(equip_info, u"reqSTR");
  val = CharacterStatGameInstance::GetStrAp();
  RenderEquipReq(req, val, u"reqSTR", x + base.x + 95, y + base.y + 18);

  req = LoadEquipReqInt(equip_info, u"reqDEX");
  val = CharacterStatGameInstance::GetDexAp();
  RenderEquipReq(req, val, u"reqDEX", x + base.x + 95, y + base.y + 30);

  req = LoadEquipReqInt(equip_info, u"reqINT");
  val = CharacterStatGameInstance::GetIntAp();
  RenderEquipReq(req, val, u"reqINT", x + base.x + 95, y + base.y + 42);

  req = LoadEquipReqInt(equip_info, u"reqLUK");
  val = CharacterStatGameInstance::GetLukAp();
  RenderEquipReq(req, val, u"reqLUK", x + base.x + 95, y + base.y + 54);

  req = 0;
  val = 0;
  RenderEquipReq(req, val, u"reqPOP", x + base.x + 95, y + base.y + 66);

  RenderEquipJob(deco.id, x + base.x, y + base.y + 80);

  auto line_y = y + base.y + 112;
  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  Window::DrawLine(x + 5, line_y, x + w - 8, line_y);


  RenderDecoBottom(deco, x + 22, line_y + 5);
}

void TooltipUiSystem::RenderEquip(GameEquipItem& equip, float x, float y) {
  // backgrnd
  static auto backgrnd_node = WzResource::ui_->find(u"UIToolTip.img/Item");
  static auto top = WzResource::LoadTexture(backgrnd_node->find(u"Frame/top"));
  static auto line =
      WzResource::LoadTexture(backgrnd_node->find(u"Frame/line"));
  static auto bottom =
      WzResource::LoadTexture(backgrnd_node->find(u"Frame/bottom"));
  const auto h = 180 + LoadEquipBottomH(equip);
  auto p = FitHoverTooltip(x, y, static_cast<float>(top->w), h);
  x = p.x;
  y = p.y;
  SDL_FRect pos_rect{
      x,
      y,
      static_cast<float>(top->w),
      static_cast<float>(top->h),
  };
  Window::Render(top, nullptr, &pos_rect);

  pos_rect.y = y + h - bottom->h;
  pos_rect.h = bottom->h;
  Window::Render(bottom, nullptr, &pos_rect);

  pos_rect.y = y + top->h;
  pos_rect.h = h - top->h - bottom->h;
  Window::Render(line, nullptr, &pos_rect);

  //   render
  Freetype::LoadColor(255, 255, 255, 255);

  static auto dot0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Tooltip.img/Equip/Dot/0"));

  pos_rect = {x + 10, y + 20, static_cast<float>(dot0->w),
              static_cast<float>(dot0->h)};
  Window::Render(dot0, nullptr, &pos_rect);

  auto equip_name = LoadEquipTooltipName(equip.id);
  int scroll_num = 0;
  for (auto& scroll : equip.scroll) {
    if (scroll.success) {
      scroll_num++;
    }
  }
  Freetype::LoadBold(true);
  Freetype::LoadSize(15);
  if (scroll_num > 0) {
    auto tmp = std::to_string(scroll_num);
    equip_name =
        equip_name + u"(+" + std::u16string{tmp.begin(), tmp.end()} + u")";
  }
  // 095：强化过的装备名字变色（CItemInfo::DrawGradeFrame 同款配色）——
  // 卷轴成功=蓝(#5CA1FF)，诅咒卷成功=紫(#C261FF)，未强化=白。
  switch (EquipGameInstance::LoadEquipGrade(equip)) {
    case 2: {
      Freetype::LoadColor(0xC2, 0x61, 0xFF, 255);
      break;
    }
    case 1: {
      Freetype::LoadColor(0x5C, 0xA1, 0xFF, 255);
      break;
    }
    default: {
      break;
    }
  }
  Freetype::DrawLine(equip_name, x + 20, y + 10);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::LoadBold(false);

  static auto item_base = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/base"));
  SDL_FPoint base{10, 35};
  pos_rect = {x + base.x, y + base.y, static_cast<float>(item_base->w),
              static_cast<float>(item_base->h)};
  Window::Render(item_base, nullptr, &pos_rect);

  static auto item_cover = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/cover"));
  pos_rect = {x + base.x + 4, y + base.y + 4, static_cast<float>(item_cover->w),
              static_cast<float>(item_cover->h)};
  Window::Render(item_cover, nullptr, &pos_rect);

  auto equip_info = EquipGameInstance::LoadEquipInfo(equip.id);
  auto* equip_icon =
      equip_info == nullptr ? nullptr : equip_info->get_child(u"icon");
  if (auto* eqp_texture = WzResource::LoadTexture(equip_icon);
      eqp_texture != nullptr) {
    pos_rect.w = eqp_texture->w * 2;
    pos_rect.h = eqp_texture->h * 2;
    auto dx = 74 - pos_rect.w;
    auto dy = 74 - pos_rect.h;
    pos_rect.x += dx / 2;
    pos_rect.y += dy / 2;
    Window::Render(eqp_texture, nullptr, &pos_rect);
  }

  auto req = LoadEquipReqInt(equip_info, u"reqLevel");
  auto val = CharacterGameInstance::self_.level;
  RenderEquipReq(req, val, u"reqLEV", x + base.x + 95, y + base.y + 6);

  req = LoadEquipReqInt(equip_info, u"reqSTR");
  val = CharacterStatGameInstance::GetStrAp();
  RenderEquipReq(req, val, u"reqSTR", x + base.x + 95, y + base.y + 18);

  req = LoadEquipReqInt(equip_info, u"reqDEX");
  val = CharacterStatGameInstance::GetDexAp();
  RenderEquipReq(req, val, u"reqDEX", x + base.x + 95, y + base.y + 30);

  req = LoadEquipReqInt(equip_info, u"reqINT");
  val = CharacterStatGameInstance::GetIntAp();
  RenderEquipReq(req, val, u"reqINT", x + base.x + 95, y + base.y + 42);

  req = LoadEquipReqInt(equip_info, u"reqLUK");
  val = CharacterStatGameInstance::GetLukAp();
  RenderEquipReq(req, val, u"reqLUK", x + base.x + 95, y + base.y + 54);

  req = 0;
  val = 0;
  RenderEquipReq(req, val, u"reqPOP", x + base.x + 95, y + base.y + 66);

  RenderEquipJob(equip.id, x + base.x, y + base.y + 80);

  auto line_y = y + base.y + 112;
  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  Window::DrawLine(x + 5, line_y, x + 230, line_y);


  RenderEquipBottom(equip, x + 22, line_y + 5);
}

void TooltipUiSystem::RenderBackgrnd(float x, float y, float w, float h) {
  // backgrnd
  static auto backgrnd_node =
      WzResource::ui_->find(u"UIToolTip.img/Skill/Frame");

  auto texture_c = WzResource::LoadTexture(backgrnd_node->get_child(u"c"));
  auto texture_e = WzResource::LoadTexture(
      static_cast<wz::Property<wz::WzCanvas>*>(backgrnd_node->get_child(u"e")));
  auto texture_ne =
      WzResource::LoadTexture(static_cast<wz::Property<wz::WzCanvas>*>(
          backgrnd_node->get_child(u"ne")));
  auto texture_n = WzResource::LoadTexture(
      static_cast<wz::Property<wz::WzCanvas>*>(backgrnd_node->get_child(u"n")));
  auto texture_nw =
      WzResource::LoadTexture(static_cast<wz::Property<wz::WzCanvas>*>(
          backgrnd_node->get_child(u"nw")));
  auto texture_w = WzResource::LoadTexture(
      static_cast<wz::Property<wz::WzCanvas>*>(backgrnd_node->get_child(u"w")));
  auto texture_sw =
      WzResource::LoadTexture(static_cast<wz::Property<wz::WzCanvas>*>(
          backgrnd_node->get_child(u"sw")));
  auto texture_s = WzResource::LoadTexture(
      static_cast<wz::Property<wz::WzCanvas>*>(backgrnd_node->get_child(u"s")));
  auto texture_se =
      WzResource::LoadTexture(static_cast<wz::Property<wz::WzCanvas>*>(
          backgrnd_node->get_child(u"se")));

  SDL_FRect rect;
  rect.x = x;
  rect.y = y;

  // 左上
  SDL_FPoint p_nw{x, y};
  rect.x = (p_nw.x);
  rect.y = (p_nw.y);
  rect.w = texture_nw->w;
  rect.h = texture_nw->h;
  Window::Render(texture_nw, nullptr, &rect);

  // 左下
  SDL_FPoint p_sw{
      x,
      y + h - texture_sw->h,
  };
  rect.x = (p_sw.x);
  rect.y = (p_sw.y);
  rect.w = texture_sw->w;
  rect.h = texture_sw->h;
  Window::Render(texture_sw, nullptr, &rect);

  // 右上
  SDL_FPoint p_ne{
      x + w - texture_ne->w,
      y,
  };
  rect.x = (p_ne.x);
  rect.y = (p_ne.y);
  rect.w = texture_ne->w;
  rect.h = texture_ne->h;
  Window::Render(texture_ne, nullptr, &rect);

  // 右下
  SDL_FPoint p_se{
      x + w - texture_ne->w,
      y + h - texture_sw->h,
  };
  rect.x = (p_se.x);
  rect.y = (p_se.y);
  rect.w = texture_se->w;
  rect.h = texture_se->h;
  Window::Render(texture_se, nullptr, &rect);

  rect.x = (x + texture_nw->w);
  rect.y = (y + texture_nw->h);
  rect.w = p_ne.x - (p_nw.x + texture_nw->w);
  rect.h = p_sw.y - (p_nw.y + texture_nw->h);
  Window::RenderTiled(texture_c, nullptr, 1, &rect);

  // 竖着的两边
  rect.x = (p_nw.x);
  rect.y = (p_nw.y + texture_nw->h);
  rect.w = texture_w->w;
  rect.h = p_sw.y - (p_nw.y + texture_nw->h);
  Window::RenderTiled(texture_w, nullptr, 1, &rect);

  rect.x = (p_se.x);
  rect.y = (p_ne.y + texture_ne->h);
  rect.w = texture_e->w;
  rect.h = p_se.y - (p_ne.y + texture_ne->h);
  Window::RenderTiled(texture_e, nullptr, 1, &rect);

  // 横着的两边
  rect.x = (p_nw.x + texture_nw->w);
  rect.y = (p_ne.y);
  rect.w = p_ne.x - (p_nw.x + texture_nw->w);
  rect.h = texture_n->h;
  Window::RenderTiled(texture_n, nullptr, 1, &rect);

  rect.x = (p_nw.x + texture_nw->w);
  rect.y = (p_sw.y);
  rect.w = p_ne.x - (p_nw.x + texture_nw->w);
  rect.h = texture_s->h;
  Window::RenderTiled(texture_s, nullptr, 1, &rect);
}

float TooltipUiSystem::LoadSkillBottomH(const std::u16string& id,
                                        uint8_t level) {
  auto ski_name = SkillGameInstance::LoadSkiName(id);
  auto ski_level = std::clamp<uint8_t>(
      level, 0, static_cast<uint8_t>(ski_name.level.size()));
  float h = 0;
  const auto w = 390;
  Freetype::LoadSize(12);
  if (ski_level == 0 || ski_level == ski_name.level.size()) {
    ski_level =
        std::clamp(ski_level, (uint8_t)0, (uint8_t)(ski_name.level.size() - 1));
    auto ski_l0 = ski_name.level[ski_level];
    h += Freetype::LoadLh() * 1.1;
    h += Freetype::LoadRh(ski_l0, w - 28, 1.3, std::nullopt);
  } else {
    auto ski_l0 = ski_name.level[ski_level - 1];
    auto ski_l1 = ski_name.level[ski_level];
    h += Freetype::LoadLh() * 2 * 1.1;
    h += Freetype::LoadRh(ski_l0, w - 28, 1.3, std::nullopt);
    h += Freetype::LoadRh(ski_l1, w - 28, 1.3, std::nullopt);
    h += 5;
  }
  return h;
}

void TooltipUiSystem::RenderSkillBottom(const std::u16string& id, uint8_t level,
                                        float x, float y) {
  const auto w = 390;
  auto ski_name = SkillGameInstance::LoadSkiName(id);
  auto ski_level = std::clamp<uint8_t>(
      level, 0, static_cast<uint8_t>(ski_name.level.size()));
  auto ski_level2 = std::to_string(ski_level);
  std::u16string ski_level3{ski_level2.begin(), ski_level2.end()};

  auto next_level = ski_level + 1;
  auto next_level2 = std::to_string(next_level);
  std::u16string next_level3{next_level2.begin(), next_level2.end()};

  if (ski_level == 0) {
    Freetype::LoadSize(12);
    Freetype::LoadColor(255, 255, 255, 255);
    auto str = WzResource::LoadMSString(u"nextLevel");

    str = u"[" + str + u" " + next_level3 + u"]";
    Freetype::DrawLine(str, x, y);

    str = ski_name.level[ski_level];
    y += Freetype::LoadLh() * 1.3;
    Freetype::DrawRstr(str, x + 2, y, w - 22, 1.3, std::nullopt);
  } else if (ski_level == ski_name.level.size()) {
    Freetype::LoadSize(12);
    Freetype::LoadColor(255, 255, 255, 255);
    auto str = WzResource::LoadMSString(u"currentLevel");

    str = u"[" + str + u" " + ski_level3 + u"]";
    Freetype::DrawLine(str, x, y);

    str = ski_name.level[ski_level - 1];
    y += Freetype::LoadLh() * 1.3;
    Freetype::DrawRstr(str, x + 2, y, w - 22, 1.3, std::nullopt);
  } else {
    Freetype::LoadSize(12);
    Freetype::LoadColor(255, 255, 255, 255);
    auto str = WzResource::LoadMSString(u"currentLevel");

    str = u"[" + str + u" " + ski_level3 + u"]";
    Freetype::DrawLine(str, x, y);

    str = ski_name.level[ski_level - 1];
    y += Freetype::LoadLh() * 1.3;
    auto lh =
        Freetype::DrawRstr(str, x + 2, y, w - 28, 1.3, std::nullopt).height;

    y += lh;

    str = WzResource::LoadMSString(u"nextLevel");

    Freetype::LoadColor(255, 255, 255, 255);
    str = u"[" + str + u" " + next_level3 + u"]";
    Freetype::DrawLine(str, x, y);
    str = ski_name.level[ski_level];
    y += Freetype::LoadLh() * 1.3;
    Freetype::DrawRstr(str, x + 2, y, w - 28, 1.3, std::nullopt);
  }
}

void TooltipUiSystem::RenderSkill(const std::u16string& id, uint8_t level,
                                  float x, float y) {
  auto ski_name = SkillGameInstance::LoadSkiName(id);
  auto [w, h] = LoadSkillWh(id, level);
  auto p = FitHoverTooltip(x, y, w, h);
  x = p.x;
  y = p.y;
  auto desc = ski_name.desc;
  RenderBackgrnd(x, y, w, h);
  static auto dot0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Tooltip.img/Equip/Dot/0"));

  SDL_FRect pos_rect = {x + 10, y + 20, static_cast<float>(dot0->w),
                        static_cast<float>(dot0->h)};
  Window::Render(dot0, nullptr, &pos_rect);

  static auto item_base = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/base"));
  SDL_FPoint base{10, 35};
  pos_rect = {x + base.x, y + base.y, static_cast<float>(item_base->w),
              static_cast<float>(item_base->h)};
  Window::Render(item_base, nullptr, &pos_rect);

  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::LoadBold(true);
  Freetype::LoadSize(15);
  Freetype::DrawLine(ski_name.name, x + 20, y + 10);
  Freetype::LoadBold(false);

  auto ski_node = SkillGameInstance::LoadSkiNode(id);
  auto ski_texture = WzResource::LoadTexture(ski_node->get_child(u"icon"));
  pos_rect.w = ski_texture->w * 2;
  pos_rect.h = ski_texture->h * 2;
  auto dx = 74 - pos_rect.w;
  auto dy = 74 - pos_rect.h;
  pos_rect.x += 4 + dx / 2;
  pos_rect.y += 4 + dy / 2;

  Window::Render(ski_texture, nullptr, &pos_rect);

  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  auto sx = pos_rect.x;
  auto sy = pos_rect.y - 8;
  auto rstr_h =
      Freetype::DrawRstr(desc, sx, sy, w - 28, 1.2, SDL_FRect{sx, sy, 74, 74})
          .height;

  auto line_y = std::max(sy + rstr_h + 10, y + base.y + 90);
  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  Window::DrawLine(x + 5, line_y, x + w - 5, line_y);

  RenderSkillBottom(id, level, x + 14, line_y + 5);
}

void TooltipUiSystem::RenderItem(GameItem& item, float x, float y, bool sale) {
  const auto pet = BuildPetTooltipInfo(item, sale);
  auto item_name = pet.is_pet ? pet.title
                              : ItemGameInstance::LoadItemText(item.id, u"name");
  auto [w, h] = LoadItemWh(item, sale);
  auto p = FitHoverTooltip(x, y, w, h);
  x = p.x;
  y = p.y;
  RenderBackgrnd(x, y, w, h);
  // LoadItemWh 内部会切到 13 号非粗体去量说明文字，标题这里显式设定字号/字重。
  Freetype::LoadBold(true);
  Freetype::LoadSize(15);
  Freetype::LoadColor(255, 255, 255, 255);
  if (pet.is_pet) {
    // 宠物标题居中（maplegd 的宠物行都在标题下方），没有道具标题前的小圆点。
    const auto title_w = Freetype::LoadW(item_name);
    Freetype::DrawLine(item_name, x + (w - title_w) / 2, y + 10);
  } else {
    Freetype::DrawLine(item_name, x + 20, y + 10);
    static auto dot0 = WzResource::LoadTexture(
        WzResource::ui_->find(u"Tooltip.img/Equip/Dot/0"));
    SDL_FRect dot_rect = {x + 10, y + 20, static_cast<float>(dot0->w),
                          static_cast<float>(dot0->h)};
    Window::Render(dot0, nullptr, &dot_rect);
  }

  if (pet.is_pet) {
    // 无法交易 / 生命之水 两行居中，从 y+31 开始，行距 16（maplegd
    // PET_ROWS_TOP / PET_ROW_PITCH）。
    Freetype::LoadBold(false);
    Freetype::LoadSize(12);
    for (size_t i = 0; i < pet.rows.size(); ++i) {
      const auto row_w = Freetype::LoadW(pet.rows[i].text);
      if (pet.rows[i].orange) {
        Freetype::LoadColor(255, 138, 24, 255);
      } else {
        Freetype::LoadColor(255, 255, 255, 255);
      }
      Freetype::DrawLine(pet.rows[i].text, x + (w - row_w) / 2,
                         y + 31.0f + 16.0f * static_cast<float>(i));
    }
    Freetype::LoadColor(255, 255, 255, 255);
  }

  static auto item_base = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/base"));
  SDL_FPoint base{10, 35};
  const float base_y = y + base.y + pet.shift;
  SDL_FRect pos_rect = {x + base.x, base_y,
                        static_cast<float>(item_base->w),
                        static_cast<float>(item_base->h)};
  Window::Render(item_base, nullptr, &pos_rect);

  static auto item_cover = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIToolTip.img/Item/ItemIcon/cover"));
  pos_rect = {x + base.x + 4, base_y + 4, static_cast<float>(item_cover->w),
              static_cast<float>(item_cover->h)};
  Window::Render(item_cover, nullptr, &pos_rect);

  auto item_info = ItemGameInstance::LoadItemInfo(item.id, 0);
  auto item_texture = WzResource::LoadTexture(item_info->get_child(u"icon"));
  pos_rect.w = item_texture->w * 2;
  pos_rect.h = item_texture->h * 2;
  auto dx = 74 - pos_rect.w;
  auto dy = 74 - pos_rect.h;
  pos_rect.x += dx / 2;
  pos_rect.y += dy / 2;

  Window::Render(item_texture, nullptr, &pos_rect);
  Freetype::LoadBold(false);

  auto item_desc = pet.is_pet
                       ? pet.description
                       : CombineItemText(
                             ItemGameInstance::LoadItemText(item.id, u"desc"),
                             item);
  Freetype::LoadSize(13);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawRstr(item_desc, x + base.x + 84, base_y - 2, w - 112, 1.1,
                     std::nullopt);
}

void TooltipUiSystem::RenderWorldMapInfo(uint32_t id, float x, float y) {
  auto MapName = MinimapUiSystem::LoadMapName(id).map_name;
  auto street_name = MinimapUiSystem::LoadMapName(id).street_name;
  auto map_desc = MinimapUiSystem::LoadMapName(id).map_desc;
  Freetype::LoadSize(14);
  const auto bh = 60;
  const auto w = 300;
  auto box_h = static_cast<float>(bh);
  if (map_desc != u"") {
    box_h = Freetype::LoadRh(map_desc, 280, 1.1, std::nullopt) + bh + 20;
  }
  auto p = FitHoverTooltip(x, y, w, box_h);
  x = p.x;
  y = p.y;
  RenderBackgrnd(x, y, w, box_h);
  Freetype::LoadColor(240, 224, 104, 255);
  auto s1 = street_name;
  auto sw = Freetype::LoadW(s1);
  Freetype::DrawLine(s1, x + (w - sw) / 2, y + 8);

  auto s2 = MapName;
  sw = Freetype::LoadW(s2);
  Freetype::LoadColor(255, 255, 255, 255);
  auto sh = y + Freetype::LoadLh() + 12;
  Freetype::DrawLine(s2, x + (w - sw) / 2, sh);

  if (map_desc != u"") {
    SDL_SetRenderDrawColor(Window::renderer_, 240, 224, 104, 255);
    sh += 25;
    Window::DrawLine(x, sh, x + w, sh);
    // 画完立刻把绘制色恢复成黑色：SDL 的绘制色是全局状态，不恢复的话
    // 同一帧后面那些没设颜色的绘制（例如左下角那块矩形）会继承成黄色。
    SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 255);

    auto s3 = map_desc;
    Freetype::DrawCstr(s3, x + 10, sh + 5, w - 20, 1.1);
  }
}

void TooltipUiSystem::RenderStr(const std::u16string& str, float x, float y) {
  auto [w, h] = LoadStrWh(str);
  auto p = FitHoverTooltip(x, y, w, h);
  x = p.x;
  y = p.y;
  RenderBackgrnd(x, y, w, h);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(str, x + 5, y + 5);
}

SDL_FPoint TooltipUiSystem::LoadSkillWh(const std::u16string& id,
                                        uint8_t level) {
  const auto w = 390;
  Freetype::LoadSize(12);
  auto desc = SkillGameInstance::LoadSkiName(id).desc;
  auto rh = Freetype::LoadRh(desc, w - 28, 1.2, SDL_FRect{0, 0, 74, 74});
  auto h = std::max(140.0f, rh + 60);
  h += LoadSkillBottomH(id, level);
  return {w, h};
}

SDL_FPoint TooltipUiSystem::LoadItemWh(const GameItem& item, bool sale) {
  const auto pet = BuildPetTooltipInfo(item, sale);
  auto item_name = pet.is_pet ? pet.title
                              : ItemGameInstance::LoadItemText(item.id, u"name");
  Freetype::LoadBold(true);
  Freetype::LoadSize(15);
  auto w = Freetype::LoadW(item_name) + 150;
  w = std::max(w, 360.0f);

  // 说明文字按 RenderItem 里的排版参数（13 号字 / 行高 1.1 / 宽 w-112）先排一遍，
  // 说明很长时要把提示框背景撑高，否则文字会超出背景底边。
  auto item_desc = pet.is_pet
                       ? pet.description
                       : CombineItemText(
                             ItemGameInstance::LoadItemText(item.id, u"desc"),
                             item);
  Freetype::LoadBold(false);
  Freetype::LoadSize(13);
  float desc_h = 0.0f;
  if (!item_desc.empty()) {
    desc_h = Freetype::LoadRh(item_desc, w - 112, 1.1, std::nullopt);
  }
  // 图标区从 y+35 开始（74 高），说明文字从 y+33 往下排；宠物标题行会把
  // 图标和说明一起下移 pet.shift；底部再留 14px 边距。
  const float h = std::max(
      {128.0f + pet.shift, 35.0f + pet.shift + desc_h + 14.0f});
  return {w, h};
}

SDL_FPoint TooltipUiSystem::LoadStrWh(const std::u16string& str) {
  Freetype::LoadSize(12);
  return {Freetype::LoadW(str) + 12, 32};
}

// 悬浮提示按 "鼠标 + 15" 摆放；超出屏幕时不翻到另一侧，
// 只把超出部分贴到屏幕边缘。
static SDL_FPoint FitHoverTooltip(float x, float y, float w, float h) {
  auto& camera = CameraGameInstance::camera_;
  if (w < camera.w) {
    x = std::clamp(x, 0.0f, camera.w - w);
  } else {
    // 比屏幕还宽时让左边缘贴住屏幕左侧，右侧自然超出
    x = 0.0f;
  }
  if (h < camera.h) {
    y = std::clamp(y, 0.0f, camera.h - h);
  } else {
    y = 0.0f;
  }
  return {x, y};
}

namespace {

// maplegd ItemToolTip.add_frame2：UIToolTip.img/Item/Frame2 的九宫格。
// 四角 13x13；框比两个角还小时（NPC 一行只有 24 高），角按外沿裁一半共用，
// 免得两个半透明角叠在一起。
void RenderMinimapFrame(float x, float y, float w, float h) {
  static auto* node = WzResource::ui_->find(u"UIToolTip.img/Item/Frame2");
  if (node == nullptr) {
    return;
  }
  static const char16_t* kNames[9] = {u"nw", u"n", u"ne", u"w", u"c",
                                      u"e",  u"sw", u"s", u"se"};
  static std::array<SDL_Texture*, 9> textures{};
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    for (int i = 0; i < 9; ++i) {
      textures[static_cast<size_t>(i)] =
          WzResource::LoadTexture(node->get_child(kNames[i]));
    }
  }
  if (textures[0] == nullptr) {
    return;
  }
  const float corner = static_cast<float>(textures[0]->w);
  const float top = std::min(corner, std::ceil(h / 2.0f));
  const float bottom = std::min(corner, h - top);
  const float left = std::min(corner, std::ceil(w / 2.0f));
  const float right = std::min(corner, w - left);
  const float xs[3] = {0.0f, left, w - right};
  const float ys[3] = {0.0f, top, h - bottom};
  const float ws[3] = {left, w - left - right, right};
  const float hs[3] = {top, h - top - bottom, bottom};
  for (int i = 0; i < 9; ++i) {
    auto* texture = textures[static_cast<size_t>(i)];
    if (texture == nullptr) {
      continue;
    }
    const int col = i % 3;
    const int row = i / 3;
    const float dw = ws[col];
    const float dh = hs[row];
    if (dw <= 0.0f || dh <= 0.0f) {
      continue;
    }
    SDL_FRect dst{x + xs[col], y + ys[row], dw, dh};
    SDL_FRect src{0.0f, 0.0f, static_cast<float>(texture->w),
                  static_cast<float>(texture->h)};
    bool cut = false;
    if (col != 1 && dw < src.w) {
      src.w = dw;
      if (col == 2) {
        src.x = static_cast<float>(texture->w) - dw;
      }
      cut = true;
    }
    if (row != 1 && dh < src.h) {
      src.h = dh;
      if (row == 2) {
        src.y = static_cast<float>(texture->h) - dh;
      }
      cut = true;
    }
    Window::Render(texture, cut ? &src : nullptr, &dst);
  }
}

}  // namespace

void TooltipUiSystem::RenderMinimapName(float x, float y,
                                        const std::u16string& name) {
  Freetype::LoadSize(12);
  Freetype::LoadBold(false);
  const float text_w = Freetype::LoadW(name);
  // NPC 名字和传送门共用同一种框：按文字长度定宽，左右各留 10。
  const float box_w = text_w + 20.0f;
  const float box_h = 29.0f;
  const SDL_FPoint p = FitHoverTooltip(x + 20.0f, y + 20.0f, box_w, box_h);
  RenderMinimapFrame(p.x, p.y, box_w, box_h);
  Freetype::LoadColor(255, 255, 255, 255);
  // title 居中在 y=10 的格子里（字面顶部）。
  Freetype::DrawLine(name, p.x + std::floor((box_w - text_w) / 2.0f),
                     p.y + 10.0f - 3.0f);
}

namespace {

// 键位窗口悬停提示：ui / action 的名字对齐 sdlMS.wz 里的中文键帽图标，
// face 是表情名。不把内部英文 id（whisper、toAll ...）直接显示给玩家。
std::u16string LocalizedInputName(const GameInput& input) {
  static const std::flat_map<std::string, const char16_t*> kNames = {
      {"ui:menu", u"菜单"},
      {"ui:shortCut", u"界面"},
      {"ui:cashShop", u"商城"},
      {"ui:chat+", u"对话板"},
      {"ui:whisper", u"悄悄话"},
      {"ui:toAll", u"对所有人"},
      {"ui:toParty", u"对组员"},
      {"ui:toBuddy", u"对好友"},
      {"ui:keyBind", u"键盘设定"},
      {"ui:equip", u"装备窗"},
      {"ui:package", u"道具"},
      {"ui:party", u"组队"},
      {"ui:buddy", u"好友"},
      {"ui:mapleChat", u"聊天"},
      {"ui:quickSlot", u"快捷键"},
      {"ui:quest", u"任务"},
      {"ui:worldMap", u"大地图"},
      {"ui:characterStat", u"能力值"},
      {"ui:skill", u"技能"},
      {"ui:craft", u"锻造"},
      {"ui:mailBox", u"邮件"},
      {"ui:miniMap", u"小地图"},
      {"ui:changeChannel", u"频道"},
      {"ui:screenShot", u"截图"},
      {"ui:picMode", u"截图模式"},
      {"ui:mute", u"静音"},
      {"ui:keyset1", u"快捷键1"},
      {"ui:keyset2", u"快捷键2"},
      {"ui:keyset3", u"快捷键3"},
      {"ui:ok", u"确认"},
      {"action:pick", u"拾取"},
      {"action:sit", u"坐下"},
      {"action:attack", u"攻击"},
      {"action:jump", u"跳跃"},
      {"action:up", u"向上移动"},
      {"action:down", u"向下移动"},
      {"action:left", u"向左移动"},
      {"action:right", u"向右移动"},
      {"action:harvest", u"NPC对话"},
      {"face:hit", u"受伤"},
      {"face:smile", u"微笑"},
      {"face:troubled", u"烦恼"},
      {"face:cry", u"哭泣"},
      {"face:angry", u"生气"},
      {"face:bewildered", u"困惑"},
      {"face:stunned", u"眩晕"},
  };
  const auto it = kNames.find(input.type + ":" + input.val);
  if (it != kNames.end()) {
    return it->second;
  }
  return {input.val.begin(), input.val.end()};
}

}  // namespace

// 按绑定内容渲染悬浮提示: 技能显示技能, 物品显示物品, ui/face/action 显示名称
void TooltipUiSystem::RenderInput(const GameInput& input, float x, float y) {
  if (input.type == "skill") {
    std::u16string id{input.val.begin(), input.val.end()};
    auto level = JobSkillGameInstance::LoadSkiLevel(id);
    auto [w, h] = LoadSkillWh(id, level);
    auto p = FitHoverTooltip(x, y, w, h);
    RenderSkill(id, level, p.x, p.y);
  } else if (input.type == "item") {
    GameItem item{.type = ItemEnum::kConsume,
                  .id = {input.val.begin(), input.val.end()}};
    auto [w, h] = LoadItemWh(item);
    auto p = FitHoverTooltip(x, y, w, h);
    RenderItem(item, p.x, p.y);
  } else if (input.type == "ui" || input.type == "face" ||
             input.type == "action") {
    std::u16string text = LocalizedInputName(input);
    if (!text.empty()) {
      auto [w, h] = LoadStrWh(text);
      auto p = FitHoverTooltip(x, y, w, h);
      RenderStr(text, p.x, p.y);
    }
  }
}

}  // namespace sdlms
