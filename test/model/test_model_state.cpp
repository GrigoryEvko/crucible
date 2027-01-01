// Each execution of the model checker starts from the same memory, and it stops
// before a call that would take state from outside.
//
// The first programs read the state that an earlier execution changed: a static, a
// thread_local of each thread, and a block of the heap.  Each of them fails when the
// runtime leaves one change in place.  Then come the wrong uses of a block that the
// heap of the runtime finds, the hooks for the end of a thread, and the calls that
// the runtime does not model, such as a map of memory and a read of the clock.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Mmap.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/Vdso.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
namespace perm = ::foundation::permissions;
using model::Cell;
using model::expect_failure;
using enum ::foundation::core::detail::WordOrder;

// Two threads whose steps give the search more than one execution.
void run_two_steps(model::Run run) noexcept {
    Cell x{};
    Cell y{};
    run.threads(
        [&]() noexcept {
            x.store<release>(1);
            static_cast<void>(y.load<acquire>());
        },
        [&]() noexcept {
            y.store<release>(1);
            static_cast<void>(x.load<acquire>());
        });
}

// The statics and the thread_locals.

std::uint32_t executions_of_program = 0;
thread_local std::uint32_t executions_of_thread = 0;

void run_with_state(model::Run run) noexcept {
    static std::uint32_t starts = 0;
    run.require(executions_of_program == 0, "a static has the value of an earlier execution");
    run.require(starts == 0, "a static of a function has the value of an earlier execution");
    run.require(executions_of_thread == 0, "a thread_local has the value of an earlier execution");
    ++executions_of_program;
    ++starts;
    ++executions_of_thread;
    Cell turn{};
    auto work = [&]() noexcept {
        run.require(executions_of_thread == 0, "a thread_local has the value of a different thread");
        ++executions_of_thread;
        static_cast<void>(turn.add<acq_rel>(1));
        run.require(executions_of_thread == 1, "two threads have one thread_local");
    };
    run.threads(work, work);
    run.require(executions_of_thread == 1, "a started thread changed the thread_local of the body");
    run_two_steps(run);
}

// The program changes a static between two searches.  Each execution of a search starts from the
// value of that time, and the end of the search puts it back.
std::uint32_t searches_of_program = 0;

void check_statics_between_searches() noexcept {
    for (std::uint32_t search = 1; search <= 3; ++search) {
        ++searches_of_program;
        model::explore("a static between two searches", model::Limits{}, [search](model::Run run) noexcept {
            run.require(searches_of_program == search, "a search starts from the statics of a different time");
            searches_of_program = 0;
            run_two_steps(run);
        });
        if (searches_of_program != search) ::fixy::fatal("the end of a search did not put a static back");
    }
}

// The heap.

