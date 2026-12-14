#include "src/server/server_system/server_party_quest_system.h"

#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server/server_scene.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_main.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 第 2~4 关：从地图的 area 里随机挑 3 个作为正确答案（参考项目 _pick_spots）。
std::vector<uint32_t> PickSpots(uint32_t stage) {
  std::vector<uint32_t> spots;
  const auto areas =
      MapInfoGameInstance::LoadAreas(kKpqStageMaps[stage - 1]);
  for (uint32_t i = 0; i < areas.size(); ++i) {
    spots.push_back(i);
  }
  std::shuffle(spots.begin(), spots.end(), RandomGameInstance::gen_);
  if (spots.size() > 3) {
    spots.resize(3);
  }
  std::sort(spots.begin(), spots.end());
  return spots;
}

}  // namespace

uint32_t ServerPartyQuestSystem::GetMap(uint32_t index, uint32_t stage) {
  if (stage == 0 || stage > std::size(kKpqStageMaps)) {
    return 0;
  }
  return kKpqStageMaps[stage - 1] + index;
}

uint32_t ServerPartyQuestSystem::StageOfMap(uint32_t index, uint32_t map_id) {
  for (uint32_t stage = 1; stage <= std::size(kKpqStageMaps); ++stage) {
    if (GetMap(index, stage) == map_id) {
      return stage;
    }
  }
  return 0;
}

int32_t ServerPartyQuestSystem::FindFreeInstance() {
  // 本地 Map.wz 里 KPQ 只有一套地图（080000000/080000100/…），没有副本拷贝，
  // 所以同时只允许一个队伍进行（参考项目靠 field generator 生成副本号）。
  return runs_.empty() ? 0 : -1;
}

void ServerPartyQuestSystem::WarpMembers(const ServerPartyQuestRun& run,
                                         uint32_t map_id) {
  if (map_id == 0) {
    return;
  }
  for (uint64_t member : run.members) {
    if (ServerClientInstance::clients_.contains(member)) {
      ServerSceneInstance::WarpClient(member, map_id);
    }
  }
}

std::u16string ServerPartyQuestSystem::ReasonText(PartyQuestStart result) {
  switch (result) {
    case PartyQuestStart::kNoParty:
      return WzResource::LoadMSString(u"pq/t0", u"需要先组队。");
    case PartyQuestStart::kNotLeader:
      return WzResource::LoadMSString(u"pq/t1", u"只有队长才能开始组队任务。");
    case PartyQuestStart::kMemberCount:
      return WzResource::LoadMSString(
          u"pq/t2", u"组队任务需要恰好 4 名队员，且都在同一张地图。");
    case PartyQuestStart::kLevel:
      return WzResource::LoadMSString(u"pq/t3", u"所有队员都需要 21 级以上。");
    case PartyQuestStart::kFull:
      return WzResource::LoadMSString(u"pq/t4",
                                      u"暂时没有空闲的任务副本，稍后再试。");
    default:
      return u"";
  }
}

