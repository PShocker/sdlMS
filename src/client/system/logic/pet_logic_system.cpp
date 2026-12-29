#include "src/client/system/logic/pet_logic_system.h"

#include "src/client/game/game_drop.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/effect_logic_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace sdlms {

namespace {

// 095 CVecCtrlPet::WorkUpdateActive：
//   目标点就是主人坐标（m_nPositionContext = 0 时不偏移），
//   水平差 >= nZMassa(80) 才开始追；远距离宠物（longRange）用 170。
//   速度取主人的移动速度（GetShoeAttr().walkSpeed）。
constexpr float kFollowStart = 80.0f;      // nZMassa
constexpr float kFollowStartLong = 170.0f;  // v48 + 20（longRange）
// 追的时候略快于主人，否则同速永远追不上（095 用随机双倍速度弥补）。
constexpr float kFollowSpeedScale = 1.25f;
constexpr float kMoveForce = 1400.0f;
constexpr float kMaxSpeed = 220.0f;
constexpr float kFriction = 800.0f;
constexpr float kGravity = 2000.0f;
constexpr float kJumpSpeed = -620.0f;  // 起跳速度
constexpr float kJumpHeight = 50.0f;   // 095 rcIn: ±50，主人高出这个距离就起跳
constexpr uint64_t kPickCooldown = 100;   // 连续捡取的间隔 0.1s
// 095 CDropPool::TryPickUpDropByPet 的捡取框：x±25、y-50..y+10。
constexpr float kPickRangeX = 25.0f;
constexpr float kPickRangeYUp = 50.0f;
constexpr float kPickRangeYDown = 10.0f;
// 饱食度检查间隔（maplegd ServerPets.HUNGER_MS = 60s；ServerPets.HUNGRY_FULLNESS
// = 5 在 PetGameInstance::DecayHungerOnce 里处理成"回家"）。
// 每次召唤重新起算 60 秒（maplegd ServerPets._toggle 里 next_hunger_ms =
// now + HUNGER_MS），见下面 RunTimers 的 next_fullness。
// 饱食度 <= 30 且站在地上不动时，RunStateMachine 会先站 1 秒，再把站立动作
// 换成 hungry（maplegd PetView.HUNGRY_FULLNESS = 30 的 standing hungry）。
constexpr uint64_t kFullnessInterval = 60000;
// 饥饿台词提醒：饱食度 <= PetGameInstance::kHungrySpeakFullness（=30，在
// PetGameInstance::AutoSpeakHungry 里判）时，每 kHungrySpeakInterval 播一次
// hungry 表情 + 冒一句台词提示主人喂食（本地气泡 + 广播给同图其他玩家）。
constexpr uint64_t kHungrySpeakInterval = 60 * 1000;
// 没出声时（不饿 / 正在播一次性动作）多久后再看一次。用 1 秒而不是重排 1 分钟：
// 宠物正好在播一次性动作时不能插嘴，晚 1 秒补上比再等一分钟合理。
constexpr uint64_t kHungrySpeakRetry = 1000;
// 饿了之后先站满 1 秒，再切到 hungry 动画。
constexpr uint64_t kHungryStandDelay = 1000;
// 宠物药剂袋的用药间隔（maplegd PetClient.MP_POUCH_GAP_MS = 200）。
constexpr uint64_t kPetPotionGap = 200;
// Auto Move 的搜索框（maplegd SEARCH_HALF_WIDTH / LONG_SEARCH_HALF_WIDTH、
// SEARCH_ABOVE / SEARCH_BELOW）。
constexpr float kAutoMoveHalf = 125.0f;
constexpr float kAutoMoveLongHalf = 275.0f;
constexpr float kAutoMoveAbove = 50.0f;
constexpr float kAutoMoveBelow = 10.0f;
// 095 CVecCtrlPet：宠物与主人距离过远（跟不上，如主人跳下高台/
// 传送门瞬移）时拉回主人身边，并在旧位置播 warp 特效掩饰跳变。
constexpr float kWarpDistX = 300.0f;  // 095 rcOut: ±300 / ±200
constexpr float kWarpDistY = 200.0f;
// 主人离脚下地面不超过这个距离才允许拉回（maplegd WARP_GROUND=50）。
// 主人在空中时拉回会把宠物放到半空，宠物随即下坠，再触发拉回形成循环。
constexpr float kWarpGround = 50.0f;

// 一次性宠物动作（喂食/命令的表情、待机随机动作）播放中：动作结束前宠物
// 原地不动，不跟随主人，也不去追掉落物。
bool IsPlayingOneShotAction(const GamePet& pet) {
  return pet.action_end != 0 && Window::dt_now_ < pet.action_end;
}

bool IsFrameKey(const std::u16string& key) {
  return !key.empty() && std::ranges::all_of(key, [](char16_t c) {
    return c >= u'0' && c <= u'9';
  });
}

std::vector<std::u16string> LoadFrameKeys(wz::Node* action) {
  std::vector<std::u16string> keys;
  if (action == nullptr || action->get_children() == nullptr) {
    return keys;
  }
  for (const auto& [key, value] : *action->get_children()) {
    if (!value.empty() && value[0] != nullptr && IsFrameKey(key)) {
      keys.push_back(key);
    }
  }
  std::ranges::sort(keys, [](const std::u16string& a, const std::u16string& b) {
    return std::stoul(std::string{a.begin(), a.end()}) <
           std::stoul(std::string{b.begin(), b.end()});
  });
  return keys;
}

uint32_t FrameNumber(const std::u16string& key) {
  return static_cast<uint32_t>(std::stoul(std::string{key.begin(), key.end()}));
}

uint32_t FirstFrameIndex(wz::Node* action) {
  auto keys = LoadFrameKeys(action);
  return keys.empty() ? 0 : FrameNumber(keys.front());
}

uint32_t FrameDelay(wz::Node* action, const std::u16string& key) {
  auto* frame = action == nullptr ? nullptr : action->get_child(key);
  if (frame == nullptr) {
    return 100;
  }
  auto* delay = frame->get_child(u"delay");
  if (delay == nullptr && frame->type == wz::Type::UOL) {
    if (auto* real = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
        real != nullptr) {
      delay = real->get_child(u"delay");
    }
  }
  if (delay == nullptr || delay->type != wz::Type::Int) {
    return 100;
  }
  return static_cast<uint32_t>(
      static_cast<wz::Property<int32_t>*>(delay)->get());
}

wz::Node* LoadActionNode(const GamePet& pet, const std::u16string& action) {
  auto* pet_node = PetGameInstance::LoadPetNode(pet.id);
  if (pet_node == nullptr) {
    return nullptr;
  }
  return pet_node->get_child(action);
}

// 按优先级取第一个有帧的动作名。
std::u16string PickAction(const GamePet& pet,
                          std::initializer_list<const char16_t*> names) {
  for (const auto* name : names) {
    auto* node = LoadActionNode(pet, name);
    if (node != nullptr && !LoadFrameKeys(node).empty()) {
      return name;
    }
  }
  return u"";
}

void EnterAction(GamePet& pet, const std::u16string& action, bool loop) {
  auto* node = LoadActionNode(pet, action);
  // 循环动作已经在播就不要重来：以前用 ani_index != 0 判断，而 move 的
  // 第一帧索引正好是 0，导致每帧都重置 ani_time，走路动画卡在第一帧。
  if (loop && pet.action == action) {
    return;
  }
  pet.action = action;
  pet.ani_index = FirstFrameIndex(node);
  pet.ani_time = 0;
  if (loop) {
    pet.action_end = 0;
  } else {
    uint32_t cycle = 0;
    for (const auto& key : LoadFrameKeys(node)) {
      cycle += FrameDelay(node, key);
    }
    pet.action_end = Window::dt_now_ + std::max<uint32_t>(cycle, 100);
  }
}

// 095 RandomAction：站立一段时间后随机播一个 idle 小动作，播完自动回 stand。
// 饥饿（fullness < 30）时 RunStateMachine 会在站 1 秒后一直循环 hungry，
// 不会走到这里；这里只负责吃饱后的随机 idle。
bool RandomIdleAction(GamePet& pet) {
  static constexpr std::u16string_view kIdleActions[] = {
      u"rest0", u"rest1", u"nap",   u"tedious", u"stretch",
      u"slang", u"chat",  u"angry", u"cry",     u"food",
  };
  std::uniform_int_distribution<int> chance(0, 99);
  if (chance(RandomGameInstance::gen_) >= 35) {
    return false;
  }
  std::vector<std::u16string> candidates;
  for (auto name : kIdleActions) {
    std::u16string action{name};
    auto* node = LoadActionNode(pet, action);
    if (node != nullptr && !LoadFrameKeys(node).empty()) {
      candidates.push_back(std::move(action));
    }
  }
  if (candidates.empty()) {
    return false;
  }
  std::uniform_int_distribution<size_t> pick(0, candidates.size() - 1);
  EnterAction(pet, candidates[pick(RandomGameInstance::gen_)], false);
  return true;
}

// 从 [x] 处向下最多 [max_drop] 找最近一块可站立的地面（有斜率的 foothold，
// 竖直墙不算）；找不到返回 nullopt。
std::optional<Physic::IntersectPos> FindGroundBelow(float x, float from_y,
                                                    float max_drop) {
  auto& fhs = FootholdGameInstance::data_;
  if (fhs.empty()) {
    return std::nullopt;
  }
  const SDL_FPoint from{x, from_y - 4.0f};
  const SDL_FPoint to{x, from_y + max_drop};
  auto inter = Physic::FallIntersectPos(from, to, fhs);
  for (const auto& [y, hit] : inter) {
    if (hit.fh.k.has_value()) {
      return hit;
    }
  }
  return std::nullopt;
}

// 主人站在地面（或离脚下地面不超过 kWarpGround）时才允许把宠物拉回。
bool OwnerNearGround(const GameCharacter& owner, bool is_self) {
  // 挂在绳/梯上时 self_fh_ 可能还是上绳前的那块 foothold，不能当脚下地面。
  if (is_self && CharacterLogicSystem::self_lr_ == 0) {
    const int32_t fh = CharacterLogicSystem::self_fh_;
    if (fh != 0 && FootholdGameInstance::data_.contains(fh)) {
      return true;
    }
  }
  return FindGroundBelow(owner.pos.x, owner.pos.y, kWarpGround).has_value();
}

// 商城预览台（PetLogicSystem::RunFollowOne）：坐标是合成坐标，不往服务端
// 广播宠物位置 / warp —— 同图玩家会看到宠物瞬移到舞台坐标。
bool g_preview_scene = false;

// 095 CPet::ShowEffect(2)：在 [old_pos] 处播一次 Effect/PetEff.img/
// <7位宠物id>/warp（一串星星的消散动画）。特效坐标是相对 pet.pos（新位置）
// 的偏移，所以调用前必须已经把新位置写进 pet.pos。
void PushWarpEffect(GamePet& pet, SDL_FPoint old_pos) {
  auto key = PetGameInstance::LoadPetImageKey(pet.id);
  if (key.empty()) {
    return;
  }
  auto path = u"PetEff.img/" + key + u"/warp";
  // 找不到节点时 effect_->find 返回 nullptr，判空避免后续解引用。
  if (WzResource::effect_->find(path) == nullptr) {
    return;
  }
  GameEffect e{};
  e.id = path;
  e.type = GameEffect::EffectType::kEffect;
  e.lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect);
  e.pos = SDL_FPoint{old_pos.x - pet.pos.x, old_pos.y - pet.pos.y - 10.0f};
  e.z = false;
  e.flip = pet.flip;
  e.delay = 0;
  pet.effect.push_back(std::move(e));
}

