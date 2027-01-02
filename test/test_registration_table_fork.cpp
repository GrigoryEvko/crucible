// A fork beside a write of a registration table of the process (the fork of crucible/RegistrationSeal.h).
//
//   - The first write of the process begins when a fork is at its first prepare hook.  The fork waits for the end of the
//     section, and the child writes the table with no wait.
//   - A thread stands in the write section of a table while the process forks.  The fork waits for the end of the
//     section.  So the child finds an open table, and it registers, seals and reads with no wait.
//   - The writer of the producer claim of a Vigil registers names while the process forks again and again.  It waits for
//     each fork, no fork ends the process, and the parent has each name.  Each child has a whole table.
//   - A writer and a seal that come while a fork holds the tables wait for its end.  The table then takes the write, and the
//     seal closes it.
//   - Two seals wait for a writer that stands in the section, and both find a sealed table.
//   Each of these waits sleeps until the holder of the table wakes it.  The kernel refuses its sleeps that a time ends.
//   - A fork of a process with a sealed table leaves it sealed in the child and in the parent.
//
// A child that waits for a writer of its parent never ends by itself.  The wait for each child has a limit, and a child
// that reaches it is red.

#include <crucible/CKernel.h>
#include <crucible/RegistrationSeal.h>
#include <crucible/SchemaTable.h>
#include <crucible/Vigil.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/FutexWords.h>

#include "filtered_call.h"

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;

using ::fixy::TestRunnerCtx;
using CountCell = ::fixy::Atomic<std::uint32_t>;

constexpr TestRunnerCtx kTest{::foundation::effects::testing::test()};
[[nodiscard]] constexpr crucible::VigilFgCtx grant_foreground() noexcept {
    return ::foundation::effects::testing::foreground<crucible::Vigil>();
}

// The longest time of a child, which has some calls to make.
constexpr fp::WaitLimit kChildLimit{30000};

constinit CountCell is_in_the_section{0};
constinit CountCell is_fork_over{0};
constinit CountCell is_end_due{0};
// The cells of the case with a first write (let_the_first_write_begin).
constinit CountCell is_first_write_due{0};
constinit CountCell is_first_write_let{0};
// The cells of the case with a held fork (stand_in_the_fork).
constinit CountCell is_hold_due{0};
constinit CountCell is_fork_holding{0};
constinit CountCell is_waiter_over{0};
constinit CountCell was_waiter_over_in_the_fork{0};
constinit CountCell has_table_taken{0};

void wait_for(CountCell const& word) noexcept {
    while (word.load_acquire() == 0)
        CRUCIBLE_SPIN_PAUSE;
}

// Runs body in a child of a fork, which must end by itself with no error.
template <class Body>
void require_clean_child(Body const& body) {
    fp::Child child = fp::spawn_child(kTest, body).expect("the test starts a child");
    is_fork_over.store_release(1);
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kChildLimit).expect("the test waits for its child");
    bool const is_clean = !report.is_ended_at_limit() && report.is_exit_with(0);
    if (!is_clean) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child wrote:\n{}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_clean);
}

// The hash of the entry of a number, which no other test hash meets.
[[nodiscard]] crucible::SchemaHash hash_of(std::uint32_t number) noexcept {
    return crucible::SchemaHash{std::uint64_t{0x5EED} << 32U | (number + 1U)};
}

[[nodiscard]] bool registers(std::uint32_t number) noexcept {
    return crucible::register_schema_hash(grant_foreground(),
                                          ::fixy::mint_tagged<::fixy::tags::source::External>(hash_of(number)),
                                          crucible::CKernelId::EWISE_ADD);
}

[[nodiscard]] crucible::CKernelTable& kernel_table() noexcept { return crucible::global_ckernel_table; }

// Holds the write section of the table until the fork is over.  A fork that waits for the section is over only after the
// end of the section, so the writer leaves after kMostNaps short sleeps.  A fork that does not wait finds the writer in
// the section at each time.
template <class Table>
void stand_in_the_section(Table& table) noexcept {
    constexpr std::uint64_t kNapNanos = 1000000;
    constexpr std::uint32_t kMostNaps = 200;
    bool const has_entered = table.try_enter_write_section(kTest).match(
        [](crucible::WriteSection<Table> /*section*/) noexcept {
            is_in_the_section.store_release(1);
            auto const nap = ::fixy::time::mint_bounded_sleep<kNapNanos>(kTest);
            for (std::uint32_t taken = 0; taken < kMostNaps && is_fork_over.load_acquire() == 0; ++taken)
                static_cast<void>(nap.sleep_for(kNapNanos));
            return true;
        },
        [] noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, has_entered);
}

