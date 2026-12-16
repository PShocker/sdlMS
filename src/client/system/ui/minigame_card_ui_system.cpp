#include "src/client/system/ui/minigame_card_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/ui/minigame_omok_ui_system.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace sdlms {

namespace {

// 全屏版 Minigame.img/MatchCards/backgrnd 布局（像素实测）：
// 左侧 x0-362 为卡区；右侧 378-545 为两块站位白板 y49-150、
// 两块分数小板 y169-205；底部 y389-410 为按钮条。
// MatchCards/backgrnd 的右侧面板和 Omok 完全同构：
//   头像框 395..475 / 500..580，阴影椭圆 y≈122；名牌行 y145..165；
//   两行表格 169..183 / 185..200（标签格 383..411 / 497..525，
//   数值格 412..474 / 526..588）；聊天白框 260..362；输入框 372..386。
// 人物站在槽位里的阴影椭圆上：椭圆实测 x411..446 / x525..560，中心 428.5 / 542.5，
// 脚底取中心 y122；名牌紧贴脚底放在 y124。
constexpr float kSlotX[2] = {433, 547};
constexpr float kSlotY = 122;
constexpr float kNameTagY = 124;
constexpr float kScoreCx[2] = {443, 557};   // 数值格中心
constexpr float kScoreValueX[2] = {417, 531};  // 数值格左边缘 + 5
// 右侧表格 4 行（MatchCards/backgrnd 实测）
constexpr float kRowTop[4] = {150, 169, 185, 202};
constexpr float kRowH[4] = {16, 15, 16, 16};
constexpr float kLabelCx[2] = {397, 511};      // 标签格中心
constexpr float kValueLeft[2] = {414, 528};    // 数值格左边缘（回合标记用）
constexpr float kScoreRowY[2] = {169, 185};
constexpr float kLampCx[2] = {397, 511};    // 标签格中心
constexpr float kLampRowY = 185;
constexpr float kChatLogY = 264;
// 每回合限时（与服务端一致，准备阶段用来显示总时长）。
constexpr uint64_t kTurnTimeoutMs = 30 * 1000;
constexpr float kChatLineH = 14;

// 底栏动作按钮：都放在 LEAVE 左边（LEAVE 在 549..590）。
// READY 在左，START 在右；双方都准备后房主才能点 START。
constexpr SDL_FRect kReadyBtnRect = {392, 397, 65, 19};
constexpr SDL_FRect kStartBtnRect = {465, 397, 65, 19};
constexpr SDL_FRect kFooterActionRect = kReadyBtnRect;
constexpr SDL_FRect kStartRect = kStartBtnRect;   // 房主：开始
constexpr SDL_FRect kReadyCardRect = kReadyBtnRect;  // 准备
constexpr SDL_FRect kForfeitRect = {386, 397, 50, 17};   // 右侧面板底栏
constexpr SDL_FRect kDrawRect = {440, 397, 54, 17};

// 聊天区（右侧面板下半部分）与滚动条几何，两个小游戏共用同一套坐标。
constexpr float kChatTextX = 392;    // 文本左边
constexpr int kChatMaxLines = 6;     // 每次可见行数
constexpr float kChatBoxX = 388;     // 聊天框（滚轮/点击判定）
constexpr float kChatBoxY = 260;
constexpr float kChatBoxW = 160;
constexpr float kChatBoxH = 100;
constexpr float kScrollbarX = 575;  // 背景预留的滚动条槽位
constexpr float kScrollbarY = 258;
constexpr float kScrollbarW = 15;
constexpr float kScrollbarH = 104;
constexpr SDL_FRect kEnterRect = {540, 371, 39, 17};  // 聊天输入框右边的 ENTER 按钮

constexpr SDL_FRect kLeaveRect = {549, 397, 41, 17};

std::u16string U16FromNum(uint32_t num) {
  auto s = std::to_string(num);
  return {s.begin(), s.end()};
}

}  // namespace

SDL_FPoint MinigameCardUiSystem::LoadWh() {
  return {598, 419};
}

