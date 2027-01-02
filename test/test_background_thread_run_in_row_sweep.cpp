// The sweep of the region store with a foreground: the marks call of the owner
// and the holders that the foreground writes.  The last test compares the
// sweep with a walk of each region in random runs.

#include "background_thread_run_in_row.h"
#include "foundation/philox_stream.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/CKernel.h>
#include <crucible/HeldRegionWords.h>
#include <crucible/HeldRegions.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/SchemaTable.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

using crucible::BackgroundThread;
using crucible::BuiltRegion;
using crucible::ConstRegionLink;
using crucible::MetaIndex;

namespace sweep_rig {
namespace {

using Count = ::fixy::Quantity<::fixy::unit::Element, uint32_t>;

using RecordLink = ::fixy::Option<::fixy::Ref<BackgroundThread::StoredRegion const>>;
using Key = BackgroundThread::RegionKey;

// What an owner of a test has: a foreground that writes the cells of the test,
// a foreground that holds the table of leases of a Vigil, or none.
enum class OwnerKind : uint8_t {
    WithForeground,
    WithLeases,
    WithNoForeground,
};

// What the callback of an owner does with each published region, beside the
// links that it keeps: it puts the region into the slot, as a Vigil does, or it
// leaves the slot as it is.
enum class OnPublish : uint8_t {
    LeavesTheSlot,
    FillsTheSlot,
};

// The cells of the holders of the foreground of a test: the store words of
// the keys of the holders in a sequence lock of one writer, as the cells of
// crucible/HeldRegions.h.  The cells of a Vigil close each write in the door
// that opens it, and a test here holds a write open while the publish stage
// sweeps.  A read inside an open write gives no words.  The empty cell holds
// the word zero, which names no slot.
class Cells final {
public:
    static constexpr uint32_t CAP = crucible::HeldRegions::CAP;
    using Position = ::fixy::Index<CAP>;

    // The words of one write, and the generation of that write.
    struct Read {
        ::fixy::FixedArray<uint64_t, CAP> words{};
        uint64_t generation = 0;
    };

    // The words of the last write, or none while a write stands open.
    [[nodiscard]] ::fixy::Option<Read> try_read() const noexcept {
        const uint64_t before = sequence_.load_acquire();
        if ((before & 1u) != 0) return ::fixy::none;
        Read read{.generation = before / 2};
        for (const Position position : cells_.indices())
            read.words.set(position, cells_.at(position).load_acquire());
        if (sequence_.load_acquire() != before) return ::fixy::none;
        return ::fixy::some(read);
    }

    // Opens a write, gives the body a call that stores the word of a key, or
    // the word zero for none, into one cell, and ends the write after the body.
    template <class Body>
    void with_write(Body&& body) noexcept {
        const uint64_t before = sequence_.load_acquire();
        sequence_.store_release(before + 1);
        std::forward<Body>(body)([this](Position position, ::fixy::Option<Key> key) noexcept {
            const uint64_t word =
                key.match([](Key held) noexcept { return held.word().raw(); }, [] noexcept { return uint64_t{0}; });
            cells_.with_element(position,
                                [word](::fixy::Atomic<uint64_t>& cell) noexcept { cell.store_release(word); });
        });
        sequence_.store_release(before + 2);
    }

private:
    ::fixy::Atomic<uint64_t> sequence_{};
    ::fixy::FixedArray<::fixy::Atomic<uint64_t>, CAP> cells_{};
};

// The owner of a pipeline and its foreground, in one object.  The foreground
// writes the keys of its holders in cells, as the foreground of a Vigil does,
// and the marks call reads their words on the publish stage.  The slot holds
// the record of the region that the owner can still give to its foreground, as
// the slot of a Vigil does.  The log holds the keys of regions beside the
// foreground, as the transaction log of a Vigil does.
class Foreground final {
public:
    using Marks = BackgroundThread::RegionMarks;
    static constexpr uint32_t LOG_REGIONS = 3;

    explicit Foreground(OwnerKind kind = OwnerKind::WithForeground,
                        OnPublish on_publish = OnPublish::LeavesTheSlot) noexcept
        : kind_{kind}, on_publish_{on_publish} {}

    // The callback of a published region: it keeps the link, the key and the
    // record of the region.
    void on_ready(crucible::MakeRegionCtx const&, BackgroundThread::PublishStage const&,
                  BackgroundThread::PublishedRegion const& published) noexcept {
        newest_ = ConstRegionLink::some(published.region);
        newest_key_ = ::fixy::some(published.key);
        newest_record_ = ::fixy::some(published.stored);
        newest_point_ = published.reset_point;
        if (on_publish_ == OnPublish::FillsTheSlot) hand(newest_record_);
    }

    // The marks call.
    [[nodiscard]] Marks read_marks(BackgroundThread::PublishStage const&) noexcept { return marks(); }

    // The marks at this time, in one designated initializer, as an owner
    // builds them (BackgroundThread::RegionMarks).
    [[nodiscard]] Marks marks() const noexcept {
        const ::fixy::Option<Key> handed =
            slot_.load_acquire().match([](auto record) noexcept { return ::fixy::Option<Key>::some(record->key); },
                                       [] noexcept { return ::fixy::Option<Key>{::fixy::none}; });
        if (kind_ == OwnerKind::WithNoForeground) {
            return Marks{.held = {},
                         .kept = kept_(),
                         .handed = handed,
                         .foreground = Marks::Foreground::Absent,
                         .foreground_generation = 0};
        }
        if (kind_ == OwnerKind::WithLeases) {
            return crucible::HeldRegions::CellReader::try_read(leases_).match(
                [this, handed](crucible::HeldRegions::Read read) noexcept {
                    return Marks{.held = ::fixy::widen_list<Marks::CAP>(std::move(read.words)),
                                 .kept = kept_(),
                                 .handed = handed,
                                 .foreground = Marks::Foreground::Read,
                                 .foreground_generation = read.generation};
                },
                [this, handed] noexcept {
                    return Marks{.held = {},
                                 .kept = kept_(),
                                 .handed = handed,
                                 .foreground = Marks::Foreground::Writing,
                                 .foreground_generation = 0};
                });
        }
        return held_.try_read().match(
            [this, handed](Cells::Read read) noexcept {
                return Marks{.held = ::fixy::widen_list<Marks::CAP>(
                                 ::fixy::fill_list<Cells::CAP>([&read](Cells::Position position) noexcept {
                                     const uint64_t word = read.words.at(position);
                                     return word != 0 ? ::fixy::Option<BackgroundThread::RegionWord>::some(
                                                            BackgroundThread::RegionWord{word})
                                                      : ::fixy::Option<BackgroundThread::RegionWord>{::fixy::none};
                                 })),
                             .kept = kept_(),
                             .handed = handed,
                             .foreground = Marks::Foreground::Read,
                             .foreground_generation = read.generation};
            },
            [this, handed] noexcept {
                return Marks{.held = {},
                             .kept = kept_(),
                             .handed = handed,
                             .foreground = Marks::Foreground::Writing,
                             .foreground_generation = 0};
            });
    }

