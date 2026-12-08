#pragma once

// BBR paces from its own rate estimate, so the throughput claim holds only
// when the root qdisc paces as well.  That is why only fq and fq_codel count
// as compatible.
//
// Nothing here installs a qdisc.  ensure_fq_active reads the live one and
// reports whether it matches.  allow_auto_config only selects which error
// comes back, and the fq parameters are declared values that nothing applies.

#include <crucible/cntp/CongestionControl.h>
#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <fixy/os/Fd.h>
#include <fixy/os/Socket.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible::cntp {

enum class Qdisc : std::uint8_t {
    Fq = 0,
    FqCodel = 1,
    Pfifo = 2,
    Mq = 3,
    Noqueue = 4,
    Other = 5,
};

enum class PacingError : std::uint8_t {
    InvalidInterfaceName,
    InvalidPacingRate,
    NetlinkOpenFailed,
    NetlinkSendFailed,
    NetlinkReceiveFailed,
    InterfaceNotFound,
    QdiscKindMissing,
    FqRequired,
    AutoConfigDeferred,
    SetSockOptFailed,
};

[[nodiscard]] ::fixy::TextView qdisc_name(Qdisc qdisc) noexcept;

using PositivePacingRate = ::fixy::Positive<std::uint64_t>;
using PositiveFqParam = ::fixy::Positive<std::uint32_t>;

// The name of a network interface.  from() checks each character and is
// the one writer.  The name holds at most max_bytes - 1 characters, so a
// kernel field of IFNAMSIZ bytes has room for the zero after the name.
// The name is not "." and not "..", and it holds no '/', so a path that
// puts the name after a directory stays in that directory.
//
// The class is not an aggregate, so no caller sets the characters or the
// count without from().
class NicInterfaceName {
public:
    // IFNAMSIZ of the kernel: the characters of a name and its zero.
    static constexpr std::size_t max_bytes = 16;

    // A default-constructed name is empty, which reads as "no interface
    // selected".
    constexpr NicInterfaceName() noexcept = default;

    // The characters of the name.  The view borrows this name, so a view of
    // a temporary name is refused.
    [[nodiscard]] constexpr ::fixy::TextView view() const& noexcept { return characters_.c_text().view(); }
    ::fixy::TextView view() const&& =
        delete("a view of a temporary NicInterfaceName points into an object that the full expression ends");

    // The characters of the name as a part of a path (join_path of
    // foundation/os/PathText.h): a bound of max_bytes - 1 and no zero.
    [[nodiscard]] constexpr ::foundation::os::PathText<max_bytes - 1> const& path_part() const& noexcept {
        return characters_;
    }
    ::foundation::os::PathText<max_bytes - 1> const& path_part() const&& =
        delete("a part of a temporary NicInterfaceName points into an object that the full expression ends");

    // A Result<NicInterfaceName, PacingError>.  The type of a Result needs a
    // complete name, so the definition stands after the class.
    [[nodiscard]] static constexpr auto from(::fixy::TextView name) noexcept;

private:
    ::foundation::os::PathText<max_bytes - 1> characters_{};
};

// A name of max_bytes characters or more does not fit, and append() refuses
// it with one compare.  Then each character takes one check.
constexpr auto NicInterfaceName::from(::fixy::TextView name) noexcept {
    using Admitted = ::fixy::Result<NicInterfaceName, PacingError>;
    NicInterfaceName out{};
    bool const is_dot_name = name == "." || name == "..";
    if (name.size() == 0 || is_dot_name || out.characters_.append(name).is_err()) {
        return Admitted{::fixy::err(PacingError::InvalidInterfaceName)};
    }
    for (char const character : name) {
        bool const is_name_character = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
                                    || (character >= '0' && character <= '9') || character == '_' || character == '-'
                                    || character == '.' || character == ':';
        if (!is_name_character) {
            return Admitted{::fixy::err(PacingError::InvalidInterfaceName)};
        }
    }
    return Admitted{out};
}

