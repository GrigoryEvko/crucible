#pragma once

// A Connection<T> arrives already established.  Nothing here creates an RDMA
// queue pair, performs a TLS handshake or probes a peer for health.

#include <crucible/cntp/CongestionControl.h>
#include <crucible/cog/CogIdentity.h>
#include <fixy/Core.h>
#include <fixy/Qtt.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace crucible::cntp {

enum class TransportClass : std::uint8_t {
    RdmaRcQp = 0,
    RdmaUdQp = 1,
    MtlsTcp = 2,
    Tcp = 5,
};

enum class PoolError : std::uint8_t {
    InvalidRemoteCog,
    ClosedSocket,
    InvalidPoolSize,
    InvalidIdleTimeout,
    InvalidConnectionId,
    InvalidTransportClass,
    PoolFull,
    PoolEmpty,
    ConnectionAlreadyLeased,
    ConnectionNotLeased,
    ConnectionUnhealthy,
    RemoteQuarantined,
};

enum class PoolEventKind : std::uint8_t {
    Added,
    Leased,
    Returned,
    EvictedUnhealthy,
    EvictedIdle,
    DrainedQuarantined,
};

// The name of a transport class or of an error is the identifier of its
// enumerator.  An event kind reads in lower-case words joined by '_', as a
// log line spells it.
[[nodiscard]] constexpr ::fixy::TextView transport_class_name(TransportClass cls) noexcept {
    return ::foundation::core::enum_name_text(cls);
}

[[nodiscard]] constexpr ::fixy::TextView pool_error_name(PoolError error) noexcept {
    return ::foundation::core::enum_name_text(error);
}

[[nodiscard]] constexpr ::fixy::TextView pool_event_kind_name(PoolEventKind kind) noexcept {
    return ::foundation::core::enum_words_text<PoolEventKind, '_'>(kind);
}

template <TransportClass T>
concept PoolTransportClass = T == TransportClass::RdmaRcQp || T == TransportClass::RdmaUdQp
                          || T == TransportClass::MtlsTcp || T == TransportClass::Tcp;

using PositivePoolSize = ::fixy::Positive<std::uint16_t>;
using PositiveIdleTimeoutNs = ::fixy::Positive<std::uint64_t>;
using PositiveConnectionId = ::fixy::Positive<std::uint64_t>;

// A time of the clock of the caller of a pool, in nanoseconds.  A lease
// records it as the last use of its slot.
using PoolNanoseconds = ::fixy::Quantity<::fixy::unit::Nanosecond, std::uint64_t>;

struct PoolConfig {
    PositivePoolSize max_per_remote = ::fixy::mint_refined_constant<::fixy::positive, std::uint16_t{65535}>();
    PositiveIdleTimeoutNs max_idle_ns =
        ::fixy::mint_refined_constant<::fixy::positive, std::uint64_t{30000000000ull}>();
};

template <TransportClass T>
    requires PoolTransportClass<T>
class Connection;

template <TransportClass T>
using LinearConnection = ::fixy::Linear<Connection<T>>;

[[nodiscard]] constexpr bool is_valid_remote(cog::CogIdentity const& remote) noexcept { return !remote.uuid.is_zero(); }

template <TransportClass T>
    requires PoolTransportClass<T>
[[nodiscard]] constexpr ::fixy::Result<LinearConnection<T>, PoolError>
mint_connection(SocketFd socket, cog::CogIdentity const& remote, PositiveConnectionId connection_id) noexcept;

// The identity of one established connection: its socket, the Cog at the far
// end and the id its owner gave it.  The constructor is private and
// mint_connection is its only caller, so every connection holds an open
// socket and names a remote whose UUID is not zero.  The owner of the socket
// keeps it open while the connection lives (the foreign socket of
// fixy/os/Socket.h).  A copy of a connection is the same connection.
// Health is pool state, so it lives in the pool slot and not here.
template <TransportClass T>
    requires PoolTransportClass<T>
