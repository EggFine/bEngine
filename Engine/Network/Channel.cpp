#include "Network/Channel.hpp"
#include <cerrno>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <vector>
#include <utility>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <ifaddrs.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace be::net {
namespace {
using Clock = std::chrono::steady_clock;

#ifdef _WIN32
using Socket = SOCKET;
using Length = int;
constexpr Socket invalid = INVALID_SOCKET;
struct Network {
    WSADATA data{};
    bool ready = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    ~Network() {
        if (ready) WSACleanup();
    }
};
bool blocked() {
    return WSAGetLastError() == WSAEWOULDBLOCK;
}
void closeSocket(Socket s) {
    closesocket(s);
}
bool asyncSocket(Socket s) {
    u_long one = 1;
    return !ioctlsocket(s, FIONBIO, &one);
}
constexpr int flags = 0;
#else
using Socket = int;
using Length = socklen_t;
constexpr Socket invalid = -1;
struct Network {
    bool ready = true;
};
bool blocked() {
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS || errno == EINTR;
}
void closeSocket(Socket s) {
    close(s);
}
bool asyncSocket(Socket s) {
    return fcntl(s, F_SETFL, O_NONBLOCK) != -1;
}
#ifdef MSG_NOSIGNAL
constexpr int flags = MSG_NOSIGNAL;
#else
constexpr int flags = 0;
#endif
#endif
bool ready() {
    static const Network network;
    return network.ready;
}

// A short write or a single decoded frame only advances the cursor. Reclaim
// a prefix on append once it is at least as large as the bytes left to move.
class ByteQueue {
    std::string bytes_;
    size_t head_{};
public:
    size_t size() const { return bytes_.size() - head_; }
    const char* data() const { return bytes_.data() + head_; }
    void append(std::string_view bytes) {
        if (head_ && head_ >= size()) {
            bytes_.erase(0, head_);
            head_ = 0;
        }
        bytes_.append(bytes);
    }
    void consume(size_t n) {
        head_ += n;
        if (head_ == bytes_.size()) {
            bytes_.clear();
            head_ = 0;
        }
    }
};
} // namespace
struct Channel::Impl {
    size_t maxPayload, limit;
    unsigned short port{};
    explicit Impl(size_t capacity) : maxPayload(capacity), limit(capacity) {}
    Socket fd = invalid;
    ByteQueue input, output;
    bool connecting{}, dead{};
    Clock::time_point last = Clock::now();
    ~Impl() {
        if (fd != invalid) closeSocket(fd);
    }
    bool setup(Socket s) {
        fd = s;
        if (s == invalid || !asyncSocket(s)) return false;
#ifndef _WIN32
        if (s >= FD_SETSIZE) return false;
#endif
        const int on = 1;
#ifdef SO_NOSIGPIPE
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
        return true;
    }
    void push(std::string_view data) {
        if (data.empty() || data.size() > maxPayload || output.size() + data.size() + 4 > (maxPayload + 4) * 3) {
            dead = true;
            return;
        }
        const uint32_t n = htonl(uint32_t(data.size()));
        output.append({reinterpret_cast<const char*>(&n), 4});
        output.append(data);
    }
    void flush() {
        if (connecting || !output.size() || dead) return;
        const int n = int(::send(fd, output.data(), int(output.size()), flags));
        if (n > 0)
            output.consume(size_t(n));
        else if (!n || !blocked())
            dead = true;
    }
    void pump(std::chrono::seconds timeout) {
        const auto now = Clock::now();
        if (now - last > timeout) {
            dead = true;
            return;
        }
        if (connecting) {
            fd_set good, bad;
            FD_ZERO(&good);
            FD_ZERO(&bad);
            FD_SET(fd, &good);
            FD_SET(fd, &bad);
            timeval tv{};
            if (select(int(fd + 1), nullptr, &good, &bad, &tv) <= 0) return;
            int code = 0;
            Length len = sizeof(code);
            if (FD_ISSET(fd, &bad) ||
                getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &len) || code) {
                dead = true;
                return;
            }
            connecting = false;
        }
        flush();
        char bytes[16384];
        for (int k = 0; k < 12; ++k) {
            const int n = int(recv(fd, bytes, sizeof(bytes), 0));
            if (n <= 0) {
                if (!n || !blocked()) dead = true;
                break;
            }
            input.append({bytes, size_t(n)});
            if (input.size() > std::max<size_t>(8192, limit * 3 + 12)) {
                dead = true;
                break;
            }
        }
    }
    std::optional<std::string> pop() {
        if (input.size() < 4) return {};
        uint32_t net;
        std::memcpy(&net, input.data(), 4);
        const size_t length = ntohl(net);
        if (!length || length > limit) {
            dead = true;
            return {};
        }
        if (input.size() < 4 + length) return {};
        std::string msg(input.data() + 4, length);
        input.consume(length + 4);
        last = Clock::now();
        return msg;
    }
};
namespace {
std::string ipText(sockaddr* address) {
    if (!address || address->sa_family != AF_INET) return {};
    auto* ip = reinterpret_cast<sockaddr_in*>(address);
    uint32_t a = ntohl(ip->sin_addr.s_addr);
    if (a >> 24 != 10 && a >> 20 != 0xac1 && a >> 16 != 0xc0a8) return {};
    char buffer[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &ip->sin_addr, buffer, sizeof(buffer))) return {};
    return buffer;
}
} // namespace

