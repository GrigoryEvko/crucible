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

namespace crucible::vessel::tensor_memory {

using ::foundation::core::ForeignAddress;
using ::foundation::core::ForeignBlock;
using ::foundation::core::ForeignBlockBytes;

// The priority of an allocator of PyTorch.  An allocator replaces one of an equal or a lower priority.
enum class AllocatorPriority : std::uint8_t {
    // The priority of the allocator that PyTorch makes.
    of_pytorch = 0,
    highest = 255,
};

// The capability of the open that gave the heap to PyTorch.  PyTorch asks for a block in the middle of an op, where no
// context of Crucible is.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Immortal<::foundation::effects::Alloc> allocation_of_open{};

// The address of a new block of the bytes, the address 0 for no byte, or none when no block has so many bytes or the host
// has no memory for them.
[[nodiscard]] static ::fixy::Option<ForeignAddress> take_block(std::size_t bytes) noexcept {
    if (bytes == 0) return ::fixy::some(ForeignAddress{0});
    CRUCIBLE_LET_ELSE(count, ForeignBlockBytes::check(bytes), ::fixy::none);
    CRUCIBLE_LET_ELSE(block, ::foundation::core::try_mint_foreign_block(*allocation_of_open.get(), count),
                      ::fixy::none);
    return ::fixy::some(std::move(block).release_to_address());
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[tensor-memory]: PyTorch calls its allocator through virtual functions, and it keeps the address and the deleter of each block")

static void end_block(void* first);

// The memory of a tensor of the bytes: the block of the heap, or memory of the allocator of before.  That allocator can
// have memory where the heap has none, because the window of the heap takes at most half of a limited address space.  When
// it has none either, it tells the profiler and raises its own error.
[[nodiscard]] static c10::DataPtr data_of(::fixy::Option<ForeignAddress> const& block, std::size_t bytes,
                                          c10::Allocator& before) {
    return block.match(
        [bytes](ForeignAddress const& address) {
            void* const first = std::bit_cast<void*>(address);
            // The profiler passes over a tensor of no byte.
            c10::profiledCPUMemoryReporter().New(first, bytes);
            return c10::DataPtr{first, first, &end_block, c10::Device{c10::DeviceType::CPU}};
        },
        [bytes, &before] { return before.allocate(bytes); });
}

class HeapOfTensors final : public c10::Allocator {
public:
    explicit HeapOfTensors(c10::Allocator& before) noexcept : before_{before} {}

    // The allocator that PyTorch had before this one.
    [[nodiscard]] c10::Allocator& before() const noexcept { return before_; }

    c10::DataPtr allocate(std::size_t bytes) override { return data_of(take_block(bytes), bytes, before_); }
    // raw_deallocate of c10 gives a block back by its address alone, so the context of a block is its address.
    c10::DeleterFnPtr raw_deleter() const override { return &end_block; }
    void copy_data(void* to, void const* from, std::size_t count) const override { default_copy_data(to, from, count); }

private:
    c10::Allocator& before_;
};

// The one object of the process, which never ends, because each storage keeps the address of its allocator.  PyTorch has
// one CPU allocator in a process.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Immortal<HeapOfTensors> heap_of_tensors{};

// oneDNN frees a buffer through the allocator that PyTorch has at the free, so a buffer of before the switch comes here.
// It goes to the allocator that made it, which also tells the profiler.  The null address of a buffer of no byte goes
// there too, as it does in a process with no switch.
static void end_block(void* first) {
    ::foundation::core::claim_foreign_block(std::bit_cast<ForeignAddress>(first))
        .match([first](ForeignBlock /*ends with the arm*/) { c10::profiledCPUMemoryReporter().Delete(first); },
               [first] { heap_of_tensors.get()->before().raw_deallocate(first); });
}

// Makes the one object beside the allocator that PyTorch has.
static void make_heap_of_tensors() noexcept { static_cast<void>(heap_of_tensors.fill(*c10::GetCPUAllocator())); }
// Offers the one object to PyTorch, which keeps an allocator of a higher priority.
static void offer_heap_of_tensors(AllocatorPriority priority) noexcept {
    c10::SetCPUAllocator(&*heap_of_tensors.get(), std::to_underlying(priority));
}
// True when PyTorch has the one object.
[[nodiscard]] static bool has_pytorch_the_heap() noexcept { return c10::GetCPUAllocator() == &*heap_of_tensors.get(); }

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// True after the first session of the process.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::Atomic<bool> is_settled{false};
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::Atomic<bool> has_told_of_the_difference{false};

static void give_the_heap_to_pytorch(::fixy::InitLoadCtx const& init) noexcept {
    static_cast<void>(allocation_of_open.fill(init.cap().alloc));
    make_heap_of_tensors();
    // PyTorch writes the address of the object with a plain store, and another thread can read it at once.  The fence puts
    // the two fills before that store.
    ::fixy::fence_seq_cst();
    // An allocator of a higher priority, which another library set, stays.
    offer_heap_of_tensors(AllocatorPriority::of_pytorch);
    // PyTorch now ignores each later allocator of a lower priority.  So each buffer of oneDNN with a block of the heap ends
    // in end_block.
    if (has_pytorch_the_heap()) offer_heap_of_tensors(AllocatorPriority::highest);
}

// Tells one time in a process that the session gets other memory than its configuration asks for.
CRUCIBLE_COLD static void report_difference(bool has_heap) noexcept {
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
        "crucible: the CPU tensors do not get their memory from the heap of Crucible.  The first session of the "
        "process asked for the memory of PyTorch, or another library set an allocator of a higher priority.  Set no "
        "other allocator, or set CRUCIBLE_TENSOR_MEMORY=0 before the first session to keep the memory of PyTorch.\n");
}

}  // namespace crucible::vessel::tensor_memory

namespace crucible::vessel {

void TensorMemoryStep::settle_tensor_memory(std::uint32_t wanted) noexcept {
    bool const wants_heap = wanted == CRUCIBLE_TENSOR_MEMORY_OF_CRUCIBLE;
    if (!tensor_memory::is_settled.exchange_acq_rel(true) && wants_heap) {
        ::fixy::InitLoadCtx const init{::foundation::effects::host::InitOwner::mint_init_context()};
        tensor_memory::give_the_heap_to_pytorch(init);
    }
    // True when the next tensor takes its memory from the heap.
    bool const has_heap = tensor_memory::heap_of_tensors.is_filled() && tensor_memory::has_pytorch_the_heap();
    if (has_heap != wants_heap) tensor_memory::report_difference(has_heap);
}

}  // namespace crucible::vessel
