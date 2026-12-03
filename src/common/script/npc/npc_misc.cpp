#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace sdlms {

namespace {

// 通用对话工具函数（与 transport.cpp / cab_common.h 同模式）。

void CloseDialog() { NpcDlgUiSystem::Close(); }

void ShowScript(
    const std::u16string& npc_id, const std::u16string& text,
    NpcDlgUiSystem::NpcDlgButton btn = NpcDlgUiSystem::NpcDlgButton::kOk,
    std::function<void()> on_ok = CloseDialog,
    std::function<void()> on_yes = nullptr,
    std::function<void()> on_no = nullptr) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = btn;
  NpcDlgUiSystem::on_yes_ = std::move(on_yes);
  NpcDlgUiSystem::on_no_ = std::move(on_no);
  NpcDlgUiSystem::on_ok_ = std::move(on_ok);
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::Open();
}

// 选项页（kSelect + cb_）。
void ShowSelect(const std::u16string& npc_id, const std::u16string& text,
                std::function<void()> cb) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = std::move(cb);
  NpcDlgUiSystem::Open();
}

std::u16string Num(uint64_t v) {
  const auto s = std::to_string(v);
  return {s.begin(), s.end()};
}

// 扣金币并传送。
void PayAndWarp(uint64_t cost, uint32_t map, const std::u16string& npc_id) {
  if (PackageGameInstance::meso_ < cost) {
    ShowScript(npc_id, u"金币好像不够。\n抱歉，没有金币就坐不了这个了。");
    return;
  }
  PackageGameInstance::meso_ -= cost;
  NpcDlgUiSystem::Close();
  SceneSystemInstance::EnterPrepare(map, u"sp", 0);
}

// ========================================================================
// 城镇服务 NPC
// ========================================================================

// 城镇公告板 NPC：显示城镇信息。
void TownClerkArthur(std::any) {
  ShowScript(u"0000229",
             u"欢迎来到弓箭手村！\n这里是新手冒险家的起点。\n"
             u"附近的教官可以帮你转职，加油吧！");
}
void TownClerkRoxy(std::any) {
  ShowScript(u"0000425",
             u"欢迎来到废弃都市！\n这里到处都是巷子和飞侠的传说。\n"
             u"小心脚下的路，别迷路了。");
}

// 宠物训练师：给信件并指引送信。
void TrainerBartos(std::any) {
  ShowScript(u"0000222",
             u"你是来带宠物走障碍训练的吗？\n"
             u"先拿这封信给你的搭档 Trainer Frod 看看吧。\n"
             u"他就在前面等着呢。",
             NpcDlgUiSystem::NpcDlgButton::kOk);
}
void TrainerFrod(std::any) {
  ShowScript(u"0000223",
             u"我哥哥让我照看宠物障碍训练场。\n"
             u"不过我离他太远了，总是忍不住偷懒……\n"
             u"你带着宠物来的话，可以帮它训练一下。");
}

// 酒店前台：提供桑拿服务。
void HotelReceptionist(std::any) {
  ShowSelect(u"0000606",
             u"欢迎来到密林酒店！\n"
             u"狩猎累了的话，来泡个桑拿放松一下吧。\n"
             u"#L0#普通桑拿（499 金币）#l\n"
             u"#L1#VIP 桑拿（999 金币）#l",
             [] {
               const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
               if (sel == 0) {
                 PayAndWarp(499, 105040401, u"0000606");
               } else {
                 PayAndWarp(999, 105040402, u"0000606");
               }
             });
}

// 导游 NPC：传送到 Florina Beach。
void Pison(std::any) {
  ShowScript(u"0000801",
             u"听说过利特港附近的 Florina Beach 吗？\n"
             u"那里的海景特别漂亮。\n"
             u"带你去的话只要 1500 金币。",
             NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
             [] { PayAndWarp(1500, 104000100, u"0000801"); },
             CloseDialog);
}

// 杂货商 NPC。
void Pason(std::any) {
  ShowScript(u"0000112", u"需要什么就看看吧，都是些日常用品。");
}
void Npc227(std::any) {
  ShowScript(u"0000227", u"有什么我可以帮你的吗？");
}
void Npc319(std::any) {
  ShowScript(u"0000319", u"你好，冒险者！\n准备好继续冒险了吗？");
}
void Npc424(std::any) {
  ShowScript(u"0000424", u"欢迎来到废弃都市。\n小心脚下的路。");
}
void Npc514(std::any) {
  ShowScript(u"0000514", u"勇士部落需要你的力量！\n去训练一下吧。");
}
void Npc800008(std::any) {
  ShowScript(u"0800008", u"这里没有你需要做的事。");
}