    // Puts the key of a region into one place of the log, or takes the key out
    // of it.
    void log(::fixy::Index<LOG_REGIONS> position, ::fixy::Option<Key> key) noexcept { log_.set(position, key); }

    // Opens a write of the holders for the time of the body.
    template <class Body>
    void write(Body&& body) noexcept {
        held_.with_write(std::forward<Body>(body));
    }

    // Writes the key of one region into the first cell, and ends the write.
    void hold(::fixy::Option<Key> key) noexcept {
        write([key](auto store_cell) noexcept { store_cell(::fixy::index<0>(), key); });
    }

    // The table of leases of an owner of the kind WithLeases.  The thread of
    // the test is its one writer.
    [[nodiscard]] crucible::HeldRegions& leases() & noexcept { return leases_; }

    // Puts the record of a region into the slot, or takes the record out of it.
    // The test puts in only the record of a region that the store holds, and
    // the store keeps the region of the slot.
    void hand(RecordLink record) noexcept { slot_.store_release(record); }

    // The link, the key and the record of the region of the last publish,
    // which a job of the test gave.  The record lives in the store with its
    // region, so the test reads a record only while the store holds its region.
    [[nodiscard]] ConstRegionLink newest() const noexcept { return newest_; }
    [[nodiscard]] ::fixy::Option<Key> newest_key() const noexcept { return newest_key_; }
    [[nodiscard]] RecordLink newest_record() const noexcept { return newest_record_; }
    // The reset point of the last publish.
    [[nodiscard]] crucible::StreamPoint newest_point() const noexcept { return newest_point_; }

private:
    // The keys of the log, in a list of the capacity of the marks, as an
    // owner widens the keys of its transaction log.
    [[nodiscard]] ::fixy::FixedList<Key, Marks::CAP> kept_() const noexcept {
        return ::fixy::widen_list<Marks::CAP>(::fixy::fill_list<LOG_REGIONS>(
            [this](::fixy::Index<LOG_REGIONS> position) noexcept { return log_.at(position); }));
    }

    OwnerKind kind_;
    OnPublish on_publish_;
    Cells held_{};
    crucible::HeldRegions leases_{::foundation::effects::testing::test().alloc};
    ::fixy::Atomic<RecordLink> slot_{};
    ::fixy::FixedArray<::fixy::Option<Key>, LOG_REGIONS> log_{};
    ConstRegionLink newest_{};
    ::fixy::Option<Key> newest_key_{};
    RecordLink newest_record_{};
    crucible::StreamPoint newest_point_{};
};

// Builds a region of one op with no tensor and two scalar arguments, so each
// value gives a region of its own content.
template <class Stopped>
[[nodiscard]] BuiltRegion::Parts build_region(Stopped& stopped, crucible::MetaLogConsumerView log, int64_t value) {
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    const auto build_in_frame = [log, numerics, value](BackgroundThread::TraceBuildState& state) noexcept {
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x7000ULL};
        entry.shape_hash = crucible::ShapeHash{0x8000ULL};
        entry.num_scalar_args = 2;
        entry.scalar_values.set(::fixy::index<0>(), value);
        entry.scalar_values.set(::fixy::index<1>(), int64_t{7});
        const crucible::TraceOpColumns ops = ::fixy::mint_heap_columns(
            ::foundation::effects::testing::test().alloc, ::fixy::ElementCount{1},
            [entry](std::size_t /*position*/) noexcept { return entry; },
            [](std::size_t /*position*/) noexcept { return MetaIndex::none(); },
            [](std::size_t /*position*/) noexcept { return crucible::ScopeHash{}; },
            [](std::size_t /*position*/) noexcept { return crucible::CallsiteHash{}; },
            [](std::size_t /*position*/) noexcept { return crucible::OpDepth{}; },
            [](std::size_t /*position*/) noexcept { return crucible::OpTail{}; });
        crucible::TraceScratch scratch{::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16}};
        ::fixy::Option<BuiltRegion::Parts> built{};
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&state, log, &built, &ops, numerics, alloc = ::foundation::effects::testing::test().alloc](
                crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                built = ::fixy::Option<BuiltRegion::Parts>::some(
                    BackgroundThread::build_trace_from(state, log, alloc, ::foundation::effects::testing::test().block,
                                                       epoch, std::move(graph_slot), ops.view(), {}, numerics)
                        .expect("the work builds a graph")
                        .region);
            });
        return std::move(built).expect("the epoch built the region");
    };
    return stopped.with_trace_build_state(build_in_frame);
}

// Publishes the region in a job, through either handle of the thread.
template <class Handle>
void publish(Handle& handle, BuiltRegion::Parts region,
             crucible::StreamPoint point = crucible::StreamPoint{}) noexcept {
    crucible::PlannedRegion planned = test_background_thread_run_in_row::plan_parts(std::move(region));
    handle.run_on_publish_stage([&planned, point](BackgroundThread::PublishStageView& owner,
                                                  BackgroundThread::PublishStage const& stage) noexcept {
        // A full store gives the region back, and its memory ends here.
        static_cast<void>(owner
                              .publish_region(test_background_thread_run_in_row::make_region_ctx(), stage,
                                              std::move(planned), point, {})
                              .is_none());
    });
}