// 095 CPet::ShowEffect(2)：跟丢拉回时在旧位置播 warp，随后宠物瞬移到主人
// 身边落地。数据包没有该宠物的 warp 贴图时只瞬移不播特效。
// 只有模拟自己的宠物（broadcast=true）时才把 warp 广播给同地图其他玩家
//（远端在旧位置播同款特效）；旁观者客户端模拟远端宠物时只做本地拉回，
// 因为服务端会把发送者当成宠物主人，广播出去会把特效记到错误的人/宠物上。
// 商城预览台是合成坐标，同样不广播。
void WarpToOwner(GamePet& pet, const GameCharacter& owner, bool broadcast) {
  const SDL_FPoint old_pos = pet.pos;
  pet.hspeed = 0.0f;
  pet.vspeed = 0.0f;
  pet.following = false;
  // 落点直接取主人当前脚下的 foothold（maplegd _warp：place 到主人坐标和
  // 主人的 foothold）。不要再把宠物放到“身后 34px”那个点再用射线找地面：
  // 那个点在平台边缘/台阶处常常悬空，宠物会下坠→拉回→再下坠形成循环。
  bool landed = false;
  if (broadcast && CharacterLogicSystem::self_lr_ == 0) {
    const int32_t owner_fh = CharacterLogicSystem::self_fh_;
    auto it = owner_fh == 0 ? FootholdGameInstance::data_.end()
                            : FootholdGameInstance::data_.find(owner_fh);
    if (owner_fh != 0 && it != FootholdGameInstance::data_.end()) {
      pet.pos = owner.pos;
      pet.fh = owner_fh;
      pet.page = it->second.page;
      landed = true;
    }
  }
  if (!landed) {
    if (auto hit = FindGroundBelow(owner.pos.x, owner.pos.y, kWarpGround);
        hit.has_value()) {
      pet.pos = hit->pos;
      pet.fh = hit->fh.id;
      pet.page = hit->fh.page;
      landed = true;
    }
  }
  if (!landed) {
    // 主人不在地面附近（比如在上绳/空中）：只把宠物放到主人身边，交给后续的
    // 挂背/下落逻辑，不强行找一块可能很远的地面。
    pet.pos = owner.pos;
    pet.pos.x += owner.flip == 1 ? -34.0f : 34.0f;
    pet.fh = 0;
    pet.page = owner.page;
  }
  pet.fall = !landed;
  PushWarpEffect(pet, old_pos);
  // 广播 warp：action="warp"，x/y = 旧位置（远端在旧位置播特效）。
  // 旁观者模拟远端宠物、商城预览台（合成坐标）都不广播。
  if (broadcast && !g_preview_scene) {
    fbs::ClientCharacterPetActionT packet;
    packet.map_id = SceneSystemInstance::map_id_;
    packet.action = "warp";
    packet.x = old_pos.x;
    packet.y = old_pos.y;
    ClientRequest::SendToHost(packet);
  }
}

// 商城预览台的地图边界（见 PetLogicSystem::SetPreviewBorder）。只有在
// RunFollowOne 期间生效，地图里一律走 m_border。
std::optional<SDL_FRect> g_preview_border;

std::optional<SDL_FRect> LoadBorder() {
  if (g_preview_scene) {
    return g_preview_border;
  }
  auto map_id = SceneSystemInstance::map_id_;
  auto border = MapInfoGameInstance::LoadMrBorder(map_id);
  if (border.w <= border.x) {
    return std::nullopt;
  }
  return border;
}

// maplegd PhysicalSpace.floor_below(x, y)：([at.x], [at.y]) 正下方（含该高度）
// 最近的一段可站地形；只认 x1 < x2 的地面（墙/天花板 x2 < x1 不算），同高取
// id 小的那条。掉落物的落点是地面点，用它查出"这件掉落物踩在哪块地形上"。
const GameFoothold* FindFloorBelow(SDL_FPoint at) {
  const GameFoothold* best = nullptr;
  float best_y = 0.0f;
  for (const auto& fh : FootholdGameInstance::data_ | std::views::values) {
    if (fh.x1 >= fh.x2) {
      continue;
    }
    if (at.x < static_cast<float>(fh.x1) || at.x > static_cast<float>(fh.x2)) {
      continue;
    }
    const float y = fh.k.has_value()
                        ? fh.k.value() * at.x + fh.intercept.value()
                        : static_cast<float>(fh.y1);
    if (y < at.y) {
      continue;  // 在查询点上方
    }
    if (best == nullptr || y < best_y ||
        (y == best_y && fh.id < best->id)) {
      best = &fh;
      best_y = y;
    }
  }
  return best;
}

