#pragma once

#include "src/client/game/game_character.h"
#include "src/common/flatbuffers/common.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

struct CharacterExternAction {
  std::u16string action;
  int8_t frame;
  int32_t delay;
  SDL_FPoint move;
};

struct CharacterAvatar {
  SDL_Texture* texture = nullptr;
  SDL_FPoint origin;
  SDL_FPoint pos;
  std::u16string z;
  std::u16string name = u"";
};

struct CharacterAvatarRender {
  std::u16string islot;
  std::flat_set<std::u16string> vslot;
  std::flat_map<std::u16string, std::vector<std::vector<CharacterAvatar>>> data;
};

struct CharacterFaceRender {
  // defalut ,stand0,0,0,0
  std::flat_map<std::u16string, CharacterAvatarRender> data;
  std::flat_map<std::u16string, std::vector<uint32_t>> delay;
};

struct CharacterOtherData {
  GameCharacter g_character;
  std::vector<fbs::MovementT> mvs;
  fbs::PlayerT player_t;
  // 远端移动回放时钟：按实际帧时长累计，跨分段结转剩余时间。不能按
  // “本帧足够走完整段就丢弃多出来的毫秒”的算法，否则 34ms 的分段在
  // 60Hz 下会被拖成 3 帧（50ms），看起来一快一慢。
  double move_elapsed_ms = 0.0;
  // 起播前等待攒缓冲的时长；网络断流时等够阈值也先播已有的段。
  double move_wait_ms = 0.0;
  bool move_started = false;
  // 当前显示点的速度（px/s），作为下一段的 Hermite 起点速度；
  // 一段播完后更新为该段 Movement.vx/vy。
  float move_vx = 0.0f;
  float move_vy = 0.0f;
  // 最近一次接受的 MovePath 序号；更旧的包直接丢弃。
  uint64_t last_move_seq = 0;
  // 已应用的最近一次 ServerCharacter.request_id（可靠广播重传去重用：
  // 重复到达只补 ClientCharacterAck，不能再次 LoadGCharacter 把位置拉回旧快照）。
  uint64_t character_sync_request_id = 0;
  // 已应用的最近一次 ServerCharacterLvUp.seq（同样用于可靠广播重传去重：
  // 重复到达只补 ClientCharacterLvUpAck，不能把升级特效和音效再播一遍）。
  uint64_t lvup_seq = 0;
  // 已应用的最近一次 ServerCharacterDie.request_id（可靠广播重传去重：
  // 重复到达只补 ClientCharacterDieAck，不能重新造墓碑或重播死亡音效）。
  uint64_t die_request_id = 0;
};

struct CharacterBoneData {
  std::flat_map<std::u16string, SDL_FPoint> bone_pos;
  std::flat_map<std::u16string, SDL_FPoint> part_pos;

  uint32_t delay;
  uint8_t face;
};

class CharacterGameInstance {
 private:
  static std::flat_set<std::u16string> SplitVslot(const std::u16string& vslot);
  static std::u16string SplitIslot(const std::u16string& islot);
  static void AddAvatarCache(const std::u16string& val,
                             const std::u16string& sub);
  // 按手上武器类型把点装武器需要的那两个目录（精确类型、链接类型）读进缓存。
  static void CacheCashWeapon(const std::u16string& skin_id,
                              const std::u16string& weapon_id);

 public:
  static inline GameCharacter self_;

  static void InitCharacterBone();
  static void InitDefaultClothes();

  static void LoadSelfCharacter();

