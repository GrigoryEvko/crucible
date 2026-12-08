#pragma once

// The calls of the socket door src/fixy/os/Socket.cpp.  The door issues
// them with the raw primitive of foundation/os/Syscall.h, and this header
// includes no system header, so the door file holds only the Linux UAPI
// header <linux/tcp.h>.  fixy/os/Socket.h gives the gated calls over them.
//
// Each call takes the descriptor of a socket and gives the error of the
// kernel in its Result.  A call that a signal interrupts runs again.  A
// descriptor below zero gives EBADF and makes no system call.
//
// Kernel words
//   The socket calls need words and structs of <sys/socket.h>,
//   <linux/netlink.h>, <linux/net_tstamp.h>, <linux/sockios.h> and
//   <net/if.h>.  No door file and no door header includes them, so this
//   header gives each one as a word or as a plain record of a 64-bit build.
//   An address in a record is a word, as the primitive takes it.  The check
//   file of fixy/os/Socket.h compares each word, each size and each offset
//   with those headers.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>

#include <cstddef>
#include <cstdint>

namespace fixy::net {

// The TCP options of the socket door.  The door file maps each one to its
// name of <linux/tcp.h>: TCP_CONGESTION, TCP_RTO_MIN_US, TCP_INFO (the
// kernel struct tcp_info) and TCP_CC_INFO (the kernel union tcp_cc_info).
enum class TcpOption : std::uint8_t {
    congestion,
    rto_min_us,
    info,
    congestion_info,
};

// The control data of a receive holds no SCM_TIMESTAMPING message.
struct NoTimestampMessage final {};

// The control data holds an SCM_TIMESTAMPING message that is too short for
// its three stamps.  The kernel cuts a message short when the control buffer
// has no room for all of it.
struct ShortTimestampMessage final {};

// The stamps of an SCM_TIMESTAMPING message (struct scm_timestamping).  The
// kernel writes the software stamp at index 0 and the raw stamp of the
// hardware clock of the NIC at index 2.  Index 1 is zero since Linux 3.17,
// so it has no field.  A stamp that the kernel did not take is zero.
struct ReceiveStamps final {
    ::foundation::os::KernelTimespec software{};
    ::foundation::os::KernelTimespec raw_hardware{};
};

// What the control data of a receive tells about the time of the datagram.
using TimestampControl = ::foundation::core::OneOf<NoTimestampMessage, ShortTimestampMessage, ReceiveStamps>;

// One receive of receive_with_timestamps: the part of the buffer that the
// kernel wrote, and the stamps of the control data.  The payload borrows the
// buffer of the receive.  It is a View for a buffer that no frame lends, and
// the ViewMut of the frame, with its brand, for the run of a frame.
template <class Payload>
struct TimestampedReceive final {
    Payload payload{};
    TimestampControl control{NoTimestampMessage{}};
};

}  // namespace fixy::net

