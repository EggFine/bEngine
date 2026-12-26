#pragma once
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace be::net {
// One owner, nonblocking TCP. Each message is prefixed by a big-endian
// uint32 byte count. The protocol and identity of a peer belong to the game.
class Channel {
  public:
    explicit Channel(size_t bytes = 1024 * 1024);
    ~Channel();
    Channel(Channel&&) noexcept;
    Channel& operator=(Channel&&) noexcept;
    bool listen(unsigned short port, int backlog = 12, bool local = false);
    [[nodiscard]] unsigned short port() const;
    std::unique_ptr<Channel> accept();
    bool connect(const std::string& ip, unsigned short port);
    void poll(size_t incomingLimit, std::chrono::seconds timeout);
    void send(std::string_view bytes);
    void flush();
    std::optional<std::string> receive();
    bool closed() const;
    void close();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::string localAddress();

struct Announcement {
    std::string address, message;
};
// IPv4 LAN announcements. The receiver only reads explicitly advertised games.
class Beacon {
  public:
    Beacon();
    ~Beacon();
    bool listen(unsigned short port);
    bool announce(unsigned short port, std::string_view payload, bool local = false);
    std::optional<Announcement> receive();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace be::net
