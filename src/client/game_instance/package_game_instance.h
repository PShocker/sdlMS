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
