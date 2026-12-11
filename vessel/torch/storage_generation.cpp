// The generation allocator of storage_generation.h.

#include "storage_generation.h"

#include <crucible/ForegroundCtx.h>
#include <fixy/Core.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Ctx.h>

#include <c10/core/CPUAllocator.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace crucible::vessel {
namespace {

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[cpu-allocator-pytorch]: the CPU allocator of PyTorch is a class with virtual functions")

class GenerationAllocator final : public c10::Allocator {
public:
    // The allocator of the first attach, and its raw deleter.  Each later
    // allocation goes through it, also an allocation of a storage after the
    // detach, such as a resize of a tensor that the session made, and each
    // free of an allocation goes through its raw deleter.  So the first
    // attach sets it, one time for the process, and a later attach keeps it.
    // The attach stores it with release order before it sets this allocator
    // in PyTorch, and an allocation on another thread loads it with acquire
    // order.
    void set_inner(c10::Allocator* inner) noexcept {
        if (this->inner() != nullptr) return;
        inner_raw_deleter_.store_release(std::bit_cast<uint64_t>(inner->raw_deleter()));
        inner_.store_release(std::bit_cast<uint64_t>(inner));
    }
    [[nodiscard]] c10::Allocator* inner() const noexcept {
        return std::bit_cast<c10::Allocator*>(inner_.load_acquire());
    }

    // The raw deleter of the inner allocator, or null when it has none.
    [[nodiscard]] c10::DeleterFnPtr inner_raw_deleter() const noexcept {
        return std::bit_cast<c10::DeleterFnPtr>(inner_raw_deleter_.load_acquire());
    }

    // The data and the trailer, as storage_generation.h states.  O(1), and
    // the cost of the inner allocation and of one store of the trailer.
    c10::DataPtr allocate(std::size_t bytes) override {
        c10::Allocator* const inner = this->inner();
        if (inner == nullptr) ::fixy::fatal("the generation allocator allocates only after its first attach");
        const c10::DeleterFnPtr inner_raw = inner_raw_deleter();
        if (bytes == 0 || bytes > SIZE_MAX - 2 * kGenerationTrailerBytes || inner_raw == nullptr)
            return inner->allocate(bytes);
        const std::size_t offset = generation_trailer_offset(bytes);
        c10::DataPtr allocation = inner->allocate(offset + kGenerationTrailerBytes);
        void* const data = allocation.get();
        // The trailer and the raw free need an allocation whose context is
        // its data and whose deleter is the raw deleter.  Another one goes
        // back untouched, larger than asked, with no trailer.  The CPU
        // allocator of PyTorch has a raw deleter and gives no such
        // allocation, so no public ATen path reaches this arm or the arm of
        // no raw deleter above today.  test_generation_allocator covers each.
        if (data == nullptr || allocation.get_context() != data || allocation.get_deleter() != inner_raw)
            return allocation;
        std::construct_at(static_cast<GenerationTrailer*>(static_cast<void*>(static_cast<char*>(data) + offset)),
                          GenerationTrailer{.check = generation_check_word(std::bit_cast<uint64_t>(data), bytes,
                                                                           g_generation_check_key.load_acquire()),
                                            .size = bytes,
                                            .generation = next_generation(),
                                            .pad = 0});
        const c10::Device device = allocation.device();
        static_cast<void>(allocation.release_context());
        return c10::DataPtr{data, data, &delete_generation_allocation, device};
    }

    [[nodiscard]] c10::DeleterFnPtr raw_deleter() const override {
        return inner_raw_deleter() == nullptr ? nullptr : &delete_generation_allocation;
    }

    // False for an allocation with the header, so lazy_clone_storage gives
    // no copy-on-write storage of it.
    [[nodiscard]] bool is_simple_data_ptr(const c10::DataPtr& data) const override {
        return data.get_deleter() != &delete_generation_allocation && data.get() == data.get_context();
    }

