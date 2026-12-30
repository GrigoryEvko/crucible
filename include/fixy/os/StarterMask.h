#pragma once

// The mask of a thread while it starts other threads.
//
//   StarterMask<Door> mask{door, own_place, read_begin_cpus(options)};
//   mask.take_cpus_of(place)   before each start, with the place of the new thread
//   the end of the object      after the last start
//
// A new thread takes the mask of its starter, so the starter takes the CPUs of the next
// thread before the start.  The kernel then starts the thread on one of them.  A mask in
// the attributes of the thread costs more, because the C library sets it when the thread
// already began on another CPU.  The end of the object gives the starter its own mask
// back.
//
// Thread with no place
//     The thread begins on the CPUs near its starter, and take_cpus_of gives the mask that
//     the thread itself takes when it runs (the start near the starter of
//     fixy/os/ThreadTasks.h).  With no begin CPUs, it starts with each CPU of the starter.
//
// Mask that follows the cpuset
//     The kernel keeps the last mask that a thread asked for, and it runs the thread on
//     the CPUs of that mask in the cpuset of the process.  A thread that never asked
//     follows each change of the cpuset.  A thread that asked for the exact CPUs that it
//     had stays on them when the cpuset grows.  The kernel does not tell which of the
//     two holds.  So take_mask_back asks for each CPU first, and it asks for the exact
//     mask only when the thread then has other CPUs than before.  Each thread with no
//     place, and the starter at the end, get their mask in this way.
//
// Refused mask
//     The kernel refuses a mask with no CPU of the cpuset, such as after the cpuset
//     shrank between the plan and the start.  The new thread then starts with each CPU of
//     the starter, and not on the CPUs of the thread that started before it.
//
// Door
//     The two calls of the kernel come through a door: read() gives the mask of the
//     thread, or the empty mask, and try_set(mask) gives false for a refused mask.  The
//     thread door of fixy/os/ThreadTasks.h gives the door of the calling thread, and a
//     test gives a kernel of its own, whose cpuset it changes.

#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Choice.h>

#include <concepts>
#include <cstddef>

namespace fixy::thread {

// The CPUs on which the threads of one call begin (the thread with no place).
struct BeginCpus {
    // The CPUs from which the starter starts its threads.
    ::foundation::algebra::lattices::AffinityMask allowed{};
    // The CPUs near the starter, and the count of their cores.
    ::foundation::algebra::lattices::AffinityMask near{};
    std::size_t near_cores = 0;
    // The CPUs of the node of the starter, for the threads past that count.
    ::foundation::algebra::lattices::AffinityMask node{};
};

// The CPUs on which the threads of a call with the options begin near the calling thread.
// There is no value when the options state a mask, which gives each thread its CPUs, or
// ThreadBegin::Anywhere, which gives the choice to Linux, and none before the load of the
// host facts.  The starter then keeps its mask.  The body is in
// src/fixy/concurrent/ThreadPlaces.cpp, beside the kept topology.  Complexity: one system
// call, and linear in the CPUs near the starter.
[[nodiscard]] ::foundation::core::Option<BeginCpus> read_begin_cpus(ThreadOptions const& options) noexcept;

// The two calls for the mask of a thread (the door).
template <class Door>
concept MaskDoor = requires(Door& door, ::foundation::algebra::lattices::AffinityMask const& mask) {
    { door.read() } noexcept -> std::same_as<::foundation::algebra::lattices::AffinityMask>;
    { door.try_set(mask) } noexcept -> std::same_as<bool>;
};

// Gives the thread of the door the CPUs of the mask, which follow the cpuset when the mask
// holds each CPU of it (the mask that follows the cpuset).  Complexity: two or three system
// calls.
template <MaskDoor Door>
void take_mask_back(Door& door, ::foundation::algebra::lattices::AffinityMask const& mask) noexcept {
    static_cast<void>(door.try_set(::foundation::algebra::lattices::AffinityLattice::top()));
    if (!(door.read() == mask)) static_cast<void>(door.try_set(mask));
}

template <MaskDoor Door>
class StarterMask final {
    using AffinityMask = ::foundation::algebra::lattices::AffinityMask;

public:
    // own_place is the place of the starter itself, or null.  begin is what read_begin_cpus
    // gave to the starter, or no value.  The door and the place live longer than the object.
    StarterMask(Door& door, ThreadPlace const* own_place, ::foundation::core::Option<BeginCpus> const& begin) noexcept
        : door_{door}, own_place_{own_place}, begin_{begin} {}
    StarterMask(StarterMask const&) = delete("the starter gets its mask back one time");
    StarterMask& operator=(StarterMask const&) = delete("the starter gets its mask back one time");

    ~StarterMask() {
        if (is_exact_ || !(now_ == before_)) take_mask_back(door_, before_);
    }

    // Takes the CPUs of the next thread, and gives the mask that this thread takes itself
    // when it runs.  The empty mask means that it keeps the one of its start.  place is null,
    // or its mask is empty, for a thread with no place.  Complexity: no system call while no
    // thread has a place and the starter has no begin CPUs.
    [[nodiscard]] AffinityMask take_cpus_of(ThreadPlace const* place) noexcept {
        bool const has_place = place != nullptr && !place->cpus.is_empty();
        if (!has_place && own_place_ == nullptr && begin_.is_none() && !is_exact_) return AffinityMask{};
        if (before_.is_empty()) {
            before_ = read_before_();
            now_ = before_;
        }
        AffinityMask const wide = own_place_ == nullptr ? before_ : widen_to_starter(before_, *own_place_);
        AffinityMask const first = has_place ? place->cpus : take_next_begin_(wide);
        if (!(first == wide) && take_exact_(first)) return has_place ? AffinityMask{} : wide;
        take_wide_(wide);
        return AffinityMask{};
    }

private:
    // The begin CPUs of a starter with no place hold its mask, so no second read is necessary.
    [[nodiscard]] AffinityMask read_before_() noexcept {
        if (own_place_ != nullptr) return door_.read();
        return begin_.match([](BeginCpus const& begin) noexcept { return begin.allowed; },
                            [&door = door_]() noexcept { return door.read(); });
    }

    // The CPUs on which the next thread with no place begins.
    [[nodiscard]] AffinityMask take_next_begin_(AffinityMask const& wide) noexcept {
        std::size_t const position = begun_;
        ++begun_;
        return begin_.match(
            [position](BeginCpus const& begin) noexcept {
                return position < begin.near_cores ? begin.near : begin.node;
            },
            [&wide]() noexcept { return wide; });
    }

    // False when the kernel refuses the mask.
    [[nodiscard]] bool take_exact_(AffinityMask const& cpus) noexcept {
        if (cpus == now_) return true;
        if (!door_.try_set(cpus)) return false;
        now_ = cpus;
        is_exact_ = true;
        return true;
    }

    void take_wide_(AffinityMask const& cpus) noexcept {
        if (!is_exact_ && now_ == cpus) return;
        take_mask_back(door_, cpus);
        now_ = cpus;
        is_exact_ = false;
    }

    Door& door_;
    ThreadPlace const* own_place_ = nullptr;
    ::foundation::core::Option<BeginCpus> begin_{};
    // The threads with no place that began near the starter or on its node.
    std::size_t begun_ = 0;
    // The mask of the starter before the first start, and its mask now.
    AffinityMask before_{};
    AffinityMask now_{};
    // True while the starter has the exact mask of the start of a thread.
    bool is_exact_ = false;
};

}  // namespace fixy::thread