std::string localAddress() {
    if (!ready()) return {};
    std::string found;
    auto accept = [&](sockaddr* addr) {
        const auto ip = ipText(addr);
        if (!ip.empty() && (found.empty() || ip.starts_with("192.168."))) found = ip;
    };
#ifdef _WIN32
    ULONG size = 16384;
    std::vector<unsigned char> storage(size);
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto* first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        const auto err = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, first, &size);
        if (err == ERROR_BUFFER_OVERFLOW) {
            storage.resize(size);
            continue;
        }
        if (!err)
            for (auto* a = first; a; a = a->Next)
                if (a->OperStatus == IfOperStatusUp && a->FirstGatewayAddress)
                    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) accept(u->Address.lpSockaddr);
        break;
    }
#else
    ifaddrs* addresses = nullptr;
    if (!getifaddrs(&addresses)) {
        for (auto* a = addresses; a; a = a->ifa_next) accept(a->ifa_addr);
        freeifaddrs(addresses);
    }
#endif
    return found;
}

Channel::Channel(size_t bytes) : impl_(std::make_unique<Impl>(std::clamp<size_t>(bytes, 1, 16 * 1024 * 1024))) {}
Channel::~Channel() = default;
Channel::Channel(Channel&&) noexcept = default;
Channel& Channel::operator=(Channel&&) noexcept = default;
bool Channel::listen(unsigned short port, int backlog, bool local) {
    if (!ready() || impl_->fd != invalid) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(local ? INADDR_LOOPBACK : INADDR_ANY);
    Length len = sizeof(addr);
    if (!impl_->setup(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) ||
        bind(impl_->fd, reinterpret_cast<sockaddr*>(&addr), len) || ::listen(impl_->fd, backlog) ||
        getsockname(impl_->fd, reinterpret_cast<sockaddr*>(&addr), &len)) {
        close();
        return false;
    }
    impl_->port = ntohs(addr.sin_port);
    impl_->dead = false;
    return true;
}
unsigned short Channel::port() const {
    return impl_->port;
}
std::unique_ptr<Channel> Channel::accept() {
    if (closed()) return {};
    auto fd = ::accept(impl_->fd, nullptr, nullptr);
    if (fd == invalid) return {};
    auto peer = std::make_unique<Channel>(impl_->maxPayload);
    if (!peer->impl_->setup(fd)) return {};
    return peer;
}
bool Channel::connect(const std::string& ip, unsigned short port) {
    if (!ready() || impl_->fd != invalid || !port) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) return false;
    if (!impl_->setup(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP))) {
        close();
        return false;
    }
    if (::connect(impl_->fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (!blocked()) {
            close();
            return false;
        }
        impl_->connecting = true;
    }
    impl_->last = Clock::now();
    impl_->dead = false;
    impl_->port = port;
    return true;
}
void Channel::poll(size_t incomingLimit, std::chrono::seconds timeout) {
    if (closed()) return;
    impl_->limit = std::min(incomingLimit, impl_->maxPayload);
    impl_->pump(timeout);
}
void Channel::send(std::string_view bytes) {
    if (!closed()) impl_->push(bytes);
}
void Channel::flush() {
    if (!closed()) impl_->flush();
}
std::optional<std::string> Channel::receive() {
    return impl_->pop();
}
bool Channel::closed() const {
    return impl_->fd == invalid || impl_->dead;
}
void Channel::close() {
    impl_ = std::make_unique<Impl>(impl_->maxPayload);
}

struct Beacon::Impl {
    Socket fd = invalid;
    ~Impl() {
        if (fd != invalid) closeSocket(fd);
    }
    bool open() {
        if (!ready()) return false;
        if (fd != invalid) return true;
        fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (fd == invalid) return false;
        if (asyncSocket(fd)) return true;
        closeSocket(fd);
        fd = invalid;
        return false;
    }
};
Beacon::Beacon() : impl_(std::make_unique<Impl>()) {}
Beacon::~Beacon() = default;
bool Beacon::listen(unsigned short port) {
    if (!impl_->open()) return false;
    const int on = 1;
    setsockopt(impl_->fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof(on));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    return !bind(impl_->fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
}
bool Beacon::announce(unsigned short port, std::string_view payload, bool local) {
    if (!port || payload.empty() || payload.size() > 512 || !impl_->open()) return false;
    const int on = 1;
    setsockopt(impl_->fd, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof(on));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(local ? INADDR_LOOPBACK : INADDR_BROADCAST);
    return int(sendto(impl_->fd, payload.data(), int(payload.size()), flags, reinterpret_cast<sockaddr*>(&addr),
                      sizeof(addr))) == int(payload.size());
}
std::optional<Announcement> Beacon::receive() {
    if (impl_->fd == invalid) return {};
    sockaddr_in source{};
    Length n = sizeof(source);
    char data[513]{}, address[INET_ADDRSTRLEN]{};
    const int count = int(recvfrom(impl_->fd, data, sizeof(data), 0, reinterpret_cast<sockaddr*>(&source), &n));
    if (count < 1 || count > 512 || !inet_ntop(AF_INET, &source.sin_addr, address, sizeof(address))) return {};
    return Announcement{address, std::string(data, size_t(count))};
}
} // namespace be::net
