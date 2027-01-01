// A large content from one thread to another one: the loop of chunks of fixy/concurrent/
// ChunkLoop.h beside whole blocks.
//
// Forms
//   blocks   each content is a new block of the heap, and a parked channel of Boxes gives it to the
//            reader, which ends it.  The channel has 64 places for a content of at most 1 MiB and 2
//            places for a larger one
//   turns    a loop of two chunks that each hold a whole content, so two whole blocks take turns
//   chunks   a loop of chunks of 64 KiB, whose number follows the host
//
// Ops
//   stream   the main thread writes one content.  While the memory of the form is full, it waits for
//            the reader, so the median is the time of one content of a stream
//   single   the main thread writes one content and waits until the reader read it to its end
//
// Work
//   adds     each side does one add for each word
//   mixes    each side does one multiply for each word, and each one waits for the one before
//
// Slot 0 is the main thread, which writes.  The reader stands in the L3 group of slot 0, or in the
// second group of the claim.  The first argument picks the rows whose name holds it:
//     python3 utils/bin/loop bench bench_chunk_loop -- single

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

using SideCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
using Word = std::uint64_t;
using Words = ::fixy::View<Word const>;

constexpr std::size_t kKiB = 1024;
constexpr Word kMix = 0x9E3779B97F4A7C15u;

enum class Op : std::uint8_t {
    stream,
    single,
};
enum class Work : std::uint8_t {
    adds,
    mixes,
};
[[nodiscard]] constexpr ::fixy::TextView text_of(Op op) noexcept {
    return op == Op::stream ? ::fixy::TextView{"stream"} : ::fixy::TextView{"single"};
}
[[nodiscard]] constexpr ::fixy::TextView text_of(Work work) noexcept {
    return work == Work::adds ? ::fixy::TextView{"adds"} : ::fixy::TextView{"mixes"};
}

// The word at a position of a content.  With Work::mixes each word waits for the one before it.
template <Work How>
struct Source final {
    Word state = 0;

    [[nodiscard, gnu::always_inline]] Word next(Word position) noexcept {
        if constexpr (How == Work::adds) {
            return state + position;
        } else {
            state = (state ^ position) * kMix;
            return state;
        }
    }
};

template <Work How>
void read_words(Words words, Word& sum) noexcept {
    Word total = sum;
    for (Word const word : words)
        total = How == Work::adds ? total + word : (total ^ word) * kMix;
    sum = total;
}

// The state that the two threads of one row share.
struct alignas(64) RowControl {
    ::fixy::Atomic<Word> contents_read{0};
};

struct Row {
    ::fixy::CpuIndex writer_cpu;
    ::fixy::CpuIndex reader_cpu;
    ::fixy::TextView form;
    ::fixy::TextView place;
    Op op;
};

// Runs the reader on its CPU until the end of the stream, and the writer beside it.
template <Work How, class Reader, class Writer>
[[nodiscard]] bench::Report run_row(Row const& row, std::size_t bytes, Reader reader, Writer writer) noexcept {
    SideCtx const ctx{eff::testing::bg()};
    RowControl control{};
    ::fixy::thread::ThreadOptions const options{
        .name = "bench-reader",
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(row.reader_cpu).expect("a CPU of a claim has a mask"),
    };
    ::fixy::FixedText<96> name{};
    static_cast<void>(
        ::fixy::format(name, "{} {} {} {} KiB {}", text_of(row.op), text_of(How), row.form, bytes / kKiB, row.place));
    auto values = ::fixy::thread::run_beside(
                      ctx, options,
                      [&control, own = std::move(reader)](auto const& own_ctx) mutable noexcept {
                          Word sum = 0;
                          Word contents = 0;
                          while (own.template read_content<How>(own_ctx, sum))
                              control.contents_read.store_release(++contents);
                          bench::do_not_optimize(sum);
                          std::move(own).end(own_ctx);
                      },
                      [&row, &control, &ctx, &name, bytes, own = std::move(writer)]() mutable noexcept {
                          bench::CoreHold const hold{row.writer_cpu};
                          bench::Run run{name};
                          Word contents = 0;
                          auto [report, writer_after] = bench::measure_with(
                              run.core(row.writer_cpu).batch(1).samples(20000).warmup(20).max_wall_ms(400),
                              std::move(own), [&row, &control, &ctx, &contents, bytes](Writer& held) noexcept {
                                  held.template write_content<How>(ctx, contents, bytes / sizeof(Word));
                                  ++contents;
                                  if (row.op == Op::stream) return;
                                  while (control.contents_read.load_acquire() != contents)
                                      CRUCIBLE_SPIN_PAUSE;
                              });
                          std::move(writer_after).end(ctx);
                          return std::move(report);
                      })
                      .expect("the thread door starts the reader of a row");
    return std::move(values.at(::foundation::core::index<1>()));
}

