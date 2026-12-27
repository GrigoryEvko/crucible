// The last group of the rows of the base (the units of
// bench_alloc_scaling_rows.h), with the box channel rows and the span rows of
// the node stacks, which only the base has.  run_base_rows() runs the three
// groups.

#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/alloc/Spans.h>
#include <foundation/os/PageSource.h>
#include <foundation/permissions/Permission.h>

#include "bench_alloc_scaling_rows.h"

namespace bench_alloc {

namespace {

namespace perm = ::foundation::permissions;

static_assert(ConstantAdapter<BaseAdapter>, "the base adapter meets the concept of an allocator with a Constant");

// The context that starts the worker of a box channel row: Bg for the
// thread, Alloc for its frame.
using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

// The message of the box channel row: 64 bytes, a stamp and its payload.
struct Message {
    std::uint64_t stamp = 0;
    ::fixy::FixedArray<std::uint64_t, 7> payload{};
};

struct BoxRowTag final {};

// The op of the window loop of a box channel row: one push of one Box.
struct BoxPushOp {
    static constexpr std::uint64_t kItemsPerOp = 1;
};

constexpr std::uint64_t kMessageStamp = 0x5354414d50424f58;

// The fatal exit of a message whose stamp is not the stamp of the producer.
[[noreturn]] CRUCIBLE_COLD void refuse_message(std::uint64_t stamp) noexcept {
    ::fixy::fatal("a Box of the box channel row holds the stamp {}, not the stamp of its producer", stamp);
}

// The window of one box channel row: the main thread mints each Box and
// pushes it, and a worker beside it pops each Box and drops it (the rows).
// The worker runs through run_beside of fixy/os/ThreadTasks.h, and its body
// owns the consumer end of the channel.
[[nodiscard]] RowResult run_box_channel_row_on(RowControl& control, bench::Spread const& spread, Placement placement,
                                               ::fixy::CpuIndex consumer_cpu) {
    auto root = perm::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, BoxRowTag>>();
    using Channel = ::fixy::concurrent::box_channel_t<Message, kMailboxCells, decltype(root)>;
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<typename Channel::producer_tag, typename Channel::consumer_tag>(std::move(root));
    Channel channel{};
    RowPlaces const places{.spread = spread, .consumer = ::fixy::some(consumer_cpu)};
    StealTicks const steal_before = read_steal(places, ThreadCount{2});
    MemoryReading memory{.start = read_resident()};
    // Each Box that the producer minted ends in the consumer, or in the
    // producer when the row stopped while the ring was full.
    std::uint64_t minted = 0;
    std::uint64_t kept = 0;
    ::fixy::CpuIndex const main_cpu =
        spread.of_slot(bench::kMeasuringSlot).expect("a row has the slot of the main thread");
    // The measure of the main thread over the push of the frame below.
    auto measure_row = [&control, &memory, main_cpu, placement](auto const& push) noexcept {
        while (control.ready.value.load_acquire() < 1)
            CRUCIBLE_SPIN_PAUSE;
        auto const pushes = [&push] [[gnu::always_inline]] (std::uint64_t count) noexcept {
            for (std::uint64_t pushed = 0; pushed < count; ++pushed)
                push();
        };
        Window const window = run_window_loop<BoxPushOp>(control, pushes, main_cpu);
        memory.steady = read_resident();
        ::fixy::FixedArray<double, bench::kWindows> window_mops{};
        std::uint64_t all_items = 0;
        std::uint64_t all_wall_ns = 0;
        for (WindowIndex const index : window.items.indices()) {
            std::uint64_t const wall_ns = window.wall_ns.at(index);
            all_items += window.items.at(index);
            all_wall_ns += wall_ns;
            double const mops = wall_ns == 0
                                  ? 0.0
                                  : static_cast<double>(window.items.at(index)) * 1000.0 / static_cast<double>(wall_ns);
            window_mops.set(index, mops);
        }
        RowResult result{.threads = ThreadCount{2},
                         .placement = placement,
                         .centi_mops = all_wall_ns == 0 ? 0 : all_items * 100000 / all_wall_ns,
                         .windows = bench::spread_of_windows(window_mops.view()),
                         .paused_windows = bench::detail::paused_windows_of(window.lost_ns.view(), window.pause.basis),
                         .window_pause = window.pause};
        for (::fixy::Index<kLatencyReports> const report : kLatencyBatches.indices()) {
            std::size_t const batch = kLatencyBatches.at(report);
            ::fixy::FixedText<64> detail{};
            if (batch == 1) {
                static_cast<void>(::fixy::format(detail, "latency of one push, 2 threads, {}", name_of(placement))
                                      .expect("the detail of a report fits in 64 characters"));
            } else {
                static_cast<void>(::fixy::format(detail, "mean of {} pushes, 2 threads, {}", batch, name_of(placement))
                                      .expect("the detail of a report fits in 64 characters"));
            }
            bench::Report measured = measure_beside_clock(main_cpu, [&] {
                return run_of(AllocatorKind::base, RowKind::box_channel, detail.view())
                    .core(main_cpu)
                    .batch(batch)
                    .samples(kLatencySamples)
                    .warmup(kLatencyWarmup)
                    .max_wall_ms(kLatencyMs)
                    .measure([&push] { push(); });
            });
            result.latency.set(report, std::move(measured));
        }
        control.phase.phase.store_release(Phase::Stop);
        return result;
    };
    ::fixy::thread::ThreadOptions const options{
        .name = "alloc-box-pop",
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(consumer_cpu).expect("a CPU of a spread has a mask"),
    };
    std::uint64_t consumer_dropped = 0;
    RowResult result{};
    // The frame door opens the two ends before the window.  The worker starts
    // and joins in its body, so each end ends inside the frame.  A report owns
    // its samples, so the row is no result of the frame: the body moves it
    // into result.
    ::fixy::concurrent::with_ends(
        channel, std::move(producer_perm), std::move(consumer_perm),
        [&control, &measure_row, &options, &minted, &kept, &consumer_dropped, &result](auto producer,
                                                                                       auto consumer) noexcept {
            // The push reaches the linear producer handle through a Ref.
            auto const push = [&control, sender = ::fixy::to(producer), &minted,
                               &kept] [[gnu::always_inline]] () noexcept {
                ::fixy::Box<Message> box = ::fixy::mint_box<Message>(bench_alloc(), Message{.stamp = kMessageStamp});
                ++minted;
                ::fixy::Option<::fixy::Box<Message>> rest = sender->try_push(std::move(box));
                while (rest.is_some()) {
                    if (read_phase(control) == Phase::Stop) {
                        ++kept;
                        return;
                    }
                    CRUCIBLE_SPIN_PAUSE;
                    rest = sender->try_push(std::move(rest).expect("the test above found a Box"));
                }
            };
            auto measure = [&measure_row, &push]() noexcept { return measure_row(push); };
            // The worker owns the consumer end: it pops each Box and drops it
            // until the row stops, then it takes each Box that the ring still
            // holds.  It gives the count of the Box values that it dropped.
            auto popper = [&control, owned = std::move(consumer)]() mutable noexcept {
                auto end = std::move(owned);
                std::uint64_t dropped = 0;
                static_cast<void>(control.ready.value.fetch_add_acq_rel(1));
                auto const drop = [&dropped](::fixy::Box<Message>&& box) noexcept {
                    ::fixy::Box<Message> const ended{std::move(box)};
                    auto const stamp = ::foundation::core::with_view(
                        ended, [](Message const& message) noexcept { return message.stamp; });
                    if (stamp != kMessageStamp) [[unlikely]]
                        refuse_message(stamp);
                    ++dropped;
                };
                while (read_phase(control) != Phase::Stop) {
                    ::fixy::Option<::fixy::Box<Message>> popped = end.try_pop();
                    if (popped.is_none()) {
                        CRUCIBLE_SPIN_PAUSE;
                        continue;
                    }
                    drop(std::move(popped).expect("the test above found a Box"));
                }
                for (::fixy::Option<::fixy::Box<Message>> popped = end.try_pop(); popped.is_some();
                     popped = end.try_pop())
                    drop(std::move(popped).expect("the loop test found a Box"));
                ::foundation::linear::drop(std::move(end));
                return dropped;
            };
            auto values = ::fixy::thread::run_beside(Starter{eff::testing::bg()}, options, std::move(popper), measure)
                              .expect("the thread door starts the worker of a box channel row");
            consumer_dropped = values.at(::foundation::core::index<0>());
            result = std::move(values.at(::foundation::core::index<1>()));
            ::foundation::linear::drop(std::move(producer));
        });
    if (minted != consumer_dropped + kept) [[unlikely]]
        ::fixy::fatal("the box channel row minted {} Box values, the consumer dropped {} and the producer kept {}",
                      minted, consumer_dropped, kept);
    memory.end = read_resident();
    std::size_t harness = 0;
    for (bench::Report const& report : result.latency)
        harness += sample_bytes_of(report).raw();
    memory.harness = ByteCount{harness};
    result.memory = memory;
    result.steal_ms = steal_ms_between(::fixy::side_as<bench::side::ReadingBefore>(steal_before),
                                       ::fixy::side_as<bench::side::ReadingAfter>(read_steal(places, ThreadCount{2})));
    return result;
}

// The row of the box channel.  The control of the row lives on the heap, and
// the row runs in the frame of its Box.  The result owns its reports, so it
// is no result of a frame: the body moves it into result.
[[nodiscard]] RowResult run_box_channel_row(bench::Spread const& spread, Placement placement,
                                            ::fixy::CpuIndex consumer_cpu) {
    ::fixy::Box<RowControl> boxed = ::fixy::mint_box<RowControl>(bench_alloc());
    RowResult result{};
    boxed =
        ::fixy::with_mut(std::move(boxed), [&spread, placement, consumer_cpu, &result](RowControl& control) noexcept {
            result = run_box_channel_row_on(control, spread, placement, consumer_cpu);
        });
    return result;
}

}  // namespace

void run_box_channel_rows(bench::Spread const& spread, RunRecord& record) {
    bench::print("\n=== base box-channel: a Box of 64 bytes across a PermissionedBoxChannel ===\n");
    ::fixy::FixedList<RowResult, kMaxRows> rows{};
    ::fixy::FixedArray<Placement, 2> const placements{Placement::same_l3, Placement::other_l3};
    for (Placement const placement : placements) {
        ::fixy::Option<::fixy::CpuIndex> consumer = consumer_cpu_of(spread, placement);
        if (consumer.is_none()) continue;
        static_cast<void>(rows.append(run_box_channel_row(spread, placement,
                                                          std::move(consumer).expect("the test above found a CPU")))
                              .expect("a workload has at most kMaxRows rows"));
    }
    if (rows.size() == 0) return;
    using BoxRow = Pair<BaseAdapter>;
    EfficiencyBase const base{.producers = 1,
                              .centi_mops = rows.get(0).expect("the test above found a row")->centi_mops};
    std::move(rows).drain([&base, &record](RowResult&& row) noexcept {
        print_row<BoxRow>(row, base);
        double const item_ns = row.windows.median > 0.0 ? 1000.0 / row.windows.median : 0.0;
        add_summary(record, Summary{.allocator = AllocatorKind::base,
                                    .row = RowKind::box_channel,
                                    .threads = row.threads,
                                    .placement = row.placement,
                                    .item_ns = item_ns});
        for (auto const index : row.latency.indices())
            bench::add_report(record.reports, row.latency.exchange(index, bench::Report{}));
    });
}

namespace {

namespace alloc = ::foundation::alloc;
namespace os = ::foundation::os;

// The node of the CPU of the calling thread, or node 0 on a host that tells
// no node.
[[nodiscard]] os::NumaNodeId node_of_thread() noexcept {
    return os::current_node().match([](os::NumaNodeId found) noexcept { return found; },
                                    [](os::Errno) noexcept { return os::NumaNodeId::constant<0>(); });
}

// The set of one node.
[[nodiscard]] os::NumaNodeSet set_of(os::NumaNodeId node) noexcept {
    os::NumaNodeSet nodes{};
    nodes.set(node);
    return nodes;
}

// The request of a span of the bytes on the node of the calling thread.
[[nodiscard]] alloc::SpanRequest span_request_of(std::uint64_t bytes) noexcept {
    return alloc::SpanRequest{::fixy::ByteCount{bytes}, os::Placement::unknown()};
}

// Writes the stamp into each byte of a span, and ends the process when its
// first or its last byte then holds another stamp: the span had another
// owner at the same time.
void write_span(alloc::NodeSpan& span, Stamp stamp) noexcept {
    ::fixy::View<std::uint8_t> const bytes = span.view();
    for (std::uint8_t& byte : bytes)
        byte = byte_of(stamp);
    bench::clobber_memory();
    std::uint8_t const first = *bytes.get(0).expect("a span holds its first byte");
    std::uint8_t const last = *bytes.get(bytes.size() - 1).expect("a span holds its last byte");
    if (first != byte_of(stamp) || last != byte_of(stamp)) [[unlikely]]
        refuse_lost_stamp(AllocatorKind::base, ByteCount{bytes.size()});
}

// span-threads of the base: each thread takes a NodeSpan of the bytes on the
// node of its CPU, writes each byte with its stamp, and ends the span (the
// node stacks of foundation/alloc/Spans.h).
template <std::size_t Mebibytes>
struct NodeSpanThreads {
    static constexpr RowKind kRow = RowKind::span_threads;
    static constexpr std::uint64_t kRowBytes = Mebibytes * kMebibyte;
    static constexpr std::uint64_t kItemsPerOp = kRowBytes / kSpanItemBytes;