// Marks the region of the key as one that the owner gave to its foreground
// (keep_region).
template <class Handle>
void keep(Handle& handle, Key key) noexcept {
    handle.run_on_publish_stage(
        [key](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            static_cast<void>(owner.keep_region(stage, key));
        });
}

// The count of regions in the store, and the count of regions that a full store
// discarded.
struct StoreCounts final {
    uint32_t stored = 0;
    uint64_t dropped = 0;
    [[nodiscard]] friend bool operator==(StoreCounts const&, StoreCounts const&) noexcept = default;
};

template <class Handle>
[[nodiscard]] StoreCounts read_counts(Handle& handle) noexcept {
    StoreCounts counts{};
    handle.run_on_publish_stage(
        [&counts](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            counts = StoreCounts{.stored = owner.region_count(stage), .dropped = owner.regions_dropped_full(stage)};
        });
    return counts;
}

// The regions of a test, which a Stopped handle builds before the pipeline
// starts.  Each one leaves the array one time.
constexpr uint32_t BUILT = 8;

// The keys of the regions of a run with known regions, by the number of the
// publish.  A publish that the store dropped has no key.
using KnownKeys = ::fixy::FixedArray<::fixy::Option<Key>, BUILT>;

// The state of each region of a run with known regions: NOT_PUBLISHED for a
// region with no key, RELEASED for a region that the store released, whose key
// gives no value, and else the generation at which the region left the view
// (RegionMemory::NOT_LEFT when it did not).
constexpr uint64_t NOT_LEFT = BackgroundThread::RegionMemory::NOT_LEFT;
constexpr uint64_t RELEASED = NOT_LEFT - 1;
constexpr uint64_t NOT_PUBLISHED = NOT_LEFT - 2;
using RegionStates = ::fixy::FixedArray<uint64_t, BUILT>;

template <class Handle>
[[nodiscard]] RegionStates read_states(Handle& handle, KnownKeys const& keys) noexcept {
    RegionStates states{};
    handle.run_on_publish_stage([&states, &keys](BackgroundThread::PublishStageView& owner,
                                                 BackgroundThread::PublishStage const& stage) noexcept {
        for (const ::fixy::Index<BUILT> position : states.indices()) {
            // The match reads a copy of the key, because the arm reaches the
            // owner, and the owner holds sums of the type of the key.
            const uint64_t state = ::fixy::Option<Key>{keys.at(position)}.match(
                [&owner, &stage](Key key) noexcept {
                    return owner.left_generation_of(stage, key)
                        .match([](uint64_t generation) noexcept { return generation; },
                               [] noexcept { return RELEASED; });
                },
                [] noexcept { return NOT_PUBLISHED; });
            states.set(position, state);
        }
    });
    return states;
}
class BuiltRegions final {
public:
    // Builds the regions in the order of their numbers, and keeps them with
    // the first region at the end of the list, so a take of the last element
    // gives the regions in the order of their numbers.  No element is ended
    // in its place after a move out of it.
    template <class Stopped>
    BuiltRegions(Stopped& stopped, crucible::MetaLogConsumerView log) {
        ::fixy::FixedList<BuiltRegion::Parts, BUILT> in_order{};
        for (uint32_t number = 0; number < BUILT; ++number) {
            static_cast<void>(in_order.append(build_region(stopped, log, static_cast<int64_t>(number)))
                                  .expect("the list holds each region of the test"));
        }
        for (uint32_t moved = 0; moved < BUILT; ++moved) {
            static_cast<void>(
                built_.append(in_order.take_last().expect("the list holds each region that is not moved yet"))
                    .expect("the list holds each region of the test"));
        }
    }

    // The region of the number.  The test takes each region one time, in the
    // order of the numbers.
    [[nodiscard]] BuiltRegion::Parts take(uint32_t number) noexcept {
        CRUCIBLE_FATAL_INVARIANT(number == next_);
        ++next_;
        return built_.take_last().expect("the test takes each region one time");
    }

private:
    ::fixy::FixedList<BuiltRegion::Parts, BUILT> built_{};
    uint32_t next_ = 0;
};

// Makes a thread that runs no pipeline, with the foreground and the limits, and
// calls the check with the log, the foreground and the Stopped handle.
template <class Check>
void with_foreground(crucible::test::RigLog& metalog, Foreground& foreground, crucible::PipelineLimits const& limits,
                     Check check) {
    crucible::global_schema_table.seal(kTest);
    crucible::global_ckernel_table.seal(kTest);
    crucible::test::RigRing ring{};
    BackgroundThread::RegionReadyCall const ready =
        BackgroundThread::RegionReadyCall::bind<&Foreground::on_ready>(foreground);
    BackgroundThread::RegionMarksCall const marks =
        BackgroundThread::RegionMarksCall::bind<&Foreground::read_marks>(foreground);
    crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, ring.side(), metalog.side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(ready))),
         .region_marks = ::fixy::some(::fixy::erase_brand(::fixy::to(marks))),
         .limits = limits},
        [&metalog, &foreground, &check](BackgroundThread const& /*bt*/, auto stopped) noexcept {
            check(metalog.view(), foreground, std::move(stopped));
        });
}

// The same with a new log, a new foreground, and a store of four regions whose
// queue keeps only the newest one.  So each other region stays only for a
// holder or for a write of the foreground.
template <class Check>
void with_small_store(Check check) {
    crucible::PipelineLimits limits{};
    limits.region_store = Count{4};
    limits.uncompiled_queue = Count{1};
    crucible::test::RigLog metalog{};
    Foreground foreground{};
    with_foreground(metalog, foreground, limits, std::move(check));
}

// The count of publishes of one random run.
constexpr uint32_t PUBLISHES = 200;

