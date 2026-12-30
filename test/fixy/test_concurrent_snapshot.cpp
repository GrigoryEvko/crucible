// What fixy/concurrent/AtomicSnapshot.h claims, checked at run time.
//
// The stress cases put one writer against several readers.  A seqlock
// with the wrong memory ordering passes every single-threaded case, so
// only a case with real interleavings can catch it.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/AtomicSnapshot.h>

#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/effects/Effect.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using ::fixy::concurrent::AtomicSnapshot;
using ::fixy::concurrent::SnapshotValue;

// The one writer of each snapshot of the test (the owner of the proof of its
// writer).  Each case publishes from one thread at a time through it.
template <class Payload>
class TestWriter;
struct PublishRole {};
template <class Payload>
using TestSnapshot = AtomicSnapshot<Payload, ::foundation::SoleWriterProof<TestWriter<Payload>, PublishRole>>;

template <class Payload>
class TestWriter {
public:
    // Publishes value into snapshot as its one writer.
    static void publish(TestSnapshot<Payload>& snapshot, Payload const& value) noexcept {
        snapshot.publish(::foundation::SoleWriterProof<TestWriter, PublishRole>{}, value);
    }
};

// A publish takes the proof of the one writer, and only the owner makes it.
// A proof of another owner names another writer, so it has no overload.
class OtherOwner;
template <class Snapshot, class Proof>
concept PublishesWith =
    requires(Snapshot& snapshot, Proof const& proof, std::uint64_t const& value) { snapshot.publish(proof, value); };
template <class Snapshot>
concept PublishesWithNoProof = requires(Snapshot& snapshot, std::uint64_t const& value) { snapshot.publish(value); };
static_assert(
    PublishesWith<TestSnapshot<std::uint64_t>, ::foundation::SoleWriterProof<TestWriter<std::uint64_t>, PublishRole>>);
static_assert(!PublishesWith<TestSnapshot<std::uint64_t>, ::foundation::SoleWriterProof<OtherOwner, PublishRole>>,
              "a proof of another owner names another writer");
static_assert(!PublishesWithNoProof<TestSnapshot<std::uint64_t>>, "a publish takes the proof of the one writer");
static_assert(!std::is_default_constructible_v<::foundation::SoleWriterProof<TestWriter<std::uint64_t>, PublishRole>>,
              "only the owner makes a proof of its writer");

// The context of each load.  A load spins with no exit while a write is in
// flight, so its context owns Div, and the test context owns Div.
constexpr ::fixy::TestRunnerCtx kReader{::foundation::effects::testing::test()};

template <typename Ctx>
concept LoadsIn = requires(TestSnapshot<std::uint64_t> const& snapshot, Ctx const& ctx) { snapshot.load(ctx); };
static_assert(LoadsIn<::fixy::TestRunnerCtx> && LoadsIn<::fixy::BgLoadCtx>);
static_assert(!LoadsIn<::fixy::HotFgCtx>, "the hot path does not spin with no exit");
static_assert(!LoadsIn<::fixy::BgDrainCtx>, "a context with no Div does not spin with no exit");

int total_passed = 0;
int total_failed = 0;

