// The allocator of the CPU tensors over the heap of Crucible (tensor_memory.h).

#include "tensor_memory.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/Quarantine.h>
#include <foundation/core/ForeignBlock.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Effect.h>

#include <c10/core/Allocator.h>
#include <c10/core/CPUAllocator.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::vessel {

namespace {

using ::foundation::core::ForeignAddress;
using ::foundation::core::ForeignBlock;
using ::foundation::core::ForeignBlockBytes;

// The address of a new block of the bytes, or 0 when no block has so many bytes or the host has no memory for them.
[[nodiscard]] ForeignAddress take_block(::foundation::effects::Alloc allocation, std::size_t bytes) noexcept {
    CRUCIBLE_LET_ELSE(count, ForeignBlockBytes::check(bytes), ForeignAddress{0});
    CRUCIBLE_LET_ELSE(block, ::foundation::core::try_mint_foreign_block(allocation, count), ForeignAddress{0});
    return std::move(block).release_to_address();
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[tensor-memory]: PyTorch calls its allocator through virtual functions, and it keeps the address and the deleter of each block")

void end_block(void* first);

class HeapOfTensors final : public c10::Allocator {
public:
    // PyTorch asks for a block in the middle of an op, where no context of Crucible is.  So the object keeps the
    // capability of the open that made it.
    HeapOfTensors(::foundation::effects::Alloc allocation, c10::Allocator& before) noexcept
        : allocation_{allocation}, before_{before} {}

    // The allocator that PyTorch had before this one.
    [[nodiscard]] c10::Allocator& before() const noexcept { return before_; }

    c10::DataPtr allocate(std::size_t bytes) override {
        void* const first = bytes == 0 ? nullptr : std::bit_cast<void*>(take_block(allocation_, bytes));
        // The allocator of before can have memory where the heap has none, because the window of the heap takes at most half
        // of a limited address space.  When it has none either, it tells the profiler and raises its own error.
        if (first == nullptr && bytes != 0) return before_.allocate(bytes);
        if (first != nullptr) c10::profiledCPUMemoryReporter().New(first, bytes);
        return c10::DataPtr{first, first, &end_block, c10::Device{c10::DeviceType::CPU}};
    }
    // raw_deallocate of c10 gives a block back by its address alone, so the context of a block is its address.
    c10::DeleterFnPtr raw_deleter() const override { return &end_block; }
    void copy_data(void* to, void const* from, std::size_t count) const override { default_copy_data(to, from, count); }

private:
    ::foundation::effects::Alloc const allocation_;
    c10::Allocator& before_;
};

// The one object, which never ends, because each storage keeps the address of its allocator.
constinit ::foundation::core::Immortal<HeapOfTensors> heap_of_tensors{};

// oneDNN frees a buffer through the allocator that PyTorch has at the free, so a buffer of before the switch comes here.
// It goes to the allocator that made it, which also tells the profiler.
void end_block(void* first) {
    if (first == nullptr) return;
    ::foundation::core::claim_foreign_block(std::bit_cast<ForeignAddress>(first))
        .match([first](ForeignBlock /*ends with the arm*/) { c10::profiledCPUMemoryReporter().Delete(first); },
               [first] { heap_of_tensors.get()->before().raw_deallocate(first); });
}

void give_the_heap_to_pytorch(::fixy::InitLoadCtx const& init) noexcept {
    HeapOfTensors& allocator = *heap_of_tensors.fill(init.cap().alloc, *c10::GetCPUAllocator());
    // PyTorch writes the address of the object with a plain store, and another thread can read it at once.  The fence puts
    // each field of the object before that store.
    ::fixy::fence_seq_cst();
    // The priority of the allocator of PyTorch is 0, and an equal one takes its place.  An allocator of a higher priority,
    // which another library set, stays.
    c10::SetCPUAllocator(&allocator, 0);
    // PyTorch now ignores each later allocator of a lower priority.  So each buffer of oneDNN with a block of the heap ends
    // in end_block.
    constexpr std::uint8_t kHighestPriority = 255;
    if (c10::GetCPUAllocator() == &allocator) c10::SetCPUAllocator(&allocator, kHighestPriority);
}

// True when the next tensor takes its memory from the heap.
[[nodiscard]] bool has_heap_of_tensors() noexcept {
    return heap_of_tensors.is_filled() && c10::GetCPUAllocator() == &*heap_of_tensors.get();
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

constinit ::fixy::Atomic<bool> is_settled{false};
constinit ::fixy::Atomic<bool> has_told_of_the_difference{false};

// Tells one time in a process that the session gets other memory than its configuration asks for.
CRUCIBLE_COLD void report_difference(bool has_heap) noexcept {
    if (has_told_of_the_difference.exchange_acq_rel(true)) return;
    if (has_heap) {
        ::fixy::report(
            ::fixy::Sink::Err,
            "crucible: the session asks for the memory of PyTorch, but the heap of Crucible gives the memory "
            "of the CPU tensors.  The first session of the process decides.  Set CRUCIBLE_TENSOR_MEMORY "
            "before the first session.\n");
        return;
    }
    ::fixy::report(
        ::fixy::Sink::Err,
        "crucible: CRUCIBLE_TENSOR_MEMORY=1 has no effect, and the CPU tensors keep the memory of their "
        "allocator.  The first session of the process asked for no heap, or another library set an allocator "
        "of a higher priority.  Set the variable before the first session, and set no other allocator.\n");
}

}  // namespace

void settle_tensor_memory(std::uint32_t wanted) noexcept {
    bool const wants_heap = wanted == CRUCIBLE_TENSOR_MEMORY_OF_CRUCIBLE;
    if (!is_settled.exchange_acq_rel(true) && wants_heap) {
        ::fixy::InitLoadCtx const init{::foundation::effects::host::InitOwner::mint_init_context()};
        give_the_heap_to_pytorch(init);
    }
    if (bool const has_heap = has_heap_of_tensors(); has_heap != wants_heap) report_difference(has_heap);
}

}  // namespace crucible::vessel