// ========================================================================
// 任务/剧情 NPC
// ========================================================================

void Chunji900014(std::any) {
  ShowScript(u"0900014", u"初次见面，我是春植。\n你看起来像个冒险家，要不要一起探索世界？");
}
void Harry900016(std::any) {
  ShowScript(u"0900016", u"哈利在这里等你很久了。\n有什么需要帮忙的吗？");
}
void Paul900010(std::any) {
  ShowScript(u"0900010", u"我是保罗。\n听说你是个有潜力的冒险者。");
}
void Vikoon900011(std::any) {
  ShowScript(u"0900011", u"你好，我是维克翁。\n你准备好面对挑战了吗？");
}
void Pietro900012(std::any) {
  ShowScript(u"0900012", u"皮耶特罗在这里。\n需要什么帮助吗？");
}
void Pietra900013(std::any) {
  ShowScript(u"0900013", u"我是皮耶特拉。\n旅途愉快！");
}
void Pickall900015(std::any) {
  ShowScript(u"0900015", u"皮卡尔在这里。\n有什么需要收集的东西吗？");
}
void Prison800016(std::any) {
  ShowScript(u"0800016", u"你被带到监狱来了。\n在这里好好反省一下吧。");
}

// 耐心任务 NPC 链。
void PatienceEnter306(std::any) {
  ShowScript(u"0000306",
             u"耐心是冒险家的美德。\n"
             u"去采花和草药，证明你的耐心吧。");
}
void PatienceFlower315(std::any) {
  ShowScript(u"0000315", u"把这些花带回来给我吧。\n用心采摘，不要急。");
}
void PatienceHerb316(std::any) {
  ShowScript(u"0000316", u"草药也需要耐心去找。\n去吧，慢慢来。");
}
void PatienceOut314(std::any) {
  ShowScript(u"0000314", u"辛苦了，你已经证明了自己的耐心。\n回去复命吧。");
}

// ========================================================================
// 迷宫/副本 NPC
// ========================================================================

// PQ 入口/出口/玩法 NPC。
void PQEnter800000(std::any) {
  ShowScript(u"0800000", u"组队副本入口。\n找几个朋友一起进来挑战吧！");
}
void PQExit800002(std::any) {
  ShowScript(u"0800002", u"副本结束。\n你们的表现很不错！");
}
void PQPlay800001(std::any) {
  ShowScript(u"0800001", u"副本进行中……\n加油！");
}

// 宝箱 NPC。
void TreasureChest420(std::any) {
  ShowScript(u"0000420", u"你发现了一个宝箱！\n打开看看有什么好东西。");
}
void TreasureChest421(std::any) {
  ShowScript(u"0000421", u"又是一个宝箱。\n运气不错！");
}
void TreasureChest422(std::any) {
  ShowScript(u"0000422", u"最后的宝箱。\n希望里面有好东西。");
}

// 雕像 NPC。
void CrumblingStatue610(std::any) {
  ShowScript(u"0000610", u"这座雕像似乎在崩塌……\n小心脚下。");
}
void MysteriousStatue609(std::any) {
  ShowScript(u"0000609", u"神秘的雕像。\n上面刻着古老的文字……");
}

// ========================================================================
// 其他功能 NPC
// ========================================================================