namespace fixy::net::detail {

// SOL_SOCKET: the level of the options of each socket.
inline constexpr int socket_level = 1;

// AF_UNIX, AF_INET and AF_NETLINK: the address families of the socket kinds of
// fixy/os/Socket.h.
inline constexpr int address_family_unix = 1;
inline constexpr int address_family_inet = 2;
inline constexpr int address_family_netlink = 16;

// SOCK_STREAM and SOCK_RAW: the types of the socket kinds.
inline constexpr int socket_type_stream = 1;
inline constexpr int socket_type_raw = 3;

// NETLINK_ROUTE: the protocol of a netlink socket to the routing subsystem.
inline constexpr int netlink_route_protocol = 0;

// SO_MAX_PACING_RATE of a 64-bit build: the option of the largest pacing rate
// of a socket.
inline constexpr int max_pacing_rate_option = 47;

// MSG_DONTWAIT: a send or a receive that does not wait.
inline constexpr int no_wait_flag = 0x40;

// MSG_NOSIGNAL: a send to a socket with no connection, or to a peer that
// closed, gives EPIPE and raises no SIGPIPE.  The send door adds it to the
// flags of each send, because the default action of SIGPIPE ends the process.
inline constexpr int send_no_signal_flag = 0x4000;

// SHUT_WR: the end of the write direction of a socket.  The peer of a stream
// socket reads the end of the stream after it.
inline constexpr int shut_down_write_direction = 1;

// SOCK_CLOEXEC: the descriptor of a socket closes at execve.  The open door
// adds it to the type of each socket, because a descriptor that survives
// execve leaks into each child process.
inline constexpr int socket_close_on_exec_flag = 02000000;

// SO_TIMESTAMPING of a 64-bit build.  The kernel gives the stamps in a
// control message of the same type (SCM_TIMESTAMPING).
inline constexpr int timestamping_option = 37;

// The SO_TIMESTAMPING flags of set_socket_timestamping:
// SOF_TIMESTAMPING_RX_HARDWARE, RX_SOFTWARE, SOFTWARE, RAW_HARDWARE,
// OPT_CMSG and OPT_TSONLY.
inline constexpr std::uint32_t receive_timestamping_flags =
    (1U << 2U) | (1U << 3U) | (1U << 4U) | (1U << 6U) | (1U << 10U) | (1U << 11U);

// SIOCSHWTSTAMP: the request that sets the hardware stamps of a NIC.
inline constexpr std::uint64_t set_hardware_timestamping_request = 0x89B0U;

// HWTSTAMP_TX_ON and HWTSTAMP_FILTER_ALL: a stamp of each sent packet and of
// each received packet.
inline constexpr std::int32_t hardware_transmit_on = 1;
inline constexpr std::int32_t hardware_filter_all = 1;

// IFNAMSIZ: the bytes of the name of a network interface, with its zero.
inline constexpr std::size_t interface_name_capacity = 16;

// The layout of struct hwtstamp_config.
struct HardwareTimestampConfig final {
    std::int32_t flags = 0;
    std::int32_t transmit = 0;
    std::int32_t receive_filter = 0;
};

// The layout of struct ifreq.  The union after the name is 24 bytes, the
// size of its largest member struct ifmap.  SIOCSHWTSTAMP reads the address
// of the config from the first word of the union (ifr_data).
struct InterfaceRequest final {
    ::foundation::core::FixedArray<char, interface_name_capacity> name{};
    std::uint64_t data = 0;
    std::uint64_t union_second_word = 0;
    std::uint64_t union_third_word = 0;
};

// The layout of struct iovec: the address and the count of one buffer.
struct IoVector final {
    std::uint64_t base = 0;
    std::uint64_t length = 0;
};

// The layout of struct msghdr.  The kernel writes the count of the control
// bytes into control_length and the flags of the receive into flags.
struct MessageHeader final {
    std::uint64_t name = 0;
    std::uint32_t name_length = 0;
    std::uint32_t pad_after_name_length = 0;
    std::uint64_t vectors = 0;
    std::uint64_t vector_count = 0;
    std::uint64_t control = 0;
    std::uint64_t control_length = 0;
    std::int32_t flags = 0;
    std::uint32_t pad_after_flags = 0;
};

// The layout of struct cmsghdr, the header of one control message.  The
// length counts the header and the data, and the next message starts at the
// length rounded up to control_alignment.
struct ControlHeader final {
    std::uint64_t length = 0;
    std::int32_t level = 0;
    std::int32_t type = 0;
};

inline constexpr std::size_t control_alignment = 8;

// The bytes of an SCM_TIMESTAMPING message with its three stamps
// (CMSG_LEN of struct scm_timestamping).
inline constexpr std::size_t timestamping_message_bytes =
    sizeof(ControlHeader) + 3 * sizeof(::foundation::os::KernelTimespec);

// The value of the bytes of bytes at offset, or no value when they do not
// fit.  decode refuses a Value that some bytes do not make.
template <class Value>
[[nodiscard]] constexpr ::foundation::core::Option<Value> decode_at_(::foundation::core::View<std::byte const> bytes,
                                                                     std::size_t offset) noexcept {
    using Decoded = ::foundation::core::Option<Value>;
    return bytes.template window<sizeof(Value)>(offset).match(
        [](::foundation::core::View<std::byte const, sizeof(Value)> window) -> Decoded {
            ::foundation::core::FixedArray<std::byte, sizeof(Value)> word{};
            word.copy_from(window);
            return ::foundation::core::decode<Value>(word);
        },
        []() -> Decoded { return ::foundation::core::none; });
}

// The software stamp and the raw hardware stamp of a timestamping message,
// whose three stamps start at offset stamps of control.  A stamp past the end
// of the bytes gives ShortTimestampMessage.
[[nodiscard]] constexpr TimestampControl read_stamps_(::foundation::core::View<std::byte const> control,
                                                      std::size_t stamps) noexcept {
    using Stamp = ::foundation::os::KernelTimespec;
    return decode_at_<Stamp>(control, stamps)
        .match(
            [control, stamps](Stamp software) noexcept -> TimestampControl {
                return decode_at_<Stamp>(control, stamps + 2 * sizeof(Stamp))
                    .match(
                        [software](Stamp raw) noexcept -> TimestampControl {
                            return ReceiveStamps{.software = software, .raw_hardware = raw};
                        },
                        []() noexcept -> TimestampControl { return ShortTimestampMessage{}; });
            },
            []() noexcept -> TimestampControl { return ShortTimestampMessage{}; });
}

// The stamps of the control data of one receive, the bytes that the kernel
// wrote.  The walk reads the messages in order, as CMSG_FIRSTHDR and
// CMSG_NXTHDR do, and the first SCM_TIMESTAMPING message gives the result.
// A header that gives less than its own size, or more than the bytes after
// it, ends the walk, so each step moves forward and stays in the bytes.  Each
// read of a header and of a stamp is an Option of the bytes, so the walk
// ends at the end of the bytes with no second test.  Complexity: linear in
// the count of the messages.
[[nodiscard]] constexpr TimestampControl
read_timestamp_control_(::foundation::core::View<std::byte const> control) noexcept {
    TimestampControl found{NoTimestampMessage{}};
    std::size_t offset = 0;
    bool is_walking = true;
    while (is_walking) {
        is_walking = decode_at_<ControlHeader>(control, offset)
                         .match(
                             [&found, &offset, control](ControlHeader header) noexcept -> bool {
                                 bool const is_inside =
                                     header.length >= sizeof(ControlHeader) && header.length <= control.size() - offset;
                                 if (!is_inside) return false;
                                 if (header.level == socket_level && header.type == timestamping_option) {
                                     if (header.length < timestamping_message_bytes) {
                                         found = ShortTimestampMessage{};
                                         return false;
                                     }
                                     found = read_stamps_(control, offset + sizeof(ControlHeader));
                                     return false;
                                 }
                                 return ::foundation::core::align_up(header.length, control_alignment)
                                     .match(
                                         [&offset, control](std::size_t step) noexcept -> bool {
                                             if (step > control.size() - offset) return false;
                                             offset += step;
                                             return true;
                                         },
                                         []() noexcept -> bool { return false; });
                             },
                             []() noexcept -> bool { return false; });
    }
    return found;
}

// The keys of the calls of the socket door (fixy/os/GrantKey.h).  Each door of
// fixy/os/Socket.h mints the keys of its calls from its context.
template <::fixy::atom::syscall::SyscallId Call>
using SocketKey = ::fixy::GrantKey<Call>;

// Opens a socket of domain, type and protocol with socket_close_on_exec_flag
// in its type, and gives its descriptor.  The kernel answers socket(2) at
// once, so the call does not wait.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_socket_(SocketKey<::fixy::atom::syscall::SyscallId::socket> key, int domain, int type, int protocol) noexcept;

// The two descriptors of a pair of connected sockets, in the order that
// socketpair(2) writes them.
struct SocketPairNumbers final {
    std::int32_t first = -1;
    std::int32_t second = -1;
};

// Opens a pair of connected sockets of domain, type and protocol with
// socket_close_on_exec_flag in its type, and gives their two descriptors.  The
// kernel answers socketpair(2) at once, so the call does not wait.
[[nodiscard]] ::foundation::core::Result<SocketPairNumbers, ::foundation::os::Errno>
open_socket_pair_(SocketKey<::fixy::atom::syscall::SyscallId::socketpair> key, int domain, int type,
                  int protocol) noexcept;

// Ends the write direction of socket (shutdown with SHUT_WR), so the peer
// reads the end of the stream.  The kernel answers at once.  A socket with no
// connection gives ENOTCONN.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
shut_down_writes_(SocketKey<::fixy::atom::syscall::SyscallId::shutdown> key,
                  ::foundation::os::OpenNumber socket) noexcept;

// Sets the TCP option option of socket to the size bytes at value.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_tcp_option_(SocketKey<::fixy::atom::syscall::SyscallId::setsockopt> key, ::foundation::os::OpenNumber socket,
                TcpOption option, void const* value, std::uint32_t size) noexcept;

