#pragma once

#include <fixy/Bits.h>
#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <fixy/atoms/Os.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Socket.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Lift.h>
#include <foundation/effects/Row.h>
#include <foundation/os/File.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible::cntp {

enum class CcAlgorithm : std::uint16_t {
    Bbr3 = 1u << 0,
    Cubic = 1u << 1,
    Dctcp = 1u << 2,
    Reno = 1u << 3,
    Vegas = 1u << 4,
    Bbr2 = 1u << 5,
    Bbr1 = 1u << 6,
    Custom = 1u << 7,
};

enum class LinkClass : std::uint8_t {
    CrossDatacenter,
    LosslessDatacenterFabric,
    PublicInternet,
    LegacyKernel,
    Loopback,
};

enum class CcError : std::uint8_t {
    InvalidAlgorithmName,
    UnknownAlgorithm,
    AlgorithmUnavailable,
    SysctlUnavailable,
    SetSockOptFailed,
    GetSockOptFailed,
};

[[nodiscard]] ::fixy::TextView cc_algorithm_name(CcAlgorithm algorithm) noexcept;
[[nodiscard]] ::fixy::TextView link_class_name(LinkClass link) noexcept;

// A TCP socket of the tables of cntp, which store it by value (the foreign
// SOCKET of fixy/os/Socket.h), and the identity of a socket for a table that
// only keys or compares sockets.
using SocketFd = ::fixy::net::ForeignSocketRef<::fixy::net::socket_kind::TcpStream, ::fixy::net::socket_rights>;
using SocketIdentity = ::fixy::net::SocketIdentity;
using CcAlgorithmMask = ::fixy::Bits<CcAlgorithm>;

// The name of a congestion control module of the kernel.  from() checks each
// character and is the one writer.  The name holds at most max_bytes - 1
// characters, so a buffer of max_bytes for the kernel has room for the zero
// after the name.  set_cc_for_socket copies the name into such a buffer.
class KernelCcName {
public:
    // TCP_CA_NAME_MAX of the kernel: the characters of a name and its zero.
    static constexpr std::size_t max_bytes = 16;

    // A default-constructed name is empty, which reads as "no algorithm
    // selected".
    constexpr KernelCcName() noexcept = default;

    // The characters of the name.  The view borrows this name, so a view of a
    // temporary name is refused.
    [[nodiscard]] constexpr ::fixy::TextView view() const& noexcept { return characters_.view(); }
    ::fixy::TextView
    view() const&& = delete("a view of a temporary KernelCcName points into an object that the full expression ends");

    // A Result<KernelCcName, CcError>.  The type of a Result needs a complete
    // name, so the definition stands after the class.
    [[nodiscard]] static constexpr auto from(::fixy::TextView name) noexcept;

private:
    ::fixy::FixedText<max_bytes - 1> characters_{};
};

// A name of max_bytes characters or more does not fit, and append() refuses
// it with one compare.  Then each character takes one check.
constexpr auto KernelCcName::from(::fixy::TextView name) noexcept {
    using Admitted = ::fixy::Result<KernelCcName, CcError>;
    KernelCcName out{};
    if (name.size() == 0 || out.characters_.append(name).is_err()) {
        return Admitted{::fixy::err(CcError::InvalidAlgorithmName)};
    }
    for (char const character : name) {
        bool const is_name_character = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9')
                                    || character == '_' || character == '-';
        if (!is_name_character) {
            return Admitted{::fixy::err(CcError::InvalidAlgorithmName)};
        }
    }
    return Admitted{out};
}

struct CcSelection {
    CcAlgorithm algorithm = CcAlgorithm::Cubic;
    KernelCcName kernel_name{};
};