class Connection {
public:
    [[nodiscard]] constexpr SocketFd socket() const noexcept { return socket_; }
    [[nodiscard]] constexpr cog::Uuid remote_uuid() const noexcept { return remote_uuid_; }
    [[nodiscard]] constexpr PositiveConnectionId connection_id() const noexcept { return connection_id_; }

private:
    constexpr Connection(SocketFd socket, cog::Uuid remote_uuid, PositiveConnectionId connection_id) noexcept
        : socket_{socket}, remote_uuid_{remote_uuid}, connection_id_{connection_id} {}

    SocketFd socket_;
    cog::Uuid remote_uuid_;
    PositiveConnectionId connection_id_;

    template <TransportClass U>
        requires PoolTransportClass<U>
    friend constexpr ::fixy::Result<LinearConnection<U>, PoolError>
    mint_connection(SocketFd socket, cog::CogIdentity const& remote, PositiveConnectionId connection_id) noexcept;
};

template <TransportClass T>
    requires PoolTransportClass<T>
[[nodiscard]] constexpr ::fixy::Result<LinearConnection<T>, PoolError>
mint_connection(SocketFd socket, cog::CogIdentity const& remote, PositiveConnectionId connection_id) noexcept {
    if (!socket.is_open()) {
        return ::fixy::err(PoolError::ClosedSocket);
    }
    if (!is_valid_remote(remote)) {
        return ::fixy::err(PoolError::InvalidRemoteCog);
    }
    return ::fixy::mint_linear<Connection<T>>(Connection<T>{socket, remote.uuid, connection_id});
}

struct PoolEvent {
    PoolEventKind kind = PoolEventKind::Added;
    TransportClass transport = TransportClass::Tcp;
    cog::Uuid remote_uuid{};
    SocketFd socket{};
    std::uint64_t connection_id = 0;
    std::uint64_t sequence = 0;
};

template <TransportClass T, std::size_t MaxRemotes, std::size_t MaxPerRemote, std::size_t MaxEvents>
    requires PoolTransportClass<T>
class ConnectionPool;

namespace detail {

// The key of the tag of a declared pool event.  It has no public constructor,
// no copy and no move, and its one friend is the pool
// (crucible/cntp/ConnectionPoolRuntime.h), the one writer of its events.  So
// only a pool writes it, as a prvalue at the keyed retag of an event that it
// recorded.
class PoolEventKey {
    constexpr PoolEventKey() noexcept = default;
    template <TransportClass T, std::size_t MaxRemotes, std::size_t MaxPerRemote, std::size_t MaxEvents>
        requires PoolTransportClass<T>
    friend class crucible::cntp::ConnectionPool;

public:
    PoolEventKey(PoolEventKey const&) = delete("only a pool writes the key, at the retag of its own event");
    PoolEventKey(PoolEventKey&&) = delete("only a pool writes the key, at the retag of its own event");
    PoolEventKey& operator=(PoolEventKey const&) = delete("a key holds no value to assign");
    PoolEventKey& operator=(PoolEventKey&&) = delete("a key holds no value to assign");
    ~PoolEventKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of an event that a pool recorded: a keyed tag (fixy/Tagged.h),
// earned from the source tag of a pool.  Only a pool writes its key, so no
// other file tags a raw event as a lease audit record.
struct Pool {
    using retag_key = detail::PoolEventKey;
    using earned_from = ::fixy::tags::source::ConnectionPool;
};

}  // namespace declared

using DeclaredPoolEvent = ::fixy::Tagged<PoolEvent, declared::Pool>;

[[nodiscard]] constexpr ::fixy::Result<PositivePoolSize, PoolError> admit_pool_size(std::uint16_t size) noexcept {
    return ::fixy::admit_refined<::fixy::positive>(size, PoolError::InvalidPoolSize);
}

[[nodiscard]] constexpr ::fixy::Result<PositiveIdleTimeoutNs, PoolError>
admit_idle_timeout_ns(std::uint64_t ns) noexcept {
    return ::fixy::admit_refined<::fixy::positive>(ns, PoolError::InvalidIdleTimeout);
}

[[nodiscard]] constexpr ::fixy::Result<PositiveConnectionId, PoolError> admit_connection_id(std::uint64_t id) noexcept {
    return ::fixy::admit_refined<::fixy::positive>(id, PoolError::InvalidConnectionId);
}

}  // namespace crucible::cntp
