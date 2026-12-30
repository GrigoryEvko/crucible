#pragma once

// The mask of a thread while it starts other threads.
//
//   StarterMask<Door> mask{door, own_place};
//   mask.take_cpus_of(place)   before each start, with the place of the new thread
//   the end of the object      after the last start
//
// A new thread takes the mask of its starter, so the starter takes the CPUs of the next
// thread before the start.  The kernel then starts the thread on one of them.  A mask in
// the attributes of the thread costs more, because the C library sets it when the thread
// already began on another CPU.  The end of the object gives the starter its own mask
// back.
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
//     shrank between the plan and the start.  The new thread then starts as a thread with
//     no place does, and not on the CPUs of the thread that started before it.
//
// Door
//     The two calls of the kernel come through a door: read() gives the mask of the
//     thread, or the empty mask, and try_set(mask) gives false for a refused mask.  The
//     thread door of fixy/os/ThreadTasks.h gives the door of the calling thread, and a
//     test gives a kernel of its own, whose cpuset it changes.

#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>

#include <concepts>

namespace fixy::thread {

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
    // own_place is the place of the starter itself, or null.  The door and the place live
    // longer than the object.
    StarterMask(Door& door, ThreadPlace const* own_place) noexcept : door_{door}, own_place_{own_place} {}
    StarterMask(StarterMask const&) = delete("the starter gets its mask back one time");
    StarterMask& operator=(StarterMask const&) = delete("the starter gets its mask back one time");

    ~StarterMask() {
        if (is_of_a_place_ || !(now_ == before_)) take_mask_back(door_, before_);
    }

    // Takes the CPUs of the next thread: the ones of its place, else the ones from which the
    // starter starts its threads.  place is null, or its mask is empty, for a thread with no
    // place.  Complexity: no system call while no thread and not the starter has a place.
    void take_cpus_of(ThreadPlace const* place) noexcept {
        bool const has_place = place != nullptr && !place->cpus.is_empty();
        if (!has_place && own_place_ == nullptr && !is_of_a_place_) return;
        if (before_.is_empty()) {
            before_ = door_.read();
            now_ = before_;
        }
        if (has_place && take_place_(place->cpus)) return;
        take_wide_(own_place_ == nullptr ? before_ : widen_to_starter(before_, *own_place_));
    }

private:
    // False when the kernel refuses the mask.
    [[nodiscard]] bool take_place_(AffinityMask const& cpus) noexcept {
        if (cpus == now_) return true;
        if (!door_.try_set(cpus)) return false;
        now_ = cpus;
        is_of_a_place_ = true;
        return true;
    }

    void take_wide_(AffinityMask const& cpus) noexcept {
        if (!is_of_a_place_ && now_ == cpus) return;
        take_mask_back(door_, cpus);
        now_ = cpus;
        is_of_a_place_ = false;
    }

    Door& door_;
    ThreadPlace const* own_place_ = nullptr;
    // The mask of the starter before the first start, and its mask now.
    AffinityMask before_{};
    AffinityMask now_{};
    // True while the starter has the exact mask of the place of a thread.
    bool is_of_a_place_ = false;
};

}  // namespace fixy::thread
