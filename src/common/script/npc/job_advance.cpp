#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <cstdint>
#include <string>

namespace sdlms {

namespace {

struct FirstJob {
  const char16_t* job_id;
  const char16_t* npc_id;
  uint32_t level;
};

// 一转等级门槛：四个职业统一 10 级（魔法师不再享受 8 级的提前转职）。
// 一转不要求能力值（只要等级达标）。
constexpr FirstJob kWarrior{u"100", u"0000511", 10};
constexpr FirstJob kMagician{u"200", u"0000313", 10};
constexpr FirstJob kBowman{u"300", u"0000221", 10};
constexpr FirstJob kThief{u"400", u"0000411", 10};

const FirstJob* current_job = nullptr;

std::u16string ToU16(uint32_t value) {
  auto text = std::to_string(value);
  return {text.begin(), text.end()};
}

bool IsBeginner() {
  const auto& job = CharacterGameInstance::self_.job;
  return job.empty() || job == u"0" || job == u"000";
}

void CloseDialog() { NpcDlgUiSystem::Close(); }

void AdvanceJob() {
  if (current_job == nullptr) {
    return;
  }
  auto& self = CharacterGameInstance::self_;
  self.job = current_job->job_id;

  JobSkillGameInstance::RecalculateRemainSp();
  // 一转成功后重置 AP：已加的能力点全部返还，由玩家按新职业重新分配。
  CharacterStatGameInstance::ResetAp();
  SkillUiSystem::SelectFirstJobTab();
  // 下一帧把新职业同步给服务器和同地图玩家。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  // maplegd character_view.gd::play_job_change_effect：BasicEff.img/JobChanged
  // 画在人物身后 + Game/JobChanged 音效。
  ServerCharacterInstance::HandleJobChanged(self);

  NpcDlgUiSystem::text_ =
      WzResource::LoadMSString(u"job_advance/t0", u"恭喜你成为") +
      JobSkillGameInstance::LoadJobName(current_job->job_id) +
      WzResource::LoadMSString(u"job_advance/t1",
                               u"！能力点（AP）已重置，请重新分配。");
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kOk;
  NpcDlgUiSystem::on_ok_ = CloseDialog;
  NpcDlgUiSystem::time_ = Window::dt_now_;
}

void Start(const FirstJob& job) {
  current_job = &job;
  const auto& self = CharacterGameInstance::self_;
  // 职业名读 sdlMS.wz 的 String_*.img（键就是职业 id）。
  const std::u16string name = JobSkillGameInstance::LoadJobName(job.job_id);

  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = job.npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::on_yes_ = AdvanceJob;
  NpcDlgUiSystem::on_no_ = CloseDialog;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;

  if (!IsBeginner()) {
    if (self.job == job.job_id) {
      NpcDlgUiSystem::text_ =
          WzResource::LoadMSString(u"job_advance/t2", u"你已经是") + name +
          WzResource::LoadMSString(u"job_advance/t3",
                                   u"了，无法再次进行一转。");
    } else {
      NpcDlgUiSystem::text_ =
          WzResource::LoadMSString(u"job_advance/t4",
                                   u"你已经选择了其他职业，无法转职为") +
          name + WzResource::LoadMSString(u"job_advance/t5", u"。");
    }
  } else if (self.level < job.level) {
    NpcDlgUiSystem::text_ =
        WzResource::LoadMSString(u"job_advance/t6", u"等级不够。需要达到") +
        ToU16(job.level) +
        WzResource::LoadMSString(u"job_advance/t7", u"级才能转职为") + name +
        WzResource::LoadMSString(u"job_advance/t8", u"。");
  } else {
    NpcDlgUiSystem::text_ =
        WzResource::LoadMSString(u"job_advance/t9",
                                 u"你已达到转职条件。是否愿意成为") +
        name + WzResource::LoadMSString(u"job_advance/t10", u"？");
    NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kYesNo;
  }

  NpcDlgUiSystem::Open();
}

void Warrior511(std::any) { Start(kWarrior); }
void Magician313(std::any) { Start(kMagician); }
void Bowman221(std::any) { Start(kBowman); }
void Thief411(std::any) { Start(kThief); }

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"warrior_511"] = Warrior511;
  fns[u"magician_313"] = Magician313;
  fns[u"bowman_221"] = Bowman221;
  fns[u"thief_411"] = Thief411;
  return true;
}();

}  // namespace sdlms