// One region of a random run: the region, its key and its record, and what
// the walk of each region knows of it.  A default region names no region.
struct WalkedRegion final {
    ConstRegionLink region{};
    ::fixy::Option<Key> key{};
    RecordLink record{};
    crucible::ContentHash hash{};
    uint64_t pushes_before = 0;
    uint64_t left_generation = NOT_LEFT;
    bool is_live = false;
    // The seven bytes after the flag, named, so the oracle of 200 regions
    // holds no padding byte (PaddedListFits of foundation/core/Scalar.h).
    ::fixy::FixedArray<unsigned char, 7> pad_after_is_live{};
};

// True when the two hold one key.
[[nodiscard]] bool is_same_key(::fixy::Option<Key> const& first, ::fixy::Option<Key> const& second) noexcept {
    return first.is_some_and(
        [&second](Key key) noexcept { return second.is_some_and([key](Key other) noexcept { return other == key; }); });
}

// Whether the store gives a value for the key of a region of a run.
enum class KeyLookup : uint8_t {
    no_key,
    no_value,
    value,
};

// What the runs of a test did, so the test can say that each case occurred.
struct RunCounts final {
    uint64_t released = 0;
    uint64_t dropped = 0;
    uint64_t swept_full = 0;
    uint64_t published_in_a_write = 0;
};

// The oracle of the sweep: the rule of a release, with a walk of each region of
// the store after each publish, and one more walk before a publish into a full
// store.  It knows no set of slots.
class WalkOracle final {
public:
    using Marks = BackgroundThread::RegionMarks;

    explicit WalkOracle(crucible::PipelineLimits const& limits) noexcept
        : store_{limits.region_store.raw()}, queue_{limits.uncompiled_queue.raw()} {}

    // True when the store takes one region more.  A full store gets a walk with
    // the marks first, and a store that stays full drops the region.
    [[nodiscard]] bool admits(Marks const& marks, RunCounts& counts) noexcept {
        if (live_ == store_) {
            ++counts.swept_full;
            walk(marks, counts);
        }
        if (live_ < store_) return true;
        ++dropped_;
        ++counts.dropped;
        return false;
    }

    // Adds the region of a publish.  The walk of that publish follows.
    void add(WalkedRegion region) noexcept {
        region.pushes_before = pushes_;
        region.is_live = true;
        regions_.set(::fixy::Index<PUBLISHES>::check(count_).expect("a run has PUBLISHES publishes"), region);
        ++pushes_;
        ++count_;
        ++live_;
        last_ = region.key;
    }

    // Walks each region of the store with the marks.
    void walk(Marks const& marks, RunCounts& counts) noexcept {
        for (const ::fixy::Index<PUBLISHES> position : regions_.indices()) {
            WalkedRegion walked = regions_.at(position);
            if (!walked.is_live) continue;
            if (is_same_key(walked.key, last_) || is_same_key(walked.key, marks.handed)) {
                walked.left_generation = NOT_LEFT;
            } else if (marks.foreground == Marks::Foreground::Writing) {
                continue;
            } else if (marks.foreground == Marks::Foreground::Read && walked.left_generation == NOT_LEFT) {
                walked.left_generation = marks.foreground_generation;
            } else if (!holds(marks, walked)
                       && !(marks.foreground == Marks::Foreground::Read
                            && marks.foreground_generation <= walked.left_generation)) {
                walked.is_live = false;
                --live_;
                ++counts.released;
            }
            regions_.set(position, walked);
        }
    }

    // The mark of keep_region.
    void keep(Key key) noexcept {
        for (const ::fixy::Index<PUBLISHES> position : regions_.indices()) {
            WalkedRegion walked = regions_.at(position);
            if (!walked.is_live || !is_same_key(walked.key, ::fixy::some(key))) continue;
            walked.left_generation = NOT_LEFT;
            regions_.set(position, walked);
        }
    }

    // A random region of the store, or the default region for an empty store.
    [[nodiscard]] WalkedRegion draw_live(crucible::test::PhiloxStream& draws) const noexcept {
        if (live_ == 0) return WalkedRegion{};
        uint64_t remaining = draws.below(live_);
        for (const WalkedRegion& walked : regions_) {
            if (!walked.is_live) continue;
            if (remaining == 0) return walked;
            --remaining;
        }
        return WalkedRegion{};
    }

    // Compares the store with the walk, region by region.  The key of a region
    // that the walk keeps gives the region, and its record and its node must
    // be alive, which the address sanitizer checks.  The key of a region that
    // the walk released gives no value, also when a later region took its
    // slot.  The test reads no record of a released region, because its slot
    // holds no record.
    template <class Handle>
    void check(Handle& handle) const noexcept {
        const StoreCounts counts = read_counts(handle);
        CRUCIBLE_TEST_ASSERT(kTest, counts.stored == live_ && counts.dropped == dropped_);
        ::fixy::FixedArray<::fixy::Option<Key>, PUBLISHES> keys{};
        for (const ::fixy::Index<PUBLISHES> position : regions_.indices())
            keys.set(position, regions_.at(position).key);
        ::fixy::FixedArray<KeyLookup, PUBLISHES> lookups{};
        handle.run_on_publish_stage([&keys, &lookups](BackgroundThread::PublishStageView& owner,
                                                      BackgroundThread::PublishStage const& stage) noexcept {
            for (const ::fixy::Index<PUBLISHES> position : keys.indices()) {
                lookups.set(position, ::fixy::Option<Key>{keys.at(position)}.match(
                                          [&owner, &stage](Key key) noexcept {
                                              return owner.holds_region(stage, key) ? KeyLookup::value
                                                                                    : KeyLookup::no_value;
                                          },
                                          [] noexcept { return KeyLookup::no_key; }));
            }
        });
        for (const ::fixy::Index<PUBLISHES> position : regions_.indices()) {
            const WalkedRegion& walked = regions_.at(position);
            if (walked.key.is_none()) continue;
            CRUCIBLE_TEST_ASSERT(kTest, (lookups.at(position) == KeyLookup::value) == walked.is_live);
            if (!walked.is_live) continue;
            for (const auto& record : walked.record)
                CRUCIBLE_TEST_ASSERT(kTest,
                                     walked.key == ::fixy::some(record->key)
                                         && ::fixy::same_target(walked.region, ConstRegionLink::some(record->region)));
            CRUCIBLE_TEST_ASSERT(kTest, ConstRegionLink{walked.region}.expect("a live region has a node")->content_hash
                                            == walked.hash);
        }
    }

private:
    // True when the queue or the marks name the region.
    [[nodiscard]] bool holds(Marks const& marks, WalkedRegion const& walked) const noexcept {
        if (pushes_ - walked.pushes_before - 1 < queue_) return true;
        for (const BackgroundThread::RegionWord held : marks.held) {
            if (walked.key.is_some_and([held](Key key) noexcept { return key.word() == held; })) return true;
        }
        for (const Key kept : marks.kept) {
            if (is_same_key(walked.key, ::fixy::some(kept))) return true;
        }
        return false;
    }