void Alcaster1111(std::any) {
  ShowScript(u"0001111", u"我是阿尔卡斯。\n有什么可以帮你的吗？");
}
void Arwen304(std::any) {
  ShowScript(u"0000304", u"你好，我是阿文。\n旅途愉快！");
}
void Bluebell321(std::any) {
  ShowScript(u"0000321", u"蓝铃在这里。\n有什么需要帮忙的吗？");
}
void Bluebell616(std::any) {
  ShowScript(u"0000616", u"蓝铃又在这里了。\n你来了啊。");
}
void Bluebell705(std::any) {
  ShowScript(u"0000705", u"蓝铃在密林等你。\n别走太远。");
}
void Bluebell706(std::any) {
  ShowScript(u"0000706", u"蓝铃在这里。\n旅途顺利吗？");
}
void Casey228(std::any) {
  ShowScript(u"0000228", u"凯西在这里。\n有什么可以帮你的吗？");
}
void Cloy219(std::any) {
  ShowScript(u"0000219", u"我是克鲁伊。\n欢迎来到弓箭手村。");
}
void Cot2Are1107(std::any) {
  ShowScript(u"0001107", u"我是科特2号的阿雷。\n有什么需要吗？");
}
void Cot2Ren1106(std::any) {
  ShowScript(u"0001106", u"科特2号的蕾内。\n你好啊。");
}
void Cot2Rob1105(std::any) {
  ShowScript(u"0001105", u"科特2号的罗比拉。\n需要帮助吗？");
}
void Cot2Ty1104(std::any) {
  ShowScript(u"0001104", u"科特2号的泰鲁斯。\n旅途愉快！");
}
void EstateAlice230(std::any) {
  ShowScript(u"0000230", u"房屋中介爱丽丝。\n想买房吗？来看看吧。");
}
void EstateJack426(std::any) {
  ShowScript(u"0000426", u"房屋中介杰克。\n欢迎咨询房屋事务。");
}
void EurehAlchemist605(std::any) {
  ShowScript(u"0000605", u"药剂师尤蕾。\n需要药水的话来找我。");
}
void Flowers611(std::any) {
  ShowScript(u"0000611", u"这些花很漂亮吧？\n好好欣赏一下。");
}
void Flowers612(std::any) {
  ShowScript(u"0000612", u"不同的花，不同的美。\n你最喜欢哪一种？");
}
void Flowers613(std::any) {
  ShowScript(u"0000613", u"花丛中的小径。\n走慢一点，享受风景。");
}
void Francois303(std::any) {
  ShowScript(u"0000303", u"你好，我是弗朗索瓦。\n有什么可以帮你的？");
}
void Jake417(std::any) {
  ShowScript(u"0000417", u"杰克在这里。\n需要什么帮助吗？");
}
void Jeff1115(std::any) {
  ShowScript(u"0001115", u"杰夫在这里。\n欢迎。");
}
void JmStreet401(std::any) {
  ShowScript(u"0000401", u"街角的家伙。\n小心点，别迷路了。");
}
void Lisa1010(std::any) {
  ShowScript(u"0001010", u"丽莎在这里。\n旅途顺利吗？");
}
void MagicSpot1028(std::any) {
  ShowScript(u"0001028", u"魔法点。\n在这里可以学到新的东西。");
}
void MagicSpot1029(std::any) {
  ShowScript(u"0001029", u"另一个魔法点。\n继续探索吧。");
}
void MarFairy317(std::any) {
  ShowScript(u"0000317", u"我是精灵玛尔。\n你有勇气接受挑战吗？");
}
void Mike513(std::any) {
  ShowScript(u"0000513", u"迈克。\n勇士部落需要你。");
}
void MrThunder503(std::any) {
  ShowScript(u"0000503", u"雷霆先生。\n风暴就要来了，做好准备。");
}
void Shuri1005(std::any) {
  ShowScript(u"0001005", u"修丽在这里。\n欢迎来到奥比斯。");
}
void SilasIrons504(std::any) {
  ShowScript(u"0000504", u"西拉斯·铁匠。\n需要修理装备吗？");
}
void Spiruna1023(std::any) {
  ShowScript(u"0001023", u"斯皮鲁娜。\n风之精灵为你指引方向。");
}
void Vicious208(std::any) {
  ShowScript(u"0000208", u"维奇斯。\n小心点，这附近不太平。");
}

// 活动/特殊 NPC。
void InternalPlaytest900000(std::any) {
  ShowScript(u"0900000", u"内部测试区域。\n仅供测试使用。");
}
void PhotoEvent900003(std::any) {
  ShowScript(u"0900003", u"拍照活动！\n在这里拍张照留念吧。");
}
void PhotoEvent900004(std::any) {
  ShowScript(u"0900004", u"另一个拍照点。\n风景不错。");
}

