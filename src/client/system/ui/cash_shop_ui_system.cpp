#include "src/client/system/ui/cash_shop_ui_system.h"

#include "src/client/game/game_character.h"
#include "src/client/game/game_save.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/portal_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/audio_logic_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/logic/item_logic_system.h"
#include "src/client/system/logic/skill_logic_system.h"
#include "src/client/game/game_chatballoon.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/chatballoon_render_system.h"
#include "src/client/system/logic/pet_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/pet_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system_instance/fade_system_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/freetype/freetype.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_heartbeat_instance.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>
#include <wz/Types.h>
#include <wz/Wz.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 现金商店（CashShop）界面。
// 布局以 Maple.GD（maplegd）的 CashShopStage 为准：面板、按钮、文字的坐标
// 都列在 FixedPositions() / ButtonPositions() 里，用的是 UI/CashShopUI.img 的
// 图内坐标（1366x768），绘制时统一加 g_cash_shop_pos = 居中位置 + 舞台偏移。
//
// 主要结构：
//   - 布局常量：试穿窗、梯子、两个背包面板、分类 tab、商品网格、页码。
//   - 左侧：Preview（试穿小人，可走动 / 爬梯子）、Cash Inventory、Item
//   Inventory。
//   - 右侧：分类 tab、分类条、搜索框、3x5 商品卡片、页码翻页。
//   - 悬浮：商品卡片 / 背包格子显示 TooltipUiSystem 的道具说明。

SDL_FPoint g_cash_shop_pos = {0, 0};

// 舞台偏移：maplegd 的 CashShopStage.STAGE_OFFSET（实测整张 CashShopUI.img 都
// 画在图内坐标右 6、下 1 的位置）。布局常量保持图内坐标，这里统一加一次偏移，
// 中文覆盖素材自带的 (+6, 0) origin 就不会和原版素材/常量错开了。
constexpr SDL_FPoint kStageOffset = {6.0f, 1.0f};

bool g_cash_shop_visible = false;
bool g_cash_shop_fading = false;

// 商城里打开的通用提示框是模态的：它显示期间，下层商城不再做任何 hover
// 判定（tooltip、按钮/卡片高亮等都不能出现），人物输入也暂停。
bool IsNoticeOpen() {
  return std::ranges::contains(System::render_systems_, &NoticeUiSystem::Render);
}

SDL_FPoint g_return_pos = {0, 0};

bool g_on_ladder = false;

// 试穿角色的运动状态（和地图一样由 Physic 驱动）。
float g_hspeed = 0.0f;
float g_vspeed = 0.0f;
float g_hforce = 0.0f;
int32_t g_fh = 0;
uint64_t g_ladder_cooldown = 0;
uint8_t g_phys_page = 0;
// 进店前的 self.page：预览台的假 foothold 只有 page 0，这里强制 0，
// 退出时还原（地图按 foothold 的 page 分层渲染，强行留着 0 会串层）。
uint8_t g_saved_self_page = 0;
// 进店前的站位 / 朝向：预览台会把 self.pos 挪到试穿小人脚下（312,250）、把
// 朝向归 0。这两样都会进存档（LoadCharactert 写 state.x/y/flip，SaveGame 还
// 拿 pos 算「离哪个 sp 传送门最近」→ portal_id），不还原就会把预览台坐标当成
// 真实站位存下去，下次登录出生点跑到别的传送门。
SDL_FPoint g_saved_self_pos = {0, 0};
uint8_t g_saved_self_flip = 0;


// 试穿场景：preview/layer:preview_back0 的 lt (183,121)、尺寸 243x171。
constexpr float kSceneX = 183.0f;
constexpr float kSceneY = 121.0f;
constexpr float kSceneW = 243.0f;
constexpr float kSceneH = 171.0f;

// 试穿小人站的位置：maplegd 的 AVATAR_AT (243,250)，脚踩在试穿场景的 y=250。
constexpr float kStandFloor = 250.0f;
constexpr float kStandLeft = 230.0f;
constexpr float kStandRight = 394.0f;

// 场景里的梯子（maplegd：x 370）。
constexpr float kLadderX = 370.0f;
constexpr float kLadderTop = 198.0f;
constexpr float kLadderBottom = kStandFloor;
// 和地图 RunClimb 一致：|pos.x - 梯子x| <= 15 才算在梯子范围内。
constexpr float kLadderGrab = 15.0f;

// 职业名 / 角色名：preview/vector:jobName (242,91)、charName (368,91)，文字水平居中。
constexpr float kJobBoxL = 182.0f;
constexpr float kJobBoxR = 302.0f;
constexpr float kNameBoxL = 308.0f;
constexpr float kNameBoxR = 428.0f;
constexpr float kNameBoxT = 87.0f;
constexpr float kNameBoxB = 108.0f;

// 两个背包面板的格子一致：35px 格、38px 间距、6 列。
constexpr float kSlotW = 35.0f;
constexpr float kSlotStride = 38.0f;
// cashLocker/vector:list_lt (183,460)。
constexpr float kLockerItemX = 183.0f;
constexpr float kLockerItemY = 460.0f;
// itemInven/vector:list_lt (183,640)。
constexpr float kItemInvenX = 183.0f;
constexpr float kItemInvenY = 640.0f;
constexpr int kLockerSlotCount = 12;  // 6 列 × 2 行
constexpr int kItemInvenCols = 6;
constexpr int kItemInvenRows = 3;
constexpr int kLockerCols = 6;
constexpr int kLockerRows = 2;

// 两个背包面板的滚动条（maplegd：cashLocker scroll_scrEntity lt (412,461)、
// itemInven 的 (411,652)）。
constexpr float kLockerScrollX = 412.0f;
constexpr float kLockerScrollY = 461.0f;
constexpr int kLockerScrollLength = 72;
constexpr float kItemInvenScrollX = 411.0f;
constexpr float kItemInvenScrollY = 652.0f;
constexpr int kItemInvenScrollLength = 112;

// 分类 tab：tab:category lt (459,86) / rb (1167,119)，普通 tab 高 34、选中 47，
// 底边对齐 119；tab 素材 83 宽、步距 82（maplegd 的 TAB_STEP）。
// 购物车 tab 已移除，只剩 7 个分类 tab，按 82px 步距从左往右排。
constexpr float kTabX = 459.0f;
constexpr float kTabY = 85.0f;
constexpr int kTabCount = 7;
constexpr float kTabW = 83.0f;
constexpr float kTabStep = 82.0f;
constexpr float kTabNormalH = 34.0f;

std::array<float, kTabCount> LoadTabX() {
  std::array<float, kTabCount> pos{};
  for (int i = 0; i < kTabCount; ++i) {
    pos[i] = kTabX + static_cast<float>(i) * kTabStep;
  }
  return pos;
}

// 商品网格：entry_lt (458,181) / entry_rb (1173,637)，3 列 × 5 行，卡片 235x87，
// 步距 238 x 90（maplegd 的 GRID_STEP）。
constexpr float kGridX = 458.0f;
constexpr float kGridY = 181.0f;
constexpr float kCardW = 235.0f;
constexpr float kCardH = 87.0f;
constexpr int kGridCols = 3;
constexpr int kGridRows = 5;
constexpr float kGridGapX = 3.0f;
constexpr float kGridGapY = 3.0f;
constexpr int kPageSize = kGridCols * kGridRows;

const SDL_Color kTextDark = {32, 32, 32, 255};
const SDL_Color kTextWhite = {255, 255, 255, 255};

constexpr uint8_t kFontSize = 12;

// 试穿场景的假 foothold：一条从左到右的平地，让 Physic 能沿用地图的走/跳逻辑。
const std::flat_map<int32_t, GameFoothold>& PreviewFootholds() {
  static std::flat_map<int32_t, GameFoothold> data;
  if (data.empty()) {
    GameFoothold fh{};
    fh.id = 1;
    fh.page = 0;
    fh.zmass = 0;
    fh.prev = 0;
    fh.next = 0;
    fh.x1 = static_cast<int32_t>(kSceneX) - 600;
    fh.y1 = static_cast<int32_t>(kStandFloor);
    fh.x2 = static_cast<int32_t>(kSceneX + kSceneW) + 600;
    fh.y2 = static_cast<int32_t>(kStandFloor);
    fh.l = fh.x1;
    fh.r = fh.x2;
    fh.t = fh.y1;
    fh.b = fh.y1;
    fh.k = 0.0f;
    fh.intercept = kStandFloor;
    data.emplace(1, fh);
  }
  return data;
}

// 物理边界：整块屏幕（Physic 用它夹住角色，防止飞出去）。
// 试穿窗口的可视范围另外用 clamp 限制。
std::optional<SDL_FRect> PreviewBorder() {
  return SDL_FRect{0.0f, 0.0f, 1366.0f, 768.0f};
}

// 试穿：进商城时记下角色身上所有点装槽位，退出商城时还原。
struct DecoSnapshot {
  // 装备（REMOVE ALL 会脱光，REVERT 要能还原）
  std::optional<GameEquipItem> eq_weapon;
  std::optional<GameEquipItem> eq_cap;
  std::optional<GameEquipItem> eq_cape;
  std::optional<GameEquipItem> eq_coat;
  std::optional<GameEquipItem> eq_glove;
  std::optional<GameEquipItem> eq_pant;
  std::optional<GameEquipItem> eq_ring0;
  std::optional<GameEquipItem> eq_ring1;
  std::optional<GameEquipItem> eq_ring2;
  std::optional<GameEquipItem> eq_ring3;
  std::optional<GameEquipItem> eq_shield;
  std::optional<GameEquipItem> eq_longcoat;
  std::optional<GameEquipItem> eq_shoes;
  std::optional<GameEquipItem> eq_accessory;
  std::optional<GameEquipItem> eq_eye_accessory;
  std::optional<GameEquipItem> eq_face_accessory;
  std::optional<GameDecoItem> weapon;
  std::optional<GameDecoItem> cap;
  std::optional<GameDecoItem> cape;
  std::optional<GameDecoItem> coat;
  std::optional<GameDecoItem> glove;
  std::optional<GameDecoItem> pant;
  std::optional<GameDecoItem> ring0;
  std::optional<GameDecoItem> ring1;
  std::optional<GameDecoItem> ring2;
  std::optional<GameDecoItem> ring3;
  std::optional<GameDecoItem> shield;
  std::optional<GameDecoItem> longcoat;
  std::optional<GameDecoItem> shoes;
  std::optional<GameDecoItem> accessory;
  std::optional<GameDecoItem> eye_accessory;
  std::optional<GameDecoItem> face_accessory;
};

DecoSnapshot g_deco_snapshot;

// 试穿中的点装：按点击先后顺序从左往右填进 preview 面板下方的格子。

// 二级分类条（context/categoryBar/<tab>，726x33）：lt (450,118)。
constexpr float kCategoryBarX = 450.0f;
constexpr float kCategoryBarY = 118.0f;
constexpr float kCategoryBarW = 726.0f;
constexpr float kCategoryBarH = 33.0f;
// 分类条上的文字：context/vector:subcategory_lt (471,128)。
constexpr float kCategoryTextX = 471.0f;
constexpr float kCategoryTextY = 128.0f;

// Cash Inventory 暂存区：购买后先进这里，再搬进 Item Inventory。
// 每条记录同时是账号存档的一部分（CashLockerItem，见 game_save.h）。
std::vector<CashLockerItem> g_locker_items;
uint64_t g_locker_next_serial = 1;
// 两块面板都是多选（maplegd CashShopItemGrid.selected_keys）。
std::flat_set<uint64_t> g_locker_sel;
// Item Inventory 当前页签里选中的槽位下标（对应 PackageGameInstance::data_）。
std::flat_set<int> g_item_inven_sel;

// 两块面板各自的搜索词（maplegd 的 edit:editSearch，20 字上限）。
std::u16string g_locker_search;
std::u16string g_item_inven_search;
// 排序：暂存区 0=Newest 1=NameDesc 2=NameAsc；背包 0=Default 1=NameDesc
// 2=NameAsc（maplegd 的 LOCKER_SORTS / INVENTORY_SORTS）。
int g_locker_sort = 0;
int g_item_inven_sort = 0;
// 打开中的排序下拉：-1 没有、0 暂存区、1 背包。
int g_open_combo = -1;
// destroy 的二次确认：第一次点只是"上膛"，选中的东西一变就复位。
bool g_delete_armed = false;
constexpr uint8_t kPanelSearchLimit = 20;

// 限购+冷却：客户端权威，记录每个 SN 的已购次数和上次购买时间。
struct PurchaseRecord {
  int bought = 0;
  uint64_t last_buy_ms = 0;
};
static inline std::flat_map<int, PurchaseRecord> g_purchase_records;

std::vector<std::u16string> g_preview_items;
// 试穿中的效果道具（501xxxx，Item/Cash/0501.img/<id>/effect/default）：
// 和 maplegd CharacterView.set_effect_item 一样，在试穿小人身上放它的环绕
// 特效；再点一次取下。0 = 没有。
uint32_t g_preview_effect_item = 0;
// 预览场景里试用的宠物（点宠物商品后出现在人物旁边）。
std::optional<GamePet> g_preview_pet;
// 宠物是否被 preview/button:petOn|petOff 藏起来（maplegd CashShopStage.pet_hidden）。
bool g_pet_hidden = false;
// REMOVE ALL（maplegd button_takeoff）会把宠物也一起拿掉，和"用 petOff 藏起来"
// 是两种状态：藏起来仍然算有宠物（按钮还能再点开），拿掉之后算没有宠物
// （maplegd 的 preview_pet = 0，petOn 不显示、petOff 置灰）。REVERT 会还原。
bool g_pet_removed = false;
// 刚选中一只试用宠物：显示时让它冒一次 "Hello!"（maplegd _pet_greeting / SP 3009）。
bool g_pet_greeting = false;

// 商城里"有没有宠物可显示"（maplegd 的 has_pet = pet_id != 0）：试用宠物
// 或者在场的那只。渲染 petOn/petOff 和按钮命中都用它，保证两边一致。
bool HasShownPet() {
  if (g_pet_removed) {
    return false;
  }
  return g_preview_pet.has_value() || !PetGameInstance::data_.empty();
}

// 这一帧要不要画宠物：有宠物、且没有被 petOff 藏起来。
bool PetVisible() { return HasShownPet() && !g_pet_hidden; }

// preview 聊天输入框：打字 + ENTER 在人物头顶出聊天气泡。
std::u16string g_chat_input;
// 右边搜索栏（上下文面板）输入的文字。
std::u16string g_search_text;

// 商城里同一时刻只能有一个输入框有焦点（右边搜索栏 / 暂存区搜索 / 背包搜索 /
// preview 聊天）。分开用几个 bool 会让输入同时进两个框，这里统一成枚举，
// 换焦点时自动停掉旧的那个。
enum class EditFocus {
  kNone,
  kChat,
  kContextSearch,
  kLockerSearch,
  kInvenSearch,
};
EditFocus g_edit_focus = EditFocus::kNone;

void FocusEdit(EditFocus target) {
  if (g_edit_focus == target) {
    return;
  }
  g_edit_focus = target;
  if (target == EditFocus::kNone) {
    SDL_StopTextInput(Window::win_);
  } else {
    SDL_StartTextInput(Window::win_);
  }
}

// 当前焦点输入框的字符串指针（没有焦点就是 nullptr）。
std::u16string* FocusedText() {
  switch (g_edit_focus) {
    case EditFocus::kChat: {
      return &g_chat_input;
    }
    case EditFocus::kContextSearch: {
      return &g_search_text;
    }
    case EditFocus::kLockerSearch: {
      return &g_locker_search;
    }
    case EditFocus::kInvenSearch: {
      return &g_item_inven_search;
    }
    default: {
      return nullptr;
    }
  }
}

// 每个输入框的字数上限（maplegd：搜索 20，preview 聊天 70；sdlMS 聊天沿用 40）。
int FocusedTextLimit(EditFocus focus) {
  switch (focus) {
    case EditFocus::kChat: {
      return 40;
    }
    case EditFocus::kLockerSearch:
    case EditFocus::kInvenSearch: {
      return kPanelSearchLimit;
    }
    case EditFocus::kContextSearch: {
      return 20;
    }
    default: {
      return 0;
    }
  }
}

// 输入变化后的收尾（翻回第一页 / 夹滚动位置）。定义在面板辅助函数之后。
void ApplyEditChange();

// preview 聊天框：preview/edit_chatinput 的 lt (184,300)、(199x15)；
// 发送按钮 preview/button:chat 在 (391,299)。
constexpr float kChatBoxL = 184.0f;
constexpr float kChatBoxT = 300.0f;
constexpr float kChatBoxW = 199.0f;
constexpr float kChatBoxH = 15.0f;
constexpr float kChatEnterL = 391.0f;
constexpr float kChatEnterT = 299.0f;
constexpr float kChatEnterW = 37.0f;
constexpr float kChatEnterH = 16.0f;

// 提交聊天输入：和普通地图完全一致——写 self_.chatballoon，
// 由 CharacterRenderSystem::RenderChatballoon 负责画（带 "名字:" 前缀）。
void SubmitChatMessage() {
  if (g_chat_input.empty()) {
    return;
  }
  auto& self = CharacterGameInstance::self_;
  // 和地图里一致：没戴气泡戒指用 0 号（默认）气泡。
  auto balloon_style =
      EquipGameInstance::LoadRingStyle(self, u"chatBalloon", 0);
  auto path_text = std::to_string(std::max(0, static_cast<int>(balloon_style)));
  GameChatballoon balloon;
  balloon.w = 100;
  balloon.destroy = Window::dt_now_ + 5000;
  balloon.text = g_chat_input;
  balloon.size = 13;
  balloon.path = std::u16string(path_text.begin(), path_text.end());
  self.chatballoon = std::move(balloon);
  g_chat_input.clear();
}

// Check Out 弹窗状态。
bool g_checkout_open = false;
// Check Out 里的商品行（BUY ALL 可以一次放多件）。
struct CheckoutEntry {
  int commodity_index = -1;
  int count = 1;
};
std::vector<CheckoutEntry> g_checkout_entries;
// Check Out 打开时屏蔽下层商城的 hover（tooltip、按钮高亮等）。
bool g_hover_blocked = false;
bool g_checkout_leaf = false;

// Check Out 弹窗布局常量（442 宽，上 80 + 下 180）。
constexpr float kCheckoutW = 442.0f;
constexpr float kCheckoutTopH = 80.0f;
// 单行 41px 是 entity 模板高度，但图标底 43px（+3 偏移）会顶到下一行，
// 多行时行距放大到 50，分隔线放中间留白处。
constexpr float kCheckoutRowH = 56.0f;
constexpr float kCheckoutBotH = 180.0f;

// 弹窗布局：1 行 = top(80) + bottom(180)，每多一行再加 41。
struct CheckoutLayout {
  float x = 0.0f;
  float y = 0.0f;
  int rows = 1;
  float bottom_y() const {
    return y + kCheckoutTopH +
           static_cast<float>(rows - 1) * kCheckoutRowH;
  }
  // 第一行在 backgrnd_t 里的 entity_lt=(2,34)；后续行每条背景条内再留 3px
  // 上边距，让图标和上下行之间有空隙。
  float row_y(int i) const {
    return (i == 0) ? y + 34.0f
                    : y + kCheckoutTopH +
                          static_cast<float>(i - 1) * kCheckoutRowH + 8.0f;
  }
  float bottom_center_offset() const { return 154.0f; }
};

CheckoutLayout LoadCheckoutLayout() {
  CheckoutLayout l;
  l.rows = std::max(1, static_cast<int>(g_checkout_entries.size()));
  const float h = kCheckoutTopH +
                  static_cast<float>(l.rows - 1) * kCheckoutRowH +
                  kCheckoutBotH;
  // 按当前逻辑分辨率居中（和商城里其它弹窗一致）。不能写死 1366x768：
  // 高分辨率下商城本身已经居中，Check Out 还按 1366x768 算会跑到左上角。
  // 取整，避免按钮/文字落在半个像素上发虚。
  const auto& camera = CameraGameInstance::camera_;
  l.x = std::floor((camera.w - kCheckoutW) / 2.0f);
  l.y = std::floor((camera.h - h) / 2.0f);
  return l;
}
// 这批格子一页 6 个，左右箭头一次只挪一格（列表滚动，而不是整页替换）。
int g_preview_offset = 0;

// 试穿图标行：tryInfo_lt (192,330)，6 个格子、38px 步距；左右箭头
// preview/button:prev (181,330) / next (419,330)。
constexpr float kPreviewSlotX = 192.0f;
constexpr float kPreviewSlotY = 330.0f;
constexpr float kPreviewSlotStride = 38.0f;
constexpr float kPreviewSlotSize = 35.0f;
constexpr int kPreviewSlotCount = 6;
constexpr float kPreviewArrowLeftX = 181.0f;
constexpr float kPreviewArrowRightX = 419.0f;
constexpr float kPreviewArrowY = 330.0f;
constexpr float kPreviewArrowW = 9.0f;
constexpr float kPreviewArrowH = 35.0f;

void SaveDecoSnapshot() {
  const auto& s = CharacterGameInstance::self_;
  g_deco_snapshot = {s.weapon,   s.cap,      s.cape,
                     s.coat,     s.glove,    s.pant,
                     s.ring0,    s.ring1,    s.ring2,
                     s.ring3,    s.shield,   s.longcoat,
                     s.shoes,    s.accessory,
                     s.eye_accessory, s.face_accessory,
                     s.weapon_deco,  s.cap_deco,      s.cape_deco,
                     s.coat_deco,    s.glove_deco,    s.pant_deco,
                     s.ring0_deco,   s.ring1_deco,    s.ring2_deco,
                     s.ring3_deco,   s.shield_deco,
                     s.longcoat_deco, s.shoes_deco,   s.accessory_deco,
                     s.eye_accessory_deco, s.face_accessory_deco};
}

void RestoreDecoSnapshot() {
  auto& s = CharacterGameInstance::self_;
  s.weapon = g_deco_snapshot.eq_weapon;
  s.cap = g_deco_snapshot.eq_cap;
  s.cape = g_deco_snapshot.eq_cape;
  s.coat = g_deco_snapshot.eq_coat;
  s.glove = g_deco_snapshot.eq_glove;
  s.pant = g_deco_snapshot.eq_pant;
  s.ring0 = g_deco_snapshot.eq_ring0;
  s.ring1 = g_deco_snapshot.eq_ring1;
  s.ring2 = g_deco_snapshot.eq_ring2;
  s.ring3 = g_deco_snapshot.eq_ring3;
  s.shield = g_deco_snapshot.eq_shield;
  s.longcoat = g_deco_snapshot.eq_longcoat;
  s.shoes = g_deco_snapshot.eq_shoes;
  s.accessory = g_deco_snapshot.eq_accessory;
  s.eye_accessory = g_deco_snapshot.eq_eye_accessory;
  s.face_accessory = g_deco_snapshot.eq_face_accessory;
  s.weapon_deco = g_deco_snapshot.weapon;
  s.cap_deco = g_deco_snapshot.cap;
  s.cape_deco = g_deco_snapshot.cape;
  s.coat_deco = g_deco_snapshot.coat;
  s.glove_deco = g_deco_snapshot.glove;
  s.pant_deco = g_deco_snapshot.pant;
  s.ring0_deco = g_deco_snapshot.ring0;
  s.ring1_deco = g_deco_snapshot.ring1;
  s.ring2_deco = g_deco_snapshot.ring2;
  s.ring3_deco = g_deco_snapshot.ring3;
  s.shield_deco = g_deco_snapshot.shield;
  s.longcoat_deco = g_deco_snapshot.longcoat;
  s.shoes_deco = g_deco_snapshot.shoes;
  s.accessory_deco = g_deco_snapshot.accessory;
  s.eye_accessory_deco = g_deco_snapshot.eye_accessory;
  s.face_accessory_deco = g_deco_snapshot.face_accessory;
}

// 表情类商品（0516xxxx，例如 Wink / Queasy / Sweetness）：
// 点一下让试穿小人做一次这个表情，播完自动回 default。
bool PlayCommodityEmotion(const std::u16string& id) {
  if (id.rfind(u"0516", 0) != 0) {
    return false;
  }
  // 商品 id → Character.wz/Face 里的表情名。用 id 而不是商品名：商品名走
  // String.wz 的 Cash.img，会随语言变成中文，只有 id 不随语言变化。
  static const std::flat_map<std::u16string, std::u16string> alias = {
      {u"05160000", u"vomit"},    // Queasy 反胃
      {u"05160001", u"oops"},     // Panicky 冒汗慌张
      {u"05160002", u"cheers"},   // Sweetness 眯眼大笑 + 吐舌
      {u"05160003", u"chu"},      // Smoochies 嘟嘴
      {u"05160004", u"wink"},     // Wink 眨眼
      {u"05160005", u"pain"},     // Ouch 晕圈眼 + 创可贴
      {u"05160006", u"glitter"},  // Sparkling Eyes 眼里有星光
      {u"05160007", u"blaze"},    // Flaming 红色怒眼
      {u"05160008", u"shine"},    // Ray 星星眼
      {u"05160009", u"love"},     // Goo Goo 爱心眼
      {u"05160010", u"qBlue"},    // Whoa Whoa 蓝脸 + 眼泪
      {u"05160011", u"bowing"},   // Constant Sigh 闭眼叹气
      {u"05160012", u"hum"},      // Drool 闭眼张嘴流口水
      {u"05160013", u"hot"},      // Dragon Breath 口吐火焰
      {u"05160014", u"dam"},      // Bleh 半眯眼吐舌
  };
  const auto it = alias.find(id);
  if (it == alias.end()) {
    return false;
  }
  const std::u16string& emotion = it->second;
  auto& self = CharacterGameInstance::self_;
  auto fit = CharacterGameInstance::face_data_.find(self.face.id);
  if (fit == CharacterGameInstance::face_data_.end() ||
      !fit->second.data.contains(emotion)) {
    return false;
  }
  self.face.action = emotion;
  self.face.index = 0;
  self.face.time = 0;
  // 表情保持 1.5 秒（帧延迟为 0 的情绪否则一帧就被切回 default）。
  self.face.destroy = Window::dt_now_ + 1500;
  return true;
}