// The prepare hook of the case with a first write.  The case registers it after the start of the process, so it runs
// before the prepare of the tables.  It lets the writer begin, and it goes on when the writer is in the section.
void let_the_first_write_begin() noexcept {
    if (is_first_write_due.exchange_acq_rel(0) == 0) return;
    is_first_write_let.store_release(1);
    wait_for(is_in_the_section);
}

// No write of a table comes before this case, so the case is the first one of the process.
void a_first_write_beside_a_fork_is_whole() {
    ::foundation::os::register_fork_hooks(::foundation::os::ForkHooks{.prepare = &let_the_first_write_begin})
        .expect("the C library registers the hook of the test");
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto writer = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                      wait_for(is_first_write_let);
                      stand_in_the_section(crucible::late_schema_table);
                      wait_for(is_fork_over);
                  }).expect("the host starts the writer");
    is_first_write_due.store_release(1);
    require_clean_child([] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::late_schema_table.try_enter_write_section(kTest).is_some());
    });
    std::move(writer).join();
    CRUCIBLE_TEST_ASSERT(kTest, crucible::late_schema_table.try_enter_write_section(kTest).is_some());
    ::fixy::check::pass(kTest, "  a_first_write_beside_a_fork_is_whole: PASSED\n");
}

// Table is one table of the process, so the body of the thread captures nothing.
template <auto& Table>
void fork_beside_a_writer_of() {
    is_in_the_section.store_release(0);
    is_fork_over.store_release(0);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    // The writer lives until the fork is over.  ThreadSanitizer reports a thread that ended before the fork, and that no
    // join took, as a leak of the child.
    auto writer = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                      stand_in_the_section(Table);
                      wait_for(is_fork_over);
                  }).expect("the host starts the writer");
    wait_for(is_in_the_section);
    require_clean_child([] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, !Table.is_sealed());
        CRUCIBLE_TEST_ASSERT(kTest, Table.try_enter_write_section(kTest).is_some());
        Table.seal(kTest);
        CRUCIBLE_TEST_ASSERT(kTest, Table.is_sealed());
    });
    std::move(writer).join();
    CRUCIBLE_TEST_ASSERT(kTest, !Table.is_sealed() && Table.try_enter_write_section(kTest).is_some());
}

void a_fork_waits_for_each_writer() {
    fork_beside_a_writer_of<crucible::global_schema_table>();
    fork_beside_a_writer_of<crucible::late_schema_table>();
    fork_beside_a_writer_of<crucible::global_ckernel_table>();
    ::fixy::check::pass(kTest, "  a_fork_waits_for_each_writer: PASSED\n");
}

// The entries of the kernel table are in the order of their hashes, and each one has its kernel.
void require_whole_table(std::uint32_t least) noexcept {
    std::uint32_t const count = kernel_table().count();
    CRUCIBLE_TEST_ASSERT(kTest, count >= least);
    for (std::uint32_t number = 0; number < count; ++number)
        CRUCIBLE_TEST_ASSERT(kTest, kernel_table().classify(hash_of(number)) == crucible::CKernelId::EWISE_ADD);
}

void a_writer_of_a_vigil_waits_for_each_fork() {
    constexpr std::uint32_t kForks = 40;
    constexpr std::uint32_t kEntries = 200;
    is_end_due.store_release(0);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto writer = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                      // Each entry comes one time, and then the writer writes the same entries again.
                      for (std::uint32_t turn = 0; turn < kEntries || is_end_due.load_acquire() == 0; ++turn)
                          CRUCIBLE_TEST_ASSERT(kTest, registers(turn % kEntries));
                  }).expect("the host starts the writer");
    for (std::uint32_t fork = 0; fork < kForks; ++fork)
        require_clean_child([] noexcept { require_whole_table(0); });
    is_end_due.store_release(1);
    std::move(writer).join();
    require_whole_table(kEntries);
    ::fixy::check::pass(kTest, "  a_writer_of_a_vigil_waits_for_each_fork: PASSED\n");
}

// The prepare hook of the case with a held fork.  Its start step comes before the one of the tables
// (stand_in_each_fork), so it runs after the prepare of the tables, and each table is held then.  It lets the waiter
// begin, and it keeps the fork there for some short sleeps.
void stand_in_the_fork() noexcept {
    constexpr std::uint64_t kNapNanos = 1000000;
    constexpr std::uint32_t kNaps = 20;
    if (is_hold_due.load_acquire() == 0) return;
    is_fork_holding.store_release(1);
    auto const nap = ::fixy::time::mint_bounded_sleep<kNapNanos>(kTest);
    for (std::uint32_t taken = 0; taken < kNaps; ++taken)
        static_cast<void>(nap.sleep_for(kNapNanos));
    was_waiter_over_in_the_fork.store_release(is_waiter_over.load_acquire());
}

