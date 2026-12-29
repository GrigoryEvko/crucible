// A batch of columns of one count moves in a Box through a parked Box channel,
// from the stage that fills it to the stage that reads it.
//
// The batch has the form of the trace batch of the drain stage of the
// background pipeline (crucible/BackgroundThread.h): one FixedColumns of the
// element types of the trace ring.  The first stage builds each batch in place
// with mint_box, fills the free tail of each column through the fill door, and
// pushes the Box.  The second stage receives the Box, and reads each row in one
// read frame of the Box and one scope of the rows.  The channel holds 2
// batches and each wait parks at once, so each stage parks many times.
//
// The test holds four facts for the columns.  mint_box builds them in place,
// because the columns do not move.  The gates of the channel, of a stage and
// of the payload row admit them.  The fill door takes back the filled prefix,
// and its count is the count of the rows.  The reader gets each value that the
// writer wrote, in the order of the batches, and no row past the count.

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

using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;

struct StartTag {};
struct BatchTag {};

struct Go {};

// The count of the rows that a batch holds at most, which is the count of the
// batch of the drain stage.
inline constexpr std::size_t kBatchSlots = 4096;

// The count of the batches of one run.
inline constexpr std::uint64_t kBatches = 12;

struct ColumnBatch {
    ::fixy::FixedColumns<kBatchSlots, TraceRing::Entry, MetaIndex, ScopeHash, CallsiteHash, OpDepth> ops{};
};

using BatchBox = ::fixy::Box<ColumnBatch>;

// The columns do not copy and do not move, so the batch has neither, and only
// a build in place makes one.  The batch carries no effect row.
static_assert(!std::is_copy_constructible_v<ColumnBatch> && !std::is_move_constructible_v<ColumnBatch>);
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

// Writes each element of the free tail of each column through the fill door,
// gives back the prefix of the count of the ops of the batch, and gives that
// count.  The body names the label alone, because the batch holds the key of
// the columns.
[[nodiscard]] std::size_t write_batch(ColumnBatch& batch, std::uint64_t label) noexcept {
    return batch.ops.fill_tail(
        [label](auto entries, auto meta_starts, auto scope_hashes, auto callsite_hashes, auto depth_run) noexcept {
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
            return ::fixy::take_prefix_up_to(std::move(entries), count_of(label));
        });
}

// True when the five elements of the row hold the values of the batch with
// the label.
template <class Rows, class Row>
[[nodiscard]] bool is_written_row(Rows const& rows, std::uint64_t label, Row row) noexcept {
    std::uint64_t const position = row.raw();
    TraceRing::Entry const& entry = rows.at(::fixy::index<0>(), row);
    return entry.schema_hash == SchemaHash{word_of(label, position, 0)}
        && entry.num_inputs == static_cast<std::uint16_t>(position)
        && rows.at(::fixy::index<1>(), row) == MetaIndex{word_of(label, position, 1)}
        && rows.at(::fixy::index<2>(), row) == ScopeHash{word_of(label, position, 2)}
        && rows.at(::fixy::index<3>(), row) == CallsiteHash{word_of(label, position, 3)}
        && rows.at(::fixy::index<4>(), row) == depth_of(label, position);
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
struct FillStage final {};
struct ReadStage final {};

template <class Input, class Output>
void fill_batches(Input&& in, Output&& out, cc::stage_context_t<::fixy::BgLoadCtx, FillStage> const& ctx) noexcept {
    CRUCIBLE_FATAL_INVARIANT(in.template receive_waiting<ParkAtOnce>(ctx).template is<Go>());
    for (std::uint64_t label = 0; label < kBatches; ++label) {
        auto [count, filled] =
            ::fixy::with_mut(::fixy::mint_box<ColumnBatch>(ctx.cap().alloc),
                             [label](ColumnBatch& into) noexcept { return write_batch(into, label); });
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

// Receives each Box, and reads each row in one read frame of the Box and one
// scope of the rows of its columns.  The summary comes to the two bodies as
// an argument, the bodies capture the label alone, and no borrow of the batch
// leaves them.
template <class Input, class Sink>
void read_batches(Input&& in, Sink&& out, cc::stage_context_t<::fixy::BgLoadCtx, ReadStage> const& ctx) noexcept {
    Summary summary{};
    for (;;) {
        ::fixy::OneOf<BatchBox, cc::StreamEnded> received = in.template receive_waiting<ParkAtOnce>(ctx);
        if (received.is<cc::StreamEnded>()) break;
        BatchBox const batch = std::move(received).expect<BatchBox>("the test above found a batch");
        std::uint64_t const label = summary.batches;
        const auto read_rows = [label](auto rows, Summary& found) noexcept {
            for (auto const row : rows.rows()) {
                found.is_exact = found.is_exact && is_written_row(rows, label, row);
            }
            return rows.size();
        };
        std::size_t const count = ::foundation::core::with_view(
            batch,
            [&read_rows](ColumnBatch const& ops, Summary& found) noexcept {
                return ::fixy::with_rows(ops.ops.view(), read_rows, found);
            },
            summary);
        summary.is_exact = summary.is_exact && count == count_of(label);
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
    using Batches = cc::ParkedChannel<cc::box_channel_t<ColumnBatch, 2, decltype(batch_root)>>;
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
        CRUCIBLE_FATAL_INVARIANT(cc::mint_pipeline(ctx, std::move(writer), std::move(reader)).run(ctx).is_ok());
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
