// The record table of foundation/alloc/RecordTable.h over a reservation of
// the test.
//
//   - A build gives the Built of its index, and at() of the Built reads the
//     record that the build made with its arguments.
//   - A commit of a record gives the section from its front up to the end of
//     the step of the record, and no further: a record of the first step
//     commits one step, and a record near the end commits up to the last page
//     of the section.
//   - A build of a record that no commit reached ends the process.
//   - A RecordLink holds a Built or none, and gives back the same Built.
//   - The proof of a record that counts its lives gives its Built back until
//     the life ends, and the generation wraps at 2^32.
//   - A tag with a stride above its record: a commit holds the whole stride,
//     and the tail of a record starts after the record and one stride after
//     the tail of the record before it.
//   - Eight threads build distinct records of one table at the same time, and
//     each record then reads the value of its build.

#include <foundation/alloc/RecordTable.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Transfer.h>
#include <foundation/core/TypeParts.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// A record of the test: 128 bytes, with a value that the test writes after
// the build.
struct Sample final {
    std::uint64_t value = 0;
    core::FixedArray<std::uint8_t, 120> spare{};
};

struct SampleTag final {};
using Table = alloc::RecordTable<Sample, SampleTag>;
using SampleBuilt = alloc::Built<Sample, SampleTag>;
using SampleLink = alloc::RecordLink<Sample, SampleTag>;

constexpr std::size_t kRecords = 8192;
constexpr std::size_t kStride = 128;
constexpr std::size_t kStep = std::size_t{64} << 10;
constexpr std::size_t kThreads = 8;
constexpr std::size_t kRecordsOfThread = kRecords / kThreads;

[[nodiscard]] os::Reservation fresh_reservation() noexcept {
    return os::reserve(core::ByteCount{kRecords * kStride}, os::ReserveAlignment::page)
        .expect("the host reserves the section of the test");
}

[[nodiscard]] alloc::RecordPlace place_of_test() noexcept {
    return alloc::RecordPlace{core::ByteCount{std::size_t{0}}, core::ElementCount{kRecords}, core::ByteCount{kStep}};
}

[[nodiscard]] std::uint64_t value_of(std::size_t index) noexcept { return std::uint64_t{index} * 7919 + 13; }

[[nodiscard]] alloc::RecordIndex index_at(std::size_t index) noexcept {
    return alloc::RecordIndex{core::wrapping_narrow<std::uint32_t>(index)};
}

// Commits the record at the index and builds it.
template <class T, class Tag>
[[nodiscard]] alloc::Built<T, Tag> commit_and_build(alloc::RecordTable<T, Tag> const& table,
                                                    std::size_t index) noexcept {
    table.commit_through(index_at(index)).expect("the host commits the record of the test");
    return table.build(index_at(index));
}

// Builds the record at the index, writes its value, and gives its Built.
[[nodiscard]] core::Result<SampleBuilt, os::Errno> build_with_value(Table const& table, std::size_t index) noexcept {
    CRUCIBLE_TRY(committed, table.commit_through(index_at(index)));
    static_cast<void>(committed);
    SampleBuilt const built = table.build(index_at(index));
    table.view().at(built)->value = value_of(index);
    return built;
}

void build_reads_its_record(TestRunnerCtx const& test) {
    os::Reservation reservation = fresh_reservation();
    Table table{reservation, place_of_test()};
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == 0);
    SampleBuilt const fresh = commit_and_build(table, 1);
    CRUCIBLE_TEST_ASSERT(test, table.view().at(fresh)->value == 0);
    SampleBuilt const first = build_with_value(table, 0).expect("the build of the record 0");
    CRUCIBLE_TEST_ASSERT(test, first.index() == alloc::RecordIndex{0U});
    CRUCIBLE_TEST_ASSERT(test, table.view().at(first)->value == value_of(0) && table.view().at(fresh)->value == 0);
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == kStep);
    // A record past the first step commits the section up to its own step.
    std::size_t const far = kRecords - 1;
    SampleBuilt const last = build_with_value(table, far).expect("the build of a far record");
    CRUCIBLE_TEST_ASSERT(test, table.view().at(last)->value == value_of(far));
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == kRecords * kStride);
    CRUCIBLE_TEST_ASSERT(test, first < last && !(last < first) && !(first == last));
    // A write through the Ref stays in the record.
    table.view().at(first)->value = 99;
    CRUCIBLE_TEST_ASSERT(test, table.view().at(first)->value == 99);
    pass(test, "  build_reads_its_record: PASSED\n");
}

