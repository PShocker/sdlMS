#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace sdlms {

// 二转（2nd job advancement）任务脚本。
//
// QuestData 里四个职业的二转链是 20000~20003 / 20100~20103 / 20200~20203 /
// 20300~20303，其中每个职业链：
//   200X2 "Test of Qualification"：Check/0/startscript=q200X2s（接任务），
//        Check/1/endscript=q200X2e（交任务成功），failscript=q200X2f（失败）。
//   200X3 "Proof of
//   Qualification"：Check/1/endscript=q200X3e，在这里真正改职业。
// 这些脚本名此前都没有实现，NpcDlgUiSystem 用 Script::fns().at() 调用会抛异常，
// 因此二转链在交任务时必崩；本文件把四套脚本补齐。

namespace {

struct SecondJob {
  JobType type;
};

struct JobChain {
  const char16_t* job_id;     // 一转职业 id，用来匹配当前角色
  const SecondJob* branches;  // 可选的二转分支
  size_t branch_count;
};

constexpr SecondJob kWarriorJobs[] = {
    {JobType::kFighter},
    {JobType::kPage},
    {JobType::kSpearman},
};

constexpr SecondJob kMagicianJobs[] = {
    {JobType::kFpWizard},
    {JobType::kIlWizard},
    {JobType::kCleric},
};

constexpr SecondJob kBowmanJobs[] = {
    {JobType::kHunter},
    {JobType::kCrossbowman},
};

constexpr SecondJob kThiefJobs[] = {
    {JobType::kAssassin},
    {JobType::kBandit},
};

constexpr JobChain kChains[] = {
    {u"100", kWarriorJobs, std::size(kWarriorJobs)},
    {u"200", kMagicianJobs, std::size(kMagicianJobs)},
    {u"300", kBowmanJobs, std::size(kBowmanJobs)},
    {u"400", kThiefJobs, std::size(kThiefJobs)},
};

// 职业名统一读 sdlMS.wz 的 String_*.img（键就是职业 id），不再内置文案。
std::u16string JobName(JobType type) {
  return JobSkillGameInstance::LoadJobName(
      JobSkillGameInstance::LoadJobId(type));
}

const JobChain* ChainOf(const std::u16string& job_id) {
  for (const auto& chain : kChains) {
    if (job_id == chain.job_id) {
      return &chain;
    }
  }
  return nullptr;
}

void CloseDialog() {
  NpcDlgUiSystem::Close();
}

// 交任务时收走任务要求的道具（095 的 check 道具在交任务时扣除，
// Maple.GD 的二转脚本也是显式 take_item）。数量不足时按实际持有量扣。
void TakeItem(const std::u16string& id, int count) {
  if (id.empty() || count <= 0) {
    return;
  }
  if (PackageGameInstance::LoadItemNum(id) == 0) {
    return;
  }
  auto* item = PackageGameInstance::LoadItem(id);
  if (item == nullptr) {
    return;
  }
  ItemGameInstance::DecItemNum(*item, count);
}

// 二转试炼道具（黑/红/蓝/绿 marbles）与资格证明，按一转职业分支取。
std::u16string TestMarbleId(const std::u16string& quest_id) {
  if (quest_id == u"20002.img") {
    return u"04031017";
  }
  if (quest_id == u"20102.img") {
    return u"04031019";
  }
  if (quest_id == u"20202.img") {
    return u"04031021";
  }
  return u"04031023";
}

std::u16string ProofId(const JobChain& chain) {
  const std::u16string_view job{chain.job_id};
  if (job == u"200") {
    return u"04031020";
  }
  if (job == u"300") {
    return u"04031022";
  }
  if (job == u"400") {
    return u"04031024";
  }
  return u"04031018";
}

// 用脚本对话的形式显示一段文字。btn 决定底部按钮（kOk 时只能点 OK 继续）。
void ShowText(
    const std::u16string& text,
    NpcDlgUiSystem::NpcDlgButton btn = NpcDlgUiSystem::NpcDlgButton::kOk,
    std::function<void()> on_ok = CloseDialog) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = btn;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = std::move(on_ok);
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::Open();
}

