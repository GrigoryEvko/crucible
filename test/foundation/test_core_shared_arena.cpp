// Tests of foundation/core/ArenaShare.h, foundation/core/SharedArena.h and
// foundation/core/KeptWord.h: an arena of kernels that some regions and a table name.  Each test
// ends the holders in a different order and reads the kernel of the last one, so AddressSanitizer
// reads an early end of the arena.  Two threads end the last two shares at the same time, and
// ThreadSanitizer reads the end beside each read.

#include <foundation/core/ArenaShare.h>
#include <foundation/core/KeptWord.h>
#include <foundation/core/SharedArena.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>

#include "limited_child.h"
#include "shared_arena_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fc = ::foundation::core;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_bg() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

using Slot = KernelSlot;
using Kept = KernelShare;
using Kernels = fc::SharedArena<KernelTag>;
using Regions = fc::BumpArena<NodeTag>;

template <class Class>
using KeyOf = fc::ArenaBuildKey<NodeTag, Class>;

// A node with a slot in a base, one in a member and two in an array.  A part takes the key of the
// node, so only the node builds one.
struct BaseWithSlot {
    explicit BaseWithSlot(KeyOf<BaseWithSlot> /*key*/) noexcept
        : first{fc::kept_slot_key<BaseWithSlot, NodeTag>{}, *this} {}
    Slot first;
};
struct NodeOfParts final : BaseWithSlot {
    using SlotKey = fc::kept_slot_key<NodeOfParts, NodeTag>;
    struct Part final {
        explicit Part(SlotKey const& key, NodeOfParts const& node) noexcept : second{key, node} {}
        Slot second;
    };
    explicit NodeOfParts(KeyOf<NodeOfParts> key) noexcept
        : BaseWithSlot{std::move(key).for_base<BaseWithSlot>()},
          part{SlotKey{}, *this},
          rest{Part{SlotKey{}, *this}, Part{SlotKey{}, *this}} {}
    Part part;
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[slots-in-a-c-array]: the arena walks a C array part, because no array of the base takes an element that does not move")
    Part rest[2];
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
};

// A node whose constructor builds a second slot on its frame, which no arena has on its list.
struct NodeWithAStray final {
    using SlotKey = fc::kept_slot_key<NodeWithAStray, NodeTag>;
    explicit NodeWithAStray(KeyOf<NodeWithAStray> /*key*/) noexcept : compiled{SlotKey{}, *this} {
        Slot const stray{SlotKey{}, *this};
    }
    Slot compiled;
};

// A kernel of 128 KiB, so some of them fill blocks of each kind of the heap.
struct LargeKernel final {
    fc::FixedArray<std::uint64_t, 16384> words{};
};

// A sanitizer has an allocator of its own, and its calls of the kernel are no calls of the base.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kHasSanitizer = true;
#else
constexpr bool kHasSanitizer = false;
#endif

[[nodiscard]] Kernels make_kernels() noexcept { return fc::mint_shared_arena<KernelTag>(kAlloc, kBlock); }
[[nodiscard]] Regions make_regions() noexcept { return fc::mint_bump_arena<NodeTag>(kBlock); }

[[nodiscard]] bool holds(Slot const& slot, std::uint64_t mark) noexcept {
    auto const seen = slot.observe();
    return seen.match([mark](auto const& kernel) noexcept { return kernel->is_of(mark); },
                      []() noexcept { return false; });
}

// The report of a child that runs body.
template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_child(TestRunnerCtx const& test, Body&& body) noexcept {
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(test, std::forward<Body>(body)).expect("the test starts a child");
    return ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
}

// The writer, the first holder and the region end in this order, and the region still reads its
// kernel.
void test_region_outlives_the_writer(TestRunnerCtx const& test) {
    Regions regions = make_regions();
    auto const node = regions.make<Node>(kAlloc);
    CRUCIBLE_TEST_ASSERT(test, !node->compiled.is_published() && node->compiled.observe().is_none());
    {
        Kernels kernels = make_kernels();
        CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 1);
        Kept kept = kernels.make<Kernel const>(kAlloc, Kernel::of(7));
        CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2);
        node->compiled.publish(std::move(kept));
        CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2);
    }
    CRUCIBLE_TEST_ASSERT(test, holds(node->compiled, 7));
    pass(test, "  region_outlives_the_writer: PASSED\n");
}

