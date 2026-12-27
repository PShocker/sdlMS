#pragma once

#include "src/client/game/game_chair.h"
#include "src/client/game/game_chatballoon.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_face.h"
#include "src/client/game/game_item.h"
#include "src/client/game/game_tomb.h"

#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

struct GameCharacter {
  uint8_t page;
  // 0 男，1 女（maplegd CharacterStats.gender）。
  uint8_t gender = 0;

  std::u16string action;
  uint32_t action_index = 0;
  int32_t action_time = 0;
  // stand1/stand2 往返播放的方向（+1 正向，-1 反向）。RunAction 换动作时
  // 复位为正向；其它动作不使用该值。
  int8_t action_step = 1;
  bool action_animate = true;

  SDL_Color color = {255, 255, 255, 255};
  uint8_t flip = 0;
  float scale = 1;

  std::u16string body;
  std::u16string head;
  std::u16string ear;
  std::u16string hair;

  GameFace face;

  std::optional<GameEquipItem> weapon;
  std::optional<GameEquipItem> cap;
  std::optional<GameEquipItem> cape;
  std::optional<GameEquipItem> coat;
  std::optional<GameEquipItem> glove;
  std::optional<GameEquipItem> pant;

  std::optional<GameEquipItem> ring0;
  std::optional<GameEquipItem> ring1;
  std::optional<GameEquipItem> ring2;
  std::optional<GameEquipItem> ring3;

  std::optional<GameEquipItem> shield;
  std::optional<GameEquipItem> longcoat;
  std::optional<GameEquipItem> shoes;

  // 饰品：v95 按 Character.wz 的 info/islot 分三个存储槽
  // （Af 脸饰 / Ay 眼饰 / Ae 耳饰；其它饰品仍放 accessory）。
  std::optional<GameEquipItem> accessory;
  std::optional<GameEquipItem> eye_accessory;
  std::optional<GameEquipItem> face_accessory;

  // 宠物装备（095 CPet::GetItemSlot / UpdatePetAbility）：挂在角色的宠物装备槽上，
  // 数据来自 Character.wz/PetEquip/<id>.img/<宠物 id>/<动作>/<帧>。
  std::optional<GameEquipItem> pet_equip;

  std::optional<GameDecoItem> weapon_deco;
  std::optional<GameDecoItem> cap_deco;
  std::optional<GameDecoItem> cape_deco;
  std::optional<GameDecoItem> coat_deco;
  std::optional<GameDecoItem> glove_deco;
  std::optional<GameDecoItem> pant_deco;

  // 点装戒指：现金页有 ring1~4 四个槽（Equipment.img/cash/slots/ring1..4）。
  std::optional<GameDecoItem> ring0_deco;
  std::optional<GameDecoItem> ring1_deco;
  std::optional<GameDecoItem> ring2_deco;
  std::optional<GameDecoItem> ring3_deco;

  std::optional<GameDecoItem> shield_deco;
  std::optional<GameDecoItem> longcoat_deco;
  std::optional<GameDecoItem> shoes_deco;

  std::optional<GameDecoItem> accessory_deco;
  std::optional<GameDecoItem> eye_accessory_deco;
  std::optional<GameDecoItem> face_accessory_deco;

  std::optional<GameChatballoon> chatballoon;

  std::optional<GameChair> chair;

  SDL_FPoint pos;

  std::flat_map<GameDebuff::DebuffType, GameDebuff> debuffs;

  std::vector<GameEffect> effect;
  std::optional<std::u16string> skill;
  std::optional<GameTomb> tomb;

  // characterinfo
  // 人物唯一标识：高32位=创建时间戳(秒)，低32位=随机数。
  uint64_t id = 0;
  std::u16string name;
  std::u16string job = u"100";
  int32_t fame = 0;
  int32_t level = 0;

  // hide ear
  std::flat_set<std::u16string> hide_part;

  int8_t attack_speed = 0;
  // maplegd AttackMessage.mastery：远端角色攻击包里带上的武器熟练度，
  // 按它选 Afterimage 套装（0 = 未学熟练度）。
  uint8_t weapon_mastery = 0;

  std::u16string morph;

  // Effects Settings（maplegd EffectOptions）的 5 个开关位，默认全开：
  // bit0 武器普通 / bit1 跳跃 / bit2 特殊 / bit3 披风 / bit4 帽子。
  int effect_options = 0x1F;

  // 启用中的现金效果道具 id（501xxxx，0 = 无）：随 Character 数据同步，
  // 所有人据此绘制 Item/Cash/0501.img/<id>/effect 的环绕特效。
  uint32_t effect_item_id = 0;

  // 骑宠（095 TamingMob / SetRidingVehicle）：mount 是形态 id（如 "1000"），
  // mount_item 是坐骑道具 id（0190xxxx，状态同步/下骑回执用）。
  // 骑乘时角色坐在坐骑上，速度/跳跃用形态数据（TamingMob/<id>.img/info）。
  std::u16string mount;
  std::u16string mount_item;
};

}  // namespace sdlms