// Auto Move（技能位 0x4，maplegd PetClient._pick_drop_target）：在宠物附近找一件
// 它自己能捡的掉落物，把 drop_x 设成它的 x，RunFollow 就会先走过去。
// 搜索框用 longRange 的 275 / 普通 125，纵向 -50..+10（maplegd 口径）；
// 只考虑与宠物脚下**同一 foothold group**（collision group = WZ
// foothold/<layer>/<group>/<id> 的中间那一级，GameFoothold::zmass）上的掉落物，
// 与 maplegd pet_client.gd:874-877 的 `under.group != foothold.group` 一致。
void FindDropTarget(GamePet& pet) {
  pet.drop_x = std::numeric_limits<float>::quiet_NaN();
  if (pet.hang_back || pet.fh == 0 || pet.fall) {
    return;
  }
  // Item Pouch 总开关关掉时整只宠物什么都不捡（连走位也不做）。
  if (!PetGameInstance::ItemPouch()) {
    return;
  }
  const auto ability = PetGameInstance::LoadPetAbility(pet);
  if ((ability & PetGameInstance::kAbilitySweepForDrop) == 0) {
    return;
  }
  const bool allow_item =
      (ability & PetGameInstance::kAbilityPickupItem) != 0 &&
      (ability & PetGameInstance::kAbilityIgnoreItems) == 0;
  const bool allow_meso = (ability & PetGameInstance::kAbilityPickupMeso) != 0;
  if (!allow_item && !allow_meso) {
    return;
  }
  const float half = (ability & PetGameInstance::kAbilityLongRange) != 0
                         ? kAutoMoveLongHalf
                         : kAutoMoveHalf;
  auto fh_it = FootholdGameInstance::data_.find(pet.fh);
  if (fh_it == FootholdGameInstance::data_.end()) {
    return;
  }
  const auto& fh = fh_it->second;
  const uint32_t group = fh.zmass;
  float best = std::numeric_limits<float>::infinity();
  for (auto& drop : DropGameInstance::data_ | std::views::values) {
    // 玩家扔出来的物品留给玩家手动捡，宠物不主动去捡。
    if (drop.type != GameDrop::DropEnum::kLand || drop.local_fade ||
        drop.from_character) {
      continue;
    }
    const bool is_meso = drop.data->id == u"00000000";
    if (is_meso ? !allow_meso : !allow_item) {
      continue;
    }
    if (!is_meso && ItemGameInstance::IsTradeBlockItem(drop.data->id)) {
      continue;
    }
    if (PackageGameInstance::LoadEmptyIndex(drop.data).empty()) {
      continue;
    }
    const float dx = drop.goal.x - pet.pos.x;
    const float dy = drop.goal.y - pet.pos.y;
    if (std::abs(dx) > half || dy < -kAutoMoveAbove || dy > kAutoMoveBelow ||
        std::abs(dx) >= best) {
      continue;
    }
    // 同一 collision group 才走：maplegd 查掉落物正下方的地形，group 不同就
    // 不去（会走下平台 / 走到够不到的隔层）。查询点抬高 1px 与 maplegd
    // find_foothold_below(at.x, at.y - 1) 一致。
    const GameFoothold* under =
        FindFloorBelow(SDL_FPoint{drop.goal.x, drop.goal.y - 1.0f});
    if (under == nullptr || under->zmass != group) {
      continue;
    }
    best = std::abs(dx);
    pet.drop_x = drop.goal.x;
  }
}

}  // namespace

// 095：远距离宠物（info/longRange）的起步距离更远。
float FollowStartDist(const GamePet& pet) {
  const auto ability = PetGameInstance::LoadPetAbility(pet);
  return (ability & PetGameInstance::kAbilityLongRange) != 0
             ? kFollowStartLong
             : kFollowStart;
}

// 跟随速度系数：离得远全速，接近停止距离时减速，避免冲过头再急停。
float FollowSpeedScale(const GamePet& pet, float dx) {
  const float start = FollowStartDist(pet);
  const float stop = start * 0.5f;
  const float dist = std::abs(dx);
  if (dist >= start) {
    return 1.0f;
  }
  const float t = (dist - stop) / std::max(1.0f, start - stop);
  return 0.45f + 0.55f * std::clamp(t, 0.0f, 1.0f);
}

// 095 CVecCtrlPet 的跟随开关 + 滞回：超过起步距离开始追，走到停止距离
// 的一半以内才停，避免在阈值上逐帧抖动。
void UpdateFollowing(GamePet& pet, float dx) {
  const float start = FollowStartDist(pet);
  const float stop = start * 0.5f;
  const float dist = std::abs(dx);
  if (pet.following) {
    if (dist <= stop) {
      pet.following = false;
    }
  } else if (dist >= start) {
    pet.following = true;
  }
}

// 095 CVecCtrlPet::WorkUpdateActive 里贴身时的分离输入：宠物和主人重叠时
// 朝主人朝向的反方向（身后）挪开，避免挂绳/拉回后一直贴在一起。
float SeparateSpeed(const GameCharacter& owner, const GamePet& pet, float dx) {
  constexpr float kBehind = 34.0f;   // 目标：站在主人身后 34px
  constexpr float kTooClose = 60.0f;  // 只在贴身范围内生效
  constexpr float kDead = 6.0f;
  if (std::abs(dx) >= kTooClose) {
    return 0.0f;
  }
  float desired = owner.flip == 1 ? kBehind : -kBehind;
  // 身后位置落到主人当前平台之外时把它收在平台内侧，否则宠物会自己从平台
  // 边缘走下去，下坠后又被拉回，形成同样的循环。（只在同一块 foothold 上时
  // 生效，避免把下方平台上的宠物拽向边缘。）
  if (pet.fh != 0 && pet.fh == CharacterLogicSystem::self_fh_) {
    const auto& fhs = FootholdGameInstance::data_;
    if (auto it = fhs.find(pet.fh); it != fhs.end()) {
      const auto& fh = it->second;
      const float left = static_cast<float>(std::min(fh.x1, fh.x2));
      const float right = static_cast<float>(std::max(fh.x1, fh.x2));
      const float margin = std::min(30.0f, (right - left) * 0.5f);
      const float desired_x =
          std::clamp(owner.pos.x - desired, left + margin, right - margin);
      desired = owner.pos.x - desired_x;
    }
  }
  const float gap = desired - dx;   // >0 需要往左挪（dx 变大）
  if (std::abs(gap) <= kDead) {
    return 0.0f;
  }
  const float speed = std::max(
      CharacterStatGameInstance::GetHspeedMax() * kFollowSpeedScale, 150.0f);
  return (gap > 0.0f ? -1.0f : 1.0f) * speed * 0.45f;
}