// The region ends first and gives its share back, and the writer goes on.
void test_region_gives_its_share_back(TestRunnerCtx const& test) {
    Kernels kernels = make_kernels();
    Kept const kept = kernels.make<Kernel const>(kAlloc, Kernel::of(3));
    {
        Regions regions = make_regions();
        for (std::uint64_t id = 0; id < 100; ++id) {
            auto const node = regions.make<Node>(kAlloc);
            node->id = id;
            // Each second region gets no kernel.
            if (id % 2 == 0) node->compiled.publish(kept.another());
        }
        CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2 + 50);
    }
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2);
    CRUCIBLE_TEST_ASSERT(test, kept.ref()->is_of(3));
    pass(test, "  region_gives_its_share_back: PASSED\n");
}

// A region arena with no node has an empty list.
void test_region_with_no_node(TestRunnerCtx const& test) {
    Regions regions = make_regions();
    auto const run = regions.array(kAlloc, std::size_t{4}, std::uint32_t{1});
    CRUCIBLE_TEST_ASSERT(test, run.size() == 4);
    pass(test, "  region_with_no_node: PASSED\n");
}

// The list holds the slots of a base and of a member.
void test_slots_in_parts(TestRunnerCtx const& test) {
    Kernels kernels = make_kernels();
    {
        Regions regions = make_regions();
        auto const node = regions.make<NodeOfParts>(kAlloc);
        node->first.publish(kernels.make<Kernel const>(kAlloc, Kernel::of(1)));
        node->part.second.publish(kernels.make<Kernel const>(kAlloc, Kernel::of(2)));
        for (NodeOfParts::Part& each : node->rest)
            each.second.publish(kernels.make<Kernel const>(kAlloc, Kernel::of(3)));
        CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 5);
        CRUCIBLE_TEST_ASSERT(test, holds(node->first, 1) && holds(node->part.second, 2));
    }
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 1);
    pass(test, "  slots_in_parts: PASSED\n");
}

// A block of the most bytes of some makes holds each of them, with the entries of their slots.
void test_block_of_some_makes(TestRunnerCtx const& test) {
    constexpr std::size_t kNodes = 64;
    Regions regions = fc::mint_bump_arena<NodeTag>(fc::ArenaBlockSize{
        fc::Quantity<fc::unit::Byte, std::size_t>{kNodes * fc::most_bytes_of_make<NodeOfParts>.raw()}});
    static_cast<void>(regions.make<NodeOfParts>(kAlloc));
    std::size_t const first_block = regions.retained_bytes();
    for (std::size_t made = 1; made < kNodes; ++made)
        static_cast<void>(regions.make<NodeOfParts>(kAlloc));
    CRUCIBLE_TEST_ASSERT(test, regions.retained_bytes() == first_block);
    pass(test, "  block_of_some_makes: PASSED\n");
}

// A node that a frame of a boxed arena builds is on the list too, and a move of the Box moves no
// slot.
void test_slot_of_a_frame(TestRunnerCtx const& test) {
    Kernels kernels = make_kernels();
    {
        fc::Box<Regions> boxed = fc::mint_box<Regions>(kAlloc, kBlock);
        [[maybe_unused]] auto [place, held] =
            fc::with_arena_frame(std::move(boxed), [&kernels](auto& frame) noexcept -> std::uint64_t {
                auto const node = frame.template make<Node>(kAlloc);
                node->compiled.publish(kernels.make<Kernel const>(kAlloc, Kernel::of(9)));
                return node->compiled.is_published() ? 1 : 0;
            });
        CRUCIBLE_TEST_ASSERT(test, place == 1);
        fc::Box<Regions> const moved = std::move(held);
        CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2);
    }
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 1);
    pass(test, "  slot_of_a_frame: PASSED\n");
}

