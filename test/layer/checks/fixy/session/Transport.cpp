// The compile-time checks of fixy/session/Transport.h.

#include <fixy/session/Transport.h>

#include <foundation/core/CaptureStore.h>

#include <cstddef>

namespace fixy::session::detail::transport_checks {

struct Port {};

// A write and a read that hold a View of const elements by value.  The view
// is empty, and only its type matters to a gate.
struct HoldingWrite {
    ::foundation::core::View<int const> view{};
    bool operator()(Port&, std::size_t& word) const noexcept { return view.size() != word; }
};
struct HoldingRead {
    ::foundation::core::View<int const> view{};
    ::fixy::Option<std::size_t> operator()(Port&) const noexcept { return ::fixy::some(view.size()); }
};

// The wrappers of a decorator move the transport in, so the store check
// reads each capture of the transport as its own, as the gate of the
// decorator read it.  A wrapper that held the transport by reference would
// make the View of the transport writable, and the gate of the inner handle
// would refuse the wrapper.
consteval bool are_observed_transports_owned() {
    HoldingRead read{};
    HoldingWrite write{};
    auto observed = observed_read<std::size_t, Port>(read, [](std::size_t const&) noexcept {});
    auto marked = observed_write<std::size_t, Port>(write, []() noexcept {});
    // The call of a wrapper is not const, so the gates of a body that runs many times
    // refuse it.  The gates of a step admit a closure of the base (StepGates).
    return ::foundation::core::StoresNoBorrowOutside<HoldingRead>
        && ::foundation::core::StoresNoBorrowOutside<decltype(observed)>
        && ::foundation::core::StoresNoBorrowOutside<decltype(marked)>
        && !::foundation::core::RepeatGates<decltype(observed)> && ReadTransport<decltype(observed), Port, std::size_t>
        && !::foundation::core::RepeatGates<decltype(marked)> && WriteTransport<decltype(marked), Port, std::size_t>;
}
static_assert(are_observed_transports_owned(),
              "observed_read and observed_write hold the transport by value, so the gates of a step admit them");

// The gates admit a transport that holds a View by value, and refuse a
// transport or a stop test that can keep a View in an object that it
// captures by reference, past the call.  A user passes no stop test: the
// crash decorator gives its own to the send of the inner handle.
struct KeepingWrite {
    ::fixy::Option<::foundation::core::View<int const>>& kept;
    bool operator()(Port&, std::size_t&) const noexcept { return kept.is_some(); }
};
struct KeepingRead {
    ::fixy::Option<::foundation::core::View<int const>>& kept;
    ::fixy::Option<std::size_t> operator()(Port&) const noexcept { return ::fixy::some(std::size_t{0}); }
};
struct KeepingStop {
    ::fixy::Option<::foundation::core::View<int const>>& kept;
    bool operator()() const noexcept { return kept.is_some(); }
};
struct PlainStop {
    bool operator()() const noexcept { return false; }
};
static_assert(WriteTransport<HoldingWrite, Port, std::size_t> && ReadTransport<HoldingRead, Port, std::size_t>);
static_assert(!WriteTransport<KeepingWrite, Port, std::size_t> && !ReadTransport<KeepingRead, Port, std::size_t>);
static_assert(StepStop<PlainStop> && !StepStop<KeepingStop>);

// A step calls its transport and its stop test again while it waits.  So the gates refuse
// one that holds a View by value and has a call that is not const, because that call can
// keep a View of its own local for the next try.  One that counts its calls passes.
template <class Held>
struct ChangingWrite {
    Held held{};
    bool operator()(Port&, std::size_t&) noexcept {
        held = Held{};
        return true;
    }
};
template <class Held>
struct ChangingRead {
    Held held{};
    ::fixy::Option<std::size_t> operator()(Port&) noexcept {
        held = Held{};
        return ::fixy::some(std::size_t{0});
    }
};
template <class Held>
struct ChangingStop {
    Held held{};
    bool operator()() noexcept {
        held = Held{};
        return true;
    }
};
using KeptView = ::foundation::core::View<int const>;
static_assert(!WriteTransport<ChangingWrite<KeptView>, Port, std::size_t>
              && StoringWrite<ChangingWrite<KeptView>, Port, std::size_t>);
static_assert(!ReadTransport<ChangingRead<KeptView>, Port, std::size_t>
              && StoringRead<ChangingRead<KeptView>, Port, std::size_t>);
static_assert(!StepStop<ChangingStop<KeptView>> && StoringStepBody<ChangingStop<KeptView>>);
static_assert(WriteTransport<ChangingWrite<int>, Port, std::size_t>
              && ReadTransport<ChangingRead<int>, Port, std::size_t> && StepStop<ChangingStop<int>>);

// A declared call runs one time and has no next try, so it can change the View that it
// holds.  It still stores no View in an object of its caller.
template <class Held>
struct WaitingWrite {
    Held held{};
    void operator()(Port&, std::size_t&&, watch::wait_scope&) noexcept { static_cast<void>(held); }
};
template <class Held>
struct WaitingRead {
    Held held{};
    std::size_t operator()(Port&, watch::wait_scope&) noexcept {
        static_cast<void>(held);
        return 0;
    }
};
struct WaitsAndKeeps {
    KeptView& outside;
    std::size_t operator()(Port&, watch::wait_scope&) noexcept { return outside.size(); }
};
static_assert(WriteTransport<WaitingWrite<KeptView>, Port, std::size_t>
              && ReadTransport<WaitingRead<KeptView>, Port, std::size_t>);
static_assert(StoringRead<WaitsAndKeeps, Port, std::size_t>);
// A read of a wrong shape passes the gates with a View, so its door gives the reason of
// the shape.
struct ReadsNoOption {
    KeptView seen{};
    std::size_t operator()(Port&) const noexcept { return seen.size(); }
};
static_assert(ReadGates<ReadsNoOption, Port, std::size_t> && !ReadShape<ReadsNoOption, Port, std::size_t>);

// A transport of a caller of another project: a generic call that is const, with the type
// of the Resource stated.  Reflection does not read the const of such a call, so the gate
// asks the call itself, and the step runs the const call (step_body_t).
[[maybe_unused]] inline auto write_with_a_view() noexcept {
    return [seen = KeptView{}](Port&, auto& value) noexcept { return seen.size() == value; };
}
[[maybe_unused]] inline auto read_with_a_view() noexcept {
    return [seen = KeptView{}]<class Lent>(Lent&) noexcept
        requires std::same_as<Lent, Port>
    { return ::fixy::Option<std::size_t>{::fixy::some(seen.size())}; };
}
struct StopsWithAView {
    KeptView seen{};
    bool operator()() const noexcept { return seen.size() != 0; }
};
// A stop test with a second call that is not const can mean that one, so no step takes it.
struct StopsInTwoWays {
    KeptView seen{};
    bool operator()() const noexcept { return seen.size() != 0; }
    bool operator()() noexcept { return seen.size() == 0; }
};
static_assert(WriteTransport<decltype(write_with_a_view()), Port, std::size_t>);
static_assert(ReadTransport<decltype(read_with_a_view()), Port, std::size_t>);
static_assert(StepStop<StopsWithAView> && !StepStop<StopsInTwoWays> && StoringStepBody<StopsInTwoWays>);

}  // namespace fixy::session::detail::transport_checks