// 其他玩家的宠物：按主人客户端上报、服务器转发的 MovePath 逐帧回放。
// 和 CharacterLogicSystem::RunOthersMv 同一套算法：结转剩余帧时间、
// 60ms 起播缓冲、120ms 积压追帧、Hermite 端点速度；time=0 是状态元素，
// 不占时间、立即应用动作/ani_index/flip。
void PetLogicSystem::RunOthersMv(GamePet& pet) {
  constexpr double kMaxMoveBacklogMs = 120.0;
  constexpr uint32_t kMoveCatchUpMs = 80;
  constexpr double kMoveBufferMs = 60.0;
  auto& mvs = pet.mvs;

  auto apply_move_state = [&pet](const PetMoveSegment& mv) {
    pet.flip = mv.flip;
    pet.fall = false;
    if (mv.action.empty() || pet.action == mv.action) {
      return;
    }
    pet.action = mv.action;
    pet.ani_index = mv.action_index;
    pet.ani_time = 0;
  };
  auto drain_state_events = [&]() {
    while (!mvs.empty() && mvs.front().time == 0) {
      const auto& mv = mvs.front();
      pet.pos = {mv.x2, mv.y2};
      pet.page = mv.page;
      apply_move_state(mv);
      pet.move_elapsed_ms = 0.0;
      pet.move_vx = mv.vx;
      pet.move_vy = mv.vy;
      mvs.erase(mvs.begin());
    }
  };

  if (!mvs.empty()) {
    double backlog_ms = 0.0;
    for (size_t i = 0; i < mvs.size(); ++i) {
      double remain_ms = static_cast<double>(mvs[i].time);
      if (i == 0) {
        remain_ms -= pet.move_elapsed_ms;
      }
      backlog_ms += std::max(remain_ms, 0.0);
    }
    if (backlog_ms > kMaxMoveBacklogMs) {
      auto first_state = mvs.front();
      const auto latest = mvs.back();
      mvs.clear();
      pet.move_elapsed_ms = 0.0;
      if (pet.pos.x != latest.x2 || pet.pos.y != latest.y2) {
        PetMoveSegment catch_up;
        catch_up.x1 = pet.pos.x;
        catch_up.y1 = pet.pos.y;
        catch_up.x2 = latest.x2;
        catch_up.y2 = latest.y2;
        catch_up.time = kMoveCatchUpMs;
        catch_up.page = latest.page;
        catch_up.action = std::move(first_state.action);
        catch_up.action_index = first_state.action_index;
        catch_up.flip = first_state.flip;
        catch_up.vx = latest.vx;
        catch_up.vy = latest.vy;
        mvs.push_back(std::move(catch_up));
      } else {
        pet.page = latest.page;
      }
      PetMoveSegment tail;
      tail.x1 = latest.x2;
      tail.y1 = latest.y2;
      tail.x2 = latest.x2;
      tail.y2 = latest.y2;
      tail.time = 0;
      tail.page = latest.page;
      tail.action = latest.action;
      tail.action_index = latest.action_index;
      tail.flip = latest.flip;
      tail.vx = latest.vx;
      tail.vy = latest.vy;
      mvs.push_back(std::move(tail));
    }
  }

  drain_state_events();

  if (mvs.empty()) {
    pet.move_elapsed_ms = 0.0;
    pet.move_wait_ms = 0.0;
    pet.move_started = false;
    return;
  }

  if (!pet.move_started) {
    double buffered_ms = 0.0;
    for (const auto& queued : mvs) {
      buffered_ms += static_cast<double>(queued.time);
    }
    pet.move_wait_ms +=
        static_cast<double>(std::max(Window::delta_time_, 0));
    if (buffered_ms >= kMoveBufferMs || pet.move_wait_ms >= kMoveBufferMs) {
      pet.move_started = true;
      pet.move_wait_ms = 0.0;
    }
  }

  if (pet.move_started) {
    double budget_ms =
        static_cast<double>(std::max(Window::delta_time_, 0));
    while (budget_ms > 0.0 && !mvs.empty()) {
      auto& mv = mvs.front();
      if (mv.time == 0) {
        pet.pos = {mv.x2, mv.y2};
        pet.page = mv.page;
        apply_move_state(mv);
        pet.move_elapsed_ms = 0.0;
        pet.move_vx = mv.vx;
        pet.move_vy = mv.vy;
        mvs.erase(mvs.begin());
        continue;
      }
      if (pet.move_elapsed_ms == 0.0) {
        apply_move_state(mv);
        mv.x1 = pet.pos.x;
        mv.y1 = pet.pos.y;
      }
      const double duration_ms = static_cast<double>(mv.time);
      const double remain_ms = duration_ms - pet.move_elapsed_ms;
      if (remain_ms <= 0.0) {
        pet.pos = {mv.x2, mv.y2};
        pet.page = mv.page;
        pet.move_elapsed_ms = 0.0;
        pet.move_vx = mv.vx;
        pet.move_vy = mv.vy;
        mvs.erase(mvs.begin());
        continue;
      }
      if (budget_ms < remain_ms) {
        pet.move_elapsed_ms += budget_ms;
        const float t =
            static_cast<float>(pet.move_elapsed_ms / duration_ms);
        const float t2 = t * t;
        const float t3 = t2 * t;
        const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
        const float h10 = t3 - 2.0f * t2 + t;
        const float h01 = -2.0f * t3 + 3.0f * t2;
        const float h11 = t3 - t2;
        const float duration_s = static_cast<float>(duration_ms / 1000.0);
        pet.pos.x = h00 * mv.x1 + h10 * pet.move_vx * duration_s +
                    h01 * mv.x2 + h11 * mv.vx * duration_s;
        pet.pos.y = h00 * mv.y1 + h10 * pet.move_vy * duration_s +
                    h01 * mv.y2 + h11 * mv.vy * duration_s;
        pet.page = mv.page;
        budget_ms = 0.0;
      } else {
        budget_ms -= remain_ms;
        pet.pos = {mv.x2, mv.y2};
        pet.page = mv.page;
        pet.move_elapsed_ms = 0.0;
        pet.move_vx = mv.vx;
        pet.move_vy = mv.vy;
        mvs.erase(mvs.begin());
        drain_state_events();
      }
    }
    drain_state_events();
  }

  if (mvs.empty()) {
    pet.move_elapsed_ms = 0.0;
    pet.move_wait_ms = 0.0;
    pet.move_started = false;
  }
}

void PetLogicSystem::RunAnimate(GamePet& pet) {
  auto* action_node = LoadActionNode(pet, pet.action);
  auto keys = LoadFrameKeys(action_node);
  if (keys.empty()) {
    return;
  }

  auto current_key = std::to_string(pet.ani_index);
  auto it = std::ranges::find(
      keys, std::u16string{current_key.begin(), current_key.end()});
  if (it == keys.end()) {
    pet.ani_index = FirstFrameIndex(action_node);
    it = keys.begin();
  }

  pet.ani_time += Window::delta_time_;
  if (pet.ani_time < FrameDelay(action_node, *it)) {
    return;
  }
  pet.ani_time = 0;
  ++it;
  if (it == keys.end()) {
    pet.ani_index = FirstFrameIndex(action_node);
    return;
  }
  pet.ani_index = FrameNumber(*it);
}

// 商城预览台里的一只宠物：和地图 Run() 里"对自己的宠物"那一段完全一致
// （RunFollow 的跟随物理 / 起跳 / 挂背 / 跟丢拉回 warp 都照跑），只少两步
// 和掉落物相关的 —— 商城里本来就没有掉落物，跑了反而会追着地图残留的
// 掉落物跑到舞台外面去。
void PetLogicSystem::RunFollowOne(GamePet& pet) {
  auto& self = CharacterGameInstance::self_;
  if (self.tomb.has_value()) {
    return;  // 主人死亡时不跟随（同 Run()）
  }
  // 预览台是合成坐标，WarpToOwner 不要往服务端广播。
  g_preview_scene = true;
  RunFollow(pet, self, true);
  g_preview_scene = false;
  RunStateMachine(pet, self);
  RunAnimate(pet);
  // 宠物特效（上背 / 跟丢拉回推的 PetEff warp）必须自己推进：
  // 地图里是 EffectLogicSystem::Run() 在做，而商城的逻辑系统列表里没有它，
  // 不推的话特效会永远停在第一帧、也永远不会被 erase。
  EffectLogicSystem::RunAnimate(pet.effect);
}

