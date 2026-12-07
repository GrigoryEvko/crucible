#pragma once

// Applying a config sets socket options only: it mutates no sysctl, installs
// no qdisc and starts no collective runtime.  The ECN and credit-pacing fields
// are declared state for a caller to act on, not settings this header applies.

#include <crucible/cntp/CongestionControl.h>
#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Socket.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <type_traits>

namespace crucible::cntp {

enum class IncastError : std::uint8_t {
    InvalidCreditBytes,
    InvalidRtoMin,
    InvalidSenderCount,
    AlgorithmUnavailable,
    SetCcFailed,
    SetRtoMinFailed,
    UnsupportedRtoMinSockOpt,
    TooManyFlows,
    FlowNotStarted,
    CreditOverflow,
    // A poll result, not a timeout.  A blocking acquire would deadlock: the
    // sole credit consumer for a flow is also the thread that issues it.
    CreditUnavailable,
};

[[nodiscard]] ::fixy::TextView incast_error_name(IncastError error) noexcept;

using PositiveCreditBytes = ::fixy::Positive<std::uint32_t>;
using PositiveRtoMinUsec = ::fixy::Positive<std::uint32_t>;
using PositiveSenderCount = ::fixy::Positive<std::uint16_t>;

// The congestion control of a config is a checked choice, or no value, which
// keeps the algorithm of the kernel.  Only the mints of a choice make one,
// and their clause holds the link of each algorithm, so a config sets DCTCP
// only with the proof of a lossless fabric.
struct IncastConfig {
    ::fixy::Option<DeclaredCcChoice> congestion_control{};
    bool enable_ecn = true;
    PositiveRtoMinUsec rto_min_usec = ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{10000}>();
    bool enable_credit_pacing = false;
    PositiveCreditBytes initial_credit_bytes =
        ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{64 * 1024}>();
    PositiveSenderCount expected_senders = ::fixy::mint_refined_constant<::fixy::positive, std::uint16_t{1}>();
};

namespace detail {

class IncastDoor;

// The key of the tag of a declared config.  It has no public constructor, no
// copy and no move, and its one friend is the door of the two mints of a
// config.  So only that door writes it, as a prvalue at the keyed retag.
class IncastKey {
    constexpr IncastKey() noexcept = default;
    friend class IncastDoor;

public:
    IncastKey(IncastKey const&) = delete("only the door of the mints of a config writes the key, at the retag");
    IncastKey(IncastKey&&) = delete("only the door of the mints of a config writes the key, at the retag");
    IncastKey& operator=(IncastKey const&) = delete("a key holds no value to assign");
    IncastKey& operator=(IncastKey&&) = delete("a key holds no value to assign");
    ~IncastKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of a config that a mint of this header gave: a keyed tag
// (fixy/Tagged.h), earned from the source tag of an incast config.  Each field
// of a config is refined, so each config is valid, and the mint is the one
// named door of the declared type.
struct Incast {
    using retag_key = detail::IncastKey;
    using earned_from = ::fixy::tags::source::IncastConfig;
};

}  // namespace declared

using DeclaredIncastConfig = ::fixy::Tagged<IncastConfig, declared::Incast>;

[[nodiscard]] constexpr ::fixy::Result<PositiveCreditBytes, IncastError>
admit_credit_bytes(std::uint32_t bytes) noexcept {
    if (bytes == 0) {
        return ::fixy::err(IncastError::InvalidCreditBytes);
    }
    return ::fixy::mint_refined<::fixy::positive>(bytes);
}

[[nodiscard]] constexpr ::fixy::Result<PositiveRtoMinUsec, IncastError>
admit_rto_min_usec(std::uint32_t usec) noexcept {
    if (usec == 0) {
        return ::fixy::err(IncastError::InvalidRtoMin);
    }
    return ::fixy::mint_refined<::fixy::positive>(usec);
}

[[nodiscard]] constexpr ::fixy::Result<PositiveSenderCount, IncastError>
admit_sender_count(std::uint16_t senders) noexcept {
    if (senders == 0) {
        return ::fixy::err(IncastError::InvalidSenderCount);
    }
    return ::fixy::mint_refined<::fixy::positive>(senders);
}

// Each field of a config is checked, so the mint refuses no config.
[[nodiscard]] constexpr DeclaredIncastConfig mint_incast_config(IncastConfig config) noexcept;

template <LinkClass Link>
    requires CcCompatible<CcAlgorithm::Dctcp, Link>
[[nodiscard]] constexpr DeclaredIncastConfig mint_dctcp_incast_config(
    PositiveCreditBytes initial_credit = ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{64 * 1024}>(),
    PositiveRtoMinUsec rto_min = ::fixy::mint_refined_constant<::fixy::positive, std::uint32_t{10000}>(),
    PositiveSenderCount senders = ::fixy::mint_refined_constant<::fixy::positive, std::uint16_t{1}>()) noexcept;

namespace detail {

// The door of the two mints of a config: the one class that writes the key of
// declared::Incast.  Its one member is private, and the two mints are its
// friends.  O(1): the retag moves the config.
class IncastDoor {
    [[nodiscard]] static constexpr DeclaredIncastConfig declare_(IncastConfig config) noexcept {
        return ::fixy::retag<declared::Incast>(::fixy::mint_tagged<::fixy::tags::source::IncastConfig>(config),
                                               IncastKey{});
    }