// ---- 戒指试穿的槽位选择 ----
// 戒指按 info 字段分三类，各有基准槽：气泡(chatBalloon) 0 / 名牌(nameTag) 1 /
// 外观戒指 2，所以三类可以同时试穿。
// 但 095 CUser::SetAbilityEquip 是按 4 个戒指槽顺序读、**下标靠后的非零值覆盖
// 前面的**（`if (int32) m_nChatBalloonType = int32`），玩家自己戴着的同类戒指
// 可能落在更靠后的槽里——那就得把试穿的那枚再往后挪，才能压过它。
std::optional<GameDecoItem>* LiveRingDeco(GameCharacter& s, int slot) {
  switch (slot) {
    case 0:
      return &s.ring0_deco;
    case 1:
      return &s.ring1_deco;
    case 2:
      return &s.ring2_deco;
    default:
      return &s.ring3_deco;
  }
}

// 进商城时（试穿之前）第 slot 个戒指槽里穿的是什么：点装优先、否则普通装备。
std::u16string SnapshotRingId(int slot) {
  const std::optional<GameDecoItem>* decos[4] = {&g_deco_snapshot.ring0,
                                                 &g_deco_snapshot.ring1,
                                                 &g_deco_snapshot.ring2,
                                                 &g_deco_snapshot.ring3};
  const std::optional<GameEquipItem>* equips[4] = {
      &g_deco_snapshot.eq_ring0, &g_deco_snapshot.eq_ring1,
      &g_deco_snapshot.eq_ring2, &g_deco_snapshot.eq_ring3};
  if (decos[slot]->has_value()) {
    return decos[slot]->value().id;
  }
  if (equips[slot]->has_value()) {
    return equips[slot]->value().id;
  }
  return u"";
}

const char16_t* RingKindField(int kind) {
  if (kind == 0) {
    return u"chatBalloon";
  }
  if (kind == 1) {
    return u"nameTag";
  }
  return nullptr;  // 外观戒指没有样式字段，不参与覆盖竞争
}

// 试穿一枚戒指时写进哪个槽（0..3）。
// 1) 从它这类戒指的基准槽起步；
// 2) 玩家自己戴着的同类戒指可能落在更靠后的槽，而 v95 是"下标靠后的非零值
//    覆盖前面的"——所以抬到「玩家同类戒指所在最高槽 + 1」，试穿的那枚才会赢；
// 3) 抬手时避开正被另一类试穿戒指占着的槽（同类则直接顶掉，那把旧戒指会从
//    试穿行里移除）；玩家自己的戒指可以盖，toggle 会记着还原。
int PickRingTryOnSlot(const std::u16string& id) {
  const int kind = EquipGameInstance::RingFunctionKind(id);
  const char16_t* field = RingKindField(kind);
  int slot = kind;
  if (field != nullptr) {
    for (int i = 3; i >= 0; --i) {
      const auto worn = SnapshotRingId(i);
      if (!worn.empty() && EquipGameInstance::LoadRingStyle(worn, field) != 0) {
        slot = std::max(slot, i + 1);
        break;
      }
    }
  }
  slot = std::min(slot, 3);
  auto& live = CharacterGameInstance::self_;
  while (slot < 3) {
    auto* deco = LiveRingDeco(live, slot);
    if (!deco->has_value()) {
      break;  // 空槽，直接用
    }
    const auto& cur = deco->value().id;
    if (cur == id ||
        std::ranges::find(g_preview_items, cur) == g_preview_items.end()) {
      break;  // 就是这枚 / 玩家自己的戒指（可以盖，toggle 会还原）
    }
    if (EquipGameInstance::RingFunctionKind(cur) == kind) {
      break;  // 同类试穿戒指：顶掉它（toggle 会把它的图标一起去掉）
    }
    ++slot;  // 另一类正在试穿的戒指：让开
  }
  return slot;
}