namespace detail {

class CcChoiceDoor;

// The key of the tag of a checked choice.  It has no public constructor, no
// copy and no move, and its one friend is the door of the two mints of a
// choice.  So only that door writes it, as a prvalue at the keyed retag.
class CcChoiceKey {
    constexpr CcChoiceKey() noexcept = default;
    friend class CcChoiceDoor;

public:
    CcChoiceKey(CcChoiceKey const&) = delete("only the door of the mints of a choice writes the key, at the retag");
    CcChoiceKey(CcChoiceKey&&) = delete("only the door of the mints of a choice writes the key, at the retag");
    CcChoiceKey& operator=(CcChoiceKey const&) = delete("a key holds no value to assign");
    CcChoiceKey& operator=(CcChoiceKey&&) = delete("a key holds no value to assign");
    ~CcChoiceKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of a choice that a mint of this header checked: a keyed tag
// (fixy/Tagged.h), earned from the source tag of an algorithm.  Only the door
// of the two mints of a choice writes its key, so no other file tags a raw
// selection.
struct CcChoice {
    using retag_key = detail::CcChoiceKey;
    using earned_from = ::fixy::tags::source::CcAlgorithm;
};

}  // namespace declared

using DeclaredCcChoice = ::fixy::Tagged<CcSelection, declared::CcChoice>;

struct CcAvailability {
    CcAlgorithmMask algorithms{};

    [[nodiscard]] constexpr bool contains(CcAlgorithm algorithm) const noexcept { return algorithms.test(algorithm); }
};

template <CcAlgorithm Algorithm, LinkClass Link>
concept CcCompatible = Algorithm != CcAlgorithm::Custom
                    && (Algorithm != CcAlgorithm::Dctcp || Link == LinkClass::LosslessDatacenterFabric);

// The module gives its name as a constant TextView, and from() admits it.
template <class Module>
concept CustomCcModule = requires { Module::congestion_control_name(); }
                      && requires { requires KernelCcName::from(Module::congestion_control_name()).is_ok(); };

namespace detail {

// admit_kernel_cc_name_ calls this function when from() refuses a name that
// the build gives.  It has no definition, so the call is no constant
// expression, and the error of the compiler names the rule.
void kernel_cc_name_of_the_build_breaks_the_name_rule() noexcept;

// The name of a check of from() that the build evaluates: a literal, or the
// name of a constant algorithm or module.  The function is consteval, so the
// check runs at compile time only, and the code that runs holds the name.
[[nodiscard]] consteval KernelCcName admit_kernel_cc_name_(::fixy::Result<KernelCcName, CcError> admitted) noexcept {
    return std::move(admitted).match([](KernelCcName name) noexcept { return name; },
                                     [](CcError) noexcept {
                                         kernel_cc_name_of_the_build_breaks_the_name_rule();
                                         return KernelCcName{};
                                     });
}

}  // namespace detail

// The name of a literal, with the check of from() at compile time.  A
// literal that breaks the rule stops the build at the call, and a literal of
// more than max_bytes - 1 characters converts to no parameter.
[[nodiscard]] consteval KernelCcName kernel_cc_name(::fixy::TextLiteral<KernelCcName::max_bytes - 1> literal) noexcept {
    return detail::admit_kernel_cc_name_(KernelCcName::from(literal.view()));
}

[[nodiscard]] constexpr ::fixy::Result<KernelCcName, CcError> kernel_name_for(CcAlgorithm algorithm) noexcept {
    // The in-tree "bbr" module is BBRv1, so Bbr1 owns that literal name.
    // BBRv3 registers as "bbr3" and comes from an out-of-tree patchset.
    switch (algorithm) {
        case CcAlgorithm::Bbr3:
            return KernelCcName::from("bbr3");
        case CcAlgorithm::Cubic:
            return KernelCcName::from("cubic");
        case CcAlgorithm::Dctcp:
            return KernelCcName::from("dctcp");
        case CcAlgorithm::Reno:
            return KernelCcName::from("reno");
        case CcAlgorithm::Vegas:
            return KernelCcName::from("vegas");
        case CcAlgorithm::Bbr2:
            return KernelCcName::from("bbr2");
        case CcAlgorithm::Bbr1:
            return KernelCcName::from("bbr");
        case CcAlgorithm::Custom:
            return ::fixy::err(CcError::InvalidAlgorithmName);
        default:
            return ::fixy::err(CcError::UnknownAlgorithm);
    }
}

template <CcAlgorithm Algorithm, LinkClass Link>
    requires CcCompatible<Algorithm, Link>
[[nodiscard]] constexpr DeclaredCcChoice mint_cc_choice() noexcept;

template <class Module, LinkClass Link>
    requires CustomCcModule<Module>
[[nodiscard]] constexpr DeclaredCcChoice mint_custom_cc_choice() noexcept;

namespace detail {

// The door of the two mints of a choice: the one class that writes the key of
// declared::CcChoice.  Its one member is private, and the two mints are its
// friends.  O(1): the retag moves the selection.
class CcChoiceDoor {
    [[nodiscard]] static constexpr DeclaredCcChoice declare_(CcSelection selection) noexcept {
        return ::fixy::retag<declared::CcChoice>(::fixy::mint_tagged<::fixy::tags::source::CcAlgorithm>(selection),
                                                 CcChoiceKey{});
    }

