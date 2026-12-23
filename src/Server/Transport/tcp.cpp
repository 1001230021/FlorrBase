#include "tcp.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace tcp
{
namespace
{
#ifdef _WIN32
using Native = SOCKET;
using Length = int;
bool Ready()
{
    struct Runtime
    {
        WSADATA data{};
        bool ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        ~Runtime()
        {
            if (ok) WSACleanup();
        }
    };
    static Runtime runtime;
    return runtime.ok;
}
Status Failure()
{
    switch (WSAGetLastError())
    {
    case WSAEWOULDBLOCK:
    case WSAEINPROGRESS:
    case WSAEINTR:
        return Status::NotReady;
    case WSAECONNRESET:
    case WSAECONNABORTED:
    case WSAETIMEDOUT:
    case WSAESHUTDOWN:
        return Status::Disconnected;
    default:
        return Status::Error;
    }
}
#else
using Native = int;
using Length = socklen_t;
bool Ready() { return true; }
Status Failure()
{
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR) return Status::NotReady;
    if (errno == ECONNRESET || errno == ECONNABORTED || errno == EPIPE || errno == ETIMEDOUT)
        return Status::Disconnected;
    return Status::Error;
}
#endif
Native Fd(std::uintptr_t handle) { return static_cast<Native>(handle); }

bool Wait(Native fd, short events, std::chrono::milliseconds timeout)
{
    const int ms = static_cast<int>(std::clamp<std::int64_t>(timeout.count(), 0, INT_MAX));
#ifdef _WIN32
    WSAPOLLFD item{ fd, events, 0 };
    const int ready = WSAPoll(&item, 1, ms);
#else
    pollfd item{ fd, events, 0 };
    const int ready = poll(&item, 1, ms);
#endif
    // A FIN may appear only as POLLHUP on WinSock. recv must still observe EOF.
    return ready > 0 && ((item.revents & events) || (events == POLLIN && (item.revents & (POLLHUP | POLLERR))));
}
struct Endpoint
{
    sockaddr_storage storage{};
    Length length;
    sockaddr* address() { return reinterpret_cast<sockaddr*>(&storage); }
    Endpoint(const IpAddress& ip, std::uint16_t port)
    {
        if (ip.isV6())
        {
            auto& a = *reinterpret_cast<sockaddr_in6*>(&storage);
            a.sin6_family = AF_INET6;
            a.sin6_port = htons(port);
            std::memcpy(&a.sin6_addr, ip.toBytes().data(), 16);
            length = sizeof(a);
        } else
        {
            auto& a = *reinterpret_cast<sockaddr_in*>(&storage);
            a.sin_family = AF_INET;
            a.sin_port = htons(port);
            std::memcpy(&a.sin_addr, ip.toBytes().data(), 4);
            length = sizeof(a);
        }
    }
};
bool Enable(Native fd, int level, int option)
{
    const int one = 1;
    return setsockopt(fd, level, option, reinterpret_cast<const char*>(&one), sizeof(one)) == 0;
}
} // namespace
const IpAddress IpAddress::AnyV4(false, {});
const IpAddress IpAddress::AnyV6(true, {});
const IpAddress IpAddress::LocalHostV4(false, { 127, 0, 0, 1 });
const IpAddress IpAddress::LocalHostV6(true, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 });

std::optional<IpAddress> IpAddress::fromString(std::string_view text)
{
    if (text.empty() || text.size() >= INET6_ADDRSTRLEN || text.find('\0') != text.npos) return {};
    char buffer[INET6_ADDRSTRLEN]{};
    std::memcpy(buffer, text.data(), text.size());
    IpAddress result(text.find(':') != text.npos, {});
    if (inet_pton(result.v6 ? AF_INET6 : AF_INET, buffer, result.bytes.data()) != 1) return {};
    return result;
}
std::string IpAddress::toString() const
{
    char buffer[INET6_ADDRSTRLEN]{};
    return inet_ntop(v6 ? AF_INET6 : AF_INET, bytes.data(), buffer, sizeof(buffer)) ? buffer : "";
}

Socket::Socket(Socket&& other) noexcept : handle(std::exchange(other.handle, invalid)) {}
Socket& Socket::operator=(Socket&& other) noexcept
{
    if (this != &other)
    {
        close();
        handle = std::exchange(other.handle, invalid);
    }
    return *this;
}
void Socket::close()
{
    if (handle == invalid) return;
#ifdef _WIN32
    closesocket(Fd(handle));
#else
    ::close(Fd(handle));
#endif
    handle = invalid;
}
bool Socket::setBlocking(bool enabled)
{
    if (handle == invalid) return false;
#ifdef _WIN32
    u_long mode = enabled ? 0 : 1;
    if (ioctlsocket(Fd(handle), FIONBIO, &mode) == 0) return true;
#else
    const int flags = fcntl(Fd(handle), F_GETFL);
    if (flags >= 0 && fcntl(Fd(handle), F_SETFL, enabled ? flags & ~O_NONBLOCK : flags | O_NONBLOCK) == 0) return true;
#endif
    close(); // Never leave a blocking socket in the simulation loop.
    return false;
}