void PetLogicSystem::RunFollow(GamePet& pet, const GameCharacter& owner,
                               bool is_self) {
  const float delta_time = Window::delta_time_ / 1000.0f;
  const bool acting = IsPlayingOneShotAction(pet);

  // 095 CVecCtrlPet 跟丢拉回：距离过远时瞬移到主人身边并播 warp。
  // 挂背（上绳）不算跟丢；只在正常跟随阶段检测。
  if (!pet.hang_back && OwnerNearGround(owner, is_self) &&
      (std::abs(pet.pos.x - owner.pos.x) > kWarpDistX ||
       std::abs(pet.pos.y - owner.pos.y) > kWarpDistY)) {
    WarpToOwner(pet, owner, is_self);
    return;
  }

  // 095 HangOnBack：主人爬上绳子/梯子时，宠物挂在主人背上，跟着一起升降。
  const bool owner_on_rope =
      is_self ? (CharacterLogicSystem::self_lr_ != 0)
              : (owner.action == u"ladder" || owner.action == u"rope");
  if (owner_on_rope) {
    const bool was_hanging = pet.hang_back;
    const SDL_FPoint old_pos = pet.pos;
    pet.hang_back = true;
    pet.fall = false;
    pet.fh = 0;
    pet.hspeed = 0.0f;
    pet.vspeed = 0.0f;
    pet.flip = owner.flip == 1;
    // 挂背上就不追掉落物了（Auto Move 目标作废）。
    pet.drop_x = std::numeric_limits<float>::quiet_NaN();
    // 095 HangOnBack：宠物图层 origin 直接对齐主人的 body origin（同一个
    // 角色锚点）。WZ 里 hang 帧的 origin 是 (13,60)、stand0 只有 (19,39)，
    // 也就是说换算到我们「pet.pos = 脚下锚点」的坐标系里，pos 直接用
    // 主人坐标即可，60 的 origin 会把贴图抬到背上。
    pet.pos = owner.pos;
    // 多图层地图：和主人同页，否则会被本页的物件/前景盖住（看起来消失）。
    pet.page = owner.page;
    // 上背是一次瞬移（从地面直接贴到背上），在旧位置播一次 warp 特效
    // 掩掉跳变（095 CPet::ShowEffect(2)，和跟丢拉回同一个特效）。
    // 只在「刚上背」那一帧播，一直挂着不重复。
    if (!was_hanging) {
      PushWarpEffect(pet, old_pos);
    }
    return;
  }
  if (pet.hang_back) {
    // 人物离开绳子：宠物立刻跟着一起动作（不再延迟 200ms，和人物同时跳）。
    pet.hang_back = false;
    pet.page = owner.page;
    pet.fall = false;
    pet.fh = 0;
    pet.hspeed = 0.0f;
    pet.vspeed = 0.0f;

    const auto& input = CharacterLogicSystem::character_action_input_;
    const int jump_dir = input.contains("left")    ? -1
                         : input.contains("right") ? 1
                         : (owner.flip == 1 ? 1 : -1);
    const bool owner_air =
        owner.action == u"jump" || owner.action == u"fly" ||
        owner.action == u"fall" ||
        (is_self && CharacterLogicSystem::self_fh_ == 0);
    if (owner_air) {
      // 095 m_bJumpNext：和人物同时蹬离绳子，带向上的初速 + 人物方向初速。
      pet.fall = true;
      pet.vspeed = kJumpSpeed;
      pet.hspeed = static_cast<float>(jump_dir) *
                   std::max(CharacterStatGameInstance::GetHspeedMax(), 100.0f);
      pet.flip = jump_dir > 0;
      return;
    }
    // 人物已经踩到平台上：直接贴到身后的落脚点。
    pet.pos = owner.pos;
    pet.pos.x = owner.pos.x + (owner.flip == 1 ? -34.0f : 34.0f);
    if (is_self) {
      pet.fh = CharacterLogicSystem::self_fh_;
    }
    pet.fall = pet.fh == 0;
    pet.following = false;
    return;
  }

  // 095：目标点 = 主人 x；超过阈值才起步，速度用主人的移动速度。
  // 起步/停止用滞回，否则在阈值附近会一帧 move 一帧 stand，看起来抽搐。
  // Auto Move（技能位 0x4）有掉落物目标时，目标点换成那件掉落物。
  const bool chasing_drop = !acting && !std::isnan(pet.drop_x);
  const float target_x = chasing_drop ? pet.drop_x : owner.pos.x;
  const float dx = target_x - pet.pos.x;
  // 走到掉落物上方就停下来并清掉目标，交回给正常跟随。
  if (chasing_drop && std::abs(dx) <= 6.0f) {
    pet.drop_x = std::numeric_limits<float>::quiet_NaN();
  }
  // 主人在上方且水平距离不远才跳（否则主人在够不到的高台上时宠物会原地弹）。
  const bool owner_above =
      owner.pos.y < pet.pos.y - kJumpHeight &&
      std::abs(owner.pos.x - pet.pos.x) < 120.0f;
  const float follow_speed = std::max(
      CharacterStatGameInstance::GetHspeedMax() * kFollowSpeedScale, 150.0f);

  if (chasing_drop) {
    // maplegd PetClient._pick_drop_target / PetMovementController：Auto Move
    // 时直接朝掉落物走到脚下（drop_x 由 FindDropTarget 设），不能用跟随
    // 主人的滞回（原本在 40/85px 就停下，永远进不了 25/75px 的拾取框）。
    pet.following = std::abs(dx) > 6.0f;
  } else {
    UpdateFollowing(pet, dx);
  }
  float hspeed = 0.0f;
  if (!acting) {
    if (pet.following) {
      const float speed = follow_speed * FollowSpeedScale(pet, dx);
      hspeed = dx > 0.0f ? speed : -speed;
      pet.flip = dx > 0.0f;
    } else if (!chasing_drop) {
      // 贴在一起时往主人身后退开（095 的 SetInput 分离）。追掉落物时不做这个，
      // 否则会一边走向掉落物一边被"退到身后"的输入拉回去。
      hspeed = SeparateSpeed(owner, pet, dx);
      if (hspeed != 0.0f) {
        pet.flip = hspeed > 0.0f;
      }
    }
  }

  auto border = LoadBorder();

  // 空中：主人在上方时用跳跃追上，其余时间保持重力下落。
  if (pet.fh == 0 || pet.fall) {
    // 095 CVecCtrl 空中：保留起跳时的水平初速度（跳离绳子/跳台阶），
    // 输入只做很弱的修正（CUserLocal::RunFall 的 0.1 px/ms² 量级），
    // 之前每帧直接把 hspeed 覆盖成跟随速度，起跳的横向速度会被瞬间清掉。
    const float air_input =
        acting ? 0.0f
               : (hspeed > 0.0f ? 1.0f : (hspeed < 0.0f ? -1.0f : 0.0f));
    pet.hspeed += air_input * 0.1f * Window::delta_time_;
    const float air_max = std::max(
        CharacterStatGameInstance::GetHspeedMax() * kFollowSpeedScale, 150.0f);
    pet.hspeed = std::clamp(pet.hspeed, -air_max, air_max);
    pet.vspeed += kGravity * delta_time;
    auto& fhs = FootholdGameInstance::data_;
    const bool airborne =
        Physic::Fall(pet.pos, delta_time, pet.hspeed, pet.vspeed, -2000.0f,
                     2000.0f, border, true, true, pet.fh, pet.page, fhs);
    pet.fall = airborne;
    if (!airborne) {
      pet.vspeed = 0.0f;
      return;
    }
    // 掉出地图底边（例如主人从绳子上跳下去）：拉回主人身边，
    // 旧位置播 warp（095 ShowEffect(2)）。
    if (border.has_value() && pet.pos.y > border->h) {
      WarpToOwner(pet, owner, is_self);
    }
    return;
  }

  // 地面：主人跳上更高的台阶时宠物也跳一下（带冷却，避免连续弹跳）。
  if (!acting && owner_above && Window::dt_now_ >= pet.next_jump) {
    pet.fall = true;
    pet.vspeed = kJumpSpeed;
    pet.fh = 0;
    pet.next_jump = Window::dt_now_ + 800;
    return;
  }

  auto& fhs = FootholdGameInstance::data_;
  if (!fhs.contains(pet.fh)) {
    pet.fh = 0;
    pet.fall = true;
    return;
  }
  pet.hspeed = hspeed;
  pet.hforce =
      hspeed > 0.0f ? kMoveForce : (hspeed < 0.0f ? -kMoveForce : 0.0f);
  const bool walking =
      Physic::Walk(pet.pos, delta_time, pet.hspeed, pet.vspeed, pet.hforce,
                   -kMaxSpeed, kMaxSpeed, kFriction, true, pet.fh, border, fhs);
  if (!walking) {
    // 走到边缘掉下去，交给下落分支处理。
    pet.fall = true;
  }
}

void PetLogicSystem::RunPick(GamePet& pet) {
  if (Window::dt_now_ < pet.next_pick) {
    return;
  }
  // 空中不捡东西（095 里宠物在落地后才拾取）；挂在主人背上、或饿到 0 时也不捡。
  if (pet.hang_back || pet.fh == 0 || pet.fall || pet.fullness == 0) {
    return;
  }
  // Item Pouch 总开关（maplegd PetClient.item_pouch）：关掉后整只宠物什么都不捡。
  if (!PetGameInstance::ItemPouch()) {
    return;
  }
  // 095 CDropPool::TryPickUpDropByPet：金币要 pickupMeso，道具要 pickupItem 且
  // 不在 ignoreItems；longRange 扩大范围，sweepForDrop 缩短节流。
  const auto ability = PetGameInstance::LoadPetAbility(pet);
  const bool allow_item =
      (ability & PetGameInstance::kAbilityPickupItem) != 0 &&
      (ability & PetGameInstance::kAbilityIgnoreItems) == 0;
  const bool allow_meso = (ability & PetGameInstance::kAbilityPickupMeso) != 0;
  if (!allow_item && !allow_meso) {
    return;
  }
  // 捡取框：095 CDropPool::TryPickUpDropByPet 的 x±25 / y-50..y+10；
  // 有 Expanded Auto Move（maplegd SKILL_LONG_RANGE / 095 info/longRange）时
  // 扩到 75 / 90 / 30。
  const bool long_range =
      (ability & PetGameInstance::kAbilityLongRange) != 0;
  const float range_x = long_range ? 75.0f : kPickRangeX;
  const float range_up = long_range ? 90.0f : kPickRangeYUp;
  const float range_down = long_range ? 30.0f : kPickRangeYDown;
  // Auto Move（maplegd SKILL_DROP_SWEEP）会让宠物先走位过去（FindDropTarget /
  // RunFollow），这里顺带把捡取节流缩短。
  const uint64_t cooldown = (ability & PetGameInstance::kAbilitySweepForDrop) != 0
                                ? 80
                                : kPickCooldown;
  for (auto& drop : DropGameInstance::data_ | std::views::values) {
    // Client-side effect drops (a discarded deco item) do not exist on the
    // server, so a pick request for them would only bounce back.
    // 玩家扔出来的物品留给玩家手动捡，宠物不主动去捡。
    if (drop.type != GameDrop::DropEnum::kLand || drop.local_fade ||
        drop.from_character) {
      continue;
    }
    const bool is_meso = drop.data->id == u"00000000";
    if (is_meso ? !allow_meso : !allow_item) {
      continue;
    }
    // 095 TryPickUpDropByPet 的保护判定（本地无 pickupBlock 数据，
    // 按 quest 标记拦截）：任务道具宠物不捡，由主人自己拾取。
    if (!is_meso && ItemGameInstance::IsTradeBlockItem(drop.data->id)) {
      continue;
    }
    if (PackageGameInstance::LoadEmptyIndex(drop.data).empty()) {
      continue;
    }
    const float dx = drop.goal.x - pet.pos.x;
    const float dy = drop.goal.y - pet.pos.y;
    if (std::abs(dx) > range_x || dy < -range_up || dy > range_down) {
      continue;
    }
    pet.next_pick = Window::dt_now_ + cooldown;
    fbs::ClientCharacterPickT pick;
    pick.map_id = SceneSystemInstance::map_id_;
    pick.random_id = drop.random_id;
    pick.pet_index = pet.index;
    // 请求号：服务端按 (random_id, 发起者) 去重，宠物重复请求同一件时
    // 补回来的是同一份成功回执，不会被当成"已经被捡走"。
    pick.request_id = ClientRequest::NextRequestId();
    ClientRequest::SendToHost(pick);
    return;
  }
  pet.next_pick = Window::dt_now_ + 40;
}