    void copy_data(void* destination, const void* source, std::size_t count) const override {
        default_copy_data(destination, source, count);
    }

private:
    // The known generation of a new allocation, from the low word of the
    // count of the allocations (crucible::StorageGeneration::known).
    [[nodiscard]] crucible::StorageGeneration next_generation() noexcept {
        const auto low = static_cast<uint32_t>(allocations_.fetch_add_acq_rel(1) + 1);
        return crucible::StorageGeneration::known(crucible::AllocationCount{low});
    }

    // The count of the allocations.  Each allocation takes the next value,
    // also on two threads at one time.  64 bits do not wrap in the life of a
    // process.
    ::fixy::Atomic<uint64_t> allocations_{};
    // The address of the inner allocator, or 0 before the first attach.
    ::fixy::Atomic<uint64_t> inner_{};
    // The address of the raw deleter of the inner allocator, or 0 when it has
    // none or before the first attach.
    ::fixy::Atomic<uint64_t> inner_raw_deleter_{};
};

// The allocator and the state of its sessions: one object for the process,
// because PyTorch has one CPU allocator for the process.  An allocation and a
// free reach the allocator from each thread.  The thread of the sessions
// (storage_generation.h) is the one reader and the one writer of the other
// fields, at the attach, at the detach and at each change.
struct GenerationState {
    GenerationAllocator allocator{};
    // The count of the attached sessions.
    uint32_t sessions = 0;
    // The CPU allocator before the first attach, and the priority at which
    // its set took (attach_generation_allocator).  No allocator before an
    // attach that took.
    c10::Allocator* prior = nullptr;
    uint8_t priority = 0;
};

// The holder of the state.  Its constructor builds the state in an Immortal,
// and its destructor is trivial.  So the allocator lives as long as the
// process: a storage that it made keeps its address as the allocator of the
// storage, also after the static destructors.  The store is an object of
// static storage, so it holds no borrow (the statics of the rule view-escape).
// Each read of the state takes the Ref of the Immortal, which costs one test
// of the fill.  The attach, the detach, each change of the CPU allocator and
// the two reads of an address read it, and no allocation does.
class GenerationStore {
public:
    GenerationStore() noexcept { static_cast<void>(held_.fill()); }

    GenerationStore(const GenerationStore&) = delete("one allocator lives in the process");
    GenerationStore& operator=(const GenerationStore&) = delete("one allocator lives in the process");

