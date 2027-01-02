// The pipeline router against running the same stages in order on the
// calling thread.  The small pipeline fits one core's private cache, so the
// router runs it inline and must cost no more than the direct run.  The
// large pipeline does not fit, so the router gives each stage a thread and
// must beat the direct run.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/Stage.h>
#include <fixy/os/Topology.h>

#include <foundation/effects/Ctx.h>

#include "bench_harness.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace cc = fixy::concurrent;

namespace pipeline_dispatch_bench {

constexpr std::size_t KiB = 1024;
constexpr std::size_t MiB = 1024 * KiB;
constexpr std::size_t kLargeStageBytes = 20 * MiB;
constexpr std::size_t kLargeStages = 5;
constexpr std::size_t kLargeStageWords = kLargeStageBytes / sizeof(std::uint64_t);

[[nodiscard]] constexpr fixy::HotFgCtx grant_foreground() noexcept {
    return foundation::effects::testing::foreground();
}
// The router starts threads, so the context that runs it must own Bg.
[[nodiscard]] constexpr fixy::BgDrainCtx grant_coordinator() noexcept {
    return fixy::BgDrainCtx{foundation::effects::testing::bg()};
}
// The allocation capability of the words of the large stages.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// A list of the stage types of one pipeline.  It holds no value.
template <class... Stages>
struct StageList {};

// Handles that never block and carry the working set that the router reads.
// The stages chain, so each handle names the same channel.
struct IntChannel {};

template <std::size_t Ws>
struct Consumer {
    using channel_type = IntChannel;
    static constexpr std::size_t per_call_working_set = Ws;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::fixy::Option<int> try_pop() noexcept { return ::fixy::Option<int>::some(1); }
};

template <std::size_t Ws>
struct Producer {
    using channel_type = IntChannel;
    static constexpr std::size_t per_call_working_set = Ws;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

// The words of the large stages.  The stages only read them, so the array is
// const, and its initializer fills it before main.
[[nodiscard]] static ::fixy::HeapArray<std::uint64_t> make_large_data() {
    return ::fixy::mint_heap_array_with<std::uint64_t>(
        kAlloc, ::fixy::HeapCount<std::uint64_t>::constant<kLargeStageWords * kLargeStages>(),
        [](std::size_t i) noexcept -> std::uint64_t { return i * 11400714819323198485ULL; });
}

::fixy::FixedArray<std::uint64_t, 1024> small_data{};
::fixy::HeapArray<std::uint64_t> const large_data = make_large_data();
std::uint64_t small_sink = 0;

struct alignas(64) SinkCell {
    std::uint64_t value = 0;
};

static_assert(sizeof(SinkCell) == 64);
static_assert(alignof(SinkCell) == 64);

::fixy::FixedArray<SinkCell, kLargeStages> large_sinks{};

// A multiply-xorshift chain over each word, so a stage does work in
// proportion to the bytes it touches.  O(words * Rounds).
template <std::size_t Rounds, std::uint64_t Seed, std::uint64_t Multiplier, unsigned Shift, std::uint64_t Increment>
[[nodiscard]] static std::uint64_t mix_words(::fixy::View<const std::uint64_t> words) noexcept {
    std::uint64_t acc = Seed;
    for (const std::uint64_t word : words) {
        std::uint64_t x = word ^ acc;
        for (std::size_t round = 0; round < Rounds; ++round) {
            x = (x * Multiplier) ^ (x >> Shift);
        }
        acc ^= x + Increment;
    }
    return acc;
}

// The stages run under the foreground context, which sets no mask.
constexpr fixy::concurrent::keeps_cpus_of_starter kForegroundStage{"a foreground stage of this bench sets no mask"};

// A small stage mixes Count words of small_data from Begin.
template <std::size_t Ws, std::size_t Begin, std::size_t Count>
[[= kForegroundStage]] static void small_stage(Consumer<Ws>&&, Producer<Ws>&&) noexcept {
    static_assert(Begin + Count <= decltype(small_data)::size());
    // The window of a View of a fixed extent at constant positions has no
    // check that runs.
    const ::fixy::FixedArray<std::uint64_t, 1024>& data = small_data;
    small_sink ^= mix_words<4, 0x9E3779B97F4A7C15ULL, 0xD1B54A32D192ED03ULL, 27, 0x94D049BB133111EBULL>(
        ::fixy::View<const std::uint64_t>{
            data.view().template window<Count>(Begin).expect("a small stage reads its words")});
    bench::mark_changed(small_sink);
}

// Large stage Stage mixes its own 20 MiB slice of large_data.
template <std::size_t Stage>
[[= kForegroundStage]] static void large_stage(Consumer<10 * MiB>&&, Producer<10 * MiB>&&) noexcept {
    static_assert(Stage < kLargeStages);
    const ::fixy::HeapArray<std::uint64_t>& data = large_data;
    // Each stage writes only the sink cell of its own index, so no two threads write one cell.
    SinkCell sink = large_sinks.at(::fixy::index<Stage>());
    sink.value ^= mix_words<8, 0x243F6A8885A308D3ULL, 0x9E3779B97F4A7C15ULL, 29, 0xD1B54A32D192ED03ULL>(
        data.view().window(Stage * kLargeStageWords, kLargeStageWords).expect("a large stage reads its own slice"));
    bench::mark_changed(sink.value);
    large_sinks.set(::fixy::index<Stage>(), sink);
}

using SmallStages = StageList<cc::Stage<&small_stage<1 * KiB, 0, 256>, fixy::HotFgCtx>,
                              cc::Stage<&small_stage<1536, 256, 384>, fixy::HotFgCtx>,
                              cc::Stage<&small_stage<1536, 640, 384>, fixy::HotFgCtx>>;

template <std::size_t... Stage>
auto large_stage_list(std::index_sequence<Stage...>) -> StageList<cc::Stage<&large_stage<Stage>, fixy::HotFgCtx>...>;

using LargeStages = decltype(large_stage_list(std::make_index_sequence<kLargeStages>{}));

template <class Stage, class List>
inline constexpr bool is_listed_v = false;

template <class Stage, class... Listed>
inline constexpr bool is_listed_v<Stage, StageList<Listed...>> = (std::same_as<Stage, Listed> || ...);

// The stages of this bench, and no other stage, opt in to the inline run.
template <class Stage>
concept IsBenchStage = is_listed_v<Stage, SmallStages> || is_listed_v<Stage, LargeStages>;

}  // namespace pipeline_dispatch_bench

namespace fixy::concurrent {

template <class Stage>
    requires pipeline_dispatch_bench::IsBenchStage<Stage>
struct is_stage_inline_safe<Stage> : std::true_type {};

}  // namespace fixy::concurrent

namespace pipeline_dispatch_bench {

template <class List>
struct pipeline_of;

template <class... Stages>
struct pipeline_of<StageList<Stages...>> {
    using type = cc::Pipeline<Stages...>;
};

using SmallPipeline = typename pipeline_of<SmallStages>::type;
using LargePipeline = typename pipeline_of<LargeStages>::type;

static_assert(SmallPipeline::aggregate_per_call_working_set == 8 * KiB);
static_assert(LargePipeline::aggregate_per_call_working_set == 100 * MiB);
static_assert(SmallPipeline::inline_safe);
static_assert(LargePipeline::inline_safe);

template <class Stage>
[[nodiscard]] static auto mint_bench_stage() noexcept {
    return cc::mint_stage<Stage::fn_ptr()>(grant_foreground(), typename Stage::consumer_handle_type{},
                                           typename Stage::producer_handle_type{});
}

// Each stage of the list, in order, on the calling thread.
template <class... Stages>
static void run_in_order(StageList<Stages...> /*stages*/) noexcept {
    (mint_bench_stage<Stages>().run(), ...);
}

// The same stages through the router, which picks the inline run or a
// thread per stage.
template <class... Stages>
static void run_through_router(StageList<Stages...> /*stages*/) noexcept {
    CRUCIBLE_FATAL_INVARIANT(
        cc::mint_pipeline(grant_coordinator(), mint_bench_stage<Stages>()...).run(grant_coordinator()).is_ok());
}

static void fill_inputs() {
    for (::fixy::Index<1024> const i : small_data.indices()) {
        small_data.set(i, i.raw() * 1315423911ULL);
    }
}

}  // namespace pipeline_dispatch_bench

int main() {
    using namespace pipeline_dispatch_bench;

    fill_inputs();
    bench::print_system_info();

    // The load of the host facts lets the dispatch of each pipeline read the
    // host.
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::fixy::concurrent::HostFacts host =
        ::fixy::concurrent::ParallelismRule::load_host_facts(startup, bench::host_profiles_of_run());
    bench::print("pipeline dispatch facts: small={}B inline={} large={}B inline={} cpus={}\n",
                 SmallPipeline::aggregate_per_call_working_set, SmallPipeline::will_run_inline() ? 1 : 0,
                 LargePipeline::aggregate_per_call_working_set, LargePipeline::will_run_inline() ? 1 : 0,
                 host.process_cpus);

    using Small = SmallStages;
    using Large = LargeStages;
    ::fixy::FixedArray<bench::Report, 4> reports{
        bench::Run{"pipeline.small.direct"}.samples(2000).warmup(200).no_pin().max_wall_ms(1000).measure(
            [] { run_in_order(Small{}); }),
        bench::Run{"pipeline.small.router"}.samples(2000).warmup(200).no_pin().max_wall_ms(1000).measure(
            [] { run_through_router(Small{}); }),
        bench::Run{"pipeline.large.direct"}.samples(12).warmup(1).no_pin().max_wall_ms(3000).measure(
            [] { run_in_order(Large{}); }),
        bench::Run{"pipeline.large.router"}.samples(12).warmup(1).no_pin().max_wall_ms(3000).measure(
            [] { run_through_router(Large{}); }),
    };
    bench::emit_reports_text(reports.view());

    const double small_ratio = reports.at(::fixy::index<1>()).pct.p50 / reports.at(::fixy::index<0>()).pct.p50;
    const double large_speedup = reports.at(::fixy::index<2>()).pct.p50 / reports.at(::fixy::index<3>()).pct.p50;
    bench::print("\nchecks: small_router/direct={}x large_direct/router={}x\n", ::fixy::Fixed<3>{small_ratio},
                 ::fixy::Fixed<3>{large_speedup});
    // The JSON tail comes last, because the reader reads each line after its
    // marker.
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