// 真正改职业：与一转脚本（job_advance.cpp）保持一致的处理顺序。
void ApplySecondJob(const SecondJob& job) {
  auto& self = CharacterGameInstance::self_;
  self.job = JobSkillGameInstance::LoadJobId(job.type);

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
}

void ConfirmSecondJob(const JobChain& chain, const SecondJob& job) {
  // FinishQuest 失败（背包满、任务已被完成等）时绝不改职业。
  if (!NpcDlgUiSystem::FinishQuest()) {
    return;
  }
  // 参考 Maple.GD second_job_advance.gd：交任务时收走资格证明。
  TakeItem(ProofId(chain), 1);
  ApplySecondJob(job);
  ShowText(WzResource::LoadMSString(u"job_advance_2nd/t0", u"你成为") +
           JobName(job.type) +
           WzResource::LoadMSString(u"job_advance_2nd/t1", u"了！"));
}

// 分支菜单选完后先确认一次 Yes/No，避免一次误点就永久转职。
void ChooseBranch(const JobChain& chain) {
  const int count = static_cast<int>(chain.branch_count);
  // 优先鼠标悬停、退回键盘选择（与出租车选项页一致）。
  const int select = static_cast<int>(NpcDlgUiSystem::LoadSelect());
  const int index = std::clamp(select, 0, count - 1);
  const SecondJob job = chain.branches[index];

  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kYesNo;
  NpcDlgUiSystem::on_yes_ = [chain, job] { ConfirmSecondJob(chain, job); };
  NpcDlgUiSystem::on_no_ = [] {
    ShowText(
        WzResource::LoadMSString(u"job_advance_2nd/t2", u"想好了再来找我吧。"));
  };
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ =
      WzResource::LoadMSString(u"job_advance_2nd/t3", u"你想成为#r") +
      JobName(job.type) +
      WzResource::LoadMSString(u"job_advance_2nd/t4",
                               u"#k吗？\n转职之后就不能再更改了。");
  NpcDlgUiSystem::Open();
}

void StartChoice(const JobChain& chain) {
  std::u16string text =
      WzResource::LoadMSString(u"job_advance_2nd/t5",
                               u"你已通过全部考验。\n想走哪一条") +
      JobSkillGameInstance::LoadJobName(chain.job_id) +
      WzResource::LoadMSString(u"job_advance_2nd/t6", u"的道路？");
  for (size_t i = 0; i < chain.branch_count; ++i) {
    text += u"\n#L";
    text += static_cast<char16_t>(u'0' + i);
    text += u"##r";
    text += JobName(chain.branches[i].type);
    text += u"#k#l";
  }

  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = static_cast<int8_t>(chain.branch_count - 1);
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = [chain] { ChooseBranch(chain); };
  NpcDlgUiSystem::Open();
}

// 试炼道具（Check/1/item）的文字说明：不同职业的试炼道具不同。
std::u16string TestItemIcon(const std::u16string& quest_id) {
  if (quest_id == u"20002.img") {
    return u"#i4031017#";
  }
  if (quest_id == u"20102.img") {
    return u"#i4031019#";
  }
  if (quest_id == u"20202.img") {
    return u"#i4031021#";
  }
  return u"#i4031023#";
}

// 试炼进度，例如 "12/30"。
std::u16string TestProgress(const GameQuest& quest) {
  for (const auto& [id, req] : quest.check_item) {
    const uint32_t have = quest.item.contains(id) ? quest.item.at(id).count : 0;
    const auto text = std::to_string(have) + "/" + std::to_string(req.count);
    return {text.begin(), text.end()};
  }
  return u"";
}

