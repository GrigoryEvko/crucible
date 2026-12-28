#pragma once

// An owner on the core of the base whose door gives a second owner of its run,
// for the death tests of the doors that trust two brands (the alias proof of
// foundation/core/Frame.h).  Its state does not state that its release gives
// nothing back, so the type reads it as the owner of its storage.  It does not
// copy, so the free frame door takes it (OwnsLentRun of
// foundation/core/Array.h).  Two owners of one run then give two frames of two
// brands over that run, and each door that trusts the brands ends the process
// in a build with the test oracles.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>

#include <cstddef>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owner-core-second](declaration): an owner on the core gives a second owner of its run, and an oracle refuses it")
namespace foundation::core::shared_run_probe {

// The state of a run that two owners can hold.  Its release gives nothing
// back, because a frame of a HeapArray keeps the storage.
template <class T>
struct SharedRunState {
    using owner_state_mark = OwnerStateMark;
    T* first = nullptr;
    std::size_t count = 0;

    [[nodiscard]] static constexpr SharedRunState emptied(SharedRunState const& /*state*/) noexcept {
        return SharedRunState{};
    }
    static constexpr void release(SharedRunState const& /*state*/) noexcept {}
};

template <class T>
class SharedRunOwner final : public OwnerCore<SharedRunState<T>, SharedRunOwner<T>> {
    using Core = OwnerCore<SharedRunState<T>, SharedRunOwner<T>>;
    using Core::run_key_;

    constexpr explicit SharedRunOwner(SharedRunState<T> const& state) noexcept : Core{state} {}

public:
    using element_type = T;

    SharedRunOwner(SharedRunOwner&&) noexcept = default;

    // The owner of the run of a frame.  The frame keeps the storage.
    template <class Brand>
    [[nodiscard]] static SharedRunOwner of(ViewMut<T, Brand>&& whole) noexcept {
        View<T> const run = detail::take_run_(whole);
        return SharedRunOwner{SharedRunState<T>{first_of_(detail::BaseLayerRead{}, run), run.size()}};
    }

    // A second owner of count elements of the same run, from offset.
    [[nodiscard]] SharedRunOwner share(std::size_t offset, std::size_t count) const noexcept {
        return SharedRunOwner{SharedRunState<T>{this->state_.first + offset, count}};
    }

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, SharedRunOwner& owner,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(View<T>{SharedRunOwner::run_key_(), owner.state_.first, owner.state_.count});
    }
};

}  // namespace foundation::core::shared_run_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