PartyQuestStart ServerPartyQuestSystem::TryEnter(uint64_t client_id) {
  if (InRun(client_id, nullptr, nullptr)) {
    return PartyQuestStart::kMemberCount;
  }
  const auto party = ServerPartyInstance::LoadClientParty(client_id);
  if (!party.has_value()) {
    return PartyQuestStart::kNoParty;
  }
  if (party->captain != client_id) {
    return PartyQuestStart::kNotLeader;
  }
  const auto leader = ServerClientInstance::clients_.find(client_id);
  if (leader == ServerClientInstance::clients_.end()) {
    return PartyQuestStart::kNoParty;
  }
  const uint32_t map_id = leader->second.map_id;
  // 全员必须在线，且和队长在同一张图（参考项目 get_members_in_field）。
  std::vector<uint64_t> members;
  for (uint64_t id : party->client_ids) {
    auto it = ServerClientInstance::clients_.find(id);
    if (it == ServerClientInstance::clients_.end() ||
        it->second.map_id != map_id) {
      return PartyQuestStart::kMemberCount;
    }
    members.push_back(id);
  }
  if (members.size() != kKpqMembers) {
    return PartyQuestStart::kMemberCount;
  }
  for (uint64_t id : members) {
    const auto it = ServerClientInstance::clients_.find(id);
    if (it == ServerClientInstance::clients_.end() ||
        it->second.player_t.character == nullptr) {
      return PartyQuestStart::kMemberCount;
    }
    if (it->second.player_t.character->level <
        static_cast<uint32_t>(kKpqMinLevel)) {
      return PartyQuestStart::kLevel;
    }
  }
  const int32_t index = FindFreeInstance();
  if (index < 0) {
    return PartyQuestStart::kFull;
  }

  ServerPartyQuestRun run;
  run.party_id = party->id;
  run.index = static_cast<uint32_t>(index);
  run.stage = 1;
  run.end_ms = Window::dt_now_ + kKpqRunMs;
  run.members = members;
  // 第 2~4 关的正确答案在开团时随机生成（参考项目 KerningPartyQuest._init）。
  for (uint32_t stage = 2; stage <= kKpqLastPuzzleStage; ++stage) {
    run.answers[stage] = PickSpots(stage);
  }
  for (uint64_t id : members) {
    client_run_[id] = run.party_id;
  }
  runs_[run.party_id] = run;
  WarpMembers(run, GetMap(run.index, 1));
  return PartyQuestStart::kStarted;
}

void ServerPartyQuestSystem::End(ServerPartyQuestRun& run) {
  WarpMembers(run, kKpqExitMap);
  run.members.clear();
}

bool ServerPartyQuestSystem::ClearStage(uint64_t client_id) {
  auto it = client_run_.find(client_id);
  if (it == client_run_.end()) {
    return false;
  }
  auto run_it = runs_.find(it->second);
  if (run_it == runs_.end()) {
    return false;
  }
  ServerPartyQuestRun& run = run_it->second;
  auto client = ServerClientInstance::clients_.find(client_id);
  if (client == ServerClientInstance::clients_.end()) {
    return false;
  }
  const uint32_t stage = StageOfMap(run.index, client->second.map_id);
  if (stage == 0 || run.cleared.contains(stage)) {
    return false;
  }
  run.cleared.insert(stage);
  // 参考项目：过关时该阶段地图里的每个队员都拿一次过关经验。
  if (stage <= std::size(kKpqClearExp) &&
      std::find(run.members.begin(), run.members.end(),
                ServerMain::local_addr_) != run.members.end()) {
    // 本机玩家入账；远端成员需要服务端权威的奖励包（架构限制）。
    CharacterStatGameInstance::AddExp(kKpqClearExp[stage - 1]);
  }
  return true;
}

bool ServerPartyQuestSystem::NextStage(uint64_t client_id) {
  auto it = client_run_.find(client_id);
  if (it == client_run_.end()) {
    return false;
  }
  auto run_it = runs_.find(it->second);
  if (run_it == runs_.end()) {
    return false;
  }
  ServerPartyQuestRun& run = run_it->second;
  auto client = ServerClientInstance::clients_.find(client_id);
  if (client == ServerClientInstance::clients_.end()) {
    return false;
  }
  const uint32_t stage = StageOfMap(run.index, client->second.map_id);
  // 参考项目 PQ_01_nextstage_portal：过关后（且不是最后一阶段）才放行。
  if (stage == 0 || stage >= kKpqBonusStage || !run.cleared.contains(stage)) {
    return false;
  }
  run.stage = stage + 1;
  WarpMembers(run, GetMap(run.index, run.stage));
  return true;
}

