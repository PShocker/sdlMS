#include "src/server/server_system_instance/server_system_instance.h"

#include "src/client/system_instance/scene_system_instance.h"
#include "src/server/server_instance/server_minigame_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_messenger_instance.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_instance/server_player_shop_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_instance/server_trade_instance.h"
#include "src/server/server_main.h"
#include "src/server/server_system/server_drop_system.h"
#include "src/server/server_system/server_heartbeat_system.h"
#include "src/server/server_system/server_mob_system.h"
#include "src/server/server_system/server_party_quest_system.h"
#include "src/server/server_system/server_reactor_system.h"
#include "src/server/server_system/server_region_skill_system.h"
#include "src/server/server_system/server_reliable_system.h"
#include "src/server/server_system/server_system.h"

#include <algorithm>

namespace sdlms {

void ServerSystemInstance::Enter(bool host) {
  if (host) {
    ServerSystem::server_systems_ = {
        ServerMain::Run,
        ServerSceneInstance::Run,
        ServerReliableSystem::Run,
        ServerHeartbeatSystem::RunServerHeartbeat,
        ServerHeartbeatSystem::RunClientHeartbeat,
        SceneSystemInstance::RunNetwork,
        ServerMobSystem::Run,
        ServerCharacterInstance::RunDebuffs,
        ServerPartyQuestSystem::Run,
        ServerDropSystem::Run,
        ServerReactorSystem::Run,
        ServerRegionSkillSystem::Run,
        ServerMinigameInstance::Run,
        ServerPartyInstance::Run,
        ServerPlayerShopInstance::Run,
        ServerMessengerInstance::Run,
        ServerTradeInstance::Run,
    };
  } else {
    ServerSystem::server_systems_ = {
        ServerMain::Run,
        SceneSystemInstance::RunNetwork,
        ServerHeartbeatSystem::RunClientHeartbeat,
    };
  }
}

}  // namespace sdlms