#define CRUCIBLE_REQUIRE(cond)                                                                 \
    do {                                                                                       \
        if (!(cond)) {                                                                         \
            std::fprintf(stderr, "  REQUIRE FAILED: %s @ %s:%d\n", #cond, __FILE__, __LINE__); \
            ++total_failed;                                                                    \
            return;                                                                            \
        }                                                                                      \
    } while (0)

template <typename Body>
void run_test(char const* name, Body body) {
    std::fprintf(stderr, "  %s ... ", name);
    int const before = total_failed;
    body();
    if (total_failed == before) {
        ++total_passed;
        std::fprintf(stderr, "OK\n");
    } else {
        std::fprintf(stderr, "FAILED\n");
    }
}

// The three fields are redundant on purpose.  A reader that sees them
// disagree has caught the writer mid-update, which is a torn read.
//
// At three words the copy spans several stores, so a broken seqlock has
// a wide window in which to show itself.
struct TestPayload {
    std::uint64_t value = 0;
    std::uint64_t value_xor_magic = 0;
    std::uint64_t value_again = 0;

    static constexpr std::uint64_t MAGIC = 0xCAFEBABEDEADBEEFULL;

    [[nodiscard]] bool is_consistent() const noexcept {
        return value == value_again && (value ^ MAGIC) == value_xor_magic;
    }

    [[nodiscard]] static TestPayload from(std::uint64_t v) noexcept { return TestPayload{v, v ^ MAGIC, v}; }
};

static_assert(std::is_trivially_copyable_v<TestPayload>);
static_assert(std::is_trivially_destructible_v<TestPayload>);
static_assert(sizeof(TestPayload) == 24);
static_assert(SnapshotValue<TestPayload>);

static_assert(!std::is_copy_constructible_v<TestSnapshot<TestPayload>>,
              "AtomicSnapshot must not be copyable (Pinned contract)");
static_assert(!std::is_copy_assignable_v<TestSnapshot<TestPayload>>);
static_assert(!std::is_move_constructible_v<TestSnapshot<TestPayload>>,
              "AtomicSnapshot must not be movable (interior atomics)");
static_assert(!std::is_move_assignable_v<TestSnapshot<TestPayload>>);

// A trivially copyable class that refuses a lifetime start over bytes is
// no snapshot value, because the read starts a T lifetime over a buffer.
struct[[= ::foundation::lifetime::no_start_over_bytes{}]] MarkedCount {
    std::uint64_t count = 0;
};
static_assert(std::is_trivially_copyable_v<MarkedCount> && !SnapshotValue<MarkedCount>,
              "a class marked no_start_over_bytes must not be a snapshot value");

// The size cap and the empty payload.
struct Oversized {
    std::uint64_t words[33]{};
};
static_assert(!SnapshotValue<Oversized>, "a payload above 256 bytes is refused");
static_assert(SnapshotValue<std::uint8_t>);

void test_default_construction() {
    TestSnapshot<TestPayload> snap;

    const auto v = snap.load(kReader);
    CRUCIBLE_REQUIRE(v.value == 0);
    CRUCIBLE_REQUIRE(v.value_xor_magic == 0);
    CRUCIBLE_REQUIRE(v.value_again == 0);
    CRUCIBLE_REQUIRE(snap.version() == 0);

    auto loaded = snap.try_load();
    CRUCIBLE_REQUIRE(loaded.is_some());
    CRUCIBLE_REQUIRE(std::move(loaded).expect("no write is in flight").value == 0);
}

void test_initial_value_ctor() {
    const auto initial = TestPayload::from(42);
    TestSnapshot<TestPayload> snap{initial};

    const auto v = snap.load(kReader);
    CRUCIBLE_REQUIRE(v.value == 42);
    CRUCIBLE_REQUIRE(v.is_consistent());
    CRUCIBLE_REQUIRE(snap.version() == 1);  // the constructor counts as one publish
}

void test_roundtrip_single_thread() {
    TestSnapshot<TestPayload> snap;

    for (std::uint64_t i = 1; i <= 100; ++i) {
        TestWriter<TestPayload>::publish(snap, TestPayload::from(i));

        const auto v = snap.load(kReader);
        CRUCIBLE_REQUIRE(v.is_consistent());
        CRUCIBLE_REQUIRE(v.value == i);
        CRUCIBLE_REQUIRE(snap.version() == i);

        auto loaded = snap.try_load();
        CRUCIBLE_REQUIRE(loaded.is_some());
        CRUCIBLE_REQUIRE(std::move(loaded).expect("no write is in flight").value == i);
    }
}

// A payload of Bytes bytes, each with a value of its own.
template <std::size_t Bytes>
struct ByteRun final {
    ::fixy::FixedArray<std::uint8_t, Bytes> bytes{};

    [[nodiscard]] static ByteRun from(std::size_t first) noexcept {
        ByteRun run{};
        for (std::size_t position = 0; position < Bytes; ++position)
            run.bytes.set(::fixy::Index<Bytes>::check(position).expect("a position of the run"),
                          ::fixy::wrapping_narrow<std::uint8_t>(first + 37 * position));
        return run;
    }
};

// Both reads give each byte of a payload, whose last word holds a tail of 1 to 8 bytes.
template <std::size_t Bytes>
[[nodiscard]] bool reads_each_byte() noexcept {
    ByteRun<Bytes> const first = ByteRun<Bytes>::from(139);
    ByteRun<Bytes> const second = ByteRun<Bytes>::from(12);
    TestSnapshot<ByteRun<Bytes>> snap{first};
    bool const is_first_read = snap.load(kReader).bytes == first.bytes;
    TestWriter<ByteRun<Bytes>>::publish(snap, second);
    bool const is_second_read = snap.load(kReader).bytes == second.bytes;
    return is_first_read && is_second_read && snap.try_load().expect("no write is in flight").bytes == second.bytes;
}

template <std::size_t... Bytes>
[[nodiscard]] bool reads_each_size(std::index_sequence<Bytes...>) noexcept {
    return (reads_each_byte<Bytes>() && ...);
}

void test_each_tail() {
    CRUCIBLE_REQUIRE(
        (reads_each_size(std::index_sequence<1, 2, 3, 4, 5, 6, 7, 8, 9, 13, 16, 23, 24, 31, 63, 255, 256>{})));
}

// A payload of parts that are no integers: a phase whose zero names no phase, a bool and a float.
// The reads give the value of each part.
enum class Phase : std::uint8_t {
    forward = 1,
    backward = 2
};
struct MixedPayload final {
    Phase phase = Phase::forward;
    bool is_last = false;
    std::uint16_t padding = 0;
    float rate = 0.0F;
    std::uint32_t count = 0;
};

void test_parts_of_a_payload() {
    MixedPayload const given{.phase = Phase::backward, .is_last = true, .rate = 0.75F, .count = 7};
    TestSnapshot<MixedPayload> snap{MixedPayload{}};
    TestWriter<MixedPayload>::publish(snap, given);
    MixedPayload const loaded = snap.load(kReader);
    CRUCIBLE_REQUIRE(loaded.phase == Phase::backward && loaded.is_last && loaded.count == 7);
    CRUCIBLE_REQUIRE(::fixy::equal(loaded.rate, 0.75F));
    MixedPayload const tried = snap.try_load().expect("no write is in flight");
    CRUCIBLE_REQUIRE(tried.phase == Phase::backward && tried.is_last && tried.count == 7);
    CRUCIBLE_REQUIRE(::fixy::equal(tried.rate, 0.75F));
}

void test_version_monotonicity() {
    TestSnapshot<TestPayload> snap;

    std::uint64_t prev_version = snap.version();
    for (std::uint64_t i = 0; i < 1000; ++i) {
        TestWriter<TestPayload>::publish(snap, TestPayload::from(i));
        const std::uint64_t new_version = snap.version();
        CRUCIBLE_REQUIRE(new_version > prev_version);
        prev_version = new_version;
    }
}

// The window is sized so that continuous pressure from one writer and
// four readers samples a very large number of interleavings.
void test_stress_multithread() {
    // The readers must start against a consistent value.  An all-zero
    // payload fails the check, because zero exclusive-or the magic is
    // not zero, so a reader that arrives before the first publish would
    // report the legitimate default state as a torn read.
    TestSnapshot<TestPayload> snap{TestPayload::from(0)};
    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> total_loads{0};
    std::atomic<std::uint64_t> torn_reads{0};
    std::atomic<std::uint64_t> stale_reads{0};

    std::jthread writer([&] {
        std::uint64_t i = 1;
        while (!stop.load(std::memory_order_acquire)) {
            TestWriter<TestPayload>::publish(snap, TestPayload::from(i));
            ++i;
        }
    });

    // The writer only publishes increasing values, so each reader must
    // never see a value below the highest it has seen itself.
    constexpr int kReaders = 4;
    std::vector<std::jthread> readers(kReaders);
    for (auto& reader : readers) {
        reader = std::jthread([&] {
            std::uint64_t last_value = 0;
            while (!stop.load(std::memory_order_acquire)) {
                // The parity of the counter alternates the two read
                // paths, so both are exercised.
                if ((total_loads.fetch_add(1, std::memory_order_acq_rel) & 1u) != 0u) {
                    const auto v = snap.load(kReader);
                    if (!v.is_consistent()) torn_reads.fetch_add(1, std::memory_order_acq_rel);
                    if (v.value < last_value) {
                        stale_reads.fetch_add(1, std::memory_order_acq_rel);
                    } else {
                        last_value = v.value;
                    }
                } else {
                    const auto loaded = snap.try_load();
                    for (TestPayload const& sample : loaded) {
                        if (!sample.is_consistent()) torn_reads.fetch_add(1, std::memory_order_acq_rel);
                        if (sample.value < last_value) {
                            stale_reads.fetch_add(1, std::memory_order_acq_rel);
                        } else {
                            last_value = sample.value;
                        }
                    }
                }
            }
        });
    }

    // The main thread stops the readers after kStressLoads attempts.  A slow
    // build, such as a build with ThreadSanitizer, can stop after the soft
    // deadline, but only after kFloorLoads attempts.  No check reads the
    // clock.  If the readers make no progress, the test does not stop, and the
    // timeout of the test preset reports it.
    constexpr std::uint64_t kStressLoads = 200000;
    constexpr std::uint64_t kFloorLoads = 10000;
    const auto soft_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    for (std::uint64_t made_loads = 0;
         made_loads < kStressLoads && (made_loads < kFloorLoads || std::chrono::steady_clock::now() < soft_deadline);
         made_loads = total_loads.load(std::memory_order_acquire)) {
        CRUCIBLE_SPIN_PAUSE;
    }
    stop.store(true, std::memory_order_release);
    // A jthread joins in its destructor, and these are destroyed here so
    // the counters below are final.
    readers.clear();
    writer = std::jthread{};

    CRUCIBLE_REQUIRE(torn_reads.load(std::memory_order_acquire) == 0);
    CRUCIBLE_REQUIRE(stale_reads.load(std::memory_order_acquire) == 0);
    CRUCIBLE_REQUIRE(snap.version() > 0);
    CRUCIBLE_REQUIRE(total_loads.load(std::memory_order_acquire) >= kFloorLoads);
}

// One reader polls the non-blocking read in a tight loop while the
// writer publishes as fast as it can.  The claim is that no read comes
// back inconsistent.  The rate at which reads are refused is not
// asserted: on a fast machine the write window may never overlap a read.
void test_try_load_rejects_in_progress() {
    // The payload sits at the 256-byte maximum, which stretches the
    // writer's copy window and so raises the refusal rate.
    struct LargePayload {
        std::uint64_t header = 0;
        std::uint64_t body[30]{};
        std::uint64_t trailer = 0;

        [[nodiscard]] bool is_consistent() const noexcept {
            if (header != trailer) return false;
            for (int i = 0; i < 30; ++i) {
                if (body[i] != header + static_cast<std::uint64_t>(i)) return false;
            }
            return true;
        }

        [[nodiscard]] static LargePayload from(std::uint64_t v) noexcept {
            LargePayload p{};
            p.header = v;
            for (int i = 0; i < 30; ++i) {
                p.body[i] = v + static_cast<std::uint64_t>(i);
            }
            p.trailer = v;
            return p;
        }
    };
    static_assert(sizeof(LargePayload) == 256);
    static_assert(SnapshotValue<LargePayload>);

    TestSnapshot<LargePayload> snap{LargePayload::from(0)};
    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> total{0};
    std::atomic<std::uint64_t> torn{0};

    std::jthread writer([&] {
        std::uint64_t i = 1;
        while (!stop.load(std::memory_order_acquire)) {
            TestWriter<LargePayload>::publish(snap, LargePayload::from(i));
            ++i;
        }
    });

    std::jthread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            total.fetch_add(1, std::memory_order_acq_rel);
            const auto loaded = snap.try_load();
            for (LargePayload const& sample : loaded) {
                if (!sample.is_consistent()) torn.fetch_add(1, std::memory_order_acq_rel);
            }
        }
    });

    constexpr std::uint64_t kMinLargeLoads = 100000;
    const auto large_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (total.load(std::memory_order_acquire) < kMinLargeLoads
           && std::chrono::steady_clock::now() < large_deadline) {
        CRUCIBLE_SPIN_PAUSE;
    }
    stop.store(true, std::memory_order_release);
    writer = std::jthread{};
    reader = std::jthread{};

    CRUCIBLE_REQUIRE(torn.load(std::memory_order_acquire) == 0);
    CRUCIBLE_REQUIRE(total.load(std::memory_order_acquire) > 100);
}

}  // namespace

int main() {
    std::fprintf(stderr, "[test_concurrent_snapshot]\n");
    run_test("default_construction", test_default_construction);
    run_test("initial_value_ctor", test_initial_value_ctor);
    run_test("roundtrip_single_thread", test_roundtrip_single_thread);
    run_test("each_tail", test_each_tail);
    run_test("parts_of_a_payload", test_parts_of_a_payload);
    run_test("version_monotonicity", test_version_monotonicity);
    run_test("stress_multithread", test_stress_multithread);
    run_test("try_load_rejects_in_progress", test_try_load_rejects_in_progress);

    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::check::pass(test, "\n{} passed, {} failed\n", total_passed, total_failed);
    return total_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
