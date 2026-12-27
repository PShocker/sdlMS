#include "src/client/game_instance/storage_game_instance.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/item_game_instance.h"

#include <algorithm>
#include <memory>

namespace sdlms {

void StorageGameInstance::Load(const GameSaveData& gs) {
  storage_ = gs.storage;
  EnsureSlots();
  NormalizeTypes();
}

void StorageGameInstance::EnsureSlots() {
  auto& storage = storage_;
  int slots = std::clamp<int>(storage.slots, GameStorage::kDefaultSlotCount,
                              GameStorage::kMaxSlotCount);
  // 旧档/异常档里若有超出容量字段的物品，至少保留到其所在格。
  if (storage.data.size() > static_cast<size_t>(slots)) {
    slots = static_cast<int>(std::min<size_t>(storage.data.size(),
                                              GameStorage::kMaxSlotCount));
  }
  storage.slots = static_cast<uint16_t>(slots);
  const std::polymorphic<GameItem> empty =
      std::polymorphic<GameItem>(std::in_place_type<GameEtcItem>);
  storage.data.resize(slots, empty);
}

bool StorageGameInstance::ExpandSlotCount(int amount) {
  if (amount <= 0) {
    return false;
  }
  EnsureSlots();
  const int current = storage_.slots;
  const int next =
      std::min<int>(current + amount, GameStorage::kMaxSlotCount);
  if (next <= current) {
    return false;
  }
  storage_.slots = static_cast<uint16_t>(next);
  const std::polymorphic<GameItem> empty =
      std::polymorphic<GameItem>(std::in_place_type<GameEtcItem>);
  storage_.data.resize(next, empty);
  return true;
}

void StorageGameInstance::NormalizeTypes() {
  // 旧存档里可叠加道具是按 id/num 写进 GameEtcItem 占位格的，类型会残留
  // 成 Etc，导致取回到 Etc 页签。这里按 id 前缀把类型纠正回来。
  for (auto& slot : storage_.data) {
    if (slot->id.empty()) {
      continue;
    }
    const auto type = ItemGameInstance::LoadItemType(slot->id);
    // Saves written before the loader knew about deco items hold them as
    // plain equips; rebuild them so they go back to the Deco tab.
    if (slot->type == ItemEnum::kEquip && type == u"Deco") {
      GameDecoItem deco;
      deco.id = slot->id;
      deco.expire = slot->expire;
      slot = std::polymorphic<GameItem>(deco);
      continue;
    }
    if (slot->type != ItemEnum::kEtc) {
      continue;
    }
    if (type == u"Consume") {
      GameConsumeItem itm;
      itm.id = slot->id;
      itm.expire = slot->expire;
      itm.num = ItemGameInstance::LoadItemNum(slot);
      slot = std::polymorphic<GameItem>(itm);
    } else if (type == u"Ins") {
      GameInstallItem itm;
      itm.id = slot->id;
      itm.expire = slot->expire;
      slot = std::polymorphic<GameItem>(itm);
    } else if (type == u"Cash" || type == u"Pet") {
      GameCashItem itm;
      itm.id = slot->id;
      itm.expire = slot->expire;
      slot = std::polymorphic<GameItem>(itm);
    }
  }
}

}  // namespace sdlms