  static void AddBody(GameCharacter& g, const std::u16string& val);
  static void AddCoat(GameCharacter& g, const std::u16string& val);
  static void AddCap(GameCharacter& g, const std::u16string& val);
  static void AddPants(GameCharacter& g, const std::u16string& val);
  static void AddHead(GameCharacter& g, const std::u16string& val);
  // 换肤色：身体/头部贴图用 0000200X / 0001200X 变体（X=0..6）。
  static void SetSkin(uint8_t skin);
  static uint8_t GetSkin(const GameCharacter& g);
  static void AddEar(GameCharacter& g, const std::u16string& val);
  static void AddFace(GameCharacter& g, const std::u16string& val);
  static void LoadAccessoryFace(const std::u16string& val);
  static void AddHair(GameCharacter& g, const std::u16string& val);
  // 随机挑一个同号段（同性别）且与当前不同的发型/脸型 id；找不到返回空。
  static std::u16string RandomStyle(const std::u16string& current, bool hair);
  // 发型/脸型显示名（String.wz/Eqp.img/ClassicWorld/{Hair,Face}/<id>/name）。
  static std::u16string LoadStyleName(const std::u16string& id, bool hair);
  static void AddShoes(GameCharacter& g, const std::u16string& val);
  static void AddWeapon(GameCharacter& g, const std::u16string& val);
  // 点装武器（170xxxx）在动作 [param action] 下取帧的子目录（maplegd
  // CashWeaponSkin.get_frames）：按手上武器子类取帧；该子类缺这个动作时，
  // 若 info/exceptLinkCashWeaponData 为 0 且 LinkCashWeaponData.img 链接到
  // 另一个子类，则用链接子类的这个动作。空 = 这个动作不画武器。
  static std::u16string LoadCashWeaponSub(const std::u16string& skin_id,
                                          const std::u16string& weapon_id,
                                          const std::u16string& action);
  // 点装武器和手上武器的类型兼容性（精确目录，或未被 except 禁止的链接
  // 目录）；返回可用的子目录，空 = 类型不匹配。
  static std::u16string LoadCashWeaponFitSub(const std::u16string& skin_id,
                                             const std::u16string& weapon_id);
  static void AddShield(GameCharacter& g, const std::u16string& val);
  static void AddCape(GameCharacter& g, const std::u16string& val);
  static void AddAccessory(GameCharacter& g, const std::u16string& val);
  // 饰品的存储槽：Af 脸饰 / Ay 眼饰 / Ae 耳饰；其它饰品仍放 accessory。
  static std::optional<GameEquipItem>* AccessoryField(
      GameCharacter& g, const std::u16string& id);
  static std::optional<GameDecoItem>* AccessoryDecoField(
      GameCharacter& g, const std::u16string& id);
  static void AddGlove(GameCharacter& g, const std::u16string& val);
  static void AddLongcoat(GameCharacter& g, const std::u16string& val);

  static void AddCoatDeco(GameCharacter& g, const std::u16string& val);
  static void AddCapDeco(GameCharacter& g, const std::u16string& val);
  static void AddPantsDeco(GameCharacter& g, const std::u16string& val);
  static void AddShoesDeco(GameCharacter& g, const std::u16string& val);
  static void AddShieldDeco(GameCharacter& g, const std::u16string& val);
  static void AddCapeDeco(GameCharacter& g, const std::u16string& val);
  static void AddAccessoryDeco(GameCharacter& g, const std::u16string& val);
  static void AddGloveDeco(GameCharacter& g, const std::u16string& val);
  static void AddLongcoatDeco(GameCharacter& g, const std::u16string& val);
  static void AddWeaponDeco(GameCharacter& g, const std::u16string& val);

  static void AddRing0Deco(GameCharacter& g, const std::u16string& val);
  static void AddRing1Deco(GameCharacter& g, const std::u16string& val);
  static void AddRing2Deco(GameCharacter& g, const std::u16string& val);
  static void AddRing3Deco(GameCharacter& g, const std::u16string& val);

  // 当前动作帧的脸部锚点（脸画布的 origin 落在人物原点 pos 上的偏移）。
  // v95 CAvatar::GetFaceOrigin：怪物技能 affected 里 pos=1 的特效挂在这里。
  static std::optional<SDL_FPoint> LoadFaceOrigin(const GameCharacter& g);

  // std::map (not flat_map): GameEffect::data stores raw GameCharacter* into
  // these elements and effects outlive other players joining/leaving. A
  // flat_map is a sorted vector, so any emplace/erase would dangle them.
  static inline std::map<uint64_t, CharacterOtherData> others_;

  static inline std::flat_map<std::u16string,
                              std::vector<CharacterExternAction>>
      extern_action_;

  // action index
  static inline std::flat_map<std::u16string, std::vector<CharacterBoneData>>
      bone_data_;

