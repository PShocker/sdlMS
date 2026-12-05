#include "src/server/server_instance/server_client_instance.h"

#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_instance/server_trade_instance.h"

#include <ranges>
#include <string>

namespace sdlms {
void ServerClientInstance::ClientExit(uint64_t client_id) {
  if (clients_.contains(client_id)) {
    auto map_id = clients_[client_id].map_id;
    auto& map_clients = ServerSceneInstance::scenes_.at(map_id).clients;
    map_clients.erase(client_id);
    ServerClientInstance::clients_.erase(client_id);
  }
  // 断线的玩家不再保留宠物状态。
  ServerCharacterInstance::pets_.erase(client_id);
  // 掉线即离开交易房间（095 MiniRoom OnLeave），清理全局交易状态。
  ServerTradeInstance::HandleClientExit(client_id);
  return;
}

}  // namespace sdlms