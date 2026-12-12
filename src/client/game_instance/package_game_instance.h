#pragma once

#include "src/client/game/game_item.h"
#include "src/client/game/game_save.h"

#include <SDL3/SDL_audio.h>

#include <array>
#include <cstdint>
#include <optional>

namespace sdlms {

inline constexpr uint64_t kMesoMax = INT32_MAX;

class PackageGameInstance {
 public:
  // enum class package_enum { equip, consume, etc, install, cash ,deco};
  static inline std::array<std::vector<std::polymorphic<GameItem>>, 6> data_;
  // 每页当前可用格数（maplegd Inventory.slot_counts）：普通页 30 起，
  // Cash/Deco 150；旧存档占用更高格位时载入会自动扩到这个格位。
  static inline std::array<uint16_t, 6> slot_counts_ = {30, 30, 30, 30,
                                                          150, 150};

  static uint16_t GetSlotCount(int tab);
  // 增加格数（Selective 5-slot Coupon），最多 150。
  static bool ExpandSlotCount(int tab, int amount = 5);
  // 存档旁路文件（./Save/<login>.slots）读出的格数；Load 时与旧存档
  // 自动扩展结果取较大值。
  static void SetLoadedSlotCounts(const std::array<uint16_t, 6>& counts);
  static const std::array<uint16_t, 6>& GetSlotCounts();

  static inline uint64_t meso_ = UINT64_MAX;

  static void Load(const CharacterSaveData& cs);

  static std::vector<int> LoadEmptyIndex(uint32_t tab);
  static std::vector<int> LoadEmptyIndex(std::polymorphic<GameItem>& item);

  static std::polymorphic<GameItem>* LoadActiveBall();
  static std::u16string LoadActiveCashBall();
  static uint32_t LoadItemNum(const std::u16string& id);
  static std::polymorphic<GameItem>* LoadItem(const std::u16string& id);
  // Takes up to `num` of `id` across ALL stacks (a material can be split over
  // several slots). Returns how many were actually deducted.
  static int DecItemNumById(const std::u16string& id, int num);

  static int AddItemSlot(std::polymorphic<GameItem>& item, int i);
  static std::optional<int> AddItem(std::polymorphic<GameItem>& item);
  static std::optional<int> AddNewItem(std::polymorphic<GameItem>& item);
  static bool AddMeso(uint32_t num);
};

}  // namespace sdlms