bool MinigameCardUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void MinigameCardUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  auto [w, h] = LoadWh();
  auto& camera = CameraGameInstance::camera_;
  // 窗口按整数像素摆，避免半像素导致的整体偏移/发虚。
  pos_.x = std::floor((camera.w - w) / 2.0f);
  pos_.y = std::floor((camera.h - h) / 2.0f);
  show_self_ = CharacterGameInstance::self_;
  MinigameOmokUiSystem::PrepareShowCharacter(show_self_);
  chat_input_.Close();
  chat_input_ = TextInput{
      .max_size = 60,
      .text = u"",
      .composition = u"",
      .disable = false,
      .active = false,
      .r = SDL_Rect{static_cast<int>(pos_.x + 390),
                    static_cast<int>(pos_.y + 372), 146, 15},
      .pos = {0, 0},
      .font_color = {0, 0, 0, 255},
      .cur_color = {0, 0, 0, 255},
      .font_size = 12,
  };
  // 只开 IME：Active() 会调 SDL_StartTextInput，字符走 TEXT_INPUT；
  // 若同时开 kLetter，KEY_DOWN 回退也会插一次，导致每个字母重复两遍。
  chat_input_.type.set(TextInput::kIme);

  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void MinigameCardUiSystem::Close() {
  chat_input_.Close();
  if (std::ranges::find(System::event_systems_, &KeyboardInputSystem::Event) ==
      System::event_systems_.end()) {
    System::event_systems_.push_back(KeyboardInputSystem::Event);
  }
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void MinigameCardUiSystem::AddChat(const std::u16string& line) {
  chat_log_.push_back(line);
  if (chat_log_.size() > 100) {
    chat_log_.erase(chat_log_.begin());
  }
}

void MinigameCardUiSystem::QueueFlipBack(int a, int b, uint64_t at) {
  if (a >= 0 && a < kCardCount) {
    flip_back_pending_.emplace_back(a, at);
  }
  if (b >= 0 && b < kCardCount) {
    flip_back_pending_.emplace_back(b, at);
  }
}

void MinigameCardUiSystem::ResetRound() {
  for (auto& f : face_) {
    f = Face::kBack;
  }
  for (auto& c : cards_) {
    c = 0;
  }
  for (auto& t : match_fx_at_) {
    t = 0;
  }
  for (auto& t : match_fx_slot_) {
    t = 0;
  }
  for (auto& t : flip_at_) {
    t = 0;
  }
  preview_start_ = 0;
  for (auto& t : flip_to_) {
    t = 0;
  }
  pair_score_[0] = 0;
  pair_score_[1] = 0;
  picked_ = 0;
  flip_back_pending_.clear();
  result_ = -1;
  my_turn_ = false;
  draw_pending_ = false;
}

void MinigameCardUiSystem::SendStep(uint8_t step, uint8_t x) {
  fbs::ClientCharacterMinigameT m;
  m.step = step;
  m.x = x;
  ClientRequest::SendToHost(m);
}

void MinigameCardUiSystem::EnterRoomByItem() {
  // x=1：卡片配对房（GameKind=2，30 张）。
  SendStep(0, 1);
}

void MinigameCardUiSystem::EnsureItem() {
  auto& items = PackageGameInstance::data_[(int)ItemEnum::kInstall];
  for (auto& itm : items) {
    if (itm->id.starts_with(u"040801")) {
      return;
    }
  }
  for (auto& slot : items) {
    if (slot->id.empty()) {
      slot = ItemGameInstance::LoadItem(u"04080100", 1);
      return;
    }
  }
}

void MinigameCardUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/MatchCards/backgrnd"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(backgrnd->w),
      static_cast<float>(backgrnd->h),
  };
  Window::Render(backgrnd, nullptr, &pos_rect);

}

void MinigameCardUiSystem::RenderPlayers() {
  static auto name_tag = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/nameTag0"));
  static auto name_tag_empty = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/emptyTag"));

  Freetype::LoadSize(12);

  auto draw_side = [&](int slot, bool present, const std::u16string& name,
                       GameCharacter* g) {
    // 角色立绘（095 GetActionPosition：站台，slot0 朝右 / slot1 朝左）。
    if (present && g != nullptr) {
      CharacterLogicSystem::ResetUiPreview(*g);
      const auto& avatars = CharacterGameInstance::avatar_data_;
      const auto& faces = CharacterGameInstance::face_data_;
      bool ready = avatars.contains(g->head) && avatars.contains(g->body) &&
                   avatars.contains(g->hair) && faces.contains(g->face.id) &&
                   faces.at(g->face.id).data.contains(g->face.action);
      if (ready) {
        auto& camera = CameraGameInstance::camera_;
        g->pos = {std::floor(pos_.x + kSlotX[slot] + camera.x),
                  std::floor(pos_.y + kSlotY + camera.y)};
        g->flip = 0;  // 统一朝左
        // 小游戏窗口里的人物保持静止（不走 idle/blink 动画）。
        g->action_index = 0;
        g->face.index = 0;
        CharacterRenderSystem::RenderCharacter(*g);
      }
    }

    // 名牌（站位下方）。
    SDL_FRect tag_rect{pos_.x + kSlotX[slot] - 44, pos_.y + kNameTagY,
                       static_cast<float>(name_tag->w),
                       static_cast<float>(name_tag->h)};
    if (present) {
      Freetype::LoadColor(255, 255, 255, 255);
    } else {
      Freetype::LoadColor(150, 150, 150, 255);
    }
    Window::Render(present ? name_tag : name_tag_empty,
                      nullptr, &tag_rect);
    if (!name.empty()) {
      // 名字在名片框里水平+垂直居中。
      const float name_w = Freetype::LoadW(name);
      const float line_h = Freetype::LoadLh();
      Freetype::DrawLine(
          name, std::floor(tag_rect.x + (tag_rect.w - name_w) / 2.0f),
          std::floor(tag_rect.y + (tag_rect.h - line_h) / 2.0f) - 1.0f);
    }
  };

  bool me_left = my_slot_ == 0;
  if (me_left) {
    draw_side(0, true, CharacterGameInstance::self_.name, &show_self_);
    draw_side(1, has_peer_, peer_name_, has_peer_ ? &peer_ : nullptr);
  } else {
    draw_side(1, true, CharacterGameInstance::self_.name, &show_self_);
    draw_side(0, has_peer_, peer_name_, has_peer_ ? &peer_ : nullptr);
  }
}

