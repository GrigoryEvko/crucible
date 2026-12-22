// A reader of the snapshot of fixy/concurrent/AtomicSnapshot.h has one whole publish,
// in each execution of some small programs.
//
// The payload has two words, so a copy that a publish overlaps can hold the words of
// two publishes.  A reader never has such a copy, it never goes back to an earlier
// publish, and it sees what the writer did before the publish.  A reader that saw a
// version has that publish or a later one.
//
// Most programs read with try_load.  A load that finds a publish in flight backs off, and
// then each copy of it comes from try_load too, so one program of load is enough.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/core/AtomicWord.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using enum ::foundation::core::detail::WordOrder;

// Two words of one publish.  The number of the publish is in both.
struct Pair final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The maker of the proof of the one writer.  Each program publishes on one thread.
struct SnapshotRole final {};
struct SnapshotOwner final {
    using Proof = ::foundation::SoleWriterProof<SnapshotOwner, SnapshotRole>;
    [[nodiscard]] static constexpr Proof write() noexcept { return {}; }
};
using Snapshot = cc::AtomicSnapshot<Pair, SnapshotOwner::Proof>;

void publish(Snapshot& snapshot, std::uint64_t number) noexcept {
    snapshot.publish(SnapshotOwner::write(), Pair{.first = number, .second = number});
}

// The number of the publish that a try gives, or no value.
[[nodiscard]] ::fixy::Option<std::uint64_t> read_once(model::Run run, Snapshot const& snapshot) noexcept {
    for (Pair const& pair : snapshot.try_load()) {
        run.require(pair.first == pair.second, "a copy has the words of two publishes");
        return ::fixy::some(pair.first);
    }
    return ::fixy::none;
}

// Reads tries of one thread, which go forward through the publishes.
template <int Reads>
void read_forward(model::Run run, Snapshot const& snapshot) noexcept {
    std::uint64_t last = 0;
    for (int turn = 0; turn < Reads; ++turn) {
        for (std::uint64_t const number : read_once(run, snapshot)) {
            run.require(number >= last, "a read gives an earlier publish than the read before it");
            last = number;
        }
    }
}

// Reads tries of one reader during a number of publishes.
template <std::uint64_t Publishes, int Reads>
void run_one_reader(model::Run run) noexcept {
    Snapshot snapshot{};
    run.threads(
        [&]() noexcept {
            for (std::uint64_t number = 1; number <= Publishes; ++number)
                publish(snapshot, number);
        },
        [&]() noexcept { read_forward<Reads>(run, snapshot); });
}

// Two readers, each with Reads tries, during a number of publishes.
template <std::uint64_t Publishes, int Reads>
void run_two_readers(model::Run run) noexcept {
    Snapshot snapshot{};
    auto read = [&]() noexcept { read_forward<Reads>(run, snapshot); };
    run.threads(
        [&]() noexcept {
            for (std::uint64_t number = 1; number <= Publishes; ++number)
                publish(snapshot, number);
        },
        read, read);
}

// A reader that has a publish sees each write before it, also a plain one.
void run_order_of_the_publish(model::Run run) noexcept {
    Snapshot snapshot{};
    std::uint32_t data = 0;
    run.threads(
        [&]() noexcept {
            data = 7;
            publish(snapshot, 1);
        },
        [&]() noexcept {
            for (std::uint64_t const number : read_once(run, snapshot))
                if (number == 1) run.require(data == 7, "a reader has the publish and not the data");
        });
}

// A reader that saw a version has the publish of that version or a later one.
void run_version(model::Run run) noexcept {
    Snapshot snapshot{};
    std::uint32_t data = 0;
    run.threads(
        [&]() noexcept {
            data = 7;
            publish(snapshot, 1);
            publish(snapshot, 2);
        },
        [&]() noexcept {
            std::uint64_t const version = snapshot.version();
            if (version != 0) run.require(data == 7, "a reader has the version and not the data");
            for (std::uint64_t const number : read_once(run, snapshot))
                run.require(number >= version, "a reader has an earlier publish than the version that it saw");
        });
}

// A load waits for the end of a publish, and it always gives a whole one.
void run_waiting_load(model::Run run) noexcept {
    static constexpr ::fixy::BgLoadCtx ctx{::foundation::effects::testing::bg()};
    Snapshot snapshot{};
    run.threads(
        [&]() noexcept {
            publish(snapshot, 1);
            publish(snapshot, 2);
        },
        [&]() noexcept {
            Pair const pair = snapshot.load(ctx);
            run.require(pair.first == pair.second, "a load has the words of two publishes");
        });
}

// Two writers at one time break the rule of the snapshot.
void run_two_writers(model::Run run) noexcept {
    Snapshot snapshot{};
    run.threads([&]() noexcept { publish(snapshot, 1); }, [&]() noexcept { publish(snapshot, 2); },
                [&]() noexcept { static_cast<void>(read_once(run, snapshot)); });
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(4)) {
        case 0:
            return run_one_reader<2, 2>(run);
        case 1:
            return run_two_readers<1, 1>(run);
        case 2:
            return run_order_of_the_publish(run);
        default:
            return run_version(run);
    }
}

// The one order of AtomicSnapshot.h that no program here needs: the second load of the
// counter.  The load of each word before it has acquire order, so the second load
// cannot give a counter from before the words.
//
// The release order of the odd counter is necessary because of version().  A reader can
// read the odd counter of the next publish, and it then knows the publish before it.
constexpr ::fixy::TextView kQuestions{"try_load: load acquire: relaxed\n"};

}  // namespace

int main() {
    expect_success("one reader", run_one_reader<3, 3>);
    expect_success("two readers", run_two_readers<2, 2>);
    expect_success("the order of the publish", run_order_of_the_publish);
    expect_success("a version", run_version);
    // The wait of a load reads the counter of the core only to count the signs of a lost
    // core.  A copy that failed can hold after one pause with no new message.
    expect_success("a load that waits", run_waiting_load, {.idle_pauses = 1, .is_counter_still = true});
    expect_failure("two writers", "a copy has the words of two publishes", run_two_writers);
    expect_orders("AtomicSnapshot.h", kQuestions, run_each_program);
    return 0;
}
