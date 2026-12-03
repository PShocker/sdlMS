#include "src/server/server_instance/server_friend_instance.h"

#include "src/common/flatbuffers/server.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/common/response/server_response.h"

namespace sdlms {

namespace {

bool ClientAlive(uint64_t client_id) {
  return ServerClientInstance::clients_.contains(client_id);
}

std::u16string NameOf(uint64_t client_id) {
  auto& clients = ServerClientInstance::clients_;
  if (!clients.contains(client_id) ||
      clients.at(client_id).player_t.character == nullptr) {
    return {};
  }
  const auto& n = clients.at(client_id).player_t.character->name;
  return {n.begin(), n.end()};
}

}  // namespace

void ServerFriendInstance::HandleFriend(uint64_t client_id,
                                        fbs::ClientFriendT& r) {
  const uint64_t other = r.to_id;
  if (other == 0 || other == client_id || !ClientAlive(other)) {
    return;
  }
  std::fprintf(stderr, "[friend] server step=%d from=%llu to=%llu\n", (int)r.step,
               (unsigned long long)client_id, (unsigned long long)other);
  if (r.step == 0) {
    fbs::ServerFriendRequestT req;
    req.from_id = client_id;
    const auto name = NameOf(client_id);
    req.from_name.assign(name.begin(), name.end());
    ServerResponse::SendToClient(other, req);
    return;
  }
  if (r.step == 1 || r.step == 2) {
    const bool accepted = r.step == 1;
    const auto other_name = NameOf(other);
    const auto self_name = NameOf(client_id);
    fbs::ServerFriendResultT res1;
    res1.friend_id = other;
    res1.friend_name.assign(other_name.begin(), other_name.end());
    res1.accepted = accepted;
    ServerResponse::SendToClient(client_id, res1);
    fbs::ServerFriendResultT res2;
    res2.friend_id = client_id;
    res2.friend_name.assign(self_name.begin(), self_name.end());
    res2.accepted = accepted;
    ServerResponse::SendToClient(other, res2);
  }
}

}  // namespace sdlms