// A build of a record that no commit reached ends the process.  Each record up
// to the committed one builds with no commit of its own.
void build_needs_its_commit(TestRunnerCtx const& test) {
    os::Reservation reservation = fresh_reservation();
    Table table{reservation, place_of_test()};
    ::fixy::check::expect_dies(
        test, [&table] noexcept { static_cast<void>(table.build(index_at(0))); },
        core::TextView{"fatal invariant failed: end_of_(index) <= front_.load_acquire()"});
    constexpr std::size_t kRecordsOfStep = kStep / kStride;
    table.commit_through(index_at(kRecordsOfStep)).expect("the host commits two steps of the test");
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == 2 * kStep);
    SampleBuilt const last = table.build(index_at(2 * kRecordsOfStep - 1));
    CRUCIBLE_TEST_ASSERT(test, table.view().at(last)->value == 0);
    ::fixy::check::expect_dies(
        test, [&table] noexcept { static_cast<void>(table.build(index_at(2 * kRecordsOfStep))); },
        core::TextView{"fatal invariant failed: end_of_(index) <= front_.load_acquire()"});
    pass(test, "  build_needs_its_commit: PASSED\n");
}

void link_gives_back_its_built(TestRunnerCtx const& test) {
    os::Reservation reservation = fresh_reservation();
    Table table{reservation, place_of_test()};
    SampleBuilt const built = build_with_value(table, 5).expect("the build of the record 5");
    SampleLink const none{};
    SampleLink const link{built};
    CRUCIBLE_TEST_ASSERT(test, none.is_none() && !link.is_none() && none < link);
    core::Option<SampleBuilt> const back = link.built();
    CRUCIBLE_TEST_ASSERT(test, back.is_some() && none.built().is_none());
    CRUCIBLE_TEST_ASSERT(test, table.view().at(core::Option<SampleBuilt>{back}.expect("the link holds a Built"))->value
                                   == value_of(5));
    pass(test, "  link_gives_back_its_built: PASSED\n");
}

// A record that counts its lives.  The test ends a life by hand, on one
// thread, so the generation is a plain field.
struct Lived final {
    alloc::LiveGeneration generation{0U};
    core::FixedArray<std::uint8_t, 124> spare{};

    [[nodiscard]] alloc::LiveGeneration live_generation() const noexcept { return generation; }
};

struct LivedTag final {};
using LivedTable = alloc::RecordTable<Lived, LivedTag>;

// The proof of a live record gives its Built back, and the end of a life of
// the record ends the proof.  The proof of the next life is live, and the
// generation wraps at 2^32.
void proof_ends_with_its_life(TestRunnerCtx const& test) {
    os::Reservation reservation = fresh_reservation();
    LivedTable table{reservation, place_of_test()};
    alloc::Built<Lived, LivedTag> const built = commit_and_build(table, 3);
    alloc::CheckedBuilt<Lived, LivedTag> const first = table.view().checked(built);
    CRUCIBLE_TEST_ASSERT(test, first.index() == built.index() && first.generation() == alloc::LiveGeneration{0U});
    CRUCIBLE_TEST_ASSERT(test, table.view().check(first).is_some_and(
                                   [built](alloc::Built<Lived, LivedTag> back) noexcept { return back == built; }));
    table.view().at(built)->generation = alloc::next_generation(table.view().at(built)->generation);
    CRUCIBLE_TEST_ASSERT(test, table.view().check(first).is_none());
    alloc::CheckedBuilt<Lived, LivedTag> const second = table.view().checked(built);
    CRUCIBLE_TEST_ASSERT(test, table.view().check(second).is_some() && !(first == second));
    table.view().at(built)->generation = alloc::LiveGeneration{0xFFFFFFFFU};
    alloc::CheckedBuilt<Lived, LivedTag> const last = table.view().checked(built);
    table.view().at(built)->generation = alloc::next_generation(table.view().at(built)->generation);
    CRUCIBLE_TEST_ASSERT(test, table.view().check(last).is_none());
    CRUCIBLE_TEST_ASSERT(test, table.view().check(first).is_some() && "a proof of 2^32 lives ago reads as live");
    pass(test, "  proof_ends_with_its_life: PASSED\n");
}

// A tag with a stride of two pages over a record of 128 bytes: the tail of a
// record is the rest of its stride.
struct WideTag final {
    static constexpr std::uint64_t stride = std::uint64_t{8} << 10;
};
using WideTable = alloc::RecordTable<Sample, WideTag>;