    template <CcAlgorithm Algorithm, LinkClass Link>
        requires CcCompatible<Algorithm, Link>
    friend constexpr DeclaredCcChoice crucible::cntp::mint_cc_choice() noexcept;
    template <class Module, LinkClass Link>
        requires CustomCcModule<Module>
    friend constexpr DeclaredCcChoice crucible::cntp::mint_custom_cc_choice() noexcept;
};

}  // namespace detail

template <CcAlgorithm Algorithm, LinkClass Link>
    requires CcCompatible<Algorithm, Link>
[[nodiscard]] constexpr DeclaredCcChoice mint_cc_choice() noexcept {
    return detail::CcChoiceDoor::declare_(CcSelection{
        .algorithm = Algorithm,
        .kernel_name = detail::admit_kernel_cc_name_(kernel_name_for(Algorithm)),
    });
}

template <class Module, LinkClass Link>
    requires CustomCcModule<Module>
[[nodiscard]] constexpr DeclaredCcChoice mint_custom_cc_choice() noexcept {
    static_cast<void>(Link);
    return detail::CcChoiceDoor::declare_(CcSelection{
        .algorithm = CcAlgorithm::Custom,
        .kernel_name = detail::admit_kernel_cc_name_(KernelCcName::from(Module::congestion_control_name())),
    });
}

[[nodiscard]] ::fixy::Result<CcAlgorithm, CcError> algorithm_from_kernel_name(::fixy::TextView name) noexcept;

[[nodiscard]] ::fixy::Result<CcAvailability, CcError>
parse_available_congestion_control(::fixy::TextView text) noexcept;

// The kernel lists its algorithms in a file under /proc.  The open and the
// read of a file count as IO and Block, so only a context that carries both
// can ask what the kernel supports.
using ProcFileReadMode = ::fixy::atom::fs::mode<::fixy::fs::open_mode::ReadOnly>;

namespace detail {

inline constexpr ::foundation::os::AbsoluteCText available_cc_path =
    "/proc/sys/net/ipv4/tcp_available_congestion_control";

// The list is one short line.  A longer file is read up to this bound, and
// the parse then refuses the cut name.
inline constexpr std::size_t available_cc_capacity = 512;

}  // namespace detail

// The file door of the base reads the list with the tags IO and Block of the
// context, and the gate of this function holds the row of the read.
template <::foundation::effects::IsExecCtx CtxT>
    requires ::fixy::fs::CtxFitsFileMint<CtxT, ProcFileReadMode>
[[nodiscard]] ::fixy::Result<CcAvailability, CcError> read_available_congestion_control(CtxT const& ctx) noexcept {
    ::fixy::FixedText<detail::available_cc_capacity> listed{};
    if (::foundation::os::read_file(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx),
            detail::available_cc_path, listed)
            .is_err()
        || listed.size() == 0) {
        return ::fixy::err(CcError::SysctlUnavailable);
    }
    return parse_available_congestion_control(listed.view());
}

template <::foundation::effects::IsExecCtx CtxT>
    requires ::fixy::fs::CtxFitsFileMint<CtxT, ProcFileReadMode>
[[nodiscard]] bool kernel_supports(CtxT const& ctx, CcAlgorithm algorithm) noexcept {
    return read_available_congestion_control(ctx).is_ok_and(
        [algorithm](CcAvailability const& availability) noexcept { return availability.contains(algorithm); });
}