    uint64_t store_ = 0;
    uint64_t queue_ = 0;
    uint64_t pushes_ = 0;
    uint64_t count_ = 0;
    uint64_t live_ = 0;
    uint64_t dropped_ = 0;
    ::fixy::Option<Key> last_{};
    ::fixy::FixedArray<WalkedRegion, PUBLISHES> regions_{};
};

// Writes a random choice of the regions of the store into the cells.
void write_random_holders(Foreground& foreground, WalkOracle const& oracle, crucible::test::PhiloxStream& draws) {
    foreground.write([&oracle, &draws](auto store_cell) noexcept {
        for (const Cells::Position position : ::fixy::IndexRange<Cells::CAP>{})
            store_cell(position, draws.below(3) == 0 ? oracle.draw_live(draws).key : ::fixy::Option<Key>{});
    });
}

// One random act of the owner or of its foreground between two publishes.
template <class Stopped>
void act_at_random(Stopped& stopped, Foreground& foreground, OwnerKind kind, WalkOracle& oracle,
                   crucible::test::PhiloxStream& draws) {
    switch (draws.below(6)) {
        case 0:
            if (kind == OwnerKind::WithForeground) write_random_holders(foreground, oracle, draws);
            break;
        case 1:
            if (kind == OwnerKind::WithForeground) foreground.hold(::fixy::none);
            break;
        case 2:
            foreground.hand(::fixy::none);
            break;
        case 3:
            foreground.hand(oracle.draw_live(draws).record);
            break;
        case 4:
            oracle.draw_live(draws).key.match(
                [&stopped, &oracle](Key kept) noexcept {
                    keep(stopped, kept);
                    oracle.keep(kept);
                },
                [] noexcept {});
            break;
        default:
            foreground.log(::fixy::Index<Foreground::LOG_REGIONS>::check(draws.below(Foreground::LOG_REGIONS))
                               .expect("the draw is below the bound"),
                           draws.below(2) == 0 ? oracle.draw_live(draws).key : ::fixy::Option<Key>{});
            break;
    }
}

// Publishes one region, and compares the store with the walk after it.
template <class Stopped>
void publish_and_compare(Stopped& stopped, crucible::MetaLogConsumerView log, Foreground& foreground,
                         WalkOracle& oracle, uint32_t number, RunCounts& counts) {
    BuiltRegion::Parts region = build_region(stopped, log, int64_t{number});
    const crucible::ContentHash hash = region.content_hash;
    const crucible::StreamPoint point = crucible::StreamPoint::mark_at(uint64_t{number} + 1);
    const bool is_admitted = oracle.admits(foreground.marks(), counts);
    publish(stopped, std::move(region), point);
    if (is_admitted) {
        CRUCIBLE_TEST_ASSERT(kTest, foreground.newest_point() == point);
        oracle.add(WalkedRegion{.region = foreground.newest(),
                                .key = foreground.newest_key(),
                                .record = foreground.newest_record(),
                                .hash = hash});
        oracle.walk(foreground.marks(), counts);
    }
    oracle.check(stopped);
}

// One random run: PUBLISHES publishes, with random acts before each one.  One
// publish of four stands inside an open write of the holders.
template <class Stopped>
void run_at_random(Stopped& stopped, crucible::MetaLogConsumerView log, Foreground& foreground, OwnerKind kind,
                   crucible::PipelineLimits const& limits, uint64_t seed, RunCounts& counts) {
    crucible::test::PhiloxStream draws{seed};
    WalkOracle oracle{limits};
    for (uint32_t number = 0; number < PUBLISHES; ++number) {
        for (uint64_t acts = draws.below(4); acts != 0; --acts)
            act_at_random(stopped, foreground, kind, oracle, draws);
        if (kind == OwnerKind::WithForeground && draws.below(4) == 0) {
            ++counts.published_in_a_write;
            foreground.write([&stopped, log, &foreground, &oracle, &counts, number](auto store_cell) noexcept {
                store_cell(::fixy::index<0>(), ::fixy::none);
                publish_and_compare(stopped, log, foreground, oracle, number, counts);
                store_cell(::fixy::index<1>(), foreground.newest_key());
            });
            continue;
        }
        publish_and_compare(stopped, log, foreground, oracle, number, counts);
    }
}

}  // namespace
}  // namespace sweep_rig

namespace test_background_thread_run_in_row {

// A foreground that stops inside its write of the holders.  The publish stage
// waits for nothing: each publish inside the write returns, and its sweep marks
// no region left and releases none.  So the store becomes full, and the next
// publish discards its region and counts it.  The first publish after the write
// frees a slot with the marks of the finished write.
template <class Handle>
static void check_open_write(Handle& handle, sweep_rig::Foreground& foreground,
                             sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    publish(handle, built.take(0));
    // Region 0 leaves the view at generation 0.
    publish(handle, built.take(1));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 2, .dropped = 0}));
    // The write of generation 1 names no region, so the marks of it let region 0
    // go.  The open write of generation 2 holds it.
    foreground.hold(::fixy::none);
    foreground.write([&handle, &built](auto store_cell) noexcept {
        publish(handle, built.take(2));
        CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 3, .dropped = 0}));
        store_cell(::fixy::index<0>(), ::fixy::none);
        publish(handle, built.take(3));
        CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 4, .dropped = 0}));
        publish(handle, built.take(4));
        CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 4, .dropped = 1}));
    });
    // The sweep before the publish releases region 0, and marks regions 1 and 2
    // left at generation 2.
    publish(handle, built.take(5));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 4, .dropped = 1}));
    // The next write lets each marked region go.
    foreground.hold(::fixy::none);
    publish(handle, built.take(6));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 2, .dropped = 1}));
}

