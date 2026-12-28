#pragma once

#include "src/common/flatbuffers/client.h"

#include <cstdint>
#include <string>

namespace sdlms {

// 房间类请求（组队 / 摆摊 / 聊天室 / 小游戏）的「发出去要等应答」。
//
// 请求号随请求一起发给服务端，服务端把同一个号回显在应答事件的 request_id 上
// （见四个 Server*Instance::HandleClient 里的 ReplyScope），收到同号的应答就算
// 答完。只有「重复执行也安全」的三条会重发（间隔 1.5 秒、最多 3 次）：
//   * 组队邀请（step 0）——服务端的邀请表按 (邀请人, 目标) 存，重复进来是同一份；
//   * 摆摊进店（step 1）——服务端「重复进店不重复登记」，只会把店内状态再发一遍；
//   * 聊天室进已有房间（step 0 且 to_id != 0）——重复进同一间房只回快照。
// 建房 / 开摊 / 新建聊天室 / 小游戏的进入重发会造出第二份，所以那几条只回显、
// 不重发；它们的兜底还是服务端自己的超时（邀请 30 秒、房间 10 分钟）。
class RoomRequestLogicSystem {
 public:
  // 组队请求（邀请/接受/拒绝/退队/踢人/转让队长）。
  static void SendParty(uint8_t step, uint64_t to_id = 0);
  // 摆摊请求里字段最少的那几条（进店/离店/聊天等；货架由专门的函数发）。
  static void SendShop(uint8_t step, uint64_t to_id, uint8_t x = 0,
                       uint32_t y = 0);
  // 聊天室请求（进房/离房/邀请/拒绝/聊天/打字）。
  static void SendMessenger(uint8_t step, uint64_t to_id = 0, uint8_t x = 0,
                            const std::u16string& chat = u"");
  // 小游戏请求（只回显请求号，不重发）。
  static void SendMinigame(uint8_t step, uint8_t x = 0, uint8_t y = 0,
                           const std::u16string& chat = u"");
  // 交易请求：统一编号后发出；确认(step 2)/报价(step 10) 没等到服务端回执会
  // 同号重发（服务端为这两条回了带请求号的回执，并且处理是幂等的）。
  static void SendTrade(fbs::ClientCharacterTradeT& request);

  // 服务端应答回来了（收到事件的 request_id）：答完就停重发。
  static void Ack(uint64_t request_id);

  // 每帧：到点把还没被应答的请求重发一次，超过次数就放弃。
  static bool Run();
};

}  // namespace sdlms
