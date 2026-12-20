#include "connection.hpp"

#include <coronet/coronet.hpp>

#include <utility>

namespace redis {

Connection::Connection(coronet::tcp_socket socket)
    : socket_(std::move(socket)) {}

void Connection::enqueue(std::string_view data) {
    if (closed_ || data.empty()) {
        return;
    }
    outbox_.append(data);
    if (!writing_) {
        writing_ = true;
        coronet::co_spawn(write_loop(shared_from_this()));
    }
}

coronet::task<> Connection::write_loop(std::shared_ptr<Connection> self) {
    while (!self->outbox_.empty()) {
        std::string chunk;
        chunk.swap(self->outbox_);
        std::size_t offset = 0;
        while (offset < chunk.size()) {
            const int sent = co_await self->socket_.send(
                {chunk.data() + offset, chunk.size() - offset});
            if (sent <= 0) {
                self->closed_ = true;
                self->writing_ = false;
                co_return;
            }
            offset += static_cast<std::size_t>(sent);
        }
    }
    self->writing_ = false;
}

}  // namespace redis