// True when each region of the run has the state that the test expects.
template <class Handle>
[[nodiscard]] static bool has_states(Handle& handle, sweep_rig::KnownKeys const& keys,
                                     sweep_rig::RegionStates const& expected) noexcept {
    sweep_rig::RegionStates const states = sweep_rig::read_states(handle, keys);
    for (const ::fixy::Index<sweep_rig::BUILT> position : states.indices()) {
        if (states.at(position) != expected.at(position)) return false;
    }
    return true;
}

// Publishes region number of the run, and keeps its key.  A publish that the
// store drops keeps no key.
template <class Handle>
static void publish_known(Handle& handle, sweep_rig::Foreground& foreground, sweep_rig::BuiltRegions& built,
                          sweep_rig::KnownKeys& keys, ::fixy::Index<sweep_rig::BUILT> number) noexcept {
    const sweep_rig::StoreCounts before = sweep_rig::read_counts(handle);
    sweep_rig::publish(handle, built.take(static_cast<uint32_t>(number.raw())));
    if (sweep_rig::read_counts(handle).dropped == before.dropped) keys.set(number, foreground.newest_key());
}

// The regions that the sweeps of a run with known regions release, and the
// generation at which each other region left the view, after each publish of
// the run of check_open_write.  The key of each released region gives no value,
// also when a later region took its slot of the store.
template <class Handle>
static void check_known_regions(Handle& handle, sweep_rig::Foreground& foreground,
                                sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    constexpr uint64_t NP = NOT_PUBLISHED;
    KnownKeys keys{};
    publish_known(handle, foreground, built, keys, ::fixy::index<0>());
    publish_known(handle, foreground, built, keys, ::fixy::index<1>());
    // Region 0 left the view at generation 0.
    CRUCIBLE_TEST_ASSERT(kTest, has_states(handle, keys, RegionStates{0, NOT_LEFT, NP, NP, NP, NP, NP, NP}));
    foreground.hold(::fixy::none);
    foreground.write([&handle, &foreground, &built, &keys](auto store_cell) noexcept {
        publish_known(handle, foreground, built, keys, ::fixy::index<2>());
        store_cell(::fixy::index<0>(), ::fixy::none);
        publish_known(handle, foreground, built, keys, ::fixy::index<3>());
        publish_known(handle, foreground, built, keys, ::fixy::index<4>());
        // The open write holds each mark: the store is full, and region 4 is
        // dropped.
        CRUCIBLE_TEST_ASSERT(kTest,
                             has_states(handle, keys, RegionStates{0, NOT_LEFT, NOT_LEFT, NOT_LEFT, NP, NP, NP, NP}));
    });
    // The sweep released region 0, region 5 took its slot, and regions 1, 2 and
    // 3 left the view at generation 2.
    publish_known(handle, foreground, built, keys, ::fixy::index<5>());
    CRUCIBLE_TEST_ASSERT(kTest, has_states(handle, keys, RegionStates{RELEASED, 2, 2, 2, NP, NOT_LEFT, NP, NP}));
    // The next write lets regions 1, 2 and 3 go, region 6 takes a slot of one of
    // them, and region 5 left the view at generation 3.
    foreground.hold(::fixy::none);
    publish_known(handle, foreground, built, keys, ::fixy::index<6>());
    CRUCIBLE_TEST_ASSERT(
        kTest, has_states(handle, keys, RegionStates{RELEASED, RELEASED, RELEASED, RELEASED, NP, 3, NOT_LEFT, NP}));
}

void test_sweep_releases_known_regions() {
    using namespace sweep_rig;
    with_small_store([](crucible::MetaLogConsumerView log, Foreground& foreground, auto stopped) noexcept {
        BuiltRegions built{stopped, log};
        check_known_regions(stopped, foreground, built);
    });
    ::fixy::check::pass(kTest, "  sweep_releases_known_regions:              PASSED\n");
}

void test_sweep_waits_for_no_write() {
    using namespace sweep_rig;
    with_small_store([](crucible::MetaLogConsumerView log, Foreground& foreground, auto stopped) noexcept {
        BuiltRegions built{stopped, log};
        check_open_write(stopped, foreground, built);
    });
    // The same with the publish stage on its own thread, beside the thread of
    // the test, which is the foreground.
    with_small_store([](crucible::MetaLogConsumerView log, Foreground& foreground, auto stopped) noexcept {
        BuiltRegions built{stopped, log};
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
        check_open_write(running, foreground, built);
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  sweep_waits_for_no_write:                  PASSED\n");
}

// A region that the owner hands again, while the foreground writes its holders.
// The region was marked left before, and the sweep inside the write takes that
// mark away, because the foreground can read the region again.  The foreground
// takes the region, and its next write names the region.  Between the two, no
// marks name the region, and the store keeps it only for its missing mark.
template <class Handle>
static void check_region_handed_again(Handle& handle, sweep_rig::Foreground& foreground,
                                      sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    publish(handle, built.take(0));
    const ::fixy::Option<Key> handed = foreground.newest_key();
    const RecordLink handed_record = foreground.newest_record();
    // Region 0 leaves the view at generation 0.
    publish(handle, built.take(1));
    foreground.hold(::fixy::none);
    foreground.write([&handle, &foreground, &built, handed_record](auto) noexcept {
        foreground.hand(handed_record);
        publish(handle, built.take(2));
        foreground.hand(::fixy::none);
    });
    // The foreground has region 0 and did not write it.  The sweep marks it left
    // at generation 2 and releases nothing.
    publish(handle, built.take(3));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 4, .dropped = 0})
                                    && "the sweep released a region that the foreground took");
    // The write of generation 3 names region 0.  Regions 1 and 2 go.
    foreground.hold(handed);
    publish(handle, built.take(4));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 3, .dropped = 0}));
    // The foreground drops region 0 in the write of generation 4, and it goes
    // with region 3, which left the view at generation 3.
    foreground.hold(::fixy::none);
    publish(handle, built.take(5));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 2, .dropped = 0}));
}

