#include "src/common/response/server_response.h"

#include "src/common/net/scene_transfer_constants.h"
#include "src/server/server_instance/server_client_instance.h"

#include <SDL3/SDL_log.h>

#include <cstring>
#include <vector>

namespace sdlms {

void ServerResponse::SendRawToClient(uint64_t client_id, const uint8_t* data,
                                     size_t len) {
  auto it = ServerClientInstance::clients_.find(client_id);
  if (it != ServerClientInstance::clients_.end() &&
      it->second.outbox_paused) {
    auto& client = it->second;
    if (client.outbox_bytes + len > scene_transfer::kMaxOutboxBytes) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                   "scene outbox overflow for client %llu "
                   "(%llu + %llu bytes)",
                   static_cast<unsigned long long>(client_id),
                   static_cast<unsigned long long>(client.outbox_bytes),
                   static_cast<unsigned long long>(len));
      return;
    }
    client.outbox.emplace_back(data, data + len);
    client.outbox_bytes += len;
    return;
  }
  ServerMain::ServerSend(data, len, client_id);
}

}  // namespace sdlms