void ServerPartyQuestSystem::Leave(uint64_t client_id, bool failed) {
  (void)failed;
  auto it = client_run_.find(client_id);
  if (it == client_run_.end()) {
    return;
  }
  auto run_it = runs_.find(it->second);
  if (run_it == runs_.end()) {
    client_run_.erase(it);
    return;
  }
  ServerPartyQuestRun run = run_it->second;
  runs_.erase(run_it);
  std::erase_if(client_run_,
                [&run](const auto& kv) { return kv.second == run.party_id; });
  WarpMembers(run, kKpqExitMap);
}

bool ServerPartyQuestSystem::Run() {
  const uint64_t now = Window::dt_now_;
  std::vector<uint64_t> finished;
  for (auto run_it = runs_.begin(); run_it != runs_.end(); ++run_it) {
    const uint64_t party_id = run_it->first;
    ServerPartyQuestRun& run = run_it->second;
    // 不在本次任务地图里的队员退出（参考项目 tick 的 drop-out）。
    std::erase_if(run.members, [&run](uint64_t id) {
      auto it = ServerClientInstance::clients_.find(id);
      if (it == ServerClientInstance::clients_.end()) {
        return true;
      }
      if (it->second.map_id == 0) {
        return false;  // 正在换图
      }
      return StageOfMap(run.index, it->second.map_id) == 0 &&
             it->second.map_id != kKpqExitMap;
    });
    // 少于 2 人，或第 4 阶段还没过就只剩 2 人 → 结束。
    const bool too_few =
        run.members.size() < 2 ||
        (run.members.size() == 2 && !run.cleared.contains(kKpqLastPuzzleStage));
    const bool out_of_time = now >= run.end_ms;
    if (too_few || out_of_time) {
      const ServerPartyQuestRun ended = run;
      WarpMembers(ended, kKpqExitMap);
      finished.push_back(party_id);
    }
  }
  for (uint64_t party_id : finished) {
    runs_.erase(party_id);
    std::erase_if(client_run_,
                  [party_id](const auto& kv) { return kv.second == party_id; });
  }
  return true;
}

bool ServerPartyQuestSystem::InRun(uint64_t client_id, uint32_t* stage,
                                   uint64_t* remain_ms) {
  auto it = client_run_.find(client_id);
  if (it == client_run_.end()) {
    return false;
  }
  auto run = runs_.find(it->second);
  if (run == runs_.end()) {
    return false;
  }
  auto client = ServerClientInstance::clients_.find(client_id);
  if (stage != nullptr) {
    *stage = client == ServerClientInstance::clients_.end()
                 ? run->second.stage
                 : StageOfMap(run->second.index, client->second.map_id);
  }
  if (remain_ms != nullptr) {
    const uint64_t now = Window::dt_now_;
    *remain_ms = run->second.end_ms > now ? run->second.end_ms - now : 0;
  }
  return true;
}

ServerPartyQuestRun* ServerPartyQuestSystem::LoadRunMutable(
    uint64_t client_id) {
  auto it = client_run_.find(client_id);
  if (it == client_run_.end()) {
    return nullptr;
  }
  auto run = runs_.find(it->second);
  return run == runs_.end() ? nullptr : &run->second;
}

const ServerPartyQuestRun* ServerPartyQuestSystem::LoadRun(
    uint64_t client_id) {
  return LoadRunMutable(client_id);
}

uint32_t ServerPartyQuestSystem::LoadQuestion(uint64_t client_id) {
  ServerPartyQuestRun* run = LoadRunMutable(client_id);
  if (run == nullptr) {
    return 0;
  }
  auto it = run->questions.find(client_id);
  if (it != run->questions.end()) {
    return it->second;
  }
  std::uniform_int_distribution<uint32_t> dist(0, kKpqQuestionCount - 1);
  const uint32_t question = dist(RandomGameInstance::gen_);
  run->questions[client_id] = question;
  return question;
}