void MinigameCardUiSystem::RenderCards() {
  static auto back = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/MatchCards/card/back2"));
  // 095 MatchCards/effect0|1|2：同一套发光边框的三种颜色。
  // 配对者 slot0 → effect0（绿），slot1 → effect1（蓝），其它/未知 → effect2（粉）。
  // origin (6,5)，以 3 倍缩放出现后常驻在配对成功的卡上。
  static auto fx0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/MatchCards/effect0"));
  static auto fx1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/MatchCards/effect1"));
  static auto fx2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/MatchCards/effect2"));
  auto fx_of = [&](int idx) -> SDL_Texture* {
    switch (match_fx_slot_[idx]) {
      case 0: return fx0 != nullptr ? fx0 : fx2;
      case 1: return fx1 != nullptr ? fx1 : fx2;
      default: return fx2;
    }
  };
  auto tex_of = [&](int idx) -> SDL_Texture* {
    auto v = cards_[idx];
    auto* node = WzResource::ui_->find(
        u"Minigame.img/MatchCards/card/" +
        std::u16string{U16FromNum(static_cast<uint32_t>(v))});
    return WzResource::LoadTexture(node);
  };

  // ---- 开局预览序列：逐张翻开 → 最后一张停 5s → 全体翻回 ----
  // 时间轴全部由 preview_start_ 推出来，不额外存状态：
  //   第 i 张在 i*kPreviewStaggerMs 开始翻，kRevealSpanMs 时最后一张翻完，
  //   停 kPreviewHoldMs 后在 kBackAtMs 全体翻回，kEndAtMs 预览结束、开放翻牌。
  constexpr uint64_t kRevealSpanMs =
      (kCardCount - 1) * kPreviewStaggerMs + kFlipMs;
  constexpr uint64_t kBackAtMs = kRevealSpanMs + kPreviewHoldMs;
  constexpr uint64_t kEndAtMs = kBackAtMs + kFlipMs;
  const uint64_t now = Window::dt_now_;
  bool preview = preview_start_ != 0;
  uint64_t preview_el = 0;
  if (preview) {
    preview_el = now - preview_start_;
    // 逐张打上“背面→正面”的翻转动画（重复调用不会覆盖已有时间戳）。
    for (int i = 0; i < kCardCount; ++i) {
      const uint64_t at = static_cast<uint64_t>(i) * kPreviewStaggerMs;
      if (preview_el >= at && flip_at_[i] == 0) {
        flip_at_[i] = preview_start_ + at;
        flip_to_[i] = 0;
      }
    }
    // 停顿结束：还没翻回的全部打上“正面→背面”的动画。
    if (preview_el >= kBackAtMs) {
      for (int i = 0; i < kCardCount; ++i) {
        if (flip_to_[i] == 0) {
          flip_at_[i] = preview_start_ + kBackAtMs;
          flip_to_[i] = 1;
        }
      }
    }
    if (preview_el >= kEndAtMs) {
      preview = false;
      preview_start_ = 0;  // 序列结束，玩家可以开始翻牌
    }
  }

  for (int i = 0; i < kCardCount; ++i) {
    float x = pos_.x + kCardOriginX + (i % kCardCols) * kCardGapX;
    float y = pos_.y + kCardOriginY + (i / kCardCols) * kCardGapY;

    // 翻牌特效（095 TurnUpCard_Pic/TurnUpCard_Back）：160ms 内宽度 1→0→1，
    // 前半段还是背面，后半段换成正面，看起来像真的把牌翻过来。
    bool flipping = false;
    bool show_back_mid = false;
    float sx = 1.0f;
    if (flip_at_[i] != 0) {
      const uint64_t el = Window::dt_now_ - flip_at_[i];
      if (el < kFlipMs) {
        const float t = static_cast<float>(el) / static_cast<float>(kFlipMs);
        sx = std::fabs(1.0f - 2.0f * t);
        if (sx < 0.06f) {
          sx = 0.06f;
        }
        flipping = true;
        show_back_mid = t < 0.5f;
      }
    }
    const float draw_w = kCardW * sx;
    SDL_FRect r{x + (kCardW - draw_w) / 2.0f, y, draw_w, kCardH};

    // 预览里这张牌是否已经在展示正面（翻回阶段交给下面的翻转动画）。
    const bool preview_open =
        preview && preview_el < kBackAtMs &&
        preview_el >= static_cast<uint64_t>(i) * kPreviewStaggerMs;
    bool open = face_[i] == Face::kOpen || face_[i] == Face::kMatched ||
                preview_open;
    if (flipping) {
      if (flip_to_[i] == 0) {
        // 翻开：前半段背面收窄，后半段正面展开。
        open = !show_back_mid;
      } else {
        // 翻回：前半段正面收窄，后半段背面展开。
        open = show_back_mid;
      }
    }
    if (open && cards_[i] <= 14) {
      auto* tex = tex_of(i);
      SDL_SetTextureAlphaMod(tex, face_[i] == Face::kMatched ? 200 : 255);
      Window::Render(tex, nullptr, &r);
    } else {
      SDL_SetTextureAlphaMod(back, 255);
      Window::Render(back, nullptr, &r);
    }

    // 卡面光效（095 DrawEffect）：出现时从 3 倍缩到 1 倍（zoom 300），之后常驻。
    //   配对成功 → 配对者的颜色（effect0 绿 / effect1 蓝）；
    //   玩家选中（翻开的牌还没判定）→ 中性粉框 effect2。
    SDL_Texture* fx = nullptr;
    uint64_t fx_at = 0;
    if (face_[i] == Face::kMatched) {
      fx = fx_of(i);
      fx_at = match_fx_at_[i];
    } else if (face_[i] == Face::kOpen) {
      fx = fx2;
      // 翻开瞬间开始放大出现；翻回的牌 face_ 先变回背面，光效跟着消失。
      fx_at = flip_at_[i];
    }
    if (fx != nullptr && fx_at != 0) {
      constexpr uint64_t kFxMs = 300;
      float scale = 1.0f;
      uint64_t el = Window::dt_now_ - fx_at;
      if (el < kFxMs) {
        scale = 3.0f - 2.0f * el / kFxMs;
      }
      // origin (6,5)：绘制左上角 = 卡左上角 - origin，缩放以卡中心为锚。
      float cx = x + kCardW / 2;
      float cy = y + kCardH / 2;
      float w = fx->w * scale;
      float h = fx->h * scale;
      SDL_FRect fx_rect{cx - w / 2, cy - h / 2, w, h};
      Window::Render(fx, nullptr, &fx_rect);
    }
  }
}

