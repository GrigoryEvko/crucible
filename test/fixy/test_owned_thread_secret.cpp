// The frame of an owned thread goes back to its heap with no byte of a record that
// holds a secret.
//
// The body moves out of the frame on the owned thread, and the frame ends on the
// thread that joins.  A Secret clears its own value at its end, but the words
// beside it stay in the frame.  So the record of the body also holds a plain word,
// which only the clear of the whole block clears.
//
// The linker gives each call of the raw release door of foundation/core/Heap.h to
// the wrapper of this test, which reads the block before the allocator gets it.  A
// unit that holds the push of a bin itself calls that door only for a full bin (the
// path of foundation/core/Storage.h).  So the test fills the bin of the frame
// between the start and the join.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Secret.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

constexpr std::uint64_t kPlain = 0x1122334455667788U;

// The bytes of the block to read, the blocks of these bytes that the door got, and
// the plain words that they held.
struct Released {
    std::size_t watched = 0;
    std::size_t blocks = 0;
    std::size_t plain_words = 0;
};
constinit Released g_released{};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[block-that-the-door-gets]: the linker gives each release of the raw door to the test, which reads the raw bytes of the block")
extern "C" {
void __real__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(
    void* storage, foundation::alloc::Layout layout) noexcept;
void __wrap__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(
    void* storage, foundation::alloc::Layout layout) noexcept;
void __wrap__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(
    void* storage, foundation::alloc::Layout layout) noexcept {
    if (layout.bytes().raw() == g_released.watched) {
        ++g_released.blocks;
        for (std::size_t at = 0; at + sizeof(kPlain) <= layout.bytes().raw(); at += sizeof(kPlain)) {
            std::size_t equal_bytes = 0;
            for (std::size_t byte = 0; byte < sizeof(kPlain); ++byte) {
                std::uint64_t const read = static_cast<unsigned char const*>(storage)[at + byte];
                equal_bytes += read == (kPlain >> (8 * byte) & 0xFFU) ? 1U : 0U;
            }
            g_released.plain_words += equal_bytes == sizeof(kPlain) ? 1U : 0U;
        }
    }
    __real__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(storage, layout);
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

struct KeyRecord {
    ::fixy::Secret<std::uint64_t> key = ::fixy::mint_secret<std::uint64_t>(0x99AABBCCDDEEFF00U);
    std::uint64_t plain = kPlain;
};

// An object of a count of bytes, for a block of the size class of a frame.
template <std::size_t Bytes>
struct SizedObject final {
    core::FixedArray<std::uint8_t, Bytes> bytes{};
};

// Boxes of the size class of an object of Bytes bytes, as many as two bins of the
// class hold.
template <std::size_t Bytes>
struct BinFiller final {
    static constexpr alloc::SizeClass kClass =
        alloc::class_for(alloc::Layout::of<SizedObject<Bytes>>()).expect("a frame of the test fits a slot");
    static constexpr std::size_t kBoxes = 2 * std::size_t{alloc::bin_capacity(kClass)};

    core::FixedArray<core::Option<core::Box<SizedObject<Bytes>>>, kBoxes> boxes{};

    // Mints each box, and ends boxes until the bin of this thread is full.  The
    // others stay in the filler, so their end does not flush the bin.  In a build
    // whose door is the C library, no bin gets a block, and each box ends.
    void fill_the_bin() noexcept {
        for (core::Index<kBoxes> const row : core::IndexRange<kBoxes>{}) {
            boxes.set(row, core::some(core::mint_box<SizedObject<Bytes>>(eff::testing::test().alloc)));
        }
        for (core::Index<kBoxes> const row : core::IndexRange<kBoxes>{}) {
            if (alloc::current_front().bin_blocks(kClass).raw() == alloc::bin_capacity(kClass)) return;
            boxes.set(row, core::none);
        }
    }
};

// Runs body on an owned thread, and gives what its join gives.  The frame goes back one time,
// and it holds no plain word.
template <class Body>
auto join_a_cleared_frame(::fixy::TestRunnerCtx const& test, Body body) {
    using Frame = ::fixy::thread::detail::owned_frame_<Body>;
    BinFiller<sizeof(Frame)> filler{};
    auto thread = ::fixy::thread::mint_owned_thread(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                    std::move(body))
                      .expect("the host starts the thread of the test");
    filler.fill_the_bin();
    g_released = Released{.watched = sizeof(Frame)};
    auto const expect_a_cleared_frame = [&test]() noexcept {
        CRUCIBLE_TEST_ASSERT(test, g_released.blocks == 1);
        CRUCIBLE_TEST_ASSERT(test, g_released.plain_words == 0);
        g_released = Released{};
    };
    if constexpr (std::is_void_v<decltype(std::move(thread).join())>) {
        std::move(thread).join();
        expect_a_cleared_frame();
    } else {
        auto value = std::move(thread).join();
        expect_a_cleared_frame();
        return value;
    }
}

void frame_of_a_secret_goes_back_cleared(::fixy::TestRunnerCtx const& test) {
    join_a_cleared_frame(test, [record = KeyRecord{}]() noexcept { static_cast<void>(record.plain); });
    ::fixy::check::pass(test, "  frame_of_a_secret_goes_back_cleared: PASSED\n");
}

// The frame of a body that gives a value holds the value beside the secret until the join.  The
// join takes the value out, and the frame goes back with no word of it.
void frame_with_a_value_goes_back_cleared(::fixy::TestRunnerCtx const& test) {
    std::uint64_t const plain = join_a_cleared_frame(test, [record = KeyRecord{}]() noexcept { return record.plain; });
    CRUCIBLE_TEST_ASSERT(test, plain == kPlain);
    ::fixy::check::pass(test, "  frame_with_a_value_goes_back_cleared: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    frame_of_a_secret_goes_back_cleared(test);
    frame_with_a_value_goes_back_cleared(test);
    ::fixy::check::pass(test, "test_owned_thread_secret: PASSED\n");
    return 0;
}
