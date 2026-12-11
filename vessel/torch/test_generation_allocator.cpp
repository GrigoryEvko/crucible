// The arms of the generation allocator (storage_generation.h) that no public
// ATen path reaches today:
//
//     no-raw-deleter   an inner allocator with no raw deleter: each allocation
//                      passes through untouched, with no trailer, and the
//                      generation allocator has no raw deleter either
//     context-differs  an inner allocator whose allocation has a context that
//                      is not its data: the allocation passes through
//                      untouched, with no trailer
//     shrink           a storage of the generation allocator whose size shrinks
//                      in place (StorageImpl::set_nbytes): its generation is
//                      unknown, and the read of the trailer stays inside the
//                      block.  The old size gives the known generation back
//
// The inner allocator of the generation allocator is set one time for the
// process, so each arm runs in a process of its own: the first argument names
// the arm.  The process ends with 0 when the arm holds, and 1 otherwise.  The
// test holds no object of static storage duration.

#include "storage_generation.h"

#include <fixy/Core.h>

#include <c10/core/Allocator.h>
#include <c10/core/CPUAllocator.h>
#include <c10/core/StorageImpl.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[generation-allocator-inner]: the test gives the generation allocator inner allocators of c10")

namespace {

using crucible::vessel::attach_generation_allocator;
using crucible::vessel::detach_generation_allocator;

// The checks of one arm, and the count of the checks that failed.
struct Checks {
    int failures = 0;

    void check(bool holds, ::fixy::TextView what) {
        if (holds) return;
        ++failures;
        ::fixy::report(::fixy::Sink::Err, "FAIL: {}\n", what);
    }
};

// The bytes before the data of an allocation of ContextDiffers, where its
// context starts.
inline constexpr std::size_t kContextBytes = 64;

// The free of an allocation of the fake allocators: the free of its context,
// which is the first byte of the block.
void free_block(void* context) noexcept { std::free(context); }

// An inner allocator with no raw deleter.
struct NoRawDeleter final : c10::Allocator {
    c10::DataPtr allocate(std::size_t bytes) override {
        void* const data = std::malloc(bytes);
        return c10::DataPtr{data, data, &free_block, c10::Device{c10::DeviceType::CPU}};
    }
    void copy_data(void* destination, const void* source, std::size_t count) const override {
        default_copy_data(destination, source, count);
    }
};

// An inner allocator with a raw deleter, whose allocation has a context that
// is not its data: the context is the first byte of the block, and the data
// starts kContextBytes after it.
struct ContextDiffers final : c10::Allocator {
    c10::DataPtr allocate(std::size_t bytes) override {
        void* const block = std::malloc(bytes + kContextBytes);
        return c10::DataPtr{static_cast<char*>(block) + kContextBytes, block, &free_block,
                            c10::Device{c10::DeviceType::CPU}};
    }
    [[nodiscard]] c10::DeleterFnPtr raw_deleter() const override { return &free_block; }
    void copy_data(void* destination, const void* source, std::size_t count) const override {
        default_copy_data(destination, source, count);
    }
};

// Gives true when the generation allocator follows the Vigils after its
// attach.
[[nodiscard]] bool attach() {
    return attach_generation_allocator().match([](bool following) noexcept { return following; },
                                               [](auto) noexcept { return false; });
}

// Sets fake as the CPU allocator, then attaches the generation allocator over
// it, so fake is its inner allocator.
void attach_over(Checks& checks, c10::Allocator& fake) {
    c10::SetCPUAllocator(&fake, 1);
    checks.check(attach(), "the generation allocator attaches over the fake allocator");
}

void run_no_raw_deleter(Checks& checks) {
    NoRawDeleter fake{};
    attach_over(checks, fake);
    c10::Allocator* const generation = c10::GetCPUAllocator();
    const c10::DataPtr data = generation->allocate(100);
    checks.check(data.get_deleter() == &free_block, "an allocation with no raw deleter passes through untouched");
    checks.check(generation->raw_deleter() == nullptr, "the generation allocator has no raw deleter over it");
    static_cast<void>(detach_generation_allocator());
}

void run_context_differs(Checks& checks) {
    ContextDiffers fake{};
    attach_over(checks, fake);
    c10::Allocator* const generation = c10::GetCPUAllocator();
    const c10::DataPtr data = generation->allocate(100);
    checks.check(data.get_deleter() == &free_block,
                 "an allocation whose context is not its data passes through untouched");
    checks.check(data.get_context() != data.get(), "the passed allocation keeps its own context");
    static_cast<void>(detach_generation_allocator());
}

void run_shrink(Checks& checks) {
    checks.check(attach(), "the generation allocator attaches over the CPU allocator of PyTorch");
    c10::Allocator* const generation = c10::GetCPUAllocator();
    constexpr std::size_t kBytes = 1000;
    c10::StorageImpl storage{c10::StorageImpl::use_byte_size_t{}, c10::SymInt{static_cast<int64_t>(kBytes)}, generation,
                             true};
    checks.check(crucible::vessel::generation_of(storage).is_known(), "a new storage has a known generation");
    // The trailer of 1000 bytes is at 1024.  A size of 100 reads at 128,
    // inside the block, where no trailer is.
    storage.set_nbytes(100);
    checks.check(!crucible::vessel::generation_of(storage).is_known(),
                 "a storage that shrank in place has no known generation");
    // A size in the same 64 bytes reads the trailer, and the size of the
    // trailer differs.
    storage.set_nbytes(kBytes - 1);
    checks.check(!crucible::vessel::generation_of(storage).is_known(),
                 "a size inside the last 64 bytes has no known generation");
    storage.set_nbytes(kBytes);
    checks.check(crucible::vessel::generation_of(storage).is_known(),
                 "the size of the allocation gives the generation back");
    static_cast<void>(detach_generation_allocator());
}

}  // namespace

int main(int argc, char** argv) {
    Checks checks{};
    const std::string_view arm = argc > 1 ? std::string_view{argv[1]} : std::string_view{};
    if (arm == "no-raw-deleter")
        run_no_raw_deleter(checks);
    else if (arm == "context-differs")
        run_context_differs(checks);
    else if (arm == "shrink")
        run_shrink(checks);
    else
        checks.check(false, "the first argument names an arm: no-raw-deleter, context-differs or shrink");
    if (checks.failures != 0) return 1;
    ::fixy::report(::fixy::Sink::Out, "test_generation_allocator: each check of the arm passed\n");
    return 0;
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
