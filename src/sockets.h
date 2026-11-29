#pragma once

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #pragma comment(lib, "ws2_32.lib")
  using sock_t = SOCKET;
  constexpr sock_t BAD_SOCK = INVALID_SOCKET;
  inline void sock_init() { WSADATA d; if (WSAStartup(MAKEWORD(2, 2), &d) != 0) throw std::runtime_error("WSAStartup failed"); }
  inline void sock_close(sock_t s) { closesocket(s); }
#else
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  using sock_t = int;
  constexpr sock_t BAD_SOCK = -1;
  inline void sock_init() {}
  inline void sock_close(sock_t s) { close(s); }
#endif

// Send exactly n bytes.
inline bool send_all(sock_t s, const char* data, size_t n) {
    while (n > 0) {
        int sent = send(s, data, static_cast<int>(n), 0);
        if (sent <= 0) return false;
        data += sent;
        n -= sent;
    }
    return true;
}

// Receive exactly n bytes.
inline bool recv_all(sock_t s, char* data, size_t n) {
    while (n > 0) {
        int got = recv(s, data, static_cast<int>(n), 0);
        if (got <= 0) return false;   // 0 = peer closed, <0 = error
        data += got;
        n -= got;
    }
    return true;
}

// Framed message: 4-byte big-endian length, then payload.
inline bool send_msg(sock_t s, const std::string& msg) {
    uint32_t len = htonl(static_cast<uint32_t>(msg.size()));
    return send_all(s, reinterpret_cast<const char*>(&len), 4) &&
           send_all(s, msg.data(), msg.size());
}

inline bool recv_msg(sock_t s, std::string& out) {
    uint32_t len;
    if (!recv_all(s, reinterpret_cast<char*>(&len), 4)) return false;
    len = ntohl(len);
    if (len > 16 * 1024 * 1024) return false;   // sanity limit
    out.resize(len);
    return len == 0 || recv_all(s, out.data(), len);
}

constexpr int c_DefaultPort = 32345;
constexpr const char* c_EndMessage = "<END>";
constexpr const char* c_KillMessage = "<KILL>";