    struct Shared {};
    // The tally counts the spans that the thread took and ended, as the
    // tally of a reference counts its blocks.
    struct Local {
        Tally tally{};
        Stamp stamp{};
    };

    [[nodiscard]] static Shared mint_shared(ThreadCount /*threads*/) noexcept { return Shared{}; }

    [[nodiscard]] static Local start(Shared& /*shared*/, bench::ThreadSlot slot, ThreadCount /*threads*/) noexcept {
        return Local{.stamp = stamp_of(slot)};
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot /*slot*/) noexcept { return Role::producer; }

    [[gnu::always_inline]] static void op(Shared& /*shared*/, Local& local, RowControl const& /*control*/) noexcept {
        alloc::NodeSpan span =
            alloc::mint_node_span(bench_alloc(), span_request_of(kRowBytes)).expect("the host gives a span of a row");
        count_take(local.tally, ByteCount{kRowBytes});
        write_span(span, local.stamp);
        count_give(local.tally, ByteCount{kRowBytes});
    }

    static void finish(Shared& /*shared*/, Local& /*local*/) noexcept {}
};

// The rows of one size, and the counts of the span source of the process
// over them: the fresh mappings, the takes from a stack and the unmaps.
template <std::size_t Mebibytes>
void run_node_span_size(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, RunRecord& record) {
    alloc::SpanCounts const before = alloc::process_span_counts();
    run_workload_rows<BaseAdapter, NodeSpanThreads<Mebibytes>>(spread, counts, record);
    alloc::SpanCounts const after = alloc::process_span_counts();
    ::fixy::report(::fixy::Sink::Out,
                   "  node stacks over the rows of {} MiB: {} fresh mappings, {} takes from a stack, {} unmaps\n",
                   Mebibytes, after.fresh_maps - before.fresh_maps, after.stack_takes - before.stack_takes,
                   after.unmaps - before.unmaps);
}

// What a span-reuse row does after the take.
enum class AfterTake : std::uint8_t {
    nothing,
    write_each_byte,
};

// One report of the span-reuse rows: the take of a span of the request from
// the source, and a write of each byte when the row writes.
void run_reuse_report(::fixy::CpuIndex cpu, RunRecord& record, alloc::SpanSource& source, alloc::SpanRequest request,
                      ::fixy::TextView detail, AfterTake after) {
    Stamp const stamp = stamp_of(bench::kMeasuringSlot);
    bench::Report report = measure_beside_clock(cpu, [&] {
        return run_of(AllocatorKind::base, RowKind::span_reuse, detail)
            .core(cpu)
            .batch(1)
            .samples(kRoundSamples)
            .warmup(1)
            .max_wall_ms(kRoundMs)
            .measure([&source, request, stamp, after] {
                alloc::NodeSpan span = source.take(request).expect("the host gives a span");
                if (after == AfterTake::write_each_byte) write_span(span, stamp);
                bench::clobber_memory();
            });
    });
    report.print_text();
    add_summary(record, Summary{.allocator = AllocatorKind::base,
                                .row = RowKind::span_reuse,
                                .size = request.bytes.raw(),
                                .item_ns = report.pct.p50});
    bench::add_report(record.reports, std::move(report));
}

}  // namespace

void run_node_span_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, RunRecord& record) {
    run_node_span_size<2>(spread, counts, record);
    run_node_span_size<8>(spread, counts, record);
    run_node_span_size<64>(spread, counts, record);
    run_node_span_size<256>(spread, counts, record);
}

