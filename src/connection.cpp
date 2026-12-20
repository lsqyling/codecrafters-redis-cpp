#include "connection.hpp"

#include <coronet/coronet.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <limits>
#include <utility>

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace redis {

namespace {

#if defined(_WIN32)
constexpr int kSendFlags = 0;
using NativeSocket = SOCKET;
#else
constexpr int kSendFlags = MSG_NOSIGNAL;
using NativeSocket = int;
#endif

long long send_some(coronet::platform::socket_handle_t handle, const char* data,
                    std::size_t length) {
    const auto socket = static_cast<NativeSocket>(handle);
    const int chunk = static_cast<int>(std::min<std::size_t>(
        length, static_cast<std::size_t>(std::numeric_limits<int>::max())));
    return static_cast<long long>(::send(socket, data, chunk, kSendFlags));
}

bool would_block() noexcept {
#if defined(_WIN32)
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

bool interrupted() noexcept {
#if defined(_WIN32)
    return WSAGetLastError() == WSAEINTR;
#else
    return errno == EINTR;
#endif
}

}  // namespace

Connection::Connection(coronet::tcp_socket socket)
    : socket_(std::move(socket)) {}

void Connection::enqueue(std::string_view data) {
    if (closed_ || data.empty()) {
        return;
    }
    outbox_.append(data);
    if (writing_) {
        return;
    }

    flush_now();
    if (!outbox_.empty() && !closed_) {
        writing_ = true;
        coronet::co_spawn(flush_loop(shared_from_this()));
    }
}

void Connection::flush_now() {
    while (outbox_offset_ < outbox_.size()) {
        const long long sent = send_some(
            socket_.native_handle(), outbox_.data() + outbox_offset_,
            outbox_.size() - outbox_offset_);
        if (sent > 0) {
            outbox_offset_ += static_cast<std::size_t>(sent);
            continue;
        }
        if (sent < 0 && interrupted()) {
            continue;
        }
        if (sent < 0 && would_block()) {
            return;
        }
        closed_ = true;
        outbox_.clear();
        outbox_offset_ = 0;
        return;
    }
    outbox_.clear();
    outbox_offset_ = 0;
}

coronet::task<> Connection::flush_loop(std::shared_ptr<Connection> self) {
    while (!self->closed_) {
        self->flush_now();
        if (self->outbox_.empty()) {
            break;
        }
        // The send buffer is full. Retry after a short delay; polling here is
        // cheaper (and safer) than registering a second operation on the fd.
        (void)co_await coronet::async::timeout(std::chrono::milliseconds(1));
    }
    self->writing_ = false;
}

}  // namespace redis