void PetLogicSystem::RunStateMachine(GamePet& pet,
                                     const GameCharacter& owner) {
  // 095 CPet::Update：用主人的 GetPos/GetPosPrev 判断主人有没有动，
  // 这一步和宠物当前动作无关，每帧都要更新。
  const bool owner_moved =
      !pet.owner_prev_valid || owner.pos.x != pet.owner_prev_x ||
      owner.pos.y != pet.owner_prev_y;
  pet.owner_prev_x = owner.pos.x;
  pet.owner_prev_y = owner.pos.y;
  pet.owner_prev_valid = true;
  if (owner_moved) {
    pet.t_stand = 0;
    pet.random_action_done = false;
  } else {
    pet.t_stand += static_cast<uint32_t>(Window::delta_time_);
  }

  // 095 HangOnBack：挂在主人背上时只播 hang。
  if (pet.hang_back) {
    auto action = PickAction(pet, {u"hang", u"prone", u"stand0"});
    if (!action.empty()) {
      EnterAction(pet, action, true);
    }
    return;
  }

  // 一次性动作（idle 表情等）播完后回到站立。
  if (pet.action_end != 0) {
    if (Window::dt_now_ < pet.action_end) {
      return;
    }
    pet.action_end = 0;
    // 一次性动作播完先回普通站立，重新累计“站满 1 秒”再进 hungry。
    pet.hungry_stand_until = 0;
    auto action = PickAction(pet, {u"stand0", u"stand1"});
    if (!action.empty()) {
      EnterAction(pet, action, true);
    }
    pet.next_idle = Window::dt_now_ + 4000;
    return;
  }

  const bool airborne = pet.fh == 0 || pet.fall;
  const bool moving = std::abs(pet.hspeed) > 1.0f;
  // 095：还没走到跟随范围内（>= nZMassa）就继续播放 move。
  const bool needs_move = pet.following;

  if (airborne) {
    // 095：上升用 jump，下落用 fly（有 fly 动作的宠物）。
    auto action = pet.vspeed < 0.0f
                      ? PickAction(pet, {u"jump", u"fly", u"move"})
                      : PickAction(pet, {u"fly", u"jump", u"move"});
    if (!action.empty()) {
      EnterAction(pet, action, true);
    }
    return;
  }
  if (moving || needs_move) {
    auto action = PickAction(pet, {u"move", u"stand0"});
    if (!action.empty()) {
      EnterAction(pet, action, true);
    }
    return;
  }
  // 静止状态：饱食度 <= 30 时先保持站立 1 秒，再循环播 hungry（取代
  // stand0/stand1）；等待期间也不进入下面的 sleep / 随机 idle。
  // 用 <= 而不是 <：maplegd 是 fullness <= 30 就算饿
  // （pet_client.gd:440 / PetView.HUNGRY_FULLNESS）。
  if (pet.fullness <= PetGameInstance::kHungrySpeakFullness) {
    if (pet.action == u"hungry") {
      return;  // 已经在循环 hungry，保持。
    }
    if (pet.action != u"stand0" && pet.action != u"stand1") {
      // 刚停下/落地/动作结束：先切回站立，并从现在开始计 1 秒。
      auto action = PickAction(pet, {u"stand0", u"stand1"});
      if (!action.empty()) {
        EnterAction(pet, action, true);
      }
      pet.hungry_stand_until = Window::dt_now_ + kHungryStandDelay;
      return;
    }
    if (pet.hungry_stand_until == 0) {
      pet.hungry_stand_until = Window::dt_now_ + kHungryStandDelay;
    }
    if (Window::dt_now_ >= pet.hungry_stand_until) {
      auto action = PickAction(pet, {u"hungry"});
      if (!action.empty()) {
        EnterAction(pet, action, true);
      }
    }
    return;
  }
  pet.hungry_stand_until = 0;
  // 站立：stand0/stand1 交替，偶尔播一次 idle 小动作（095 RandomAction）。
  if (pet.action != u"stand0" && pet.action != u"stand1") {
    auto action = PickAction(pet, {u"stand0", u"stand1"});
    if (!action.empty()) {
      EnterAction(pet, action, true);
    }
    return;
  }

  // 095：m_tStand > 120000（2 分钟）→ DoActionByUserAction(6) = sleep。
  if (pet.t_stand > 120000) {
    auto action = PickAction(pet, {u"sleep", u"rest0", u"stand0"});
    if (!action.empty() && action != pet.action) {
      EnterAction(pet, action, false);
      pet.t_stand = 0;
      return;
    }
  }
  // 095：m_tStand > 5000 后每 5000ms 窗口掷一次（50% 概率）播随机动作。
  if (pet.t_stand > 5000 && pet.t_stand % 5000 < 30) {
    if (!pet.random_action_done) {
      pet.random_action_done = true;
      std::uniform_int_distribution<int> coin(0, 1);
      if (coin(RandomGameInstance::gen_) == 1 && RandomIdleAction(pet)) {
        return;
      }
    }
  } else if (pet.t_stand % 5000 >= 30) {
    pet.random_action_done = false;
  }
}

