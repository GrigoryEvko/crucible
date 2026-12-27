// Tests of the holders of the bodies of the thread doors (the holders of a
// body of fixy/os/ThreadTasks.h): no door mints a key.  A body builds its
// holder in place, or owns a Box of a class that holds one, and opens its
// frames.  A body that borrows a holder of the caller runs while the caller
// waits, two bodies read one holder through references to const, and a stage
// reads one through its handle.  The fixtures neg_holder_frame_* hold each
// route that would open a second frame of a holder whose frame is open.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace fc = ::foundation::core;
namespace ft = ::fixy::thread;

struct HolderBrand final {};
using Holder = fc::Keyed<fc::FixedArray<int, 4>, HolderBrand>;

// A class that holds a holder as a member, which a body owns through a Box.
struct LedgerBrand final {};
struct Ledger {
    fc::Keyed<fc::FixedArray<int, 4>, LedgerBrand> counts{};
};

// Adds one to the element at position 1 of the holder.
void bump_second(Holder& holder) noexcept {
    holder.with_mut([](auto run) noexcept {
        auto element = run.get_mut(1).expect("the holder holds four elements");
        *element += 1;
    });
}

// The value of a joined call of one body that gives an int, or 0 for an error.
int value_of(fc::Result<fc::Record<int>, ::foundation::os::Errno> const& joined) noexcept {
    return joined.match([](fc::Record<int> const& values) noexcept { return values.at(fc::index<0>()); },
                        [](::foundation::os::Errno const&) noexcept { return 0; });
}

// A joined body builds its holder in place and opens a frame of it.
void test_joined_body_builds_its_holder(::fixy::BgLoadCtx const& ctx) {
    auto body = []() noexcept {
        auto holder = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
        holder.with_mut([](auto run) noexcept {
            auto element = run.get_mut(1).expect("the holder holds four elements");
            *element = 7;
        });
        return holder.read(fc::index<1>());
    };
    CRUCIBLE_FATAL_INVARIANT(value_of(ft::run_joined(ctx, ft::ThreadOptions{}, std::move(body))) == 7);
}

// A body takes the context and builds two holders, and two bodies run at the
// same time, each with its own holders.
void test_context_and_two_holders(::fixy::BgLoadCtx const& ctx) {
    auto first = [](auto const&) noexcept {
        auto holder = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
        auto other = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
        holder.with_mut([](auto run) noexcept {
            auto element = run.get_mut(0).expect("the holder holds four elements");
            *element = 3;
        });
        other.with_mut([](auto run) noexcept {
            auto element = run.get_mut(0).expect("the holder holds four elements");
            *element = 4;
        });
        return holder.read(fc::index<0>()) + other.read(fc::index<0>());
    };
    auto second = []() noexcept {
        auto holder = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
        holder.with_mut([](auto run) noexcept {
            auto element = run.get_mut(0).expect("the holder holds four elements");
            *element = 5;
        });
        return holder.read(fc::index<0>());
    };
    auto const joined = ft::run_joined(ctx, ft::ThreadOptions{}, std::move(first), std::move(second));
    CRUCIBLE_FATAL_INVARIANT(joined.match(
        [](fc::Record<int, int> const& values) noexcept {
            return values.at(fc::index<0>()) == 7 && values.at(fc::index<1>()) == 5;
        },
        [](::foundation::os::Errno const&) noexcept { return false; }));
}

// True when run_joined takes a body of the type that the caller names as an
// lvalue.
template <typename Body>
concept JoinsAnLvalueBody =
    requires(::fixy::BgLoadCtx const& ctx, Body& body) { ft::run_joined(ctx, ft::ThreadOptions{}, body); };

// Two copies of one body are two objects, and each builds its own holder.
// One object given two times as an lvalue does not compile:
// neg_thread_run_joined_one_body_two_times.
void test_two_copies_of_one_body(::fixy::BgLoadCtx const& ctx) {
    auto body = []() noexcept {
        auto holder = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
        holder.with_mut([](auto run) noexcept {
            auto element = run.get_mut(3).expect("the holder holds four elements");
            *element += 1;
        });
        return holder.read(fc::index<3>());
    };
    static_assert(!JoinsAnLvalueBody<decltype(body)>);
    auto const joined = ft::run_joined(ctx, ft::ThreadOptions{}, auto{body}, auto{body});
    CRUCIBLE_FATAL_INVARIANT(joined.match(
        [](fc::Record<int, int> const& values) noexcept {
            return values.at(fc::index<0>()) == 1 && values.at(fc::index<1>()) == 1;
        },
        [](::foundation::os::Errno const&) noexcept { return false; }));
}

// A body of run_beside builds its holder in place.  The continuation gets no
// holder of the body.
void test_beside_body_builds_its_holder(::fixy::BgLoadCtx const& ctx) {
    auto body = []() noexcept {
        auto holder = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
        holder.with_mut([](auto run) noexcept {
            auto element = run.get_mut(2).expect("the holder holds four elements");
            *element = 9;
        });
        return holder.read(fc::index<2>());
    };
    auto const beside = ft::run_beside(ctx, ft::ThreadOptions{}, std::move(body), [] noexcept {});
    CRUCIBLE_FATAL_INVARIANT(
        beside.match([](fc::Record<int, fc::Unit> const& values) noexcept { return values.at(fc::index<0>()) == 9; },
                     [](::foundation::os::Errno const&) noexcept { return false; }));
}

