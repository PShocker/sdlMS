#pragma once

#include <uv.h>

#include <cstdint>
#include <string>

namespace sdlms {

class ServerMain {
 public:
  static inline uint64_t local_addr_;

  static inline uv_loop_t* loop_;
  static inline bool host_ = true;
  static inline sockaddr_in host_addr_ = {};

  static void ServerInit(const std::string& ip, uint32_t port);
  static void ServerInit();
  static bool ServerSend(const uint8_t* data, size_t len, sockaddr_in* addr);
  static bool ServerSend(const uint8_t* data, size_t len, uint64_t client_id);

  static bool Run();

  // 退出游戏前调用：把队列里的报文冲刷出去。
  // uv_udp_send 在能立即写出时已经同步落到 socket，这里再跑几轮事件循环，
  // 让发送回调回收缓冲区，避免进程退出时漏包。
  static void Flush(int iterations = 4);

 private:
  static inline uv_udp_t local_socket_;
  static inline uint32_t local_port_;

  static uint64_t CombineIpPort(uint32_t ip, uint16_t port);
  static void SplitIpPort(uint64_t combined, uint32_t& ip, uint16_t& port);

  static void AllocCb(uv_handle_t* handle, size_t suggested_size,
                      uv_buf_t* buf);
  static void OnRecv(uv_udp_t* handle, ssize_t nread, const uv_buf_t* buf,
                     const struct sockaddr* addr, unsigned flags);
};

}  // namespace sdlms