void PetLogicSystem::RunTimers(bool sync_move) {
  // 背包里的宠物道具变化会由物品增删的入口直接通知 PetGameInstance：见
  // ItemGameInstance::SetItemNum / AddItemNum / DecItemNum 里调的
  // PetGameInstance::OnInventoryChanged()（以前是这里每 1000ms 轮询一次 Refresh）。
  // 这里只留一个无时间的廉价兜底：在场宠物那一格已经不是它自己的道具
  //（例如走了没接通知的背包改动路径）时，立刻按最新背包刷新。
  if (!PetGameInstance::data_.empty() &&
      !PetGameInstance::ActivePetItemPresent()) {
    PetGameInstance::Refresh();
  }
  // 宠物装备穿/脱后要把新 equip_id 重新上报（随宠物消息同步）。
  static uint32_t last_equip_id = 0;
  if (!PetGameInstance::data_.empty()) {
    uint32_t equip_id = 0;
    if (const auto& self = CharacterGameInstance::self_;
        self.pet_equip.has_value()) {
      try {
        equip_id = static_cast<uint32_t>(std::stoi(
            std::string{self.pet_equip->id.begin(),
                        self.pet_equip->id.end()}));
      } catch (...) {
        equip_id = 0;
      }
    }
    if (equip_id != last_equip_id) {
      last_equip_id = equip_id;
      PetGameInstance::SendToServer();
    }
  } else {
    last_equip_id = 0;
  }

  // 宠物寿命到期检查不再每秒轮询：只在人物登录进图的 SceneSystemInstance::Enter
  // 里检查一次（ValidateExpire，SP 432）。

  // maplegd ServerPets.tick：每 60 秒按模板 info/hungry 掉一次饱食度，
  // 掉到回家阈值就回满并收宠。计时器以**召唤那一刻**起算（maplegd 在
  // ServerPets._toggle 里 next_hunger_ms = now + HUNGER_MS，每次召唤都重置），
  // 不是进程级的全局网格：否则第一次召唤会立刻掉 1 点、收回后再召唤还可能
  // 不到 60 秒就掉。
  static uint64_t next_fullness = 0;
  if (PetGameInstance::data_.empty()) {
    next_fullness = 0;  // 没在场：下次召唤重新起算
  } else if (next_fullness == 0) {
    next_fullness = Window::dt_now_ + kFullnessInterval;
  } else if (Window::dt_now_ >= next_fullness) {
    next_fullness = Window::dt_now_ + kFullnessInterval;
    PetGameInstance::DecayHungerOnce(sync_move);
  }

  // Auto HP / MP Potion Pouch（maplegd SKILL_CONSUME_HP / SKILL_CONSUME_MP，
  // PetClient._check_potion）：宠物在场且带对应技能位时，HP/MP 的整数百分比
  // 低于选项窗口 game 页的 flashHP / flashMP 阈值就立刻用一瓶——HP 袋没有间隔，
  // MP 袋间隔 200ms，用药后再等 200ms 以免同一帧连喝；阈值为 0 表示关
  // （maplegd：`setting <= 0 → NOT_NEEDED`；滑块默认 10 档 × 5% = 50%）。
  static uint64_t next_potion = 0;
  static uint64_t next_potion_msg = 0;
  if (!PetGameInstance::data_.empty()) {
    const auto ability = PetGameInstance::LoadPetAbility(PetGameInstance::data_.front());
    const int32_t hp = CharacterStatGameInstance::GetHp();
    const int32_t hp_max = CharacterStatGameInstance::GetHpMax();
    const int32_t mp = CharacterStatGameInstance::GetMp();
    const int32_t mp_max = CharacterStatGameInstance::GetMpMax();
    // maplegd PetClient._check_potion：选项里的 flashHP/flashMP 是 0..19 档，
    // 每档 5%（POTION_WARNING_STEP），判的是整数百分比；不能直接当百分数用。
    const int32_t hp_warn = OptionUiSystem::HpWarnPercent();
    const int32_t mp_warn = OptionUiSystem::MpWarnPercent();
    const bool need_hp = (ability & PetGameInstance::kAbilityConsumeHP) != 0 &&
                         hp > 0 && hp_max > 0 && hp_warn > 0 &&
                         100 * hp < hp_warn * hp_max;
    // MP 见底（0）也要能补；只有人物死亡（HP 为 0）时才不自动用 MP 药。
    const bool need_mp = (ability & PetGameInstance::kAbilityConsumeMP) != 0 &&
                         hp > 0 && mp_max > 0 && mp_warn > 0 &&
                         100 * mp < mp_warn * mp_max;
    if ((need_hp || need_mp) && Window::dt_now_ >= next_potion) {
      if (PetGameInstance::UseAutoPotion(need_hp, need_mp)) {
        next_potion = Window::dt_now_ + kPetPotionGap;
        if (need_hp && Window::dt_now_ >= next_potion_msg) {
          // 095 CUserLocal::TryConsumePetHP：自动喝下 HP 药时宠物提醒
          //（noHPAlert，本数据集没有该台词，静默）。
          next_potion_msg = Window::dt_now_ + 30000;
          PetGameInstance::AutoSpeakEvent(3);
        }
      } else if (Window::dt_now_ >= next_potion_msg) {
        // 无药可喝：对应 095 的 noNOHPpotion/noNOMPpotion 事件，
        // 30 秒提醒一次避免刷屏；期间 500ms 才再扫一次背包。
        next_potion = Window::dt_now_ + 500;
        next_potion_msg = Window::dt_now_ + 30000;
        if (need_hp) {
          PetGameInstance::AutoSpeakEvent(4);
        }
        if (need_mp) {
          PetGameInstance::AutoSpeakEvent(5);
        }
      }
    }
  }

  // 095 CPet::Update：宠物在场每 30 分钟随机说一句（m_tAutoSpeakingTimer
  // 累计 1800000ms；台词数据缺失时静默）。
  static uint64_t next_auto_speak = 0;
  if (!PetGameInstance::data_.empty()) {
    if (next_auto_speak == 0) {
      next_auto_speak = Window::dt_now_ + 1800000;
    } else if (Window::dt_now_ >= next_auto_speak) {
      PetGameInstance::AutoSpeakRandom();
      next_auto_speak = Window::dt_now_ + 1800000;
    }
  }

  // 饥饿提醒：饱食度 <= PetGameInstance::kHungrySpeakFullness（30）时每 60 秒
  // 冒一句台词（本地气泡 + 广播）。
  // 只在跑地图时做（sync_move=false 是商城预览台：那边的饱食度/坐标都是预览
  // 状态，而且 SendActionToServer 需要一个真实地图）。
  static uint64_t next_hungry_speak = 0;
  if (sync_move && !PetGameInstance::data_.empty()) {
    if (next_hungry_speak == 0) {
      next_hungry_speak = Window::dt_now_ + kHungrySpeakInterval;
    } else if (Window::dt_now_ >= next_hungry_speak) {
      // 真出声了才重排 60 秒；不饿/正忙就 1 秒后再看，免得正好卡在
      // 一次性动作里错过这一轮、要再等一分钟。
      next_hungry_speak =
          Window::dt_now_ + (PetGameInstance::AutoSpeakHungry()
                                 ? kHungrySpeakInterval
                                 : kHungrySpeakRetry);
    }
  } else if (!sync_move) {
    next_hungry_speak = 0;  // 离开地图后重新计时
  }

}