void MinigameCardUiSystem::RenderScore() {
  // 右侧表格实测 4 行（MatchCards/backgrnd）：
  //   第 0 行 y150..165  总分（左边标签格放准备 R 徽章）
  //   第 1 行 y169..183  胜场
  //   第 2 行 y185..200  负场
  //   第 3 行 y202..217  平场
  // 标签格 x383..411 / 497..525，数值格 x412..474 / 526..588。
  static auto ready_on = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/readyOn"));
  static auto ready_off = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/readyOff"));
  static auto mark = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/mark"));

  Freetype::LoadSize(12);

  for (int slot = 0; slot < 2; ++slot) {
    // 空槽位不画（参考图里空位只留灰名牌）。
    const bool present = slot == my_slot_ || (has_peer_ && slot != my_slot_);
    if (!present) {
      continue;
    }
    const bool mine = slot == my_slot_;
    const uint32_t win = mine ? my_win_ : my_lose_;
    const uint32_t lose = mine ? my_lose_ : my_win_;
    const uint32_t draw = my_draw_;
    const uint32_t score = pair_score_[slot];

    // 表格四行：总分 / 胜场 / 负场 / 平场。文案读 sdlMS.wz（minigame2/*）。
    const std::u16string values[4] = {
        std::u16string{U16FromNum(score)} +
            WzResource::LoadMSString(u"minigame2/scoreSuffix", u" \u5206"),
        std::u16string{U16FromNum(win)}, std::u16string{U16FromNum(lose)},
        std::u16string{U16FromNum(draw)}};
    const std::u16string labels[4] = {
        u"", WzResource::LoadMSString(u"minigame2/win", u"\u80dc"),
        WzResource::LoadMSString(u"minigame2/lose", u"\u8d1f"),
        WzResource::LoadMSString(u"minigame2/draw", u"\u5e73")};

    Freetype::LoadColor(40, 40, 40, 255);
    for (int row = 0; row < 4; ++row) {
      const float line_h = Freetype::LoadLh();
      const float ty = std::floor(pos_.y + kRowTop[row] +
                                  (kRowH[row] - line_h) / 2.0f) - 1.0f;
      const float vw = Freetype::LoadW(values[row]);
      Freetype::DrawLine(values[row],
                         std::floor(pos_.x + kScoreCx[slot] - vw / 2.0f), ty);
      if (!labels[row].empty()) {
        Freetype::LoadColor(70, 80, 100, 255);
        const float lw = Freetype::LoadW(labels[row]);
        Freetype::DrawLine(labels[row],
                           std::floor(pos_.x + kLabelCx[slot] - lw / 2.0f), ty);
        Freetype::LoadColor(40, 40, 40, 255);
      }
    }

    // 准备 R 徽章：画在第 0 行标签格里（整数坐标）。
    bool ready = phase_ == Phase::kPlaying;
    if (slot == my_slot_) {
      ready = ready || my_ready_;
    } else {
      ready = ready || peer_ready_;
    }
    auto* lamp = ready ? ready_on : ready_off;
    SDL_FRect lamp_rect{
        std::floor(pos_.x + kLabelCx[slot] -
                   static_cast<float>(lamp->w) / 2.0f),
        std::floor(pos_.y + kRowTop[0] +
                   (kRowH[0] - static_cast<float>(lamp->h)) / 2.0f),
        static_cast<float>(lamp->w), static_cast<float>(lamp->h)};
    Window::Render(lamp, nullptr, &lamp_rect);
  }

  // 回合指示：当前行动者那一行的总分前面画 mark（整数坐标）。
  if (phase_ == Phase::kPlaying) {
    const int actor = my_turn_ ? my_slot_ : (1 - my_slot_);
    SDL_FRect r{std::floor(pos_.x + kValueLeft[actor] -
                           static_cast<float>(mark->w) / 2.0f),
                std::floor(pos_.y + kRowTop[0] +
                           (kRowH[0] - static_cast<float>(mark->h)) / 2.0f),
                static_cast<float>(mark->w), static_cast<float>(mark->h)};
    Window::Render(mark, nullptr, &r);
  }
}


