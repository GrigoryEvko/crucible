// A batch of five keyed holders moves in a Box through a parked Box channel,
// from the stage that fills it to the stage that reads it.
//
// The batch has the form of the trace batch of the drain stage of the
// background pipeline (crucible/BackgroundThread.h): a count and five arrays
// of the element types of the trace ring, each in a holder Keyed with a brand
// of its own.  The first stage builds each batch in place with mint_box, opens
// the five holders in one nest of frames, and pushes the Box.  The second
// stage receives the Box, and reads the count and each array through the read
// frame of the Box.  The channel holds 2 batches and each wait parks at once,
// so each stage parks many times.
//
// The test holds four facts for a class of five holders.  mint_box builds the
// class in place, because a holder does not move.  The gates of the channel
// and of a stage admit the class.  A body of a frame of one holder opens the
// next holder, and no body reaches the batch.  The reader gets each value that
// the writer wrote, in the order of the batches.

#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PayloadRow.h>
#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/Stage.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

using ::crucible::CallsiteHash;
using ::crucible::MetaIndex;
using ::crucible::OpDepth;
using ::crucible::SchemaHash;
using ::crucible::ScopeHash;
using ::crucible::TraceRing;

using ParkAtOnce = cc::SpinThenPark<0>;

struct StartTag {};
struct BatchTag {};

struct Go {};

// The count of the elements of each array, which is the count of the batch of
// the drain stage.
inline constexpr std::size_t kBatchSlots = 4096;
using BatchSlot = ::fixy::Index<kBatchSlots>;

// The count of the batches of one run.
inline constexpr std::uint64_t kBatches = 12;

// The brands of the five holders, one for each holder, so a body of a frame of
// one holder can open the next one.
struct EntriesBrand final {};
struct MetasBrand final {};
struct ScopesBrand final {};
struct CallsitesBrand final {};
struct DepthsBrand final {};

struct HolderBatch {
    std::uint32_t count = 0;
    ::fixy::Keyed<::fixy::FixedArray<TraceRing::Entry, kBatchSlots>, EntriesBrand> entries{};
    ::fixy::Keyed<::fixy::FixedArray<MetaIndex, kBatchSlots>, MetasBrand> meta_starts{};
    ::fixy::Keyed<::fixy::FixedArray<ScopeHash, kBatchSlots>, ScopesBrand> scope_hashes{};
    ::fixy::Keyed<::fixy::FixedArray<CallsiteHash, kBatchSlots>, CallsitesBrand> callsite_hashes{};
    ::fixy::Keyed<::fixy::FixedArray<OpDepth, kBatchSlots>, DepthsBrand> depths{};
};

using BatchBox = ::fixy::Box<HolderBatch>;

// A holder does not copy and does not move, so the batch has neither, and only
// a build in place makes one.  The batch carries no effect row.
static_assert(!std::is_copy_constructible_v<HolderBatch> && !std::is_move_constructible_v<HolderBatch>);
static_assert(std::is_same_v<cc::payload_row_t<BatchBox>, eff::Row<>>);

// The count of the ops of the batch with the label: an even label gives a
// full batch, and an odd label gives a part of one.
[[nodiscard]] constexpr std::uint32_t count_of(std::uint64_t label) noexcept {
    return label % 2 == 0 ? static_cast<std::uint32_t>(kBatchSlots) : static_cast<std::uint32_t>(1 + label * 341);
}

// The word of one element: a function of the batch, the position and the
// array, so a value in a wrong batch, slot or array differs.
[[nodiscard]] constexpr std::uint64_t word_of(std::uint64_t label, std::uint64_t position,
                                              std::uint64_t array) noexcept {
    return (label + 1) * 0x9E3779B97F4A7C15ULL + position * (2 * array + 1) + array;
}

[[nodiscard]] constexpr OpDepth depth_of(std::uint64_t label, std::uint64_t position) noexcept {
    return OpDepth{static_cast<std::uint16_t>((label + position) % 7)};
}