// Prepare hooks run in the reverse order of their registration, so this one comes before the step of the tables.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::unshared_handles))]] void
stand_in_each_fork() noexcept {
    ::foundation::os::register_fork_hooks(::foundation::os::ForkHooks{.prepare = &stand_in_the_fork})
        .expect("the C library registers the hook of the test");
}

// From here on, the kernel refuses each futex sleep of this thread that a time ends.  A wait for the holder of a table
// sleeps until the holder wakes it, so it needs no such sleep.  On a host that refuses the filter, the case runs without
// it.
void refuse_timed_sleeps() noexcept {
    static_cast<void>(::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::futex,
                                                     .argument = ::crucible::test::CallArgument::second,
                                                     .value = ::foundation::os::kFutexWaitPrivate,
                                                     .error = ::fixy::some(::foundation::os::Errno::eperm)}));
}

// Calls Use on a second thread while a fork holds the tables.  Use waits for the end of the fork, and it gives true when
// the table then took its call.  The table of the child is open, and it takes a write.
template <auto Use>
void use_a_table_in_a_held_fork() {
    is_fork_holding.store_release(0);
    is_waiter_over.store_release(0);
    has_table_taken.store_release(0);
    is_hold_due.store_release(1);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto waiter = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                      wait_for(is_fork_holding);
                      refuse_timed_sleeps();
                      has_table_taken.store_release(Use() ? 1U : 0U);
                      is_waiter_over.store_release(1);
                  }).expect("the host starts the waiter");
    require_clean_child([] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::late_schema_table.try_enter_write_section(kTest).is_some());
    });
    is_hold_due.store_release(0);
    std::move(waiter).join();
    CRUCIBLE_TEST_ASSERT(kTest, was_waiter_over_in_the_fork.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, has_table_taken.load_acquire() == 1);
}

[[nodiscard]] bool writes_the_late_table() noexcept {
    return crucible::late_schema_table.try_enter_write_section(kTest).is_some();
}

// The write of the writer of a producer claim, which goes into the kernel table.
[[nodiscard]] bool registers_a_kernel() noexcept { return registers(0); }

[[nodiscard]] bool seals_the_late_table() noexcept {
    crucible::late_schema_table.seal(kTest);
    return crucible::late_schema_table.is_sealed();
}

// The seal comes last, because the late table takes no write after it.
void a_writer_and_a_seal_wait_for_a_fork() {
    use_a_table_in_a_held_fork<&writes_the_late_table>();
    use_a_table_in_a_held_fork<&registers_a_kernel>();
    use_a_table_in_a_held_fork<&seals_the_late_table>();
    ::fixy::check::pass(kTest, "  a_writer_and_a_seal_wait_for_a_fork: PASSED\n");
}

// A writer stands in the section of the kernel table for many times the spin of a wait, and two threads want to seal the
// table.  Each of them sleeps until the writer leaves.
void two_seals_wait_for_a_writer() {
    is_in_the_section.store_release(0);
    is_fork_over.store_release(0);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const seal = [] noexcept {
        wait_for(is_in_the_section);
        refuse_timed_sleeps();
        kernel_table().seal(kTest);
        CRUCIBLE_TEST_ASSERT(kTest, kernel_table().is_sealed());
    };
    auto writer = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                      stand_in_the_section(kernel_table());
                  }).expect("the host starts the writer");
    auto first = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, seal)
                     .expect("the host starts the first seal");
    auto second = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, seal)
                      .expect("the host starts the second seal");
    std::move(writer).join();
    std::move(first).join();
    std::move(second).join();
    CRUCIBLE_TEST_ASSERT(kTest, kernel_table().try_enter_write_section(kTest).is_none());
    ::fixy::check::pass(kTest, "  two_seals_wait_for_a_writer: PASSED\n");
}

void a_fork_keeps_a_sealed_table() {
    kernel_table().seal(kTest);
    require_clean_child([] noexcept { CRUCIBLE_TEST_ASSERT(kTest, kernel_table().is_sealed()); });
    CRUCIBLE_TEST_ASSERT(kTest, kernel_table().is_sealed());
    ::fixy::check::pass(kTest, "  a_fork_keeps_a_sealed_table: PASSED\n");
}

}  // namespace

int main() {
    a_first_write_beside_a_fork_is_whole();
    a_fork_waits_for_each_writer();
    a_writer_of_a_vigil_waits_for_each_fork();
    a_writer_and_a_seal_wait_for_a_fork();
    two_seals_wait_for_a_writer();
    a_fork_keeps_a_sealed_table();
    ::fixy::check::pass(kTest, "test_registration_table_fork: PASSED\n");
    return 0;
}