// Check/0/startscript：接 "Test of Qualification" 时讲解测试内容，并把玩家
// 送进试炼场（试炼场只有一个出生传送门，进出都靠脚本）。
// 脚本接管了普通接任务流程，所以由这里调用 AcceptQuest。
void StartTest(std::any) {
  const auto id = NpcDlgUiSystem::quest_id_;
  if (id.empty()) {
    return;
  }
  if (!QuestGameInstance::progress_quests_.contains(id) &&
      !QuestGameInstance::complete_quests_.contains(id)) {
    if (!QuestGameInstance::AcceptQuest(id)) {
      // 试炼起始道具（如资格证明）放不下：AcceptQuest 已回滚并弹了
      // 「格子空间不足」，任务也没接成，不要再往下走（否则会把玩家
      // 空手送进试炼场）。
      return;
    }
    QuestAlarmUiSystem::AcceptQuest(id);
  }
  const auto area = QuestGameInstance::LoadJobTestArea(id);
  // 玩家读完“去试炼场”的说明并按 OK 后再换图：换图会重建 UI 系统，
  // 先换图的话这句提示根本来不及显示。
  auto warp = [area] {
    if (area.has_value()) {
      SceneSystemInstance::EnterPrepare(area->arena_map, u"sp", 0);
    }
  };
  ShowText(WzResource::LoadMSString(
               u"job_advance_2nd/t7",
               u"想通过考验，就先证明你的实力。\n进到试炼场去打倒里头的怪物，"
               u"把 30 颗 ") +
               TestItemIcon(id) +
               WzResource::LoadMSString(u"job_advance_2nd/t8",
                                        u" 带回来给我。\n准备妥当就开始吧。"),
           NpcDlgUiSystem::NpcDlgButton::kOk, warp);
}

// 试炼场里的教官（Npc.wz 里 link 到城里教官的自定义 NPC）：可以中途离开，
// 也可以看当前进度。凑齐道具时 QuestGameInstance 会自动把玩家送回去。
void ArenaExit(std::any) {
  const auto map_id = SceneSystemInstance::map_id_;
  for (const char16_t* id :
       {u"20002.img", u"20102.img", u"20202.img", u"20302.img"}) {
    const auto area = QuestGameInstance::LoadJobTestArea(id);
    if (!area.has_value() || area->arena_map != map_id) {
      continue;
    }
    // 对话头像是玩家实际点击的试炼场 NPC（Npc.wz 里 link 到城里教官），
    // 不能按职业硬编码，否则左边会显示成别的职业的教官。
    std::u16string arena_npc = NpcDlgUiSystem::npc_id_;
    if (arena_npc.empty()) {
      // 兜底：按地图里实际放置的 NPC 填。
      switch (map_id) {
        case 80001300:
          arena_npc = u"0800006";
          break;
        case 80001100:
          arena_npc = u"0800004";
          break;
        case 80001000:
          arena_npc = u"0800003";
          break;
        case 80001200:
          arena_npc = u"0800005";
          break;
        default:
          arena_npc = u"0800003";
          break;
      }
    }
    if (auto it = QuestGameInstance::progress_quests_.find(id);
        it != QuestGameInstance::progress_quests_.end()) {
      const auto progress = TestProgress(it->second);
      const bool done = it->second.item_bool && it->second.mob_bool;
      std::u16string text;
      if (done) {
        text = WzResource::LoadMSString(u"job_advance_2nd/t9",
                                        u"你已经通过了考验（") +
               progress +
               WzResource::LoadMSString(u"job_advance_2nd/t10",
                                        u"）。\n回去向教官报告吧。");
      } else {
        text = WzResource::LoadMSString(u"job_advance_2nd/t11",
                                        u"考验还在进行中（") +
               progress +
               WzResource::LoadMSString(u"job_advance_2nd/t12",
                                        u"）。\n现在离开的话，需要放弃任务"
                                        u"才能重新进入试炼场。要离开吗？");
      }
      NpcDlgUiSystem::Close();
      NpcDlgUiSystem::npc_id_ = arena_npc;      NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
      NpcDlgUiSystem::index_ = 0;
      NpcDlgUiSystem::max_index_ = 0;
      NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kYesNo;
      NpcDlgUiSystem::on_yes_ = [map = area->instructor_map] {
        SceneSystemInstance::EnterPrepare(map, u"sp", 0);
        NpcDlgUiSystem::Close();
      };
      NpcDlgUiSystem::on_no_ = CloseDialog;
      NpcDlgUiSystem::on_ok_ = nullptr;
      NpcDlgUiSystem::cb_ = nullptr;
      NpcDlgUiSystem::time_ = Window::dt_now_;
      NpcDlgUiSystem::text_ = text;
      NpcDlgUiSystem::Open();
      return;
    }
    // 没有进行中的试炼：直接送回教官面前。
    SceneSystemInstance::EnterPrepare(area->instructor_map, u"sp", 0);
    return;
  }
  ShowText(WzResource::LoadMSString(u"job_advance_2nd/t13",
                                    u"这里没有你需要做的事。"));
}