std::u16string ServerPartyQuestSystem::LoadQuestionText(uint32_t question) {
  // 与参考项目 KerningPartyQuest.QUESTIONS 相同的 7 句问题。
  static const std::u16string texts[kKpqQuestionCount] = {
      WzResource::LoadMSString(u"pq2/t0",
                               u"Collect the same number of coupons as the "
                               u"minimum level required to "
                               u"make the first job advancement as warrior."),
      WzResource::LoadMSString(
          u"pq2/t1",
          u"Collect the same number of coupons as the minimum level required "
          u"to "
          u"make the first job advancement as a magician."),
      WzResource::LoadMSString(
          u"pq2/t2",
          u"Collect the same number of coupons as the minimum amount of STR "
          u"needed to make the first job advancement as a warrior."),
      WzResource::LoadMSString(
          u"pq2/t3",
          u"Collect the same number of coupons as the minimum amount of INT "
          u"needed to make the first job advancement as a magician."),
      WzResource::LoadMSString(
          u"pq2/t4",
          u"Collect the same number of coupons as the minimum amount of DEX "
          u"needed to make the first job advancement as a bowman."),
      WzResource::LoadMSString(
          u"pq2/t5",
          u"Collect the same number of coupons as the minimum amount of DEX "
          u"needed to make the first job advancement as a thief."),
      WzResource::LoadMSString(
          u"pq2/t6",
          u"Collect the same number of coupons as the amount of EXP needed to "
          u"advance from level 1 to level 2."),
  };
  if (question >= kKpqQuestionCount) {
    return u"";
  }
  return texts[question];
}

uint32_t ServerPartyQuestSystem::LoadQuestionAnswer(uint32_t question) {
  if (question >= kKpqQuestionCount) {
    return 0;
  }
  return kKpqQuestionAnswers[question];
}

bool ServerPartyQuestSystem::IsPassed(uint64_t client_id) {
  const ServerPartyQuestRun* run = LoadRun(client_id);
  return run != nullptr && run->passed.contains(client_id);
}

void ServerPartyQuestSystem::MarkPassed(uint64_t client_id) {
  ServerPartyQuestRun* run = LoadRunMutable(client_id);
  if (run != nullptr) {
    run->passed.insert(client_id);
  }
}

uint32_t ServerPartyQuestSystem::LoadPassedCount(uint64_t client_id) {
  const ServerPartyQuestRun* run = LoadRun(client_id);
  return run == nullptr ? 0 : static_cast<uint32_t>(run->passed.size());
}

bool ServerPartyQuestSystem::HandInPasses(uint64_t client_id) {
  const ServerPartyQuestRun* run = LoadRun(client_id);
  if (run == nullptr || run->passed.size() < run->members.size()) {
    return false;
  }
  return ClearStage(client_id);
}

const std::vector<uint32_t>& ServerPartyQuestSystem::LoadAnswer(
    uint64_t client_id, uint32_t stage) {
  static const std::vector<uint32_t> none;
  const ServerPartyQuestRun* run = LoadRun(client_id);
  if (run == nullptr) {
    return none;
  }
  auto it = run->answers.find(stage);
  return it == run->answers.end() ? none : it->second;
}

bool ServerPartyQuestSystem::CheckSpots(
    uint64_t client_id, const std::vector<uint32_t>& occupied) {
  auto client = ServerClientInstance::clients_.find(client_id);
  if (client == ServerClientInstance::clients_.end()) {
    return false;
  }
  const ServerPartyQuestRun* run = LoadRun(client_id);
  if (run == nullptr) {
    return false;
  }
  const uint32_t stage = StageOfMap(run->index, client->second.map_id);
  if (stage < 2 || stage > kKpqLastPuzzleStage) {
    return false;
  }
  const auto& answer = LoadAnswer(client_id, stage);
  return !answer.empty() && occupied == answer && ClearStage(client_id);
}

bool ServerPartyQuestSystem::HandInBossPasses(uint64_t client_id,
                                              uint32_t count) {
  return count >= kKpqBossPasses && ClearStage(client_id);
}

}  // namespace sdlms