// A moved name holds no share, and an assignment gives the old share back.
void test_moves(TestRunnerCtx const& test) {
    Kernels kernels = make_kernels();
    Kept first = kernels.make<Kernel const>(kAlloc, Kernel::of(4));
    Kept second = kernels.make<Kernel const>(kAlloc, Kernel::of(5));
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 3);
    first = std::move(second);
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2 && first.ref()->is_of(5));
    Kernels writer = std::move(kernels);
    CRUCIBLE_TEST_ASSERT(test, writer.shares() == 2);
    pass(test, "  moves: PASSED\n");
}

// A table on the heap with one word.  It holds the word and the list of the replaced shares, so
// both end with it.
class Table final {
public:
    void put(Kept kept) noexcept { word_.replace(fc::kept_word_key<Table>{}, kAlloc, std::move(kept), replaced_); }
    [[nodiscard]] fc::Option<fc::Ref<Kernel const, KernelTag>> look(this Table const& self
                                                                    CRUCIBLE_LIFETIMEBOUND) noexcept {
        return self.word_.observe();
    }
    void look(this Table const&& self) = delete("a kernel of a temporary table ends with the statement");
    [[nodiscard]] fc::Option<Kept> share() const noexcept { return word_.another(); }
    [[nodiscard]] std::size_t replaced() const noexcept { return replaced_.count(); }

private:
    fc::KeptWord<Kernel const, KernelTag, Table> word_{};
    fc::ReplacedShares replaced_{};
};

[[nodiscard]] bool shows(Table const& table, std::uint64_t mark) noexcept {
    auto const seen = table.look();
    return seen.match([mark](auto const& kernel) noexcept { return kernel->is_of(mark); },
                      []() noexcept { return false; });
}

// The table owns a share of each kernel that it holds or held, and a share of a caller outlives it.
// Each kernel is alone in its arena, so an early release would end the bytes of that kernel.
void test_word_of_a_table(TestRunnerCtx const& test) {
    fc::Option<Kept> kept_longer = fc::none;
    {
        Table table{};
        CRUCIBLE_TEST_ASSERT(test, table.look().is_none() && table.share().is_none());
        for (std::uint64_t mark = 1; mark <= 3; ++mark) {
            table.put(make_kernels().make<Kernel const>(kAlloc, Kernel::of(mark)));
            CRUCIBLE_TEST_ASSERT(test, table.replaced() == mark - 1 && shows(table, mark));
        }
        kept_longer = table.share();
    }
    CRUCIBLE_TEST_ASSERT(test, kept_longer.match([](Kept const& kept) noexcept { return kept.ref()->is_of(3); },
                                                 []() noexcept { return false; }));
    pass(test, "  word_of_a_table: PASSED\n");
}

// Waits until the other thread stores true.
void wait_for(fc::Atomic<bool> const& step) noexcept {
    while (!step.load_acquire())
        CRUCIBLE_SPIN_PAUSE;
}

// A thread holds a kernel while a different one replaces it two times, and the kernel stays.
void test_replace_keeps_the_old_kernel(TestRunnerCtx const& test) {
    Table table{};
    table.put(make_kernels().make<Kernel const>(kAlloc, Kernel::of(1)));
    fc::Atomic<bool> is_held{false};
    fc::Atomic<bool> is_replaced{false};
    [[maybe_unused]] auto [is_whole, count] =
        ::fixy::thread::run_joined_raw_probe(
            grant_bg(), test, "the two threads share a table on purpose", ::fixy::thread::ThreadOptions{},
            [&table, &is_held, &is_replaced]() noexcept {
                auto const old = table.look();
                is_held.store_release(true);
                wait_for(is_replaced);
                return old.match([](auto const& kernel) noexcept { return kernel->is_of(1); },
                                 []() noexcept { return false; });
            },
            [&table, &is_held, &is_replaced]() noexcept {
                wait_for(is_held);
                table.put(make_kernels().make<Kernel const>(kAlloc, Kernel::of(2)));
                table.put(make_kernels().make<Kernel const>(kAlloc, Kernel::of(3)));
                is_replaced.store_release(true);
                return table.replaced();
            })
            .expect("the host starts the two threads");
    CRUCIBLE_TEST_ASSERT(test, is_whole && count == 2 && shows(table, 3));
    pass(test, "  replace_keeps_the_old_kernel: PASSED\n");
}