namespace detail {

// The directory of the network interfaces in sysfs, after the first "/".
inline constexpr ::fixy::TextLiteral sysfs_net_root{"sys/class/net/"};

// The most characters of a path under the directory of an interface.
inline constexpr std::size_t interface_leaf_bytes = 32;

using InterfacePath = ::foundation::os::AbsolutePathText<1 + sysfs_net_root.size() + (NicInterfaceName::max_bytes - 1)
                                                         + 1 + interface_leaf_bytes>;

// The path of the file leaf under the sysfs directory of iface.  The name
// is not "." or ".." and holds no '/', so the path stays in the directory
// of the interface.  The types of the parts bound them, so the path holds
// each part.
[[nodiscard]] constexpr InterfacePath interface_path_of(NicInterfaceName const& iface,
                                                        ::fixy::TextLiteral<interface_leaf_bytes> leaf) noexcept {
    return ::foundation::os::join_absolute_path<InterfacePath::capacity>(sysfs_net_root, iface.path_part(),
                                                                         ::fixy::TextLiteral{"/"}, leaf);
}

// The index of the interface iface, from the file ifindex of its sysfs
// directory.  An interface that has no such file gives InterfaceNotFound.
// The file door takes the tags io and block of the context of the caller.
[[nodiscard]] ::fixy::Result<std::int32_t, PacingError> read_interface_index(::foundation::effects::cap::IO io,
                                                                             ::foundation::effects::cap::Block block,
                                                                             NicInterfaceName iface) noexcept;

}  // namespace detail

struct FqConfig {
    PositiveFqParam max_quantum = ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{8192}>();
    PositiveFqParam flow_limit = ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{100}>();
    PositiveFqParam low_rate_threshold_kbps = ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{50}>();
};

struct QdiscConfig {
    NicInterfaceName interface{};
    Qdisc required = Qdisc::Fq;
    FqConfig fq{};
    bool allow_auto_config = false;
};

namespace detail {

class QdiscDoor;

// The key of the tag of a declared qdisc config.  It has no public
// constructor, no copy and no move, and its one friend is the door of the
// mint of a config.  So only that door writes it, as a prvalue at the keyed
// retag.
class QdiscKey {
    constexpr QdiscKey() noexcept = default;
    friend class QdiscDoor;

public:
    QdiscKey(QdiscKey const&) = delete("only the door of the mint of a config writes the key, at the retag");
    QdiscKey(QdiscKey&&) = delete("only the door of the mint of a config writes the key, at the retag");
    QdiscKey& operator=(QdiscKey const&) = delete("a key holds no value to assign");
    QdiscKey& operator=(QdiscKey&&) = delete("a key holds no value to assign");
    ~QdiscKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of a config that mint_bbr_qdisc_config checked: a keyed tag
// (fixy/Tagged.h), earned from the source tag of a qdisc config.  Only the
// door of that mint writes its key, so no other file tags a config with a
// qdisc that BBR cannot pace.
struct Pacing {
    using retag_key = detail::QdiscKey;
    using earned_from = ::fixy::tags::source::QdiscConfig;
};

}  // namespace declared

using DeclaredQdiscConfig = ::fixy::Tagged<QdiscConfig, declared::Pacing>;

template <Qdisc Q>
concept BbrCompatibleQdisc = Q == Qdisc::Fq || Q == Qdisc::FqCodel;

[[nodiscard]] constexpr ::fixy::Result<PositivePacingRate, PacingError>
admit_pacing_rate(std::uint64_t bytes_per_second) noexcept {
    if (bytes_per_second == 0) {
        return ::fixy::err(PacingError::InvalidPacingRate);
    }
    return ::fixy::mint_refined<::fixy::positive>(bytes_per_second);
}

template <Qdisc Required>
    requires BbrCompatibleQdisc<Required>
[[nodiscard]] constexpr DeclaredQdiscConfig mint_bbr_qdisc_config(NicInterfaceName iface, FqConfig fq = {},
                                                                  bool allow_auto_config = false) noexcept;

namespace detail {

// The door of the mint of a qdisc config: the one class that writes the key
// of declared::Pacing.  Its one member is private, and the mint is its
// friend.  O(1): the retag moves the config.
class QdiscDoor {
    [[nodiscard]] static constexpr DeclaredQdiscConfig declare_(QdiscConfig config) noexcept {
        return ::fixy::retag<declared::Pacing>(::fixy::mint_tagged<::fixy::tags::source::QdiscConfig>(config),
                                               QdiscKey{});
    }

