#pragma once

#include "src/client/game/game_character.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"

#include <cstdint>
#include <flat_map>
#include <string>

namespace sdlms {

struct CharacterOtherData;

class ServerCharacterInstance {
 private:
  static void HandleSaveState(const fbs::StateT& v, fbs::CharacterT& c);

 public:
  // 玩家身上的 debuff（maplegd 的 TemporaryStats regular：同 type 后设覆盖）。
  // 服务端记录并在到期时广播 time=0 的 reset；客户端仍保留本地 destroy 兜底。
  struct PlayerDebuff {
    int64_t val = 0;
    uint32_t src_skill = 0;
    uint8_t src_lv = 0;
    uint64_t end = 0;
  };
  static inline std::flat_map<uint64_t,
                              std::flat_map<int32_t, PlayerDebuff>>
      player_debuffs_;
  static void ApplyPlayerDebuff(uint64_t client_id, GameDebuff::DebuffType type,
                                int64_t val, uint64_t duration_ms,
                                uint32_t src_skill = 0, uint8_t src_lv = 0);
  // 服务端 tick：到期 debuff 广播 reset（State.time = 0）。
  static bool RunDebuffs();
  // 死亡等场合一次性清空并广播 reset。
  static void RemovePlayerDebuffs(uint64_t client_id);
  static void ClearPlayerDebuffs(uint64_t client_id);
  static void HandleAttack(uint64_t client_id, fbs::ClientCharacterAttackT& r);

  static void HandleMv(uint64_t client_id, fbs::ClientCharacterMvT& m);
  static void HandleDie(uint64_t client_id, fbs::ClientCharacterDieT& m);
  static void HandleFc(uint64_t client_id, fbs::ClientCharacterFcT& m);

  static void HandleServerMv(uint64_t client_id, fbs::ServerCharacterMvT& m);
  static void ApplyServerMoveState(CharacterOtherData& other,
                                   const fbs::MovementT& movement);
  static void HandleServerDie(uint64_t client_id, fbs::ServerCharacterDieT& m);
  static void HandleServerFc(uint64_t client_id, fbs::ServerCharacterFcT& m);

  static void HandleSkill(uint64_t client_id, fbs::ClientCharacterSkillT& r);
  static void HandleChat(uint64_t client_id, fbs::ClientCharacterChatT& r);
  static void HandleServerChat(uint64_t client_id,
                               fbs::ServerCharacterChatT& r);
  static void HandleCharacter(uint64_t client_id, fbs::ClientCharacterT& r);

  // 宠物状态同步（095 CPet）：服务端记录每个 client 的宠物，广播给同地图其他人；
  // 新进入的玩家会收到目前同地图其他玩家的宠物。
  static void HandleCharacterPet(uint64_t client_id,
                                 fbs::ClientCharacterPetT& r);
  static void HandleServerPet(uint64_t client_id, fbs::ServerCharacterPetT& r);
  // 宠物动作/气泡（095 CPet::DoAction）。
  static void HandleCharacterPetAction(uint64_t client_id,
                                       fbs::ClientCharacterPetActionT& r);
  static void HandleServerPetAction(uint64_t client_id,
                                    fbs::ServerCharacterPetActionT& r);
  // 宠物位置/动画同步（095 CPet 的移动包）。
  static void HandleCharacterPetMove(uint64_t client_id,
                                     fbs::ClientCharacterPetMoveT& r);
  static void HandleServerPetMove(uint64_t client_id,
                                  fbs::ServerCharacterPetMoveT& r);
  static inline std::flat_map<uint64_t, fbs::PetSaveT> pets_;
  // 每个 client 最近一次上报的宠物位姿（095 CPet 的移动包）。服务端把它
  // 当作该宠物的当前位置：新进图的玩家需要一份初始快照（maplegd 的
  // ServerPets.get_remote_info 也会带上 x/y/action/foothold）。
  struct PetMoveState {
    uint32_t map_id = 0;
    float x = 0.0f;
    float y = 0.0f;
    uint8_t page = 0;
    bool flip = false;
    std::string action;
    uint32_t ani_index = 0;
    uint64_t last_seq = 0;
  };
  static inline std::flat_map<uint64_t, PetMoveState> pet_moves_;
  // client -> 最近一次给它补发初始宠物快照的地图；换图/离开地图时清掉，
  // 下次进图会重新给这只宠物补一份位置快照。
  static inline std::flat_map<uint64_t, uint32_t> pet_sync_maps_;
  // 掉线/退出时清掉这个 client 的宠物记录、位置快照和初始同步标记。
  static void RemovePetState(uint64_t client_id);

  // 把已记录的宠物状态同步给指定客户端及其同地图其他玩家。
  // 用于进图（HandleCharacterPet）和服务端直接传送（WarpClient）后补发宠物。
  // [param pet_new]：这只宠物刚被召唤/换了一只（不是喂食/换装这类状态更新）。
  static void SyncPetsToClient(uint64_t client_id, uint32_t map_id,
                               bool pet_new = false);

  static void HandleServerAtk(uint64_t client_id,
                              fbs::ServerCharacterAttackT& r);

  static void LoadGCharacter(GameCharacter& g_character,
                             const std::unique_ptr<fbs::CharacterT>& c);
  static GameCharacter LoadGCharacter(
      const std::unique_ptr<fbs::CharacterT>& c);
  static fbs::CharacterT LoadCharactert(const GameCharacter& g);
  static void HandleServerPlayert(const std::unique_ptr<fbs::PlayerT>& c);

  static void HandleSki(
      uint32_t ski_id, uint8_t ski_lv,
      const std::vector<std::unique_ptr<fbs::CharacterSkillT>>& v,
      uint64_t client_id);
  static void HandleSki(
      uint32_t ski_id, uint8_t ski_lv,
      const std::vector<std::unique_ptr<fbs::CharacterSkillT>>& v,
      uint64_t client_id, int32_t x, int32_t y, bool flip);
  static void HandleServerSki(uint64_t client_id,
                              fbs::ServerCharacterSkillT& r);

  static void HandleSState(GameCharacter& g_character,
                           const std::vector<std::unique_ptr<fbs::StateT>>& v);

  static void HandleState(uint64_t client_id, fbs::ClientCharacterStateT& r);
  static void HandleServerState(uint64_t client_id,
                                fbs::ServerCharacterStateT& r);

  static void HandleLvUp(GameCharacter& g_character);
  static void HandleLvUp(uint64_t client_id, fbs::ClientCharacterLvUpT& r);

  static void HandleBuffItem(GameCharacter& g_character, const fbs::StateT& st);

  static void HandleMorphUse(GameCharacter& g_character, bool success);
  static void HandleScrollUse(GameCharacter& g_character, bool success);
  // 转职：BasicEff.img/JobChanged（人物身后）+ Game/JobChanged 音效。
  static void HandleJobChanged(GameCharacter& g_character);

  // 095 CUser::OnEffect 的 USER_EFFECT type 8（maplegd quest_client.gd::
  // show_quest_effect）：Effect/Quest.img/<effect> 在角色身上播一次。
  static void HandleCharacterEffect(const fbs::ServerCharacterEffectT& r);
  // 把这条提示发给该角色自己的客户端（effect < 0 = 不发）。
  static void SendCharacterEffect(const GameCharacter& g_character,
                                  int32_t effect);
  static void HandleItemUse(GameCharacter& g_character, const fbs::StateT& st);

  // 095 CField::OnBlowWeather：校验天气道具后向同图（含自己）广播。
  static void HandleCharacterWeather(uint64_t client_id,
                                     fbs::ClientCharacterWeatherT& r);
};

}  // namespace sdlms