// Two threads replace the kernel of one word while each one reads it.
void test_replace_beside_a_read(TestRunnerCtx const& test) {
    constexpr std::uint64_t kTurns = 500;
    Table table{};
    table.put(make_kernels().make<Kernel const>(kAlloc, Kernel::of(0)));
    auto const replace_and_read = [&table](std::uint64_t first) noexcept {
        bool is_whole = true;
        for (std::uint64_t turn = first; turn < first + kTurns; ++turn) {
            table.put(make_kernels().make<Kernel const>(kAlloc, Kernel::of(turn)));
            auto const seen = table.look();
            is_whole = is_whole
                    && seen.match(
                        [](auto const& kernel) noexcept {
                            return kernel->is_of(*kernel->words.view().get(0).expect("a kernel has eight words"));
                        },
                        []() noexcept { return false; });
            is_whole = is_whole && table.share().is_some();
        }
        return is_whole;
    };
    [[maybe_unused]] auto [is_first_whole, is_second_whole] =
        ::fixy::thread::run_joined_raw_probe(
            grant_bg(), test, "the two threads share a table on purpose", ::fixy::thread::ThreadOptions{},
            [&replace_and_read]() noexcept { return replace_and_read(1000); },
            [&replace_and_read]() noexcept { return replace_and_read(9000); })
            .expect("the host starts the two threads");
    CRUCIBLE_TEST_ASSERT(test, is_first_whole && is_second_whole);
    CRUCIBLE_TEST_ASSERT(test, table.replaced() == 2 * kTurns);
    pass(test, "  replace_beside_a_read: PASSED\n");
}

// Two threads read their kernels and end the last two shares.  Neither one knows which of them is
// the last holder.
void test_last_shares_on_two_threads(TestRunnerCtx const& test) {
    for (std::uint64_t turn = 0; turn < 200; ++turn) {
        Kernels kernels = make_kernels();
        Kept mine = kernels.make<Kernel const>(kAlloc, Kernel::of(turn));
        Kept yours = mine.another();
        auto read_there = [turn, held = std::move(yours)]() mutable noexcept {
            Kept const last = std::move(held);
            return last.ref()->is_of(turn);
        };
        auto read_here = [turn, held = std::move(mine), writer = std::move(kernels)]() mutable noexcept {
            Kept const last = std::move(held);
            Kernels const ended = std::move(writer);
            return last.ref()->is_of(turn);
        };
        [[maybe_unused]] auto [is_read_there, is_read_here] =
            ::fixy::thread::run_beside(grant_bg(), ::fixy::thread::ThreadOptions{}, std::move(read_there),
                                       std::move(read_here))
                .expect("the host starts a second thread");
        CRUCIBLE_TEST_ASSERT(test, is_read_there && is_read_here);
    }
    pass(test, "  last_shares_on_two_threads: PASSED\n");
}

// Two threads write one count of a shared arena through a share each.
void test_count_that_two_threads_write(TestRunnerCtx const& test) {
    constexpr std::uint64_t kSteps = 1000;
    using Count = fc::Atomic<std::uint64_t>;
    fc::ArenaKept<Count, KernelTag> const count = make_kernels().make<Count>(kAlloc, std::uint64_t{0});
    auto const add = [](fc::ArenaKept<Count, KernelTag> const& held) noexcept {
        for (std::uint64_t step = 0; step < kSteps; ++step)
            static_cast<void>(held.ref()->fetch_add_acq_rel(1));
        return true;
    };
    [[maybe_unused]] auto [is_added_there, is_added_here] =
        ::fixy::thread::run_beside(
            grant_bg(), ::fixy::thread::ThreadOptions{}, [add, held = count.another()]() noexcept { return add(held); },
            [add, held = count.another()]() noexcept { return add(held); })
            .expect("the host starts a second thread");
    CRUCIBLE_TEST_ASSERT(test, is_added_there && is_added_here && count.ref()->load_acquire() == 2 * kSteps);
    pass(test, "  count_that_two_threads_write: PASSED\n");
}