Status TcpListener::listen(std::uint16_t port, const IpAddress& ip)
{
    close();
    if (!Ready()) return Status::Error;
    Endpoint ep(ip, port);
    handle = ::socket(ep.storage.ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (handle == invalid) return Status::Error;
    const auto fd = Fd(handle);
#ifndef _WIN32
    Enable(fd, SOL_SOCKET, SO_REUSEADDR);
#endif
    if ((ip.isV6() && !Enable(fd, IPPROTO_IPV6, IPV6_V6ONLY)) || ::bind(fd, ep.address(), ep.length) != 0 ||
        ::listen(fd, SOMAXCONN) != 0)
    {
        close();
        return Status::Error;
    }
    return Status::Done;
}
std::uint16_t TcpListener::getLocalPort() const
{
    sockaddr_storage storage{};
    Length len = sizeof(storage);
    if (getsockname(Fd(handle), reinterpret_cast<sockaddr*>(&storage), &len)) return 0;
    return ntohs(storage.ss_family == AF_INET6 ? reinterpret_cast<sockaddr_in6*>(&storage)->sin6_port
                                               : reinterpret_cast<sockaddr_in*>(&storage)->sin_port);
}
Status TcpListener::accept(TcpSocket& out)
{
    const auto fd = ::accept(Fd(handle), nullptr, nullptr);
    if (fd == static_cast<Native>(invalid)) return Failure();
    out.close();
    out.handle = fd;
    if (!Enable(fd, IPPROTO_TCP, TCP_NODELAY))
    {
        out.close();
        return Status::Error;
    }
    return Status::Done;
}
Status TcpSocket::connect(const IpAddress& ip, std::uint16_t port, std::chrono::milliseconds timeout)
{
    close();
    if (!Ready()) return Status::Error;
    Endpoint ep(ip, port);
    handle = ::socket(ep.storage.ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (!setBlocking(false)) return Status::Error;
    const auto fd = Fd(handle);
    int error = 0;
    Length length = sizeof(error);
    if ((::connect(fd, ep.address(), ep.length) != 0 &&
         (Failure() != Status::NotReady || !Wait(fd, POLLOUT, timeout) ||
          getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) || error)) ||
        !Enable(fd, IPPROTO_TCP, TCP_NODELAY) || !setBlocking(true))
    {
        close();
        return Status::Error;
    }
    return Status::Done;
}
bool TcpSocket::waitReadable(std::chrono::milliseconds timeout) const
{
    return handle != invalid && Wait(Fd(handle), POLLIN, timeout);
}
std::optional<IpAddress> TcpSocket::getRemoteAddress() const
{
    sockaddr_storage storage{};
    Length len = sizeof(storage);
    if (getpeername(Fd(handle), reinterpret_cast<sockaddr*>(&storage), &len)) return {};
    const void* addr = storage.ss_family == AF_INET6
                           ? static_cast<void*>(&reinterpret_cast<sockaddr_in6*>(&storage)->sin6_addr)
                           : static_cast<void*>(&reinterpret_cast<sockaddr_in*>(&storage)->sin_addr);
    char buffer[INET6_ADDRSTRLEN]{};
    if (!inet_ntop(storage.ss_family, addr, buffer, sizeof(buffer))) return {};
    return IpAddress::fromString(buffer);
}
Status TcpSocket::send(const void* data, std::size_t size, std::size_t& sent)
{
    sent = 0;
    if (!data || !size || handle == invalid) return Status::Error;
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    const auto n = ::send(Fd(handle), static_cast<const char*>(data),
                          static_cast<int>(std::min<std::size_t>(size, INT_MAX)), flags);
    if (n < 0) return Failure();
    if (!n) return Status::Disconnected;
    sent = static_cast<std::size_t>(n);
    return sent == size ? Status::Done : Status::Partial;
}
Status TcpSocket::receive(void* data, std::size_t size, std::size_t& received)
{
    received = 0;
    if (!data || !size || handle == invalid) return Status::Error;
    const auto n =
        ::recv(Fd(handle), static_cast<char*>(data), static_cast<int>(std::min<std::size_t>(size, INT_MAX)), 0);
    if (n < 0) return Failure();
    if (!n) return Status::Disconnected;
    received = static_cast<std::size_t>(n);
    return Status::Done;
}
} // namespace tcp