// A joined body owns a Box of a class with a holder member, opens the object
// of the Box, and opens a frame of the holder in it.
void test_joined_body_owns_a_box_of_a_holder(::fixy::BgLoadCtx const& ctx) {
    fc::Box<Ledger> ledger = fc::mint_box<Ledger>(::foundation::effects::testing::test().alloc);
    auto body = [ledger = std::move(ledger)]() mutable noexcept {
        auto [count, back] = fc::with_mut(std::move(ledger), [](Ledger& object) noexcept {
            object.counts.with_mut([](auto run) noexcept {
                auto element = run.get_mut(0).expect("the holder holds four elements");
                *element = 11;
            });
            return object.counts.read(fc::index<0>());
        });
        ledger = std::move(back);
        return count;
    };
    CRUCIBLE_FATAL_INVARIANT(value_of(ft::run_joined(ctx, ft::ThreadOptions{}, std::move(body))) == 11);
}

// One joined body borrows a holder of the caller and opens its frame: the
// caller waits in the join, so the holder has one writer at a time, and no
// frame of it is open on the caller.
void test_joined_body_borrows_a_holder_of_the_caller(::fixy::BgLoadCtx const& ctx) {
    Holder holder{};
    auto body = [&holder]() noexcept { bump_second(holder); };
    CRUCIBLE_FATAL_INVARIANT(ft::run_joined(ctx, ft::ThreadOptions{}, std::move(body)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(holder.read(fc::index<1>()) == 1);
}

// Two joined bodies read one holder through references to const while the
// caller waits.  No body writes it.
void test_two_bodies_read_one_holder(::fixy::BgLoadCtx const& ctx) {
    Holder holder{};
    bump_second(holder);
    Holder const& readable = holder;
    auto first = [&readable]() noexcept { return readable.read(fc::index<1>()); };
    auto second = [&readable]() noexcept { return readable.read(fc::index<1>()); };
    auto const joined = ft::run_joined(ctx, ft::ThreadOptions{}, std::move(first), std::move(second));
    CRUCIBLE_FATAL_INVARIANT(joined.match(
        [](fc::Record<int, int> const& values) noexcept {
            return values.at(fc::index<0>()) == 1 && values.at(fc::index<1>()) == 1;
        },
        [](::foundation::os::Errno const&) noexcept { return false; }));
}

// The handles of a stage that reads a holder of the caller through a reference
// to const.
struct ReadChannel {};
struct ReadingConsumer {
    using channel_type = ReadChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    Holder const& holder;
    [[nodiscard]] fc::Option<int> try_pop() noexcept { return fc::Option<int>::some(1); }
};
struct ReadingProducer {
    using channel_type = ReadChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

constexpr cc::keeps_cpus_of_starter kForegroundStage{"a foreground stage of this test sets no mask"};

[[= kForegroundStage]] void reading_stage(ReadingConsumer&& in, ReadingProducer&&) noexcept {
    CRUCIBLE_FATAL_INVARIANT(in.holder.read(fc::index<1>()) == 1);
}

// A stage reads a holder of the caller through a reference to const.  The
// pipeline parks its caller while the stage runs, run directly and inside one
// joined body, so no writer runs beside the stage.  The writers beside such a
// stage do not compile: neg_stage_reads_beside_a_writer and
// neg_stage_reads_while_a_body_writes.
void test_stage_reads_a_holder_of_the_caller() {
    Holder holder{};
    bump_second(holder);
    ::fixy::HotFgCtx stage_ctx = ::foundation::effects::testing::foreground();
    ::fixy::BgDrainCtx const coordinator{::foundation::effects::testing::bg()};
    auto direct = cc::mint_pipeline(
        coordinator, cc::mint_stage<&reading_stage>(stage_ctx, ReadingConsumer{holder}, ReadingProducer{}));
    CRUCIBLE_FATAL_INVARIANT(std::move(direct).run(coordinator).is_ok());
    // A stage names the context of the thread that mints it, so the joined
    // body mints its pipeline on its own thread, from the foreground context
    // of that thread.
    auto body = [&holder](auto const& run_ctx) noexcept {
        ::fixy::HotFgCtx const joined_stage_ctx = ::foundation::effects::testing::foreground();
        auto joined = cc::mint_pipeline(
            run_ctx, cc::mint_stage<&reading_stage>(joined_stage_ctx, ReadingConsumer{holder}, ReadingProducer{}));
        CRUCIBLE_FATAL_INVARIANT(std::move(joined).run(run_ctx).is_ok());
    };
    CRUCIBLE_FATAL_INVARIANT(ft::run_joined(coordinator, ft::ThreadOptions{}, std::move(body)).is_ok());
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    test_stage_reads_a_holder_of_the_caller();
    test_joined_body_builds_its_holder(ctx);
    test_context_and_two_holders(ctx);
    test_two_copies_of_one_body(ctx);
    test_beside_body_builds_its_holder(ctx);
    test_joined_body_owns_a_box_of_a_holder(ctx);
    test_joined_body_borrows_a_holder_of_the_caller(ctx);
    test_two_bodies_read_one_holder(ctx);
    return 0;
}