// 试穿一件点装：按 Character.wz 的分类找到对应槽位套到小人身上；
// 同一件再点一次则还原成进入商城时的样子。
void TryOnItem(const std::u16string& id) {
  const auto type = EquipGameInstance::LoadEquipType(id);
  if (type.empty() || WzResource::character_ == nullptr) {
    return;
  }
  // 商城里有些商品在 Character.wz 里没有对应资源，直接跳过，
  // 否则 AddAvatarCache 会对空节点解引用导致崩溃。
  auto* node = WzResource::character_->find(type + u"/" + id + u".img");
  if (node == nullptr || node->find(u"info/islot") == nullptr ||
      node->find(u"info/vslot") == nullptr) {
    return;
  }
  // 帽子类饰品（vslot=Cp）等要套到对应槽位才有 z 序，按 vslot 再细分一次。
  auto vslot = std::u16string{};
  if (auto* v = node->find(u"info/vslot")) {
    vslot = static_cast<wz::Property<std::u16string>*>(v)->get();
  }
  auto vslot_has = [&](const char16_t* code) {
    return vslot.find(code) != std::u16string::npos;
  };
  auto& s = CharacterGameInstance::self_;
  // maplegd CashShopStage.WRONG_GENDER：性别不符的点装不能试穿。
  if (!EquipGameInstance::FitsGender(id, s.gender)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"cash/t5",
        u"You cannot try on that item because the character's gender does not "
        u"match.");
    NoticeUiSystem::Open();
    return;
  }
  auto toggle = [&](std::optional<GameDecoItem>& slot,
                    const std::optional<GameDecoItem>& origin,
                    void (*add)(GameCharacter&, const std::u16string&)) {
    if (slot.has_value() && slot->id == id) {
      slot = origin;
      std::erase(g_preview_items, id);
      const int max_offset = std::max(
          0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
      g_preview_offset = std::clamp(g_preview_offset, 0, max_offset);
    } else {
      // 同一槽位换新的一件：把旧的那件从预览列表里去掉。
      if (slot.has_value()) {
        std::erase(g_preview_items, slot->id);
      }
      slot = std::nullopt;
      add(s, id);
      // 按试穿先后顺序追加，重复的不再重复加。
      if (std::ranges::find(g_preview_items, id) == g_preview_items.end()) {
        g_preview_items.push_back(id);
      }
      // 新加的图标滚到可见窗口的最后，方便看到。
      g_preview_offset =
          std::max(0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
    }
  };
  if (type == u"Cap") {
    toggle(s.cap_deco, g_deco_snapshot.cap, &CharacterGameInstance::AddCapDeco);
  } else if (type == u"Coat") {
    // 上衣和长袍互斥：穿上衣时脱掉长袍
    const bool was_worn = s.coat_deco.has_value() && s.coat_deco->id == id;
    toggle(s.coat_deco, g_deco_snapshot.coat,
           &CharacterGameInstance::AddCoatDeco);
    if (!was_worn) {
      if (s.longcoat_deco.has_value()) {
        std::erase(g_preview_items, s.longcoat_deco->id);
        s.longcoat_deco = std::nullopt;
      }
    } else {
      s.longcoat_deco = g_deco_snapshot.longcoat;
    }
  } else if (type == u"Longcoat") {
    // 长袍同时覆盖上衣和裤子：穿长袍时把上衣/裤子脱掉；脱长袍时恢复
    const bool was_worn =
        s.longcoat_deco.has_value() && s.longcoat_deco->id == id;
    toggle(s.longcoat_deco, g_deco_snapshot.longcoat,
           &CharacterGameInstance::AddLongcoatDeco);
    if (!was_worn) {
      if (s.coat_deco.has_value()) {
        std::erase(g_preview_items, s.coat_deco->id);
        s.coat_deco = std::nullopt;
      }
      if (s.pant_deco.has_value()) {
        std::erase(g_preview_items, s.pant_deco->id);
        s.pant_deco = std::nullopt;
      }
    } else {
      s.coat_deco = g_deco_snapshot.coat;
      s.pant_deco = g_deco_snapshot.pant;
    }
  } else if (type == u"Pants") {
    // 裤子和长袍互斥：穿裤子时脱掉长袍
    const bool was_worn = s.pant_deco.has_value() && s.pant_deco->id == id;
    toggle(s.pant_deco, g_deco_snapshot.pant,
           &CharacterGameInstance::AddPantsDeco);
    if (!was_worn) {
      if (s.longcoat_deco.has_value()) {
        std::erase(g_preview_items, s.longcoat_deco->id);
        s.longcoat_deco = std::nullopt;
      }
    } else {
      s.longcoat_deco = g_deco_snapshot.longcoat;
    }
  } else if (type == u"Shoes") {
    toggle(s.shoes_deco, g_deco_snapshot.shoes,
           &CharacterGameInstance::AddShoesDeco);
  } else if (type == u"Glove") {
    toggle(s.glove_deco, g_deco_snapshot.glove,
           &CharacterGameInstance::AddGloveDeco);
  } else if (type == u"Cape") {
    toggle(s.cape_deco, g_deco_snapshot.cape,
           &CharacterGameInstance::AddCapeDeco);
  } else if (type == u"Weapon") {
    toggle(s.weapon_deco, g_deco_snapshot.weapon,
           &CharacterGameInstance::AddWeaponDeco);
  } else if (type == u"Shield") {
    toggle(s.shield_deco, g_deco_snapshot.shield,
           &CharacterGameInstance::AddShieldDeco);
  } else if (type == u"Ring") {
    // 戒指按 info 字段分类（看字段**是否存在**，不看取值：chatBalloon /
    // nameTag 写成 0 的仍然是气泡 / 名牌戒指，只是样式取默认）：
    //   info/chatBalloon -> 聊天气泡戒指，基准槽 ring0
    //   info/nameTag     -> 名牌戒指，基准槽 ring1
    //   两者都没有       -> 普通外观戒指，基准槽 ring2
    // 三类各占一个槽位，所以气泡 / 名牌 / 外观戒指可以同时试穿、互不覆盖；
    // 只有同类换新的一件才顶掉上一件（toggle 的同槽语义）。
    std::optional<GameDecoItem>* slots[4] = {&s.ring0_deco, &s.ring1_deco,
                                             &s.ring2_deco, &s.ring3_deco};
    const std::optional<GameDecoItem>* origins[4] = {
        &g_deco_snapshot.ring0, &g_deco_snapshot.ring1,
        &g_deco_snapshot.ring2, &g_deco_snapshot.ring3};
    using AddRingFn = void (*)(GameCharacter&, const std::u16string&);
    const AddRingFn add_fns[4] = {
        &CharacterGameInstance::AddRing0Deco,
        &CharacterGameInstance::AddRing1Deco,
        &CharacterGameInstance::AddRing2Deco,
        &CharacterGameInstance::AddRing3Deco};
    // 这枚已经在试穿（槽位可能被抬到后面）→ 在它所在的槽里取下；
    // 不能重新算一遍槽位，否则会"取错槽"留下残影。
    int slot = -1;
    for (int i = 0; i < 4; ++i) {
      if (slots[i]->has_value() && slots[i]->value().id == id) {
        slot = i;
        break;
      }
    }
    if (slot < 0) {
      slot = PickRingTryOnSlot(id);
    }
    toggle(*slots[slot], *origins[slot], add_fns[slot]);
  } else if (type == u"Accessory") {
    // 饰品按 vslot 落到对应的身体槽位：帽子(Cp)、披风(Sr)、鞋(So)……
    if (vslot_has(u"Cp")) {
      toggle(s.cap_deco, g_deco_snapshot.cap,
             &CharacterGameInstance::AddCapDeco);
    } else if (vslot_has(u"Sr")) {
      toggle(s.cape_deco, g_deco_snapshot.cape,
             &CharacterGameInstance::AddCapeDeco);
    } else if (vslot_has(u"Ma")) {
      toggle(s.coat_deco, g_deco_snapshot.coat,
             &CharacterGameInstance::AddCoatDeco);
    } else if (vslot_has(u"So")) {
      toggle(s.shoes_deco, g_deco_snapshot.shoes,
             &CharacterGameInstance::AddShoesDeco);
    } else if (vslot_has(u"Gl") || vslot_has(u"Gv")) {
      toggle(s.glove_deco, g_deco_snapshot.glove,
             &CharacterGameInstance::AddGloveDeco);
    } else if (vslot_has(u"Pn")) {
      toggle(s.pant_deco, g_deco_snapshot.pant,
             &CharacterGameInstance::AddPantsDeco);
    } else if (vslot_has(u"Wp")) {
      toggle(s.weapon_deco, g_deco_snapshot.weapon,
             &CharacterGameInstance::AddWeaponDeco);
    } else {
      // 脸饰 / 眼饰 / 耳饰按 islot 各占一个槽（AddAccessoryDeco 也按 islot 归位）。
      switch (EquipGameInstance::LoadAccessoryPart(id)) {
        case EquipGameInstance::AccessoryPart::kFace:
          toggle(s.face_accessory_deco, g_deco_snapshot.face_accessory,
                 &CharacterGameInstance::AddAccessoryDeco);
          break;
        case EquipGameInstance::AccessoryPart::kEye:
          toggle(s.eye_accessory_deco, g_deco_snapshot.eye_accessory,
                 &CharacterGameInstance::AddAccessoryDeco);
          break;
        default:
          toggle(s.accessory_deco, g_deco_snapshot.accessory,
                 &CharacterGameInstance::AddAccessoryDeco);
          break;
      }
    }
  }
}

SDL_FPoint FindNearestSp(SDL_FPoint from) {
  SDL_FPoint best = from;
  float best_dist = -1.0f;
  for (auto it = PortalGameInstance::data_.begin();
       it != PortalGameInstance::data_.end(); ++it) {
    if (it->second.pn != u"sp") {
      continue;
    }
    float dx = it->second.pos.x - from.x;
    float dy = it->second.pos.y - from.y;
    float d = dx * dx + dy * dy;
    if (best_dist < 0.0f || d < best_dist) {
      best_dist = d;
      best = it->second.pos;
    }
  }
  if (best_dist >= 0.0f) {
    // maplegd 商城退出走 set_field 的 sp 落点，同样按 SPAWN_RAISE = 10
    // 让角色从传送门上方 10px 落下。
    best.y -= 10;
  }
  return best;
}

wz::Node* FindBackgrnd() {
  return WzResource::ui_->find(u"CashShopUI.img/backgrnd");
}

SDL_FPoint LoadWh() {
  static const auto backgrnd = WzResource::LoadTexture(FindBackgrnd());
  return SDL_FPoint{static_cast<float>(backgrnd->w),
                    static_cast<float>(backgrnd->h)};
}

SDL_FPoint LoadOrigin(wz::Node* node) {
  if (node == nullptr) {
    return {0, 0};
  }
  auto* origin = node->get_child(u"origin");
  if (origin != nullptr && origin->type == wz::Type::Vector2D) {
    auto v = static_cast<wz::Property<wz::WzVec2D>*>(origin)->get();
    return {static_cast<float>(-v.x), static_cast<float>(-v.y)};
  }
  return {0, 0};
}

wz::Node* FindUi(const std::u16string& path) {
  return WzResource::ui_->find(u"CashShopUI.img/" + path);
}

// 静态整图的固定位置（UI/CashShopUI.img 图内坐标，不含 g_cash_shop_pos）。
// 这些值来自 maplegd 的 CashShopUI 布局快照：中文覆盖素材自带的 origin 已经整体
// 右移过 6px，如果继续按各图自己的 origin 画，右面板背景和里面的 tab/搜索框会错开 6px。
const std::flat_map<std::u16string, SDL_FPoint>& FixedPositions() {
  static const std::flat_map<std::u16string, SDL_FPoint> kPositions = {
      {u"preview/backgrnd", {170.0f, 53.0f}},
      {u"cashLocker/backgrnd", {170.0f, 400.0f}},
      {u"itemInven/backgrnd", {170.0f, 550.0f}},
      {u"context/backgrnd", {443.0f, 53.0f}},
      {u"cashLocker/layer:searchBack", {183.0f, 436.0f}},
      {u"cashLocker/canvas:itemSlot", {183.0f, 460.0f}},
      {u"itemInven/layer:searchBack", {183.0f, 616.0f}},
      {u"itemInven/canvas:itemSlot", {183.0f, 640.0f}},
      {u"context/layer:searchBackgrnd", {459.0f, 157.0f}},
      {u"context/layer:noResultsFound", {783.0f, 373.0f}},
      {u"preview/layer:preview_back0", {183.0f, 121.0f}},
  };
  return kPositions;
}

bool FixedPosition(const std::u16string& path, SDL_FPoint* pos) {
  const auto& table = FixedPositions();
  auto it = table.find(path);
  if (it == table.end()) {
    return false;
  }
  *pos = it->second;
  return true;
}

// 面板按钮的固定位置（按钮 normal/0 图的左上角，图内坐标）。
// 同样取自 maplegd 的布局；命中判定也走这张表，保证和绘制一致。
const std::flat_map<std::u16string, SDL_FPoint>& ButtonPositions() {
  static const std::flat_map<std::u16string, SDL_FPoint> kPositions = {
      {u"preview/button:preview_back", {186.0f, 124.0f}},
      {u"preview/button:zoom", {213.0f, 124.0f}},
      {u"preview/button:petOn", {186.0f, 273.0f}},
      {u"preview/button:petOff", {186.0f, 273.0f}},
      {u"preview/button:playAction", {404.0f, 273.0f}},
      {u"preview/button:chat", {391.0f, 299.0f}},
      {u"preview/button:prev", {181.0f, 330.0f}},
      {u"preview/button:next", {419.0f, 330.0f}},
      {u"preview/button:default", {182.0f, 369.0f}},
      {u"preview/button:takeoff", {243.0f, 369.0f}},
      {u"preview/button:buyall", {348.0f, 369.0f}},
      {u"cashLocker/button:moveToInven", {386.0f, 436.0f}},
      {u"cashLocker/button:destroy", {408.0f, 436.0f}},
      {u"itemInven/button:moveToLocker", {408.0f, 616.0f}},
      {u"context/button:chargeCash", {527.0f, 702.0f}},
      {u"context/button:checkCash", {483.0f, 705.0f}},
      {u"context/button:coupon", {888.0f, 698.0f}},
      {u"context/button:probability", {951.0f, 697.0f}},
      {u"context/button:help", {450.0f, 715.0f}},
      {u"context/button:exit", {1026.0f, 707.0f}},
  };
  return kPositions;
}

// 按钮的位置：优先查表，表里没有的（试穿/结算弹窗里的按钮）才回落到 WZ origin。
SDL_FPoint ButtonPos(const std::u16string& base, wz::Node* node) {
  const auto& table = ButtonPositions();
  auto it = table.find(base);
  if (it != table.end()) {
    return it->second;
  }
  return LoadOrigin(node);
}

void DrawUi(const std::u16string& path, float dx = 0.0f, float dy = 0.0f) {
  auto* node = FindUi(path);
  if (node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  SDL_FPoint pos{0.0f, 0.0f};
  if (!FixedPosition(path, &pos)) {
    pos = LoadOrigin(node);
  }
  SDL_FRect dst{g_cash_shop_pos.x + pos.x + dx, g_cash_shop_pos.y + pos.y + dy,
                static_cast<float>(texture->w), static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &dst);
}

void RenderPanel(const std::u16string& path) {
  auto* node = FindUi(path);
  if (node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  SDL_FPoint panel_pos{0.0f, 0.0f};
  if (!FixedPosition(path, &panel_pos)) {
    panel_pos = LoadOrigin(node);
  }
  SDL_FRect pos_rect = {
      g_cash_shop_pos.x + panel_pos.x,
      g_cash_shop_pos.y + panel_pos.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}

bool MouseIn(float x, float y, float w, float h) {
  if (g_hover_blocked) {
    return false;
  }
  SDL_FRect r{x, y, w, h};
  SDL_FPoint mouse{Window::mouse_pos_.x, Window::mouse_pos_.y};
  return SDL_PointInRectFloat(&mouse, &r);
}

void DrawTextureAt(SDL_Texture* texture, float x, float y) {
  if (texture == nullptr) {
    return;
  }
  SDL_FRect dst{x, y, static_cast<float>(texture->w),
                static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &dst);
}

void DrawTextureAt(const std::u16string& path, float x, float y) {
  auto* node = FindUi(path);
  if (node == nullptr) {
    return;
  }
  DrawTextureAt(WzResource::LoadTexture(node), x, y);
}

// 鼠标左键当前是否按下（画按钮时用来取 pressed 图）。
bool MouseDown() {
  return (Window::mouse_state_ & SDL_BUTTON_LMASK) != 0;
}

// [disabled] 为真时画 disabled 图、不做 hover（maplegd 的 TextureButton.disabled）。
void RenderButtonState(const std::u16string& base, bool disabled) {
  auto* normal = FindUi(base + u"/normal/0");
  if (normal == nullptr) {
    return;
  }
  const auto npos = ButtonPos(base, normal);
  auto* ntex = WzResource::LoadTexture(normal);
  if (ntex == nullptr) {
    return;
  }
  // 按钮三种状态：normal / mouseOver / pressed（WZ 里都有对应素材）。
  auto* node = normal;
  if (disabled) {
    auto* off = FindUi(base + u"/disabled/0");
    if (off != nullptr) {
      node = off;
    }
  } else {
    bool hover =
        MouseIn(g_cash_shop_pos.x + npos.x, g_cash_shop_pos.y + npos.y,
                static_cast<float>(ntex->w), static_cast<float>(ntex->h));
    if (hover) {
      if (MouseDown()) {
        node = FindUi(base + u"/pressed/0");
      }
      if (node == nullptr || node == normal) {
        auto* over = FindUi(base + u"/mouseOver/0");
        if (over != nullptr) {
          node = over;
        }
      }
    }
  }
  if (node == nullptr) {
    node = normal;
  }
  auto* t = WzResource::LoadTexture(node);
  if (t == nullptr) {
    t = ntex;
  }
  // 所有状态都用 normal 的位置（各状态素材尺寸相同，只是贴图不同）。
  // 按钮位置取整，避免落在半像素上模糊。
  SDL_FRect pos_rect{std::floor(g_cash_shop_pos.x + npos.x),
                     std::floor(g_cash_shop_pos.y + npos.y),
                     static_cast<float>(t->w), static_cast<float>(t->h)};
  Window::Render(t, nullptr, &pos_rect);
}

void RenderButton(const std::u16string& base) {
  RenderButtonState(base, false);
}


std::u16string ToU16(const std::string& s) {
  return std::u16string(s.begin(), s.end());
}

std::u16string Money(int64_t value) {
  std::string s = std::to_string(value);
  std::string out;
  int n = 0;
  for (int i = static_cast<int>(s.size()) - 1; i >= 0; --i) {
    out.push_back(s[i]);
    ++n;
    if (n % 3 == 0 && i > 0) {
      out.push_back(',');
    }
  }
  std::reverse(out.begin(), out.end());
  return ToU16(out);
}

std::u16string Num(int64_t value) {
  return ToU16(std::to_string(value));
}

void LoadFont(uint8_t size, SDL_Color color) {
  Freetype::LoadSize(size);
  Freetype::LoadColor(color.r, color.g, color.b, color.a);
}

void TextCenterAt(const std::u16string& text, float cx, float cy, uint8_t size,
                  SDL_Color color) {
  if (text.empty()) {
    return;
  }
  LoadFont(size, color);
  float w = Freetype::LoadW(text);
  float lh = Freetype::LoadLh();
  Freetype::DrawLine(text, cx - w / 2.0f, cy - lh * 0.65f);
}

void TextCenterRect(const std::u16string& text, float x, float y, float w,
                    float h, uint8_t size, SDL_Color color) {
  if (text.empty()) {
    return;
  }
  LoadFont(size, color);
  float tw = Freetype::LoadW(text);
  float lh = Freetype::LoadLh();
  Freetype::DrawLine(text, x + (w - tw) / 2.0f, y + h / 2.0f - lh * 0.65f);
}

void TextLeft(const std::u16string& text, float x, float y, uint8_t size,
              SDL_Color color) {
  if (text.empty()) {
    return;
  }
  LoadFont(size, color);
  Freetype::DrawLine(text, x, y);
}

void TextRight(const std::u16string& text, float right, float y, uint8_t size,
               SDL_Color color) {
  if (text.empty()) {
    return;
  }
  LoadFont(size, color);
  float w = Freetype::LoadW(text);
  Freetype::DrawLine(text, right - w, y);
}

std::u16string Ellipsis(const std::u16string& text, float max_w) {
  if (Freetype::LoadW(text) <= max_w) {
    return text;
  }
  std::u16string out = text;
  while (!out.empty() && Freetype::LoadW(out + u"...") > max_w) {
    out.pop_back();
  }
  return out + u"...";
}

void TextCenterBox(const std::u16string& text, float left, float right,
                   float top, float bottom, uint8_t size, SDL_Color color) {
  if (text.empty()) {
    return;
  }
  LoadFont(size, color);
  auto fit = Ellipsis(text, (right - left) - 10.0f);
  float tw = Freetype::LoadW(fit);
  float lh = Freetype::LoadLh();
  Freetype::DrawLine(fit, left + ((right - left) - tw) / 2.0f,
                     (top + bottom) / 2.0f - lh * 0.65f);
}


// ---------------------------------------------------------------------------
// 商品目录：直接扫 WZ 里的现金道具，不再读 Etc.wz/Commodity.img，也不再用
// CashShopCategory.img 的 commoditySN / scope 列表筛选。
//   - Item.wz/Cash/<组>.img：05xxxxxx 现金道具（每个 item 节点一条）
//   - Item.wz/Pet/<7 位 id>.img：宠物道具（补 0 成 0500xxxx）
//   - Item.wz/Special/0910.img：现金礼包（09xxxxxx）
//   - Character.wz/<槽位>/<id>.img：现金装备，按 ID 前缀认（01007 帽子、01047 上衣、
//     01057 套服、01067 裤子、01077 鞋子、01087 手套、01107 披风、01112 戒指、
//     01702 武器、01017/01027/01037 脸饰眼饰、01802 宠物装备……）
// 道具按 5 位 ID 前缀归到 CashShopCategory 的页签/二级分类（只借用它的名字）；
// 对不上任何分类的落到 Main(0,0)。
// ---------------------------------------------------------------------------
struct CashCommodity {
  int sn = 0;
  int item_id = 0;
  std::u16string id;
  std::u16string name;
  int price = 0;
  int count = 1;
  // 使用期限（天，0 = 永久）：购买时折算成道具的过期时刻。
  int period = 0;
  int priority = 0;
  // Class：0 = NEW，2 = HOT（其余不上角标）。
  int class_tag = -1;
  int limit = 0;
  int limit_max = 1;
  int gender = 2;
  int req_lev = 0;
  int scope = 0;
  int term_start = 0;
  int term_end = 0;
  bool on_sale = false;
};

struct CashSubTab {
  std::u16string name;
  // CashShopCategory.img 的 scope 列表：commodity SN / 100000 % 1000（maplegd
  // CashShopData.get_category_code）。目前只有 Atmospheric Effect（303）用到。
  std::vector<int> scopes;
};

struct CashTab {
  std::u16string name;
  std::vector<CashSubTab> subs;
};

std::vector<CashCommodity> g_commodities;
std::vector<CashTab> g_tabs;
// 每个二级分类里装的道具下标（扫描顺序 = 道具 ID 顺序）。
std::vector<std::vector<std::vector<int>>> g_sub_items;
// 时装页补齐的点装子分类（WZ 的 CashShopCategory 只有 Hats..Shoes）。
struct FashionSubTab {
  const char16_t* name;
  int index = -1;
};
std::vector<FashionSubTab> g_fashion_subs = {
    {u"Weapon"}, {u"Glove"}, {u"Cape"},
    {u"Shield"}, {u"Ring"},  {u"Accessory"}};
int g_fashion_tab = 3;

int FashionSubIndex(const char16_t* name) {
  for (const auto& sub : g_fashion_subs) {
    if (std::u16string(sub.name) == name) {
      return sub.index;
    }
  }
  return -1;
}
std::vector<SDL_Texture*> g_commodity_icons;
std::vector<bool> g_commodity_icon_loaded;
std::vector<bool> g_commodity_name_loaded;
bool g_commodities_loaded = false;

int g_active_tab = 0;
// 当前二级分类；0 是默认项，-1 表示没有二级分类。
int g_sub_category = 0;
int g_page = 0;

int g_item_inven_tab = 0;

int g_locker_scroll = 0;
int g_item_inven_scroll = 0;

// 钱包：售价固定为 0，这里只按 UI 展示，不参与结算。
int64_t g_nx_balance = 0;
int64_t g_leaf_point_balance = 0;

int ReadIntChild(wz::Node* node, const char16_t* key, int def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int>*>(child)->get();
}

std::u16string ReadStringChild(wz::Node* node, const char16_t* key) {
  if (node == nullptr) {
    return {};
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::String) {
    return {};
  }
  return static_cast<wz::Property<std::u16string>*>(child)->get();
}

// 分类页签 / 二级分类的显示名。WZ（Etc.wz/CashShopCategory.img）里存的是英文，
// 这里用 String_cn/String_en.img 的 cash/cat/<英文名> 覆盖成当前语言；
// 页签匹配逻辑仍然按 WZ 里的英文名比较（例如 Fashion），所以只改显示。
std::u16string CategoryLabel(const std::u16string& wz_name) {
  if (wz_name.empty()) {
    return wz_name;
  }
  return WzResource::LoadMSString(u"cash/cat/" + wz_name, wz_name);
}

// 点卷的货币单位（商城里写成 "1,000 NX" / "1,000 点卷"）。
std::u16string NxUnit() {
  return WzResource::LoadMSString(u"cash/nxUnit", u"NX");
}

std::u16string PadItemId(int item_id) {
  std::u16string u = ToU16(std::to_string(item_id));
  if (u.size() < 8) {
    u.insert(0, 8 - u.size(), u'0');
  }
  return u;
}

std::u16string LoadItemName(const std::u16string& id8) {
  if (WzResource::string_ == nullptr) {
    return {};
  }
  std::u16string raw = id8;
  auto first = raw.find_first_not_of(u'0');
  if (first == std::u16string::npos) {
    return {};
  }
  raw = raw.substr(first);
  // 02/03/04/05/09/50 是道具图里的分类；名字在对应的 String.img 下。装备（01 开头
  // 等）不走这几张图，直接查 Eqp.img/ClassicWorld，省掉每件 5 次必然 miss 的查找。
  const std::u16string type2 = id8.substr(0, 2);
  // 现金礼包（09）：名字直接挂在 Special/0910.img/<7 位 id>/name 上。
  if (type2 == u"09") {
    for (const char16_t* img : {u"Special/0910.img/", u"Special/0900.img/"}) {
      auto* node = WzResource::item_->find(std::u16string(img) + raw + u"/name");
      if (node != nullptr && node->type == wz::Type::String) {
        return static_cast<wz::Property<std::u16string>*>(node)->get();
      }
    }
    return {};
  }
  const bool is_item = type2 == u"02" || type2 == u"03" || type2 == u"04" ||
                       type2 == u"05" || type2 == u"50";
  if (is_item) {
    for (const char16_t* img : {u"Cash.img/", u"Pet.img/", u"Ins.img/",
                                u"Consume.img/", u"Etc.img/Etc/",
                                u"Etc.img/"}) {
      auto name = ReadStringChild(
          WzResource::LoadStringNode(std::u16string(img) + raw), u"name");
      if (!name.empty()) {
        return name;
      }
    }
    return {};
  }
  auto* eqp = WzResource::LoadStringNode(u"Eqp.img/ClassicWorld");
  if (eqp != nullptr) {
    for (const auto& pair : *eqp->get_children()) {
      auto name = ReadStringChild(eqp->find(pair.first + u"/" + raw), u"name");
      if (!name.empty()) {
        return name;
      }
    }
  }
  return {};
}

// 商品图标画布：和背包/Tooltip 取 icon 的路径完全一致，先 info/icon，再
// info/iconRaw；现金礼包（09）的 icon 挂在 Special/0910.img/<7 位 id>/icon 上；
// 装备/点装走 Character.wz/<槽>/<id>.img/info。找不到返回 nullptr。
// 「上不上架」和「画不画得出来」共用这一个入口，两边口径不会跑偏。
wz::Node* CommodityIconNode(const std::u16string& raw_id) {
  std::u16string id = raw_id;
  if (id.size() < 8) {
    id.insert(0, 8 - id.size(), u'0');
  }
  auto type = ItemGameInstance::LoadItemType(id);
  if (type == u"Cash" || type == u"Consume" || type == u"Etc" ||
      type == u"Ins" || type == u"Pet") {
    auto* info = ItemGameInstance::LoadItemInfo(id, 0);
    if (info != nullptr) {
      for (const char16_t* key : {u"icon", u"iconRaw"}) {
        auto* canvas = info->get_child(key);
        if (canvas != nullptr && canvas->type == wz::Type::Canvas) {
          return canvas;
        }
      }
    }
  }
  // 现金礼包（09）：icon 直接挂在 Special/0910.img/<7 位 id>/icon 上。
  if (id.starts_with(u"09") && WzResource::item_ != nullptr) {
    std::u16string raw = id;
    auto first = raw.find_first_not_of(u'0');
    if (first != std::u16string::npos) {
      raw = raw.substr(first);
      for (const char16_t* img : {u"Special/0910.img/", u"Special/0900.img/"}) {
        auto* node =
            WzResource::item_->find(std::u16string(img) + raw + u"/icon");
        if (node != nullptr && node->type == wz::Type::Canvas) {
          return node;
        }
      }
    }
  }
  auto* equip = EquipGameInstance::LoadEquipInfo(id);
  if (equip != nullptr) {
    for (const char16_t* key : {u"icon", u"iconRaw"}) {
      auto* canvas = equip->get_child(key);
      if (canvas != nullptr && canvas->type == wz::Type::Canvas) {
        return canvas;
      }
    }
  }
  return nullptr;
}

SDL_Texture* LoadCommodityIcon(const std::u16string& id) {
  return WzResource::LoadTexture(CommodityIconNode(id));
}

bool IsNumberKey(const std::u16string& key) {
  return !key.empty() && std::ranges::all_of(key, [](char16_t c) {
    return c >= u'0' && c <= u'9';
  });
}

int KeyNumber(const std::u16string& key) {
  int value = 0;
  for (char16_t c : key) {
    value = value * 10 + static_cast<int>(c - u'0');
  }
  return value;
}

// 时装页补点装子分类：武器、手套、披风、盾牌、戒指、脸饰/眼饰。人物的所有点券
// 装扮都归时装页，不再散落到 Main。
void AddFashionSubTabs() {
  for (int i = 0; i < static_cast<int>(g_tabs.size()); ++i) {
    if (g_tabs[i].name != u"Fashion") {
      continue;
    }
    g_fashion_tab = i;
    auto& subs = g_tabs[i].subs;
    for (auto& extra : g_fashion_subs) {
      int found = -1;
      for (int j = 0; j < static_cast<int>(subs.size()); ++j) {
        if (subs[j].name == extra.name) {
          found = j;
          break;
        }
      }
      if (found < 0) {
        found = static_cast<int>(subs.size());
        subs.push_back(CashSubTab{extra.name});
      }
      extra.index = found;
    }
    return;
  }
}

// 标签页和二级分类的名字（道具不按它的 commoditySN / scope 列表筛选）。
void LoadCashTabs() {
  g_tabs.clear();
  if (WzResource::etc_ == nullptr) {
    return;
  }
  auto* root = WzResource::etc_->find(u"CashShopCategory.img");
  if (root == nullptr || root->get_children() == nullptr) {
    return;
  }
  std::vector<std::pair<int, wz::Node*>> categories;
  for (auto it = root->get_children()->begin();
       it != root->get_children()->end(); ++it) {
    if (!IsNumberKey(it->first)) {
      continue;
    }
    for (auto* node : it->second) {
      categories.emplace_back(KeyNumber(it->first), node);
    }
  }
  std::ranges::sort(categories, {}, &std::pair<int, wz::Node*>::first);
  for (auto& [index, node] : categories) {
    CashTab tab;
    tab.name = ReadStringChild(node, u"name");
    std::vector<std::pair<int, wz::Node*>> subs;
    if (node->get_children() != nullptr) {
      for (auto it = node->get_children()->begin();
           it != node->get_children()->end(); ++it) {
        if (!IsNumberKey(it->first)) {
          continue;
        }
        for (auto* sub : it->second) {
          subs.emplace_back(KeyNumber(it->first), sub);
        }
      }
    }
    std::ranges::sort(subs, {}, &std::pair<int, wz::Node*>::first);
    for (auto& [sub_index, sub] : subs) {
      CashSubTab entry;
      entry.name = ReadStringChild(sub, u"name");
      // scope: {0: 303, ...} —— 这个二级分类装的是哪些 SN 段（SN / 100000 % 1000）。
      auto* scope_node = sub == nullptr ? nullptr : sub->get_child(u"scope");
      if (scope_node != nullptr && scope_node->get_children() != nullptr) {
        for (auto it = scope_node->get_children()->begin();
             it != scope_node->get_children()->end(); ++it) {
          for (auto* value : it->second) {
            if (value != nullptr && value->type == wz::Type::Int) {
              entry.scopes.push_back(
                  static_cast<wz::Property<int>*>(value)->get());
            }
          }
        }
      }
      tab.subs.push_back(std::move(entry));
    }
    g_tabs.push_back(std::move(tab));
  }
}

int ParseItemId(const std::u16string& digits) {
  int id = 0;
  for (char16_t c : digits) {
    if (c < u'0' || c > u'9') {
      return 0;
    }
    id = id * 10 + static_cast<int>(c - u'0');
  }
  return id;
}

// 5 位道具 ID 前缀 -> (tab, sub)，见文件头的表。
std::pair<int, int> ClassifyCashItem(const std::u16string& id8) {
  static const std::flat_map<std::u16string, std::pair<int, int>> kTable = {
      {u"01007", {3, 0}},   // Fashion / Hats
      {u"01055", {3, 1}},   // Fashion / Outfits（少量点券套服）
      {u"01056", {3, 1}},
      {u"01057", {3, 1}},   // Fashion / Outfits
      {u"01045", {3, 2}},   // Fashion / Tops（少量点券上衣）
      {u"01046", {3, 2}},
      {u"01047", {3, 2}},   // Fashion / Tops
      {u"01067", {3, 3}},   // Fashion / Bottoms
      {u"01077", {3, 4}},   // Fashion / Shoes
      {u"05150", {4, 0}},   // Beauty / Hairstyles
      {u"05152", {4, 1}},   // Beauty / Faces
      {u"05151", {4, 2}},   // Beauty / Misc
      {u"05153", {4, 2}},
      {u"05154", {4, 2}},
      {u"05000", {5, 0}},   // Pets / Pets
      {u"01802", {5, 1}},   // Pets / Pet Equip
      {u"05170", {5, 2}},   // Pets / Pet Care
      {u"05180", {5, 2}},
      {u"05190", {5, 2}},
      {u"05050", {6, 0}},   // Utility / Convenience
      {u"05051", {6, 0}},
      {u"05130", {6, 0}},
      {u"05140", {6, 0}},
      {u"05552", {6, 0}},
      {u"05553", {6, 0}},
      {u"05680", {6, 0}},
      {u"05070", {6, 1}},   // Utility / Social
      {u"05120", {6, 2}},   // Utility / Atmospheric Effect
      {u"05222", {2, 0}},   // Special / Mystery Fashion Crate
      {u"09100", {1, 0}},   // Seasonal / Packages
  };
  const std::u16string prefix = id8.substr(0, 5);
  // 人物的点券装扮（武器/手套/披风/盾牌/戒指/脸饰眼饰）都归时装页。
  static const struct {
    const char16_t* prefix;
    const char16_t* sub;
  } kFashionPrefixes[] = {
      {u"01702", u"Weapon"},    {u"01087", u"Glove"},
      {u"01107", u"Cape"},      {u"01097", u"Shield"},
      {u"01112", u"Ring"},      {u"01017", u"Accessory"},
      {u"01027", u"Accessory"}, {u"01037", u"Accessory"},
  };
  for (const auto& entry : kFashionPrefixes) {
    if (prefix == entry.prefix) {
      const int sub = FashionSubIndex(entry.sub);
      return sub < 0 ? std::pair<int, int>{0, 0}
                     : std::pair<int, int>{g_fashion_tab, sub};
    }
  }
  auto it = kTable.find(prefix);
  if (it != kTable.end()) {
    return it->second;
  }
  return {0, 0};
}

bool HasCanvasChild(wz::Node* node, const char16_t* key) {
  if (node == nullptr) {
    return false;
  }
  auto* child = node->get_child(key);
  return child != nullptr && child->type == wz::Type::Canvas;
}

// 扫到的道具必须真的有图像：没有图像的卡片在格子里就是一块空白，直接不上架。
// 判据不是「有没有 icon 节点」而是「跟完 _inlink/_outlink 之后还是不是一块
// 大于 1x1 的画布」—— 新版资源把没有图的槽位压成一块 1x1 占位画布，
// 典型就是 Item.wz/Cash/0512.img 的 05120097 / 05120098 / 05120099
// （path 是 MapHelper/weather/none，名字和图标都没有），只判节点存在会放它们进来。
bool HasScannedIcon(const std::u16string& id8) {
  // 装备（01xxxxxx）的图标在 Character.wz 里，一件一张 .img。进商城时
  // LoadCommodities 会同步扫完整张目录，这里若逐件走 CommodityIconNode，
  // 就会在主线程把几百张装备图全部解析一遍（实测卡住数分钟）。点装本来
  // 都带 icon，沿用旧的快速放行，等真正画到那一页时再懒加载贴图。
  if (id8.starts_with(u"01")) {
    return true;
  }
  return WzResource::HasCanvasArt(CommodityIconNode(id8));
}

void AddScannedCommodity(const std::u16string& digits) {
  std::u16string id8 = digits;
  if (id8.size() < 8) {
    id8.insert(0, 8 - id8.size(), u'0');
  }
  if (id8.size() != 8) {
    return;
  }
  if (!HasScannedIcon(id8)) {
    return;
  }
  const int item_id = ParseItemId(id8);
  if (item_id == 0) {
    return;
  }
  const auto [tab, sub] = ClassifyCashItem(id8);
  if (tab < 0 || tab >= static_cast<int>(g_sub_items.size())) {
    return;
  }
  auto& subs = g_sub_items[tab];
  if (sub < 0 || sub >= static_cast<int>(subs.size())) {
    return;
  }
  CashCommodity c;
  // 没有 commodity SN，用道具 ID 当唯一键（购买次数记录也用它）。
  c.sn = item_id;
  c.item_id = item_id;
  c.id = id8;
  c.price = 0;
  c.count = 1;
  c.limit = 0;
  c.limit_max = 1;
  c.period = 0;
  c.class_tag = -1;
  c.gender = 2;
  c.req_lev = 0;
  subs[sub].push_back(static_cast<int>(g_commodities.size()));
  g_commodities.push_back(std::move(c));
}

std::vector<std::u16string> DirectoryChildren(wz::Node* dir) {
  std::vector<std::u16string> names;
  if (dir == nullptr || dir->get_children() == nullptr) {
    return names;
  }
  for (const auto& [name, list] : *dir->get_children()) {
    names.push_back(name);
  }
  std::ranges::sort(names);
  return names;
}

// ---------------------------------------------------------------------------
// Etc/Commodity.img：真正上架的商品表（maplegd cash_shop_data.gd 的同名数据源）。
// 每个 <key> 下是 {SN, ItemId, Count, Price, Period, Priority, Gender, Class,
// ReqLEV, Limit, LimitMax, OnSale, termStart, termEnd}。
// sdlMS 的目录整体上还是「扫 WZ 猜」，只有 scope 指定的二级分类（见
// ApplyCommodityScopeTab）读这张表 —— 那些格子按道具 ID 前缀根本猜不出来。
// ---------------------------------------------------------------------------
std::vector<CashCommodity> LoadCommodityImg() {
  std::vector<CashCommodity> out;
  if (WzResource::etc_ == nullptr) {
    return out;
  }
  auto* root = WzResource::etc_->find(u"Commodity.img");
  if (root == nullptr || root->get_children() == nullptr) {
    return out;
  }
  for (auto it = root->get_children()->begin();
       it != root->get_children()->end(); ++it) {
    if (!IsNumberKey(it->first)) {
      continue;
    }
    for (auto* node : it->second) {
      if (node == nullptr) {
        continue;
      }
      CashCommodity c;
      c.sn = ReadIntChild(node, u"SN", 0);
      c.item_id = ReadIntChild(node, u"ItemId", 0);
      if (c.sn <= 0 || c.item_id <= 0) {
        continue;
      }
      // SN / 100000 % 1000：maplegd CashShopData.get_category_code。
      c.scope = c.sn / 100000 % 1000;
      c.id = PadItemId(c.item_id);
      c.count = std::max(1, ReadIntChild(node, u"Count", 1));
      // 商城售价统一 0：Commodity.img 的 Price 一并不用（数据里 130300xxx 那 16 条
      // 天气道具原本带 300 / 3000 NX），结账本来也不扣款，价格只用于显示。
      c.price = 0;
      c.period = ReadIntChild(node, u"Period", 0);
      c.priority = ReadIntChild(node, u"Priority", 0);
      c.class_tag = ReadIntChild(node, u"Class", -1);
      c.gender = ReadIntChild(node, u"Gender", 2);
      c.req_lev = ReadIntChild(node, u"ReqLEV", 0);
      c.limit = ReadIntChild(node, u"Limit", 0);
      c.limit_max = std::max(1, ReadIntChild(node, u"LimitMax", 1));
      c.term_start = ReadIntChild(node, u"termStart", 0);
      c.term_end = ReadIntChild(node, u"termEnd", 0);
      c.on_sale = ReadIntChild(node, u"OnSale", 0) != 0;
      out.push_back(std::move(c));
    }
  }
  return out;
}

// 当前时间折成 maplegd 的 term 号（YYYYMMDDHH，UTC）。
int CommodityNowTerm() {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &now);
#else
  gmtime_r(&now, &tm);
#endif
  return (tm.tm_year + 1900) * 1000000 + (tm.tm_mon + 1) * 10000 +
         tm.tm_mday * 100 + tm.tm_hour;
}

// maplegd CashShopData.is_on_sale：OnSale != 0，且落在 termStart..termEnd 里
// （0 表示这一端不限）。
bool CommodityOnSale(const CashCommodity& c, int now) {
  if (!c.on_sale) {
    return false;
  }
  if (c.term_start != 0 && now < c.term_start) {
    return false;
  }
  if (c.term_end != 0 && now >= c.term_end) {
    return false;
  }
  return true;
}

// 把名字是 tab_sub_name 的二级分类整格换成 Commodity.img 里 scope 对得上的商品，
// 顺序照 maplegd CashShopData.get_sub_entries：先按 SN 升序取 scope 命中的，
// 再按 Priority 降序稳定排序。WZ 扫出来的同名格子整批替换掉。
void ApplyCommodityScopeTab(const char16_t* tab_sub_name) {
  int tab = -1;
  int sub = -1;
  for (int i = 0; i < static_cast<int>(g_tabs.size()) && tab < 0; ++i) {
    for (int j = 0; j < static_cast<int>(g_tabs[i].subs.size()); ++j) {
      if (g_tabs[i].subs[j].name == tab_sub_name) {
        tab = i;
        sub = j;
        break;
      }
    }
  }
  if (tab < 0 || sub < 0 || tab >= static_cast<int>(g_sub_items.size())) {
    return;
  }
  const auto scopes = g_tabs[tab].subs[sub].scopes;
  if (scopes.empty() || sub >= static_cast<int>(g_sub_items[tab].size())) {
    return;
  }
  const int now = CommodityNowTerm();
  std::vector<CashCommodity> picked;
  for (auto& c : LoadCommodityImg()) {
    if (!std::ranges::contains(scopes, c.scope)) {
      continue;
    }
    if (!CommodityOnSale(c, now)) {
      continue;
    }
    // 图标解析不出真图像的一律不上架（空图案卡片）。
    if (!HasScannedIcon(c.id)) {
      continue;
    }
    picked.push_back(std::move(c));
  }
  std::ranges::sort(picked, {}, &CashCommodity::sn);
  std::ranges::stable_sort(picked, [](const CashCommodity& a,
                                      const CashCommodity& b) {
    return a.priority > b.priority;
  });
  auto& sub_items = g_sub_items[tab][sub];
  sub_items.clear();
  for (auto& c : picked) {
    sub_items.push_back(static_cast<int>(g_commodities.size()));
    g_commodities.push_back(std::move(c));
  }
}

// 目录下每张图的 item 节点（Item.wz/Cash、Item.wz/Special/0910.img 用）。
void ScanImageChildren(wz::Files* files, const std::u16string& dir_path) {
  for (const auto& image_name : DirectoryChildren(files->find(dir_path))) {
    auto* image = files->find(dir_path + u"/" + image_name);
    for (const auto& name : DirectoryChildren(image)) {
      AddScannedCommodity(name);
    }
  }
}

// 图片名就是道具 ID 的资源（Item.wz/Pet/<7 位 id>.img）。
void ScanImageNames(wz::Files* files, const std::u16string& dir_path) {
  for (const auto& image_name : DirectoryChildren(files->find(dir_path))) {
    auto dot = image_name.find(u".img");
    if (dot == std::u16string::npos) {
      continue;
    }
    AddScannedCommodity(image_name.substr(0, dot));
  }
}

// 每个装备槽里 info/cash = 1 的道具 ID 前缀（对着 WZ 数据核过）：
// 01472 是普通拳套，不是点装武器，武器只有 01702。
struct CashEquipSlot {
  const char16_t* slot;
  std::vector<std::u16string> prefixes;
};

void ScanCashEquips() {
  if (WzResource::character_ == nullptr) {
    return;
  }
  static const std::vector<CashEquipSlot> kSlots = {
      {u"Cap", {u"01007"}},
      {u"Coat", {u"01045", u"01046", u"01047"}},
      {u"Longcoat", {u"01055", u"01056", u"01057"}},
      {u"Pants", {u"01067"}},
      {u"Shoes", {u"01077"}},
      {u"Glove", {u"01087"}},
      {u"Cape", {u"01107"}},
      {u"Shield", {u"01097"}},
      {u"Ring", {u"01112"}},
      {u"Weapon", {u"01702"}},
      {u"Accessory", {u"01017", u"01027", u"01037"}},
      {u"PetEquip", {u"01802"}},
  };
  for (const auto& entry : kSlots) {
    for (const auto& image_name :
         DirectoryChildren(WzResource::character_->find(entry.slot))) {
      const bool cash = std::ranges::any_of(
          entry.prefixes, [&](const std::u16string& prefix) {
            return image_name.starts_with(prefix);
          });
      if (!cash) {
        continue;
      }
      auto dot = image_name.find(u".img");
      if (dot == std::u16string::npos) {
        continue;
      }
      AddScannedCommodity(image_name.substr(0, dot));
    }
  }
}

void LoadCommodities() {
  if (g_commodities_loaded) {
    return;
  }
  g_commodities_loaded = true;
  LoadCashTabs();
  AddFashionSubTabs();
  g_sub_items.assign(g_tabs.size(), {});
  for (size_t tab = 0; tab < g_tabs.size(); ++tab) {
    g_sub_items[tab].resize(g_tabs[tab].subs.size());
  }
  if (WzResource::item_ != nullptr) {
    ScanImageChildren(WzResource::item_, u"Cash");
    ScanImageNames(WzResource::item_, u"Pet");
    auto* packs = WzResource::item_->find(u"Special/0910.img");
    for (const auto& name : DirectoryChildren(packs)) {
      AddScannedCommodity(name);
    }
  }
  ScanCashEquips();
  // Utility / Atmospheric Effect（CashShopCategory.img 的 scope 303）：
  // 这一格按道具 ID 前缀猜不出来 —— 真正上架的是 Commodity.img 里 130300xxx
  // 那 16 条（5120001..5120009 这 8 种天气道具 × 单卖 300 NX / 11 个一组 3000 NX），
  // 而 WZ 扫出来的是 05120000、05121000..05121005 一堆没上架的、
  // 外加 05120097..05120099 三条连图标和名字都没有的占位。maplegd 的
  // CashShopData.get_sub_entries 就是按 scope 码 + Priority 取这一页，照抄。
  ApplyCommodityScopeTab(u"Atmospheric Effect");
  // 按需求下架“组合包”这一整个二级 tab（推荐 / Seasonal -> Packages）。
  // 只清该 tab 的展示索引，保留 Commodity 数据和其他 tab 的商品；该 tab
  // 仍显示标题，只是列表为空。
  for (size_t tab = 0; tab < g_tabs.size(); ++tab) {
    for (size_t sub = 0; sub < g_tabs[tab].subs.size(); ++sub) {
      if (g_tabs[tab].name == u"Seasonal" &&
          g_tabs[tab].subs[sub].name == u"Packages") {
        g_sub_items[tab][sub].clear();
      }
    }
  }
  // 全商城售价统一硬编码 0（免费）：上面两条进货入口（扫 WZ / Commodity.img）
  // 各写各的字段，这里再兜一次，保证不会有任何一件漏出非 0 价格 —— 卡片价格
  // 按钮、购物车行、Check Out 合计都读这个 price。以后要恢复真价格，删掉这段
  // 并把两处 price 赋值改成读 Price 即可。
  for (auto& c : g_commodities) {
    c.price = 0;
  }
  g_commodity_icons.assign(g_commodities.size(), nullptr);
  g_commodity_icon_loaded.assign(g_commodities.size(), false);
  g_commodity_name_loaded.assign(g_commodities.size(), false);
}

// 当前二级分类里的道具下标。
const std::vector<int>& SubItems(int tab, int sub) {
  static const std::vector<int> kEmpty;
  if (tab < 0 || tab >= static_cast<int>(g_sub_items.size())) {
    return kEmpty;
  }
  if (sub < 0 || sub >= static_cast<int>(g_sub_items[tab].size())) {
    return kEmpty;
  }
  return g_sub_items[tab][sub];
}

const std::u16string& CommodityName(int index) {
  static const std::u16string kEmpty;
  if (index < 0 || index >= static_cast<int>(g_commodities.size())) {
    return kEmpty;
  }
  auto& name = g_commodities[index].name;
  if (name.empty() && !g_commodity_name_loaded[index]) {
    g_commodity_name_loaded[index] = true;
    name = LoadItemName(g_commodities[index].id);
  }
  return name;
}

SDL_Texture* CommodityIcon(int index) {
  if (index < 0 || index >= static_cast<int>(g_commodity_icons.size())) {
    return nullptr;
  }
  if (!g_commodity_icon_loaded[index]) {
    g_commodity_icon_loaded[index] = true;
    g_commodity_icons[index] = LoadCommodityIcon(g_commodities[index].id);
  }
  return g_commodity_icons[index];
}

void ShowCashShopNotice(const std::u16string& text) {
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kMinigameNotice;
  NoticeUiSystem::notice_text_ = text;
  NoticeUiSystem::Open();
}

std::vector<int> FilterCommodities() {
  std::vector<int> result;
  if (g_active_tab < 0 || g_active_tab >= static_cast<int>(g_tabs.size())) {
    return result;
  }
  const int sub = g_sub_category < 0 ? 0 : g_sub_category;
  result = SubItems(g_active_tab, sub);
  if (!g_search_text.empty()) {
    auto lower = [](std::u16string str) {
      for (auto& ch : str) {
        if (ch >= u'A' && ch <= u'Z') {
          ch = static_cast<char16_t>(ch - u'A' + u'a');
        }
      }
      return str;
    };
    const auto needle = lower(g_search_text);
    std::erase_if(result, [&](int index) {
      return lower(CommodityName(index)).find(needle) ==
                 std::u16string::npos &&
             lower(g_commodities[index].id).find(needle) ==
                 std::u16string::npos;
    });
  }
  return result;
}
int PageCount() {
  int total = static_cast<int>(FilterCommodities().size());
  return std::max(1, (total + kPageSize - 1) / kPageSize);
}

SDL_FPoint CardPos(int slot) {
  int col = slot % kGridCols;
  int row = slot / kGridCols;
  return {g_cash_shop_pos.x + kGridX +
              static_cast<float>(col) * (kCardW + kGridGapX),
          g_cash_shop_pos.y + kGridY +
              static_cast<float>(row) * (kCardH + kGridGapY)};
}

// 搜索框在屏幕上的矩形：context/layer:searchBackgrnd 的固定位置 (459,157)，
// 尺寸 104x19。
SDL_FRect SearchBarRect() {
  return SDL_FRect{g_cash_shop_pos.x + 459.0f, g_cash_shop_pos.y + 157.0f,
                   104.0f, 19.0f};
}

// SDL 的文本输入是 UTF-8，转成宽字符拼到搜索串上。
std::u16string Utf8ToU16(const char* text) {
  std::u16string out;
  if (text == nullptr) {
    return out;
  }
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (*p != 0) {
    uint32_t cp = 0;
    if (*p < 0x80) {
      cp = *p++;
    } else if ((*p & 0xE0) == 0xC0) {
      cp = static_cast<uint32_t>(p[0] & 0x1F) << 6;
      cp |= p[1] & 0x3F;
      p += 2;
    } else if ((*p & 0xF0) == 0xE0) {
      cp = static_cast<uint32_t>(p[0] & 0x0F) << 12;
      cp |= static_cast<uint32_t>(p[1] & 0x3F) << 6;
      cp |= p[2] & 0x3F;
      p += 3;
    } else if ((*p & 0xF8) == 0xF0) {
      cp = static_cast<uint32_t>(p[0] & 0x07) << 18;
      cp |= static_cast<uint32_t>(p[1] & 0x3F) << 12;
      cp |= static_cast<uint32_t>(p[2] & 0x3F) << 6;
      cp |= p[3] & 0x3F;
      p += 4;
    } else {
      break;
    }
    if (cp <= 0xFFFF) {
      out.push_back(static_cast<char16_t>(cp));
    } else {
      cp -= 0x10000;
      out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
      out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
    }
  }
  return out;
}

std::u16string LoadJobName() {
  auto& self = CharacterGameInstance::self_;
  if (self.job.empty()) {
    return {};
  }
  return JobSkillGameInstance::LoadJobName(self.job);
}

void RenderSceneBackdrop() {
  auto* node = FindUi(u"preview/layer:preview_back0");
  if (node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  SDL_Rect clip{static_cast<int>(g_cash_shop_pos.x + kSceneX),
                static_cast<int>(g_cash_shop_pos.y + kSceneY),
                static_cast<int>(kSceneW), static_cast<int>(kSceneH)};
  SDL_SetRenderClipRect(Window::renderer_, &clip);
  SDL_FRect dst{g_cash_shop_pos.x + kSceneX, g_cash_shop_pos.y + kSceneY,
                kSceneW, kSceneH};
  Window::Render(texture, nullptr, &dst);
  SDL_SetRenderClipRect(Window::renderer_, nullptr);
}

// 在格子右下角叠一个 Item.img/Cash（现金道具标记），和背包里一致。
// cell_x/cell_y 是格子左上角，cell_w/cell_h 是格子尺寸。
void RenderCashMark(float cell_x, float cell_y, float cell_w, float cell_h) {
  auto* node = WzResource::ui_->find(u"Item.img/Cash");
  if (node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  // 紧紧贴着格子右下角，不留内边距。
  SDL_FRect dst{cell_x + cell_w - static_cast<float>(texture->w),
                cell_y + cell_h - static_cast<float>(texture->h),
                static_cast<float>(texture->w),
                static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &dst);
}

void RenderPreviewPanel() {
  RenderSceneBackdrop();

  TextCenterBox(LoadJobName(), g_cash_shop_pos.x + kJobBoxL,
                g_cash_shop_pos.x + kJobBoxR, g_cash_shop_pos.y + kNameBoxT,
                g_cash_shop_pos.y + kNameBoxB, kFontSize, kTextDark);
  TextCenterBox(CharacterGameInstance::self_.name,
                g_cash_shop_pos.x + kNameBoxL, g_cash_shop_pos.x + kNameBoxR,
                g_cash_shop_pos.y + kNameBoxT, g_cash_shop_pos.y + kNameBoxB,
                kFontSize, kTextDark);

  RenderButton(u"preview/button:preview_back");
  RenderButton(u"preview/button:zoom");
  // 宠物开/关：有宠物且没藏起来时画 petOn，否则画 petOff（maplegd 的
  // `pet_on.visible = has_pet and not pet_hidden`，其余一律 petOff）。
  RenderButton(PetVisible() ? u"preview/button:petOn"
                            : u"preview/button:petOff");
  RenderButton(u"preview/button:playAction");
  RenderButton(u"preview/button:chat");
  RenderButton(u"preview/button:prev");
  RenderButton(u"preview/button:next");
  RenderButton(u"preview/button:default");
  RenderButton(u"preview/button:takeoff");
  RenderButton(u"preview/button:buyall");

  // preview 聊天输入框里的文字和光标（两者都按行高在框内垂直居中）。
  Freetype::LoadSize(12);
  const float line_h = Freetype::LoadLh();
  const float box_top = g_cash_shop_pos.y + kChatBoxT;
  // DrawChar 的 y 是行框顶部，字面比行框低 (line_h - bearing) 约 1.5px，
  // 这里补掉这段偏移，让字形本身在框内垂直居中。
  const float text_y = box_top + (kChatBoxH - line_h) / 2.0f - 2.5f;
  TextLeft(g_chat_input, g_cash_shop_pos.x + kChatBoxL + 3.0f, text_y, 12,
           SDL_Color{0, 0, 0, 255});
  if (g_edit_focus == EditFocus::kChat && (Window::dt_now_ / 500) % 2 == 0) {
    const float caret_x = g_cash_shop_pos.x + kChatBoxL + 3.0f +
                          Freetype::LoadW(g_chat_input);
    const float caret_h = line_h - 4.0f;
    SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 255);
    SDL_FRect caret{caret_x, box_top + (kChatBoxH - caret_h) / 2.0f, 1.0f,
                    caret_h};
    Window::FillRect(&caret);
  }

  // 试穿中的点装图标显示在 preview 下方那排格子里。
  const int preview_start = g_preview_offset;
  for (int i = 0; i < kPreviewSlotCount; ++i) {
    const int slot_index = preview_start + i;
    if (slot_index >= static_cast<int>(g_preview_items.size())) {
      break;
    }
    const auto& item_id = g_preview_items[slot_index];
    auto* icon = LoadCommodityIcon(item_id);
    if (icon == nullptr) {
      continue;
    }
    // 格子位置用窗口内下标 i（0..5），不能用列表下标，否则滚动后会画出格子。
    const float cell_x = g_cash_shop_pos.x + kPreviewSlotX +
                         static_cast<float>(i) * kPreviewSlotStride;
    const float cell_y = g_cash_shop_pos.y + kPreviewSlotY;
    SDL_FRect dst{
        cell_x + (kPreviewSlotSize - static_cast<float>(icon->w)) / 2.0f,
        cell_y + (kPreviewSlotSize - static_cast<float>(icon->h)) / 2.0f,
        static_cast<float>(icon->w), static_cast<float>(icon->h)};
    Window::Render(icon, nullptr, &dst);
    RenderCashMark(cell_x, cell_y, kPreviewSlotSize, kPreviewSlotSize);
  }
}


Scroll MakeScroll(int val, int count, int visible, float x, float y,
                  int length) {
  Scroll scroll(static_cast<uint32_t>(std::max(0, val)),
                static_cast<uint32_t>(std::max(0, count)), length,
                static_cast<uint32_t>(std::max(0, visible)));
  scroll.pos = {g_cash_shop_pos.x + x, g_cash_shop_pos.y + y};
  scroll.top = true;
  return scroll;
}

bool InScrollBar(float x, float y, int length) {
  return MouseIn(g_cash_shop_pos.x + x, g_cash_shop_pos.y + y, 15.0f,
                 static_cast<float>(length));
}

// 排序下拉（maplegd CashShopCombo）：按钮 87x18、当前项居中在 +44；
// 点开是一个 89 宽的列表，18px 一行，底色 #315573、悬停/当前项 #36AADD、
// 1px 黑边。面板 0 = 暂存区、1 = Item Inventory。
constexpr float kComboTextCenter = 44.0f;
constexpr float kComboW = 87.0f;
constexpr float kComboBoxW = 89.0f;
constexpr float kComboRowH = 18.0f;

const std::vector<std::u16string>& ComboOptions(int panel) {
  static const std::vector<std::u16string> kLocker = {u"Newest", u"NameDesc",
                                                      u"NameAsc"};
  static const std::vector<std::u16string> kInven = {u"Default", u"NameDesc",
                                                     u"NameAsc"};
  return (panel == 0) ? kLocker : kInven;
}

int& ComboValue(int panel) {
  return (panel == 0) ? g_locker_sort : g_item_inven_sort;
}

// 下拉按钮的左上角（图内坐标，取自 CashShopUI.img 的 combo:sort）。
SDL_FPoint ComboAt(int panel) {
  return (panel == 0) ? SDL_FPoint{294.0f, 436.0f} : SDL_FPoint{316.0f, 616.0f};
}

std::u16string ComboButtonPath(int panel) {
  return (panel == 0) ? u"cashLocker/combo:sort/button/"
                      : u"itemInven/combo:sort/button/";
}

SDL_FRect ComboButtonRect(int panel) {
  const auto at = ComboAt(panel);
  return SDL_FRect{g_cash_shop_pos.x + at.x, g_cash_shop_pos.y + at.y, kComboW,
                   kComboRowH};
}

SDL_FRect ComboListRect(int panel) {
  const auto at = ComboAt(panel);
  const auto& options = ComboOptions(panel);
  return SDL_FRect{g_cash_shop_pos.x + at.x,
                   g_cash_shop_pos.y + at.y + kComboRowH, kComboBoxW,
                   kComboRowH * static_cast<float>(options.size()) + 2.0f};
}

void RenderCombo(int panel) {
  const auto& options = ComboOptions(panel);
  const int value =
      std::clamp(ComboValue(panel), 0, static_cast<int>(options.size()) - 1);
  const auto rect = ComboButtonRect(panel);
  const auto path = ComboButtonPath(panel);
  const bool open = (g_open_combo == panel);
  const bool hover = !open && MouseIn(rect.x, rect.y, rect.w, rect.h);
  const char16_t* state = u"normal/1";
  if (open) {
    state = u"pressed/1";
  } else if (hover) {
    state = MouseDown() ? u"pressed/1" : u"mouseOver/1";
  }
  auto* node = FindUi(path + state);
  if (node == nullptr) {
    node = FindUi(path + u"normal/1");
  }
  auto* tex = node == nullptr ? nullptr : WzResource::LoadTexture(node);
  if (tex != nullptr) {
    SDL_FRect dst{rect.x + 1.0f, rect.y + 2.0f, static_cast<float>(tex->w),
                  static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &dst);
  }
  TextCenterRect(options[value], rect.x, rect.y + 2.0f, kComboBoxW, kComboRowH,
                 kFontSize, kTextWhite);
}

// 展开的列表要盖在面板之上，所以单独在 Render() 靠后的位置画。
void RenderComboList(int panel) {
  if (g_open_combo != panel) {
    return;
  }
  const auto& options = ComboOptions(panel);
  const int value = ComboValue(panel);
  const auto rect = ComboListRect(panel);
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 255);
  SDL_FRect border = rect;
  Window::FillRect(&border);
  for (int i = 0; i < static_cast<int>(options.size()); ++i) {
    SDL_FRect row{rect.x + 1.0f,
                  rect.y + 1.0f + kComboRowH * static_cast<float>(i),
                  rect.w - 2.0f, kComboRowH};
    const bool hot = MouseIn(row.x, row.y, row.w, row.h);
    if (hot) {
      SDL_SetRenderDrawColor(Window::renderer_, 54, 170, 221, 255);
    } else if (i == value) {
      SDL_SetRenderDrawColor(Window::renderer_, 74, 122, 160, 255);
    } else {
      SDL_SetRenderDrawColor(Window::renderer_, 49, 85, 115, 255);
    }
    Window::FillRect(&row);
    TextCenterRect(options[i], row.x, row.y, row.w, row.h, kFontSize,
                   kTextWhite);
  }
}

// 面板上的搜索框文字 + 光标（maplegd 用 LineEdit，这里自绘）。
void RenderPanelSearchText(const std::u16string& text, bool focused, float x,
                           float y, float w, float h) {
  LoadFont(12, SDL_Color{0, 0, 0, 255});
  const float line_h = Freetype::LoadLh();
  const float box_y = g_cash_shop_pos.y + y;
  const float text_x = g_cash_shop_pos.x + x + 2.0f;
  const float text_y = box_y + (h - line_h) / 2.0f - 2.5f;
  if (!text.empty()) {
    Freetype::DrawLine(text, text_x, text_y);
  }
  if (!focused || (Window::dt_now_ / 500) % 2 != 0) {
    return;
  }
  const float caret_h = line_h - 4.0f;
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 255);
  SDL_FRect caret{text_x + Freetype::LoadW(text),
                  box_y + (h - caret_h) / 2.0f, 1.0f, caret_h};
  Window::FillRect(&caret);
}

// 按像素宽度自动换行画文本。
void TextWrap(const std::u16string& text, float x, float y, float max_width,
              uint8_t size, SDL_Color color) {
  LoadFont(size, color);
  const float line_h = Freetype::LoadLh();
  std::u16string line;
  float ly = y;
  auto flush = [&]() {
    if (line.empty()) {
      return;
    }
    // 中文说明没有空格，按空格分词会把整段当成一个超长单词。
    // 超过 max_width 时再按字符切开，避免文字冲出弹窗背景。
    if (Freetype::LoadW(line) <= max_width) {
      Freetype::DrawLine(line, x, ly);
      ly += line_h;
    } else {
      std::u16string chunk;
      for (char16_t ch : line) {
        if (!chunk.empty() &&
            Freetype::LoadW(chunk + std::u16string(1, ch)) > max_width) {
          Freetype::DrawLine(chunk, x, ly);
          ly += line_h;
          chunk.clear();
        }
        chunk.push_back(ch);
      }
      if (!chunk.empty()) {
        Freetype::DrawLine(chunk, x, ly);
        ly += line_h;
      }
    }
    line.clear();
  };
  std::u16string word;
  for (size_t i = 0; i <= text.size(); ++i) {
    const char16_t ch = i < text.size() ? text[i] : u' ';
    if (ch != u' ') {
      word.push_back(ch);
      continue;
    }
    if (word.empty()) {
      continue;
    }
    std::u16string candidate = line.empty() ? word : line + u" " + word;
    if (Freetype::LoadW(candidate) > max_width && !line.empty()) {
      flush();
      line = word;
    } else {
      line = candidate;
    }
    word.clear();
  }
  flush();
}

// 以左上角为基准画 UI 图（忽略 origin）。
void DrawUiAt(const std::u16string& path, float left, float top) {
  auto* node = FindUi(path);
  if (node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  SDL_FRect dst{left, top, static_cast<float>(texture->w),
                static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &dst);
}

SDL_FRect CheckoutButtonRect(const char16_t* name) {
  auto* node = FindUi(u"checkOut/tail/button:" + std::u16string(name) +
                      u"/normal/0");
  float w = 68.0f;
  float h = 22.0f;
  if (node != nullptr) {
    auto* texture = WzResource::LoadTexture(node);
    if (texture != nullptr) {
      w = static_cast<float>(texture->w);
      h = static_cast<float>(texture->h);
    }
  }
  const auto layout = LoadCheckoutLayout();
  float x = layout.x;
  if (std::u16string(name) == u"buy") {
    x += 233.0f;
  } else if (std::u16string(name) == u"gift") {
    x += 301.0f;
  } else {
    x += 369.0f;
  }
  return SDL_FRect{std::floor(x), std::floor(layout.bottom_y() + 154.0f), w, h};
}

// 画一行商品（图标 / 名称 / 单价 / 数量 / -+），row_top 是该行左上角。
void RenderCheckoutRow(const CheckoutEntry& entry, float row_x, float row_top) {
  if (entry.commodity_index < 0 ||
      entry.commodity_index >= static_cast<int>(g_commodities.size())) {
    return;
  }
  const auto& commodity = g_commodities[entry.commodity_index];

  DrawUiAt(u"saleEntry/chkBuy/checked", row_x + 10.0f, row_top + 14.0f);
  DrawUiAt(u"checkOut/entity/iconBackgrnd", row_x + 29.0f, row_top + 3.0f);
  auto* icon = LoadCommodityIcon(commodity.id);
  if (icon != nullptr) {
    SDL_FRect dst{row_x + 50.5f - icon->w / 2.0f,
                  row_top + 24.5f - icon->h / 2.0f,
                  static_cast<float>(icon->w), static_cast<float>(icon->h)};
    Window::Render(icon, nullptr, &dst);
  }
  TextLeft(CommodityName(entry.commodity_index), row_x + 81.0f,
           row_top + 3.0f, kFontSize, kTextWhite);
  TextRight(Money(commodity.price) + u" " + NxUnit(), row_x + 429.0f,
            row_top + 35.0f,
            kFontSize, kTextWhite);

  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  SDL_FRect count_box{row_x + 93.0f, row_top + 31.0f, 35.0f, 15.0f};
  Window::FillRect(&count_box);
  SDL_SetRenderDrawColor(Window::renderer_, 90, 90, 90, 255);
  Window::DrawRect(&count_box);
  TextCenterRect(Num(entry.count), row_x + 93.0f, row_top + 30.0f, 35.0f,
                 16.0f, kFontSize, SDL_Color{0, 0, 0, 255});

  auto draw_state_btn = [](const char16_t* base, float left, float top) {
    auto* node = FindUi(std::u16string(base) + u"/normal/0");
    if (node == nullptr) {
      return;
    }
    auto* tex = WzResource::LoadTexture(node);
    if (tex == nullptr) {
      return;
    }
    if (MouseIn(left, top, static_cast<float>(tex->w),
                static_cast<float>(tex->h))) {
      const char16_t* state = MouseDown() ? u"/pressed/0" : u"/mouseOver/0";
      if (auto* over = FindUi(std::u16string(base) + state)) {
        if (auto* t2 = WzResource::LoadTexture(over)) {
          tex = t2;
        }
      }
    }
    SDL_FRect dst{left, top, static_cast<float>(tex->w),
                  static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &dst);
  };
  draw_state_btn(u"checkOut/entity/btMinus", row_x + 79.0f, row_top + 33.0f);
  draw_state_btn(u"checkOut/entity/btPlus", row_x + 131.0f, row_top + 33.0f);
}

void RenderCheckout() {
  if (!g_checkout_open || g_checkout_entries.empty()) {
    return;
  }
  const auto layout = LoadCheckoutLayout();
  const float bx = layout.x;
  const float by = layout.bottom_y();

  int64_t total = 0;
  for (const auto& entry : g_checkout_entries) {
    if (entry.commodity_index >= 0 &&
        entry.commodity_index < static_cast<int>(g_commodities.size())) {
      total += g_commodities[entry.commodity_index].price *
               std::max(1, entry.count);
    }
  }

  // 背景遮罩：盖住整个逻辑屏幕（不能写死 1366x768，高分辨率下会只盖左上角）。
  const auto& camera = CameraGameInstance::camera_;
  SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 90);
  SDL_FRect full{0.0f, 0.0f, camera.w, camera.h};
  Window::FillRect(&full);

  DrawUiAt(u"checkOut/backgrnd_t", bx, layout.y);
  // 多出来的行：把 backgrnd_c（442x5 蓝色条）拉成 41px 当行背景。
  if (layout.rows > 1) {
    auto* strip_node = FindUi(u"checkOut/backgrnd_c");
    auto* strip = strip_node == nullptr ? nullptr
                                        : WzResource::LoadTexture(strip_node);
    if (strip != nullptr) {
      for (int i = 1; i < layout.rows; ++i) {
        SDL_FRect dst{bx,
                      layout.y + kCheckoutTopH +
                          static_cast<float>(i - 1) * kCheckoutRowH,
                      kCheckoutW, kCheckoutRowH};
        Window::Render(strip, nullptr, &dst);
      }
    }
  }
  DrawUiAt(u"checkOut/backgrnd_b", bx, by);

  for (int i = 0; i < layout.rows; ++i) {
    RenderCheckoutRow(g_checkout_entries[i], bx + 2.0f,
                      std::floor(layout.row_y(i)));
    // 多行时用 backgrnd_line（424x2 分隔线）隔开相邻两行：
    // 放在上一行内容下沿与下一行内容之间的留白中心。
    if (i > 0) {
      DrawUiAt(u"checkOut/backgrnd_line", bx + 9.0f,
               std::floor(layout.row_y(i) - 4.0f));
    }
  }

  // Final Cost 条
  TextLeft(WzResource::LoadMSString(u"cash/t6", u"Final Cost"), bx + 14.0f,
           by + 20.0f, kFontSize, kTextWhite);
  TextRight(Money(total) + u" " + NxUnit(), bx + 429.0f, by + 20.0f,
            kFontSize,
            kTextWhite);
  DrawUiAt(u"checkOut/tail/canvas:leafPointBackgrnd", bx + 78.0f, by + 18.0f);
  // Leaf Point 勾选框：参考图是一个白底浅灰边的方框（不在 WZ 素材里）。
  SDL_FRect leaf_box{bx + 80.0f, by + 21.0f, 13.0f, 14.0f};
  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  Window::FillRect(&leaf_box);
  SDL_SetRenderDrawColor(Window::renderer_, 175, 175, 175, 255);
  Window::DrawRect(&leaf_box);
  if (g_checkout_leaf) {
    SDL_FRect mark{leaf_box.x + 3.0f, leaf_box.y + 3.0f, 7.0f, 8.0f};
    SDL_SetRenderDrawColor(Window::renderer_, 200, 40, 40, 255);
    Window::FillRect(&mark);
  }
  TextLeft(WzResource::LoadMSString(u"cash/t7", u"Leaf Point"), bx + 105.0f,
           by + 21.0f, kFontSize, kTextWhite);

  // 说明
  const SDL_Color gray{90, 90, 90, 255};
  TextLeft(WzResource::LoadMSString(u"cash/t21", u"Attention"), bx + 8.0f,
           by + 43.0f, kFontSize, gray);
  TextWrap(
      WzResource::LoadMSString(
          u"cash/t8",
          u"Purchasing virtual currency or a digital item only grants you a "
          u"license "
          u"to use the currency or item within MapleStory. For the full "
          u"license "
          u"details, please check the Terms of Service and End User License "
          u"Agreement."),
      bx + 8.0f, by + 59.0f, 421.0f, kFontSize, gray);
  TextLeft(WzResource::LoadMSString(
               u"cash/t9", u"Are you sure you want to complete the purchase?"),
           bx + 9.0f, by + 127.0f, kFontSize, gray);

  // 按钮
  for (const char16_t* name : {u"buy", u"gift", u"cancel"}) {
    auto rect = CheckoutButtonRect(name);
    const bool is_gift = std::u16string(name) == u"gift";
    std::u16string state = u"/normal/0";
    if (is_gift) {
      state = u"/disabled/0";
    } else if (MouseIn(rect.x, rect.y, rect.w, rect.h)) {
      state = MouseDown() ? u"/pressed/0" : u"/mouseOver/0";
    }
    DrawUiAt(u"checkOut/tail/button:" + std::u16string(name) + state, rect.x,
             rect.y);
  }
}

// ---------------------------------------------------------------------------
// 暂存区 / Item Inventory：两块面板共用"搜索 + 排序 + 多选 + 数量"一套逻辑，
// 对齐 maplegd 的 CashShopItemGrid 与 _show_locker / _show_inventory。
// ---------------------------------------------------------------------------

// 名字查一次就缓存：搜索和排序每帧都要用，不能每帧走 WZ。
std::u16string CachedItemName(const std::u16string& id) {
  static std::flat_map<std::u16string, std::u16string> cache;
  auto it = cache.find(id);
  if (it == cache.end()) {
    it = cache.emplace(id, LoadItemName(id)).first;
  }
  return it->second;
}

std::u16string LowerCase(std::u16string text) {
  for (auto& c : text) {
    if (c >= u'A' && c <= u'Z') {
      c = static_cast<char16_t>(c - u'A' + u'a');
    }
  }
  return text;
}

// maplegd 的 NameDesc / NameAsc：先取一次名字再排，避免比较时反复查 WZ。
template <typename NameOf>
void SortByName(std::vector<int>& shown, bool desc, NameOf name_of) {
  std::vector<std::pair<std::u16string, int>> keyed;
  keyed.reserve(shown.size());
  for (const int idx : shown) {
    keyed.emplace_back(name_of(idx), idx);
  }
  std::ranges::stable_sort(keyed, [desc](const auto& a, const auto& b) {
    return desc ? a.first > b.first : a.first < b.first;
  });
  shown.clear();
  for (const auto& entry : keyed) {
    shown.push_back(entry.second);
  }
}

// 暂存区当前要显示的下标（搜索 + 排序之后，maplegd 的 _locker_shown）。
std::vector<int> LockerShown() {
  std::vector<int> shown;
  const auto needle = LowerCase(g_locker_search);
  for (int i = 0; i < static_cast<int>(g_locker_items.size()); ++i) {
    if (!needle.empty() &&
        LowerCase(CachedItemName(g_locker_items[i].id)).find(needle) ==
            std::u16string::npos) {
      continue;
    }
    shown.push_back(i);
  }
  if (g_locker_sort == 0) {
    // Newest：记录是按购买顺序追加的，倒过来就是最新在前。
    std::ranges::reverse(shown);
  } else if (g_locker_sort == 1 || g_locker_sort == 2) {
    SortByName(shown, g_locker_sort == 1,
               [](int idx) { return CachedItemName(g_locker_items[idx].id); });
  }
  return shown;
}

// Item Inventory 当前页签要显示的下标（非空格 + 搜索 + 排序之后）。
// maplegd 的背包格是"压缩显示"的：空格子不占位置。
std::vector<int> ItemInvenShown() {
  const int bucket = (g_item_inven_tab == 0) ? static_cast<int>(ItemEnum::kCash)
                                             : static_cast<int>(ItemEnum::kDeco);
  auto& items = PackageGameInstance::data_[bucket];
  std::vector<int> shown;
  const auto needle = LowerCase(g_item_inven_search);
  for (int i = 0; i < static_cast<int>(items.size()); ++i) {
    if (items[i]->id.empty()) {
      continue;
    }
    if (!needle.empty() &&
        LowerCase(CachedItemName(items[i]->id)).find(needle) ==
            std::u16string::npos) {
      continue;
    }
    shown.push_back(i);
  }
  if (g_item_inven_sort == 1 || g_item_inven_sort == 2) {
    SortByName(shown, g_item_inven_sort == 1,
               [&items](int idx) { return CachedItemName(items[idx]->id); });
  }
  return shown;
}

// 把两个滚动位置夹回当前列表范围（换页签 / 搜索 / 删除之后都要调）。
void ClampPanelScrolls() {
  g_locker_scroll = std::clamp(
      g_locker_scroll, 0,
      std::max(0, static_cast<int>(LockerShown().size()) - kLockerSlotCount));
  g_item_inven_scroll = std::clamp(
      g_item_inven_scroll, 0,
      std::max(0, static_cast<int>(ItemInvenShown().size()) -
                      kItemInvenCols * kItemInvenRows));
}

void ApplyEditChange() {
  switch (g_edit_focus) {
    case EditFocus::kContextSearch: {
      g_page = 0;
      break;
    }
    case EditFocus::kLockerSearch: {
      g_locker_scroll = 0;
      ClampPanelScrolls();
      break;
    }
    case EditFocus::kInvenSearch: {
      g_item_inven_scroll = 0;
      ClampPanelScrolls();
      break;
    }
    default: {
      break;
    }
  }
}

void RenderSelectedFrame(float cell_x, float cell_y) {
  auto* node = FindUi(u"slotEntity/selected");
  auto* tex = node == nullptr ? nullptr : WzResource::LoadTexture(node);
  if (tex == nullptr) {
    return;
  }
  SDL_FRect sel{cell_x - 2.0f, cell_y - 2.0f, static_cast<float>(tex->w),
                static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &sel);
}

// 画一个格子：图标居中 + 现金角标 + 数量。
// 暂存区只在数量 > 1 时画数量，Item Inventory 每格都画（maplegd 的
// hide_single_count）。
void RenderItemSlot(const std::u16string& id, int count, float cell_x,
                    float cell_y, bool always_count) {
  wz::Node* info = nullptr;
  if (!EquipGameInstance::LoadEquipType(id).empty()) {
    info = EquipGameInstance::LoadEquipInfo(id);
  } else {
    info = ItemGameInstance::LoadItemInfo(id, 0);
  }
  auto* canvas = info == nullptr ? nullptr : info->get_child(u"icon");
  auto* icon = canvas == nullptr ? nullptr : WzResource::LoadTexture(canvas);
  if (icon != nullptr) {
    SDL_FRect dst{
        std::floor(cell_x + (kSlotW - static_cast<float>(icon->w)) / 2.0f),
        std::floor(cell_y + (kSlotW - static_cast<float>(icon->h)) / 2.0f),
        static_cast<float>(icon->w), static_cast<float>(icon->h)};
    Window::Render(icon, nullptr, &dst);
  }
  RenderCashMark(cell_x, cell_y, kSlotW, kSlotW);
  // Basic.img/ItemNo 缺失时 RenderNumber 会解空指针，先探一下再调。
  if ((count > 1 || always_count) && WzResource::ui_ != nullptr &&
      WzResource::ui_->find(u"Basic.img/ItemNo") != nullptr) {
    PackageUiSystem::RenderNumber(static_cast<uint32_t>(std::max(0, count)),
                                  static_cast<int>(cell_x) +
                                      (always_count ? 1 : 0),
                                  static_cast<int>(cell_y) + 19);
  }
}

// maplegd 的 vector:noResultText；WZ 里没有就退回格子区中心。
SDL_FPoint NoResultAt(int panel) {
  const std::u16string base = (panel == 0) ? u"cashLocker/" : u"itemInven/";
  auto* node = FindUi(base + u"vector:noResultText");
  if (node != nullptr && node->type == wz::Type::Vector2D) {
    auto v = static_cast<wz::Property<wz::WzVec2D>*>(node)->get();
    return SDL_FPoint{g_cash_shop_pos.x + static_cast<float>(v.x),
                      g_cash_shop_pos.y + static_cast<float>(v.y)};
  }
  const float top = (panel == 0) ? kLockerItemY : kItemInvenY;
  const float rows =
      static_cast<float>((panel == 0) ? kLockerRows : kItemInvenRows);
  return SDL_FPoint{g_cash_shop_pos.x + kLockerItemX + kSlotStride * 3.0f,
                    g_cash_shop_pos.y + top + rows * kSlotStride / 2.0f};
}

// "No items found." 覆盖画面（maplegd 的 _show_no_result）：只在"有搜索词且
// 匹配不到"时盖，空面板照常显示空格子。
void RenderPanelNoResult(int panel) {
  const bool locker = (panel == 0);
  const std::u16string canvas =
      locker ? u"cashLocker/canvas_noResult" : u"itemInven/canvas_noResult";
  DrawUiAt(canvas, g_cash_shop_pos.x + kLockerItemX,
           g_cash_shop_pos.y + (locker ? kLockerItemY : kItemInvenY));
  const auto at = NoResultAt(panel);
  TextCenterAt(WzResource::LoadMSString(u"cash/t10", u"No items found."), at.x,
               at.y, kFontSize, SDL_Color{49, 85, 115, 255});
}

void RenderLockerItems(const std::vector<int>& shown) {
  for (int i = 0; i < kLockerSlotCount; ++i) {
    const int at = g_locker_scroll + i;
    if (at < 0 || at >= static_cast<int>(shown.size())) {
      continue;
    }
    const auto& item = g_locker_items[shown[at]];
    const float cell_x = g_cash_shop_pos.x + kLockerItemX +
                         static_cast<float>(i % kLockerCols) * kSlotStride;
    const float cell_y = g_cash_shop_pos.y + kLockerItemY +
                         static_cast<float>(i / kLockerCols) * kSlotStride;
    if (g_locker_sel.contains(item.serial)) {
      RenderSelectedFrame(cell_x, cell_y);
    }
    RenderItemSlot(item.id, item.count, cell_x, cell_y, false);
  }
}

// destroy 已上膛：在格子区上盖一层问句，再点一次 destroy 才真删
// （maplegd 用 SP 540 的模态框；sdlMS 没有通用 yes/no 弹窗，这里就地确认）。
void RenderDeleteConfirm() {
  SDL_FRect box{g_cash_shop_pos.x + kLockerItemX,
                g_cash_shop_pos.y + kLockerItemY,
                static_cast<float>(kLockerCols) * kSlotStride,
                static_cast<float>(kLockerRows) * kSlotStride};
  SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 170);
  Window::FillRect(&box);
  TextCenterBox(WzResource::LoadMSString(u"cash/t11",
                                         u"The selected item will be deleted."),
                box.x, box.x + box.w, box.y + 12.0f, box.y + 32.0f, kFontSize,
                kTextWhite);
  TextCenterBox(
      WzResource::LoadMSString(u"cash/t12", u"Press DELETE again to confirm."),
      box.x, box.x + box.w, box.y + 34.0f, box.y + 54.0f, kFontSize,
      kTextWhite);
}

void RenderCashLocker() {
  const auto shown = LockerShown();
  const bool filtered_empty = shown.empty() && !g_locker_search.empty();
  DrawUi(u"cashLocker/layer:searchBack");
  RenderPanelSearchText(g_locker_search,
                        g_edit_focus == EditFocus::kLockerSearch, 203.0f,
                        437.0f, 75.0f, 15.0f);
  RenderCombo(0);
  RenderButtonState(u"cashLocker/button:moveToInven", g_locker_sel.empty());
  RenderButtonState(u"cashLocker/button:destroy", g_locker_sel.empty());
  if (filtered_empty) {
    RenderPanelNoResult(0);
  } else {
    DrawUi(u"cashLocker/canvas:itemSlot");
    RenderLockerItems(shown);
  }
  if (g_delete_armed) {
    RenderDeleteConfirm();
  }
  MakeScroll(g_locker_scroll, static_cast<int>(shown.size()),
             kLockerCols * kLockerRows, kLockerScrollX, kLockerScrollY,
             kLockerScrollLength)
      .Render();
}

void RenderInventoryItems(const std::vector<int>& shown) {
  const int bucket = (g_item_inven_tab == 0) ? static_cast<int>(ItemEnum::kCash)
                                             : static_cast<int>(ItemEnum::kDeco);
  auto& items = PackageGameInstance::data_[bucket];
  const int capacity = kItemInvenCols * kItemInvenRows;
  for (int i = 0; i < capacity; ++i) {
    const int at = g_item_inven_scroll + i;
    if (at < 0 || at >= static_cast<int>(shown.size())) {
      continue;
    }
    const int slot = shown[at];
    if (slot < 0 || slot >= static_cast<int>(items.size())) {
      continue;
    }
    const float cell_x = g_cash_shop_pos.x + kItemInvenX +
                         static_cast<float>(i % kItemInvenCols) * kSlotStride;
    const float cell_y = g_cash_shop_pos.y + kItemInvenY +
                         static_cast<float>(i / kItemInvenCols) * kSlotStride;
    if (g_item_inven_sel.contains(slot)) {
      RenderSelectedFrame(cell_x, cell_y);
    }
    // 装备类（Deco 页）不堆叠，数量恒为 1；只有现金道具才读 num。
    const int count =
        (g_item_inven_tab == 1)
            ? 1
            : static_cast<int>(static_cast<GameCashItem&>(*items[slot]).num);
    RenderItemSlot(items[slot]->id, count, cell_x, cell_y, true);
  }
}

void RenderItemInvenPanel() {
  // tab:inven lt (183,586) / rb (387,609)：两个 tab 底边对齐到 rb.y。
  constexpr float kTabInvenLt = 183.0f;
  constexpr float kTabInvenTop = 586.0f;
  constexpr float kTabInvenBottom = 609.0f;
  for (int i = 0; i < 2; ++i) {
    const char16_t* state = (g_item_inven_tab == i) ? u"selected" : u"normal";
    std::u16string suffix(1, static_cast<char16_t>(u'0' + i));
    auto* node =
        FindUi(u"itemInven/tab:inven/" + std::u16string(state) + u"/" + suffix);
    if (node == nullptr) {
      continue;
    }
    auto* texture = WzResource::LoadTexture(node);
    float x = g_cash_shop_pos.x + kTabInvenLt + static_cast<float>(i) * 39.0f;
    float y = g_cash_shop_pos.y + kTabInvenTop;
    if (texture != nullptr) {
      y = g_cash_shop_pos.y + kTabInvenBottom - static_cast<float>(texture->h);
      SDL_FRect dst{x, y, static_cast<float>(texture->w),
                    static_cast<float>(texture->h)};
      Window::Render(texture, nullptr, &dst);
    }
  }
  const auto shown = ItemInvenShown();
  const bool filtered_empty = shown.empty() && !g_item_inven_search.empty();
  DrawUi(u"itemInven/layer:searchBack");
  RenderPanelSearchText(g_item_inven_search,
                        g_edit_focus == EditFocus::kInvenSearch, 203.0f, 617.0f,
                        75.0f, 15.0f);
  RenderCombo(1);
  RenderButtonState(u"itemInven/button:moveToLocker", g_item_inven_sel.empty());
  if (filtered_empty) {
    RenderPanelNoResult(1);
  } else {
    DrawUi(u"itemInven/canvas:itemSlot");
    RenderInventoryItems(shown);
  }
  MakeScroll(g_item_inven_scroll, static_cast<int>(shown.size()),
             kItemInvenCols * kItemInvenRows, kItemInvenScrollX,
             kItemInvenScrollY, kItemInvenScrollLength)
      .Render();
}


// 计算二级分类条上每个标签的命中矩形（不绘制）。
std::vector<SDL_FRect> LoadCategoryRects() {
  std::vector<SDL_FRect> rects;
  if (g_active_tab < 0 || g_active_tab >= static_cast<int>(g_tabs.size())) {
    return rects;
  }
  const auto& subs = g_tabs[g_active_tab].subs;
  if (subs.empty()) {
    return rects;
  }
  // 和 RenderCategoryBar 用同一套排法：maplegd 的 "A | B | C"，按实际字宽推进。
  Freetype::LoadSize(12);
  Freetype::LoadBold(false);
  float x = g_cash_shop_pos.x + kCategoryTextX;
  const float y = g_cash_shop_pos.y + kCategoryTextY;
  for (int i = 0; i < static_cast<int>(subs.size()); ++i) {
    if (i > 0) {
      Freetype::LoadBold(false);
      x += Freetype::LoadW(u" | ");
    }
    Freetype::LoadBold(i == g_sub_category);
    const std::u16string label = CategoryLabel(subs[i].name);
    const float w = Freetype::LoadW(label);
    rects.push_back(SDL_FRect{x, y, w + 2.0f, 16.0f});
    x += w;
  }
  Freetype::LoadBold(false);
  return rects;
}

// 画二级分类条和标签（位置与 LoadCategoryRects 一致）。
void RenderCategoryBar() {
  if (g_active_tab < 0 || g_active_tab >= static_cast<int>(g_tabs.size())) {
    return;
  }
  const auto& tab = g_tabs[g_active_tab];
  // 每个分类页签都有自己的分类条（context/categoryBar/<tab>）。
  if (g_active_tab >= 0 && g_active_tab < kTabCount) {
    std::u16string suffix(1, static_cast<char16_t>(u'0' + g_active_tab));
    DrawUiAt(u"context/categoryBar/" + suffix,
             g_cash_shop_pos.x + kCategoryBarX,
             g_cash_shop_pos.y + kCategoryBarY);
  }
  if (tab.subs.empty()) {
    return;
  }

  // 二级分类：maplegd 的写法 "A | B | C"（Arial 12 黑色，当前项加粗），
  // 间距按实际字宽推进，从 subcategory_lt (471,128) 开始。
  Freetype::LoadSize(12);
  Freetype::LoadBold(false);
  Freetype::LoadColor(0, 0, 0, 255);
  float x = g_cash_shop_pos.x + kCategoryTextX;
  const float y = g_cash_shop_pos.y + kCategoryTextY;
  for (int i = 0; i < static_cast<int>(tab.subs.size()); ++i) {
    if (i > 0) {
      Freetype::LoadBold(false);
      const float sep_w = Freetype::LoadW(u" | ");
      Freetype::DrawLine(u" | ", x, y);
      x += sep_w;
    }
    const bool active = (g_sub_category == i);
    Freetype::LoadBold(active);
    const std::u16string label = CategoryLabel(tab.subs[i].name);
    const float w = Freetype::LoadW(label);
    Freetype::DrawLine(label, x, y);
    x += w;
  }
  Freetype::LoadBold(false);
}

void RenderTabs() {
  auto draw_tab = [](int i) {
    std::u16string suffix(1, static_cast<char16_t>(u'0' + i));
    const char16_t* state = (i == g_active_tab) ? u"selected" : u"normal";
    auto* node = FindUi(u"context/tab:category/" + std::u16string(state) +
                        u"/" + suffix);
    if (node == nullptr) {
      return;
    }
    auto* texture = WzResource::LoadTexture(node);
    if (texture == nullptr) {
      return;
    }
    const auto tab_x = LoadTabX();
    // 选中的 tab 更高，底边和其他 tab 对齐（多出来的高度向上长）。
    const float overlap = static_cast<float>(texture->h) - kTabNormalH;
    SDL_FRect pos_rect = {
        g_cash_shop_pos.x + tab_x[i],
        g_cash_shop_pos.y + kTabY - std::max(0.0f, overlap),
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &pos_rect);
  };
  // 相邻 tab 的素材有 1px 重叠：选中的那个最后画，压在两边上面（maplegd 同）。
  for (int i = 0; i < kTabCount; ++i) {
    if (i != g_active_tab) {
      draw_tab(i);
    }
  }
  if (g_active_tab >= 0 && g_active_tab < kTabCount) {
    draw_tab(g_active_tab);
  }
}

// 卡片上的价格按钮（saleEntry/btBuy，位置 (90,55)、134x21，价格居中）。
// 卡片底部是价格按钮（点它打开这一件的 Check Out）。
void RenderBuyButton(float x, float y, int price) {
  auto* normal = FindUi(u"saleEntry/btBuy/normal/0");
  if (normal == nullptr) {
    return;
  }
  auto* ntex = WzResource::LoadTexture(normal);
  if (ntex == nullptr) {
    return;
  }
  bool hover = MouseIn(x + 90.0f, y + 55.0f, static_cast<float>(ntex->w),
                       static_cast<float>(ntex->h));
  auto* node = normal;
  if (hover) {
    if (MouseDown()) {
      node = FindUi(u"saleEntry/btBuy/pressed/0");
    }
    if (node == nullptr || node == normal) {
      auto* over = FindUi(u"saleEntry/btBuy/mouseOver/0");
      if (over != nullptr) {
        node = over;
      }
    }
  }
  if (node == nullptr) {
    node = normal;
  }
  auto* t = WzResource::LoadTexture(node);
  if (t == nullptr) {
    t = ntex;
  }
  SDL_FRect r{x + 90.0f, y + 55.0f, static_cast<float>(t->w),
              static_cast<float>(t->h)};
  Window::Render(t, nullptr, &r);
  TextCenterRect(Money(price) + u" " + NxUnit(), x + 90.0f, y + 55.0f, 134.0f,
                 21.0f,
                 kFontSize, kTextDark);
}

void RenderSaleCard(float x, float y, int index) {
  const auto& commodity = g_commodities[index];

  DrawTextureAt(u"saleEntry/backgrnd", x, y);

  // 左上角角标（Commodity.img 的 Class：0 = NEW，2 = HOT）。
  if (commodity.class_tag == 0) {
    DrawTextureAt(u"saleEntry/tag/new", x + 8.0f, y + 6.0f);
  } else if (commodity.class_tag == 2) {
    DrawTextureAt(u"saleEntry/tag/hot", x + 8.0f, y + 6.0f);
  }

  auto* icon = CommodityIcon(index);
  if (icon != nullptr && icon->w > 0 && icon->h > 0) {
    constexpr float kBoxX = 6.0f;
    constexpr float kBoxY = 6.0f;
    constexpr float kBoxW = 76.0f;
    constexpr float kBoxH = 76.0f;
    float w = static_cast<float>(icon->w) * 2.0f;
    float h = static_cast<float>(icon->h) * 2.0f;
    float fit = std::min({1.0f, kBoxW / w, kBoxH / h});
    w *= fit;
    h *= fit;
    SDL_FRect dst{x + kBoxX + (kBoxW - w) / 2.0f,
                  y + kBoxY + (kBoxH - h) / 2.0f, w, h};
    Window::Render(icon, nullptr, &dst);
  }

  bool has_quantity = commodity.count > 1;
  LoadFont(kFontSize, kTextDark);
  auto name = Ellipsis(CommodityName(index), has_quantity ? 112.0f : 136.0f);
  Freetype::DrawLine(name, x + 90.0f, y + 11.0f);
  if (has_quantity) {
    TextRight(u"x" + Num(commodity.count), x + 225.0f, y + 11.0f, kFontSize,
              SDL_Color{96, 96, 96, 255});
  }

  RenderBuyButton(x, y, commodity.price);
}

void DrawPageArrow(float x, float y, bool right, SDL_Color color) {
  constexpr int kRows = 10;
  constexpr float kWidth = 8.0f;
  const float half = kRows / 2.0f;
  SDL_SetRenderDrawColor(Window::renderer_, color.r, color.g, color.b, color.a);
  SDL_FRect rects[kRows];
  for (int i = 0; i < kRows; ++i) {
    float t = 1.0f - std::fabs(static_cast<float>(i) + 0.5f - half) / half;
    float w = std::max(1.0f, std::round(kWidth * t));
    rects[i] = SDL_FRect{right ? x : x + (kWidth - w),
                         y + static_cast<float>(i), w, 1.0f};
  }
  Window::FillRects(rects, kRows);
}

void RenderPageBar(int page, int pages) {
  // maplegd：页码文字横向居中在 page_lt.x (746) 和 page_rb.x (905) 之间，
  // 纵向在 entry_lt.y + 90 * rows - 3 = 628。
  const float left = g_cash_shop_pos.x + 746.0f;
  const float top = g_cash_shop_pos.y + 628.0f;
  const bool can_prev = page > 0;
  const bool can_next = page + 1 < pages;
  const bool hover_prev = MouseIn(left, top, 30.0f, 25.0f);
  const bool hover_next = MouseIn(left + 129.0f, top, 30.0f, 25.0f);
  const bool down = MouseDown();
  auto color = [down](bool enabled, bool hover) {
    if (!enabled) {
      return SDL_Color{112, 132, 152, 255};
    }
    if (hover) {
      return down ? SDL_Color{214, 132, 176, 255}
                  : SDL_Color{255, 176, 214, 255};
    }
    return SDL_Color{255, 255, 255, 255};
  };
  DrawPageArrow(left + 11.0f, top + 7.0f, false, color(can_prev, hover_prev));
  DrawPageArrow(left + 140.0f, top + 7.0f, true, color(can_next, hover_next));
  // 页码文字顶边对齐到 page 的 y=628，水平居中在 page_lt.x..page_rb.x 之间
  // （maplegd：'1 | 2' 的 1 在 812、2 在 831，正文 14 号）。
  const std::u16string page_text = Num(page + 1) + u"/" + Num(pages);
  LoadFont(kFontSize, kTextWhite);
  const float page_w = Freetype::LoadW(page_text);
  Freetype::DrawLine(page_text, g_cash_shop_pos.x + 825.5f - page_w / 2.0f,
                     g_cash_shop_pos.y + 628.0f);
}

void RenderSaleList() {
  LoadCommodities();
  auto filtered = FilterCommodities();
  int total = static_cast<int>(filtered.size());
  int pages = std::max(1, (total + kPageSize - 1) / kPageSize);
  g_page = std::clamp(g_page, 0, pages - 1);
  int start = g_page * kPageSize;

  if (total > 0) {
    for (int slot = 0; slot < kPageSize; ++slot) {
      int idx = start + slot;
      auto pos = CardPos(slot);
      if (idx >= total) {
        DrawTextureAt(u"saleEntry/empty", pos.x, pos.y);
        continue;
      }
      RenderSaleCard(pos.x, pos.y, filtered[idx]);
    }

    RenderPageBar(g_page, pages);
    return;
  }

  DrawUi(u"context/layer:noResultsFound");
  TextCenterAt(WzResource::LoadMSString(u"cash/t13", u"No results found."),
               g_cash_shop_pos.x + 812.0f, g_cash_shop_pos.y + 438.0f,
               kFontSize, kTextWhite);
}

void RenderWallet() {
  // nxLabel (503,704)、nxValue 右对齐到 (678,704)；
  // leafPointLabel (484,732)、leafPointValue 右对齐到 (679,732)。
  TextLeft(NxUnit(), g_cash_shop_pos.x + 503.0f, g_cash_shop_pos.y + 704.0f,
           kFontSize, kTextDark);
  TextRight(Money(g_nx_balance), g_cash_shop_pos.x + 678.0f,
            g_cash_shop_pos.y + 704.0f, kFontSize, kTextDark);
  TextLeft(WzResource::LoadMSString(u"cash/t14", u"Leaf Points"),
           g_cash_shop_pos.x + 484.0f, g_cash_shop_pos.y + 732.0f, kFontSize,
           kTextDark);
  TextRight(Money(g_leaf_point_balance), g_cash_shop_pos.x + 679.0f,
            g_cash_shop_pos.y + 732.0f, kFontSize, kTextDark);
}

void RenderContextPanel() {
  LoadCommodities();
  RenderPanel(u"context/backgrnd");
  RenderTabs();
  RenderCategoryBar();
  if (!FilterCommodities().empty() || !g_search_text.empty()) {
    RenderPanel(u"context/layer:searchBackgrnd");
    auto bar = SearchBarRect();
    // 左边是搜索图标，文字只排在图标右侧的区域里，并且上下/左右居中。
    constexpr float kIconWidth = 16.0f;
    const float area_x = bar.x + kIconWidth + 2.0f;
    const float area_w = bar.w - kIconWidth - 3.0f;
    LoadFont(kFontSize, kTextDark);
    const float line_h = Freetype::LoadLh();
    // DrawLine 的 y 是行顶，字形墨迹中心约在 y + 0.65*行高，按墨迹居中。
    const float text_y = bar.y + bar.h / 2.0f - line_h * 0.65f;
    float text_w = 0.0f;
    if (!g_search_text.empty()) {
      text_w = Freetype::LoadW(g_search_text);
      // 文字左对齐到放大镜右边，不水平居中。
      Freetype::DrawLine(g_search_text, area_x, text_y);
    }
    if (g_edit_focus == EditFocus::kContextSearch &&
        (SDL_GetTicks() / 500) % 2 == 0) {
      const float caret_x = area_x + text_w;
      // 光标在搜索框里垂直居中。
      const float caret_h = line_h;
      const float caret_y = bar.y + (bar.h - caret_h) / 2.0f;
      SDL_SetRenderDrawColor(Window::renderer_, 40, 40, 40, 255);
      SDL_FRect caret{caret_x, caret_y, 1.0f, caret_h};
      Window::FillRect(&caret);
    }
  }
  RenderButton(u"context/button:chargeCash");
  RenderButton(u"context/button:checkCash");
  RenderButton(u"context/button:coupon");
  RenderButton(u"context/button:probability");
  RenderButton(u"context/button:help");
  RenderButton(u"context/button:exit");
}


// 真正放进背包：装备类进 Deco 页，其余进 Cash 页。
// 返回 false 表示背包已满，道具未放入。
bool AddPurchasedItem(const CashLockerItem& locker_item) {
  if (EquipGameInstance::LoadEquipType(locker_item.id).empty()) {
    GameCashItem cash;
    cash.id = locker_item.id;
    cash.expire = locker_item.expire;
    cash.num = static_cast<uint32_t>(std::max(1, locker_item.count));
    // 宠物状态跟着道具走（maplegd locker record 的 data）：暂存区带来的状态
    // 原样落在道具上，换个角色取出来还是同一只宠物。新买的（暂存区里还没有
    // 状态）在这里建档，同 maplegd 的 make_record → make_pet。
    cash.pet = locker_item.pet;
    if (!cash.pet.has_value() && PetGameInstance::IsPetItem(cash.id)) {
      cash.pet = PetGameInstance::MakePetState(cash.id);
    }
    std::polymorphic<GameItem> item(cash);
    return PackageGameInstance::AddNewItem(item).has_value();
  } else {
    GameDecoItem deco;
    deco.id = locker_item.id;
    deco.expire = locker_item.expire;
    std::polymorphic<GameItem> item(deco);
    return PackageGameInstance::AddNewItem(item).has_value();
  }
}

// 道具的 info 节点（装备在 .img/info 底下，道具的 LoadItemInfo 直接就是 info）。
wz::Node* LoadItemInfoNode(const std::u16string& id) {
  if (!EquipGameInstance::LoadEquipType(id).empty()) {
    auto* root = EquipGameInstance::LoadEquipInfo(id);
    return root == nullptr ? nullptr : root->get_child(u"info");
  }
  return ItemGameInstance::LoadItemInfo(id, 0);
}

// maplegd 的 `item.info.noRemove != 0`：这种道具不允许删除。
bool IsNoRemove(const std::u16string& id) {
  return ReadIntChild(LoadItemInfoNode(id), u"noRemove", 0) != 0;
}

// 把暂存区某一 serial 移进 Item Inventory，并把 Item Inventory 切到对应页签
// （装备进 Deco 页，其余进 Cash 页）。
// 返回 false 表示没搬成（背包满，已提示）。
bool MoveLockerItemToInventory(uint64_t serial) {
  auto it = std::ranges::find_if(
      g_locker_items, [serial](const CashLockerItem& item) {
    return item.serial == serial;
  });
  if (it == g_locker_items.end()) {
    return false;
  }
  const CashLockerItem locker_item = *it;
  // 暂存区道具取出时检查过期。
  const uint64_t now_ms = static_cast<uint64_t>(std::time(nullptr)) * 1000;
  if (locker_item.expire > 0 && locker_item.expire <= now_ms) {
    g_locker_items.erase(it);
    g_locker_sel.erase(serial);
    ShowCashShopNotice(
        WzResource::LoadMSString(u"cash/t15", u"Item has expired."));
    return true;
  }
  const bool is_equip = !EquipGameInstance::LoadEquipType(locker_item.id).empty();
  if (!AddPurchasedItem(locker_item)) {
    ShowCashShopNotice(
        WzResource::LoadMSString(u"cash/t16", u"Your inventory is full."));
    return false;
  }
  g_locker_items.erase(it);
  g_locker_sel.erase(serial);
  g_item_inven_tab = is_equip ? 1 : 0;
  g_item_inven_sel.clear();
  g_item_inven_scroll = 0;
  ClampPanelScrolls();
  return true;
}

// 把暂存区所有选中项按当前显示顺序搬进背包（maplegd 一次发一个，失败就停）。
void MoveSelectedLockerToInventory() {
  std::vector<uint64_t> serials;
  for (const int idx : LockerShown()) {
    const auto& item = g_locker_items[idx];
    if (g_locker_sel.contains(item.serial)) {
      serials.push_back(item.serial);
    }
  }
  for (const uint64_t serial : serials) {
    if (!MoveLockerItemToInventory(serial)) {
      break;
    }
  }
  ClampPanelScrolls();
}

// 把 Item Inventory 当前页签第 slot 格移回 Cash Inventory 暂存区。
bool MoveInventoryItemToLocker(int slot) {
  const int bucket = (g_item_inven_tab == 0) ? static_cast<int>(ItemEnum::kCash)
                                             : static_cast<int>(ItemEnum::kDeco);
  auto& items = PackageGameInstance::data_[bucket];
  if (slot < 0 || slot >= static_cast<int>(items.size()) ||
      items[slot]->id.empty()) {
    return false;
  }
  // 暂存区上限 12 格：原来只在校验结账那一侧，这一侧不校验，于是把背包里的
  // 现金/点装道具搬回暂存区就能无限突破（面板有滚动条所以看不出来），
  // 和结账侧的硬上限自相矛盾。
  if (static_cast<int>(g_locker_items.size()) >= kLockerSlotCount) {
    ShowCashShopNotice(
        WzResource::LoadMSString(u"cash/t18", u"Your locker is full."));
    return false;
  }
  // maplegd server_cash_shop.gd:357：在手的宠物道具不能存进暂存区（存进去
  // 那只宠物就"不在场"了，得先收回）。
  if (g_item_inven_tab == 0 && PetGameInstance::active_ &&
      PetGameInstance::pet_slot_ == slot) {
    return false;
  }
  // 装备类（Deco 页）不堆叠，数量恒为 1；只有现金道具才读 num。
  const int count =
      (g_item_inven_tab == 1)
          ? 1
          : static_cast<int>(static_cast<GameCashItem&>(*items[slot]).num);
  CashLockerItem record{items[slot]->id, items[slot]->expire,
                        std::max(1, count), g_locker_next_serial++};
  // 宠物状态随条目整份带走（maplegd locker record 的 data）：暂存区是账号
  // 共享的，换个角色取出来还是同一只宠物（名字/等级/饱食度/亲密度/技能/
  // 到期时间都在这个状态里，不是挂在角色存档上的）。
  if (g_item_inven_tab == 0 && PetGameInstance::IsPetItem(items[slot]->id)) {
    record.pet = static_cast<GameCashItem&>(*items[slot]).pet;
  }
  g_locker_items.push_back(std::move(record));
  items[slot]->id.clear();
  items[slot]->expire = 0;
  g_item_inven_sel.erase(slot);
  return true;
}

// 把背包里所有选中项搬回暂存区。
void MoveSelectedInventoryToLocker() {
  std::vector<int> picked;
  for (const int slot : ItemInvenShown()) {
    if (g_item_inven_sel.contains(slot)) {
      picked.push_back(slot);
    }
  }
  for (const int slot : picked) {
    // 暂存区满了就停（MoveInventoryItemToLocker 已经弹过提示）。
    if (!MoveInventoryItemToLocker(slot)) {
      break;
    }
  }
  g_item_inven_sel.clear();
  ClampPanelScrolls();
}

// destroy：先拦 noRemove（maplegd 的 SP 694），再要一次确认（SP 540）。
// sdlMS 没有通用的 yes/no 弹窗，所以确认做成"按钮点两次"：第一次只是上膛，
// 选中项一变、或点了别的地方就复位。
void AskDeleteLockerItems() {
  if (g_locker_sel.empty()) {
    g_delete_armed = false;
    return;
  }
  if (!g_delete_armed) {
    // noRemove 的道具直接拒绝（第二次点击前也要再过一遍，防止选中项变了）。
    for (const int idx : LockerShown()) {
      const auto& item = g_locker_items[idx];
      if (g_locker_sel.contains(item.serial) && IsNoRemove(item.id)) {
        ShowCashShopNotice(WzResource::LoadMSString(
            u"cash/t17", u"This item cannot be deleted."));
        g_delete_armed = false;
        return;
      }
    }
    // 只是"上膛"，确认文案画在面板上（不弹 notice —— 否则第二次点击会被
    // notice 抢走）。
    g_delete_armed = true;
    return;
  }
  std::erase_if(g_locker_items, [](const CashLockerItem& item) {
    return g_locker_sel.contains(item.serial);
  });
  g_locker_sel.clear();
  g_delete_armed = false;
  ClampPanelScrolls();
}

// 按钮的绘制区域（和 RenderButton 一致，用于命中判定）。
SDL_FRect PreviewButtonRect(const std::u16string& base) {
  auto* normal = FindUi(base + u"/normal/0");
  if (normal == nullptr) {
    return SDL_FRect{};
  }
  const auto pos = ButtonPos(base, normal);
  auto* texture = WzResource::LoadTexture(normal);
  if (texture == nullptr) {
    return SDL_FRect{};
  }
  return SDL_FRect{g_cash_shop_pos.x + pos.x,
                   g_cash_shop_pos.y + pos.y,
                   static_cast<float>(texture->w),
                   static_cast<float>(texture->h)};
}

// REVERT（maplegd button_default）：回到刚进 Cash Shop 时的样子（装备 + 点装
// 全部还原），宠物也回到自己的那只。
void PreviewRevert() {
  RestoreDecoSnapshot();
  g_preview_items.clear();
  g_preview_effect_item = 0;
  g_preview_offset = 0;
  g_preview_pet = std::nullopt;
  g_pet_greeting = false;
  g_pet_removed = false;
}

// REMOVE ALL（maplegd button_takeoff）：脱掉所有装备和点装，**宠物也一起拿掉**
// （maplegd 的 `preview_pet = 0`），只剩底子（发型/脸型/身体动不到）。
void PreviewRemoveAll() {
  auto& s = CharacterGameInstance::self_;
  s.weapon = std::nullopt;
  s.cap = std::nullopt;
  s.cape = std::nullopt;
  s.coat = std::nullopt;
  s.glove = std::nullopt;
  s.pant = std::nullopt;
  s.ring0 = std::nullopt;
  s.ring1 = std::nullopt;
  s.ring2 = std::nullopt;
  s.ring3 = std::nullopt;
  s.shield = std::nullopt;
  s.longcoat = std::nullopt;
  s.shoes = std::nullopt;
  s.accessory = std::nullopt;
  s.eye_accessory = std::nullopt;
  s.face_accessory = std::nullopt;
  s.weapon_deco = std::nullopt;
  s.cap_deco = std::nullopt;
  s.cape_deco = std::nullopt;
  s.coat_deco = std::nullopt;
  s.glove_deco = std::nullopt;
  s.pant_deco = std::nullopt;
  s.ring0_deco = std::nullopt;
  s.ring1_deco = std::nullopt;
  s.ring2_deco = std::nullopt;
  s.ring3_deco = std::nullopt;
  s.shield_deco = std::nullopt;
  s.longcoat_deco = std::nullopt;
  s.shoes_deco = std::nullopt;
  s.accessory_deco = std::nullopt;
  s.eye_accessory_deco = std::nullopt;
  s.face_accessory_deco = std::nullopt;
  g_preview_items.clear();
  g_preview_effect_item = 0;
  g_preview_offset = 0;
  g_preview_pet = std::nullopt;
  g_pet_greeting = false;
  g_pet_removed = true;
}

// BUY ALL：把 preview 里选中的装扮一起放进 Check Out。
void PreviewBuyAll() {
  std::vector<CheckoutEntry> entries;
  for (const auto& id : g_preview_items) {
    for (int i = 0; i < static_cast<int>(g_commodities.size()); ++i) {
      if (g_commodities[i].id == id) {
        entries.push_back(CheckoutEntry{i, 1});
        break;
      }
    }
  }
  if (entries.empty()) {
    return;
  }
  g_checkout_entries = std::move(entries);
  g_checkout_leaf = false;
  g_open_combo = -1;
  g_checkout_open = true;
}

bool HandleCashShopClick(float mx, float my) {
  SDL_FPoint p{mx, my};

  // 展开的排序列表盖在面板上，先处理它（点空处收起）。
  if (g_open_combo >= 0) {
    const int panel = g_open_combo;
    const auto list = ComboListRect(panel);
    if (SDL_PointInRectFloat(&p, &list)) {
      const auto& options = ComboOptions(panel);
      const int row = static_cast<int>((my - list.y - 1.0f) / kComboRowH);
      if (row >= 0 && row < static_cast<int>(options.size())) {
        ComboValue(panel) = row;
        if (panel == 0) {
          g_locker_scroll = 0;
        } else {
          g_item_inven_scroll = 0;
        }
      }
      g_open_combo = -1;
      return true;
    }
    g_open_combo = -1;
  }

  // 两个排序下拉的按钮：点一下展开 / 收起。
  for (int panel = 0; panel < 2; ++panel) {
    const auto btn = ComboButtonRect(panel);
    if (SDL_PointInRectFloat(&p, &btn)) {
      g_open_combo = (g_open_combo == panel) ? -1 : panel;
      return true;
    }
  }

  // Cash Inventory 暂存区格子：第一次点击选中（可多选），点击已选中的格子
  // 搬进 Item Inventory；点空格子清空选中。
  {
    const float grid_left = g_cash_shop_pos.x + kLockerItemX;
    const float grid_top = g_cash_shop_pos.y + kLockerItemY;
    const float grid_w = static_cast<float>(kLockerCols) * kSlotStride;
    const float grid_h = static_cast<float>(kLockerRows) * kSlotStride;
    if (mx >= grid_left && mx < grid_left + grid_w && my >= grid_top &&
        my < grid_top + grid_h) {
      const int col = static_cast<int>((mx - grid_left) / kSlotStride);
      const int row = static_cast<int>((my - grid_top) / kSlotStride);
      const int cell = row * kLockerCols + col;
      const int at = g_locker_scroll + cell;
      const auto shown = LockerShown();
      if (at >= 0 && at < static_cast<int>(shown.size())) {
        const uint64_t serial = g_locker_items[shown[at]].serial;
        if (g_locker_sel.contains(serial)) {
          // 已选中的道具再点一次：移入背包（不需要双击）。
          if (!g_checkout_open) {
            MoveLockerItemToInventory(serial);
          }
        } else {
          g_locker_sel.insert(serial);
        }
      } else {
        // 点空格子：取消当前选中（与点已选格子相反）。
        g_locker_sel.clear();
      }
      g_delete_armed = false;
      return true;
    }
  }

  // Item Inventory 格子：第一次点击选中，点击已选中的格子搬回 Cash Inventory。
  {
    const float grid_left = g_cash_shop_pos.x + kItemInvenX;
    const float grid_top = g_cash_shop_pos.y + kItemInvenY;
    const float grid_w = static_cast<float>(kItemInvenCols) * kSlotStride;
    const float grid_h = static_cast<float>(kItemInvenRows) * kSlotStride;
    if (mx >= grid_left && mx < grid_left + grid_w && my >= grid_top &&
        my < grid_top + grid_h) {
      const int col = static_cast<int>((mx - grid_left) / kSlotStride);
      const int row = static_cast<int>((my - grid_top) / kSlotStride);
      const int cell = row * kItemInvenCols + col;
      const int at = g_item_inven_scroll + cell;
      const auto shown = ItemInvenShown();
      if (at >= 0 && at < static_cast<int>(shown.size())) {
        const int slot = shown[at];
        if (g_item_inven_sel.contains(slot)) {
          // 已选中的道具再点一次：移回现金仓库（与上面的逻辑一致）。
          if (!g_checkout_open) {
            MoveInventoryItemToLocker(slot);
          }
        } else {
          g_item_inven_sel.insert(slot);
        }
      } else {
        // 点空格子：取消当前选中（与上面的暂存区逻辑一致）。
        g_item_inven_sel.clear();
      }
      g_delete_armed = false;
      return true;
    }
  }

  // 面板上的三个按钮：>> 移入背包、<< 移回暂存区、删除暂存区道具。
  {
    auto to_inven = PreviewButtonRect(u"cashLocker/button:moveToInven");
    if (to_inven.w > 0.0f && SDL_PointInRectFloat(&p, &to_inven)) {
      MoveSelectedLockerToInventory();
      g_delete_armed = false;
      return true;
    }
    auto to_locker = PreviewButtonRect(u"itemInven/button:moveToLocker");
    if (to_locker.w > 0.0f && SDL_PointInRectFloat(&p, &to_locker)) {
      MoveSelectedInventoryToLocker();
      g_delete_armed = false;
      return true;
    }
    auto destroy = PreviewButtonRect(u"cashLocker/button:destroy");
    if (destroy.w > 0.0f && SDL_PointInRectFloat(&p, &destroy)) {
      AskDeleteLockerItems();
      return true;
    }
  }

  // 两块面板的搜索框。
  {
    SDL_FRect locker_box{g_cash_shop_pos.x + 203.0f, g_cash_shop_pos.y + 437.0f,
                         75.0f, 15.0f};
    if (SDL_PointInRectFloat(&p, &locker_box)) {
      FocusEdit(EditFocus::kLockerSearch);
      return true;
    }
    SDL_FRect inven_box{g_cash_shop_pos.x + 203.0f, g_cash_shop_pos.y + 617.0f,
                        75.0f, 15.0f};
    if (SDL_PointInRectFloat(&p, &inven_box)) {
      FocusEdit(EditFocus::kInvenSearch);
      return true;
    }
  }

  // 宠物开/关按钮（maplegd button_petOn / button_petOff）：有宠物时才响应，
  // 没有宠物时 petOff 相当于置灰（点了也不动）。
  {
    const bool has_pet = HasShownPet();
    // 命中区和画出来的一致：petOn 的矩形和 petOff 相同（同一位置），所以随便取哪个都行。
    auto pet_button = PreviewButtonRect(PetVisible() ? u"preview/button:petOn"
                                                     : u"preview/button:petOff");
    if (has_pet && pet_button.w > 0.0f &&
        SDL_PointInRectFloat(&p, &pet_button)) {
      g_pet_hidden = !g_pet_hidden;
      return true;
    }
  }

  // preview 面板底部三个按钮：REVERT / REMOVE ALL / BUY ALL。
  {
    auto revert = PreviewButtonRect(u"preview/button:default");
    auto remove_all = PreviewButtonRect(u"preview/button:takeoff");
    auto buy_all = PreviewButtonRect(u"preview/button:buyall");
    if (revert.w > 0.0f && SDL_PointInRectFloat(&p, &revert)) {
      PreviewRevert();
      return true;
    }
    if (remove_all.w > 0.0f && SDL_PointInRectFloat(&p, &remove_all)) {
      PreviewRemoveAll();
      return true;
    }
    if (buy_all.w > 0.0f && SDL_PointInRectFloat(&p, &buy_all)) {
      PreviewBuyAll();
      return true;
    }
  }

  // preview 聊天输入框和 ENTER 按钮。
  if (MouseIn(g_cash_shop_pos.x + kChatBoxL, g_cash_shop_pos.y + kChatBoxT,
              kChatBoxW, kChatBoxH)) {
    FocusEdit(EditFocus::kChat);
    return true;
  }
  if (MouseIn(g_cash_shop_pos.x + kChatEnterL, g_cash_shop_pos.y + kChatEnterT,
              kChatEnterW, kChatEnterH)) {
    SubmitChatMessage();
    return true;
  }
  // 点其它地方取消聊天输入焦点。
  if (g_edit_focus == EditFocus::kChat) {
    FocusEdit(EditFocus::kNone);
  }

  // Check Out 弹窗是模态的：先处理它自己的按钮。
  if (g_checkout_open) {
    auto buy = CheckoutButtonRect(u"buy");
    auto gift = CheckoutButtonRect(u"gift");
    auto cancel = CheckoutButtonRect(u"cancel");
    const auto layout = LoadCheckoutLayout();

    // 每行的数量 +/- 按钮（位置和 RenderCheckoutRow 一致）。
    auto row_button_rect = [&](const char16_t* name, int row, float offset_x) {
      auto* node = FindUi(std::u16string(u"checkOut/entity/") + name +
                          u"/normal/0");
      auto* tex = node == nullptr ? nullptr : WzResource::LoadTexture(node);
      return SDL_FRect{layout.x + 2.0f + offset_x,
                       std::floor(layout.row_y(row)) + 33.0f,
                       tex == nullptr ? 16.0f : static_cast<float>(tex->w),
                       tex == nullptr ? 16.0f : static_cast<float>(tex->h)};
    };
    for (int i = 0; i < static_cast<int>(g_checkout_entries.size()); ++i) {
      auto minus = row_button_rect(u"btMinus", i, 79.0f);
      auto plus = row_button_rect(u"btPlus", i, 131.0f);
      if (minus.w > 0.0f && SDL_PointInRectFloat(&p, &minus)) {
        if (g_checkout_entries[i].count > 1) {
          --g_checkout_entries[i].count;
        } else {
          g_checkout_entries.erase(g_checkout_entries.begin() + i);
          if (g_checkout_entries.empty()) {
            g_checkout_open = false;
          }
        }
        return true;
      }
      if (plus.w > 0.0f && SDL_PointInRectFloat(&p, &plus)) {
        g_checkout_entries[i].count =
            std::min(g_checkout_entries[i].count + 1, 99);
        return true;
      }
    }

    if (SDL_PointInRectFloat(&p, &cancel)) {
      g_checkout_open = false;
      g_checkout_entries.clear();
      return true;
    }
    if (SDL_PointInRectFloat(&p, &buy)) {
      // 售价固定为 0（全部免费），做限购校验后把道具放进暂存区。
      const uint64_t now_ms = static_cast<uint64_t>(std::time(nullptr)) * 1000;
      // 暂存区 12 格：装得下几件就买几件。原来是「已有 + 本单件数 > 12 就把
      // 整单拒掉」，一次买 13 件就一件都买不到；而且反向（背包 → 暂存区）
      // 根本没校验，这个上限其实是单向的。
      int bought_total = 0;
      bool locker_full = false;
      for (const auto& entry : g_checkout_entries) {
        if (entry.commodity_index < 0 ||
            entry.commodity_index >= static_cast<int>(g_commodities.size())) {
          continue;
        }
        const auto& commodity = g_commodities[entry.commodity_index];
        // 限购检查。
        if (commodity.limit > 0 && commodity.limit_max > 0) {
          auto& rec = g_purchase_records[entry.commodity_index];
          if (rec.bought >= commodity.limit_max) {
            ShowCashShopNotice(WzResource::LoadMSString(
                u"cash/t19", u"Purchase limit reached."));
            return true;
          }
        }
        // Period（天）折算成过期时刻；0 表示永久。
        const uint64_t expire =
            commodity.period > 0
                ? now_ms + static_cast<uint64_t>(commodity.period) * 86400000ULL
                : 0;
        for (int i = 0; i < std::max(1, entry.count); ++i) {
          if (static_cast<int>(g_locker_items.size()) >= kLockerSlotCount) {
            locker_full = true;
            break;
          }
          g_locker_items.push_back(
              CashLockerItem{commodity.id, expire, std::max(1, commodity.count),
                             g_locker_next_serial++});
          // 记录购买（只记真正买到的件数）。
          auto& rec = g_purchase_records[entry.commodity_index];
          rec.bought += 1;
          rec.last_buy_ms = now_ms;
          ++bought_total;
        }
        if (locker_full) {
          break;
        }
      }
      if (locker_full) {
        ShowCashShopNotice(
            WzResource::LoadMSString(u"cash/t18", u"Your locker is full."));
        if (bought_total == 0) {
          // 一件都没买成：留着结账面板，让玩家先腾出格子。
          return true;
        }
      }
      g_locker_sel.clear();
      g_delete_armed = false;
      ClampPanelScrolls();
      g_checkout_open = false;
      g_checkout_entries.clear();
      return true;
    }
    if (SDL_PointInRectFloat(&p, &gift)) {
      g_checkout_open = false;
      g_checkout_entries.clear();
      return true;
    }
    const float bx = layout.x;
    const float by = layout.bottom_y();
    // Leaf Point 勾选框：弹窗打开时 g_hover_blocked 为真，MouseIn() 恒返回
    // false，所以这里必须直接判矩形（和上面 buy/gift/cancel 的写法一致）。
    SDL_FRect leaf_rect{bx + 80.0f, by + 21.0f, 82.0f, 14.0f};
    if (SDL_PointInRectFloat(&p, &leaf_rect)) {
      g_checkout_leaf = !g_checkout_leaf;
      return true;
    }
    // 行内的 +/- 已在上面那一轮处理过；这里只剩「点在弹窗里但没点到任何
    // 控件」的情况，吞掉即可（弹窗是模态的）。
    return false;
  }

  auto search_bar = SearchBarRect();
  if (search_bar.w > 0.0f && SDL_PointInRectFloat(&p, &search_bar)) {
    FocusEdit(EditFocus::kContextSearch);
    return true;
  }
  if (g_edit_focus == EditFocus::kContextSearch) {
    FocusEdit(EditFocus::kNone);
  }

  SDL_FRect exit_rect{g_cash_shop_pos.x + 1026.0f, g_cash_shop_pos.y + 707.0f,
                      67.0f, 36.0f};
  if (SDL_PointInRectFloat(&p, &exit_rect)) {
    CashShopUiSystem::Close();
    return true;
  }

  // 二级分类：命中哪个标签就按它过滤。
  {
    auto rects = LoadCategoryRects();
    for (int i = 0; i < static_cast<int>(rects.size()); ++i) {
      if (SDL_PointInRectFloat(&p, &rects[i])) {
        g_sub_category = i;
        g_page = 0;
        return true;
      }
    }
  }

  for (int i = 0; i < kTabCount; ++i) {
    const auto tab_x = LoadTabX();
    // 选中的 tab 比普通 tab 高 13px（向上长），命中区域盖住两种高度。
    SDL_FRect r{g_cash_shop_pos.x + tab_x[i],
                g_cash_shop_pos.y + kTabY - (47.0f - kTabNormalH), kTabW,
                47.0f};
    if (SDL_PointInRectFloat(&p, &r)) {
      if (g_active_tab != i) {
        // 切换分类时清空搜索栏并退出输入状态。
        g_search_text.clear();
        if (g_edit_focus == EditFocus::kContextSearch) {
          FocusEdit(EditFocus::kNone);
        }
      }
      g_active_tab = i;
      g_sub_category = 0;
      g_page = 0;
      return true;
    }
  }

  SDL_FRect prev_rect{g_cash_shop_pos.x + 746.0f, g_cash_shop_pos.y + 628.0f,
                      30.0f, 25.0f};
  SDL_FRect next_rect{g_cash_shop_pos.x + 875.0f, g_cash_shop_pos.y + 628.0f,
                      30.0f, 25.0f};
  if (SDL_PointInRectFloat(&p, &prev_rect)) {
    g_page = std::max(0, g_page - 1);
    return true;
  }
  if (SDL_PointInRectFloat(&p, &next_rect)) {
    g_page = std::min(PageCount() - 1, g_page + 1);
    return true;
  }

  if (InScrollBar(kLockerScrollX, kLockerScrollY, kLockerScrollLength)) {
    const int locker_count = static_cast<int>(LockerShown().size());
    g_locker_scroll = static_cast<int>(
        MakeScroll(g_locker_scroll, locker_count, kLockerCols * kLockerRows,
                   kLockerScrollX, kLockerScrollY, kLockerScrollLength)
            .Click(p));
    return true;
  }
  if (InScrollBar(kItemInvenScrollX, kItemInvenScrollY,
                  kItemInvenScrollLength)) {
    const int inven_count = static_cast<int>(ItemInvenShown().size());
    g_item_inven_scroll = static_cast<int>(
        MakeScroll(g_item_inven_scroll, inven_count,
                   kItemInvenCols * kItemInvenRows, kItemInvenScrollX,
                   kItemInvenScrollY, kItemInvenScrollLength)
            .Click(p));
    return true;
  }

  if (MouseIn(g_cash_shop_pos.x + 386.0f, g_cash_shop_pos.y + 436.0f, 19.0f,
              18.0f) ||
      MouseIn(g_cash_shop_pos.x + 408.0f, g_cash_shop_pos.y + 436.0f, 19.0f,
              18.0f) ||
      MouseIn(g_cash_shop_pos.x + 408.0f, g_cash_shop_pos.y + 616.0f, 19.0f,
              18.0f)) {
    return false;
  }

  for (int i = 0; i < 2; ++i) {
    SDL_FRect r{g_cash_shop_pos.x + 183.0f + static_cast<float>(i) * 39.0f,
                g_cash_shop_pos.y + 586.0f, 37.0f, 23.0f};
    if (SDL_PointInRectFloat(&p, &r)) {
      g_item_inven_tab = i;
      g_item_inven_sel.clear();
      ClampPanelScrolls();
      return true;
    }
  }

  // preview 下方格子的左右翻页箭头。
  SDL_FRect preview_prev{g_cash_shop_pos.x + kPreviewArrowLeftX,
                         g_cash_shop_pos.y + kPreviewArrowY,
                         kPreviewArrowW, kPreviewArrowH};
  SDL_FRect preview_next{g_cash_shop_pos.x + kPreviewArrowRightX,
                         g_cash_shop_pos.y + kPreviewArrowY,
                         kPreviewArrowW, kPreviewArrowH};
  if (SDL_PointInRectFloat(&p, &preview_prev)) {
    g_preview_offset = std::max(0, g_preview_offset - 1);
    return true;
  }
  if (SDL_PointInRectFloat(&p, &preview_next)) {
    const int max_offset =
        std::max(0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
    g_preview_offset = std::min(max_offset, g_preview_offset + 1);
    return true;
  }

  // 卡片价格按钮的尺寸（和 RenderBuyButton 一致，命中判定用）。
  float buy_w = 134.0f;
  float buy_h = 21.0f;
  if (auto* btn = FindUi(u"saleEntry/btBuy/normal/0")) {
    if (auto* tex = WzResource::LoadTexture(btn)) {
      buy_w = static_cast<float>(tex->w);
      buy_h = static_cast<float>(tex->h);
    }
  }

  // 商品卡片：点价格按钮买这一件，点其它地方试穿。
  auto filtered = FilterCommodities();
  for (int slot = 0; slot < kPageSize; ++slot) {
    int idx = g_page * kPageSize + slot;
    if (idx >= static_cast<int>(filtered.size())) {
      break;
    }
    auto pos = CardPos(slot);
    if (MouseIn(pos.x, pos.y, kCardW, kCardH)) {
      const auto& commodity = g_commodities[filtered[idx]];
      // 卡片右下角的购买按钮 -> 打开 Check Out（尺寸取按钮贴图，和绘制一致）。
      if (MouseIn(pos.x + 90.0f, pos.y + 55.0f, buy_w, buy_h)) {
        g_open_combo = -1;
        g_checkout_open = true;
        g_checkout_entries = {CheckoutEntry{filtered[idx], 1}};
        g_checkout_leaf = false;
        return true;
      }
      // 表情商品：做一次表情，不换装。
      if (PlayCommodityEmotion(commodity.id)) {
        return true;
      }
      // 宠物商品：在预览场景里放一只宠物跟着人物（不换装）。
      // maplegd _try_one 的语义：同一只**再点一次 = 取下**（回到自己的宠物），
      // 换一只是替换 —— 试穿行里面永远只留一只宠物。
      if (PetGameInstance::IsPetItem(commodity.id)) {
        if (g_preview_pet.has_value() &&
            g_preview_pet->id == commodity.id) {
          g_preview_pet = std::nullopt;
          g_pet_greeting = false;
          g_pet_removed = false;
          std::erase(g_preview_items, commodity.id);
          const int max_offset = std::max(
              0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
          g_preview_offset = std::clamp(g_preview_offset, 0, max_offset);
          return true;
        }
        auto& self = CharacterGameInstance::self_;
        GamePet pet;
        pet.id = commodity.id;
        pet.name = PetGameInstance::LoadPetName(commodity.id);
        pet.action = u"stand0";
        pet.ani_index = 0;
        pet.ani_time = 0;
        pet.page = self.page;
        pet.flip = self.flip == 1;
        // 站在预览台的假地面上（id 1、page 0），否则 RunFollow 会先让它掉一段。
        pet.fh = 1;
        pet.fall = false;
        pet.pos = {self.pos.x + (self.flip == 1 ? -34.0f : 34.0f),
                   self.pos.y};
        g_preview_pet = pet;
        // 选中试用宠物：显示时冒一次 "Hello!"（maplegd CashShopStage._pet_greeting）。
        g_pet_greeting = true;
        g_pet_hidden = false;
        g_pet_removed = false;
        // 试穿行里先去掉别的宠物商品，再补上这一只。
        std::erase_if(g_preview_items, [](const std::u16string& id) {
          return PetGameInstance::IsPetItem(id);
        });
        g_preview_items.push_back(commodity.id);
        g_preview_offset = std::max(
            0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
        return true;
      }
      // 效果道具（501xxxx）：maplegd CharacterView.set_effect_item —— 在试穿
      // 小人身上放它自己的环绕特效，再点同一件取下。
      const int effect_id = ParseItemId(commodity.id);
      if (effect_id / 10000 == 501) {
        if (g_preview_effect_item == static_cast<uint32_t>(effect_id)) {
          g_preview_effect_item = 0;
          std::erase(g_preview_items, commodity.id);
          const int max_offset = std::max(
              0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
          g_preview_offset = std::clamp(g_preview_offset, 0, max_offset);
          return true;
        }
        g_preview_effect_item = static_cast<uint32_t>(effect_id);
        // 试穿行里只留一件效果道具（换一件 = 替换前一件）。
        std::erase_if(g_preview_items, [](const std::u16string& id) {
          return ParseItemId(id) / 10000 == 501;
        });
        g_preview_items.push_back(commodity.id);
        g_preview_offset = std::max(
            0, static_cast<int>(g_preview_items.size()) - kPreviewSlotCount);
        return true;
      }
      TryOnItem(commodity.id);
      return true;
    }
  }
  return false;
}

void OpenImmediate() {
  // 进商城只是「离开场地」，会话不断：发 ClientScene{map_id=0}，服务端
  // CleanClient 把人从 scenes_[map].clients 摘掉并广播 ServerCharacterOut，
  // 别人立刻看不到你；但 clients_ 保留。
  // 所以下面**不要**再停 client_started —— 心跳得照发（远程客户端由
  // RunClientHeartbeat 发；主机模式下本来就不发心跳、也不参与超时判定），
  // 服务端 RunServerHeartbeat 才拿不到「这人掉线了」的结论，组队/摊位/
  // MapleChat 这些会话状态都还在。反过来，一旦停了心跳，10 秒后就会被当成
  // 掉线 ClientExit 清干净，清不清取决于在店里逛多久。
  fbs::ClientSceneT leave_scene;
  leave_scene.fade = false;
  leave_scene.map_id = 0;
  ClientRequest::SendToHost(leave_scene);

  CameraGameInstance::camera_.x = 0;
  CameraGameInstance::camera_.y = 0;

  auto& self = CharacterGameInstance::self_;
  g_on_ladder = false;
  g_hspeed = 0.0f;
  g_vspeed = 0.0f;
  g_hforce = 0.0f;
  g_phys_page = 0;
  g_fh = 1;
  // 预览台当作一块"地图"：foothold 换成 PreviewFootholds() 那条假地面
  // （宠物走的是地图同一套 RunFollow，它读 FootholdGameInstance::data_），
  // 边界也换成舞台范围（否则矮地图上舞台坐标会一直触发"掉出底边"的跟丢拉回）。
  // 退出时 SceneSystemInstance::Enter 会按 map_id 重新 Load 回来。
  FootholdGameInstance::data_ = PreviewFootholds();
  PetLogicSystem::SetPreviewBorder(PreviewBorder());
  // 假地面只有 page 0，人物和宠物都按这一页算（退出时还原 self.page）。
  g_saved_self_page = self.page;
  self.page = 0;
  // 站位和朝向也要留着：存盘（商城里 Alt+F4）会拿它们算 portal_id / 写
  // state.x,y,flip，不还原就等于把预览台的坐标当成真实站位存进存档。
  g_saved_self_pos = self.pos;
  g_saved_self_flip = self.flip;
  // RunFollow 对"自己的宠物"读这两个（is_self 分支）：主人在梯子上 / 在空中的状态。
  CharacterLogicSystem::self_fh_ = static_cast<int32_t>(g_fh);
  CharacterLogicSystem::self_lr_ = 0;
  self.pos.x = (kStandLeft + kStandRight) / 2.0f;
  self.pos.y = kStandFloor;
  self.flip = 0;
  // 预览台的坐标和地图完全不同：把在场的宠物直接贴到人物身边，否则
  // RunFollow 会让它从地图坐标一路滑过来（跟随速度有限，要滑好几秒）。
  for (auto& pet : PetGameInstance::data_) {
    pet.pos = {self.pos.x + (self.flip == 1 ? -34.0f : 34.0f), self.pos.y};
    pet.page = self.page;
    pet.fall = false;
    pet.fh = 1;
    pet.hspeed = 0.0f;
    pet.vspeed = 0.0f;
    pet.hang_back = false;
    pet.flip = self.flip == 1;
    pet.following = false;
    // 地图上正在追的掉落物目标（drop_x）在商城里没有意义，清掉。
    pet.drop_x = std::numeric_limits<float>::quiet_NaN();
    pet.chatballoon = std::nullopt;
    // 地图上正在播的特效（比如跟丢拉回的 PetEff warp）不该带进预览台。
    pet.effect.clear();
  }
  // 试穿角色固定用默认 colormod 和默认表情，避免带出地图上的无敌闪灰/受击脸。
  CharacterLogicSystem::ResetUiPreview(self);
  self.action_animate = true;
  self.chair = std::nullopt;
  self.tomb = std::nullopt;
  self.skill = std::nullopt;
  self.effect.clear();
  self.chatballoon = std::nullopt;
  CharacterLogicSystem::RunStandAction(self);

  // 商城的逻辑系统：自己 + 光标；AudioLogicSystem 必须留着，否则
  // RunBackgrnd 不跑、BGM 流没有数据也不会淡出，商城音乐听不到。
  //
  // 再挂两个「只做到期结算」的：buff 的到期时刻是绝对时间戳，在店里逛着照样
  // 会到期。不结算的话道具 buff 的 item_* 加减要攒到出商城才做（属性虚高一整
  // 段时间），技能 buff 的 end()（booster 攻速还原、Chakra 冷却、变身解除…）
  // 同样推迟。SkillLogicSystem 只挂 RunBuffExpiry：整个 Run 的 frame 回调、
  // 终结技队列和武器 proc 会对着已经被冻住的地图开火（人已离场，怪还在内存里）。
  System::logic_systems_ = {CashShopUiSystem::Run, CursorLogicSystem::Run,
                            AudioLogicSystem::Run,
                            SkillLogicSystem::RunBuffExpiry,
                            ItemLogicSystem::Run};
  System::render_systems_ = {CashShopUiSystem::Render,
                             CursorRenderSystem::Render};
  System::event_systems_ = {CashShopUiSystem::Event,
                            KeyboardInputSystem::Event};
  KeyboardInputSystem::Reset();

  // 记下进入商城时的点装，退出时还原试穿效果。
  SaveDecoSnapshot();

  g_active_tab = 0;
  g_sub_category = 0;
  g_page = 0;
  g_search_text.clear();
  g_preview_items.clear();
  g_preview_effect_item = 0;
  g_preview_pet = std::nullopt;
  g_pet_hidden = false;
  g_pet_removed = false;
  g_pet_greeting = false;
  g_preview_offset = 0;
  g_checkout_open = false;
  g_checkout_entries.clear();
  g_checkout_leaf = false;
  g_chat_input.clear();
  FocusEdit(EditFocus::kNone);
  g_locker_sel.clear();
  g_item_inven_sel.clear();
  g_locker_search.clear();
  g_item_inven_search.clear();
  g_locker_sort = 0;
  g_item_inven_sort = 0;
  g_open_combo = -1;
  g_delete_armed = false;
  CharacterGameInstance::self_.chatballoon = std::nullopt;
  g_item_inven_tab = 0;
  g_locker_scroll = 0;
  g_item_inven_scroll = 0;

  g_cash_shop_visible = true;
  g_cash_shop_fading = false;

  // 095 CCashShop：进商城播 BgmUI.img/ShopBgm；退出时 EnterCashShopReturn
  // 的切图流程会重新加载地图 BGM。
  AudioGameInstance::LoadBackgrndAudio(u"BgmUI.img/ShopBgm");

  FadeSystemInstance::EnterOut();
  FadeSystemInstance::EnterOut();
}


bool HasItemString(const std::u16string& id) {
  if (WzResource::string_ == nullptr) {
    return false;
  }
  auto type = ItemGameInstance::LoadItemType(id);
  auto* img = WzResource::LoadStringNode(type + u".img");
  if (img == nullptr) {
    return false;
  }
  if (type == u"Etc") {
    img = img->get_child(u"Etc");
    if (img == nullptr) {
      return false;
    }
  }
  auto view = id | std::views::drop_while([](char16_t c) { return c == u'0'; });
  std::u16string raw(view.begin(), view.end());
  auto* entry = img->get_child(raw);
  if (entry == nullptr) {
    return false;
  }
  auto* name = entry->get_child(u"name");
  return name != nullptr && name->type == wz::Type::String;
}

void RenderCommodityTooltip(int index) {
  const CashCommodity& commodity = g_commodities[index];
  const SDL_FPoint pos{Window::mouse_pos_.x + 15.0f,
                       Window::mouse_pos_.y + 15.0f};
  const auto& id = commodity.id;
  if (!EquipGameInstance::LoadEquipType(id).empty()) {
    auto* info = EquipGameInstance::LoadEquipInfo(id);
    auto* icon = info == nullptr ? nullptr : info->get_child(u"icon");
    if (icon != nullptr && icon->type == wz::Type::Canvas) {
      GameDecoItem deco;
      deco.id = id;
      TooltipUiSystem::RenderDeco(deco, pos.x, pos.y);
      return;
    }
    const std::u16string& name = CommodityName(index);
    TooltipUiSystem::RenderStr(name.empty() ? id : name, pos.x, pos.y);
    return;
  }
  if (!HasItemString(id)) {
    return;
  }
  GameItem item;
  item.id = id;
  item.type = ItemEnum::kCash;
  // 售卖列表的宠物显示 "魔力持续时间"、不显示已学习/未登记技能行。
  TooltipUiSystem::RenderItem(item, pos.x, pos.y, true);
}

void RenderHoverTooltip() {
  // 下拉列表展开 / 删除确认盖住格子时，不给下层出 tooltip。
  if (g_open_combo >= 0 || g_delete_armed) {
    return;
  }

  // preview 面板下方的试穿格子：悬浮显示对应点装的 tooltip。
  const int hover_start = g_preview_offset;
  for (int i = 0; i < kPreviewSlotCount; ++i) {
    const int slot_index = hover_start + i;
    if (slot_index >= static_cast<int>(g_preview_items.size())) {
      break;
    }
    const float cell_x =
        g_cash_shop_pos.x + kPreviewSlotX +
        static_cast<float>(i) * kPreviewSlotStride;
    const float cell_y = g_cash_shop_pos.y + kPreviewSlotY;
    if (!MouseIn(cell_x, cell_y, kPreviewSlotSize, kPreviewSlotSize)) {
      continue;
    }
    const auto& item_id = g_preview_items[slot_index];
    for (int i = 0; i < static_cast<int>(g_commodities.size()); ++i) {
      if (g_commodities[i].id == item_id) {
        RenderCommodityTooltip(i);
        return;
      }
    }
    GameDecoItem deco;
    deco.id = item_id;
    TooltipUiSystem::RenderDeco(deco, Window::mouse_pos_.x,
                                Window::mouse_pos_.y);
    return;
  }


  // Cash Inventory 暂存区格子：悬浮显示道具 tooltip。
  {
    const auto shown = LockerShown();
    for (int i = 0; i < kLockerSlotCount; ++i) {
      const int at = g_locker_scroll + i;
      if (at < 0 || at >= static_cast<int>(shown.size())) {
        continue;
      }
      const float cell_x = g_cash_shop_pos.x + kLockerItemX +
                           static_cast<float>(i % kLockerCols) * kSlotStride;
      const float cell_y = g_cash_shop_pos.y + kLockerItemY +
                           static_cast<float>(i / kLockerCols) * kSlotStride;
      if (!MouseIn(cell_x, cell_y, kSlotW, kSlotW)) {
        continue;
      }
      const SDL_FPoint tip{Window::mouse_pos_.x + 15.0f,
                           Window::mouse_pos_.y + 15.0f};
      const auto& item = g_locker_items[shown[at]];
      if (EquipGameInstance::LoadEquipType(item.id).empty()) {
        GameCashItem cash;
        cash.id = item.id;
        cash.expire = item.expire;
        cash.num = static_cast<uint32_t>(std::max(1, item.count));
        if (HasItemString(item.id)) {
          TooltipUiSystem::RenderItem(cash, tip.x, tip.y);
        }
      } else {
        GameDecoItem deco;
        deco.id = item.id;
        deco.expire = item.expire;
        TooltipUiSystem::RenderDeco(deco, tip.x, tip.y);
      }
      return;
    }
  }

  auto filtered = FilterCommodities();
  int total = static_cast<int>(filtered.size());
  int start = g_page * kPageSize;
  for (int slot = 0; slot < kPageSize && start + slot < total; ++slot) {
    auto pos = CardPos(slot);
    if (MouseIn(pos.x, pos.y, kCardW, kCardH)) {
      RenderCommodityTooltip(filtered[start + slot]);
      return;
    }
  }

  const int data_index =
      (g_item_inven_tab == 0) ? static_cast<int>(ItemEnum::kCash)
                              : static_cast<int>(ItemEnum::kDeco);
  auto& items = PackageGameInstance::data_[data_index];
  const auto shown = ItemInvenShown();
  for (int i = 0; i < kItemInvenCols * kItemInvenRows; ++i) {
    float cell_x = g_cash_shop_pos.x + kItemInvenX +
                   static_cast<float>(i % kItemInvenCols) * kSlotStride;
    float cell_y = g_cash_shop_pos.y + kItemInvenY +
                   static_cast<float>(i / kItemInvenCols) * kSlotStride;
    if (!MouseIn(cell_x, cell_y, kSlotW, kSlotW)) {
      continue;
    }
    const int at = g_item_inven_scroll + i;
    if (at < 0 || at >= static_cast<int>(shown.size())) {
      return;
    }
    const int slot = shown[at];
    if (slot < 0 || slot >= static_cast<int>(items.size())) {
      return;
    }
    const SDL_FPoint pos{Window::mouse_pos_.x + 15.0f,
                         Window::mouse_pos_.y + 15.0f};
    if (g_item_inven_tab == 1) {
      TooltipUiSystem::RenderDeco(static_cast<GameDecoItem&>(*items[slot]),
                                  pos.x, pos.y);
    } else if (HasItemString(items[slot]->id)) {
      TooltipUiSystem::RenderItem(*items[slot], pos.x, pos.y);
    }
    return;
  }
}

}  // namespace

bool CashShopUiSystem::Run() {
  auto& self = CharacterGameInstance::self_;
  const float dt = static_cast<float>(Window::delta_time_) / 1000.0f;
  // Physic 内部会除以 delta_time，dt 为 0 会算出 NaN（人物会整个消失）。
  if (dt <= 0.0f) {
    return true;
  }
  // 暂存区过期检查（客户端权威，每 60 秒）。
  // 试穿窗口里的角色始终按默认颜色/透明度（255）绘制。
  self.color = SDL_Color{255, 255, 255, 255};



  const auto& input = CharacterLogicSystem::character_action_input_;
  bool left = input.contains("left");
  bool right = input.contains("right");
  bool up = input.contains("up");
  bool down = input.contains("down");
  bool jump = input.contains("jump");
  // Check Out / NoticeUi 是模态弹窗：只屏蔽人物的键盘输入，速度/加速度/物理照常。
  if (g_checkout_open || IsNoticeOpen()) {
    CharacterLogicSystem::character_action_input_.clear();
    left = false;
    right = false;
    up = false;
    down = false;
    jump = false;
  }

  auto& hspeed = g_hspeed;
  auto& vspeed = g_vspeed;
  auto& hforce = g_hforce;
  auto& fh = g_fh;
  auto& page = g_phys_page;
  const auto& fhs = PreviewFootholds();
  const bool near_ladder = std::abs(self.pos.x - kLadderX) <= kLadderGrab;

  if (g_on_ladder) {
    // 和地图 RunClimbing / RunJump(kClimb) 一致：
    //   - 上下键爬（100px/s），只有「跳跃 + 方向键」才能跳离梯子；
    //   - 在梯子最高点继续按上：不再上升，动画静止；
    //   - 在梯子最下方按下：自动脱离梯子，落回地面。
    const bool jump_off = jump && (left || right);
    if (jump_off) {
      g_on_ladder = false;
      fh = 0;
      g_ladder_cooldown = Window::dt_now_ + 120;
      vspeed = -310.0f;
      hspeed = left ? -140.0f : 140.0f;
      self.flip = hspeed < 0.0f ? 0 : 1;
      self.action_animate = true;
      CharacterLogicSystem::RunAction(self, u"jump");
    } else {
      if (up) {
        vspeed = -100.0f;
      } else if (down) {
        vspeed = 100.0f;
      } else {
        vspeed = 0.0f;
      }
      self.pos.x = kLadderX;
      self.pos.y += vspeed * dt;
      self.flip = 0;
      CharacterLogicSystem::RunAction(self, u"ladder");
      self.action_animate = vspeed != 0.0f;
      if (self.pos.y < kLadderTop) {
        // 梯子最高点：停在顶端，继续按上动画不再播放。
        self.pos.y = kLadderTop;
        vspeed = 0.0f;
        self.action_animate = false;
      } else if (self.pos.y > kLadderBottom) {
        // 梯子最下方：按下后脱离梯子回到地面。
        self.pos.y = kLadderBottom;
        g_on_ladder = false;
        g_ladder_cooldown = Window::dt_now_ + 80;
        fh = 1;
        hspeed = 0.0f;
        vspeed = 0.0f;
        self.action_animate = true;
        CharacterLogicSystem::RunStandAction(self);
      }
    }
  } else if (fh == 0) {
    vspeed += 2000.0f * dt;
    if ((up || down) && near_ladder && self.pos.y > kLadderTop &&
        self.pos.y <= kLadderBottom + 5.0f &&
        Window::dt_now_ >= g_ladder_cooldown) {
      // 和地图一样：空中（跳跃中）靠到梯子范围内按上下都能抓住。
      g_on_ladder = true;
      self.pos.x = kLadderX;
      self.pos.y = std::clamp(self.pos.y, kLadderTop, kLadderBottom);
      self.flip = 0;
      vspeed = 0.0f;
      hspeed = 0.0f;
      CharacterLogicSystem::RunAction(self, u"ladder");
    } else {
      Physic::Fall(self.pos, dt, hspeed, vspeed,
                   CharacterStatGameInstance::GetVspeedMin(),
                   CharacterStatGameInstance::GetVspeedMax(), PreviewBorder(),
                   true, false, fh, page, fhs);
      self.pos.x = std::clamp(self.pos.x, kSceneX, kSceneX + kSceneW);
      CharacterLogicSystem::RunAction(self, u"jump");
      self.action_animate = true;
    }
  } else {
    if (left && !right) {
      hforce = -1400.0f;
    } else if (right && !left) {
      hforce = 1400.0f;
    } else {
      hforce = 0.0f;
    }
    if (jump) {
      vspeed = CharacterStatGameInstance::GetVspeedMin() * 0.1f;
      fh = 0;
      CharacterLogicSystem::RunAction(self, u"jump");
    } else if (near_ladder && Window::dt_now_ >= g_ladder_cooldown &&
               ((up && std::abs(self.pos.y - kLadderBottom) <= 5.0f) ||
                (down && self.pos.y >= kLadderTop - 10.0f &&
                 self.pos.y <= kLadderTop))) {
      // 和地图 RunClimb 一样：站在梯子底端按上键才能抓；
      // 站在梯子顶端（有平台）按下键才能抓。地面上按↓不会抓梯子。
      g_on_ladder = true;
      self.pos.x = kLadderX;
      hspeed = 0.0f;
      vspeed = 0.0f;
      CharacterLogicSystem::RunAction(self, u"ladder");
    } else if (down && !up) {
      // 和地图 RunProne 一样：站在地面上按↓趴下。
      hforce = 0.0f;
      hspeed = 0.0f;
      vspeed = 0.0f;
      CharacterLogicSystem::RunAction(self, u"prone");
      self.action_animate = true;
    } else {
      Physic::Walk(self.pos, dt, hspeed, vspeed, hforce,
                   CharacterStatGameInstance::GetHspeedMin(),
                   CharacterStatGameInstance::GetHspeedMax(), 800.0f, true, fh,
                   PreviewBorder(), fhs);
      self.pos.x = std::clamp(self.pos.x, kSceneX, kSceneX + kSceneW);
      // 朝向：有方向键时跟按键；松开后跟速度方向，用 1px/s 死区避免减速瞬间
      // hspeed 抖动导致人物突然转身（松开右键却朝左）。
      if (left && !right) {
        self.flip = 0;
      } else if (right && !left) {
        self.flip = 1;
      } else if (hspeed < -1.0f) {
        self.flip = 0;
      } else if (hspeed > 1.0f) {
        self.flip = 1;
      }
      if (hspeed != 0.0f) {
        CharacterLogicSystem::RunWalkAction(self);
      } else {
        CharacterLogicSystem::RunStandAction(self);
      }
      self.action_animate = true;
    }
  }

  // 商城里的宠物：饥饿/寿命/药剂袋这些与地形无关的部分照跑
  // （PetLogicSystem::RunCashShopTick），跟随**直接走地图那一套** RunFollow
  // （PetLogicSystem::RunFollowOne）—— 预览台已经有假 foothold，物理/起跳/
  // 挂背/跟丢拉回 warp 全部按普通地图跑。
  // 主人在梯子上的状态要让 RunFollow 的 is_self 分支看得到。
  CharacterLogicSystem::self_lr_ = g_on_ladder ? 1 : 0;
  CharacterLogicSystem::self_fh_ = static_cast<int32_t>(g_fh);
  PetLogicSystem::RunCashShopTick();
  // 显示中的那只宠物：试用宠物顶替自己的宠物（maplegd preview_pet 的语义），
  // petOn/petOff 藏起来时两只都不动。
  constexpr float kPetMinX = kSceneX + 4.0f;
  const float kPetMaxX = kSceneX + kSceneW - 4.0f;
  auto run_shown_pet = [&](GamePet& pet) {
    PetLogicSystem::RunFollowOne(pet);
    // 预览台左右是有墙的（假 foothold 比画面宽），这里把宠物夹回场景内，
    // 否则它会走到 clip 外面看不见。挂背时 pos 就是主人坐标，钳一下是空操作。
    pet.pos.x = std::clamp(pet.pos.x, kPetMinX, kPetMaxX);
    // 气泡到期消失（地图里由 ChatballoonLogicSystem 做同样的事）。
    if (pet.chatballoon.has_value() &&
        pet.chatballoon->destroy <= Window::dt_now_) {
      pet.chatballoon = std::nullopt;
    }
  };
  if (PetVisible()) {
    if (g_preview_pet.has_value()) {
      run_shown_pet(*g_preview_pet);
      // 刚选中它：冒一次 Hello!（maplegd CashShopStage._pet_greeting）。
      if (g_pet_greeting) {
        g_pet_greeting = false;
        PetGameInstance::Say(*g_preview_pet,
                             WzResource::LoadMSString(u"cash/t20", u"Hello!"));
      }
    } else {
      for (auto& pet : PetGameInstance::data_) {
        run_shown_pet(pet);
      }
    }
  }

  CharacterLogicSystem::RunAnimate(self);
  // 表情商品（0516xxxx）需要在商城里自己推进脸部动画，播完自动回 default。
  CharacterLogicSystem::FaceAnimate(self);
  // 聊天气泡到期消失（普通地图里由 ChatballoonLogicSystem 做同样的事）。
  if (self.chatballoon.has_value() &&
      self.chatballoon->destroy <= Window::dt_now_) {
    self.chatballoon = std::nullopt;
  }
  return true;
}

void CashShopUiSystem::RenderBackgrnd() {
  auto* node = FindBackgrnd();
  if (node == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(node);
  // 整张底图铺满窗口，不跟舞台偏移走（偏移后右边/下边会露出窗口底色）。
  SDL_FRect pos_rect = {
      g_cash_shop_pos.x - kStageOffset.x,
      g_cash_shop_pos.y - kStageOffset.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}

void CashShopUiSystem::RenderAvatar() {
  SDL_Rect clip{static_cast<int>(g_cash_shop_pos.x + kSceneX),
                static_cast<int>(g_cash_shop_pos.y + kSceneY),
                static_cast<int>(kSceneW), static_cast<int>(kSceneH)};
  SDL_SetRenderClipRect(Window::renderer_, &clip);
  auto& self = CharacterGameInstance::self_;
  // 试穿小人和地图上一样按「世界坐标 - camera」绘制，但商城画布整体从
  // g_cash_shop_pos 开始（分辨率大于 1366x768 时不为 0）。这里临时把 camera
  // 挪到画布原点，人物/宠物/名片才会落在 preview 的场景框里；画完恢复。
  auto& camera = CameraGameInstance::camera_;
  const float saved_camera_x = camera.x;
  const float saved_camera_y = camera.y;
  camera.x = -g_cash_shop_pos.x;
  camera.y = -g_cash_shop_pos.y;
  // 宠物：在场宠物（或试用宠物）都走地图同一套 PetRenderSystem；
  // 地面宠物画在角色之前（在主人身后）；主人在梯子上时挂背的宠物
  // 改由角色之后的一趟绘制（和地图一致）。
  // petOn/petOff 藏起来、或 takeoff 拿掉时不画。
  {
    // 先决定这一帧要画哪些宠物，再临时替换全局列表（PetRenderSystem 读它）。
    // 注意不能"只把 data_ move 走"就完事：那样"画自己的宠物"这一支拿到的
    // 是空列表，宠物在商城里直接消失；而且下一帧 RunTimers 看到 data_ 空
    // 就会 Refresh() 重建，宠物的动作/跟随状态每帧都被重置。
    std::vector<GamePet> draw;
    if (PetVisible()) {
      if (g_preview_pet.has_value()) {
        // 试用宠物顶替自己的宠物（maplegd preview_pet 的语义）。
        draw.push_back(*g_preview_pet);
      } else {
        draw = PetGameInstance::data_;
      }
    }
    auto saved_pets = std::move(PetGameInstance::data_);
    auto saved_others = std::move(PetGameInstance::others_);
    PetGameInstance::data_ = std::move(draw);
    PetGameInstance::others_.clear();
    // 和地图一样分两趟（scene_system_instance.cpp:159 / 199）：
    // 地面宠物画在角色之前（在主人身后）；挂背的宠物在角色之后绘制。
    // 预览台只有 page 0（假 foothold / self.page 都归 0）。
    PetRenderSystem::Render(0, false);
    // 试穿中的效果道具（501xxxx）：普通效果画 effect/default，spectrum 残影用
    // 试穿小人自身的快照；两者都画在人物身后，所以在人物之前画。传 0 是为了在
    // 取下试穿道具时清掉预览残影状态。
    CharacterRenderSystem::RenderEffectItemPreview(self, g_preview_effect_item);
    // 试穿效果道具时只显示正在试的那一件：角色身上已经启用/装备的效果道具
    // 会和预览效果同时画出来，看起来像多个特效叠加。渲染角色期间临时隐藏
    // 当前效果道具，渲染完立即恢复。
    const uint32_t active_effect = ItemGameInstance::GetActiveEffectItem();
    const bool hide_active_effect =
        g_preview_effect_item != 0 && active_effect != 0;
    if (hide_active_effect) {
      ItemGameInstance::SetActiveEffectItem(0);
    }
    CharacterRenderSystem::RenderCharacter(self);
    if (hide_active_effect) {
      ItemGameInstance::SetActiveEffectItem(active_effect);
    }
    PetRenderSystem::Render(0, true);
    PetRenderSystem::RenderChatballoons();
    PetGameInstance::data_ = std::move(saved_pets);
    PetGameInstance::others_ = std::move(saved_others);
  }
  // 名片和聊天气泡直接用普通地图的渲染函数，保证样式/位置一致。
  CharacterRenderSystem::RenderNametag(self);
  CharacterRenderSystem::RenderChatballoon(self);
  camera.x = saved_camera_x;
  camera.y = saved_camera_y;
  SDL_SetRenderClipRect(Window::renderer_, nullptr);
}

bool CashShopUiSystem::Render() {
  // 弹窗打开时，下层商城的 hover 全部失效（tooltip / 按钮高亮 / 卡片高亮）。
  // NoticeUi 是模态的，同样要挡住它下面的所有 hover。
  const bool notice_open = IsNoticeOpen();
  g_hover_blocked = g_checkout_open || notice_open;
  RenderBackgrnd();
  RenderPanel(u"preview/backgrnd");
  RenderPanel(u"cashLocker/backgrnd");
  RenderPanel(u"itemInven/backgrnd");
  RenderPreviewPanel();
  RenderCashLocker();
  RenderItemInvenPanel();
  RenderContextPanel();
  RenderSaleList();
  RenderWallet();
  RenderAvatar();
  RenderHoverTooltip();
  // 展开的排序列表压在面板之上、tooltip 之下。
  RenderComboList(0);
  RenderComboList(1);
  // 弹窗自己的按钮需要 hover，恢复命中检测。
  // NoticeUi 在最上层时 Checkout 也不能 hover。
  g_hover_blocked = notice_open;
  RenderCheckout();
  g_hover_blocked = g_checkout_open || notice_open;
  return true;
}

bool CashShopUiSystem::Event(SDL_Event* event) {
  // 商城里屏蔽其它 UI 的快捷键（角色面板 / 背包 / 任务 / 好友 / 菜单……），
  // 只放行移动、跳跃这类 action 键。返回 false 会中断事件派发，
  // 后面的 KeyboardInputSystem 就不会把它当成 UI 键去 Toggle 面板。
  auto is_ui_key = [](SDL_Scancode scancode) {
    auto it = KeyboardGameInstance::data_.find(scancode);
    return it != KeyboardGameInstance::data_.end() && it->second.type == "ui";
  };
  switch (event->type) {
    case SDL_EVENT_TEXT_INPUT: {
      auto* text = FocusedText();
      if (text == nullptr) {
        return true;
      }
      if (static_cast<int>(text->size()) < FocusedTextLimit(g_edit_focus)) {
        *text += Utf8ToU16(event->text.text);
        ApplyEditChange();
      }
      return false;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        if (g_checkout_open) {
          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
          g_checkout_open = false;
          g_checkout_entries.clear();
          return false;
        }
        if (g_open_combo >= 0) {
          g_open_combo = -1;
          return false;
        }
        // 输入状态下先退出输入，再按一次才关商城。
        if (g_edit_focus != EditFocus::kNone) {
          FocusEdit(EditFocus::kNone);
          return false;
        }
        AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
        Close();
        return false;
      }
      if (g_edit_focus != EditFocus::kNone) {
        auto* text = FocusedText();
        if (event->key.scancode == SDL_SCANCODE_BACKSPACE) {
          if (text != nullptr && !text->empty()) {
            text->pop_back();
            ApplyEditChange();
          }
          return false;
        }
        if (event->key.scancode == SDL_SCANCODE_RETURN ||
            event->key.scancode == SDL_SCANCODE_KP_ENTER) {
          if (g_edit_focus == EditFocus::kChat) {
            SubmitChatMessage();
          } else {
            FocusEdit(EditFocus::kNone);
          }
          return false;
        }
      }
      if (is_ui_key(event->key.scancode)) {
        return false;
      }
      return true;
    }
    case SDL_EVENT_KEY_UP: {
      if (is_ui_key(event->key.scancode)) {
        return false;
      }
      return true;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      // 两个面板都是 6 列，滚一格 = 一行。
      const int step = event->wheel.y > 0.0f ? -kLockerCols : kLockerCols;
      // 上限必须按各自面板当前显示的条数算（搜索/排序之后会变），共用或写死
      // 都会让面板滚到越界、一格都画不出来。
      auto scroll = [step](int val, int count, int visible) {
        return std::clamp(val + step, 0, std::max(0, count - visible));
      };
      if (MouseIn(g_cash_shop_pos.x + 170.0f, g_cash_shop_pos.y + 400.0f,
                  269.0f, 146.0f)) {
        g_locker_scroll = scroll(g_locker_scroll,
                                 static_cast<int>(LockerShown().size()),
                                 kLockerCols * kLockerRows);
        return false;
      }
      if (MouseIn(g_cash_shop_pos.x + 170.0f, g_cash_shop_pos.y + 550.0f,
                  269.0f, 214.0f)) {
        g_item_inven_scroll = scroll(g_item_inven_scroll,
                                     static_cast<int>(ItemInvenShown().size()),
                                     kItemInvenCols * kItemInvenRows);
        return false;
      }
      return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        // 和其他 UI 一致：点到商城里的可交互元素就播按钮点击音。
        if (HandleCashShopClick(Window::mouse_pos_.x, Window::mouse_pos_.y)) {
          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
        }
      }
      return false;
    }
    default: {
      break;
    }
  }
  return true;
}

void CashShopUiSystem::LoadCashLocker(const GameSaveData& save) {
  g_locker_items = save.cash_locker;
  g_locker_sel.clear();
  g_delete_armed = false;
  g_locker_next_serial = 1;
  std::flat_set<uint64_t> used_serials;
  for (auto& item : g_locker_items) {
    item.count = std::max(1, item.count);
    if (item.serial == 0 || used_serials.contains(item.serial)) {
      item.serial = g_locker_next_serial;
    }
    used_serials.insert(item.serial);
    g_locker_next_serial = std::max(g_locker_next_serial, item.serial + 1);
  }
}

void CashShopUiSystem::SaveCashLocker(GameSaveData& save) {
  save.cash_locker = g_locker_items;
}

void CashShopUiSystem::Open() {
  // 每次进入都从默认状态开始：上一次可能压根没走 Close()——服务器掉线会把
  // 玩家直接从商城里踢回登录页——残留的 visible/fading 不该拦住这次进入。
  // 面板、试穿、预览宠物这些数据本来就在 OpenImmediate 里整体重置，这里只
  // 补上这两个标记（以及 Toggle/IsOpen 改成看系统列表，不再依赖它们）。
  g_cash_shop_visible = false;
  g_cash_shop_fading = false;

  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }

  g_return_pos = FindNearestSp(CharacterGameInstance::self_.pos);

  auto wh = LoadWh();
  const auto& camera = CameraGameInstance::camera_;
  // 居中 + 舞台偏移（和 maplegd 的 CashShopStage 一样：整张图右 6、下 1）。
  g_cash_shop_pos.x = (camera.w - wh.x) / 2 + kStageOffset.x;
  g_cash_shop_pos.y = (camera.h - wh.y) / 2 + kStageOffset.y;

  g_cash_shop_fading = true;
  FadeSystemInstance::EnterIn([] { OpenImmediate(); });
}

void CashShopUiSystem::Close() {
  if (!g_cash_shop_visible) {
    return;
  }
  g_cash_shop_visible = false;
  // 淡出期间保持当前外观（含试用宠物），等回到地图场景（黑屏加载时）
  // 再一起还原：外观回到进店前，试用宠物不带到地图上。
  SceneSystemInstance::on_prepare_cb_ = [] {
    RestoreDecoSnapshot();
    g_preview_pet = std::nullopt;
    g_pet_hidden = false;
    g_pet_removed = false;
    g_pet_greeting = false;
    g_preview_effect_item = 0;
    g_preview_items.clear();
    g_preview_offset = 0;
    // 预览台把 self.page 归 0 了（假 foothold 只有 page 0），回地图要还原，
    // 否则多图层地图上人物的前后景顺序会串。
    CharacterGameInstance::self_.page = g_saved_self_page;
  };
  FocusEdit(EditFocus::kNone);
  g_open_combo = -1;

  SceneSystemInstance::EnterCashShopReturn(SceneSystemInstance::map_id_,
                                           g_return_pos);
}

void CashShopUiSystem::RestoreTrialLook() {
  // 判断用 IsOpen()（系统列表），别看 g_cash_shop_visible：那个标记在
  // "服务器掉线把人踢回登录页"之后会残留成 true，用它判断会拿上一轮的
  // deco 快照去覆盖现在这身装备。
  if (!IsOpen()) {
    return;
  }
  RestoreDecoSnapshot();
  // 预览台改的站位/朝向/页号一并还原：存盘拿它们算 portal_id 并存
  // state.x/y/flip，留着预览台的值会让下次登录出生的传送门变成错的。
  CharacterGameInstance::self_.page = g_saved_self_page;
  CharacterGameInstance::self_.pos = g_saved_self_pos;
  CharacterGameInstance::self_.flip = g_saved_self_flip;
}

void CashShopUiSystem::Toggle() {
  // 用"商城是否真的挂在系统列表里"判断开没开，不要看 g_cash_shop_visible：
  // 服务器掉线把玩家踢回登录页时不会有 Close()，那个标记会残留成 true，
  // 用它判断就会把第一次点击误导成 Close()（白跑一次回图握手，还会用上一轮
  // 的 deco 快照去还原装备）。残留状态由 Open()/OpenImmediate() 在进入时重置。
  if (std::ranges::contains(System::logic_systems_, &CashShopUiSystem::Run)) {
    Close();
  } else {
    Open();
  }
}

bool CashShopUiSystem::IsOpen() {
  return std::ranges::contains(System::logic_systems_, &CashShopUiSystem::Run);
}

}  // namespace sdlms