// 本地宠物的移动轨迹同步：和 CharacterLogicSystem::RunNetworkSyncPos
// 共用 MovePath 策略——按实际耗时累计 33ms 位移、2 元素/50ms 批量 flush、
// 动作/朝向/页变化先封口旧状态再发 time=0 状态元素、端点速度 px/s、
// 每 1000ms 发一次 snapshot=true 的权威快照。商城预览台不会执行到这里。
void PetLogicSystem::RunNetworkSync() {
  constexpr int32_t kMinSendMs = 33;
  constexpr size_t kMaxMovePathElements = 2;
  constexpr uint64_t kMovePathFlushMs = 50;
  constexpr uint64_t kKeyframeIntervalMs = 1000;
  for (auto& pet : PetGameInstance::data_) {
    const uint64_t now = Window::dt_now_;
    auto flush_path = [&](bool snapshot = false) {
      if (pet.sync_outbox.empty()) {
        return;
      }
      ++pet.sync_path_seq;
      PetGameInstance::SendMovePathToServer(
          std::move(pet.sync_outbox), pet.sync_path_seq, snapshot);
      pet.sync_outbox.clear();
      pet.sync_outbox_first_ms = 0;
    };
    auto append_movement = [&](float x1, float y1, float x2, float y2,
                               uint32_t time_ms, bool flip,
                               const std::u16string& action,
                               uint32_t action_index, float vx, float vy,
                               uint8_t page) {
      PetMoveSegment seg;
      seg.x1 = x1;
      seg.y1 = y1;
      seg.x2 = x2;
      seg.y2 = y2;
      seg.time = time_ms;
      seg.page = page;
      seg.flip = flip;
      seg.action = action;
      seg.action_index = action_index;
      seg.vx = vx;
      seg.vy = vy;
      if (pet.sync_outbox.empty()) {
        pet.sync_outbox_first_ms = now;
      }
      pet.sync_outbox.push_back(std::move(seg));
    };

    if (!pet.sync_prev_valid) {
      pet.sync_prev_valid = true;
      pet.sync_prev_pos = pet.pos;
      pet.sync_prev_page = pet.page;
      pet.sync_prev_flip = pet.flip;
      pet.sync_prev_action = pet.action;
      pet.sync_prev_action_index = pet.ani_index;
      pet.sync_prev_vx = pet.hspeed;
      pet.sync_prev_vy = pet.vspeed;
      pet.sync_pending_ms = 0;
      pet.sync_last_seen_ms = now;
      pet.sync_outbox.clear();
      pet.sync_outbox_first_ms = 0;
      pet.sync_path_seq = 0;
      // 首帧给远端一个零时长状态元素，用它初始化宠物的精确位置/动作。
      append_movement(pet.pos.x, pet.pos.y, pet.pos.x, pet.pos.y, 0,
                      pet.flip, pet.action, pet.ani_index, pet.hspeed,
                      pet.vspeed, pet.page);
      flush_path(false);
      pet.sync_last_keyframe_ms = now;
      continue;
    }

    if (pet.sync_last_seen_ms == now) {
      continue;
    }
    const int32_t frame_ms = static_cast<int32_t>(
        std::min<uint64_t>(now - pet.sync_last_seen_ms, 100));
    pet.sync_last_seen_ms = now;

    auto maybe_send_keyframe = [&]() {
      if (now - pet.sync_last_keyframe_ms < kKeyframeIntervalMs) {
        return;
      }
      pet.sync_last_keyframe_ms = now;
      if (pet.pos.x != pet.sync_prev_pos.x ||
          pet.pos.y != pet.sync_prev_pos.y) {
        if (pet.sync_pending_ms == 0) {
          pet.sync_pending_ms = frame_ms;
        }
        append_movement(pet.sync_prev_pos.x, pet.sync_prev_pos.y, pet.pos.x,
                        pet.pos.y,
                        static_cast<uint32_t>(pet.sync_pending_ms), pet.flip,
                        pet.action, pet.ani_index, pet.hspeed, pet.vspeed,
                        pet.page);
        pet.sync_prev_pos = pet.pos;
        pet.sync_pending_ms = 0;
      }
      if (!pet.sync_outbox.empty()) {
        flush_path(false);
      }
      append_movement(pet.pos.x, pet.pos.y, pet.pos.x, pet.pos.y, 0,
                      pet.flip, pet.action, pet.ani_index, pet.hspeed,
                      pet.vspeed, pet.page);
      flush_path(true);
      pet.sync_prev_pos = pet.pos;
      pet.sync_prev_page = pet.page;
      pet.sync_prev_flip = pet.flip;
      pet.sync_prev_action = pet.action;
      pet.sync_prev_action_index = pet.ani_index;
      pet.sync_prev_vx = pet.hspeed;
      pet.sync_prev_vy = pet.vspeed;
    };

    const float dx = pet.pos.x - pet.sync_prev_pos.x;
    const float dy = pet.pos.y - pet.sync_prev_pos.y;
    const bool warp = std::abs(dx) > kWarpDistX || std::abs(dy) > kWarpDistY;
    if (warp) {
      // 拉回/上绳等大跳变：先前已经攒下的批次先照常发出，再发一条
      // snapshot=true 的权威路径；远端按快照纠偏（大跳直接对齐）。
      if (!pet.sync_outbox.empty()) {
        flush_path(false);
      }
      pet.sync_pending_ms = 0;
      append_movement(pet.pos.x, pet.pos.y, pet.pos.x, pet.pos.y, 0,
                      pet.flip, pet.action, pet.ani_index, pet.hspeed,
                      pet.vspeed, pet.page);
      flush_path(true);
      pet.sync_prev_pos = pet.pos;
      pet.sync_prev_page = pet.page;
      pet.sync_prev_flip = pet.flip;
      pet.sync_prev_action = pet.action;
      pet.sync_prev_action_index = pet.ani_index;
      pet.sync_prev_vx = pet.hspeed;
      pet.sync_prev_vy = pet.vspeed;
      pet.sync_last_keyframe_ms = now;
      continue;
    }

    const bool state_changed =
        pet.action != pet.sync_prev_action || pet.flip != pet.sync_prev_flip ||
        pet.page != pet.sync_prev_page;
    if (state_changed) {
      pet.sync_pending_ms += frame_ms;
      if (dx != 0.0f || dy != 0.0f) {
        append_movement(pet.sync_prev_pos.x, pet.sync_prev_pos.y, pet.pos.x,
                        pet.pos.y,
                        static_cast<uint32_t>(pet.sync_pending_ms),
                        pet.sync_prev_flip, pet.sync_prev_action,
                        pet.sync_prev_action_index, pet.sync_prev_vx,
                        pet.sync_prev_vy, pet.sync_prev_page);
      }
      append_movement(pet.pos.x, pet.pos.y, pet.pos.x, pet.pos.y, 0,
                      pet.flip, pet.action, pet.ani_index, pet.hspeed,
                      pet.vspeed, pet.page);
      flush_path(false);
      pet.sync_prev_pos = pet.pos;
      pet.sync_prev_page = pet.page;
      pet.sync_prev_flip = pet.flip;
      pet.sync_prev_action = pet.action;
      pet.sync_prev_action_index = pet.ani_index;
      pet.sync_prev_vx = pet.hspeed;
      pet.sync_prev_vy = pet.vspeed;
      pet.sync_pending_ms = 0;
      maybe_send_keyframe();
      continue;
    }

    pet.sync_prev_action_index = pet.ani_index;
    pet.sync_prev_vx = pet.hspeed;
    pet.sync_prev_vy = pet.vspeed;

    const bool moved = dx != 0.0f || dy != 0.0f;
    if (!moved) {
      pet.sync_pending_ms = 0;
      if (!pet.sync_outbox.empty() &&
          (pet.sync_outbox.size() >= kMaxMovePathElements ||
           now - pet.sync_outbox_first_ms >= kMovePathFlushMs)) {
        flush_path(false);
      }
      maybe_send_keyframe();
      continue;
    }

    pet.sync_pending_ms += frame_ms;
    if (pet.sync_pending_ms < kMinSendMs) {
      maybe_send_keyframe();
      continue;
    }

    append_movement(pet.sync_prev_pos.x, pet.sync_prev_pos.y, pet.pos.x,
                    pet.pos.y, static_cast<uint32_t>(pet.sync_pending_ms),
                    pet.flip, pet.action, pet.ani_index, pet.hspeed,
                    pet.vspeed, pet.page);
    pet.sync_prev_pos = pet.pos;
    pet.sync_pending_ms = 0;
    if (pet.sync_outbox.size() >= kMaxMovePathElements ||
        now - pet.sync_outbox_first_ms >= kMovePathFlushMs) {
      flush_path(false);
    }
    maybe_send_keyframe();
  }
}

bool PetLogicSystem::Run() {
  RunTimers(true);

  auto& self = CharacterGameInstance::self_;
  for (auto& pet : PetGameInstance::data_) {
    if (self.tomb.has_value()) {
      continue;  // 主人死亡时不跟随
    }
    const bool acting = IsPlayingOneShotAction(pet);
    if (acting) {
      // 表情/一次性动作期间不追掉落物；动作结束再重新选目标。
      pet.drop_x = std::numeric_limits<float>::quiet_NaN();
    } else {
      // Auto Move：有技能位时先挑一件附近能捡的掉落物，RunFollow 会先去够它。
      FindDropTarget(pet);
    }
    RunFollow(pet, self, true);
    RunStateMachine(pet, self);
    RunAnimate(pet);
    if (!acting) {
      RunPick(pet);
    }
  }

  // 其他玩家的宠物：只跟随主人移动/播动作，不捡东西。
  for (auto&& [client_id, pet] : PetGameInstance::others_) {
    auto it = CharacterGameInstance::others_.find(client_id);
    if (it == CharacterGameInstance::others_.end()) {
      continue;
    }
    const auto& owner = it->second.g_character;
    // 位置/动作以主人客户端上报为准：不再跑 RunFollow（本地跟随物理会分叉）
    // 和 RunStateMachine（远端宠物不该自己决定动作，主人会随移动包同步动作）。
    // hang_back 只用于渲染分趟和隐藏名字：主人上绳/梯，或主人的宠物正在播
    // hang 动作。
    pet.hang_back = owner.action == u"ladder" || owner.action == u"rope" ||
                    pet.action == u"hang";
    RunOthersMv(pet);
    RunAnimate(pet);
  }
  // 本地宠物本帧的位姿变化发给服务器，由服务器转发给同图其他玩家。
  RunNetworkSync();
  return true;
}

// 商城里的宠物 tick：只跑与地形无关的定时部分（列表刷新 / 寿命 / 饱食度 /
// 药剂袋 / 随机说话）。跟随与动作由 CashShopUiSystem 对"正在显示的那一只"
// 调 RunFollowOne —— 和地图同一套 RunFollow，只是不广播位置（合成坐标）。
void PetLogicSystem::RunCashShopTick() { RunTimers(false); }

void PetLogicSystem::SetPreviewBorder(std::optional<SDL_FRect> border) {
  g_preview_border = border;
}

}  // namespace sdlms