void MinigameCardUiSystem::ClampChatScroll() {
  const int total = static_cast<int>(chat_log_.size());
  const int max_scroll = std::max(0, total - kChatMaxLines);
  chat_scroll_ = std::clamp(chat_scroll_, 0, max_scroll);
}

void MinigameCardUiSystem::RenderChatScroll() {
  // 样式和位置都对齐 package UI：直接用 Scroll 组件（Basic.img/VScr4），
  // 放在背景预留的槽位里。
  const int total = static_cast<int>(chat_log_.size());
  const int max_scroll = std::max(0, total - kChatMaxLines);
  Scroll scroll(static_cast<uint32_t>(max_scroll - chat_scroll_),
                static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                static_cast<int32_t>(kScrollbarH),
                static_cast<uint32_t>(kChatMaxLines));
  scroll.pos = {std::floor(pos_.x + kScrollbarX),
                std::floor(pos_.y + kScrollbarY)};
  scroll.top = CursorGameInstance::cursor_ui_ == Render;
  scroll.Render();
}


void MinigameCardUiSystem::SendChat() {
  if (chat_input_.text.empty()) {
    return;
  }
  // 服务端只把消息转给对方，自己这条要本地回显。
  AddChat(CharacterGameInstance::self_.name +
          WzResource::LoadMSString(u"chatSep", u" : ") + chat_input_.text);
  fbs::ClientCharacterMinigameT m;
  m.step = 5;
  m.chat = {chat_input_.text.begin(), chat_input_.text.end()};
  ClientRequest::SendToHost(m);
  chat_input_.text.clear();
  chat_input_.cur = 0;
  chat_input_.composition.clear();
  chat_scroll_ = 0;  // 发完自动回到最新
}

void MinigameCardUiSystem::EventButtonEnter() { SendChat(); }

void MinigameCardUiSystem::RenderChat() {
  ClampChatScroll();
  Freetype::LoadSize(12);
  Freetype::LoadColor(60, 40, 20, 255);
  const int total = static_cast<int>(chat_log_.size());
  int begin = total - kChatMaxLines - chat_scroll_;
  begin = std::max(0, begin);
  const int end_idx = std::min(total, begin + kChatMaxLines);
  for (int i = begin; i < end_idx; ++i) {
    Freetype::DrawLine(chat_log_[i], std::floor(pos_.x + kChatTextX),
                       std::floor(pos_.y + kChatLogY + (i - begin) * kChatLineH));
  }
  RenderChatScroll();
  chat_input_.Render();
}

UIComponents& MinigameCardUiSystem::GetComponent() {
  components_.clear();
  auto add_button = [](const char16_t* path, SDL_FRect rect, bool enable,
                       void (*callback)()) {
    // 禁用时也注册，Button::Render 会画 disabled/0（灰掉），并且不响应 hover/点击。
    Button button{.node = WzResource::ui_->find(path),
                  .rect = rect,
                  .enable = enable,
                  .focused = CursorGameInstance::cursor_ui_ == Render};
    // 按钮按整数像素渲染，避免半像素造成的模糊/偏移。
    button.rect.x = std::floor(pos_.x + rect.x);
    button.rect.y = std::floor(pos_.y + rect.y);
    button.rect.w = std::floor(rect.w);
    button.rect.h = std::floor(rect.h);
    button.callback = callback;
    components_.push_back(button);
  };

  if (phase_ == Phase::kPlaying) {
    // 配对卡只需要“认输”和“退出”，没有悔棋/求和。
    add_button(u"Minigame.img/btForfeit", kForfeitRect, true,
               EventButtonForfeit);
  } else {
    // 双方都可以准备（准备过之后按钮变灰）。
    // 准备按钮可反复切换：已准备时再点一次 = 取消准备（095 OnUserCancelReady）。
    add_button(u"Minigame.img/btReady", kReadyBtnRect, true,
               EventButtonReady);
    if (my_slot_ == 0) {
      // 房主：只有双方都准备后才能点开始。
      add_button(u"Minigame.img/btStart", kStartBtnRect,
                 my_ready_ && peer_ready_, EventButtonStart);
    }
  }
  // 聊天输入框右边的 ENTER 按钮：点击发送。
  add_button(u"Minigame.img/btEnter", kEnterRect, true,
             EventButtonEnter);
  add_button(u"Minigame.img/btLeave", kLeaveRect, true, EventButtonLeave);

  return components_;
}

