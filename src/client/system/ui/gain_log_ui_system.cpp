#include "src/client/system/ui/gain_log_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/gain_log_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <format>
#include <cstdlib>
#include <string>

namespace sdlms {

void GainLogUiSystem::RenderText() {
  auto& data = GainLogGameInstance::data_;
  Freetype::LoadSize(12);
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_y = (screen_h - 168);
  for (int i = data.size() - 1; i >= 0; i--) {
    const auto& g_log = data[i];
    std::u16string text;
    switch (g_log.type) {
      case GainEnum::kItem: {
        auto itm_id = g_log.id;
        std::u16string item_name;
        auto num = g_log.num;
        auto num2 = std::to_string(num);
        auto num3 = std::u16string{num2.begin(), num2.end()};
        if (itm_id == u"00000000") {
          text = WzResource::LoadMSString(u"gainMeso",
                                          u"You have gained meso (+") +
                 num3 + u")";
        } else if (ItemGameInstance::CheckItem(itm_id)) {
          item_name = ItemGameInstance::LoadItemText(itm_id, u"name");
          auto item_type = ItemGameInstance::LoadItemType(itm_id);
          text = item_name +
                 WzResource::LoadMSString(u"itemCountPrefix", u" x") + num3 +
                 WzResource::LoadMSString(u"gainEarned", u"  earned (") +
                 item_type + u")";
        } else {
          item_name = EquipGameInstance::LoadEquipName(itm_id);
          text = item_name +
                 WzResource::LoadMSString(u"itemCountPrefix", u" x") + num3 +
                 WzResource::LoadMSString(u"gainEquipDeco",
                                          u"  earned (Equip/Deco)") +
                 u")";
        }
        break;
      }
      case GainEnum::kExperience: {
        auto exp_str = std::to_string(g_log.num);
        auto exp_str2 = std::u16string{exp_str.begin(), exp_str.end()};
        text = WzResource::LoadMSString(u"gainExp",
                                        u"You received EXP (+") +
               exp_str2 + u")";
        break;
      }
      case GainEnum::kPartyExperience: {
        // 095 String[3805]：组队加成经验单独一条，用黄色显示。
        auto exp_str = std::to_string(g_log.num);
        auto exp_str2 = std::u16string{exp_str.begin(), exp_str.end()};
        text = WzResource::LoadMSString(u"gainPartyExp", u"组队加经验(+") +
               exp_str2 + u")";
        break;
      }
      case GainEnum::kCloseness: {
        // 095 CPet::OnValidateStat：亲密度变化时屏幕提示
        // （String[394] "亲密度增加 (+%d)" / String[395] "亲密度下降 (%d)"）。
        auto num_str = std::to_string(std::abs(g_log.num));
        auto num2 = std::u16string{num_str.begin(), num_str.end()};
        text = WzResource::LoadMSString(g_log.num >= 0
                                            ? u"gainClosenessUpPrefix"
                                            : u"gainClosenessDownPrefix") +
               num2 + u")";
        break;
      }
    }
    if (g_log.destroy > Window::dt_now_) {
      float alpha = g_log.destroy - Window::dt_now_;
      alpha = (alpha / 10000) * 255;
      // 095：组队加成经验是黄色（CUIScreenMsg 黄色字），普通经验仍是白色。
      if (g_log.type == GainEnum::kPartyExperience) {
        Freetype::LoadColor(255, 220, 0, alpha);
      } else {
        Freetype::LoadColor(255, 255, 255, alpha);
      }
      auto text_w = Freetype::LoadW(text);
      auto base_x = screen_w - text_w;
      Freetype::DrawLine(text, base_x, base_y);
      base_y -= Freetype::LoadLh();
    }
  }
}

void GainLogUiSystem::Destroy() {
  auto& data = GainLogGameInstance::data_;
  std::erase_if(data, [](GameGainLog& g_log) {
    auto destroy = g_log.destroy;
    return destroy <= Window::dt_now_;
  });
}

bool GainLogUiSystem::Render() {
  RenderText();
  Destroy();

  return true;
}

}  // namespace sdlms