// Writes each element of the five arrays in one nest of five frames, and gives
// the count of the ops of the batch.  Each body names the holders that it
// opens next and the runs of the frames around it.  No body captures the
// batch, because the batch holds the holder of the frame around the body.
[[nodiscard]] std::uint32_t write_batch(HolderBatch& batch, std::uint64_t label) noexcept {
    return batch.entries.with_mut([label, &metas = batch.meta_starts, &scopes = batch.scope_hashes,
                                   &calls = batch.callsite_hashes, &depths = batch.depths](auto entries) noexcept {
        return metas.with_mut([label, &scopes, &calls, &depths, &entries](auto meta_starts) noexcept {
            return scopes.with_mut([label, &calls, &depths, &entries, &meta_starts](auto scope_hashes) noexcept {
                return calls.with_mut(
                    [label, &depths, &entries, &meta_starts, &scope_hashes](auto callsite_hashes) noexcept {
                        return depths.with_mut(
                            [label, &entries, &meta_starts, &scope_hashes, &callsite_hashes](auto depth_run) noexcept {
                                std::uint64_t position = 0;
                                for (TraceRing::Entry& entry : entries) {
                                    entry.schema_hash = SchemaHash{word_of(label, position, 0)};
                                    entry.num_inputs = static_cast<std::uint16_t>(position);
                                    ++position;
                                }
                                position = 0;
                                for (MetaIndex& meta : meta_starts) {
                                    meta = MetaIndex{word_of(label, position, 1)};
                                    ++position;
                                }
                                position = 0;
                                for (ScopeHash& scope : scope_hashes) {
                                    scope = ScopeHash{word_of(label, position, 2)};
                                    ++position;
                                }
                                position = 0;
                                for (CallsiteHash& callsite : callsite_hashes) {
                                    callsite = CallsiteHash{word_of(label, position, 3)};
                                    ++position;
                                }
                                position = 0;
                                for (OpDepth& depth : depth_run) {
                                    depth = depth_of(label, position);
                                    ++position;
                                }
                                return count_of(label);
                            });
                    });
            });
        });
    });
}

// True when the five elements of the slot hold the values of the batch with
// the label.
[[nodiscard]] bool is_written_slot(HolderBatch const& ops, std::uint64_t label, BatchSlot slot) noexcept {
    std::uint64_t const position = slot.raw();
    TraceRing::Entry const entry = ops.entries.read(slot);
    return entry.schema_hash == SchemaHash{word_of(label, position, 0)}
        && entry.num_inputs == static_cast<std::uint16_t>(position)
        && ops.meta_starts.read(slot) == MetaIndex{word_of(label, position, 1)}
        && ops.scope_hashes.read(slot) == ScopeHash{word_of(label, position, 2)}
        && ops.callsite_hashes.read(slot) == CallsiteHash{word_of(label, position, 3)}
        && ops.depths.read(slot) == depth_of(label, position);
}

// What the last stage found: the count of the batches, the count of the ops
// of each batch added, and whether each batch held its values.
struct Summary {
    std::uint64_t batches = 0;
    std::uint64_t ops = 0;
    bool is_exact = true;
};

// The sink takes the summary of the last stage.  Each cell that the sink
// writes has a brand of its own.
template <class BatchesBrand, class OpsBrand>
struct SummarySink {
    ::fixy::Ref<::fixy::Atomic<std::uint64_t>, BatchesBrand> batches;
    ::fixy::Ref<::fixy::Atomic<std::uint64_t>, OpsBrand> ops;

    [[nodiscard]] bool try_push(Summary const& summary) noexcept {
        batches->store_release(summary.is_exact ? summary.batches : 0);
        ops->store_release(summary.is_exact ? summary.ops : 0);
        return true;
    }
};

// Waits for the start signal.  Then it builds each batch in place in a Box,
// fills it in the frame of the Box, and pushes the Box.  It closes its two
// handles at the end.
template <class Input, class Output>
void fill_batches(Input&& in, Output&& out, ::fixy::BgLoadCtx const& ctx) noexcept {
    CRUCIBLE_FATAL_INVARIANT(in.template receive_waiting<ParkAtOnce>(ctx).is_ok());
    for (std::uint64_t label = 0; label < kBatches; ++label) {
        auto [count, filled] =
            ::fixy::with_mut(::fixy::mint_box<HolderBatch>(ctx.cap().alloc), [label](HolderBatch& into) noexcept {
                into.count = write_batch(into, label);
                return into.count;
            });
        CRUCIBLE_FATAL_INVARIANT(count == count_of(label));
        out.template push_waiting<ParkAtOnce>(ctx, std::move(filled))
            .match([](::fixy::Unit) noexcept {},
                   [](cc::PushRefused<BatchBox>) noexcept {
                       ::fixy::fatal("the reading stage closed its input before the end of the stream");
                   });
    }
    std::move(out).close(ctx);
    std::move(in).close(ctx);
}