bool MinigameCardUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}



void MinigameCardUiSystem::RenderTurn() {
  if (phase_ == Phase::kIdle) {
    return;
  }
  // ---- 棋盘底栏（任何阶段都显示）：左侧回合、闹钟右侧的倒数时间 ----
  // 闹钟图标实测 y569..582（中心 575.5）：行盒顶取 566，glyph 中心 ≈ 566 + 9.5。
  const float text_y = std::floor(pos_.y + 392.0f);
  Freetype::LoadSize(12);
  Freetype::LoadColor(235, 235, 235, 255);
  const std::u16string turn_text =
      phase_ == Phase::kPlaying
          ? (my_turn_ ? WzResource::LoadMSString(u"minigameYourTurn")
                      : WzResource::LoadMSString(u"minigameOpponentTurn"))
          : WzResource::LoadMSString(u"minigameReady");
  Freetype::DrawLine(turn_text, std::floor(pos_.x + 14.0f), text_y);

  // 准备/等待阶段显示本回合的总时长（30s），对局中显示剩余秒数。
  // 开局预览期间 turn_deadline_ 已经把预览时长补进去了，显示上仍然封顶 30s。
  uint64_t left = 0;
  if (phase_ == Phase::kPlaying) {
    if (Window::dt_now_ < turn_deadline_) {
      left = (turn_deadline_ - Window::dt_now_) / 1000;
    }
    left = std::min<uint64_t>(left, kTurnTimeoutMs / 1000);
  } else {
    left = kTurnTimeoutMs / 1000;
  }
  auto time_text = WzResource::LoadMSString(u"minigameTimePrefix") +
                   U16FromNum(static_cast<uint32_t>(left)) +
                   WzResource::LoadMSString(u"minigameTimeSuffix");
  Freetype::LoadColor(255, 220, 120, 255);
  // 闹钟图标右侧 6px 起画。
  Freetype::DrawLine(time_text, std::floor(pos_.x + 282.0f), text_y);

  if (phase_ != Phase::kPlaying) {
    return;
  }
  static auto turn =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/turn"));
  if (turn == nullptr) {
    return;
  }
  // 当前行动方的高亮框，罩在头像槽位上（槽位 y 36..143，框 97x115 居中）。
  const int actor = my_turn_ ? my_slot_ : (1 - my_slot_);
  SDL_FRect r{std::floor(pos_.x + kSlotX[actor] - turn->w / 2.0f),
              std::floor(pos_.y + 32.0f), static_cast<float>(turn->w),
              static_cast<float>(turn->h)};
  Window::Render(turn, nullptr, &r);
}

void MinigameCardUiSystem::RenderResult() {
  if (result_ < 0) {
    return;
  }
  static auto win =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/win"));
  static auto lose =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/lose"));
  static auto draw =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/draw"));
  static auto char_win = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/charWin"));
  static auto char_lose = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/charLose"));
  static auto char_draw = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/charDraw"));

  // 大盘面结算横幅（248x117）盖在牌区中央。
  auto* big = result_ == 0 ? win : (result_ == 1 ? lose : draw);
  if (big != nullptr) {
    SDL_FRect r{std::floor(pos_.x + 63.0f), std::floor(pos_.y + 151.0f),
                static_cast<float>(big->w), static_cast<float>(big->h)};
    Window::Render(big, nullptr, &r);
  }

  // 两侧头像上的小牌（79x36，095 画在头像下方 y≈113）。
  auto* my_tag = result_ == 0   ? char_win
                 : result_ == 1 ? char_lose
                                : char_draw;
  auto* peer_tag = result_ == 0   ? char_lose
                   : result_ == 1 ? char_win
                                  : char_draw;
  if (my_tag != nullptr) {
    SDL_FRect r{std::floor(pos_.x + kSlotX[my_slot_] - my_tag->w / 2.0f),
                std::floor(pos_.y + 108.0f), static_cast<float>(my_tag->w),
                static_cast<float>(my_tag->h)};
    Window::Render(my_tag, nullptr, &r);
  }
  if (peer_tag != nullptr && has_peer_) {
    SDL_FRect r{std::floor(pos_.x + kSlotX[1 - my_slot_] - peer_tag->w / 2.0f),
                std::floor(pos_.y + 108.0f), static_cast<float>(peer_tag->w),
                static_cast<float>(peer_tag->h)};
    Window::Render(peer_tag, nullptr, &r);
  }
}

