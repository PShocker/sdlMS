#include "src/server/server_system/server_heartbeat_system.h"

#include "src/client/system_instance/fade_system_instance.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system_instance/login_notice_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/request/client_request.h"
#include "src/common/response/server_response.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_heartbeat_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_timer.h>

#include <cstdint>
#include <cstdio>
#include <ranges>
#include <vector>

namespace sdlms {

bool ServerHeartbeatSystem::RunClientHeartbeat() {
  // 主机就是服务端本身：不受心跳超时限制，也不发送心跳包。
  if (ServerMain::host_) {
    return true;
  }
  if (!ServerHeartbeatInstance::client_started) {
    return true;
  }
  auto current_time = Window::dt_now_;
  auto server_hb_time = ServerHeartbeatInstance::host_heartbeat;
  // 先检查有没有掉线
  if (server_hb_time != 0 &&
      (current_time - server_hb_time >=
       ServerHeartbeatInstance::heartbeat_timeout_ms)) {
    // 心跳断开：先渐隐到黑屏，再回到登录页并显示无法连接提示。
    ServerHeartbeatInstance::client_started = false;
    // 同样取消未完成的进图握手，别让旧看门狗/旧回包在黑屏期间继续动作。
    SceneSystemInstance::ResetSceneEntry();
    // 掉线也是一次"离开游戏"：不先存盘的话，从上次存盘到掉线这段时间的进度
    // 全丢（这条路径以前完全不存档）。
    GameSaveSystemInstance::SaveGame(true);
    FadeSystemInstance::EnterIn([] {
      LoginSystemInstance::Enter();
      LoginNoticeSystemInstance::Enter(
          LoginNoticeSystemInstance::NoticeType::kUnableToConnectToGameSvr,
          nullptr);
      // 与 SceneSystemInstance::EnterQuit 的地图切换渐变保持一致。
      FadeSystemInstance::EnterOut();
      FadeSystemInstance::EnterOut();
    });
    return false;
  }
  // 客户端发送心跳
  static uint64_t last_execution_time = 0;
  // 检查是否到了执行时间
  if (current_time - last_execution_time >=
      ServerHeartbeatInstance::heartbeat_interval_ms) {
    fbs::ClientHeartbeatT hb;
    ClientRequest::SendToHost(hb);
    // 更新最后执行时间
    last_execution_time = current_time;
  }
  return true;
}

bool ServerHeartbeatSystem::RunServerHeartbeat() {
  // 服务端主动检查心跳
  auto current_time = Window::dt_now_;
  auto& clients = ServerClientInstance::clients_;
  std::vector<uint64_t> timed_out;
  for (auto const& [cid, client] : clients) {
    // 主机客户端不参与服务端心跳超时检查。
    if (cid == ServerMain::local_addr_) {
      continue;
    }
    if (current_time - client.heartbeat >=
        ServerHeartbeatInstance::heartbeat_timeout_ms) {
      timed_out.push_back(cid);
    }
  }
  for (auto cid : timed_out) {
    // ClientExit 内部清理 clients_、场景、交易/组队/摆摊状态。
    ServerClientInstance::ClientExit(cid);
  }
  return true;
}

void ServerHeartbeatSystem::TouchClient(uint64_t client_id) {
  if (ServerClientInstance::clients_.contains(client_id)) {
    ServerClientInstance::clients_.at(client_id).heartbeat = Window::dt_now_;
  }
}

void ServerHeartbeatSystem::ReceiveClientHeartbeat(uint64_t client_id) {
  TouchClient(client_id);
  fbs::ServerHeartbeatT r;
  // 控制包不参与场景加载期间的消息暂存，否则加载中会误触发 10 秒心跳超时。
  ServerResponse::SendImmediately(client_id, r);
}

void ServerHeartbeatSystem::ReceiveServerHeartbeat() {
  ServerHeartbeatInstance::host_heartbeat = Window::dt_now_;
}

}  // namespace sdlms
