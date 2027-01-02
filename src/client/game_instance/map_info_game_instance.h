#pragma once

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class MapInfoGameInstance {
 public:
  // 095 CField_Coconut：椰子活动的配置（eventName/时间参数）。
  struct CoconutEventInfo {
    std::u16string event_name;
    std::u16string object_name;
    int time_default = 0;
    int time_expand = 0;
    int time_finish = 0;
    int time_message = 0;
  };

  static wz::Node* Load(uint32_t map_id);
  static SDL_FRect LoadVrBorder(uint32_t map_id);
  static SDL_FRect LoadMrBorder(uint32_t map_id);
  static std::optional<SDL_FRect> LoadSwimRect(uint32_t map_id);
  // 095 CField::m_bSwim / m_bFly：地图是否为游泳/飞行地图。
  static bool IsSwimMap(uint32_t map_id);
  static bool IsFlyingMap(uint32_t map_id);
  // 角色是否位于游泳区域内。
  static bool IsSwimming(uint32_t map_id, SDL_FPoint pos);
  static std::vector<SDL_FPoint> LoadSeat(uint32_t map_id);
  // 地图 area 节点：多个矩形区域（095 客户端不直接使用，供脚本/服务端逻辑）。
  static std::vector<SDL_FRect> LoadAreas(uint32_t map_id);
  static bool IsInArea(uint32_t map_id, float x, float y);
  static std::optional<CoconutEventInfo> LoadCoconutEvent(uint32_t map_id);
  // 095 CField::m_dwOption（即 info/fieldLimit）及其常用限制位。
  static int32_t LoadFieldLimit(uint32_t map_id);
  // maplegd MapInfoData "limitSpeedAndJump"：1 忽略人物的速度/跳跃属性，
  // 2 及以上固定用高速鞋（速度 150%、跳跃 120%）。
  static int32_t LoadLimitSpeedAndJump(uint32_t map_id);
  static bool IsSkillDisabled(uint32_t map_id);      // 0x2 禁止技能
  // 地图技能限制（对齐 maplegd player_combat.passes_field_gate）：
  //   0x2   "Limit Skill"：**只挡移动技能**（Teleport / Rush）。095 的
  //         CField::IsUnableToUseSkill 是 (m_dwOption >> 1) & 1，客户端里只
  //         在 TryDoing*Attack 的移动类技能分支上判，不是"禁掉所有技能"。
  //   1<<28 只允许移动技能。
  //   info/noSkill 逐技能（skill / id）与逐职业等级（class，豁免 classExcept）
  //         的黑名单（095 Field::SkillInfo::Parse / IsSkill）。
  static bool IsMoveSkillLimited(uint32_t map_id);
  static bool IsOnlyMoveSkills(uint32_t map_id);
  static bool IsSkillBannedByNoSkill(uint32_t map_id,
                                     const std::u16string& skill_id);
  static bool IsShopDisabled(uint32_t map_id);       // 0x10 商店/商城迁移
  static bool IsMinigameDisabled(uint32_t map_id);   // 0x80 小游戏
  static bool IsPortalScrollDisabled(uint32_t map_id);  // 0x100 传送卷
  static bool IsPotionDisabled(uint32_t map_id);     // 0x400 禁止药水
  static bool IsDropDisabled(uint32_t map_id);       // 0x400000 禁止丢弃
  static bool IsCashItemDisabled(uint32_t map_id);   // 0x40000 现金道具
  static bool IsPetDisabled(uint32_t map_id);        // 0x8000 禁止带宠物
  // 095 info/town（HeavenMS setTown）：城镇地图，死亡经验惩罚减档。
  static bool LoadIsTown(uint32_t map_id);
  static uint32_t LoadReturnMap(uint32_t map_id);
  // 地图附加参数：持续扣血 / 限时 / 强制返回。
  static int32_t LoadDecHP(uint32_t map_id);
  static uint32_t LoadTimeLimit(uint32_t map_id);
  static uint32_t LoadForcedReturn(uint32_t map_id);
  static double LoadRecovery(uint32_t map_id);
  static std::u16string LoadBgm(uint32_t map_id);
};

}  // namespace sdlms