    template <Qdisc Required>
        requires BbrCompatibleQdisc<Required>
    friend constexpr DeclaredQdiscConfig crucible::cntp::mint_bbr_qdisc_config(NicInterfaceName iface, FqConfig fq,
                                                                               bool allow_auto_config) noexcept;
};

}  // namespace detail

template <Qdisc Required>
    requires BbrCompatibleQdisc<Required>
[[nodiscard]] constexpr DeclaredQdiscConfig mint_bbr_qdisc_config(NicInterfaceName iface, FqConfig fq,
                                                                  bool allow_auto_config) noexcept {
    return detail::QdiscDoor::declare_(QdiscConfig{
        .interface = iface,
        .required = Required,
        .fq = fq,
        .allow_auto_config = allow_auto_config,
    });
}

[[nodiscard]] ::fixy::Result<Qdisc, PacingError> qdisc_from_kernel_name(::fixy::TextView name) noexcept;

[[nodiscard]] ::fixy::Result<Qdisc, PacingError> parse_tc_qdisc_show(::fixy::TextView text) noexcept;

namespace detail {

// The records of the qdisc dump.  Each one has the bytes of a struct of
// the netlink headers of the kernel, and Pacing.cpp checks each size and
// each constant below against those headers.

// The header of each netlink message (struct nlmsghdr).
struct NetlinkHeader final {
    std::uint32_t length = 0;
    std::uint16_t type = 0;
    std::uint16_t flags = 0;
    std::uint32_t sequence = 0;
    std::uint32_t port = 0;
};

// The traffic control message after the header of a qdisc message (struct
// tcmsg).  The family zero is AF_UNSPEC.
struct TrafficControlMessage final {
    std::uint8_t family = 0;
    std::uint8_t pad_byte = 0;
    std::uint16_t pad_word = 0;
    std::int32_t interface_index = 0;
    std::uint32_t handle = 0;
    std::uint32_t parent = 0;
    std::uint32_t info = 0;
};

// The header of a route attribute (struct rtattr).
struct RouteAttribute final {
    std::uint16_t length = 0;
    std::uint16_t type = 0;
};

// The dump request of the queueing disciplines of each interface.
struct QdiscDumpRequest final {
    NetlinkHeader header{};
    TrafficControlMessage message{};
};

inline constexpr std::uint16_t netlink_error = 2;  // NLMSG_ERROR
inline constexpr std::uint16_t netlink_done = 3;  // NLMSG_DONE
inline constexpr std::uint16_t route_new_qdisc = 36;  // RTM_NEWQDISC
inline constexpr std::uint16_t route_get_qdisc = 38;  // RTM_GETQDISC
inline constexpr std::uint16_t netlink_dump_request = 0x0301;  // NLM_F_REQUEST | NLM_F_DUMP
inline constexpr std::uint16_t qdisc_kind_attribute = 1;  // TCA_KIND
inline constexpr std::uint32_t root_parent = 0xFFFFFFFFU;  // TC_H_ROOT

// The sequence number of the dump request.  The scan reads only the
// replies that carry it.
inline constexpr std::uint32_t qdisc_dump_sequence = 1;

// The bytes of one receive of the dump reply.
inline constexpr std::size_t qdisc_reply_bytes = 16 * 1024;

// The answer of one part of the dump reply: the root qdisc of the interface
// of interface_index, or the error that ends the dump.  No value means that
// the part holds no answer, and the next part follows.
[[nodiscard]] ::fixy::Option<::fixy::Result<Qdisc, PacingError>>
scan_qdisc_reply(::fixy::View<std::byte const> part, std::int32_t interface_index) noexcept;

}  // namespace detail

// The query opens a netlink socket through the socket door, which counts
// the socket family as IO and Block, so only a context that carries both
// may ask which qdisc is live.  No call of the door waits: the kernel
// queues each part of the dump before the call that asks for it returns,
// and a socket with no reply gives NetlinkReceiveFailed.
template <::foundation::effects::IsExecCtx Ctx>
    requires ::fixy::net::CtxFitsSocketMint<Ctx, ::fixy::net::socket_kind::NetlinkRoute>
[[nodiscard]] ::fixy::Result<Qdisc, PacingError> query_active_qdisc(Ctx const& ctx, NicInterfaceName iface) noexcept {
    CRUCIBLE_TRY(interface_index,
                 detail::read_interface_index(
                     ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                     ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx), iface));
    using NetlinkSocket = ::fixy::net::SocketHandle<::fixy::net::socket_kind::NetlinkRoute>;
    const NetlinkSocket socket = ::fixy::net::mint_socket<::fixy::net::socket_kind::NetlinkRoute>(ctx).match(
        [](::fixy::Linear<NetlinkSocket> opened) -> NetlinkSocket { return std::move(opened).consume(); },
        [](::foundation::os::Errno) -> NetlinkSocket { return NetlinkSocket{}; });
    if (!socket.is_open()) {
        return ::fixy::err(PacingError::NetlinkOpenFailed);
    }
    const auto nl = socket.ref();