// Reads the TCP option option of socket into the capacity bytes at value,
// and gives the count of the bytes that the kernel wrote.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_tcp_option_(SocketKey<::fixy::atom::syscall::SyscallId::getsockopt> key, ::foundation::os::OpenNumber socket,
                 TcpOption option, void* value, std::uint32_t capacity) noexcept;

// Sets the option name of level of socket to the size bytes at value.
// fixy/os/Socket.h gives level and name from the kernel words above.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_option_(SocketKey<::fixy::atom::syscall::SyscallId::setsockopt> key, ::foundation::os::OpenNumber socket, int level,
            int name, void const* value, std::uint32_t size) noexcept;

// Binds socket to the size bytes of the address at address.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
bind_address_(SocketKey<::fixy::atom::syscall::SyscallId::bind> key, ::foundation::os::OpenNumber socket,
              void const* address, std::uint32_t size) noexcept;

// Sends the count bytes at first with the given flags and send_no_signal_flag,
// and gives the count that the kernel took (sendto with no address).
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
send_with_flags_(SocketKey<::fixy::atom::syscall::SyscallId::sendto> key, ::foundation::os::OpenNumber socket,
                 void const* first, std::size_t count, int flags) noexcept;

// Receives at most count bytes at first with the given flags, and gives the
// count of the bytes (recvfrom with no address).
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
receive_with_flags_(SocketKey<::fixy::atom::syscall::SyscallId::recvfrom> key, ::foundation::os::OpenNumber socket,
                    void* first, std::size_t count, int flags) noexcept;

// Sets the hardware stamps of the NIC of the interface interface_name
// (SIOCSHWTSTAMP with HWTSTAMP_TX_ON and HWTSTAMP_FILTER_ALL).  A name of
// interface_name_capacity characters or more gives ENAMETOOLONG and makes no
// system call.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_hardware_timestamping_(SocketKey<::fixy::atom::syscall::SyscallId::ioctl> key, ::foundation::os::OpenNumber socket,
                           ::foundation::core::TextView interface_name) noexcept;

// One receive of receive_with_timestamps_: the count of the bytes that the
// kernel wrote at first, and the stamps of the control data.  The doors of
// fixy/os/Socket.h give the part of the buffer that the count names.
struct TimestampedCount final {
    std::size_t count = 0;
    TimestampControl control{NoTimestampMessage{}};
};

// Receives at most count bytes at first with the given flags, and reads the
// stamps of the control data (recvmsg with one buffer and no address).
[[nodiscard]] ::foundation::core::Result<TimestampedCount, ::foundation::os::Errno>
receive_with_timestamps_(SocketKey<::fixy::atom::syscall::SyscallId::recvmsg> key, ::foundation::os::OpenNumber socket,
                         void* first, std::size_t count, int flags) noexcept;

}  // namespace fixy::net::detail
