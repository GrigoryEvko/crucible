// Tests of run_beside_rights of fixy/os/ThreadTasks.h: one thread for each right of a list, whose
// body gives back the proof that the right ended.  The tsan preset runs the same binary.

#include "thread_right.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "../door_keys.h"

namespace {

namespace eff = ::foundation::effects;
namespace thread = ::fixy::thread;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::core::Atomic;
using ::foundation::os::Errno;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

struct Gate final {};
using Ticket = ::fixy_test::thread_right::Ticket<Gate>;

// A list of count tickets with the numbers from first on.
template <std::size_t Max>
[[nodiscard]] ::fixy::FixedList<Ticket, Max> tickets_from(std::uint32_t first, std::uint32_t count) noexcept {
    ::fixy::FixedList<Ticket, Max> tickets{};
    for (std::uint32_t at = 0; at < count; ++at)
        static_cast<void>(tickets.append(Ticket{first + at}).expect("the list has room for each ticket"));
    return tickets;
}

// Starts a thread for each of count tickets.  The continuation waits until each ticket ended, so the
// call ends only if the bodies run beside it.  The ticket of the thread k has the number 100 + k.
template <std::size_t Max>
void test_each_thread_gets_its_right(std::uint32_t count) noexcept {
    StarterCtx const ctx{eff::testing::bg()};
    Atomic<std::uint32_t> ended{0};
    Atomic<std::uint64_t> index_sum{0};
    Atomic<bool> has_wrong_right{false};
    auto body = [&ended, &index_sum, &has_wrong_right](thread::BesideIndex index, Ticket ticket,
                                                       auto const& own_ctx) noexcept {
        // The context of the body has the row of the call, and it names no thread.
        using OwnCtx = std::remove_cvref_t<decltype(own_ctx)>;
        static_assert(std::same_as<eff::row_type_of_t<OwnCtx>, eff::row_type_of_t<StarterCtx>>);
        static_assert(eff::CtxOfThread<OwnCtx, eff::calling_thread>);
        if (ticket.number() != 100 + index.raw()) has_wrong_right.store_release(true);
        static_cast<void>(index_sum.fetch_add_acq_rel(index.raw()));
        return std::move(ticket).end_at(ended);
    };
    auto waits_for_each = [&ended, count]() noexcept {
        while (ended.load_acquire() != count)
            CRUCIBLE_SPIN_PAUSE;
        return count;
    };
    std::uint32_t const continued =
        thread::run_beside_rights(ctx, thread::ThreadOptions{}, tickets_from<Max>(100, count), body, waits_for_each)
            .match([](std::uint32_t value) noexcept { return value; },
                   [](auto /*refusal*/) noexcept -> std::uint32_t {
                       ::fixy::fatal("the door starts a thread for each ticket");
                   });
    CRUCIBLE_TEST_ASSERT(kTest, continued == count && ended.load_acquire() == count);
    CRUCIBLE_TEST_ASSERT(kTest, !has_wrong_right.load_acquire());
    CRUCIBLE_TEST_ASSERT(kTest, index_sum.load_acquire() == std::uint64_t{count} * (count - (count != 0)) / 2);
}

// A refused option starts no thread.  The rights and the continuation come back, in the order of
// the call, and a second call takes them.
void test_a_refused_start_gives_the_rights_back() noexcept {
    StarterCtx const ctx{eff::testing::bg()};
    Atomic<std::uint32_t> ended{0};
    Atomic<bool> has_wrong_right{false};
    auto body = [&ended, &has_wrong_right](thread::BesideIndex index, Ticket ticket, auto const&) noexcept {
        if (ticket.number() != 7 + index.raw()) has_wrong_right.store_release(true);
        return std::move(ticket).end_at(ended);
    };
    auto continues = [&ended]() noexcept { return ended.load_acquire() <= 3; };
    bool const is_second_started =
        thread::run_beside_rights(ctx, thread::ThreadOptions{.guard_bytes = 0}, tickets_from<4>(7, 3), body, continues)
            .match([](bool) noexcept -> bool { ::fixy::fatal("the door refuses a guard of zero bytes"); },
                   [&ctx, &body, &ended](auto refusal) noexcept -> bool {
                       CRUCIBLE_TEST_ASSERT(kTest, refusal.error == Errno::einval && ended.load_acquire() == 0);
                       auto [rights, continuation] = std::move(refusal.parts);
                       CRUCIBLE_TEST_ASSERT(kTest, rights.size() == 3);
                       return thread::run_beside_rights(ctx, thread::ThreadOptions{}, std::move(rights), body,
                                                        continuation)
                           .match([](bool value) noexcept { return value; },
                                  [](auto /*again*/) noexcept -> bool {
                                      ::fixy::fatal("the door starts a thread for each right that came back");
                                  });
                   });
    CRUCIBLE_TEST_ASSERT(kTest, is_second_started && ended.load_acquire() == 3 && !has_wrong_right.load_acquire());
}

// Under OneCpuEach the thread of the right k takes only the CPU k of the mask, modulo the count of
// its CPUs, as each thread of the other doors does.  Four rights on a mask of two CPUs take the
// first CPU, the second one, and the two again.  An even count tells the order from its reverse.
void test_the_thread_of_a_right_takes_the_cpu_of_its_index() noexcept {
    StarterCtx const ctx{eff::testing::bg()};
    constexpr auto kReadAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>;
    AffinityMask const allowed = ::fixy::sched::read_affinity(ctx, kReadAffinity).expect("the test reads its CPUs");
    if (allowed.popcount() < 2) return;
    ::fixy::CpuIndex const first = allowed.first().expect("the mask holds two CPUs");
    ::fixy::CpuIndex const last = allowed.last().expect("the mask holds two CPUs");
    AffinityMask const first_alone = AffinityMask::single(::fixy::wrapping_narrow<std::uint16_t>(first.raw()));
    AffinityMask const last_alone = AffinityMask::single(::fixy::wrapping_narrow<std::uint16_t>(last.raw()));
    thread::ThreadOptions const options{
        .affinity = ::foundation::algebra::lattices::AffinityLattice::join(first_alone, last_alone),
        .placement = thread::ThreadPlacement::OneCpuEach,
    };
    Atomic<std::uint32_t> ended{0};
    Atomic<std::uint32_t> placed{0};
    auto body = [&ended, &placed, first_alone, last_alone, kReadAffinity](thread::BesideIndex index, Ticket ticket,
                                                                          auto const& own_ctx) noexcept {
        AffinityMask const own = ::fixy::sched::read_affinity(own_ctx, kReadAffinity).expect("a thread reads its CPUs");
        if (own == (index.raw() % 2 == 0 ? first_alone : last_alone)) static_cast<void>(placed.fetch_add_acq_rel(1));
        return std::move(ticket).end_at(ended);
    };
    thread::run_beside_rights(ctx, options, tickets_from<4>(0, 4), body, []() noexcept {})
        .match([](::fixy::Unit) noexcept {},
               [](auto /*refusal*/) noexcept { ::fixy::fatal("the door starts four threads on two CPUs"); });
    CRUCIBLE_TEST_ASSERT(kTest, ended.load_acquire() == 4 && placed.load_acquire() == 4);
}

}  // namespace

int main() {
    test_each_thread_gets_its_right<4>(3);
    test_each_thread_gets_its_right<4>(4);
    test_each_thread_gets_its_right<4>(0);
    test_each_thread_gets_its_right<1>(1);
    // A host has more CPUs than padded_list_limit.
    test_each_thread_gets_its_right<224>(224);
    test_a_refused_start_gives_the_rights_back();
    test_the_thread_of_a_right_takes_the_cpu_of_its_index();
    return 0;
}