// The span-reuse rows: a span of 256 MiB from a stack of a source of the row,
// whose take writes zero over each byte, against a fresh mapping of 256 MiB:
// an interleaved span, which the source maps at each take and unmaps at each
// end.  Each pair runs with and without a write of each byte after the take,
// so a row tells the cost of the zero on the thread of the take, and the cost
// of the first touch of fresh pages against the memset of resident ones.
void run_span_reuse_rows(::fixy::CpuIndex cpu, RunRecord& record) {
    bench::print("\n=== base span-reuse: the take of a span of 256 MiB from a stack against a fresh mapping ===\n");
    constexpr std::uint64_t kReuseBytes = std::uint64_t{256} * kMebibyte;
    alloc::SpanSource source{
        alloc::reserve_span_registry(::fixy::ElementCount{64}).expect("the host reserves a registry")};
    os::NumaNodeId const node = node_of_thread();
    alloc::SpanRequest const stacked{::fixy::ByteCount{kReuseBytes}, os::Placement::on_node(node)};
    alloc::SpanRequest const fresh{::fixy::ByteCount{kReuseBytes}, os::Placement::interleaved(set_of(node))};
    run_reuse_report(cpu, record, source, stacked, ::fixy::TextView{"take of 256 MiB from a stack, with its memset"},
                     AfterTake::nothing);
    run_reuse_report(cpu, record, source, fresh, ::fixy::TextView{"take of a fresh mapping of 256 MiB"},
                     AfterTake::nothing);
    run_reuse_report(cpu, record, source, stacked, ::fixy::TextView{"take from a stack and a write of each byte"},
                     AfterTake::write_each_byte);
    run_reuse_report(cpu, record, source, fresh, ::fixy::TextView{"take of a fresh mapping and a write of each byte"},
                     AfterTake::write_each_byte);
    alloc::SpanCounts const counts = source.counts();
    ::fixy::report(::fixy::Sink::Out, "  span-reuse source: {} fresh mappings, {} takes from a stack, {} unmaps\n",
                   counts.fresh_maps, counts.stack_takes, counts.unmaps);
}

void run_base_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    if (!arguments.selection.has(BaseAdapter::kind)) return;
    run_base_block_rows(spread, arguments, record);
    run_base_mix_rows(spread, arguments, record);
    run_round_and_span_rows<BaseAdapter>(spread, arguments, record);
}

}  // namespace bench_alloc