enum class BlockUse : std::uint8_t {
    // The flag gives the order, and the block goes back after the threads.
    correct,
    free_before_the_read,
    free_with_no_order,
    two_frees,
    read_after_the_end,
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[model-heap-blocks]: a base type refuses these wrong uses of a block, so the program takes the block with malloc")
[[nodiscard]] unsigned char* take_one_byte() noexcept { return static_cast<unsigned char*>(__builtin_malloc(1)); }

template <BlockUse Use>
void run_block(model::Run run) noexcept {
    static unsigned char* block = nullptr;
    Cell flag{};
    Cell last{};
    run.threads(
        [&]() noexcept {
            block = take_one_byte();
            *block = 7;
            flag.store<release>(1);
            if constexpr (Use == BlockUse::free_before_the_read) __builtin_free(block);
            // The relaxed load of last gives no order with the read of the reader.
            if constexpr (Use == BlockUse::free_with_no_order)
                if (last.load<relaxed>() == 1) __builtin_free(block);
        },
        [&]() noexcept {
            if (flag.load<acquire>() == 0) return;
            constexpr std::size_t kPlace = Use == BlockUse::read_after_the_end ? 1 : 0;
            run.require(block[kPlace] == 7, "the reader sees the flag and not the value of the block");
            last.store<relaxed>(1);
        });
    if constexpr (Use == BlockUse::correct || Use == BlockUse::two_frees) __builtin_free(block);
    if constexpr (Use == BlockUse::two_frees) __builtin_free(block);
}

// A block has the same address and the same bytes in each execution, also when the
// execution before it gave no block back.
void run_first_block(model::Run run, std::uint64_t& address) noexcept {
    unsigned char* const block = take_one_byte();
    auto const here = reinterpret_cast<std::uint64_t>(block);
    run.require(address == 0 || address == here, "a block has a different address in a later execution");
    run.require(*block == 0xA5, "a block has the bytes of an earlier execution");
    address = here;
    *block = 1;
    run_two_steps(run);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The end of a thread.

std::uint32_t hooks_that_ran = 0;

void count_first_hook() noexcept { hooks_that_ran = hooks_that_ran * 10 + 1; }
void count_second_hook() noexcept { hooks_that_ran = hooks_that_ran * 10 + 2; }

// The hooks of a thread run at its end, in the order of their places.  The join of the
// thread then sees what they did.
void run_exit_hooks(model::Run run) noexcept {
    run.threads([&]() noexcept {
        os::run_at_thread_exit(os::ThreadExitPlace::second_probe, &count_second_hook)
            .expect("the runtime keeps a hook");
        os::run_at_thread_exit(os::ThreadExitPlace::first_probe, &count_first_hook).expect("the runtime keeps a hook");
        run.require(hooks_that_ran == 0, "a hook ran before the end of its thread");
    });
    run.require(hooks_that_ran == 12, "the hooks of a thread did not run in their order");
    run_two_steps(run);
}

// The record of a thread is a second value of the one key of the base.  It takes the place of the
// first value, and its call runs the hooks from before it and after it.
struct Record final {
    std::uint32_t digit = 3;
};
void count_record(Record const& record) noexcept { hooks_that_ran = hooks_that_ran * 10 + record.digit; }
constinit Record last_record{};
constexpr ::foundation::core::ErasedCall kRecord = ::foundation::core::ErasedCall::of<&count_record>(last_record);

void run_exit_record(model::Run run) noexcept {
    run.threads([]() noexcept {
        os::run_at_thread_exit(os::ThreadExitPlace::first_probe, &count_first_hook).expect("the runtime keeps a hook");
        os::run_last_at_thread_exit(kRecord).expect("the runtime keeps a record");
        os::run_at_thread_exit(os::ThreadExitPlace::second_probe, &count_second_hook)
            .expect("the runtime keeps a hook");
    });
    run.require(hooks_that_ran == 123, "the record of a thread did not run one time after the hooks");
    run_two_steps(run);
}

// The calls that leave the program.

using MapCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

struct ModelRegion final {
    using permission_row = eff::Row<>;
};

using WriteAnon = ::fixy::atom::mmap::with_prot<::fixy::mmap::prot::WriteCopy>;
using Anonymous = ::fixy::atom::mmap::with_share<::fixy::mmap::share::Anonymous>;

void run_map(model::Run) noexcept {
    MapCtx const ctx{eff::testing::test()};
    auto owner = perm::mint_permission_root<ModelRegion>();
    [[maybe_unused]] auto const region =
        ::fixy::mmap::mint_mmap_anon<WriteAnon, Anonymous>(ctx, owner, ::fixy::ByteCount{std::size_t{4096}})
            .expect("the execution stops before the map")
            .consume();
    ::foundation::linear::drop(std::move(owner));
}
void run_clock(model::Run) noexcept { static_cast<void>(os::read_kernel_clock(1).is_ok()); }
void run_clock_of_the_kernel(model::Run) noexcept { static_cast<void>(os::read_clock_by_system_call(1).is_ok()); }

void run_counter_of_the_core(model::Run) noexcept { static_cast<void>(os::read_spin_counter()); }

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[model-wrong-address]: the program reads an address that no page has")
void run_wrong_address(model::Run run) noexcept {
    auto const* const place = reinterpret_cast<std::uint32_t const volatile*>(std::uint64_t{64});
    run.require(*place == 0, "the read gives a value");
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// A contract of the program that does not hold is a failure of the execution.
void run_broken_contract(model::Run run) noexcept {
    Cell flag{};
    run.threads([&]() noexcept { flag.store<release>(1); },
                [&]() noexcept { CRUCIBLE_FATAL_INVARIANT(flag.load<acquire>() == 0); });
}

}  // namespace

int main() {
    model::explore("the state of an execution", model::Limits{}, run_with_state);
    check_statics_between_searches();
    std::uint64_t address = 0;
    model::explore("the first block of an execution", model::Limits{},
                   [&address](model::Run run) noexcept { run_first_block(run, address); });
    model::explore("the hooks of a thread", model::Limits{}, run_exit_hooks);
    model::explore("the record of a thread", model::Limits{}, run_exit_record);

    model::explore("a block of the heap", model::Limits{}, run_block<BlockUse::correct>);
    expect_failure("a free before a read", "an access to a block after its free",
                   run_block<BlockUse::free_before_the_read>);
    expect_failure("a free with no order", "a data race: a free", run_block<BlockUse::free_with_no_order>);
    expect_failure("two frees of one block", "a free of a block that is not live", run_block<BlockUse::two_frees>);
    expect_failure("a read after the end of a block", "an access outside each block",
                   run_block<BlockUse::read_after_the_end>);

    expect_failure("a map of memory", "the program calls mmap", run_map);
    expect_failure("a read of the clock", "the program calls read_kernel_clock", run_clock);
    expect_failure("a system call for the clock", "the program calls clock_gettime", run_clock_of_the_kernel);
    expect_failure("a read of the counter of the core", "the program reads the counter of the core",
                   run_counter_of_the_core);
    model::explore("a counter that stands still", {.is_counter_still = true}, [](model::Run run) noexcept {
        run.require(os::read_spin_counter() == 0 && os::read_spin_counter() == 0, "the counter does not stand still");
    });
    expect_failure("a wrong address", "the program makes an access to memory that it does not have", run_wrong_address);
    expect_failure("a broken contract", "the program ended the process", run_broken_contract);
    // After the search, the program reads the counter again.
    if (os::read_spin_counter() == 0) ::fixy::fatal("the counter of the core stands at zero");
    return 0;
}
