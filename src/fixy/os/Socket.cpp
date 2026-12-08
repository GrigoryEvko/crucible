// The socket door of fixy (fixy/os/SocketCalls.h): the open, the options, the
// bind, the send and the receive of a socket, and the stamps of a receive.  It
// issues the raw primitive of foundation/os/Syscall.h.  It is the one
// includer of <linux/tcp.h>, for the names of the TCP options.  It includes
// no header of the C library, because some declarations of the two kinds of
// header conflict.  The words and the records of the timestamp calls come
// from fixy/os/SocketCalls.h (the kernel words).  A call that a signal
// interrupts runs again.

#include <fixy/os/SocketCalls.h>

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Syscall.h>

#include <linux/tcp.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::net::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace sc = ::fixy::atom::syscall;

using UnitResult = core::Result<core::Unit, os::Errno>;
using CountResult = core::Result<std::size_t, os::Errno>;

// The level of the TCP options: the IANA protocol number of TCP, which
// IPPROTO_TCP and SOL_TCP name.  <linux/tcp.h> gives the names of the
// options and no level.  The test of the socket door sets and reads each
// option on a TCP socket of the kernel, so a wrong level fails it.
constexpr int kTcpLevel = 6;

// The count of bytes of a result of the kernel, or its error.
[[nodiscard]] CountResult count_of(core::Result<std::uint64_t, os::Errno> result) noexcept {
    return std::move(result).map([](std::uint64_t count) noexcept { return static_cast<std::size_t>(count); });
}

// The name of a TCP option in <linux/tcp.h>.
[[nodiscard]] constexpr int name_of(TcpOption option) noexcept {
    switch (option) {
        case TcpOption::congestion:
            return TCP_CONGESTION;
        case TcpOption::rto_min_us:
            return TCP_RTO_MIN_US;
        case TcpOption::info:
            return TCP_INFO;
        case TcpOption::congestion_info:
            return TCP_CC_INFO;
        default:
            return -1;
    }
}

}  // namespace

UnitResult set_tcp_option_(SocketKey<sc::SyscallId::setsockopt> key, os::OpenNumber socket, TcpOption option,
                           void const* value, std::uint32_t size) noexcept {
    return set_option_(key, socket, kTcpLevel, name_of(option), value, size);
}

CountResult read_tcp_option_(SocketKey<sc::SyscallId::getsockopt> key, os::OpenNumber number, TcpOption option,
                             void* value, std::uint32_t capacity) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    std::uint32_t length = capacity;
    return os::result_of_restarted([socket, option, value, &length] {
               return os::raw_syscall(call, socket, kTcpLevel, name_of(option), value,
                                      static_cast<void const*>(&length));
           })
        .map([&length](std::uint64_t) noexcept { return std::size_t{length}; });
}

UnitResult set_option_(SocketKey<sc::SyscallId::setsockopt> key, os::OpenNumber number, int level, int name,
                       void const* value, std::uint32_t size) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    return os::unit_of(os::result_of_restarted(
        [socket, level, name, value, size] { return os::raw_syscall(call, socket, level, name, value, size); }));
}

core::Result<int, os::Errno> open_socket_(SocketKey<sc::SyscallId::socket> key, int domain, int type,
                                          int protocol) noexcept {
    return os::result_of(os::raw_syscall(::fixy::granted_call(key), domain, type | socket_close_on_exec_flag, protocol))
        .map([](std::uint64_t descriptor) noexcept { return static_cast<int>(descriptor); });
}

UnitResult shut_down_writes_(SocketKey<sc::SyscallId::shutdown> key, os::OpenNumber number) noexcept {
    int const socket = number.raw();
    return os::unit_of(os::raw_syscall(::fixy::granted_call(key), socket, shut_down_write_direction));
}

