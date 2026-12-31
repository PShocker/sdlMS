#include "src/client/game_instance/package_game_instance.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/common/wz/wz_resource.h"

#include <algorithm>
#include <bits/indirect.h>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>

namespace sdlms {

void PackageGameInstance::Load(const CharacterSaveData& cs) {
  for (auto& d : data_) {
    d.clear();  // 先清空
  }
  // 数据槽位统一按最大 150 准备；实际可用格数由 slot_counts_ 控制。
  for (auto& d : data_) {
    d.resize(150);
  }
  // 扩充券的结果是**按角色**存的（CharacterSaveData::slot_counts），换角色各用
  // 各的格数；新角色 / 旧存档没有这一项就是默认值。
  slot_counts_ = cs.slot_counts;

  // GameConsumeItem i;
  // i.num = 1000;
  // i.id = u"02070000";
  // data_[(int)ItemEnum::kConsume][0] = std::polymorphic<GameItem>(i);

  // i.num = 1000;
  // i.id = u"02060000";
  // data_[(int)ItemEnum::kConsume][1] = std::polymorphic<GameItem>(i);

  // i.num = 1000;
  // i.id = u"02061000";
  // data_[(int)ItemEnum::kConsume][2] = std::polymorphic<GameItem>(i);

  // i.num = 1000;
  // i.id = u"04031023";
  // data_[(int)ItemEnum::kEtc][0] = std::polymorphic<GameItem>(i);

  for (auto& pkg : cs.package) {
    auto type = (int)pkg.val->type;
    auto item = pkg.val;
    // 背包 ID 统一成 8 位，后续商店、堆叠、快捷栏都按统一格式比较。
    if (!item->id.empty()) {
      int value = 0;
      try {
        value = std::stoi(std::string(item->id.begin(), item->id.end()));
      } catch (...) {
        continue;  // 非数字 id，跳过避免崩溃
      }
      auto text = std::format("{:08d}", value);
      item->id = {text.begin(), text.end()};
    }
    if (type < 0 || type >= 6 ||
        pkg.index >= (int)data_[type].size()) {
      continue;  // 越界数据跳过，避免数组越界写
    }
    data_[type][pkg.index] = std::move(item);
  }
  // 旧存档可能把普通页用到了 30 格以后：把该页扩到能覆盖最高占用槽位，
  // 避免 30 格默认值把旧物品裁掉。
  for (int tab = 0; tab < 6; ++tab) {
    for (int i = 0; i < static_cast<int>(data_[tab].size()); ++i) {
      if (data_[tab][i]->id.empty()) {
        continue;
      }
      const int need = std::min(150, ((i / 5) + 1) * 5);
      slot_counts_[tab] = static_cast<uint16_t>(
          std::max<int>(slot_counts_[tab], need));
    }
  }
  meso_ = std::min<uint64_t>(cs.meso, kMesoMax);
}

uint16_t PackageGameInstance::GetSlotCount(int tab) {
  if (tab < 0 || tab >= static_cast<int>(slot_counts_.size())) {
    return 0;
  }
  return slot_counts_[tab];
}

const std::array<uint16_t, 6>& PackageGameInstance::GetSlotCounts() {
  return slot_counts_;
}

bool PackageGameInstance::ExpandSlotCount(int tab, int amount) {
  if (tab < 0 || tab >= static_cast<int>(slot_counts_.size()) || amount <= 0) {
    return false;
  }
  const int capped = std::min(150, static_cast<int>(slot_counts_[tab]) + amount);
  if (capped <= slot_counts_[tab]) {
    return false;
  }
  slot_counts_[tab] = static_cast<uint16_t>(capped);
  return true;
}

std::vector<int> PackageGameInstance::LoadEmptyIndex(uint32_t tab) {
  std::vector<int> r;
  if (tab >= data_.size()) {
    return r;
  }
  auto& d = PackageGameInstance::data_[tab];
  const int count = GetSlotCount(static_cast<int>(tab));
  for (int32_t i = 0; i < count && i < static_cast<int32_t>(d.size()); i++) {
    if (d[i]->id.empty()) {
      r.push_back(i);
    }
  }
  return r;
}

std::vector<int> PackageGameInstance::LoadEmptyIndex(
    std::polymorphic<GameItem>& item) {
  // 特殊：meso
  if (item->id == u"00000000") {
    return {0};
  }

  // 特殊：0207 前缀
  if (item->id.starts_with(u"0207")) {
    auto b = LoadEmptyIndex(static_cast<int>(item->type));
    return b.empty() ? std::vector<int>{} : std::vector<int>{b[0]};
  }

  // 非消耗品/其他/现金类型：现金道具也按 slotMax 合并（maplegd add 的规则）。
  if (item->type != ItemEnum::kConsume && item->type != ItemEnum::kEtc &&
      item->type != ItemEnum::kCash) {
    return LoadEmptyIndex(static_cast<int>(item->type));
  }

  auto* r = &PackageGameInstance::data_[static_cast<int>(item->type)];
  const auto slot_max = ItemGameInstance::LoadSlotMax(item->id);
  // 数量 0 表示商店/掉落模板尚未填数量；容量检查至少按 1 个计算。
  int num = std::max(1, ItemGameInstance::LoadItemNum(item));

  std::vector<int> blank;
  // 底层 data_[tab] 固定 150 格，但这一页真正可用的格数是 GetSlotCount(tab)
  //（普通页 30 格，扩充券每张 +5）。必须按可用格数扫：否则第 31 格以后的
  // 隐藏格会被当成"有空位"，于是满 30 格时 AddItem 照样成功、调用方的
  // OpenNoSpace「格子空间不足」永远弹不出来，物品还落到背包窗口（按
  // GetSlotCount 渲染）看不见的格子里，只有点「整理」才会被压回前排。
  const size_t n = std::min<size_t>(
      r->size(),
      static_cast<size_t>(GetSlotCount(static_cast<int>(item->type))));

  // 第一遍：收集同 id 且未满的槽位
  for (size_t i = 0; i < n && num > 0; ++i) {
    auto& itm = r->at(i);
    if (itm->id == item->id) {
      const auto itm_num = ItemGameInstance::LoadItemNum(itm);
      if (itm_num >= slot_max)
        continue;  // 已满，跳过
      num -= (slot_max - itm_num);
      blank.push_back(static_cast<int>(i));
    }
  }
  // 第二遍：若还没装满，继续找空槽位
  for (size_t i = 0; i < n && num > 0; ++i) {
    const auto& itm = r->at(i);
    if (itm->id.empty()) {
      num -= slot_max;
      blank.push_back(static_cast<int>(i));
    }
  }

  return num <= 0 ? blank : std::vector<int>{};
}

std::polymorphic<GameItem>* PackageGameInstance::LoadItem(
    const std::u16string& id) {
  auto type = ItemGameInstance::LoadItemType(id);
  std::vector<std::polymorphic<GameItem>>* r;
  if (type == u"Cash" || type == u"Pet") {
    r = &PackageGameInstance::data_[(int)ItemEnum::kCash];
  } else if (type == u"Consume") {
    r = &PackageGameInstance::data_[(int)ItemEnum::kConsume];
  } else if (type == u"Ins") {
    r = &PackageGameInstance::data_[(int)ItemEnum::kInstall];
  } else if (type == u"Equip") {
    r = &PackageGameInstance::data_[(int)ItemEnum::kEquip];
  } else if (type == u"Deco") {
    r = &PackageGameInstance::data_[(int)ItemEnum::kDeco];
  } else {
    r = &PackageGameInstance::data_[(int)ItemEnum::kEtc];
  }
  for (auto& itm : *r) {
    if (itm->id == id) {
      return &itm;
    }
  }
  return nullptr;
}

std::polymorphic<GameItem>* PackageGameInstance::LoadActiveBall() {
  auto& sf = CharacterGameInstance::self_;
  std::u16string pre;
  auto WeaponType = EquipGameInstance::LoadWeaponType(sf);
  switch (WeaponType) {
    case EquipGameInstance::WeaponType::kBow: {
      pre = u"02060";
      break;
    }
    case EquipGameInstance::WeaponType::kCrossbow: {
      pre = u"02061";
      break;
    }
    case EquipGameInstance::WeaponType::kClaw: {
      pre = u"0207";
      break;
    }
    default: {
      return nullptr;
      break;
    }
  }
  auto& r = PackageGameInstance::data_[(int)ItemEnum::kConsume];
  for (auto& itm : r) {
    if (itm->id.starts_with(pre)) {
      auto num = ItemGameInstance::LoadItemNum(itm);
      if (num > 0) {
        return &itm;
      }
    }
  }
  return nullptr;
}

std::u16string PackageGameInstance::LoadActiveCashBall() {
  auto& sf = CharacterGameInstance::self_;
  std::u16string pre;
  auto WeaponType = EquipGameInstance::LoadWeaponType(sf);
  switch (WeaponType) {
    case EquipGameInstance::WeaponType::kBow:
    case EquipGameInstance::WeaponType::kCrossbow: {
      // 弓/弩没有现金子弹，一律用 Consume 里的箭。
      // 之前这里 pre 为空、下面的 starts_with("") 恒真，会返回现金栏里的
      // 第一件道具（比如宠物 05000008），导致攻击飞出去的弹道
      // Cash/0500.img/.../bullet 在 WZ 里不存在 → 箭和攻击特效都不见了。
      return u"";
    }
    case EquipGameInstance::WeaponType::kClaw: {
      pre = u"0502";
      break;
    }
    default: {
      return u"";
      break;
    }
  }
  auto& r = PackageGameInstance::data_[(int)ItemEnum::kCash];
  for (auto& itm : r) {
    if (!itm->id.starts_with(pre)) {
      continue;
    }
    // 只有 WZ 里真的有这条弹道才认，避免把同前缀的其它现金道具当成子弹。
    if (WzResource::item_ != nullptr) {
      auto path = BallGameInstance::LoadCashBallPath(itm->id);
      if (!path.empty() && WzResource::item_->find(path) != nullptr) {
        return itm->id;
      }
    }
  }
  return u"";
}

uint32_t PackageGameInstance::LoadItemNum(const std::u16string& id) {
  uint32_t r = 0;
  // 直接遍历所有分页，避免任务物品类型无法识别时解引用空 polymorphic。
  for (auto& page : PackageGameInstance::data_) {
    for (auto& item : page) {
      if (item->id == id) {
        r += ItemGameInstance::LoadItemNum(item);
      }
    }
  }
  return r;
}

int PackageGameInstance::DecItemNumById(const std::u16string& id, int num) {
  int remaining = num;
  int deducted = 0;
  // DecItemNum() clears a slot when it hits zero, so taking the first matching
  // stack each round walks through every stack of that id.
  while (remaining > 0) {
    auto* item = LoadItem(id);
    if (item == nullptr) {
      break;
    }
    const int have = ItemGameInstance::LoadItemNum(*item);
    if (have <= 0) {
      break;
    }
    const int take = std::min(remaining, have);
    ItemGameInstance::DecItemNum(*item, take);
    remaining -= take;
    deducted += take;
  }
  return deducted;
}

int PackageGameInstance::AddItemSlot(std::polymorphic<GameItem>& item, int i) {
  auto& p = PackageGameInstance::data_[(int)item->type];
  auto& itm = p.at(i);
  // 空槽位直接放入完整物品对象。只写 id 会让槽位保留默认 GameItem，
  // 后续按 num 强转时读到越界内存，保存后数量就是垃圾值。
  if (itm->id.empty()) {
    // 一次只放入这一格能容纳的数量；原来把整组复制进来，超过 slotMax 的
    // 堆叠会同时出现在多个格子里（并且源物品没有被扣减）。
    const int add =
        std::min(ItemGameInstance::LoadItemNum(item),
                 std::max(1, ItemGameInstance::LoadSlotMax(item->id)));
    if (add <= 0) {
      return 0;
    }
    itm = item;
    ItemGameInstance::SetItemNum(itm, add);
    ItemGameInstance::DecItemNum(item, add);
    return add;
  }
  if (itm->id != item->id) {
    return 0;
  }
  auto num = ItemGameInstance::LoadItemNum(item);
  auto slot_max = ItemGameInstance::LoadSlotMax(item->id);
  auto itm_num = ItemGameInstance::LoadItemNum(itm);
  num = std::min(static_cast<int>(num) + static_cast<int>(itm_num),
                 static_cast<int>(slot_max));
  auto dn = num - static_cast<int>(itm_num);
  ItemGameInstance::AddItemNum(itm, dn);
  ItemGameInstance::DecItemNum(item, dn);
  return dn;
}

std::optional<int> PackageGameInstance::AddItem(
    std::polymorphic<GameItem>& item) {
  // 提前解引用，避免多次 -> 调用
  const auto type = item->type;

  // 特例：货币类道具（id 全零）
  if (item->id == u"00000000") {
    AddMeso(ItemGameInstance::LoadItemNum(item));
    return 0;
  }

  auto empty_slots = LoadEmptyIndex(item);
  if (empty_slots.empty()) {
    return std::nullopt;
  }

  std::optional<int> result;
  auto& slots = PackageGameInstance::data_[static_cast<int>(type)];

  switch (type) {
    case ItemEnum::kConsume:
    case ItemEnum::kEtc:
    case ItemEnum::kCash: {
      // 逐个尝试放入空槽，直到所有物品都放完或没有空槽。
      for (const int idx : empty_slots) {
        auto added = AddItemSlot(item, idx);
        if (added > 0) {
          result = idx;
          // 仍有剩余物品，继续找下一个空槽。
          if (ItemGameInstance::LoadItemNum(item) <= 0) {
            break;
          }
        }
      }
      break;
    }
    default: {
      const int idx = empty_slots.front();
      slots[idx] = item;
      result = idx;
      break;
    }
  }
  // 仅在实际添加成功时更新任务检查
  if (result) {
    QuestGameInstance::UpdateCheckItem();
    PetGameInstance::OnInventoryChanged();
  }
  return result;
}

std::optional<int> PackageGameInstance::AddNewItem(
    std::polymorphic<GameItem>& item) {
  auto i = AddItem(item);
  if (i.has_value()) {
    if (item->id != u"00000000") {
      PackageUiSystem::new_itm_ = {
          .type = item->type,
          .index = (uint16_t)(i.value()),
      };
    }
  }
  return i;
}

bool PackageGameInstance::AddMeso(uint32_t num) {
  // 095：金币上限 int32（2^31-1），封顶防溢出。
  PackageGameInstance::meso_ = std::min(meso_ + num, kMesoMax);
  return true;
}

}  // namespace sdlms
