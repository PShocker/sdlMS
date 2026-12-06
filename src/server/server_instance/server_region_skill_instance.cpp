#include "src/server/server_instance/server_region_skill_instance.h"

#include "src/client/game/game_effect.h"
#include "src/client/game/game_region_skill.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/region_skill_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/response/server_response.h"
#include "src/server/server/server_region_skill.h"
#include "src/server/server_instance/server_scene_instance.h"

#include <algorithm>
#include <format>
#include <memory>

namespace sdlms {

void ServerRegionSkillInstance::HandleRskill(uint64_t client_id,
                                             fbs::ClientRSkillT& r) {
  if (!ServerSceneInstance::scenes_.contains(r.map_id)) {
    return;
  }
  auto& scene = ServerSceneInstance::scenes_.at(r.map_id);
  const uint64_t now = Window::dt_time_;
  fbs::ServerRSkillT out;
  for (const auto& v : r.payload) {
    if (v == nullptr) {
      continue;
    }
    ServerRegionSkill srs;
    srs.client_id = v->client_id != 0 ? v->client_id : client_id;
    srs.map_id = r.map_id;
    auto tmp = std::format("{:07d}", v->ski_id);
    srs.id = {tmp.begin(), tmp.end()};
    srs.lv = v->ski_lv;
    srs.pos = {v->x, v->y};
    srs.page = v->page;
    srs.flip = v->flip;
    // 客户端只提供持续时间（end-start），服务端统一用自己的时间基准。
    const uint64_t duration =
        v->end > v->start ? v->end - v->start : 1000;
    srs.start = now;
    srs.end = now + std::max<uint64_t>(1000, duration);
    srs.val = v->val;
    if (v->portal != nullptr) {
      srs.goal_map = v->portal->goal_map;
      srs.goal_pos = {v->portal->goal_x, v->portal->goal_y};
    }
    scene.rskis.push_back(srs);

    auto entry = std::make_unique<fbs::RSkillT>();
    entry->client_id = srs.client_id;
    entry->ski_id = v->ski_id;
    entry->ski_lv = srs.lv;
    entry->x = srs.pos.x;
    entry->y = srs.pos.y;
    entry->flip = srs.flip;
    entry->page = srs.page;
    entry->start = srs.start;
    entry->end = srs.end;
    entry->val = srs.val;
    if (v->portal != nullptr) {
      entry->portal = std::make_unique<fbs::RSkillPortalT>();
      entry->portal->goal_map = srs.goal_map;
      entry->portal->goal_x = srs.goal_pos.x;
      entry->portal->goal_y = srs.goal_pos.y;
    }
    out.payload.push_back(std::move(entry));
  }
  if (out.payload.empty()) {
    return;
  }
  for (const auto c : scene.clients) {
    ServerResponse::SendToClient(c, out);
  }
}

void ServerRegionSkillInstance::HandleSRskill(fbs::ServerRSkillT& r) {
  for (const auto& v : r.payload) {
    if (v != nullptr) {
      AddRegionSkill(*v);
    }
  }
}

void ServerRegionSkillInstance::AddRegionSkill(const fbs::RSkillT& v) {
  GameRegionSkill grs;
  auto tmp = std::format("{:07d}", v.ski_id);
  grs.id = {tmp.begin(), tmp.end()};
  grs.client_id = v.client_id;
  grs.start = v.start;
  grs.end = v.end;
  grs.flip = v.flip;
  grs.lv = v.ski_lv;
  grs.page = v.page;
  grs.val = v.val;
  grs.pos = {v.x, v.y};
  if (v.portal != nullptr) {
    grs.goal_map = v.portal->goal_map;
    grs.goal_pos = {v.portal->goal_x, v.portal->goal_y};
  }
  RegionSkillGameInstance::Add(grs);
}

}  // namespace sdlms