// The two ends of a loop of chunks.
template <class Writer>
struct LoopWriter final {
    Writer writer;

    template <Work How>
    void write_content(SideCtx const& ctx, Word content, std::size_t words) noexcept {
        static_cast<void>(writer.write_content(ctx, [content, words](auto& sink) noexcept {
            Source<How> source{content};
            static_cast<void>(
                sink.put_each(words, [&source](std::size_t position) noexcept { return source.next(position); }));
        }));
    }
    void end(SideCtx const& ctx) && noexcept { static_cast<void>(std::move(writer).close(ctx)); }
};
template <class Reader>
struct LoopReader final {
    Reader reader;

    template <Work How>
    [[nodiscard]] bool read_content(auto const& ctx, Word& sum) noexcept {
        return !reader.read_content(ctx, [&sum](Words words) noexcept { read_words<How>(words, sum); })
                    .template is<cc::StreamEnded>();
    }
    void end(auto const& ctx) && noexcept { static_cast<void>(std::move(reader).close(ctx)); }
};

template <Work How, class Shape>
[[nodiscard]] bench::Report run_loop(Row const& row, std::size_t bytes, cc::HostFacts const& host) noexcept {
    return cc::mint_chunk_loop<Shape>(host, [&row, bytes](auto&, auto writer, auto reader) noexcept {
        return run_row<How>(row, bytes, LoopReader<decltype(reader)>{std::move(reader)},
                            LoopWriter<decltype(writer)>{std::move(writer)});
    });
}

// The two ends of a channel of whole blocks.
struct Block {
    ::fixy::HeapArray<Word> words{};
};
template <class Producer>
struct BlockWriter final {
    Producer producer;

    template <Work How>
    void write_content(SideCtx const& ctx, Word content, std::size_t words) noexcept {
        eff::Alloc const alloc = eff::testing::test().alloc;
        Source<How> source{content};
        auto block = ::fixy::mint_box<Block>(
            alloc, Block{.words = ::fixy::mint_heap_array_with<Word>(
                             alloc, ::fixy::HeapCount<Word>::expect_fits(words, "a content of the bench"),
                             [&source](std::size_t position) noexcept { return source.next(position); })});
        producer.push_waiting(ctx, std::move(block))
            .match([](::fixy::Unit) noexcept {},
                   [](auto refused) noexcept { static_cast<void>(std::move(refused).take_item()); });
    }
    void end(SideCtx const& ctx) && noexcept { std::move(producer).close(ctx); }
};
template <class Consumer>
struct BlockReader final {
    Consumer consumer;

    template <Work How>
    [[nodiscard]] bool read_content(auto const& ctx, Word& sum) noexcept {
        return consumer.receive_waiting(ctx).match(
            [&sum](::fixy::Box<Block> block) noexcept {
                read_words<How>(block->words.view(), sum);
                return true;
            },
            [](cc::StreamEnded) noexcept { return false; });
    }
    void end(auto const& ctx) && noexcept { std::move(consumer).close(ctx); }
};

struct BlocksTag {};

template <Work How, std::size_t Places>
[[nodiscard]] bench::Report run_blocks(Row const& row, std::size_t bytes) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, BlocksTag>>();
    using Channel = cc::ParkedChannel<cc::box_channel_t<Block, Places, decltype(root)>>;
    Channel channel{};
    auto [push_token, pop_token] =
        perm::mint_permission_split<typename Channel::producer_tag, typename Channel::consumer_tag>(std::move(root));
    return cc::with_ends(channel, std::move(push_token), std::move(pop_token),
                         [&row, bytes](auto producer, auto consumer) noexcept {
                             return run_row<How>(row, bytes, BlockReader<decltype(consumer)>{std::move(consumer)},
                                                 BlockWriter<decltype(producer)>{std::move(producer)});
                         });
}