// The same for a region that the queue still holds.  The sweep settled it in the
// queue after its mark, so the list of keys of the sweep does not name it, and
// the sweep lists the key of the handed region again.
template <class Handle>
static void check_queued_region_handed_again(Handle& handle, sweep_rig::Foreground& foreground,
                                             sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    publish(handle, built.take(0));
    const ::fixy::Option<Key> handed = foreground.newest_key();
    const RecordLink handed_record = foreground.newest_record();
    // Region 0 leaves the view at generation 0, and the queue holds it.
    publish(handle, built.take(1));
    foreground.hold(::fixy::none);
    foreground.hand(handed_record);
    publish(handle, built.take(2));
    foreground.hand(::fixy::none);
    // Region 0 leaves the queue.  The foreground has it and did not write it.
    publish(handle, built.take(3));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 4, .dropped = 0})
                                    && "the sweep released a region that the foreground took");
    // The write of generation 2 names region 0.  Region 1 leaves the queue and
    // goes.
    foreground.hold(handed);
    publish(handle, built.take(4));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 4, .dropped = 0}));
    // The write of generation 3 names no region.  Region 2 leaves the queue and
    // goes with region 0.
    foreground.hold(::fixy::none);
    publish(handle, built.take(5));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 3, .dropped = 0}));
}

void test_region_handed_again_keeps_no_old_mark() {
    using namespace sweep_rig;
    with_small_store([](crucible::MetaLogConsumerView log, Foreground& foreground, auto stopped) noexcept {
        BuiltRegions built{stopped, log};
        check_region_handed_again(stopped, foreground, built);
    });
    crucible::PipelineLimits limits{};
    limits.region_store = Count{8};
    limits.uncompiled_queue = Count{3};
    crucible::test::RigLog metalog{};
    Foreground foreground{};
    with_foreground(metalog, foreground, limits,
                    [](crucible::MetaLogConsumerView log, Foreground& held, auto stopped) noexcept {
                        BuiltRegions built{stopped, log};
                        check_queued_region_handed_again(stopped, held, built);
                    });
    ::fixy::check::pass(kTest, "  region_handed_again_keeps_no_old_mark:     PASSED\n");
}

// A region that the owner gives to its foreground outside the slot, as a
// rollback does.  The job of the owner takes the old mark of the region away
// (keep_region), so the store keeps the region until a later write of the
// holders that does not name it.
template <class Handle>
static void check_kept_region(Handle& handle, sweep_rig::Foreground& foreground,
                              sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    publish(handle, built.take(0));
    const Key kept_key = foreground.newest_key().expect("the store holds the first region");
    // Region 0 leaves the view at generation 0, and the write of generation 1
    // lets it go.
    publish(handle, built.take(1));
    foreground.hold(::fixy::none);
    keep(handle, kept_key);
    publish(handle, built.take(2));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 3, .dropped = 0})
                                    && "the sweep released a region that the owner kept");
    // The write of generation 2 names region 0, and region 1 goes.
    foreground.hold(::fixy::some(kept_key));
    publish(handle, built.take(3));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 3, .dropped = 0}));
    // The write of generation 3 names no region, so regions 0 and 2 go.
    foreground.hold(::fixy::none);
    publish(handle, built.take(4));
    CRUCIBLE_TEST_ASSERT(kTest, read_counts(handle) == StoreCounts({.stored = 2, .dropped = 0}));
}

void test_kept_region_keeps_no_old_mark() {
    using namespace sweep_rig;
    with_small_store([](crucible::MetaLogConsumerView log, Foreground& foreground, auto stopped) noexcept {
        BuiltRegions built{stopped, log};
        check_kept_region(stopped, foreground, built);
    });
    ::fixy::check::pass(kTest, "  kept_region_keeps_no_old_mark:             PASSED\n");
}

// True when the store holds the region of the key.
template <class Handle>
[[nodiscard]] static bool has_region(Handle& handle, sweep_rig::Key key) noexcept {
    bool is_held = false;
    handle.run_on_publish_stage([&is_held, key](BackgroundThread::PublishStageView& owner,
                                                BackgroundThread::PublishStage const& stage) noexcept {
        is_held = owner.holds_region(stage, key);
    });
    return is_held;
}

// A lease of the table of a Vigil keeps its region in the store while other
// writes of the leases come, and the end of the lease lets the region go: its
// key then gives no value.
template <class Handle>
static void check_lease_keeps_region(Handle& handle, sweep_rig::Foreground& foreground,
                                     sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    using Holder = crucible::HeldRegions::Holder;
    crucible::HeldRegions& leases = foreground.leases();
    publish(handle, built.take(0));
    const Key first = foreground.newest_key().expect("the store holds the first region");
    Holder holder{};
    leases.hold_new(holder, crucible::HeldRegions::Origin{first.word()},
                    ConstRegionLink{foreground.newest()}.expect("the store holds the first region"));
    // Region 0 leaves the view at generation 1, the write of its lease.
    publish(handle, built.take(1));
    const Key second = foreground.newest_key().expect("the store holds the second region");
    // Two later writes name region 0, so the sweep keeps it.
    Holder other{};
    leases.hold_new(other, crucible::HeldRegions::Origin{second.word()},
                    ConstRegionLink{foreground.newest()}.expect("the store holds the second region"));
    leases.drop(other);
    publish(handle, built.take(2));
    CRUCIBLE_TEST_ASSERT(kTest, has_region(handle, first) && "the sweep released a region that a lease holds");
    // The end of the lease is a write that names no region, so region 0 goes.
    leases.drop(holder);
    publish(handle, built.take(3));
    CRUCIBLE_TEST_ASSERT(kTest, !has_region(handle, first) && "the key of a released region gives no value");
}

