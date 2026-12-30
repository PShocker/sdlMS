#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>

namespace sdlms {

// 三转（3rd job advancement）脚本。
//
// 本地 WZ 里没有 3xxxx 的三转任务链，但艾尔纳斯（El Nath，20001000）的
// 村长家（Chief's Residence，20001001）里有四个三转教官：
//   1104 Tylus（战士） 1105 Robeira（法师）
//   1106 Rene（弓箭手）1107 Arec（飞侠）
// 70 级且完成二转的角色找对口的教官，确认后转为对应的三转职业。
// 注意：本地数据没有艾尔纳斯（Map.wz 只有 Map0/Map9），也没有
// 1104~1107 这四个 NPC，所以四个城镇的二转教官（227/319/424/514）不再
// 指路到艾尔纳斯，按参考实现只说自己那句 String d0。

namespace {

constexpr int32_t kThirdJobLevel = 70;

struct ThirdJob {
  const char16_t* from;  // 二转职业 id
  const char16_t* to;    // 三转职业 id
};

constexpr ThirdJob kThirdJobs[] = {
    {u"110", u"111"}, {u"120", u"121"}, {u"130", u"131"}, {u"210", u"211"},
    {u"220", u"221"}, {u"230", u"231"}, {u"310", u"311"}, {u"320", u"321"},
    {u"410", u"411"}, {u"420", u"421"},
};

const ThirdJob* ThirdJobOf(const std::u16string& job) {
  for (const auto& entry : kThirdJobs) {
    if (job == entry.from) {
      return &entry;
    }
  }
  return nullptr;
}

bool IsThirdJob(const std::u16string& job) {
  for (const auto& entry : kThirdJobs) {
    if (job == entry.to) {
      return true;
    }
  }
  return false;
}

void CloseDialog() { NpcDlgUiSystem::Close(); }

void ShowText(const std::u16string& npc_id, const std::u16string& text) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kOk;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = CloseDialog;
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::Open();
}

void ApplyThirdJob(const std::u16string& npc_id, const ThirdJob& job) {
  auto& self = CharacterGameInstance::self_;
  self.job = job.to;
  JobSkillGameInstance::RecalculateRemainSp();
  CharacterStatGameInstance::Update();
  // 095 ChangeJob：转职后 HP/MP 回满。
  CharacterStatGameInstance::SetHp(CharacterStatGameInstance::GetHpMax());
  CharacterStatGameInstance::SetMp(CharacterStatGameInstance::GetMpMax());
  SkillUiSystem::SelectSecondJobTab();
  // 下一帧把新职业同步给服务器和同地图玩家。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  // maplegd character_view.gd::play_job_change_effect：BasicEff.img/JobChanged
  // 画在人物身后 + Game/JobChanged 音效。
  ServerCharacterInstance::HandleJobChanged(self);
  ShowText(npc_id,
           WzResource::LoadMSString(u"job_advance_3rd/t0",
                                    u"很好，你已经是一名合格的#r") +
               JobSkillGameInstance::LoadJobName(job.to) +
               WzResource::LoadMSString(
                   u"job_advance_3rd/t1",
                   u"#k了。\n新的技能已经可以学习，去开辟属于你的道路吧。"
                   u"\n（技能窗第 4 页可以查看三转技能）"));
}

// 四个艾尔纳斯教官共用：class_digit 是职业 id 的首位。
void ThirdJobAdvance(const std::u16string& npc_id, char16_t class_digit) {
  const auto& self = CharacterGameInstance::self_;
  if (self.job.empty() || self.job.size() != 3) {
    ShowText(npc_id,
             WzResource::LoadMSString(u"job_advance_3rd/t2",
                                      u"先去完成一转和二转吧，之后再来找我。"));
    return;
  }
  if (self.job[0] != class_digit) {
    ShowText(npc_id,
             WzResource::LoadMSString(
                 u"job_advance_3rd/t3",
                 u"我不是你这个职业的导师。\n去找你自己职业的教官吧。"));
    return;
  }
  if (IsThirdJob(self.job)) {
    ShowText(npc_id, WzResource::LoadMSString(
                         u"job_advance_3rd/t4",
                         u"你已经完成三转了，好好运用新学到的力量吧。"));
    return;
  }
  const ThirdJob* job = ThirdJobOf(self.job);
  if (job == nullptr) {
    ShowText(npc_id,
             WzResource::LoadMSString(u"job_advance_3rd/t5",
                                      u"先去完成二转，再来考虑三转的事吧。"));
    return;
  }
  if (self.level < kThirdJobLevel) {
    ShowText(npc_id,
             WzResource::LoadMSString(
                 u"job_advance_3rd/t6",
                 u"三转需要达到 #b70 级#k。\n你现在还差得远，先继续修炼吧。"));
    return;
  }
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kYesNo;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::on_yes_ = [npc_id, job = *job] { ApplyThirdJob(npc_id, job); };
  NpcDlgUiSystem::on_no_ = [npc_id] {
    ShowText(npc_id,
             WzResource::LoadMSString(u"job_advance_3rd/t7",
                                      u"想好了再来找我。三转的机会不会跑掉。"));
  };
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ =
      WzResource::LoadMSString(u"job_advance_3rd/t8",
                               u"你已经通过了二转的考验，也积累了足够的实力。\n"
                               u"要转职为 #r") +
      JobSkillGameInstance::LoadJobName(job->to) +
      WzResource::LoadMSString(u"job_advance_3rd/t9",
                               u"#k 吗？\n"
                               u"三转之后就可以学习新的技能了。");
  NpcDlgUiSystem::Open();
}

// 1104 Tylus（战士） / 1105 Robeira（法师） / 1106 Rene（弓手） /
// 1107 Arec（飞侠），都在艾尔纳斯村长家。
void Tylus1104(std::any) { ThirdJobAdvance(u"0001104", u'1'); }
void Robeira1105(std::any) { ThirdJobAdvance(u"0001105", u'2'); }
void Rene1106(std::any) { ThirdJobAdvance(u"0001106", u'3'); }
void Arec1107(std::any) { ThirdJobAdvance(u"0001107", u'4'); }

// 城镇的二转教官（参考 Maple.GD 0000227/0000319/0000424/0000514.gd =
// NpcStringTalk）：只说该 NPC 自己的 String d0（095 里是「怎么回事？」）。
// 原来这里指路到艾尔纳斯，但本地既没有艾尔纳斯地图也没有三转教官 NPC，
// 玩家照着走只会撞上 transport 的「这条航线还没有开放」。
void TownInstructor(std::any, const std::u16string& npc_id) {
  auto text = NpcGameInstance::LoadNpcText(npc_id, u"d0");
  if (text.empty()) {
    text = u"……";
  }
  ShowText(npc_id, text);
}

void Npc227(std::any) { TownInstructor(std::any{}, u"0000227"); }
void Npc319(std::any) { TownInstructor(std::any{}, u"0000319"); }
void Npc424(std::any) { TownInstructor(std::any{}, u"0000424"); }
void Npc514(std::any) { TownInstructor(std::any{}, u"0000514"); }

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  // 艾尔纳斯三转教官
  fns[u"cot2_tylus_1104"] = Tylus1104;
  fns[u"cot2_robeira_1105"] = Robeira1105;
  fns[u"cot2_rene_1106"] = Rene1106;
  fns[u"cot2_arec_1107"] = Arec1107;
  // 城镇二转教官：只说自己的 String d0（同参考的 NpcStringTalk）
  fns[u"npc_227"] = Npc227;
  fns[u"npc_319"] = Npc319;
  fns[u"npc_424"] = Npc424;
  fns[u"npc_514"] = Npc514;
  return true;
}();

}  // namespace sdlms
