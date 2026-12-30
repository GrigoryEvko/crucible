// The compile-time checks of fixy/os/Socket.h.

#include <fixy/os/Socket.h>
#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/LendTable.h>
#include <foundation/core/Record.h>
#include <foundation/core/Scalar.h>

#include <linux/net_tstamp.h>
#include <linux/netlink.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <sys/socket.h>

#include <cstddef>
#include <ctime>

namespace fixy::net::detail::socket_surface_invariants {

static_assert(socket_triple_of(^^socket_kind::NetlinkRoute).domain == AF_NETLINK);
static_assert(socket_triple_of(^^socket_kind::NetlinkRoute).type == SOCK_RAW);
static_assert(socket_triple_of(^^socket_kind::NetlinkRoute).protocol == NETLINK_ROUTE);
static_assert(socket_triple_of(^^socket_kind::TcpStream).domain == AF_INET);
static_assert(socket_triple_of(^^socket_kind::TcpStream).type == SOCK_STREAM);
static_assert(socket_triple_of(^^socket_kind::UnixStream).domain == AF_UNIX);
static_assert(socket_triple_of(^^socket_kind::UnixStream).type == SOCK_STREAM);
static_assert(socket_triple_of(^^socket_kind::UnixStream).protocol == 0);

struct NotASocketKind final {};
static_assert(MappedSocketKind<socket_kind::NetlinkRoute>);
static_assert(!MappedSocketKind<NotASocketKind>, "a kind with no row must have no triple.");
static_assert(!MappedSocketKind<void>);
static_assert(!MappedSocketKind<const socket_kind::NetlinkRoute>, "a kind with a cv-qualifier is another type.");

// The row that the catalog gives to socket, stated here as a pin.
static_assert(std::is_same_v<socket_row_t, eff::Row<eff::Effect::IO, eff::Effect::Block>>);

using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;

static_assert(CtxFitsSocketMint<IoBlockCtx, socket_kind::NetlinkRoute>);
static_assert(!CtxFitsSocketMint<IoOnlyCtx, socket_kind::NetlinkRoute>,
              "a context without Block must not open a socket: the catalog puts socket in a family that can park.");
static_assert(!CtxFitsSocketMint<IoBlockCtx, NotASocketKind>, "a kind with no triple must be refused.");
static_assert(!std::is_default_constructible_v<SocketDoor> && !std::is_copy_constructible_v<SocketDoor>
                  && !std::is_move_constructible_v<SocketDoor>,
              "No object of the socket door exists.  Its private members are the only calls to socket(2) and "
              "socketpair(2).");

// The pair: only a kind of the local domain, and the row of socketpair, which
// is the row of socket.
static_assert(std::is_same_v<socket_pair_row_t, eff::Row<eff::Effect::IO, eff::Effect::Block>>);
static_assert(PairedSocketKind<socket_kind::UnixStream>);
static_assert(!PairedSocketKind<socket_kind::TcpStream> && !PairedSocketKind<socket_kind::NetlinkRoute>,
              "the kernel gives a pair only of the local domain.");
static_assert(!PairedSocketKind<NotASocketKind>);
static_assert(CtxFitsSocketPairMint<IoBlockCtx, socket_kind::UnixStream>);
static_assert(!CtxFitsSocketPairMint<IoOnlyCtx, socket_kind::UnixStream>,
              "a context without Block must not open a pair: the catalog puts socketpair in a family that can park.");
static_assert(!CtxFitsSocketPairMint<IoBlockCtx, socket_kind::TcpStream>);

// The shape of each socket kind (fixy/os/Handle.h): a netlink socket keeps one
// message for each call, and the two other kinds are streams.
static_assert(::fixy::os::detail::is_message_socket_(^^::fixy::os::kind::Socket<socket_kind::NetlinkRoute>));
static_assert(::fixy::os::StreamSocketKind<::fixy::os::kind::Socket<socket_kind::TcpStream>>
              && ::fixy::os::StreamSocketKind<::fixy::os::kind::Socket<socket_kind::UnixStream>>);
static_assert(::fixy::os::DuplicatesWith<::fixy::os::kind::Socket<socket_kind::NetlinkRoute>, socket_rights>
              && !::fixy::os::DuplicatesWith<::fixy::os::kind::Socket<socket_kind::TcpStream>, socket_rights>);
static_assert(sizeof(detail::SocketPairNumbers) == 2 * sizeof(int), "socketpair writes two ints");

// The halves of a stream (with_stream_halves).  A half is one number with the
// rights of one direction.  It is linear, it owes a consume, and it stays on its
// thread.  Its transit holds no borrow, so each door of a thread takes it.
using UnixKind = ::fixy::os::kind::Socket<socket_kind::UnixStream>;
using NetlinkKind = ::fixy::os::kind::Socket<socket_kind::NetlinkRoute>;
using PinBrand = ::foundation::brand::DefaultBrand;
using ReadHalf = StreamReadHalf<UnixKind, socket_rights, PinBrand>;
using WriteHalf = StreamWriteHalf<UnixKind, socket_rights, PinBrand>;
using ReadTransit = ::fixy::os::HandleInTransit<UnixKind, socket_rights, stream_read_part<PinBrand>>;
using WriteTransit = ::fixy::os::HandleInTransit<UnixKind, socket_rights, stream_write_part<PinBrand>>;
static_assert(ReadHalf::rights == (::fixy::os::RightSet::read | ::fixy::os::RightSet::ioctl_socket)
                  && WriteHalf::rights == (::fixy::os::RightSet::write | ::fixy::os::RightSet::ioctl_socket),
              "each half holds one direction, and the two keep the control calls");
static_assert(sizeof(ReadHalf) == sizeof(int), "a read half is its number");
// A write half also holds the process in which it began.  The 8 bytes, with 4 of padding, buy this: the end of its copy in
// a child of a fork leaves the stream of the parent open.
static_assert(sizeof(WriteHalf) == 2 * sizeof(::foundation::os::OwnerProcess),
              "a write half is its number and its process");
static_assert(::foundation::linear::is_linear_v<ReadHalf> && ::foundation::linear::owes_consume_at_end(^^ReadHalf)
                  && ::foundation::linear::is_linear_v<WriteHalf>
                  && ::foundation::linear::owes_consume_at_end(^^WriteHalf),
              "a half ends at its door or at the end of its frame, and no drop door ends it");
static_assert(!::foundation::transfer::Sendable<ReadHalf> && !::foundation::transfer::SendableOwned<ReadHalf>
                  && !::foundation::transfer::Sendable<WriteHalf> && !::foundation::transfer::SendableOwned<WriteHalf>,
              "a half stays on its thread, and its transit moves it");
static_assert(::foundation::transfer::SendableOwned<ReadTransit> && ::foundation::transfer::SendableOwned<WriteTransit>,
              "the transit of a half holds no borrow");
static_assert(std::is_same_v<decltype(std::declval<ReadHalf&&>().depart()), ReadTransit>
              && std::is_same_v<decltype(std::declval<ReadTransit&&>().arrive()), ReadHalf>
              && std::is_same_v<decltype(std::declval<WriteTransit&&>().arrive()), WriteHalf>);
static_assert(!std::is_constructible_v<ReadHalf, int> && !std::is_constructible_v<WriteHalf, int>,
              "a half comes only from the door of the frame and from its transit");
static_assert(!std::is_copy_constructible_v<ReadHalf> && !std::is_move_assignable_v<WriteHalf>);
static_assert(std::is_empty_v<StreamReadEnded<PinBrand>> && std::is_empty_v<StreamWriteEnded<PinBrand>>
                  && !std::is_default_constructible_v<StreamReadEnded<PinBrand>>
                  && !std::is_default_constructible_v<StreamWriteEnded<PinBrand>>,
              "a token of an end comes only from the door that ends the half");
static_assert(
    std::is_same_v<decltype(std::declval<ReadHalf&&>().close()), StreamReadEnded<PinBrand>>
    && std::is_same_v<decltype(std::declval<WriteHalf&&>().shut_down_and_close()), StreamWriteEnded<PinBrand>>);

// The rows of the two halves in the lend table of the base (the words of
// foundation/core/LendTable.h, and the table in its check file).
//   gives out                      ref
//   doors that end, move or free   none (close, shut_down_and_close and depart
//                                  take an rvalue, and no half assigns)
//   mark                           none
//   step                           flow_kind
//   rule                           agrees
template <class Half>
concept GivesARef = requires(Half const& half) { half.ref(); };
template <class Half>
concept EndsFromAnLvalue = requires(Half& half) { half.close(); } || requires(Half& half) {
    half.shut_down_and_close();
} || requires(Half& half) { half.depart(); };
static_assert(!::foundation::core::GivesBorrowOut<ReadHalf> && GivesARef<ReadHalf> && !EndsFromAnLvalue<ReadHalf>);
static_assert(!::foundation::core::GivesBorrowOut<WriteHalf> && GivesARef<WriteHalf> && !EndsFromAnLvalue<WriteHalf>);
static_assert(::foundation::core::holds_row<ReadHalf>(::foundation::core::LendClass::gives_out,
                                                      ::foundation::core::StorageMark::bare,
                                                      ::foundation::core::LendStep::flow_kind,
                                                      ::foundation::core::LendRule::agrees));
static_assert(::foundation::core::holds_row<WriteHalf>(::foundation::core::LendClass::gives_out,
                                                       ::foundation::core::StorageMark::bare,
                                                       ::foundation::core::LendStep::flow_kind,
                                                       ::foundation::core::LendRule::agrees));
static_assert(!::foundation::core::holds_row<WriteHalf>(::foundation::core::LendClass::gives_out,
                                                        ::foundation::core::StorageMark::bare,
                                                        ::foundation::core::LendStep::run_time_guard,
                                                        ::foundation::core::LendRule::agrees));

// The gate of a split: a stream socket with its two directions, and a context
// that admits a call that can wait.
static_assert(CtxFitsStreamHalves<IoBlockCtx, UnixKind, socket_rights>);
static_assert(!CtxFitsStreamHalves<IoOnlyCtx, UnixKind, socket_rights>, "the duplicate of the split can wait");
static_assert(!CtxFitsStreamHalves<IoBlockCtx, NetlinkKind, socket_rights>, "a message socket has no stream to divide");
static_assert(!CtxFitsStreamHalves<IoBlockCtx, UnixKind, ReadHalf::rights>, "a split needs the two directions");

// The shape of the Record of a body: two parts of the brand of the frame, and
// at most one value that names no brand of the frame and is no linear value.
struct OtherBrand final {};
static_assert(
    detail::is_halves_back_<::foundation::core::Record<ReadHalf, WriteHalf>, UnixKind, socket_rights, PinBrand>());
static_assert(detail::is_halves_back_<
              ::foundation::core::Record<StreamReadEnded<PinBrand>, StreamWriteEnded<PinBrand>, std::uint32_t>,
              UnixKind, socket_rights, PinBrand>());
static_assert(
    !detail::is_halves_back_<::foundation::core::Record<ReadHalf, WriteHalf>, UnixKind, socket_rights, OtherBrand>(),
    "a part of another frame does not fit");
static_assert(
    !detail::is_halves_back_<::foundation::core::Record<WriteHalf, ReadHalf>, UnixKind, socket_rights, PinBrand>(),
    "the read part comes first");
static_assert(!detail::is_halves_back_<::foundation::core::Record<ReadHalf, WriteHalf, StreamReadEnded<PinBrand>>,
                                       UnixKind, socket_rights, PinBrand>(),
              "the value names no brand of the frame");
static_assert(!detail::is_halves_back_<::foundation::core::Record<ReadHalf, WriteHalf, ReadTransit>, UnixKind,
                                       socket_rights, PinBrand>(),
              "the value is no linear value");
static_assert(!detail::is_halves_back_<ReadHalf, UnixKind, socket_rights, PinBrand>(),
              "the body gives back a Record of the two parts");

// The foreign socket: a ref by value of one int and the generation of its
// number, which no number converts to, and which the doors take beside the
// borrow of a Handle.
using TcpForeign = ForeignSocketRef<socket_kind::TcpStream, socket_rights>;
using NetlinkForeign = ForeignSocketRef<socket_kind::NetlinkRoute, socket_rights>;
using TcpBorrow = SocketRef<socket_kind::TcpStream, socket_rights>;
static_assert(sizeof(TcpForeign) == sizeof(int) + sizeof(std::uint32_t)
              && std::is_trivially_copy_constructible_v<TcpForeign>);
static_assert(!std::is_constructible_v<TcpForeign, int, std::uint32_t>,
              "a number and a generation become a ref only through a door.");
static_assert(!std::is_trivially_copyable_v<TcpForeign>, "std::bit_cast must not build a ref from a number.");
static_assert(!std::is_constructible_v<TcpForeign, int>, "a number becomes a ref only through a door.");
static_assert(!std::is_constructible_v<TcpForeign, NonNegative<int>>, "a number becomes a ref only through a door.");
static_assert(!std::is_constructible_v<TcpForeign, NetlinkForeign>, "a ref keeps the kind of its socket.");
static_assert(!::foundation::transfer::Sendable<TcpForeign> && !::foundation::transfer::Shareable<TcpForeign>
                  && !::foundation::transfer::SendableBeside<TcpForeign>
                  && !::foundation::transfer::SendableOwned<TcpForeign>,
              "a ref of a socket stays on its thread, so no door of a second thread acts on its number");
static_assert(!TcpForeign{}.is_open() && TcpForeign{}.abi_descriptor() == -1);
static_assert(std::is_same_v<TcpForeign::kind_type, TcpBorrow::kind_type> && TcpForeign::rights == socket_rights);
static_assert(std::is_same_v<decltype(TcpForeign{}.restrict<::fixy::os::RightSet::read>()),
                             ForeignSocketRef<socket_kind::TcpStream, ::fixy::os::RightSet::read>>);
static_assert(SocketBorrow<TcpForeign> && SocketBorrow<TcpBorrow> && SocketBorrow<NetlinkForeign>);
static_assert(!SocketBorrow<int> && !SocketBorrow<NonNegative<int>>);
static_assert(!SocketBorrow<::fixy::os::HandleRef<::fixy::os::kind::File, ::fixy::os::RightSet::read>>,
              "the borrow of a file is no socket.");
static_assert(TcpBorrowWith<TcpForeign, ::fixy::os::RightSet::ioctl_socket>
              && TcpBorrowWith<TcpBorrow, ::fixy::os::RightSet::ioctl_socket>);
static_assert(!TcpBorrowWith<NetlinkForeign, ::fixy::os::RightSet::ioctl_socket>, "a TCP option needs a TCP socket.");
static_assert(SocketBorrowWith<NetlinkForeign, ::fixy::os::RightSet::read>);
static_assert(!SocketBorrowWith<ForeignSocketRef<socket_kind::TcpStream, ::fixy::os::RightSet::read>,
                                ::fixy::os::RightSet::ioctl_socket>,
              "a ref with fewer rights reaches no door of the rights that it lacks.");

// The kernel words of fixy/os/SocketCalls.h are the words of the system
// headers.
static_assert(socket_level == SOL_SOCKET);
static_assert(address_family_unix == AF_UNIX && address_family_inet == AF_INET && address_family_netlink == AF_NETLINK);
static_assert(socket_type_stream == SOCK_STREAM && socket_type_raw == SOCK_RAW);
static_assert(netlink_route_protocol == NETLINK_ROUTE);
static_assert(max_pacing_rate_option == SO_MAX_PACING_RATE);
static_assert(no_wait_flag == MSG_DONTWAIT);
static_assert(sizeof(NetlinkAddress) == sizeof(::sockaddr_nl), "NetlinkAddress has the bytes of struct sockaddr_nl");
static_assert(offsetof(NetlinkAddress, family) == offsetof(::sockaddr_nl, nl_family)
              && offsetof(NetlinkAddress, port) == offsetof(::sockaddr_nl, nl_pid)
              && offsetof(NetlinkAddress, groups) == offsetof(::sockaddr_nl, nl_groups));
static_assert(send_no_signal_flag == MSG_NOSIGNAL);
static_assert(socket_close_on_exec_flag == SOCK_CLOEXEC);
static_assert(shut_down_write_direction == SHUT_WR);
static_assert(timestamping_option == SO_TIMESTAMPING && timestamping_option == SCM_TIMESTAMPING);
static_assert(receive_timestamping_flags
              == (SOF_TIMESTAMPING_RX_HARDWARE | SOF_TIMESTAMPING_RX_SOFTWARE | SOF_TIMESTAMPING_SOFTWARE
                  | SOF_TIMESTAMPING_RAW_HARDWARE | SOF_TIMESTAMPING_OPT_CMSG | SOF_TIMESTAMPING_OPT_TSONLY));
static_assert(set_hardware_timestamping_request == SIOCSHWTSTAMP);
static_assert(hardware_transmit_on == HWTSTAMP_TX_ON && hardware_filter_all == HWTSTAMP_FILTER_ALL);
static_assert(interface_name_capacity == IFNAMSIZ && interface_name_bytes + 1 == IFNAMSIZ);

static_assert(sizeof(HardwareTimestampConfig) == sizeof(::hwtstamp_config));
static_assert(offsetof(HardwareTimestampConfig, flags) == offsetof(::hwtstamp_config, flags));
static_assert(offsetof(HardwareTimestampConfig, transmit) == offsetof(::hwtstamp_config, tx_type));
static_assert(offsetof(HardwareTimestampConfig, receive_filter) == offsetof(::hwtstamp_config, rx_filter));

static_assert(sizeof(InterfaceRequest) == sizeof(::ifreq));
static_assert(offsetof(InterfaceRequest, name) == offsetof(::ifreq, ifr_name));
static_assert(offsetof(InterfaceRequest, data) == offsetof(::ifreq, ifr_data));

static_assert(sizeof(IoVector) == sizeof(::iovec));
static_assert(offsetof(IoVector, base) == offsetof(::iovec, iov_base));
static_assert(offsetof(IoVector, length) == offsetof(::iovec, iov_len));

static_assert(sizeof(MessageHeader) == sizeof(::msghdr));
static_assert(offsetof(MessageHeader, name) == offsetof(::msghdr, msg_name));
static_assert(offsetof(MessageHeader, name_length) == offsetof(::msghdr, msg_namelen));
static_assert(offsetof(MessageHeader, vectors) == offsetof(::msghdr, msg_iov));
static_assert(offsetof(MessageHeader, vector_count) == offsetof(::msghdr, msg_iovlen));
static_assert(offsetof(MessageHeader, control) == offsetof(::msghdr, msg_control));
static_assert(offsetof(MessageHeader, control_length) == offsetof(::msghdr, msg_controllen));
static_assert(offsetof(MessageHeader, flags) == offsetof(::msghdr, msg_flags));

static_assert(sizeof(ControlHeader) == sizeof(::cmsghdr) && CMSG_LEN(0) == sizeof(ControlHeader));
static_assert(offsetof(ControlHeader, length) == offsetof(::cmsghdr, cmsg_len));
static_assert(offsetof(ControlHeader, level) == offsetof(::cmsghdr, cmsg_level));
static_assert(offsetof(ControlHeader, type) == offsetof(::cmsghdr, cmsg_type));
static_assert(CMSG_ALIGN(1) == control_alignment);

// The stamps of struct scm_timestamping are the struct timespec of the C
// library, and a 64-bit build gives it the layout of KernelTimespec.
static_assert(sizeof(::foundation::os::KernelTimespec) == sizeof(::timespec));
static_assert(offsetof(::foundation::os::KernelTimespec, seconds) == offsetof(::timespec, tv_sec));
static_assert(offsetof(::foundation::os::KernelTimespec, nanoseconds) == offsetof(::timespec, tv_nsec));
static_assert(timestamping_message_bytes == CMSG_LEN(3 * sizeof(::timespec)));

// The walk of the control data.  Each case is the bytes of control messages
// that a record of a header and its data gives.

// One message: its header and the three stamps of SCM_TIMESTAMPING.
struct OneMessage final {
    ControlHeader header{};
    ::foundation::os::KernelTimespec first{};
    ::foundation::os::KernelTimespec second{};
    ::foundation::os::KernelTimespec third{};
};

// A message of 20 bytes, padded to 24, and then a second message.
struct TwoMessages final {
    ControlHeader header{};
    std::uint32_t data = 0;
    std::uint32_t pad = 0;
    OneMessage next{};
};

// The walk over the first count bytes of record.  The bytes are a local
// array, because the build has -fno-delete-null-pointer-checks, and GCC then
// folds no compare of the address of a global with null.
template <class Record>
[[nodiscard]] consteval TimestampControl walk_of(Record record, std::size_t count = sizeof(Record)) noexcept {
    ::foundation::core::FixedArray<std::byte, sizeof(Record)> const bytes =
        ::foundation::core::bit_cast<::foundation::core::FixedArray<std::byte, sizeof(Record)>>(record);
    return read_timestamp_control_(bytes.view().window(0, count).expect("the count is at most the record"));
}

// The software stamp and the raw hardware stamp of the result, or -1 for a
// result with no stamps.
[[nodiscard]] consteval std::int64_t stamp_sum(TimestampControl control) noexcept {
    return static_cast<TimestampControl&&>(control).match(
        [](NoTimestampMessage) -> std::int64_t { return -1; }, [](ShortTimestampMessage) -> std::int64_t { return -1; },
        [](ReceiveStamps stamps) -> std::int64_t {
            std::int64_t const software = stamps.software.seconds * 1000 + stamps.software.nanoseconds * 100;
            return software + stamps.raw_hardware.seconds * 10 + stamps.raw_hardware.nanoseconds;
        });
}

inline constexpr OneMessage stamped{
    .header = {.length = timestamping_message_bytes, .level = socket_level, .type = timestamping_option},
    .first = {.seconds = 5, .nanoseconds = 6},
    .second = {.seconds = 0, .nanoseconds = 0},
    .third = {.seconds = 7, .nanoseconds = 8},
};

// A message of 20 bytes of a different type, and then the stamped message.
inline constexpr TwoMessages two_messages{
    .header = {.length = sizeof(ControlHeader) + 4, .level = socket_level, .type = timestamping_option - 1},
    .data = 0,
    .pad = 0,
    .next = stamped,
};

// The software stamp is index 0 and the raw hardware stamp is index 2.
static_assert(stamp_sum(walk_of(stamped)) == 5678);

// A message shorter than its three stamps is short.
static_assert(walk_of(OneMessage{
                          .header = {.length = timestamping_message_bytes - 8,
                                     .level = socket_level,
                                     .type = timestamping_option},
                      })
                  .is<ShortTimestampMessage>());

// A message of a different type or level is no stamp message.
static_assert(walk_of(OneMessage{
                          .header = {.length = timestamping_message_bytes,
                                     .level = socket_level,
                                     .type = timestamping_option - 1},
                      })
                  .is<NoTimestampMessage>());
static_assert(walk_of(OneMessage{
                          .header = {.length = timestamping_message_bytes,
                                     .level = socket_level + 1,
                                     .type = timestamping_option},
                      })
                  .is<NoTimestampMessage>());

// The walk steps over a message to its length rounded up to 8 bytes.
static_assert(stamp_sum(walk_of(two_messages)) == 5678);

// A step past the bytes ends the walk: the first message has 20 bytes, and
// its step of 24 bytes leaves the first 20 bytes.
static_assert(walk_of(two_messages, sizeof(ControlHeader) + 4).is<NoTimestampMessage>());

// A length below the header ends the walk, so a zero length does not loop.
static_assert(walk_of(TwoMessages{.next = stamped}).is<NoTimestampMessage>());

// A length past the bytes ends the walk.
static_assert(
    walk_of(OneMessage{
                .header = {.length = sizeof(OneMessage) + 1, .level = socket_level, .type = timestamping_option},
            })
        .is<NoTimestampMessage>());

// Control data with no room for a header holds no message.
static_assert(read_timestamp_control_(::foundation::core::View<std::byte const>{}).is<NoTimestampMessage>());
static_assert(walk_of(stamped, sizeof(ControlHeader) - 1).is<NoTimestampMessage>());

}  // namespace fixy::net::detail::socket_surface_invariants