bool MinigameCardUiSystem::Render() {
  // 配对失败延时翻回（095 m_bTurnBack）。
  // Turn every expired pair back over. A queue is required
  // because the server reports a second mismatch without waiting for the
  // first pair, and a card matched in between must keep its face.
  for (auto it = flip_back_pending_.begin();
       it != flip_back_pending_.end();) {
    if (Window::dt_now_ < it->second) {
      ++it;
      continue;
    }
    const int queued = it->first;
    if (queued >= 0 && queued < kCardCount && face_[queued] == Face::kOpen) {
      face_[queued] = Face::kBack;
      flip_at_[queued] = Window::dt_now_;
      flip_to_[queued] = 1;
    }
    it = flip_back_pending_.erase(it);
  }

  // 房间气泡属于地图层：先画，房间窗口再盖在上面。
  RenderBackgrnd();
  // 当前行动方的高亮框要画在头像下面（它是不透明的面板），和 095 的 turn 层一致。
  RenderTurn();
  RenderPlayers();
  // 游戏开始前（等待/准备阶段）只显示房间背景 UI/Minigame.img/MatchCards/backgrnd，
  // 牌阵要等开局后才画。
  if (phase_ == Phase::kPlaying || phase_ == Phase::kResult) {
    RenderCards();
  }
  RenderScore();
  RenderChat();
  RenderUI();
  // 结算特效（095 DrawGameResult）：大横幅 + 头像上的小牌。
  RenderResult();
  return true;
}

int MinigameCardUiSystem::CardAt(float mx, float my) {
  // 095 GetCardPositionFromPoint：卡矩形逐一命中测试。
  SDL_FPoint p{mx, my};
  for (int i = 0; i < kCardCount; ++i) {
    float x = pos_.x + kCardOriginX + (i % kCardCols) * kCardGapX;
    float y = pos_.y + kCardOriginY + (i / kCardCols) * kCardGapY;
    SDL_FRect r{x, y, kCardW, kCardH};
    if (SDL_PointInRectFloat(&p, &r)) {
      return i;
    }
  }
  return -1;
}

void MinigameCardUiSystem::EventButtonStart() {
  SendStep(2);
}

void MinigameCardUiSystem::EventButtonReady() {
  // 切换准备状态：已准备 → 取消准备（x=0），否则准备（x=1）。
  my_ready_ = !my_ready_;
  AudioGameInstance::PlayNow(u"MiniGame.img/Ready");
  SendStep(1, my_ready_ ? 1 : 0);
}

void MinigameCardUiSystem::EventButtonForfeit() {
  SendStep(10);
}

void MinigameCardUiSystem::EventButtonDraw() {
  if (draw_pending_) {
    return;
  }
  draw_pending_ = true;
  SendStep(8);
}

void MinigameCardUiSystem::EventButtonLeave() {
  SendStep(3);
  // 退房时清掉本地准备状态（服务端 ready[] 也会清），避免下次进房一进去就是已准备。
  my_ready_ = false;
  peer_ready_ = false;
  has_peer_ = false;
  phase_ = Phase::kIdle;
  Close();
}