void commit_holds_the_tail(TestRunnerCtx const& test) {
    constexpr std::size_t kWideRecords = 64;
    os::Reservation reservation =
        os::reserve(core::ByteCount{kWideRecords * WideTag::stride}, os::ReserveAlignment::page)
            .expect("the host reserves the section of the test");
    // The step is one page: 4 KiB on x86-64, and up to 64 KiB on aarch64.
    std::size_t const page = reservation.page_size().raw();
    auto const whole_pages = [page](std::size_t bytes) noexcept { return (bytes + page - 1) / page * page; };
    WideTable const table{reservation, alloc::RecordPlace{core::ByteCount{std::size_t{0}},
                                                          core::ElementCount{kWideRecords}, core::ByteCount{page}}};
    alloc::Built<Sample, WideTag> const first = commit_and_build(table, 0);
    // The commit holds the whole stride of the record: its tail too.
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == whole_pages(WideTag::stride));
    alloc::Built<Sample, WideTag> const second = commit_and_build(table, 1);
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == whole_pages(2 * WideTag::stride));
    std::uint64_t const first_tail = table.view().tail_of(first);
    CRUCIBLE_TEST_ASSERT(test, table.view().tail_of(second) - first_tail == WideTag::stride);
    CRUCIBLE_TEST_ASSERT(test, first_tail == reservation.address_of(reservation.whole()) + sizeof(Sample));
    pass(test, "  commit_holds_the_tail: PASSED\n");
}

// Builds the records of the indexes thread, thread + 8, thread + 16 and so on,
// and keeps their Built tokens.  After the last build, it reads each record
// again.  True when each build held and each record has its value.
[[nodiscard]] bool build_records_of(Table const& table, std::size_t thread) noexcept {
    core::FixedArray<SampleLink, kRecordsOfThread> links{};
    bool is_sound = true;
    for (std::size_t turn = 0; turn < kRecordsOfThread; ++turn) {
        core::Result<SampleBuilt, os::Errno> taken = build_with_value(table, turn * kThreads + thread);
        is_sound = is_sound && taken.is_ok();
        if (taken.is_ok()) {
            links.set(core::Index<kRecordsOfThread>::check(turn).expect("a turn of the thread"),
                      SampleLink{std::move(taken).expect("a built record")});
        }
    }
    for (std::size_t turn = 0; turn < kRecordsOfThread; ++turn) {
        core::Option<SampleBuilt> held =
            links.at(core::Index<kRecordsOfThread>::check(turn).expect("a turn of the thread")).built();
        is_sound =
            is_sound && held.is_some()
            && table.view().at(std::move(held).expect("a built record"))->value == value_of(turn * kThreads + thread);
    }
    return is_sound;
}

// The table that eight threads share, over a reservation of its own.  A body of a
// thread door captures no object that can keep a borrow of a caller (the stores of
// a body of fixy/os/ThreadTasks.h), and a reservation holds an address.  This
// class owns both objects, and no door of it takes or gives a borrow, which the
// compiler checks (synchronized_by_proof of foundation/core/TypeParts.h).
class[[= ::foundation::transfer::synchronized{}]][[= core::synchronized_by_proof{}]] SharedTable final {
    os::Reservation reservation_ = fresh_reservation();
    Table const table_{reservation_, place_of_test()};

public:
    [[nodiscard]] bool build_records(std::size_t thread) const noexcept { return build_records_of(table_, thread); }
    [[nodiscard]] core::ByteCount committed_bytes() const noexcept { return table_.committed_bytes(); }
};

// Eight threads build the records of their own indexes, so each step holds
// records of each thread.  Each thread reads its records after its last build,
// while the other threads still commit steps.
void threads_build_one_table(TestRunnerCtx const& test) {
    SharedTable const table{};
    auto const body_of = [&table](std::size_t thread) noexcept {
        return [&table, thread] noexcept { return table.build_records(thread); };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, body_of(0), body_of(1), body_of(2), body_of(3),
                                   body_of(4), body_of(5), body_of(6), body_of(7))
            .expect("the host starts the threads of the test");
    bool const is_each_built = values.at(::fixy::index<0>()) && values.at(::fixy::index<1>())
                            && values.at(::fixy::index<2>()) && values.at(::fixy::index<3>())
                            && values.at(::fixy::index<4>()) && values.at(::fixy::index<5>())
                            && values.at(::fixy::index<6>()) && values.at(::fixy::index<7>());
    CRUCIBLE_TEST_ASSERT(test, is_each_built);
    CRUCIBLE_TEST_ASSERT(test, table.committed_bytes().raw() == kRecords * kStride);
    pass(test, "  threads_build_one_table: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    build_reads_its_record(test);
    build_needs_its_commit(test);
    link_gives_back_its_built(test);
    proof_ends_with_its_life(test);
    commit_holds_the_tail(test);
    threads_build_one_table(test);
    pass(test, "test_alloc_record_table: PASSED\n");
    return 0;
}