    friend constexpr DeclaredIncastConfig crucible::cntp::mint_incast_config(IncastConfig config) noexcept;
    template <LinkClass Link>
        requires CcCompatible<CcAlgorithm::Dctcp, Link>
    friend constexpr DeclaredIncastConfig
    crucible::cntp::mint_dctcp_incast_config(PositiveCreditBytes initial_credit, PositiveRtoMinUsec rto_min,
                                             PositiveSenderCount senders) noexcept;
};

}  // namespace detail

[[nodiscard]] constexpr DeclaredIncastConfig mint_incast_config(IncastConfig config) noexcept {
    return detail::IncastDoor::declare_(config);
}

template <LinkClass Link>
    requires CcCompatible<CcAlgorithm::Dctcp, Link>
[[nodiscard]] constexpr DeclaredIncastConfig mint_dctcp_incast_config(PositiveCreditBytes initial_credit,
                                                                      PositiveRtoMinUsec rto_min,
                                                                      PositiveSenderCount senders) noexcept {
    return detail::IncastDoor::declare_(IncastConfig{
        .congestion_control = ::fixy::some(mint_cc_choice<CcAlgorithm::Dctcp, Link>()),
        .enable_ecn = true,
        .rto_min_usec = rto_min,
        .enable_credit_pacing = true,
        .initial_credit_bytes = initial_credit,
        .expected_senders = senders,
    });
}

// The minimum retransmit timeout is a socket option (TCP_RTO_MIN_US), so the
// call takes a context that admits the socket option row.  A kernel with no
// such option gives UnsupportedRtoMinSockOpt.
template <::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsSocketOption<Ctx>
[[nodiscard]] ::fixy::Result<::fixy::Unit, IncastError> set_socket_rto_min_usec(Ctx const& ctx, SocketFd fd,
                                                                                PositiveRtoMinUsec rto_min) noexcept {
    return ::fixy::net::set_tcp_rto_min(ctx, fd, ::fixy::net::RetransmitTimeout{rto_min.value()})
        .map_err([](::foundation::os::Errno error) noexcept {
            bool const is_unsupported = error == ::foundation::os::Errno::enoprotoopt;
            return is_unsupported ? IncastError::UnsupportedRtoMinSockOpt : IncastError::SetRtoMinFailed;
        });
}

// A config with a choice of congestion control first asks the kernel whether
// it has the algorithm.  That question is a read under /proc, so the context
// must carry what the fs door demands for it.  The config then sets socket
// options, so the context must also admit the socket option row.
template <class Ctx>
concept CtxFitsIncastApply = ::fixy::fs::CtxFitsFileMint<Ctx, ProcFileReadMode> && CtxFitsSocketOption<Ctx>;

namespace detail {

// The list of the kernel names no custom module by an algorithm of the
// catalog, so the socket option alone tells if the kernel has a custom one.
template <::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsIncastApply<Ctx>
[[nodiscard]] ::fixy::Result<::fixy::Unit, IncastError> set_congestion_control_(Ctx const& ctx, SocketFd fd,
                                                                                DeclaredCcChoice choice) noexcept {
    CcAlgorithm const algorithm = choice.value().algorithm;
    bool const is_known_absent = algorithm != CcAlgorithm::Custom && !kernel_supports(ctx, algorithm);
    if (is_known_absent) {
        return ::fixy::err(IncastError::AlgorithmUnavailable);
    }
    return set_cc_for_socket(ctx, fd, choice).map_err([](CcError) noexcept { return IncastError::SetCcFailed; });
}

}  // namespace detail

template <::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsIncastApply<Ctx>
[[nodiscard]] ::fixy::Result<::fixy::Unit, IncastError> apply_incast_config(Ctx const& ctx, SocketFd fd,
                                                                            DeclaredIncastConfig config) noexcept {
    auto const& raw = config.value();
    CRUCIBLE_TRY(_, raw.congestion_control.match(
                        [&](DeclaredCcChoice const& choice) noexcept {
                            return detail::set_congestion_control_(ctx, fd, choice);
                        },
                        []() noexcept { return ::fixy::Result<::fixy::Unit, IncastError>{::fixy::Unit{}}; }));
    return set_socket_rto_min_usec(ctx, fd, raw.rto_min_usec);
}

}  // namespace crucible::cntp