// Check/1/endscript：交 "Test of Qualification"。
void PassTest(std::any) {
  const auto id = NpcDlgUiSystem::quest_id_;
  if (!NpcDlgUiSystem::FinishQuest()) {
    return;  // 背包不足时 FinishQuest 已经提示并关闭对话
  }
  // 参考 Maple.GD second_job_test.gd：交任务时收走 30 颗试炼道具。
  // FinishQuest 只结算 Act，不会扣 Check/1 的收集品，这里显式扣除。
  TakeItem(TestMarbleId(id), 30);
}

// Check/1/failscript：测试失败（当前流程还不会触发，先补齐以保证可调用）。
// Check/1/failscript：死亡/复活不再弹失败提示（玩家要求去掉），保留空实现
// 以免以后有其它调用路径再次弹出。重新挑战由教官的"重新进入试炼场"入口负责。
void FailTest(std::any) {}

// Check/1/endscript：交 "Proof of Qualification"，在这里选择二转职业。
// 与 Maple.GD 一致：没有进行中的 200X3 时不结算、也不改职业。
void SecondJobAdvance(std::any) {
  auto& self = CharacterGameInstance::self_;
  if (self.job.empty() || self.job == u"0" || self.job == u"000") {
    ShowText(WzResource::LoadMSString(u"job_advance_2nd/t14",
                                      u"先去完成一转再来找我吧。"));
    return;
  }
  const JobChain* chain = ChainOf(self.job);
  if (chain == nullptr) {
    ShowText(WzResource::LoadMSString(u"job_advance_2nd/t15",
                                      u"你已经二转过一次了，无法再次转职。"));
    return;
  }
  StartChoice(*chain);
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  // 四条职业链共用同一套逻辑，注册在各自的数据脚本名下。
  fns[u"q20002s"] = StartTest;
  fns[u"q20002e"] = PassTest;
  fns[u"q20002f"] = FailTest;
  fns[u"q20003e"] = SecondJobAdvance;

  fns[u"q20102s"] = StartTest;
  fns[u"q20102e"] = PassTest;
  fns[u"q20102f"] = FailTest;
  fns[u"q20103e"] = SecondJobAdvance;

  fns[u"q20202s"] = StartTest;
  fns[u"q20202e"] = PassTest;
  fns[u"q20202f"] = FailTest;
  fns[u"q20203e"] = SecondJobAdvance;

  fns[u"q20302s"] = StartTest;
  fns[u"q20302e"] = PassTest;
  fns[u"q20302f"] = FailTest;
  fns[u"q20303e"] = SecondJobAdvance;

  // 试炼场里的教官（四个试炼场各一个，Npc.wz 里 link 到城里教官）
  fns[u"npc_800003"] = ArenaExit;
  fns[u"npc_800004"] = ArenaExit;
  fns[u"npc_800005"] = ArenaExit;
  fns[u"npc_800006"] = ArenaExit;
  return true;
}();

}  // namespace sdlms
