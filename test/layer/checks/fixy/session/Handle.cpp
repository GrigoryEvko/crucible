// The compile-time checks of fixy/session/Handle.h.

#include <fixy/session/Handle.h>

namespace fixy::session {

static_assert(detail::is_sealed_passkey<HandleKey>() && detail::is_sealed_passkey<SessionOpenKey>(),
              "a passkey is final, has a private user-provided constructor, no copy, no move and a user-provided "
              "destructor, so no route but its one friend makes it");

static_assert(sizeof(std::size_t) == sizeof(std::uint64_t),
              "a label word has 64 bits, and the Transport carries it as std::size_t");

namespace detail::pole_self_test {

struct SomeChannel {};
struct Pole {
    using channel_type = SomeChannel;
    [[no_unique_address]] MoveOnlyResource move_only{};
};
struct HoldsAPole {
    Pole pole;
};
// The walk reads the template arguments of a member too.
struct MayHoldAPole {
    ::fixy::Option<Pole> pole{};
};
// A pole that is no specialization of a template is seen behind a
// reference.
struct RefersToAPole {
    Pole& pole;
};
struct Plain {
    [[no_unique_address]] MoveOnlyResource move_only{};
    int count = 0;
};
// A class that names its channel with a member that is no type is no pole.
struct NamesNoChannelType {
    [[no_unique_address]] MoveOnlyResource move_only{};
    static constexpr int channel_type = 0;
};
// A pole that is a specialization of a template is seen behind a reference,
// in a template argument and behind the pointer member of a Box, because the
// walk reads each specialization with the instantiating read.
template <class Payload>
struct TemplatePole {
    using channel_type = SomeChannel;
    Payload last{};
};
template <class Named>
struct NamesAType {};
struct RefersToATemplatePole {
    TemplatePole<int>& pole;
};
struct NamesATemplatePole {
    NamesAType<TemplatePole<long>> pole{};
};
struct BoxesATemplatePole {
    ::fixy::Box<TemplatePole<short>> pole;
};

static_assert(ChannelPole<Pole> && !ChannelPole<Pole&> && !ChannelPole<HoldsAPole>);
static_assert(ReachesAChannelPole<Pole> && ReachesAChannelPole<HoldsAPole> && ReachesAChannelPole<MayHoldAPole>
              && ReachesAChannelPole<RefersToAPole>);
static_assert(ReachesAChannelPole<RefersToATemplatePole> && ReachesAChannelPole<NamesATemplatePole>
              && ReachesAChannelPole<BoxesATemplatePole>);
static_assert(!PlainSessionResource<Pole> && !PlainSessionResource<HoldsAPole>);
static_assert(PlainSessionResource<Plain> && PlainSessionResource<NamesNoChannelType>);
// No table of this unit knows the pole, so the pole door refuses it too.
static_assert(!HasPoleTable<Pole>);

}  // namespace detail::pole_self_test

namespace detail::linear_handle_self_test {

struct Wire {
    int sent = 0;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
void cancel_session(Wire&) noexcept;

// The brand of a thread of a pinned handle below.
struct ProbeThread final {};

template <typename Proto, AbandonmentPolicy Policy>
using HandleAt = SessionHandle<Proto, Wire, void, Policy>;
using Owes = Send<int, End>;

// A handle over a plain Resource is linear by its base, at each position that
// owes a message, under each policy that checks abandonment.
static_assert(!::foundation::linear::LinearValue<Wire>);
static_assert(::foundation::linear::LinearValue<HandleAt<Owes, check::Enforced>>);
static_assert(::foundation::linear::LinearValue<HandleAt<Owes, check::Cancel>>);
static_assert(::foundation::linear::LinearValue<HandleAt<Owes, check::Pinned<ProbeThread>>>);
static_assert(::foundation::linear::LinearValue<HandleAt<Select<Owes, End>, check::Enforced>>);
// A handle at End gives its Resource back at close(), and check::Off checks
// no drop.
static_assert(!::foundation::linear::LinearValue<HandleAt<End, check::Enforced>>);
static_assert(!::foundation::linear::LinearValue<HandleAt<Owes, check::Off>>);

// detach_with_resource gives the Resource itself, so a linear Resource stays
// linear in the result.  It takes only a handle that the call consumes.
class [[nodiscard]][[= ::foundation::linear::linear{}]] LinearWire final {
public:
    constexpr LinearWire(LinearWire&&) noexcept = default;
    constexpr LinearWire& operator=(LinearWire&&) noexcept { return *this; }
    LinearWire(LinearWire const&) = delete("a linear wire has one holder");
    LinearWire& operator=(LinearWire const&) = delete("a linear wire has one holder");
    constexpr ~LinearWire() = default;
};
template <typename Handle>
using detached_t =
    decltype(std::declval<Handle>().detach_with_resource(std::declval<detach_reason::TestInstrumentation>()));
template <typename Handle>
concept GivesItsResource = requires { typename detached_t<Handle>; };
static_assert(std::is_same_v<detached_t<SessionHandle<Owes, LinearWire>>, LinearWire>
              && ::foundation::linear::LinearValue<detached_t<SessionHandle<Owes, LinearWire>>>);
static_assert(GivesItsResource<HandleAt<Owes, check::Enforced>> && !GivesItsResource<HandleAt<Owes, check::Enforced>&>
              && !GivesItsResource<HandleAt<Owes, check::Enforced> const&>);

}  // namespace detail::linear_handle_self_test

namespace detail::pin_body_self_test {

// A pin asks StoresNoBorrowOutside of its body.  A body that captures this of
// a stage that holds a session handle reaches the site of the handle, whose
// file is a StaticText (HandleSite of fixy/session/Stepping.h), and the store
// walk reads it as no borrow.  So the pin takes such a body, as it takes a
// body that captures only the part that it writes.  The walk still reads each
// other part of the stage, so a body that captures this of a stage that keeps
// a View is refused.
struct PinWire {
    int sent = 0;
};
using PinHead = SessionHandle<Send<int, End>, PinWire, void, check::Enforced>;
class PinStage {
public:
    [[nodiscard]] auto body_of_this() noexcept {
        return [this](auto pinned) noexcept {
            ++steps_;
            return pinned;
        };
    }
    [[nodiscard]] auto body_of_steps() noexcept {
        return [&steps = steps_](auto pinned) noexcept {
            ++steps;
            return pinned;
        };
    }

private:
    ::fixy::Option<PinHead> held_{};
    int steps_ = 0;
};
class PinStageKeepingAView {
public:
    [[nodiscard]] auto body_of_this() noexcept {
        return [this](auto pinned) noexcept {
            kept_ = ::fixy::none;
            return pinned;
        };
    }

private:
    ::fixy::Option<PinHead> held_{};
    ::fixy::Option<::fixy::View<int const>> kept_{};
};
static_assert(::foundation::core::StoresNoBorrowOutside<decltype(PinStage{}.body_of_this())>);
static_assert(::foundation::core::StoresNoBorrowOutside<decltype(PinStage{}.body_of_steps())>);
static_assert(!::foundation::core::StoresNoBorrowOutside<decltype(PinStageKeepingAView{}.body_of_this())>);
static_assert(::foundation::core::StoresNoBorrowOutside<HandleSite>);

// A Seat puts the next handle in the storage of the old one, so it asks that a handle borrows no part of a
// handle (BorrowsNoPart of foundation/core/Choice.h).  The file of the site has static storage, so that walk
// reads it as no borrow too.  A handle over a resource that names a part of itself is refused.
struct CountBrand final {};
struct WireOfItsOwnCount {
    int sent = 0;
    ::fixy::Option<::fixy::Ref<int const, CountBrand>> named{};
};
using SelfNamingHead = SessionHandle<Send<int, End>, WireOfItsOwnCount, void, check::Enforced>;
static_assert(::foundation::core::BorrowsNoPart<HandleSite, HandleSite>);
static_assert(::foundation::core::BorrowsNoPart<PinHead, PinHead>);
static_assert(!::foundation::core::BorrowsNoPart<SelfNamingHead, SelfNamingHead>);

}  // namespace detail::pin_body_self_test

namespace detail::read_body_self_test {

// The read of a handle and the read of the factory ask StoresNoBorrowOutside
// of the body (HoldFactory::read_slot of fixy/session/Flow.h).  A body that
// captures by reference an Option of a View can keep a View past the read, so
// each door refuses it, and a requires-expression on the door answers no.  The
// same body with no such capture reads.
struct ReadRegion {
    using permission_row = ::foundation::effects::Row<>;
};
struct ReadBrand {};
struct ReadWire {
    int sent = 0;
};
using Borrows = ::foundation::permissions::PermSet<BorrowedIn<ReadRegion, ReadBrand>>;
using ReadHead =
    SessionHandle<Send<Released<int, ReadRegion, ReadBrand>, End>, ReadWire, void, check::Enforced, Borrows>;
struct KeepsAView {
    ::fixy::Option<::fixy::View<int const>>& kept;
    template <class View>
    void operator()(View const& /*view*/) const noexcept {}
};
struct ReadsOnly {
    template <class View>
    void operator()(View const& /*view*/) const noexcept {}
};
template <class Body>
inline constexpr bool handle_reads_v =
    requires(ReadHead head, Body body) { std::move(head).template read<ReadRegion>(std::move(body)); };
template <class Body>
inline constexpr bool factory_reads_v =
    requires(ReadHead head, Body body) { HandleFactory::read<ReadRegion>(std::move(head), std::move(body)); };
static_assert(!handle_reads_v<KeepsAView> && handle_reads_v<ReadsOnly>);
static_assert(!factory_reads_v<KeepsAView> && factory_reads_v<ReadsOnly>);

}  // namespace detail::read_body_self_test

namespace detail::branch_handler_self_test {

// The two steps of a choice, and the two steps of the factory, ask
// StoresNoBorrowOutside of the handler.  A handler that captures by reference
// an Option of a View can keep a View past the call, so each step refuses it.
// A handler that holds a handle of its caller by move passes, because the step
// calls it one time.
struct BranchWire {
    int count = 0;
};
using BranchHead =
    SessionHandle<Offer<End, End>, BranchWire, void, check::Enforced, ::foundation::permissions::EmptyPermSet>;
using EndHead = SessionHandle<End, BranchWire, void, check::Enforced, ::foundation::permissions::EmptyPermSet>;
struct NamesNoWord {
    ::fixy::Option<LabelWord> operator()(BranchWire&) const noexcept { return ::fixy::none; }
};
struct KeepsAView {
    ::fixy::Option<::fixy::View<int const>>& kept;
    template <class Next>
    void operator()(Next next) const noexcept {
        static_cast<void>(std::move(next).close());
    }
    template <class Index, class Next>
    void operator()(Index /*index*/, Next next) const noexcept {
        static_cast<void>(std::move(next).close());
    }
};
struct HoldsAHandle {
    EndHead other;
    template <class Next>
    void operator()(Next next) && noexcept {
        static_cast<void>(std::move(next).close());
        static_cast<void>(std::move(other).close());
    }
    template <class Index, class Next>
    void operator()(Index /*index*/, Next next) && noexcept {
        static_cast<void>(std::move(next).close());
        static_cast<void>(std::move(other).close());
    }
};
template <class Handler>
inline constexpr bool handle_branches_v =
    requires(BranchHead head, NamesNoWord read, Handler handler) { std::move(head).branch(read, std::move(handler)); };
template <class Handler>
inline constexpr bool handle_branches_indexed_v = requires(BranchHead head, NamesNoWord read, Handler handler) {
    std::move(head).branch_indexed(read, std::move(handler));
};
template <class Handler>
inline constexpr bool factory_branches_v = requires(BranchHead head, NamesNoWord read, Handler handler) {
    HandleFactory::branch(std::move(head), read, std::move(handler));
};
template <class Handler>
inline constexpr bool factory_branches_indexed_v = requires(BranchHead head, NamesNoWord read, Handler handler) {
    HandleFactory::branch_indexed(std::move(head), read, std::move(handler));
};
static_assert(handle_branches_v<HoldsAHandle> && !handle_branches_v<KeepsAView>);
static_assert(handle_branches_indexed_v<HoldsAHandle> && !handle_branches_indexed_v<KeepsAView>);
static_assert(factory_branches_v<HoldsAHandle> && !factory_branches_v<KeepsAView>);
static_assert(factory_branches_indexed_v<HoldsAHandle> && !factory_branches_indexed_v<KeepsAView>);

}  // namespace detail::branch_handler_self_test

}  // namespace fixy::session