// Receives each Box, and reads the count and each slot below it through the
// read frame of the Box.  A body of that frame captures the label and the
// slot, and no borrow of the batch leaves it.
template <class Input, class Sink>
void read_batches(Input&& in, Sink&& out, ::fixy::BgLoadCtx const& ctx) noexcept {
    Summary summary{};
    for (;;) {
        ::fixy::Result<BatchBox, cc::NoItem> received = in.template receive_waiting<ParkAtOnce>(ctx);
        if (received.is_err()) break;
        BatchBox const batch = std::move(received).expect("the test above found a batch");
        std::uint64_t const label = summary.batches;
        std::uint32_t const count =
            ::foundation::core::with_view(batch, [](HolderBatch const& ops) noexcept { return ops.count; });
        summary.is_exact = summary.is_exact && count == count_of(label);
        for (std::uint32_t position = 0; position < count && position < kBatchSlots; ++position) {
            BatchSlot const slot = BatchSlot::check(position).expect("the test of the loop bounds the slot");
            summary.is_exact = summary.is_exact
                            && ::foundation::core::with_view(batch, [label, slot](HolderBatch const& ops) noexcept {
                                   return is_written_slot(ops, label, slot);
                               });
        }
        ++summary.batches;
        summary.ops += count;
    }
    CRUCIBLE_FATAL_INVARIANT(out.try_push(summary));
    std::move(in).close(ctx);
}

// Builds the two channels and the two stages, and runs the pipeline.
void run_batch_pipeline(::fixy::BgLoadCtx const& ctx, ::fixy::Atomic<std::uint64_t>& batches,
                        ::fixy::Atomic<std::uint64_t>& ops) noexcept {
    auto start_root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, StartTag>>();
    auto batch_root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, BatchTag>>();
    using Start = cc::ParkedChannel<cc::channel_t<Go, 1, decltype(start_root)>>;
    using Batches = cc::ParkedChannel<cc::box_channel_t<HolderBatch, 2, decltype(batch_root)>>;
    static_assert(Batches::moves_its_items);

    Start start{};
    Batches channel{};
    auto [start_out, start_in] =
        perm::mint_permission_split<Start::producer_tag, Start::consumer_tag>(std::move(start_root));
    auto [batch_out, batch_in] =
        perm::mint_permission_split<Batches::producer_tag, Batches::consumer_tag>(std::move(batch_root));

    auto const run_stages = [&ctx, &batches, &ops](auto go, auto start_end, auto to_reader, auto from_writer) noexcept {
        static_assert(std::is_same_v<cc::stage_output_handle_value_t<decltype(to_reader)>, BatchBox>);
        static_assert(std::is_same_v<cc::stage_input_handle_value_t<decltype(from_writer)>, BatchBox>);

        go.try_push(ctx, Go{}).match(
            [](::fixy::Unit) noexcept {},
            [](cc::PushRefusal) noexcept { ::fixy::fatal("the start channel holds the start signal of one run"); });
        std::move(go).close(ctx);

        auto writer = cc::mint_stage<&fill_batches<decltype(start_end), decltype(to_reader)>>(ctx, std::move(start_end),
                                                                                              std::move(to_reader));
        auto sink = SummarySink{::fixy::to(batches), ::fixy::to(ops)};
        auto reader = cc::mint_stage<&read_batches<decltype(from_writer), decltype(sink)>>(ctx, std::move(from_writer),
                                                                                           std::move(sink));
        cc::mint_pipeline(ctx, std::move(writer), std::move(reader)).run(ctx);
    };

    cc::with_ends(start, std::move(start_out), std::move(start_in),
                  [&, batch_out = std::move(batch_out),
                   batch_in = std::move(batch_in)](auto go, auto start_end) mutable noexcept {
                      cc::with_ends(channel, std::move(batch_out), std::move(batch_in),
                                    [&, go = std::move(go), start_end = std::move(start_end)](
                                        auto to_reader, auto from_writer) mutable noexcept {
                                        run_stages(std::move(go), std::move(start_end), std::move(to_reader),
                                                   std::move(from_writer));
                                    });
                  });
}

// The sum of the counts of the batches of one run.
[[nodiscard]] constexpr std::uint64_t count_each_op() noexcept {
    std::uint64_t total = 0;
    for (std::uint64_t label = 0; label < kBatches; ++label) {
        total += count_of(label);
    }
    return total;
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<std::uint64_t> batches{0};
    ::fixy::Atomic<std::uint64_t> ops{0};
    run_batch_pipeline(ctx, batches, ops);
    CRUCIBLE_FATAL_INVARIANT(batches.load_acquire() == kBatches);
    CRUCIBLE_FATAL_INVARIANT(ops.load_acquire() == count_each_op());
    return 0;
}