core::Result<SocketPairNumbers, os::Errno> open_socket_pair_(SocketKey<sc::SyscallId::socketpair> key, int domain,
                                                             int type, int protocol) noexcept {
    SocketPairNumbers numbers{};
    return os::result_of(os::raw_syscall(::fixy::granted_call(key), domain, type | socket_close_on_exec_flag, protocol,
                                         static_cast<void const*>(&numbers)))
        .map([&numbers](std::uint64_t) noexcept { return numbers; });
}

UnitResult bind_address_(SocketKey<sc::SyscallId::bind> key, os::OpenNumber number, void const* address,
                         std::uint32_t size) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    return os::unit_of(
        os::result_of_restarted([socket, address, size] { return os::raw_syscall(call, socket, address, size); }));
}

CountResult send_with_flags_(SocketKey<sc::SyscallId::sendto> key, os::OpenNumber number, void const* first,
                             std::size_t count, int flags) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    return count_of(os::result_of_restarted([socket, first, count, flags] {
        return os::raw_syscall(call, socket, first, count, flags | send_no_signal_flag, 0, 0);
    }));
}

CountResult receive_with_flags_(SocketKey<sc::SyscallId::recvfrom> key, os::OpenNumber number, void* first,
                                std::size_t count, int flags) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    return count_of(os::result_of_restarted(
        [socket, first, count, flags] { return os::raw_syscall(call, socket, first, count, flags, 0, 0); }));
}

UnitResult set_hardware_timestamping_(SocketKey<sc::SyscallId::ioctl> key, os::OpenNumber number,
                                      core::TextView interface_name) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    if (interface_name.size() >= interface_name_capacity) {
        return core::err(os::Errno::enametoolong);
    }
    // Not const: the kernel writes the receive filter that it applies back
    // into this record (SIOCSHWTSTAMP in <linux/net_tstamp.h>).
    HardwareTimestampConfig config{
        .flags = 0,
        .transmit = hardware_transmit_on,
        .receive_filter = hardware_filter_all,
    };
    // The name fills the front of the name field, and the zero of the empty
    // field ends it.  The test above keeps that zero, and the copy gives the
    // same error for a name that does not fit.
    InterfaceRequest request{};
    CRUCIBLE_TRY(_, request.name.copy_window(0, core::detail::view_of_text_(interface_name))
                        .map_err([](core::LengthMismatch) noexcept { return os::Errno::enametoolong; }));
    request.data = os::Word{static_cast<void const*>(&config)}.bits();
    return os::unit_of(os::result_of_restarted([socket, &request] {
        return os::raw_syscall(call, socket, set_hardware_timestamping_request, static_cast<void const*>(&request));
    }));
}

core::Result<TimestampedCount, os::Errno> receive_with_timestamps_(SocketKey<sc::SyscallId::recvmsg> key,
                                                                   os::OpenNumber number, void* first,
                                                                   std::size_t count, int flags) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    int const socket = number.raw();
    // 256 bytes hold the SCM_TIMESTAMPING message and the other messages
    // that a receive can carry.  A cut message gives ShortTimestampMessage.
    core::FixedArray<std::byte, 256> control{};
    IoVector const vector{.base = os::Word{static_cast<void const*>(first)}.bits(), .length = count};
    MessageHeader message{
        .vectors = os::Word{static_cast<void const*>(&vector)}.bits(),
        .vector_count = 1,
        .control = os::Word{static_cast<void const*>(first_of_(core::detail::BaseLayerRead{}, control.view()))}.bits(),
        .control_length = control.size(),
    };
    CountResult taken = count_of(os::result_of_restarted([socket, &message, flags] {
        return os::raw_syscall(call, socket, static_cast<void const*>(&message), flags);
    }));
    // The kernel writes at most the control capacity, and prefix_up_to holds
    // that bound with one compare.
    return std::move(taken).map([&message, &control, count](std::size_t received) noexcept {
        return TimestampedCount{
            .count = core::min(received, count),
            .control =
                read_timestamp_control_(control.view().prefix_up_to(static_cast<std::size_t>(message.control_length))),
        };
    });
}

}  // namespace fixy::net::detail