    // The bind asks the kernel for a unique port.  With no bind, the kernel
    // takes the port from the process id, so two threads share it and can
    // read the replies of each other.
    CRUCIBLE_TRY(_, ::fixy::net::bind_netlink(ctx, nl).map_err(
                        [](::foundation::os::Errno) noexcept { return PacingError::NetlinkOpenFailed; }));

    detail::QdiscDumpRequest const request{
        .header =
            {
                .length = sizeof(detail::QdiscDumpRequest),
                .type = detail::route_get_qdisc,
                .flags = detail::netlink_dump_request,
                .sequence = detail::qdisc_dump_sequence,
                .port = 0,
            },
        .message = {},
    };
    if (::fixy::net::send_bytes(ctx, nl, ::fixy::bytes(request)).value_or(0) != sizeof(request)) {
        return ::fixy::err(PacingError::NetlinkSendFailed);
    }

    // The scan reads the part that each receive filled, in the frame of the
    // reply.  A failed receive and an empty part end the dump.
    using Answer = ::fixy::Result<Qdisc, PacingError>;
    auto reply = ::fixy::mint_keyed(::fixy::fixed_array_owner<std::byte, detail::qdisc_reply_bytes>);
    for (;;) {
        ::fixy::Option<Answer> const answer =
            reply.with_mut([&ctx, nl, interface_index](auto run) noexcept -> ::fixy::Option<Answer> {
                auto const received = ::fixy::net::receive_bytes(ctx, nl, std::move(run));
                return received.match(
                    [interface_index](auto const& part) noexcept -> ::fixy::Option<Answer> {
                        if (part.size() == 0) {
                            return ::fixy::some(Answer{::fixy::err(PacingError::NetlinkReceiveFailed)});
                        }
                        return detail::scan_qdisc_reply(part.view(), interface_index);
                    },
                    [](::foundation::os::Errno) noexcept -> ::fixy::Option<Answer> {
                        return ::fixy::some(Answer{::fixy::err(PacingError::NetlinkReceiveFailed)});
                    });
            });
        for (Answer const& found : answer)
            return found;
    }
}

template <::foundation::effects::IsExecCtx Ctx>
    requires ::fixy::net::CtxFitsSocketMint<Ctx, ::fixy::net::socket_kind::NetlinkRoute>
[[nodiscard]] ::fixy::Result<::fixy::Unit, PacingError> ensure_fq_active(Ctx const& ctx,
                                                                         DeclaredQdiscConfig config) noexcept {
    auto const& raw = config.value();
    CRUCIBLE_TRY(active, query_active_qdisc(ctx, raw.interface));
    if (active == Qdisc::Fq || active == Qdisc::FqCodel) {
        return ::fixy::Unit{};
    }
    if (raw.allow_auto_config) {
        return ::fixy::err(PacingError::AutoConfigDeferred);
    }
    return ::fixy::err(PacingError::FqRequired);
}

// The rate is a socket option (SO_MAX_PACING_RATE), so the call takes a
// context that admits the socket option row.
template <::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsSocketOption<Ctx>
[[nodiscard]] ::fixy::Result<::fixy::Unit, PacingError>
set_socket_pacing_rate(Ctx const& ctx, SocketFd fd, PositivePacingRate bytes_per_second) noexcept {
    return ::fixy::net::set_max_pacing_rate(ctx, fd, ::fixy::net::PacingRate{bytes_per_second.value()})
        .map_err([](::foundation::os::Errno) noexcept { return PacingError::SetSockOptFailed; });
}

}  // namespace crucible::cntp