bool MinigameCardUiSystem::Event(SDL_Event* event) {
  if (phase_ == Phase::kIdle) {
    return true;
  }
  auto cr = chat_input_.Event(event);
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        // 滚动条：点滑块开始拖动，点轨道直接跳转。
        if (event->button.button == SDL_BUTTON_LEFT) {
          // 事件里的 button.x/y 才是窗口内坐标；
          // Window::mouse_pos_ 在窗口失焦时会退化成屏幕坐标。
          const float mx = event->button.x;
          const float my = event->button.y;
          const float track_x = std::floor(pos_.x + kScrollbarX);
          const float track_y = std::floor(pos_.y + kScrollbarY);
          const int total = static_cast<int>(chat_log_.size());
          const int max_scroll = std::max(0, total - kChatMaxLines);
          const float track_h = kScrollbarH;
          const float thumb_h = std::clamp(
              track_h * kChatMaxLines / static_cast<float>(std::max(1, total)),
              12.0f, track_h);
          float ratio = 0.0f;
          if (max_scroll > 0) {
            ratio = static_cast<float>(max_scroll - chat_scroll_) /
                    static_cast<float>(max_scroll);
          }
          const float thumb_y = track_y + (track_h - thumb_h) * ratio;
          if (mx >= track_x && mx <= track_x + kScrollbarW && my >= track_y &&
              my <= track_y + track_h) {
            constexpr float kArrowH = 13.0f;  // VScr4 上/下按钮高度
            if (my >= track_y && my < track_y + kArrowH) {
              // 上箭头：往前翻一行
              chat_scroll_ = std::min(chat_scroll_ + 1, max_scroll);
            } else if (my > track_y + track_h - kArrowH &&
                       my <= track_y + track_h) {
              // 下箭头：回到新一行
              chat_scroll_ = std::max(chat_scroll_ - 1, 0);
            } else if (max_scroll > 0) {
              // 按住滑块或轨道任意位置都进入拖动状态：
              // 按下时先按点击位置跳一下，之后跟着鼠标移动连续翻页。
              chat_drag_ = true;
              chat_drag_y_ = my;
              chat_drag_scroll0_ = chat_scroll_;
              if (track_h > thumb_h) {
                const float t = (my - track_y - thumb_h * 0.5f) /
                                (track_h - thumb_h);
                chat_scroll_ = std::clamp(
                    max_scroll -
                        static_cast<int>(std::lround(t * max_scroll)),
                    0, max_scroll);
              }
              chat_drag_scroll0_ = chat_scroll_;
            } else if (false) {
              const float t = (my - track_y - thumb_h * 0.5f) /
                              (track_h - thumb_h);
              chat_scroll_ = std::clamp(
                  max_scroll - static_cast<int>(std::lround(t * max_scroll)),
                  0, max_scroll);
            }
            r = false;
            break;
          }
        }

        if (cr &&
            std::ranges::find(System::event_systems_,
                              &KeyboardInputSystem::Event) ==
                System::event_systems_.end()) {
          System::event_systems_.push_back(KeyboardInputSystem::Event);
        }
        if (CursorIn()) {
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (chat_drag_) {
        chat_drag_ = false;
        r = false;
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        if (!EventUI(event)) {
          // 点击翻卡（095 OnMouseButton：轮到自己时连点两张）。
          // 开局预览还没放完时吞掉输入，等牌全部翻回背面才开始。
          if (phase_ == Phase::kPlaying && my_turn_ && picked_ < 2 &&
              preview_start_ == 0) {
            int idx = CardAt(Window::mouse_pos_.x, Window::mouse_pos_.y);
            if (idx >= 0 && face_[idx] == Face::kBack) {
              SendStep(4, static_cast<uint8_t>(idx));
              ++picked_;
            }
          }
        }
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      // 滚轮在聊天框内 = 翻看聊天记录
      const SDL_FPoint mp{event->wheel.mouse_x, event->wheel.mouse_y};
      // 聊天框内、或直接悬在滚动条上滚轮都算
      const bool in_box =
          mp.x >= pos_.x + kChatBoxX &&
          mp.x <= pos_.x + kChatBoxX + kChatBoxW &&
          mp.y >= pos_.y + kChatBoxY &&
          mp.y <= pos_.y + kChatBoxY + kChatBoxH;
      const bool in_bar =
          mp.x >= pos_.x + kScrollbarX &&
          mp.x <= pos_.x + kScrollbarX + kScrollbarW &&
          mp.y >= pos_.y + kScrollbarY &&
          mp.y <= pos_.y + kScrollbarY + kScrollbarH;
      if (in_box || in_bar) {
        const int max_scroll =
            std::max(0, static_cast<int>(chat_log_.size()) - kChatMaxLines);
        chat_scroll_ = std::clamp(
            chat_scroll_ + (event->wheel.y > 0 ? 1 : -1), 0, max_scroll);
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (chat_drag_) {
        const int total = static_cast<int>(chat_log_.size());
        const int max_scroll = std::max(0, total - kChatMaxLines);
        Scroll scroll(static_cast<uint32_t>(max_scroll - chat_drag_scroll0_),
                      static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                      static_cast<int32_t>(kScrollbarH),
                      static_cast<uint32_t>(kChatMaxLines));
        scroll.pos = {std::floor(pos_.x + kScrollbarX),
                      std::floor(pos_.y + kScrollbarY)};
        const auto v = static_cast<int>(scroll.Drag(SDL_FPoint{
            event->motion.x, event->motion.y}));
        chat_scroll_ = std::clamp(max_scroll - v, 0, max_scroll);
        r = false;
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      r = false;
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      if (scan_code == SDL_SCANCODE_ESCAPE) {
        if (chat_input_.active) {
          chat_input_.Close();
          chat_input_.text.clear();
          chat_input_.cur = 0;
          chat_input_.composition.clear();
          if (std::ranges::find(System::event_systems_,
                                &KeyboardInputSystem::Event) ==
              System::event_systems_.end()) {
            System::event_systems_.push_back(KeyboardInputSystem::Event);
          }
        } else {
          EventButtonLeave();
        }
        r = false;
      } else if (scan_code == SDL_SCANCODE_RETURN) {
        if (chat_input_.active) {
          SendChat();
        } else {
          chat_input_.Active();
          // 打字期间键盘系统被摘掉，之前按住的方向键收不到 key-up，退出聊天后
          // 人物会一直朝那个方向走；开始输入时先清掉按键状态。
          KeyboardInputSystem::Reset();
          std::erase(System::event_systems_, KeyboardInputSystem::Event);
        }
        r = false;
      } else if (chat_input_.active) {
        r = false;
      }
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

}  // namespace sdlms