void test_lease_keeps_region_until_its_end() {
    using namespace sweep_rig;
    crucible::PipelineLimits limits{};
    limits.region_store = Count{4};
    limits.uncompiled_queue = Count{1};
    crucible::test::RigLog metalog{};
    Foreground foreground{OwnerKind::WithLeases};
    with_foreground(metalog, foreground, limits,
                    [](crucible::MetaLogConsumerView log, Foreground& held, auto stopped) noexcept {
                        BuiltRegions built{stopped, log};
                        check_lease_keeps_region(stopped, held, built);
                    });
    ::fixy::check::pass(kTest, "  lease_keeps_region_until_its_end:          PASSED\n");
}

// A second lease of a region, as the guard of a replay context takes, keeps
// the region in the store after the lease of its source ends.  The end of the
// second lease lets the region go: its key then gives no value.
template <class Handle>
static void check_second_lease_keeps_region(Handle& handle, sweep_rig::Foreground& foreground,
                                            sweep_rig::BuiltRegions& built) noexcept {
    using namespace sweep_rig;
    using Holder = crucible::HeldRegions::Holder;
    crucible::HeldRegions& leases = foreground.leases();
    publish(handle, built.take(0));
    const Key first = foreground.newest_key().expect("the store holds the first region");
    const crucible::DagRef<crucible::RegionNode const> first_region =
        ConstRegionLink{foreground.newest()}.expect("the store holds the first region");
    Holder source{};
    leases.hold_new(source, crucible::HeldRegions::Origin{first.word()}, first_region);
    Holder guard{};
    leases.hold(guard, source);
    leases.drop(source);
    CRUCIBLE_TEST_ASSERT(kTest, leases
                                    .with_region(guard,
                                                 [first_region](crucible::RegionNode const& leased) noexcept {
                                                     return ::fixy::same_target(::fixy::some(::fixy::to(leased)),
                                                                                ::fixy::some(first_region));
                                                 })
                                    .value_or(false));
    // Two later writes name region 0 through the second lease alone, so the
    // sweep keeps it.
    publish(handle, built.take(1));
    const Key second = foreground.newest_key().expect("the store holds the second region");
    Holder other{};
    leases.hold_new(other, crucible::HeldRegions::Origin{second.word()},
                    ConstRegionLink{foreground.newest()}.expect("the store holds the second region"));
    leases.drop(other);
    publish(handle, built.take(2));
    CRUCIBLE_TEST_ASSERT(kTest, has_region(handle, first) && "the sweep released the region of a second lease");
    // The end of the second lease is a write that names no region, so region
    // 0 goes.
    leases.drop(guard);
    CRUCIBLE_TEST_ASSERT(kTest, !guard.is_held() && leases.lease_count() == 0);
    publish(handle, built.take(3));
    CRUCIBLE_TEST_ASSERT(kTest, !has_region(handle, first) && "the key of a released region gives no value");
}

void test_second_lease_keeps_region_until_its_end() {
    using namespace sweep_rig;
    crucible::PipelineLimits limits{};
    limits.region_store = Count{4};
    limits.uncompiled_queue = Count{1};
    crucible::test::RigLog metalog{};
    Foreground foreground{OwnerKind::WithLeases};
    with_foreground(metalog, foreground, limits,
                    [](crucible::MetaLogConsumerView log, Foreground& held, auto stopped) noexcept {
                        BuiltRegions built{stopped, log};
                        check_second_lease_keeps_region(stopped, held, built);
                    });
    ::fixy::check::pass(kTest, "  second_lease_keeps_region_until_its_end:   PASSED\n");
}

// The sweep reads only the regions that it can change, and it must do what a walk
// of each region does.  Each run draws its acts from a fixed seed: writes of
// the holders, regions that the owner hands, keeps or logs, and publishes
// inside an open write.  After each publish, the store must hold the regions of
// the walk and no other one.
void test_sweep_matches_a_walk_of_each_region() {
    using namespace sweep_rig;
    struct Sizes final {
        uint32_t store = 0;
        uint32_t queue = 0;
    };
    const ::fixy::FixedArray<Sizes, 6> sizes{Sizes{.store = 4, .queue = 1},  Sizes{.store = 6, .queue = 6},
                                             Sizes{.store = 8, .queue = 0},  Sizes{.store = 8, .queue = 3},
                                             Sizes{.store = 16, .queue = 8}, Sizes{.store = 128, .queue = 64}};
    const ::fixy::FixedArray<OwnerKind, 2> kinds{OwnerKind::WithForeground, OwnerKind::WithNoForeground};
    const ::fixy::FixedArray<OnPublish, 2> callbacks{OnPublish::LeavesTheSlot, OnPublish::FillsTheSlot};
    constexpr uint64_t SEEDS = 2;
    crucible::test::RigLog metalog{};
    RunCounts counts{};
    uint64_t seed = 0x5EED;
    for (const Sizes& size : sizes) {
        crucible::PipelineLimits limits{};
        limits.region_store = Count{size.store};
        limits.uncompiled_queue = Count{size.queue};
        for (const OwnerKind kind : kinds) {
            for (const OnPublish on_publish : callbacks) {
                for (uint64_t run = 0; run < SEEDS; ++run) {
                    Foreground foreground{kind, on_publish};
                    ++seed;
                    with_foreground(metalog, foreground, limits,
                                    [&limits, &counts, kind, seed](crucible::MetaLogConsumerView log, Foreground& held,
                                                                   auto stopped) noexcept {
                                        run_at_random(stopped, log, held, kind, limits, seed, counts);
                                    });
                }
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, counts.released > 1000 && counts.dropped > 100 && counts.swept_full > 100);
    CRUCIBLE_TEST_ASSERT(kTest, counts.published_in_a_write > 500);
    ::fixy::check::pass(kTest,
                        "  sweep_matches_a_walk_of_each_region:       "
                        "PASSED (released={}, dropped={}, swept_full={})\n",
                        counts.released, counts.dropped, counts.swept_full);
}

}  // namespace test_background_thread_run_in_row