    [[nodiscard]] GenerationState& state() noexcept { return *held_.get(); }

private:
    ::foundation::core::Immortal<GenerationState> held_{};
};

// The state of the process.  The first call builds it, one time, also when
// two threads call at one time: the build of a static local is thread-safe.
[[nodiscard]] GenerationState& the_generation_state() noexcept {
    static GenerationStore store;
    return store.state();
}

// True when the calling thread is the thread of the sessions: no claim of a
// Vigil lives, or the calling thread holds the live claims (the threads of
// storage_generation.h).  A linear scan of the records of the brands.
[[nodiscard]] bool is_session_thread() noexcept {
    return ::foundation::effects::host::ProducerClaim<crucible::Vigil>::can_caller_use_brand();
}

// Ends the process when the calling thread is not the thread of the sessions.
// Only the op of a Vigil calls a change, on the producer thread of the Vigil.
void require_session_thread() noexcept { CRUCIBLE_FATAL_INVARIANT(is_session_thread()); }

// Starts a new period of the allocator (the periods of storage_generation.h).
void begin_period() noexcept { g_allocator_follow.epoch.store_release(g_allocator_follow.epoch.load_acquire() + 1); }

// The next change of the CPU allocator comes at an op of a Vigil in the mode
// next.
void change_at(crucible::ContextMode next) noexcept {
    g_allocator_follow.switch_mode.store_release(static_cast<uint8_t>(next));
}

// Starts a new period in which the CPU allocator follows no Vigil.
void end_follow() noexcept {
    begin_period();
    g_allocator_follow.switch_mode.store_release(kNoAllocatorSwitch);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[deleter-doors-take]: the deleter and the doors take and give the allocators and the data of PyTorch")

void delete_generation_allocation(void* data) noexcept {
    if (data == nullptr) return;
    // An allocation with a trailer exists only after an inner allocator with
    // a raw deleter, and so does a raw free through this deleter.
    const c10::DeleterFnPtr inner_raw = the_generation_state().allocator.inner_raw_deleter();
    CRUCIBLE_FATAL_INVARIANT(inner_raw != nullptr);
    inner_raw(data);
}

// The priority of the CPU allocator of PyTorch is private.  A set with a
// priority below it changes nothing, and a set at or above it takes.  So the
// first priority that takes is the priority of the prior allocator, and each
// change and the detach put that allocator back at that priority.  O(256) sets
// at most.  A later session finds the allocator that follows the Vigils, and
// the first op of its Vigil sets the allocator of its mode.
::fixy::Result<bool, SessionRefusal> attach_generation_allocator() noexcept {
    if (!is_session_thread()) return ::fixy::err(SessionRefusal::wrong_thread);
    GenerationState& state = the_generation_state();
    GenerationAllocator& allocator = state.allocator;
    if (state.sessions > 0) {
        ++state.sessions;
        return g_allocator_follow.switch_mode.load_acquire() != kNoAllocatorSwitch;
    }
    c10::Allocator* const prior = c10::GetCPUAllocator();
    if (prior == &allocator) {
        // A library set the generation allocator again with no session, so
        // the allocator of an earlier attach is its inner allocator.  An
        // allocator that never attached has none, and it refuses.
        if (state.prior == nullptr) return false;
        ++state.sessions;
        begin_period();
        change_at(crucible::ContextMode::COMPILED);
        return true;
    }
    // The key of the check words comes before the first allocation of the
    // allocator, one time for the process (g_generation_check_key).
    if (g_generation_check_key.load_acquire() == 0)
        g_generation_check_key.store_release(::foundation::reflect::fmix64(std::bit_cast<uint64_t>(&allocator)) | 1U);
    allocator.set_inner(prior);
    for (uint32_t priority = 0; priority <= UINT8_MAX; ++priority) {
        c10::SetCPUAllocator(&allocator, static_cast<uint8_t>(priority));
        if (c10::GetCPUAllocator() != &allocator) continue;
        state.prior = prior;
        state.priority = static_cast<uint8_t>(priority);
        ++state.sessions;
        begin_period();
        change_at(crucible::ContextMode::COMPILED);
        return true;
    }
    return false;
}

::fixy::Result<::fixy::Unit, SessionRefusal> detach_generation_allocator() noexcept {
    if (!is_session_thread()) return ::fixy::err(SessionRefusal::wrong_thread);
    GenerationState& state = the_generation_state();
    if (state.sessions == 0) return ::fixy::Unit{};
    --state.sessions;
    if (state.sessions > 0) return ::fixy::Unit{};
    if (c10::GetCPUAllocator() == &state.allocator) c10::SetCPUAllocator(state.prior, state.priority);
    end_follow();
    return ::fixy::Unit{};
}

// The two sets take, because each one is at the priority that the attach
// found, and no other set came between them.  A CPU allocator that is neither
// of the two belongs to a library, and it stays.  A record keeps the period of
// the replay before it, so the ops after a divergence read the storages of the
// parent of the divergent op with the key that the parent gave them.
void change_cpu_allocator(crucible::ContextMode mode) noexcept {
    require_session_thread();
    GenerationState& state = the_generation_state();
    if (state.sessions == 0) {
        end_follow();
        return;
    }
    GenerationAllocator& allocator = state.allocator;
    c10::Allocator* const current = c10::GetCPUAllocator();
    if (mode == crucible::ContextMode::RECORD) {
        if (current == state.prior) c10::SetCPUAllocator(&allocator, state.priority);
        change_at(crucible::ContextMode::COMPILED);
        return;
    }
    if (current == &allocator) c10::SetCPUAllocator(state.prior, state.priority);
    begin_period();
    change_at(crucible::ContextMode::RECORD);
}

uint64_t generation_allocator_address() noexcept { return std::bit_cast<uint64_t>(&the_generation_state().allocator); }

uint64_t generation_inner_address() noexcept {
    return std::bit_cast<uint64_t>(the_generation_state().allocator.inner());
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::vessel
