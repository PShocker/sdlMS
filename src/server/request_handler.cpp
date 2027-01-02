#include "src/server/request_handler.h"


#include "src/client/game/game_character.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/game_instance/weather_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/character_info_ui_system.h"
#include "src/client/system/ui/screen_notice_ui_system.h"
#include "src/client/system_instance/fade_system_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/common/request/client_request.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/protocol.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_instance/server_minigame_instance.h"
#include "src/server/server_instance/server_messenger_instance.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_instance/server_reactor_instance.h"
#include "src/server/server_instance/server_region_skill_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_instance/server_player_shop_instance.h"
#include "src/server/server_instance/server_trade_instance.h"
#include "src/server/server_instance/server_trap_instance.h"
#include "src/server/server_main.h"
#include "src/server/server_system/server_heartbeat_system.h"
#include "src/server/server_system/server_mob_system.h"
#include "src/server/server_system/server_reliable_system.h"

#include <SDL3/SDL_log.h>

#include <cstdio>
#include <format>
#include <memory>
#include <string>

namespace sdlms {

void RequestHandler::HandleRequest(uint64_t client_id, void* buf,
                                   ssize_t nread) {
  if (buf == nullptr || nread <= 0) {
    return;
  }
  // Incoming UDP data is untrusted: verify the FlatBuffer before reading it.
  flatbuffers::Verifier verifier(static_cast<const uint8_t*>(buf),
                                static_cast<size_t>(nread));
  if (!fbs::VerifyNetPacketBuffer(verifier)) {
    return;
  }
  auto packet = fbs::GetNetPacket(buf);
  if (!packet) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "error handle_request");
    return;
  }
  // 心跳等任何报文都刷新小游戏房间活跃时间，避免挂机玩家被当成掉线。
  ServerMinigameInstance::TouchClient(client_id);
  // 任何报文都算“这个连接还活着”，但只有真正的心跳包才回 ServerHeartbeat，
  // 否则每收一个包就回一个包，会形成大量无意义往返。
  ServerHeartbeatSystem::TouchClient(client_id);
  switch (packet->payload_type()) {
    case fbs::NetPayload_ClientHeartbeat: {
      ServerHeartbeatSystem::ReceiveClientHeartbeat(client_id);
      break;
    }
    case fbs::NetPayload_ClientQuit: {
      // 客户端主动退出游戏（关窗口 / Alt+F4 / 菜单退到登录页）：
      // 立刻按掉线处理——移出场景、清掉宠物/交易等全局状态，并向同图广播
      // ServerCharacterOut。复用 ServerHeartbeatSystem 心跳超时那条清理路径，
      // 不用再等 10 秒（那段时间角色会像木桩一样留在别人画面里）。
      fbs::ClientQuitT r;
      if (const auto* payload = packet->payload_as_ClientQuit()) {
        payload->UnPackTo(&r);
      }
      SDL_Log("client %llu quit (reason %u)",
              static_cast<unsigned long long>(client_id),
              static_cast<unsigned>(r.reason));
      ServerClientInstance::ClientExit(client_id);
      break;
    }
    case fbs::NetPayload_ClientScene: {
      auto payload = packet->payload_as_ClientScene();
      fbs::ClientSceneT r;
      payload->UnPackTo(&r);
      ServerSceneInstance::HandleScene(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterMv: {
      auto payload = packet->payload_as_ClientCharacterMv();
      fbs::ClientCharacterMvT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleMv(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterDie: {
      auto payload = packet->payload_as_ClientCharacterDie();
      fbs::ClientCharacterDieT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleDie(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterFc: {
      auto payload = packet->payload_as_ClientCharacterFc();
      fbs::ClientCharacterFcT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleFc(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterAttack: {
      auto payload = packet->payload_as_ClientCharacterAttack();
      fbs::ClientCharacterAttackT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleAttack(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterSkill: {
      auto payload = packet->payload_as_ClientCharacterSkill();
      fbs::ClientCharacterSkillT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleSkill(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientMobAttack: {
      auto payload = packet->payload_as_ClientMobAttack();
      fbs::ClientMobAttackT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleAttack(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterChat: {
      auto payload = packet->payload_as_ClientCharacterChat();
      fbs::ClientCharacterChatT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleChat(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterPet: {
      auto payload = packet->payload_as_ClientCharacterPet();
      fbs::ClientCharacterPetT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleCharacterPet(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterPetAction: {
      auto payload = packet->payload_as_ClientCharacterPetAction();
      fbs::ClientCharacterPetActionT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleCharacterPetAction(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterPetMove: {
      auto payload = packet->payload_as_ClientCharacterPetMove();
      fbs::ClientCharacterPetMoveT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleCharacterPetMove(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterDrop: {
      auto payload = packet->payload_as_ClientCharacterDrop();
      fbs::ClientCharacterDropT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleClientDrop(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacter: {
      auto payload = packet->payload_as_ClientCharacter();
      fbs::ClientCharacterT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleCharacter(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterPick: {
      auto payload = packet->payload_as_ClientCharacterPick();
      fbs::ClientCharacterPickT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandlePick(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterInfo: {
      auto payload = packet->payload_as_ClientCharacterInfo();
      fbs::ClientCharacterInfoT r;
      payload->UnPackTo(&r);
      if (ServerClientInstance::clients_.contains(r.payload)) {
        const auto& character =
            ServerClientInstance::clients_[r.payload].player_t.character;
        fbs::ServerCharacterInfoT sct;
        sct.payload = std::make_unique<fbs::CharacterT>(*character);
        ServerResponse::SendToClient(client_id, sct);
      }
      break;
    }
    case fbs::NetPayload_ClientCharacterTrade: {
      auto payload = packet->payload_as_ClientCharacterTrade();
      fbs::ClientCharacterTradeT r;
      payload->UnPackTo(&r);
      ServerTradeInstance::HandleClient(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterParty: {
      // 组队请求（创建/邀请/接受/拒绝/退队/踢人/转让队长）。
      auto payload = packet->payload_as_ClientCharacterParty();
      fbs::ClientCharacterPartyT r;
      payload->UnPackTo(&r);
      ServerPartyInstance::HandleParty(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterMinigame: {
      auto payload = packet->payload_as_ClientCharacterMinigame();
      fbs::ClientCharacterMinigameT r;
      payload->UnPackTo(&r);
      ServerMinigameInstance::HandleClient(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterShop: {
      auto payload = packet->payload_as_ClientCharacterShop();
      fbs::ClientCharacterShopT r;
      payload->UnPackTo(&r);
      ServerPlayerShopInstance::HandleClient(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterMessenger: {
      auto payload = packet->payload_as_ClientCharacterMessenger();
      fbs::ClientCharacterMessengerT r;
      payload->UnPackTo(&r);
      ServerMessengerInstance::HandleMessenger(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterWeather: {
      auto payload = packet->payload_as_ClientCharacterWeather();
      fbs::ClientCharacterWeatherT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleCharacterWeather(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterBall: {
      auto payload = packet->payload_as_ClientCharacterBall();
      fbs::ClientCharacterBallT r;
      payload->UnPackTo(&r);
      ServerBallInstance::HandleBall(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterState: {
      auto payload = packet->payload_as_ClientCharacterState();
      fbs::ClientCharacterStateT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleState(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientReactor: {
      auto payload = packet->payload_as_ClientReactor();
      fbs::ClientReactorT r;
      payload->UnPackTo(&r);
      ServerReactorInstance::HandleReactor(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCharacterLvUp: {
      auto payload = packet->payload_as_ClientCharacterLvUp();
      fbs::ClientCharacterLvUpT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleLvUp(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCreateMob: {
      auto payload = packet->payload_as_ClientCreateMob();
      fbs::ClientCreateMobT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleCreateMob(r);
      break;
    }
    case fbs::NetPayload_ClientTrapAttack: {
      auto payload = packet->payload_as_ClientTrapAttack();
      fbs::ClientTrapAttackT r;
      payload->UnPackTo(&r);
      ServerTrapInstance::HandleAttack(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientDropFade: {
      auto payload = packet->payload_as_ClientDropFade();
      fbs::ClientDropFadeT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleClientDropFade(r);
      break;
    }
    case fbs::NetPayload_ClientRSkill: {
      auto payload = packet->payload_as_ClientRSkill();
      fbs::ClientRSkillT r;
      payload->UnPackTo(&r);
      ServerRegionSkillInstance::HandleRskill(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientCreateDrop: {
      auto payload = packet->payload_as_ClientCreateDrop();
      fbs::ClientCreateDropT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleClientCreateDrop(client_id, r);
      break;
    }
    case fbs::NetPayload_ClientMobDebuff: {
      auto payload = packet->payload_as_ClientMobDebuff();
      fbs::ClientMobDebuffT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleDebuff(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerHeartbeat: {
      ServerHeartbeatSystem::ReceiveServerHeartbeat();
      break;
    }
    case fbs::NetPayload_ServerScene: {
      auto payload = packet->payload_as_ServerScene();
      fbs::ServerSceneT r;
      payload->UnPackTo(&r);
      // 换图握手/快照应用/迟到回包去重全部在客户端状态机里处理。
      SceneSystemInstance::HandleServerScene(r);
      break;
    }
    case fbs::NetPayload_ServerSceneChunk: {
      auto payload = packet->payload_as_ServerSceneChunk();
      fbs::ServerSceneChunkT c;
      payload->UnPackTo(&c);
      SceneSystemInstance::HandleSceneChunk(c);
      break;
    }
    case fbs::NetPayload_ClientSceneAck: {
      auto payload = packet->payload_as_ClientSceneAck();
      fbs::ClientSceneAckT ack;
      payload->UnPackTo(&ack);
      ServerSceneInstance::HandleSceneAck(client_id, ack);
      break;
    }
    case fbs::NetPayload_ServerMobLifeState: {
      auto payload = packet->payload_as_ServerMobLifeState();
      fbs::ServerMobLifeStateT state;
      payload->UnPackTo(&state);
      ServerMobInstance::HandleServerMobLifeState(state);
      // 重复/旧版本也照回：ACK 丢了会让服务端一直重传。
      ClientRequest::SendMobLifeAck(state.map_id, state.mob_index,
                                    state.life_version);
      break;
    }
    // ---- 可靠服务端消息的回执（ServerReliableSystem）----
    // 每种下层消息一张回执表，这里把它的定位键摊成 (kind, map_id, key,
    // version) 交给待确认表。
    case fbs::NetPayload_ClientMobLifeAck: {
      auto payload = packet->payload_as_ClientMobLifeAck();
      fbs::ClientMobLifeAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(client_id, ServerReliableSystem::kMobLife,
                                      ack.map_id, ack.mob_index,
                                      ack.life_version);
      break;
    }
    case fbs::NetPayload_ClientCharacterDropAck: {
      auto payload = packet->payload_as_ClientCharacterDropAck();
      fbs::ClientCharacterDropAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kDropReply, ack.map_id,
          ack.random_id, 0);
      break;
    }
    case fbs::NetPayload_ClientCharacterPickAck: {
      auto payload = packet->payload_as_ClientCharacterPickAck();
      fbs::ClientCharacterPickAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kPickReply, ack.map_id,
          ack.random_id, 0);
      break;
    }
    case fbs::NetPayload_ClientCharacterInAck: {
      auto payload = packet->payload_as_ClientCharacterInAck();
      fbs::ClientCharacterInAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCharacterIn, ack.map_id,
          ack.client_id, 0);
      break;
    }
    case fbs::NetPayload_ClientCharacterOutAck: {
      auto payload = packet->payload_as_ClientCharacterOutAck();
      fbs::ClientCharacterOutAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCharacterOut, ack.map_id,
          ack.client_id, 0);
      break;
    }
    case fbs::NetPayload_ClientCreateMobAck: {
      auto payload = packet->payload_as_ClientCreateMobAck();
      fbs::ClientCreateMobAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCreateMob, ack.map_id,
          ack.mob_index, 0);
      break;
    }
    case fbs::NetPayload_ClientCreateDropAck: {
      auto payload = packet->payload_as_ClientCreateDropAck();
      fbs::ClientCreateDropAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCreateDrop, ack.map_id,
          ack.random_id, 0);
      break;
    }
    case fbs::NetPayload_ClientDropFadeAck: {
      auto payload = packet->payload_as_ClientDropFadeAck();
      fbs::ClientDropFadeAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kDropFade, ack.map_id, ack.random_id,
          0);
      break;
    }
    case fbs::NetPayload_ClientTradeEventAck: {
      auto payload = packet->payload_as_ClientTradeEventAck();
      fbs::ClientTradeEventAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(client_id,
                                      ServerReliableSystem::kTradeEvent, 0,
                                      ack.event_seq, 0);
      break;
    }
    case fbs::NetPayload_ClientCharacterAck: {
      auto payload = packet->payload_as_ClientCharacterAck();
      fbs::ClientCharacterAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCharacterSync, ack.map_id,
          ack.client_id, ack.request_id);
      break;
    }
    case fbs::NetPayload_ClientCharacterLvUpAck: {
      auto payload = packet->payload_as_ClientCharacterLvUpAck();
      fbs::ClientCharacterLvUpAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCharacterLvUp, ack.map_id,
          ack.client_id, ack.seq);
      break;
    }
    case fbs::NetPayload_ClientCharacterDieAck: {
      auto payload = packet->payload_as_ClientCharacterDieAck();
      fbs::ClientCharacterDieAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kCharacterDie, ack.map_id,
          ack.client_id, ack.request_id);
      break;
    }
    case fbs::NetPayload_ClientCharacterPartyAck: {
      auto payload = packet->payload_as_ClientCharacterPartyAck();
      fbs::ClientCharacterPartyAckT ack;
      payload->UnPackTo(&ack);
      ServerReliableSystem::HandleAck(
          client_id, ServerReliableSystem::kPartyData, 0, 0, ack.seq);
      break;
    }
    case fbs::NetPayload_ServerCharacterIn: {
      auto payload = packet->payload_as_ServerCharacterIn();
      fbs::ServerCharacterInT r;
      payload->UnPackTo(&r);
      // 入场状态以服务端保存的 player_t 为准；不要在这里硬改成 jump，
      // 否则已经在站立的角色会被远端当成一直在跳。
      ServerCharacterInstance::HandleServerPlayert(r.player);
      if (r.player != nullptr) {
        ClientRequest::SendCharacterInAck(SceneSystemInstance::map_id_,
                                          r.player->client_id);
      }
      break;
    }
    case fbs::NetPayload_ServerCharacterMv: {
      auto payload = packet->payload_as_ServerCharacterMv();
      fbs::ServerCharacterMvT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerMv(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterDie: {
      auto payload = packet->payload_as_ServerCharacterDie();
      fbs::ServerCharacterDieT r;
      payload->UnPackTo(&r);
      // 死亡广播走可靠投递：同一 request_id 重传时只补回执，不能重建墓碑或
      // 重播死亡音效。request_id 是死亡者的 ClientCharacterDie 请求号。
      auto it = CharacterGameInstance::others_.find(r.client_id);
      if (it != CharacterGameInstance::others_.end() &&
          r.payload != nullptr &&
          (r.request_id == 0 || r.request_id > it->second.die_request_id)) {
        if (r.request_id != 0) {
          it->second.die_request_id = r.request_id;
        }
        ServerCharacterInstance::HandleServerDie(client_id, r);
      }
      // 即使角色已经不在 others_ 里（进图包还没到或已离场）也要回执，否则
      // 服务端会一直重发到 30s 死线。
      if (r.request_id != 0) {
        ClientRequest::SendCharacterDieAck(SceneSystemInstance::map_id_,
                                            r.client_id, r.request_id);
      }
      break;
    }
    case fbs::NetPayload_ServerCharacterFc: {
      auto payload = packet->payload_as_ServerCharacterFc();
      fbs::ServerCharacterFcT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerFc(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterOut: {
      auto payload = packet->payload_as_ServerCharacterOut();
      fbs::ServerCharacterOutT r;
      payload->UnPackTo(&r);
      CharacterGameInstance::others_.erase(r.client_id);
      PetGameInstance::RemoveRemote(r.client_id);
      ClientRequest::SendCharacterOutAck(SceneSystemInstance::map_id_,
                                         r.client_id);
      break;
    }
    case fbs::NetPayload_ServerMobEvent: {
      auto payload = packet->payload_as_ServerMobEvent();
      fbs::ServerMobEventT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleServerEvent(r);
      break;
    }
    case fbs::NetPayload_ServerMobDebuff: {
      auto payload = packet->payload_as_ServerMobDebuff();
      fbs::ServerMobDebuffT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleSDebuff(r);
      break;
    }
    case fbs::NetPayload_ServerCharacterAttack: {
      auto payload = packet->payload_as_ServerCharacterAttack();
      fbs::ServerCharacterAttackT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerAtk(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterSkill: {
      auto payload = packet->payload_as_ServerCharacterSkill();
      fbs::ServerCharacterSkillT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerSki(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerMobAttack: {
      auto payload = packet->payload_as_ServerMobAttack();
      fbs::ServerMobAttackT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleServerAttack(r);
      break;
    }
    case fbs::NetPayload_ServerCharacterChat: {
      auto payload = packet->payload_as_ServerCharacterChat();
      fbs::ServerCharacterChatT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerChat(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterPet: {
      auto payload = packet->payload_as_ServerCharacterPet();
      fbs::ServerCharacterPetT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerPet(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterPetAction: {
      auto payload = packet->payload_as_ServerCharacterPetAction();
      fbs::ServerCharacterPetActionT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerPetAction(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterPetMove: {
      auto payload = packet->payload_as_ServerCharacterPetMove();
      fbs::ServerCharacterPetMoveT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerPetMove(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterDrop: {
      auto payload = packet->payload_as_ServerCharacterDrop();
      fbs::ServerCharacterDropT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleServerDrop(client_id, r);
      if (r.payload != nullptr) {
        ClientRequest::SendCharacterDropAck(SceneSystemInstance::map_id_,
                                            r.payload->random_id);
      }
      break;
    }
    case fbs::NetPayload_ServerCharacter: {
      auto payload = packet->payload_as_ServerCharacter();
      fbs::ServerCharacterT r;
      payload->UnPackTo(&r);
      auto it = CharacterGameInstance::others_.find(r.client_id);
      if (it != CharacterGameInstance::others_.end()) {
        auto& other = it->second;
        // ServerCharacter 走 ServerReliableSystem 重传：同一版本重复到达只补
        // ACK，不能再次 LoadGCharacter，否则会把对方后来的位置/动作拉回旧快照。
        if (r.request_id == 0 ||
            r.request_id > other.character_sync_request_id) {
          ServerCharacterInstance::LoadGCharacter(other.g_character, r.payload);
          other.character_sync_request_id = r.request_id;
        }
        if (r.request_id != 0) {
          ClientRequest::SendCharacterSyncAck(SceneSystemInstance::map_id_,
                                               r.client_id, r.request_id);
        }
      }
      break;
    }
    case fbs::NetPayload_ServerCharacterAck: {
      auto payload = packet->payload_as_ServerCharacterAck();
      fbs::ServerCharacterAckT r;
      payload->UnPackTo(&r);
      CharacterLogicSystem::HandleCharacterSyncAck(r.map_id, r.request_id);
      break;
    }
    case fbs::NetPayload_ServerCharacterDieAck: {
      auto payload = packet->payload_as_ServerCharacterDieAck();
      fbs::ServerCharacterDieAckT r;
      payload->UnPackTo(&r);
      CharacterLogicSystem::HandleCharacterDieAck(r.map_id, r.request_id);
      break;
    }
    case fbs::NetPayload_ServerCharacterPick: {
      auto payload = packet->payload_as_ServerCharacterPick();
      fbs::ServerCharacterPickT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleServerPick(client_id, r);
      // 失败回执（random_id = 0）是普通发送，不用回：客户端等不到会重发请求。
      if (r.random_id != 0) {
        ClientRequest::SendCharacterPickAck(SceneSystemInstance::map_id_,
                                            r.random_id);
      }
      break;
    }
    case fbs::NetPayload_ServerCharacterInfo: {
      auto payload = packet->payload_as_ServerCharacterInfo();
      fbs::ServerCharacterInfoT r;
      payload->UnPackTo(&r);
      auto character = ServerCharacterInstance::LoadGCharacter(r.payload);
      CharacterInfoUiSystem::character_ = character;
      CharacterInfoUiSystem::Close();
      CharacterInfoUiSystem::Open();
      break;
    }
    case fbs::NetPayload_ServerCharacterTrade: {
      auto payload = packet->payload_as_ServerCharacterTrade();
      fbs::ServerCharacterTradeT r;
      payload->UnPackTo(&r);
      ServerTradeInstance::HandleServer(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterMinigame: {
      auto payload = packet->payload_as_ServerCharacterMinigame();
      fbs::ServerCharacterMinigameT r;
      payload->UnPackTo(&r);
      ServerMinigameInstance::HandleServer(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterShop: {
      auto payload = packet->payload_as_ServerCharacterShop();
      fbs::ServerCharacterShopT r;
      payload->UnPackTo(&r);
      ServerPlayerShopInstance::HandleServer(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterMessenger: {
      auto payload = packet->payload_as_ServerCharacterMessenger();
      fbs::ServerCharacterMessengerT r;
      payload->UnPackTo(&r);
      ServerMessengerInstance::HandleServer(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterWeather: {
      auto payload = packet->payload_as_ServerCharacterWeather();
      fbs::ServerCharacterWeatherT r;
      payload->UnPackTo(&r);
      // 095 CField::BlowWeather：空留言只跳过浮动公告，特效与音频照常生效。
      auto tmp = std::format("{:08d}", r.item_id);
      std::u16string itm_id{tmp.begin(), tmp.end()};
      ItemGameInstance::ItemWeatherInfo weather;
      if (ItemGameInstance::LoadItemWeather(itm_id, weather)) {
        if (!r.message.empty()) {
          ScreenNoticeUiSystem::FloatNotice(
              std::u16string{r.message.begin(), r.message.end()},
              weather.float_type, r.duration);
        }
        if (weather.type == 2 && !weather.path.empty()) {
          WeatherGameInstance::Start(weather.path, weather.direction,
                                     weather.speed, r.duration);
        } else if (weather.type == 3 && !weather.path.empty()) {
          // 095 TransientLayer_FireCracker：爆竹。
          WeatherGameInstance::StartFireCracker(weather.path);
        } else if (weather.type == 4 && !weather.path.empty()) {
          // 095 TransientLayer_NewYear：新年烟花。
          WeatherGameInstance::StartNewYear(weather.path);
        }
        // 095 BlowWeather 的 BGM/音效（isBgmOrEffect 1=BGM 0=音效）。
        WeatherGameInstance::StartAudio(weather.bgm, weather.is_bgm,
                                        weather.repeat);
      }
      break;
    }
    


    case fbs::NetPayload_ServerCharacterBall: {
      auto payload = packet->payload_as_ServerCharacterBall();
      fbs::ServerCharacterBallT r;
      payload->UnPackTo(&r);
      ServerBallInstance::HandleServerBall(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterParty: {
      auto payload = packet->payload_as_ServerCharacterParty();
      fbs::ServerCharacterPartyT r;
      payload->UnPackTo(&r);
      ServerPartyInstance::HandleServerParty(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterPartyHp: {
      auto payload = packet->payload_as_ServerCharacterPartyHp();
      fbs::ServerCharacterPartyHpT r;
      payload->UnPackTo(&r);
      ServerPartyInstance::HandleServerPartyHp(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerCharacterState: {
      auto payload = packet->payload_as_ServerCharacterState();
      fbs::ServerCharacterStateT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleServerState(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerDropFade: {
      auto payload = packet->payload_as_ServerDropFade();
      fbs::ServerDropFadeT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleServerDropFade(r);
      if (!r.drop_ids.empty()) {
        ClientRequest::SendDropFadeAck(SceneSystemInstance::map_id_,
                                       r.drop_ids.front());
      }
      break;
    }
    case fbs::NetPayload_ServerReactor: {
      auto payload = packet->payload_as_ServerReactor();
      fbs::ServerReactorT r;
      payload->UnPackTo(&r);
      ServerReactorInstance::HandleServerReactor(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerReactorDrop: {
      auto payload = packet->payload_as_ServerReactorDrop();
      fbs::ServerReactorDropT r;
      payload->UnPackTo(&r);
      ServerReactorInstance::HandleServerReactorDrop(r);
      break;
    }
    case fbs::NetPayload_ServerCharacterLvUp: {
      auto payload = packet->payload_as_ServerCharacterLvUp();
      fbs::ServerCharacterLvUpT r;
      payload->UnPackTo(&r);
      // 升级是可靠投递的：没等到回执服务端会每 200 ms 补一份。按 seq 去重，
      // 重复/迟到的只补回执，不把升级特效和音效再播一遍。seq 为 0（对端没带
      // 序号）时照旧直接播。
      auto it = CharacterGameInstance::others_.find(r.client_id);
      if (it != CharacterGameInstance::others_.end() &&
          (r.seq == 0 || r.seq > it->second.lvup_seq)) {
        it->second.lvup_seq = r.seq;
        ServerCharacterInstance::HandleLvUp(it->second.g_character);
      }
      // 即使这个角色已经不在 others_ 里（比进图包早到、或已经离场）也要回执，
      // 否则服务端会一直重发到 30 s 死线。
      ClientRequest::SendCharacterLvUpAck(SceneSystemInstance::map_id_,
                                          r.client_id, r.seq);
      break;
    }
    case fbs::NetPayload_ServerCreateMob: {
      auto payload = packet->payload_as_ServerCreateMob();
      fbs::ServerCreateMobT r;
      payload->UnPackTo(&r);
      ServerMobInstance::HandleSCreateMob(r);
      if (!r.mobs.empty() && r.mobs.front() != nullptr) {
        ClientRequest::SendCreateMobAck(SceneSystemInstance::map_id_,
                                        r.mobs.front()->mob_index);
      }
      break;
    }
    case fbs::NetPayload_ServerCharacterEffect: {
      auto payload = packet->payload_as_ServerCharacterEffect();
      fbs::ServerCharacterEffectT r;
      payload->UnPackTo(&r);
      ServerCharacterInstance::HandleCharacterEffect(r);
      break;
    }
    case fbs::NetPayload_ServerTrapAttack: {
      auto payload = packet->payload_as_ServerTrapAttack();
      fbs::ServerTrapAttackT r;
      payload->UnPackTo(&r);
      ServerTrapInstance::HandleServerAttack(client_id, r);
      break;
    }
    case fbs::NetPayload_ServerRSkill: {
      auto payload = packet->payload_as_ServerRSkill();
      fbs::ServerRSkillT r;
      payload->UnPackTo(&r);
      ServerRegionSkillInstance::HandleSRskill(r);
      break;
    }
    case fbs::NetPayload_ServerCreateDrop: {
      auto payload = packet->payload_as_ServerCreateDrop();
      fbs::ServerCreateDropT r;
      payload->UnPackTo(&r);
      ServerDropInstance::HandleServerCreateDrop(client_id, r);
      if (!r.payload.empty() && r.payload.front() != nullptr) {
        ClientRequest::SendCreateDropAck(SceneSystemInstance::map_id_,
                                         r.payload.front()->random_id);
      }
      break;
    }
    default:
      break;
  }
}

}  // namespace sdlms
