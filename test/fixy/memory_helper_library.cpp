// The two shared libraries of test_memory_helper_library.cpp, which holds no code of the base itself.  Each one
// holds the base, as a library of the PyTorch vessel does.
//
//   has_helper_with_no_thread_of_the_base()
//                                      takes memory past the limit in a process whose threads all come from the
//                                      program, and gives one when the memory helper started
//   start_memory_helper_of_library()   starts a thread of the base and joins it, as a Vigil does.  Then it takes
//                                      memory past the limit and gives it back, so the memory helper of the
//                                      process starts.  The library calls no door that turns it on.  Gives one
//                                      when the helper started, or when the process has one core
//   has_helper_after_its_looks()       holds memory past the limit for some looks of the helper at the first
//                                      thread, and gives one when the helper still runs
//   the constructor                    only with MEMORY_HELPER_IN_CONSTRUCTOR.  It runs under the lock of the
//                                      loader.  It turns the helper on and starts it, waits until the helper
//                                      gave the memory back, and turns it off, so no start, no step and no end
//                                      needs that lock

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Spans.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace eff = ::foundation::effects;
namespace pages = ::fixy::pages;

// The bytes of two classes, so the first take of each one maps memory.  The library writes none of them.
constexpr ::fixy::ByteCount kPastTheLimit{std::size_t{256} << 20};
constexpr ::fixy::ByteCount kWithNoThread{std::size_t{512} << 20};
static_assert(kPastTheLimit >= pages::kAutomaticStartBytes && kWithNoThread > kPastTheLimit);

[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_setter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }
constexpr std::uint64_t kDecay = 1000000;

[[nodiscard]] alloc::NodeSpan take_span(::fixy::ByteCount bytes) noexcept {
    pages::set_memory_helper_decay(::fixy::TestRunnerCtx{eff::testing::test()}, ::foundation::os::Nanoseconds{kDecay});
    return alloc::mint_node_span(eff::testing::test().alloc, alloc::SpanRequest{bytes, ::foundation::os::Placement{}})
        .expect("the host maps a span of the library");
}

#if defined(MEMORY_HELPER_IN_CONSTRUCTOR)
[[gnu::constructor]] void start_and_end_the_helper() noexcept;

void start_and_end_the_helper() noexcept {
    pages::set_memory_helper(grant_setter(), pages::MemoryHelper::on);
    static_cast<void>(take_span(kPastTheLimit));
    while (alloc::process_held_memory.held() >= pages::kHelperEndBytes)
        CRUCIBLE_SPIN_PAUSE;
    pages::set_memory_helper(grant_setter(), pages::MemoryHelper::off);
}
#endif

}  // namespace

extern "C" [[gnu::visibility("default")]] std::uint64_t has_helper_with_no_thread_of_the_base() noexcept;
extern "C" [[gnu::visibility("default")]] std::uint64_t start_memory_helper_of_library() noexcept;
extern "C" [[gnu::visibility("default")]] std::uint64_t has_helper_after_its_looks() noexcept;

std::uint64_t has_helper_with_no_thread_of_the_base() noexcept {
    static_cast<void>(take_span(kWithNoThread));
    return pages::memory_helper_counts().starts != 0 ? 1 : 0;
}

std::uint64_t start_memory_helper_of_library() noexcept {
    ::fixy::thread::mint_owned_thread(grant_setter(), ::fixy::thread::ThreadOptions{}, [] noexcept {})
        .expect("the host starts a thread of the library")
        .join();
    static_cast<void>(take_span(kPastTheLimit));
    pages::MemoryHelperCounts const counts = pages::memory_helper_counts();
    return counts.starts != 0 || counts.cores == pages::HelperCores::one ? 1 : 0;
}

std::uint64_t has_helper_after_its_looks() noexcept {
    pages::set_memory_helper(grant_setter(), pages::MemoryHelper::on);
    alloc::NodeSpan const held = take_span(kPastTheLimit);
    // The helper looks after each decay time.
    static_cast<void>(::fixy::time::mint_bounded_sleep<100 * kDecay>(grant_setter()).sleep_for(100 * kDecay));
    return pages::has_memory_helper() ? 1 : 0;
}
