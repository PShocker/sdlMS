#include "src/client/game_instance/job_skill_game_instance.h"

#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <flat_set>
#include <string>

namespace sdlms {

bool JobSkillGameInstance::MeetsSkillReq(const std::u16string& id) {
  auto* ski_node = SkillGameInstance::LoadSkiNode(id);
  if (ski_node == nullptr) {
    return false;
  }
  // 本地 WZ 的前置技能表：skill 节点的 req/<前置技能id>=<要求等级>
  //（名字与 095 的 reqSkill 不同、语义相同；本地实测一/二/三转共 69 条，
  // 如 1101002 Booster 需要 1100000 剑精通 5 级）。学习侧（skill_ui 的
  // 加点/灰显）与使用侧（RunSkill）统一走这里，不在各技能里按 095 模拟。
  auto* req = ski_node->get_child(u"req");
  if (req == nullptr || req->get_children() == nullptr) {
    return true;
  }
  for (const auto& [k, v] : *req->get_children()) {
    if (v.empty() || v[0]->type != wz::Type::Int) {
      continue;
    }
    const int required_level =
        static_cast<wz::Property<int32_t>*>(v[0])->get();
    if (LoadSkiLevel(k) < required_level) {
      return false;
    }
  }
  return true;
}

void JobSkillGameInstance::Load(const CharacterSaveData& cs) {
  skill_point_ = cs.sp.ski_sp;
  remain_point_ = cs.remain_sp;
  RecalculateRemainSp();
}

void JobSkillGameInstance::RecalculateRemainSp() {
  auto jobs = LoadSkiTree(CharacterGameInstance::self_.job);
  const int level = static_cast<int>(CharacterGameInstance::self_.level);
  auto sp_total = [level](int from, int to) -> uint32_t {
    if (level < from) {
      return 0;
    }
    return static_cast<uint32_t>(1 + 3 * (std::min(level, to) - from));
  };
  std::vector<uint32_t> total(std::max<size_t>(4, jobs.size()), 0);
  // Beginner 初始 1 SP，之后每级 +1，最多 9（三个新手技能各 3 级）。
  total[0] = static_cast<uint32_t>(std::min(9, std::max(1, level)));
  if (jobs.size() >= 2) {
    // 一转等级门槛：四个职业统一 10 级，一转 SP 从 10 级开始累计。
    total[1] = sp_total(10, 30);
  }
  if (jobs.size() >= 3) {
    total[2] = sp_total(30, 70);
  }
  if (jobs.size() >= 4) {
    total[3] = sp_total(70, 120);
  }

  remain_point_.assign(total.size(), 0);
  for (size_t tab = 0; tab < jobs.size(); ++tab) {
    uint32_t used = 0;
    auto skis = LoadJobSkis(jobs[tab]);
    for (auto [ski_id, node] : skis) {
      auto id = std::stoi(std::string(ski_id.begin(), ski_id.end()));
      if (skill_point_.contains(id)) {
        used += skill_point_.at(id);
      }
    }
    remain_point_[tab] = total[tab] > used ? total[tab] - used : 0;
  }
}

void JobSkillGameInstance::ResetSp() {
  // 职业技能 id 最多 7 位（新手 000xxxx 转成整数只有 4 位）；制作等专业
  // 技能从 92000000 起是 8 位（见 CraftSkillId），不能跟着清掉。
  for (auto it = skill_point_.begin(); it != skill_point_.end();) {
    if (it->first < 10000000u) {
      it = skill_point_.erase(it);
    } else {
      ++it;
    }
  }
  RecalculateRemainSp();
}

uint8_t JobSkillGameInstance::LoadSkiLevel(const std::u16string& id) {
  auto ski_id = std::stoi(std::string(id.begin(), id.end()));
  if (skill_point_.contains(ski_id)) {
    return skill_point_.at(ski_id);
  } else {
    return 0;
  }
}

std::vector<JobType> JobSkillGameInstance::LoadSkiTree(
    const std::u16string& id) {
  std::vector<JobType> r = {JobType::kBeginner};
  if (id == u"0" || id.size() < 3) {
    return r;
  }
  // 千位是职业群，冒险家默认是0，省略，百位是职业群；十位是二转分支，
  // 个位是三转（1 = 三转；2 预留给四转，本地没有四转技能书）。
  auto ch = id[id.size() - 3];   // 倒数第3位
  auto ch2 = id[id.size() - 2];  // 倒数第2位
  const bool third = id.back() == u'1';
  if (ch == u'0') {
    return r;
  }
  switch (ch) {
    case u'1': {
      r.push_back(JobType::kWarrior);
      switch (ch2) {
        case u'1': {
          r.push_back(JobType::kFighter);
          if (third) {
            r.push_back(JobType::kCrusader);
          }
          break;
        }
        case u'2': {
          r.push_back(JobType::kPage);
          if (third) {
            r.push_back(JobType::kWhiteKnight);
          }
          break;
        }
        case u'3': {
          r.push_back(JobType::kSpearman);
          if (third) {
            r.push_back(JobType::kDragonKnight);
          }
          break;
        }
      }
      break;
    }
    case u'2': {
      r.push_back(JobType::kMagician);
      switch (ch2) {
        case u'1': {
          r.push_back(JobType::kFpWizard);
          if (third) {
            r.push_back(JobType::kFpMage);
          }
          break;
        }
        case u'2': {
          r.push_back(JobType::kIlWizard);
          if (third) {
            r.push_back(JobType::kIlMage);
          }
          break;
        }
        case u'3': {
          r.push_back(JobType::kCleric);
          if (third) {
            r.push_back(JobType::kPriest);
          }
          break;
        }
      }
      break;
    }
    case u'3': {
      r.push_back(JobType::kBowman);
      switch (ch2) {
        case u'1': {
          r.push_back(JobType::kHunter);
          if (third) {
            r.push_back(JobType::kRanger);
          }
          break;
        }
        case u'2': {
          r.push_back(JobType::kCrossbowman);
          if (third) {
            r.push_back(JobType::kSniper);
          }
          break;
        }
      }
      break;
    }
    case u'4': {
      r.push_back(JobType::kThief);
      switch (ch2) {
        case u'1': {
          r.push_back(JobType::kAssassin);
          if (third) {
            r.push_back(JobType::kHermit);
          }
          break;
        }
        case u'2': {
          r.push_back(JobType::kBandit);
          if (third) {
            r.push_back(JobType::kChiefBandit);
          }
          break;
        }
      }
      break;
    }
  }

  return r;
}

std::u16string JobSkillGameInstance::LoadJobId(JobType type) {
  switch (type) {
    case JobType::kBeginner:
      return u"000";
    case JobType::kWarrior:
      return u"100";
    case JobType::kMagician:
      return u"200";
    case JobType::kBowman:
      return u"300";
    case JobType::kThief:
      return u"400";
    case JobType::kFighter:
      return u"110";
    case JobType::kPage:
      return u"120";
    case JobType::kSpearman:
      return u"130";
    case JobType::kFpWizard:
      return u"210";
    case JobType::kIlWizard:
      return u"220";
    case JobType::kCleric:
      return u"230";
    case JobType::kHunter:
      return u"310";
    case JobType::kCrossbowman:
      return u"320";
    case JobType::kAssassin:
      return u"410";
    case JobType::kBandit:
      return u"420";
    case JobType::kCrusader:
      return u"111";
    case JobType::kWhiteKnight:
      return u"121";
    case JobType::kDragonKnight:
      return u"131";
    case JobType::kFpMage:
      return u"211";
    case JobType::kIlMage:
      return u"221";
    case JobType::kPriest:
      return u"231";
    case JobType::kRanger:
      return u"311";
    case JobType::kSniper:
      return u"321";
    case JobType::kHermit:
      return u"411";
    case JobType::kChiefBandit:
      return u"421";
  }
  return u"";
}

bool JobSkillGameInstance::IsSameJobLine(const std::u16string& job,
                                         const std::u16string& line) {
  return job.size() >= 2 && line.size() >= 2 &&
         job.compare(0, 2, line, 0, 2) == 0;
}

std::u16string JobSkillGameInstance::LoadJobName(const std::u16string& job) {
  // 本地 sdlMS.wz 的职业名只到二转；三转名先用内置表兜底（默认中文）。
  static const std::flat_map<std::u16string, std::u16string> kThirdJobNames = {
      {u"111", u"十字军"},   {u"121", u"白骑士"},   {u"131", u"龙骑士"},
      {u"211", u"火毒巫师"}, {u"221", u"冰雷巫师"}, {u"231", u"祭司"},
      {u"311", u"游侠"},     {u"321", u"狙击手"},   {u"411", u"隐士"},
      {u"421", u"侠盗"},
  };
  auto it = kThirdJobNames.find(job);
  return WzResource::LoadMSString(
      job, it == kThirdJobNames.end() ? std::u16string{} : it->second);
}

wz::WzMap JobSkillGameInstance::LoadJobSkis(JobType type) {
  wz::WzMap r;
  auto job = JobSkillGameInstance::LoadJobId(type);
  // 根据active_tab获取技能组
  auto skill_node = WzResource::skill_->find(job + u".img");
  if (skill_node == nullptr) {
    // 本地数据里没有该职业的 skill 节点（例如只有到二转的数据时的 111.img）。
    return r;
  }
  skill_node = skill_node->get_child(u"skill");
  if (skill_node == nullptr) {
    return r;
  }
  r = skill_node->children;
  // 删除没有图标或 WZ 标记为 invisible 的隐藏技能。
  for (auto it = r.begin(); it != r.end();) {
    if (it->second.empty()) {
      it = r.erase(it);
      continue;
    }
    auto n = it->second[0];
    bool hidden = false;
    if (auto* invisible = n->get_child(u"invisible");
        invisible != nullptr && invisible->type == wz::Type::Int) {
      hidden = static_cast<wz::Property<int>*>(invisible)->get() != 0;
    }
    if (!n->get_child(u"icon") || hidden) {
      it = r.erase(it);
    } else {
      ++it;  // 不删除时手动递增
    }
  }
  return r;
}

std::vector<JobType> JobSkillGameInstance::LoadSkiTree(int i) {
  auto tmp = std::to_string(i);
  std::u16string id{tmp.begin(), tmp.end()};
  return LoadSkiTree(id);
}

std::u16string JobSkillGameInstance::LoadTwoJump() {
  const static std::flat_set<std::u16string> strs = {
      u"4111005",
      u"4211005",
  };
  for (auto k : strs) {
    auto ski = LoadSkiLevel(k);
    if (ski > 0) {
      return k;
    }
  }
  return u"";
}

}  // namespace sdlms
