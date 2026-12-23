#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tcp
{
enum class Status
{
    Done,
    Partial,
    NotReady,
    Disconnected,
    Error
};

class IpAddress
{
  public:
    static const IpAddress AnyV4, AnyV6, LocalHostV4, LocalHostV6;
    static std::optional<IpAddress> fromString(std::string_view text);
    std::string toString() const;
    bool isV6() const { return v6; }
    bool isV4() const { return !v6; }
    const auto& toBytes() const { return bytes; }
    bool operator==(const IpAddress&) const = default;

  private:
    IpAddress(bool ipv6, std::array<std::uint8_t, 16> data) : v6(ipv6), bytes(data) {}
    bool v6;
    std::array<std::uint8_t, 16> bytes;
};

// A single owner moves with the connection from listener to pending to player.
class Socket
{
  public:
    Socket() = default;
    ~Socket() { close(); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;
    void close();
    bool setBlocking(bool enabled);

  protected:
    static constexpr std::uintptr_t invalid = ~std::uintptr_t{};
    std::uintptr_t handle = invalid;
};

class TcpSocket final : public Socket
{
    friend class TcpListener;

  public:
    void disconnect() { close(); }
    Status send(const void*, std::size_t, std::size_t& sent);
    Status receive(void*, std::size_t, std::size_t& received);
    std::optional<IpAddress> getRemoteAddress() const;
    Status connect(const IpAddress&, std::uint16_t, std::chrono::milliseconds timeout);
    bool waitReadable(std::chrono::milliseconds timeout) const;
};

class TcpListener final : public Socket
{
  public:
    Status listen(std::uint16_t port, const IpAddress&);
    Status accept(TcpSocket&);
    std::uint16_t getLocalPort() const;
};
} // namespace tcp