// The facts of the host.  The load is a cold function, and GCC takes the code after a cold call for cold
// code.  So this door is noipa, and the rows of main stay hot (the print doors of bench/bench_harness.h).
[[nodiscard, gnu::noipa]] cc::HostFacts load_host() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    return cc::ParallelismRule::load_host_facts(startup);
}

using RowReports = ::fixy::FixedList<bench::Report, 96>;
// The first argument, or the empty text for each row.
using Wanted = ::fixy::FixedText<16>;

constexpr cc::ChunkBytes kChunk{64 * kKiB};
using Chunks = cc::ChunksOf<Word, kChunk, cc::MostChunks{64}>;
// A chunk of one whole content and its header.
template <std::size_t Bytes>
using Turns = cc::ChunksOf<Word, cc::ChunkBytes{Bytes + cc::chunk_header_bytes}, cc::MostChunks{2}>;

template <Work How, std::size_t Bytes>
void report_size(RowReports& reports, Row row, Wanted const& wanted, cc::HostFacts const& host) noexcept {
    auto const keep = [&reports](bench::Report report) noexcept {
        report.print_text();
        bench::add_report(reports, std::move(report));
    };
    auto const is_wanted = [word = wanted.view(), &row](::fixy::TextView form) noexcept {
        return word.size() == 0 || word == form || word == row.place || word == text_of(row.op) || word == text_of(How);
    };
    constexpr std::size_t kPlaces = Bytes <= 1024 * kKiB ? 64 : 2;
    if (is_wanted("blocks")) {
        row.form = "blocks";
        keep(run_blocks<How, kPlaces>(row, Bytes));
    }
    if (is_wanted("turns")) {
        row.form = "turns";
        keep(run_loop<How, Turns<Bytes>>(row, Bytes, host));
    }
    if (is_wanted("chunks")) {
        row.form = "chunks";
        keep(run_loop<How, Chunks>(row, Bytes, host));
    }
}

template <Work How>
void report_work(RowReports& reports, Row const& row, Wanted const& wanted, cc::HostFacts const& host) noexcept {
    report_size<How, 256 * kKiB>(reports, row, wanted, host);
    // A full batch of the trace ring: 4096 rows of 92 bytes.
    report_size<How, 368 * kKiB>(reports, row, wanted, host);
    report_size<How, 3 * kKiB * kKiB>(reports, row, wanted, host);
    report_size<How, 24 * kKiB * kKiB>(reports, row, wanted, host);
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim)
        bench::print("  No claimed core.  Other work can use the CPUs of the slots, so each row is noisy\n");
    ::fixy::os::Args const arguments = ::fixy::os::args();
    Wanted wanted{};
    for (::fixy::CText const word : arguments.get(1))
        static_cast<void>(::fixy::format(wanted, "{}", word.view()));
    cc::HostFacts const host = load_host();
    bench::print("  a loop of 64 KiB chunks has {} chunks here\n",
                 cc::count_chunks_for<kChunk, cc::MostChunks{64}>(host).raw());

    ::fixy::CpuIndex const writer = spread.of_slot(bench::kMeasuringSlot).expect("a spread has a slot");
    ::fixy::AffinityMask const group = bench::read_l3_group(writer);
    ::fixy::Option<::fixy::CpuIndex> near{};
    ::fixy::Option<::fixy::CpuIndex> far{};
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        ::fixy::CpuIndex const cpu = spread.of_slot(bench::ThreadSlot{slot}).expect("a slot below the count");
        if (group.holds(cpu)) {
            if (near.is_none()) near = ::fixy::some(cpu);
        } else if (far.is_none()) {
            far = ::fixy::some(cpu);
        }
    }
    RowReports reports{};
    auto const report_place = [&](::fixy::Option<::fixy::CpuIndex> const& reader, ::fixy::TextView place) noexcept {
        for (::fixy::CpuIndex const cpu : reader) {
            for (Op const op : ::fixy::FixedArray<Op, 2>{Op::stream, Op::single}) {
                Row const row{.writer_cpu = writer, .reader_cpu = cpu, .form = "", .place = place, .op = op};
                report_work<Work::adds>(reports, row, wanted, host);
                report_work<Work::mixes>(reports, row, wanted, host);
            }
        }
        if (reader.is_none()) bench::print("  no core for the reader in the {}\n", place);
    };
    report_place(near, "same L3");
    report_place(far, "other L3");
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