  static inline std::flat_map<std::u16string, CharacterAvatarRender>
      avatar_data_;

  static inline std::flat_map<std::u16string, CharacterFaceRender> face_data_;

  const static inline std::vector<std::u16string> zmap_ = {
      u"backTamingMobMid",
      u"backMobEquipUnderSaddle",
      u"backSaddle",
      u"backMobEquipMid",
      u"backTamingMobFront",
      u"backMobEquipFront",
      u"mobEquipRear",
      u"tamingMobRear",
      u"saddleRear",
      u"characterEnd",
      u"backWeapon",
      u"backHairBelowHead",
      u"backShieldBelowBody",
      u"backMailChestAccessory",
      u"backCapAccessory",
      u"backAccessoryFace",
      u"backAccessoryEar",
      u"backBody",
      u"backGlove",
      u"backGloveWrist",
      u"backWeaponOverGlove",
      u"backMailChestBelowPants",
      u"backPantsBelowShoes",
      u"backShoesBelowPants",
      u"backPants",
      u"backShoes",
      u"backPantsOverShoesBelowMailChest",
      u"backMailChest",
      u"backPantsOverMailChest",
      u"backMailChestOverPants",
      u"backHead",
      u"backAccessoryFaceOverHead",
      u"backAccessoryOverHead",
      u"backCape",
      u"backHairBelowCap",
      u"backHairBelowCapNarrow",
      u"backHairBelowCapWide",
      u"backWeaponOverHead",
      u"backCap",
      u"backHair",
      u"backCapOverHair",
      u"backShield",
      u"backWeaponOverShield",
      u"backWing",
      u"backHairOverCape",
      u"weaponBelowBody",
      u"hairBelowBody",
      u"capeBelowBody",
      u"shieldBelowBody",
      u"capAccessoryBelowBody",
      u"gloveBelowBody",
      u"gloveWristBelowBody",
      u"body",
      u"gloveOverBody",
      u"mailChestBelowPants",
      u"pantsBelowShoes",
      u"shoes",
      u"pants",
      u"mailChestOverPants",
      u"shoesOverPants",
      u"pantsOverShoesBelowMailChest",
      u"shoesTop",
      u"mailChest",
      u"pantsOverMailChest",
      u"mailChestOverHighest",
      u"gloveWristOverBody",
      u"mailChestTop",
      u"weaponOverBody",
      u"armBelowHead",
      u"mailArmBelowHead",
      u"armBelowHeadOverMailChest",
      u"gloveBelowHead",
      u"mailArmBelowHeadOverMailChest",
      u"gloveWristBelowHead",
      u"weaponOverArmBelowHead",
      u"shield",
      u"weapon",
      u"arm",
      u"hand",
      u"glove",
      u"mailArm",
      u"gloveWrist",
      u"cape",
      u"head",
      u"hairShade",
      u"accessoryFaceBelowFace",
      u"accessoryEyeBelowFace",
      u"face",
      u"accessoryFaceOverFaceBelowCap",
      u"capBelowAccessory",
      u"accessoryEar",
      u"capAccessoryBelowAccFace",
      u"accessoryFace",
      u"accessoryEyeShadow",
      u"accessoryEye",
      u"hair",
      u"cap",
      u"capAccessory",
      u"accessoryEyeOverCap",
      u"hairOverHead",
      u"accessoryOverHair",
      u"accessoryEarOverHair",
      u"capOverHair",
      u"weaponBelowArm",
      u"armOverHairBelowWeapon",
      u"mailArmOverHairBelowWeapon",
      u"armOverHair",
      u"gloveBelowMailArm",
      u"mailArmOverHair",
      u"gloveWristBelowMailArm",
      u"weaponOverArm",
      u"handBelowWeapon",
      u"gloveBelowWeapon",
      u"gloveWristBelowWeapon",
      u"shieldOverHair",
      u"weaponOverHand",
      u"handOverHair",
      u"gloveOverHair",
      u"gloveWristOverHair",
      u"weaponOverGlove",
      u"capeOverHead",
      u"weaponWristOverGlove",
      u"emotionOverBody",
      u"characterStart",
      u"backSaddleFront",
      u"saddleMid",
      u"tamingMobMid",
      u"mobEquipUnderSaddle",
      u"saddleFront",
      u"mobEquipMid",
      u"tamingMobFront",
      u"mobEquipFront"};