// A child of a fork releases the shares that it can reach.  The share of a holder that the child
// never ends keeps the arena open there, and the parent has its own count.
void test_fork_between_two_releases(TestRunnerCtx const& test) {
    Kernels kernels = make_kernels();
    Kept kept = kernels.make<Kernel const>(kAlloc, Kernel::of(6));
    fc::Option<Kept> second = fc::some(kept.another());
    ::fixy::process::ChildReport const report = run_child(test, [&kernels, &kept, &second]() noexcept {
        second = fc::none;
        CRUCIBLE_FATAL_INVARIANT(kernels.shares() == 2 && kept.ref()->is_of(6));
    });
    ::crucible::test::require_clean_exit(test, report);
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 3);
    second = fc::none;
    CRUCIBLE_TEST_ASSERT(test, kernels.shares() == 2 && kept.ref()->is_of(6));
    pass(test, "  fork_between_two_releases: PASSED\n");
}

// A slot takes one publisher.
void test_second_publish_dies(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = run_child(test, []() noexcept {
        Kernels kernels = make_kernels();
        Regions regions = make_regions();
        auto const node = regions.make<Node>(kAlloc);
        node->compiled.publish(kernels.make<Kernel const>(kAlloc, Kernel::of(1)));
        node->compiled.publish(kernels.make<Kernel const>(kAlloc, Kernel::of(2)));
    });
    ::crucible::test::require_death(test, report, "a second publish into a KeptSlot");
    pass(test, "  second_publish_dies: PASSED\n");
}

// Two threads publish into one slot at the same time.  One of them fills the slot, and the other one
// ends the process.
void test_two_publishes_at_one_time_die(TestRunnerCtx const& test) {
    for (int turn = 0; turn < 8; ++turn) {
        ::fixy::process::ChildReport const report = run_child(test, [&test]() noexcept {
            Kernels kernels = make_kernels();
            Regions regions = make_regions();
            auto const node = regions.make<Node>(kAlloc);
            Kept const kept = kernels.make<Kernel const>(kAlloc, Kernel::of(1));
            fc::Atomic<std::uint32_t> ready{0};
            auto const publish = [node, &kept, &ready]() noexcept {
                Kept mine = kept.another();
                static_cast<void>(ready.fetch_add_acq_rel(1));
                while (ready.load_acquire() != 2)
                    CRUCIBLE_SPIN_PAUSE;
                node->compiled.publish(std::move(mine));
                return true;
            };
            static_cast<void>(::fixy::thread::run_joined_raw_probe(
                                  grant_bg(), test, "the two threads share a slot on purpose",
                                  ::fixy::thread::ThreadOptions{}, [&publish]() noexcept { return publish(); },
                                  [&publish]() noexcept { return publish(); })
                                  .is_ok());
        });
        ::crucible::test::require_death(test, report, "a second publish into a KeptSlot");
        CRUCIBLE_TEST_ASSERT(test, fc::find(report.output(), "WARNING: ThreadSanitizer").is_none());
    }
    pass(test, "  two_publishes_at_one_time_die: PASSED\n");
}

// Only a member function of a node can build a slot outside of the node, and the slot ends the process
// there.
void test_slot_outside_of_its_holder_dies(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = run_child(test, []() noexcept {
        Regions regions = make_regions();
        static_cast<void>(regions.make<NodeWithAStray>(kAlloc));
    });
    ::crucible::test::require_death(test, report, "a KeptSlot outside of its holder");
    pass(test, "  slot_outside_of_its_holder_dies: PASSED\n");
}

