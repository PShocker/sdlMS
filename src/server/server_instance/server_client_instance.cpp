#include "src/server/server_instance/server_client_instance.h"

#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_instance/server_trade_instance.h"
#include "src/server/server_system/server_reliable_system.h"

#include <ranges>
#include <string>
#include <vector>

namespace sdlms {
void ServerClientInstance::ClientExit(uint64_t client_id) {
  if (clients_.contains(client_id)) {
    auto map_id = clients_[client_id].map_id;
    auto scene_it = ServerSceneInstance::scenes_.find(map_id);
    if (scene_it != ServerSceneInstance::scenes_.end()) {
      auto& map_clients = scene_it->second.clients;
      map_clients.erase(client_id);
      // 通知同图其它客户端移除该角色，否则掉线玩家会一直留在别人画面里。
      // （UDP 没有断开事件，只能靠心跳超时触发这里；和切图时的 CleanClient 一致。）
      // 离场是一次性结论，走可靠投递（见 ServerReliableSystem）。
      fbs::ServerCharacterOutT out;
      out.client_id = client_id;
      std::vector<uint64_t> client_ids(map_clients.begin(), map_clients.end());
      ServerReliableSystem::Publish(ServerReliableSystem::kCharacterOut, map_id,
                                    client_id, 0, out, client_ids);
    }
    ServerClientInstance::clients_.erase(client_id);
  }
  // 断线的玩家不再保留宠物状态/位置快照。
  ServerCharacterInstance::RemovePetState(client_id);
  // 掉线即离开交易房间（095 MiniRoom OnLeave），清理全局交易状态。
  ServerTradeInstance::HandleClientExit(client_id);
  // 清掉未完成的进图握手请求（传输状态/暂存队列在 clients_ 记录里，
  // 已随上面的 erase 销毁）。
  ServerSceneInstance::OnClientExit(client_id);
  return;
}

}  // namespace sdlms
