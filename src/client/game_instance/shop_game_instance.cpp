#include "src/client/game_instance/shop_game_instance.h"

#include "src/client/game/game_item.h"
#include "src/client/game/game_shop.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <flat_map>
#include <flat_set>
#include <map>
#include <optional>
#include <string>

namespace sdlms {

std::polymorphic<GameItem> ShopGameInstance::LoadItem(
    const std::u16string& id) {
  std::polymorphic<GameItem> r;
  if (ItemGameInstance::CheckItem(id)) {
    r = ItemGameInstance::LoadItem(id, 0);
  } else {
    r = EquipGameInstance::LoadItem(id);
  }
  return r;
}

GameShopItem ShopGameInstance::LoadShopItem(const std::u16string& id) {
  auto item = ShopGameInstance::LoadItem(id);
  GameShopItem gst;
  if (item->type == ItemEnum::kEquip) {
    auto info = EquipGameInstance::LoadEquipInfo(item->id);
    if (info == nullptr) {
      gst.price = 1;
    } else {
      auto* price_node = info->get_child(u"price");
      gst.price = price_node != nullptr
                      ? static_cast<wz::Property<int>*>(price_node)->get()
                      : 1;
    }
  } else {
    auto info = ItemGameInstance::LoadItemInfo(item->id, 0);
    if (info == nullptr) {
      gst.price = 1;
    } else {
      auto* price_node = info->get_child(u"price");
      gst.price = price_node != nullptr
                      ? static_cast<wz::Property<int>*>(price_node)->get()
                      : 1;
    }
  }
  gst.item = item;
  return gst;
}

GameShop ShopGameInstance::LoadShop(const std::u16string& shop_id) {
  GameShop shop;
  auto node =
      WzResource::ms_->get_root()->find(u"Shop.img/ShopItem/" + shop_id);
  if (node == nullptr || node->get_children() == nullptr) {
    return shop;
  }
  for (auto [k, v] : *node->get_children()) {
    auto node = v[0];
    if (node == nullptr) {
      continue;
    }
    auto* price_node = node->get_child(u"price");
    auto price = price_node != nullptr
                     ? static_cast<wz::Property<int>*>(price_node)->get()
                     : 1;
    auto* id_node = node->get_child(u"itemid");
    auto id = id_node != nullptr
                  ? static_cast<wz::Property<std::u16string>*>(id_node)->get()
                  : std::u16string{};
    GameShopItem item;
    item.price = price;
    item.item = LoadItem(id);
    // 飞镖按整组出售：0207 固定带满一组，购买时不拆分数量。
    if (id.starts_with(u"0207")) {
      ItemGameInstance::SetItemNum(
          item.item, ItemGameInstance::LoadSlotMax(id));
    }
    shop.items.push_back(std::move(item));
  }
  return shop;
}

const GameShop* ShopGameInstance::LoadNpcShop(const std::u16string& npc_id) {
  // 首次只建立 NPC -> 商店 id 的映射；真正点到某个商店时再加载它的商品。
  // 不能像旧实现那样在第一次点击 NPC 时一次性加载 Shop.img/ShopNpc 下
  // 所有商店：当前数据 41 家商店、909 个商品，首次点击会卡约 8 秒。
  static const std::flat_set<std::u16string> npc_ids = [] {
    std::flat_set<std::u16string> ids;
    auto node = WzResource::ms_->get_root()->find(u"Shop.img/ShopNpc");
    if (node == nullptr) {
      return ids;
    }
    for (auto&& [k, v] : *node->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      ids.insert(static_cast<wz::Property<std::u16string>*>(v[0])->get());
    }
    return ids;
  }();
  if (!npc_ids.contains(npc_id)) {
    return nullptr;
  }

  // 用节点容器，后续加载其他商店时不会让已经返回给 ShopUiSystem 的指针失效。
  static std::map<std::u16string, GameShop> cache;
  auto it = cache.find(npc_id);
  if (it == cache.end()) {
    it = cache.emplace(npc_id, LoadShop(npc_id)).first;
  }
  return &it->second;
}

bool ShopGameInstance::AddMustItem(std::polymorphic<GameItem>& item) {
  auto add_num = ItemGameInstance::LoadItemNum(item);
  GameShopItem gst = ShopGameInstance::LoadShopItem((*item).id);
  gst.item = item;
  auto slot_max = 1;
  if (ItemGameInstance::CheckItem(item->id)) {
    slot_max = ItemGameInstance::LoadSlotMax(item->id);
  }
  switch (item->type) {
    case ItemEnum::kConsume:
    case ItemEnum::kEtc: {
      // 飞镖按整组记录，不与其他 Must 飞镖叠加。
      if (item->id.starts_with(u"0207")) {
        must_.push_back(gst);
        break;
      }
      for (auto& shop : must_) {
        auto itm_id = shop.item->id;
        if (item->id == itm_id) {
          auto itm_num = ItemGameInstance::LoadItemNum(shop.item);
          auto num = std::min((int)add_num + itm_num, slot_max);
          ItemGameInstance::AddItemNum(shop.item, num - itm_num);
          add_num = add_num - (num - itm_num);
        }
      }
      while (add_num > 0) {
        auto num = std::min((int)add_num, slot_max);
        auto itm_num = ItemGameInstance::LoadItemNum(gst.item);
        ItemGameInstance::AddItemNum(gst.item, (num - itm_num));
        must_.push_back(gst);
        add_num = add_num - (num);
      }
      break;
    }
    default: {
      must_.push_back(gst);
      break;
    }
  }
  return true;
}

std::vector<std::polymorphic<GameItem>*> ShopGameInstance::LoadPkgItems(
    int tab) {
  std::vector<std::polymorphic<GameItem>*> items;
  auto& r = PackageGameInstance::data_[tab];
  for (auto& itm : r) {
    if (!itm->id.empty()) {
      items.push_back(&itm);
    }
  }
  return items;
}

}  // namespace sdlms