// The count of the system calls of a child that runs body, or none on a host that refuses the trace.
template <class Body>
[[nodiscard]] fc::Option<std::uint64_t> count_calls_of(TestRunnerCtx const& test, Body const& body) {
    namespace fp = ::fixy::process;
    auto started = fp::spawn_traced_child(test, fp::TracedMemory::sealed, body);
    using ::foundation::os::Errno;
    if (started.is_err() && started.err().value_or(Errno::eio) == Errno::eperm) return fc::none;
    std::uint64_t calls = 0;
    fp::ChildReport const report =
        fp::trace_within(std::move(started).expect("the host traces the child"), fp::WaitLimit{60000},
                         [&calls](fp::SyscallStop const& stop) noexcept {
                             stop.match([&calls](fp::SyscallEntry const&) noexcept { ++calls; },
                                        [](fp::SyscallExit const&) noexcept {});
                         })
            .expect("the test traces its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    return fc::some(calls);
}

// Keeps the calling thread and its later children on the CPU on which it runs.
void pin_to_one_cpu() noexcept {
    namespace sc = ::fixy::atom::syscall;
    ::fixy::sched::apply_affinity_to_cpu(grant_bg(),
                                         ::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(grant_bg()),
                                         ::fixy::mint_grant_key<sc::SyscallId::sched_setaffinity>(grant_bg()),
                                         ::fixy::sched::read_current_cpu(grant_bg()).expect("the kernel gives the CPU"))
        .expect("the thread can use the CPU on which it runs")
        .keep();
}

// The end of an arena of 16 MiB makes no system call.  One child leaves the last share open at its exit,
// and one ends it before.  A third child makes one call more, which the count sees.  Each child stays on one CPU,
// because the first large block of a thread on another memory node makes some calls for the space of that node
// (foundation/alloc/LargeBlocks.h).
void test_end_makes_no_system_call(TestRunnerCtx const& test) {
    if constexpr (kHasSanitizer) {
        pass(test, "  end_makes_no_system_call: [skipped] the sanitizer has an allocator of its own\n");
        return;
    }
    pin_to_one_cpu();
    auto const fill = []() noexcept {
        Kernels kernels = make_kernels();
        auto last = kernels.make<LargeKernel const>(kAlloc);
        for (int made = 1; made < 128; ++made)
            last = kernels.make<LargeKernel const>(kAlloc);
        CRUCIBLE_FATAL_INVARIANT(kernels.retained_bytes() >= (std::size_t{16} << 20));
        return last;
    };
    fc::Option<std::uint64_t> open = count_calls_of(test, [&test, &fill]() noexcept {
        auto const last = fill();
        ::fixy::process::exit_now(test, 0);
    });
    fc::Option<std::uint64_t> const ended = count_calls_of(test, [&test, &fill]() noexcept {
        { auto const last = fill(); }
        ::fixy::process::exit_now(test, 0);
    });
    fc::Option<std::uint64_t> const with_one_more = count_calls_of(test, [&test, &fill]() noexcept {
        auto const last = fill();
        static_cast<void>(::fixy::process::current_process(test));
        ::fixy::process::exit_now(test, 0);
    });
    if (open.is_none()) {
        pass(test, "  end_makes_no_system_call: [skipped] the host refuses the trace of a child\n");
        return;
    }
    std::uint64_t const calls = std::move(open).expect("the test above found the count");
    CRUCIBLE_TEST_ASSERT(test, ended == fc::some(calls) && with_one_more == fc::some(calls + 1));
    pass(test, "  end_makes_no_system_call: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_region_outlives_the_writer(test);
    test_region_gives_its_share_back(test);
    test_region_with_no_node(test);
    test_slots_in_parts(test);
    test_block_of_some_makes(test);
    test_slot_of_a_frame(test);
    test_moves(test);
    test_word_of_a_table(test);
    test_replace_keeps_the_old_kernel(test);
    test_replace_beside_a_read(test);
    test_last_shares_on_two_threads(test);
    test_count_that_two_threads_write(test);
    test_fork_between_two_releases(test);
    test_second_publish_dies(test);
    test_two_publishes_at_one_time_die(test);
    test_slot_outside_of_its_holder_dies(test);
    test_end_makes_no_system_call(test);
    return 0;
}