template <LinkClass Link>
[[nodiscard]] constexpr ::fixy::Result<DeclaredCcChoice, CcError> recommend_cc(CcAvailability availability) noexcept {
    if constexpr (Link == LinkClass::LosslessDatacenterFabric) {
        if (availability.contains(CcAlgorithm::Dctcp)) {
            return mint_cc_choice<CcAlgorithm::Dctcp, Link>();
        }
    }

    // Walk the whole BBR family before falling back to a loss-based
    // algorithm.  A host carrying only BBRv2, or only stock BBRv1, would
    // otherwise land on Cubic and lose the BBR behaviour.
    if (availability.contains(CcAlgorithm::Bbr3)) {
        return mint_cc_choice<CcAlgorithm::Bbr3, Link>();
    }
    if (availability.contains(CcAlgorithm::Bbr2)) {
        return mint_cc_choice<CcAlgorithm::Bbr2, Link>();
    }
    if (availability.contains(CcAlgorithm::Bbr1)) {
        return mint_cc_choice<CcAlgorithm::Bbr1, Link>();
    }
    if (availability.contains(CcAlgorithm::Cubic)) {
        return mint_cc_choice<CcAlgorithm::Cubic, Link>();
    }
    if (availability.contains(CcAlgorithm::Reno)) {
        return mint_cc_choice<CcAlgorithm::Reno, Link>();
    }
    return ::fixy::err(CcError::AlgorithmUnavailable);
}

// A socket option call enters the kernel in the network family of the
// syscall catalog, and that family lifts to IO, Block and Nondet.
// setsockopt can load a congestion control module, and each call takes the
// socket lock, so each call can park the caller.  A read of an option gives
// the live state of a connection, which changes from run to run.
using socket_option_row_t =
    ::foundation::effects::lift_row_t<::fixy::atom::syscall::family<::fixy::atom::syscall::SyscallFamily::NetworkIo>>;

template <class CtxT>
concept CtxFitsSocketOption =
    ::foundation::effects::IsExecCtx<CtxT> && ::foundation::effects::CtxAdmits<CtxT, socket_option_row_t>;

namespace detail {

// The selection of a name that the kernel gave for a socket.  A name that
// KernelCcName::from() refuses, or that names no algorithm, is an error.
[[nodiscard]] ::fixy::Result<CcSelection, CcError> selection_of_kernel_name(::fixy::TextView name) noexcept;

}  // namespace detail

// The socket door sets TCP_CONGESTION.  The name of the choice holds at most
// 15 characters, so the door does not refuse its length.
template <::foundation::effects::IsExecCtx CtxT>
    requires CtxFitsSocketOption<CtxT>
[[nodiscard]] ::fixy::Result<::fixy::Unit, CcError> set_cc_for_socket(CtxT const& ctx, SocketFd fd,
                                                                      DeclaredCcChoice choice) noexcept {
    return ::fixy::net::set_tcp_congestion(ctx, fd, choice.value().kernel_name.view())
        .map_err([](::foundation::os::Errno) noexcept { return CcError::SetSockOptFailed; });
}

// The socket door reads TCP_CONGESTION.
template <::foundation::effects::IsExecCtx CtxT>
    requires CtxFitsSocketOption<CtxT>
[[nodiscard]] ::fixy::Result<CcSelection, CcError> query_cc_selection_for_socket(CtxT const& ctx,
                                                                                 SocketFd fd) noexcept {
    return ::fixy::net::read_tcp_congestion(ctx, fd)
        .map_err([](::foundation::os::Errno) noexcept { return CcError::GetSockOptFailed; })
        .and_then([](::fixy::FixedText<::fixy::net::congestion_name_bytes> name) noexcept {
            return detail::selection_of_kernel_name(name.view());
        });
}

template <::foundation::effects::IsExecCtx CtxT>
    requires CtxFitsSocketOption<CtxT>
[[nodiscard]] ::fixy::Result<CcAlgorithm, CcError> query_cc_for_socket(CtxT const& ctx, SocketFd fd) noexcept {
    CRUCIBLE_TRY(selection, query_cc_selection_for_socket(ctx, fd));
    return selection.algorithm;
}

// The contexts that the check files of this header and of IncastControl.h
// test the socket-option gates with.
namespace detail::socket_option_invariants {

using ::fixy::atom::syscall::SyscallId;
namespace fe = ::foundation::effects;

using NetworkCtx =
    fe::ExecCtx<fe::Test, fe::Row<fe::Effect::Test, fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>>;
using IoBlockCtx = fe::ExecCtx<fe::Test, fe::Row<fe::Effect::Test, fe::Effect::IO, fe::Effect::Block>>;
using IoOnlyCtx = fe::ExecCtx<fe::Init, fe::Row<fe::Effect::Init, fe::Effect::IO>>;
using BgOnlyCtx = fe::ExecCtx<fe::Bg, fe::Row<fe::Effect::Bg, fe::Effect::Alloc>>;

}  // namespace detail::socket_option_invariants

}  // namespace crucible::cntp