// 蚂蚁洞回程 VIP 出租车（NPC 601 不在地图中，按缺数据不注册）。
// job_change_100 / maplecon_job_change_50：NPC 0900001/0900002 不在任何地图中，不注册。

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();

  // 城镇服务
  fns[u"town_clerk_arthur_229"] = TownClerkArthur;
  fns[u"town_clerk_roxy_425"] = TownClerkRoxy;
  fns[u"trainer_bartos_222"] = TrainerBartos;
  fns[u"trainer_frod_223"] = TrainerFrod;
  fns[u"hotel_receptionist_606"] = HotelReceptionist;
  fns[u"pison_801"] = Pison;
  fns[u"pason_112"] = Pason;
  fns[u"npc_227"] = Npc227;
  fns[u"npc_319"] = Npc319;
  fns[u"npc_424"] = Npc424;
  fns[u"npc_514"] = Npc514;
  fns[u"npc_800008"] = Npc800008;

  // 任务/剧情
  fns[u"chunji_900014"] = Chunji900014;
  fns[u"harry_900016"] = Harry900016;
  fns[u"paul_900010"] = Paul900010;
  fns[u"vikoon_900011"] = Vikoon900011;
  fns[u"pietro_900012"] = Pietro900012;
  fns[u"pietra_900013"] = Pietra900013;
  fns[u"pickall_900015"] = Pickall900015;
  fns[u"prison_800016"] = Prison800016;

  // 耐心任务
  fns[u"patience_enter_306"] = PatienceEnter306;
  fns[u"patience_flower_315"] = PatienceFlower315;
  fns[u"patience_herb_316"] = PatienceHerb316;
  fns[u"patience_out_314"] = PatienceOut314;

  // 迷宫/副本
  fns[u"PQ_01_enter_800000"] = PQEnter800000;
  fns[u"PQ_01_exit_800002"] = PQExit800002;
  fns[u"PQ_01_play_800001"] = PQPlay800001;
  fns[u"treasure_chest_420"] = TreasureChest420;
  fns[u"treasure_chest_421"] = TreasureChest421;
  fns[u"treasure_chest_422"] = TreasureChest422;
  fns[u"crumbling_statue_610"] = CrumblingStatue610;
  fns[u"mysterious_statue_609"] = MysteriousStatue609;

  // 其他功能 NPC
  fns[u"alcaster_1111"] = Alcaster1111;
  fns[u"arwen_304"] = Arwen304;
  fns[u"bluebell_321"] = Bluebell321;
  fns[u"bluebell_616"] = Bluebell616;
  fns[u"bluebell_705"] = Bluebell705;
  fns[u"bluebell_706"] = Bluebell706;
  fns[u"casey_228"] = Casey228;
  fns[u"cloy_219"] = Cloy219;
  fns[u"cot2_arec_1107"] = Cot2Are1107;
  fns[u"cot2_rene_1106"] = Cot2Ren1106;
  fns[u"cot2_robeira_1105"] = Cot2Rob1105;
  fns[u"cot2_tylus_1104"] = Cot2Ty1104;
  fns[u"estate_agent_alice_230"] = EstateAlice230;
  fns[u"estate_agent_jack_426"] = EstateJack426;
  fns[u"eureh_the_alchemist_605"] = EurehAlchemist605;
  fns[u"flowers_611"] = Flowers611;
  fns[u"flowers_612"] = Flowers612;
  fns[u"flowers_613"] = Flowers613;
  fns[u"francois_303"] = Francois303;
  fns[u"jake_417"] = Jake417;
  fns[u"jeff_1115"] = Jeff1115;
  fns[u"jm_from_tha_streetz_401"] = JmStreet401;
  fns[u"lisa_1010"] = Lisa1010;
  fns[u"magicSpot_1028"] = MagicSpot1028;
  fns[u"magicSpot_1029"] = MagicSpot1029;
  fns[u"mar_the_pairy_317"] = MarFairy317;
  fns[u"mike_513"] = Mike513;
  fns[u"mr_thunder_503"] = MrThunder503;
  fns[u"shuri_1005"] = Shuri1005;
  fns[u"silas_irons_504"] = SilasIrons504;
  fns[u"spiruna_1023"] = Spiruna1023;
  fns[u"vicious_208"] = Vicious208;

  // 活动/特殊
  fns[u"internal_playtest_900000"] = InternalPlaytest900000;
  fns[u"photo_event_900003"] = PhotoEvent900003;
  fns[u"photo_event_900004"] = PhotoEvent900004;

  return true;
}();

}  // namespace sdlms
