#pragma once
// A stand-in for the counts address on this computer (docs/counts.md), for test_counts.cpp: plain http on 127.0.0.1
// (fetch_url takes it with REKIT_LOCAL_HTTP), each request's line kept. kAnswer answers 200 at once; kHold takes the
// connection and never answers (a slow server); kDead is a port nothing listens on. Never the real site.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace count_server {

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNone = INVALID_SOCKET;
inline void close_socket(Socket s) { closesocket(s); }
inline void start_sockets() {
  static const bool up = [] {
    WSADATA d;
    return WSAStartup(MAKEWORD(2, 2), &d) == 0;
  }();
  (void)up;
}
#else
using Socket = int;
constexpr Socket kNone = -1;
inline void close_socket(Socket s) { close(s); }
inline void start_sockets() {}
#endif

class Server {
 public:
  enum Mode { kAnswer, kHold, kDead };
  explicit Server(Mode mode) : mode_(mode) {
    start_sockets();
    listen_ = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK), a.sin_port = 0;
    bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof a);
    socklen_t n = sizeof a;
    getsockname(listen_, reinterpret_cast<sockaddr*>(&a), &n);
    port_ = ntohs(a.sin_port);
    if (mode_ == kDead) {  // the port known, then let go: nothing listens there
      close_socket(listen_), listen_ = kNone;
      return;
    }
    listen(listen_, 8);
    thread_ = std::thread([this] { serve(); });
  }
  ~Server() {
    stop_ = true;
    if (listen_ != kNone) {
#if defined(_WIN32)
      shutdown(listen_, SD_BOTH);
#else
      shutdown(listen_, SHUT_RDWR);
#endif
      close_socket(listen_);
    }
    if (thread_.joinable()) thread_.join();
    for (Socket c : held_) close_socket(c);
  }
  std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/launcher/hit"; }
  // Each request's first line ("GET /launcher/hit?kind=... HTTP/1.1"), in order.
  std::vector<std::string> asked() {
    std::lock_guard<std::mutex> lock(m_);
    return asked_;
  }

 private:
  void serve() {
    while (!stop_) {
      const Socket c = accept(listen_, nullptr, nullptr);
      if (c == kNone) return;  // closed by the destructor
      std::string got;
      char buf[2048];
      while (got.find("\r\n\r\n") == std::string::npos) {
        const int n = static_cast<int>(recv(c, buf, sizeof buf, 0));
        if (n <= 0) break;
        got.append(buf, static_cast<size_t>(n));
      }
      {
        std::lock_guard<std::mutex> lock(m_);
        asked_.push_back(got.substr(0, got.find("\r\n")));
      }
      if (mode_ == kHold) {  // never answered: kept open until the test ends
        held_.push_back(c);
        continue;
      }
      const std::string out = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
      send(c, out.data(), static_cast<int>(out.size()), 0);
      close_socket(c);
    }
  }
  Mode mode_;
  Socket listen_ = kNone;
  int port_ = 0;
  std::atomic<bool> stop_{false};
  std::thread thread_;
  std::mutex m_;
  std::vector<std::string> asked_;
  std::vector<Socket> held_;
};

}  // namespace count_server