  const static inline std::vector<std::u16string> zmap2_ = {
      u"Sd", u"Tm", u"Sr", u"Wg", u"Ma", u"Ws", u"Pn", u"So",
      u"Si", u"Wp", u"Gv", u"Ri", u"Cp", u"Ay", u"As", u"Ae",
      u"Am", u"Af", u"At", u"Fc", u"Hr", u"Hd", u"Bd",
  };

  const static inline std::flat_map<std::u16string,
                                    std::flat_set<std::u16string>>
      smap_ = {
          {u"weaponWristOverGlove", {u"Wp"}},
          {u"capeOverHead", {u"Sr"}},
          {u"weaponOverGlove", {u"Wp"}},
          {u"gloveWristOverHair", {u"Gw"}},
          {u"gloveOverHair", {u"Gl"}},
          {u"handOverHair", {u"Bd"}},
          {u"weaponOverHand", {u"Wp"}},
          {u"shieldOverHair", {u"Si"}},
          {u"gloveWristBelowWeapon", {u"Gw"}},
          {u"gloveBelowWeapon", {u"Gl"}},
          {u"handBelowWeapon", {u"Bd"}},
          {u"weaponOverArm", {u"Wp"}},
          {u"gloveWristBelowMailArm", {u"Gw"}},
          {u"mailArmOverHair", {u"Ma", u"Gw"}},
          {u"gloveBelowMailArm", {u"Gl"}},
          {u"armOverHair", {u"Bd"}},
          {u"mailArmOverHairBelowWeapon", {u"Ma", u"Gw"}},
          {u"armOverHairBelowWeapon", {u"Bd"}},
          {u"weaponBelowArm", {u"Wp"}},
          {u"capOverHair",
           {u"Cp", u"Hd", u"H1", u"H2", u"H3", u"H4", u"H5", u"H6", u"Hs",
            u"Hf", u"Hb", u"Af", u"Ay", u"As", u"Ae"}},
          {u"accessoryEarOverHair", {u"Ae"}},
          {u"accessoryOverHair",
           {u"Cp", u"Hd", u"H1", u"H2", u"H3", u"H4", u"H5", u"H6", u"Hs",
            u"Hf", u"Hb", u"Af", u"Ay", u"As", u"Ae"}},
          {u"hairOverHead", {u"H1"}},
          {u"accessoryEyeOverCap", {u"Af"}},
          {u"capAccessory", {u"Cc"}},
          {u"cap",
           {u"Cp", u"Hd", u"H1", u"H2", u"H3", u"H4", u"H5", u"H6", u"Hs",
            u"Hf", u"Hb", u"Af", u"Ay", u"As", u"Ae"}},
          {u"hair", {u"H2"}},
          {u"accessoryEye", {u"Ay"}},
          {u"accessoryEyeShadow", {u"As"}},
          {u"accessoryFace", {u"Af"}},
          {u"capAccessoryBelowAccFace", {u"Cc"}},
          {u"accessoryEar", {u"Ae"}},
          {u"capBelowAccessory",
           {u"Cp", u"Hd", u"H1", u"H2", u"H3", u"H4", u"H5", u"H6", u"Hs",
            u"Hf", u"Hb", u"Af", u"Ay", u"As", u"Ae"}},
          {u"accessoryFaceOverFaceBelowCap", {u"Af"}},
          {u"face", {u"Fc"}},
          {u"accessoryFaceBelowFace", {u"Af"}},
          {u"hairShade", {u"Hs"}},
          {u"head", {u"Hd"}},
          {u"cape", {u"Sr"}},
          {u"gloveWrist", {u"Gw"}},
          {u"mailArm", {u"Ma", u"Gw"}},
          {u"glove", {u"Gl"}},
          {u"hand", {u"Bd"}},
          {u"arm", {u"Bd"}},
          {u"weapon", {u"Wp"}},
          {u"shield", {u"Si"}},
          {u"weaponOverArmBelowHead", {u"Wp"}},
          {u"gloveWristBelowHead", {u"Gw"}},
          {u"mailArmBelowHeadOverMailChest", {u"Ma", u"Gw"}},
          {u"gloveBelowHead", {u"Gl"}},
          {u"armBelowHeadOverMailChest", {u"Bd"}},
          {u"mailArmBelowHead", {u"Ma", u"Gw"}},
          {u"armBelowHead", {u"Bd"}},
          {u"weaponOverBody", {u"Wp"}},
          {u"mailChestTop", {u"Ma", u"Gw"}},
          {u"gloveWristOverBody", {u"Gw"}},
          {u"mailChestOverHighest", {u"Ma", u"Gw"}},
          {u"pantsOverMailChest", {u"Pn", u"So"}},
          {u"shoesTop", {u"So"}},
          {u"mailChest", {u"Ma", u"Gw"}},
          {u"shoesOverPants", {u"So"}},
          {u"mailChestOverPants", {u"Ma", u"Gw"}},
          {u"pants", {u"Pn", u"So"}},
          {u"shoes", {u"So"}},
          {u"pantsBelowShoes", {u"Pn", u"So"}},
          {u"mailChestBelowPants", {u"Ma", u"Gw"}},
          {u"gloveOverBody", {u"Gl"}},
          {u"body", {u"Bd"}},
          {u"gloveWristBelowBody", {u"Gw"}},
          {u"gloveBelowBody", {u"Gl"}},
          {u"capAccessoryBelowBody", {u"Cc"}},
          {u"shieldBelowBody", {u"Si"}},
          {u"capeBelowBody", {u"Sr"}},
          {u"hairBelowBody", {u"Hb"}},
          {u"weaponBelowBody", {u"Wp"}},
          {u"backHairOverCape", {u"Hc"}},
          {u"backWing", {u"Wg"}},
          {u"backWeaponOverShield", {u"Wp"}},
          {u"backShield", {u"Si"}},
          {u"backCapOverHair",
           {u"Cp", u"Hd", u"H1", u"H2", u"H3", u"H4", u"H5", u"H6", u"Hs",
            u"Hf", u"Hb", u"Af", u"Ay", u"As", u"Ae"}},
          {u"backHair", {u"H1"}},
          {u"backCap",
           {u"Cp", u"Hd", u"H1", u"H2", u"H3", u"H4", u"H5", u"H6", u"Hs",
            u"Hf", u"Hb", u"Af", u"Ay", u"As", u"Ae"}},
          {u"backWeaponOverHead", {u"Wp"}},
          {u"backHairBelowCapWide", {u"H4"}},
          {u"backHairBelowCapNarrow", {u"H5"}},
          {u"backHairBelowCap", {u"H6"}},
          {u"backCape", {u"Sr"}},
          {u"backAccessoryOverHead", {u"Bd"}},
          {u"backAccessoryFaceOverHead", {u"Af"}},
          {u"backHead", {u"Bd"}},
          {u"backMailChestOverPants", {u"Ma", u"Gw"}},
          {u"backPantsOverMailChest", {u"Pn", u"So"}},
          {u"backMailChest", {u"Ma", u"Gw"}},
          {u"backShoes", {u"So"}},
          {u"backPants", {u"Pn", u"So"}},
          {u"backShoesBelowPants", {u"So"}},
          {u"backPantsBelowShoes", {u"Pn", u"So"}},
          {u"backMailChestBelowPants", {u"Ma", u"Gw"}},
          {u"backWeaponOverGlove", {u"Wp"}},
          {u"backGloveWrist", {u"Gw"}},
          {u"backGlove", {u"Gl"}},
          {u"backBody", {u"Bd"}},
          {u"backAccessoryEar", {u"Ae"}},
          {u"backAccessoryFace", {u"Af"}},
          {u"backCapAccessory", {u"Cc", u"H5"}},
          {u"backMailChestAccessory", {u"Ma"}},
          {u"backShieldBelowBody", {u"Si"}},
          {u"backHairBelowHead", {u"Hf"}},
          {u"backWeapon", {u"Wp"}},
          {u"accessoryEyeBelowFace", {u"Ay"}},
  };
};

}  // namespace sdlms
