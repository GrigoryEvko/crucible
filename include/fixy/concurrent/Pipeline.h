#pragma once

// Running the stages one after another on the calling thread would deadlock.
// Each stage body is a drain loop: it keeps taking from the channel behind it
// until that channel closes, so the first stage never returns, and the stage
// that would close its channel never starts.  A thread per stage is therefore
// the normal path, and the door of fixy/os/ThreadTasks.h joins the threads
// before run returns.
//
// A stage can opt out of that, but only if its body is a single bounded call
// rather than a drain loop, and only if the working sets are known and small
// enough to stay in one core's private cache.  Splitting bounded work across
// threads at that size costs more than it saves.  ParallelismRule answers the
// size question, so this header holds no cache threshold of its own.
//
// This suits a few long-lived stages.  Many short tasks want a work queue
// instead, since each run here pays for creating and joining the threads.
//
// Every stage settled its own fit with its own context when it was minted, and
// each of its endpoints did the same before that.  What is left to check here
// is that each output feeds the next input on one channel, and that the
// coordinating context can start threads and admits the effects of all the
// stage contexts it is about to start.  The mint checks the context of the
// minting thread, and run checks the context of the thread that starts the
// stages.
//
// A channel is known by its type, and the type carries the brand of the
// root that its permissions grow from.  Two channels of two root sites are
// two types, and the compiler refuses a link across them.  One root site
// that runs two times makes two channels of one type.  The mint compares
// the channel identity of each link one time, and a link across two
// instances ends the process there.

#include <fixy/Ctx.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Stage.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Topology.h>
#include <fixy/concurrent/WorkingSet.h>
#include <fixy/os/Sched.h>
#include <fixy/os/StarterCpus.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/diag/RowHash.h>
#include <foundation/diag/Runtime.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here
// takes a cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct pipeline;
template <typename Edges>
struct pipeline_dag;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

namespace detail {

template <class T>
struct is_stage : std::false_type {};

template <auto FnPtr, class Ctx>
struct is_stage<Stage<FnPtr, Ctx>> : std::true_type {};

template <auto FnPtr, class Ctx>
struct is_stage<MpmcStage<FnPtr, Ctx>> : std::true_type {};

template <auto FnPtr, class Ctx>
struct is_stage<SwmrStage<FnPtr, Ctx>> : std::true_type {};

template <class Stage>
struct stage_ports;

template <auto FnPtr, class Ctx>
struct stage_ports<Stage<FnPtr, Ctx>> {
    using stage_type = Stage<FnPtr, Ctx>;
    static constexpr std::size_t input_count = 1;
    static constexpr std::size_t output_count = 1;

    template <std::size_t I>
        requires(I == 0)
    using input_value_type = typename stage_type::input_value_type;

    template <std::size_t I>
        requires(I == 0)
    using output_value_type = typename stage_type::output_value_type;

    template <std::size_t I>
        requires(I == 0)
    using input_handle_type = typename stage_type::consumer_handle_type;

    template <std::size_t I>
        requires(I == 0)
    using output_handle_type = typename stage_type::producer_handle_type;

    template <std::size_t I>
        requires(I == 0)
    [[nodiscard]] static constexpr auto const& input(stage_type& stage) noexcept {
        return stage.in();
    }

    template <std::size_t I>
        requires(I == 0)
    [[nodiscard]] static constexpr auto const& output(stage_type& stage) noexcept {
        return stage.out();
    }
};

template <auto FnPtr, class Ctx>
struct stage_ports<MpmcStage<FnPtr, Ctx>> {
    using stage_type = MpmcStage<FnPtr, Ctx>;
    static constexpr std::size_t input_count = stage_type::input_count;
    static constexpr std::size_t output_count = stage_type::output_count;

    template <std::size_t I>
        requires(I < input_count)
    using input_value_type = typename stage_type::template input_value_type<I>;

    template <std::size_t I>
        requires(I < output_count)
    using output_value_type = typename stage_type::template output_value_type<I>;

    template <std::size_t I>
        requires(I < input_count)
    using input_handle_type = typename stage_type::template input_handle_type<I>;

    template <std::size_t I>
        requires(I < output_count)
    using output_handle_type = typename stage_type::template output_handle_type<I>;

    template <std::size_t I>
        requires(I < input_count)
    [[nodiscard]] static constexpr auto const& input(stage_type& stage) noexcept {
        return stage.template input<I>();
    }

    template <std::size_t I>
        requires(I < output_count)
    [[nodiscard]] static constexpr auto const& output(stage_type& stage) noexcept {
        return stage.template output<I>();
    }
};

template <auto FnPtr, class Ctx>
struct stage_ports<SwmrStage<FnPtr, Ctx>> {
    using stage_type = SwmrStage<FnPtr, Ctx>;
    static constexpr std::size_t input_count = 1;
    static constexpr std::size_t output_count = 1;

    template <std::size_t I>
        requires(I == 0)
    using input_value_type = typename stage_type::input_value_type;

    template <std::size_t I>
        requires(I == 0)
    using output_value_type = typename stage_type::output_value_type;

    template <std::size_t I>
        requires(I == 0)
    using input_handle_type = typename stage_type::consumer_handle_type;

    template <std::size_t I>
        requires(I == 0)
    using output_handle_type = typename stage_type::writer_handle_type;

    template <std::size_t I>
        requires(I == 0)
    [[nodiscard]] static constexpr auto const& input(stage_type& stage) noexcept {
        return stage.in();
    }

    template <std::size_t I>
        requires(I == 0)
    [[nodiscard]] static constexpr auto const& output(stage_type& stage) noexcept {
        return stage.out();
    }
};

}  // namespace detail

template <class T>
concept IsStage = detail::is_stage<std::remove_cvref_t<T>>::value;

template <class Stage>
    requires IsStage<Stage>
inline constexpr std::size_t stage_input_count_v = detail::stage_ports<std::remove_cvref_t<Stage>>::input_count;

template <class Stage>
    requires IsStage<Stage>
inline constexpr std::size_t stage_output_count_v = detail::stage_ports<std::remove_cvref_t<Stage>>::output_count;

template <class Stage, std::size_t I>
    requires IsStage<Stage>
using stage_input_value_t = typename detail::stage_ports<std::remove_cvref_t<Stage>>::template input_value_type<I>;

template <class Stage, std::size_t I>
    requires IsStage<Stage>
using stage_output_value_t = typename detail::stage_ports<std::remove_cvref_t<Stage>>::template output_value_type<I>;

template <class Stage, std::size_t I>
    requires IsStage<Stage>
using stage_input_handle_t = typename detail::stage_ports<std::remove_cvref_t<Stage>>::template input_handle_type<I>;

template <class Stage, std::size_t I>
    requires IsStage<Stage>
using stage_output_handle_t = typename detail::stage_ports<std::remove_cvref_t<Stage>>::template output_handle_type<I>;

// An output feeds an input when the two carry one payload, their handles
// name one channel, and their handles agree on the capacity of that channel
// (HandlesAgreeOnCapacity).  The payload alone is not sufficient.  A stage
// that writes channel A, before a stage that drains channel B, agrees in
// payload, no value goes from one to the other, and the pipeline never ends.
// The marked system of a stage graph (fixy/concurrent/StageNet.h) reads the
// capacity of an edge from the output handle, so the input handle states the
// same capacity.  The caller checks the two port indices first.
template <class From, std::size_t Output, class To, std::size_t Input>
concept stage_port_feeds = std::is_same_v<stage_output_value_t<From, Output>, stage_input_value_t<To, Input>>
                        && HandlesShareChannel<stage_output_handle_t<From, Output>, stage_input_handle_t<To, Input>>
                        && HandlesAgreeOnCapacity<stage_output_handle_t<From, Output>, stage_input_handle_t<To, Input>>;

template <class S1, class S2>
concept stages_chain = IsStage<S1> && IsStage<S2> && stage_output_count_v<S1> == 1 && stage_input_count_v<S2> == 1
                    && stage_port_feeds<S1, 0, S2, 0>;

// The context here is the one that starts the stages, not the one any stage
// runs under.  It has to admit the effects of all of them together.

namespace detail {

template <class... Stages>
struct pipeline_row_union_impl;

template <>
struct pipeline_row_union_impl<> {
    using type = ::foundation::effects::Row<>;
};

template <class Stage0, class... Rest>
struct pipeline_row_union_impl<Stage0, Rest...> {
    using stage_row = typename std::remove_cvref_t<Stage0>::ctx_type::row_type;
    using rest_row = typename pipeline_row_union_impl<Rest...>::type;
    using type = ::foundation::effects::row_union_t<stage_row, rest_row>;
};

}  // namespace detail

template <class... Stages>
using pipeline_row_union_t = typename detail::pipeline_row_union_impl<std::remove_cvref_t<Stages>...>::type;

// A pipeline starts one thread per stage and joins them, unless the working
// sets are small enough to run inline, and that answer comes from the cache
// sizes probed at run time.  So the context that mints or runs a pipeline
// must own the authority to start threads in every case: Bg or Init, the
// same authority that fixy/os/CpuPinned.h asks of a pin.  The foreground
// hot path owns neither, and a pipeline never starts from it.
// The context owns Alloc too, because the join of the stages posts the open
// envelopes of the heap of the caller (the wait of the caller of
// fixy/os/ThreadTasks.h).  The context also gives the context of each stage
// thread.
template <class Ctx>
concept CtxStartsStageThreads =
    ::foundation::effects::CtxOwnsAnyOf<Ctx, ::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Init>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
    && ::foundation::effects::CtxGivesThreadContexts<Ctx>;

template <class... Stages>
struct StagePack {};

template <class... Edges>
struct EdgePack {};

template <std::size_t From, std::size_t To, std::size_t FromOutput = 0, std::size_t ToInput = 0>
struct StageEdge {
    static constexpr std::size_t from = From;
    static constexpr std::size_t to = To;
    static constexpr std::size_t from_output = FromOutput;
    static constexpr std::size_t to_input = ToInput;
};

template <class Stages, class Edges>
struct StageGraph {};

// The first fault that the check of a stage graph finds.  The checks run in
// the order of the enumerators, and each check reads only what the checks
// before it showed.
//
// The first stage and the last stage are the two ends of a graph.  An edge
// runs from a stage to a later stage, so no edge ends at the first stage
// and no edge starts at the last stage.  The inputs of the first stage are
// the inputs of the graph, and the outputs of the last stage are its
// outputs.  Each other port has exactly one edge, because a port is one end
// of one channel.  A fan-out stage sends a value to two stages, and a fan-in
// stage reads two channels.
//
// Each stage has at least one input and one output.  So when each port has
// its edge, a path of edges connects each stage to the first stage.
//
// The two handles of an edge state the same capacity of its channel
// (HandlesAgreeOnCapacity).  An edge whose two handles state no capacity
// has the fault EdgeCapacityUnstated.  An edge whose one handle states none
// has a fault that names that handle: EdgeOutputCapacityUnstated for the
// handle of the output port of the stage From, EdgeInputCapacityUnstated
// for the handle of the input port of the stage To.  An edge whose handles
// state two capacities has the fault EdgeCapacitiesDisagree.
enum class StageGraphFault : std::uint8_t {
    None,
    NoStage,
    NotAStage,
    NotAnEdge,
    EdgeOutOfRange,
    EdgeRunsBackward,
    EdgeAcrossChannels,
    EdgeCapacityUnstated,
    EdgeOutputCapacityUnstated,
    EdgeInputCapacityUnstated,
    EdgeCapacitiesDisagree,
    InputPortEdgeCount,
    OutputPortEdgeCount,
};

// The result of the check of a stage graph.  For a stage fault, index is
// the position of the stage in the stage pack.  For an edge fault, index is
// the position of the edge in the edge pack.  For a port fault, index and
// port name the port, and edges is its count of edges.
struct StageGraphCheck {
    StageGraphFault fault = StageGraphFault::None;
    std::size_t index = 0;
    std::size_t port = 0;
    std::size_t edges = 0;

    constexpr bool operator==(StageGraphCheck const&) const noexcept = default;
};

namespace detail {

template <class T>
struct is_stage_edge : std::false_type {};

template <std::size_t From, std::size_t To, std::size_t FromOutput, std::size_t ToInput>
struct is_stage_edge<StageEdge<From, To, FromOutput, ToInput>> : std::true_type {};

template <class T>
struct is_stage_graph : std::false_type {};

template <class... Stages, class... Edges>
struct is_stage_graph<StageGraph<StagePack<Stages...>, EdgePack<Edges...>>> : std::true_type {};

template <class Graph>
struct stage_graph_traits;

template <class... Stages, class... Edges>
struct stage_graph_traits<StageGraph<StagePack<Stages...>, EdgePack<Edges...>>> {
    using stage_pack_type = StagePack<Stages...>;
    using edge_pack_type = EdgePack<Edges...>;
};

// The fault of one edge, in a graph whose stages are each a stage.  The edge
// faults follow the three terms of stage_port_feeds in its order, and the
// term of the capacity has four faults: no handle, the output handle alone or
// the input handle alone states no capacity, or the two state two
// capacities.  So an edge that stage_port_feeds admits has no fault.
template <class Edge, class... Stages>
consteval StageGraphFault stage_graph_edge_fault() noexcept {
    if constexpr (Edge::from >= sizeof...(Stages) || Edge::to >= sizeof...(Stages)) {
        return StageGraphFault::EdgeOutOfRange;
    } else if constexpr (Edge::from >= Edge::to) {
        return StageGraphFault::EdgeRunsBackward;
    } else if constexpr (Edge::from_output >= stage_output_count_v<Stages...[Edge::from]>
                         || Edge::to_input >= stage_input_count_v<Stages...[Edge::to]>) {
        return StageGraphFault::EdgeOutOfRange;
    } else if constexpr (!std::is_same_v<stage_output_value_t<Stages...[Edge::from], Edge::from_output>,
                                         stage_input_value_t<Stages...[Edge::to], Edge::to_input>>
                         || !HandlesShareChannel<stage_output_handle_t<Stages...[Edge::from], Edge::from_output>,
                                                 stage_input_handle_t<Stages...[Edge::to], Edge::to_input>>) {
        return StageGraphFault::EdgeAcrossChannels;
    } else if constexpr (!StatesHandleCapacity<stage_output_handle_t<Stages...[Edge::from], Edge::from_output>>
                         && !StatesHandleCapacity<stage_input_handle_t<Stages...[Edge::to], Edge::to_input>>) {
        return StageGraphFault::EdgeCapacityUnstated;
    } else if constexpr (!StatesHandleCapacity<stage_output_handle_t<Stages...[Edge::from], Edge::from_output>>) {
        return StageGraphFault::EdgeOutputCapacityUnstated;
    } else if constexpr (!StatesHandleCapacity<stage_input_handle_t<Stages...[Edge::to], Edge::to_input>>) {
        return StageGraphFault::EdgeInputCapacityUnstated;
    } else if constexpr (!HandlesAgreeOnCapacity<stage_output_handle_t<Stages...[Edge::from], Edge::from_output>,
                                                 stage_input_handle_t<Stages...[Edge::to], Edge::to_input>>) {
        return StageGraphFault::EdgeCapacitiesDisagree;
    } else {
        return StageGraphFault::None;
    }
}

// The first edge with a fault.  Linear in the edges.
template <class... Stages, class... Edges>
consteval StageGraphCheck stage_graph_edge_check(StagePack<Stages...>, EdgePack<Edges...>) noexcept {
    if constexpr (sizeof...(Edges) == 0) {
        return {};
    } else {
        constexpr StageGraphFault faults[] = {stage_graph_edge_fault<Edges, Stages...>()...};
        for (std::size_t index = 0; index < sizeof...(Edges); ++index) {
            if (faults[index] != StageGraphFault::None) return {faults[index], index};
        }
        return {};
    }
}

// The first input of one stage whose count of edges is not one.  Linear in
// the inputs times the edges.
template <class... Edges>
consteval StageGraphCheck stage_input_fault(std::size_t stage, std::size_t input_count) noexcept {
    for (std::size_t port = 0; port < input_count; ++port) {
        const std::size_t edges =
            ((Edges::to == stage && Edges::to_input == port ? std::size_t{1} : std::size_t{0}) + ... + std::size_t{0});
        if (edges != 1) return {StageGraphFault::InputPortEdgeCount, stage, port, edges};
    }
    return {};
}

// The first output of one stage whose count of edges is not one.  Linear in
// the outputs times the edges.
template <class... Edges>
consteval StageGraphCheck stage_output_fault(std::size_t stage, std::size_t output_count) noexcept {
    for (std::size_t port = 0; port < output_count; ++port) {
        const std::size_t edges =
            ((Edges::from == stage && Edges::from_output == port ? std::size_t{1} : std::size_t{0}) + ...
             + std::size_t{0});
        if (edges != 1) return {StageGraphFault::OutputPortEdgeCount, stage, port, edges};
    }
    return {};
}

// The first port whose count of edges is not one, in the order of the
// stages and with the inputs of a stage before its outputs.  The inputs of
// the first stage and the outputs of the last stage are the ends of the
// graph.  Linear in the ports times the edges.
template <class... Stages, class... Edges>
consteval StageGraphCheck stage_graph_port_check(StagePack<Stages...>, EdgePack<Edges...>) noexcept {
    constexpr std::size_t input_counts[] = {stage_input_count_v<Stages>...};
    constexpr std::size_t output_counts[] = {stage_output_count_v<Stages>...};
    constexpr std::size_t last = sizeof...(Stages) - 1;
    for (std::size_t stage = 0; stage <= last; ++stage) {
        const StageGraphCheck input =
            stage == 0 ? StageGraphCheck{} : stage_input_fault<Edges...>(stage, input_counts[stage]);
        if (input.fault != StageGraphFault::None) return input;
        const StageGraphCheck output =
            stage == last ? StageGraphCheck{} : stage_output_fault<Edges...>(stage, output_counts[stage]);
        if (output.fault != StageGraphFault::None) return output;
    }
    return {};
}

// The position of the first false entry of a list that holds a false
// entry.  Linear in the list.
template <std::size_t Count>
consteval std::size_t first_false_entry(bool const (&entries)[Count]) noexcept {
    std::size_t index = 0;
    while (entries[index])
        ++index;
    return index;
}

// The check of a graph.  The first three checks read the types, so each
// check after them reads only stages and edges.  The edge check comes
// before the port check, so the port check counts only edges between ports
// that the graph has.
template <class... Stages, class... Edges>
consteval StageGraphCheck stage_graph_check_of(StagePack<Stages...> stages, EdgePack<Edges...> edges) noexcept {
    if constexpr (sizeof...(Stages) == 0) {
        return {StageGraphFault::NoStage};
    } else if constexpr (!(IsStage<Stages> && ...)) {
        constexpr bool is_stage_at[] = {IsStage<Stages>...};
        return {StageGraphFault::NotAStage, first_false_entry(is_stage_at)};
    } else if constexpr (!(is_stage_edge<Edges>::value && ...)) {
        constexpr bool is_edge_at[] = {is_stage_edge<Edges>::value...};
        return {StageGraphFault::NotAnEdge, first_false_entry(is_edge_at)};
    } else {
        const StageGraphCheck edge_check = stage_graph_edge_check(stages, edges);
        if (edge_check.fault != StageGraphFault::None) return edge_check;
        return stage_graph_port_check(stages, edges);
    }
}

// The check of a stage graph.  The gate reads it only after IsStageGraph
// holds.
template <class Graph>
consteval StageGraphCheck stage_graph_check() noexcept {
    using traits = stage_graph_traits<Graph>;
    return stage_graph_check_of(typename traits::stage_pack_type{}, typename traits::edge_pack_type{});
}

// A function that is not a template, so no unit can specialize the answer.
[[nodiscard]] consteval bool stage_graph_check_holds(StageGraphCheck check) noexcept {
    return check.fault == StageGraphFault::None;
}

template <class Graph>
struct stage_graph_row_union;

template <class... Stages, class... Edges>
struct stage_graph_row_union<StageGraph<StagePack<Stages...>, EdgePack<Edges...>>> {
    using type = pipeline_row_union_t<Stages...>;
};

}  // namespace detail

template <class T>
concept IsStageEdge = detail::is_stage_edge<std::remove_cvref_t<T>>::value;

template <class T>
concept IsStageGraph = detail::is_stage_graph<std::remove_cvref_t<T>>::value;

// The record of the check is the argument of this concept, so a refusal
// prints the fault, the position of the stage or the edge, the port and its
// count of edges.
template <StageGraphCheck Check>
concept StageGraphCheckHolds = detail::stage_graph_check_holds(Check);

template <class Graph>
concept StageGraphWellFormed =
    IsStageGraph<Graph> && StageGraphCheckHolds<detail::stage_graph_check<std::remove_cvref_t<Graph>>()>;

namespace detail {

// The edges of a chain of stages: one edge from each stage to the next, from
// output 0 to input 0.
template <std::size_t... Is>
consteval EdgePack<StageEdge<Is, Is + 1>...> chain_edges_(std::index_sequence<Is...>) noexcept {
    return {};
}

// The stage graph of a chain of stages.
template <class... Stages>
using chain_graph_t = StageGraph<StagePack<std::remove_cvref_t<Stages>...>,
                                 decltype(chain_edges_(std::make_index_sequence<sizeof...(Stages) - 1>{}))>;

}  // namespace detail

// A linear pipeline is the stage graph of its chain, with one edge from each
// stage to the next.  So each link feeds as an edge of a graph does
// (stage_port_feeds), each stage has one output but the last and one input
// but the first, and a refusal prints the record of the check: the fault
// and the place of the link.
template <class... Stages>
concept pipeline_chain =
    sizeof...(Stages) >= 1 && (IsStage<Stages> && ...) && StageGraphWellFormed<detail::chain_graph_t<Stages...>>;

namespace detail {

// True when no other stage of the list names the stage brand of the stage of
// the index I.  A stage whose body names no context of its thread has no
// brand.  Complexity: linear in the count of the stages, at compile time.
template <std::size_t I, class... Stages>
[[nodiscard]] consteval bool is_stage_brand_alone_() {
    constexpr std::meta::info brand = stage_brand_of<std::remove_cvref_t<Stages...[I]>::fn_ptr()>();
    if (brand == ^^void) return true;
    std::size_t count = 0;
    ((count += stage_brand_of<std::remove_cvref_t<Stages>::fn_ptr()>() == brand ? 1 : 0), ...);
    return count == 1;
}

template <class... Stages, std::size_t... Is>
[[nodiscard]] consteval bool do_stages_name_distinct_threads_(std::index_sequence<Is...> /*order*/) {
    return (is_stage_brand_alone_<Is, Stages...>() && ...);
}

}  // namespace detail

// True when no two stages of one pipeline name one stage brand, so two stage
// threads of one run have two brands (the context of a stage in
// fixy/concurrent/StageShape.h).  Two pipelines can name one brand.
// Complexity: quadratic in the count of the stages, at compile time.
template <class... Stages>
concept StagesNameDistinctThreads =
    detail::do_stages_name_distinct_threads_<Stages...>(std::index_sequence_for<Stages...>{});

// True when each stage runs under the context of a run (StageRunsUnder of
// fixy/concurrent/Stage.h).
template <class Ctx, class... Stages>
concept StagesRunUnder = (std::remove_cvref_t<Stages>::template runs_under<Ctx> && ...);

// The places of the thread of a stage (the place of a stage of
// fixy/concurrent/StageShape.h).  The place is a part of the type of the start of
// that thread, so a start has a mask only for a stage that begins near its feeder.
//   NearItsFeeder          begins in the L3 group of the threads that feed the run,
//                          where that group has a free core, else on their node, and
//                          keeps the node, or pins to one reserved CPU
//                          (place_stages).  A run that names no feeder takes the
//                          cluster with the most free CPUs
//   OnTheCpusOfItsStarter  keeps the mask of the thread that runs the pipeline, as
//                          its body states
struct NearItsFeeder final {};
struct OnTheCpusOfItsStarter final {};

namespace detail {

// The place of a stage, which its context gives, or void for a stage whose body
// contradicts it.  A body states that the thread keeps the CPUs of its starter one
// time under a context that sets no mask, and never under one that sets a mask.
template <class Stage>
[[nodiscard]] consteval std::meta::info place_of_stage_() {
    using Bare = std::remove_cvref_t<Stage>;
    std::size_t const statements = count_starter_statements<Bare::fn_ptr()>();
    if (::fixy::sched::CtxFitsRuntimeAffinity<typename Bare::ctx_type>)
        return statements == 0 ? ^^NearItsFeeder : ^^void;
    return statements == 1 ? ^^OnTheCpusOfItsStarter : ^^void;
}

}  // namespace detail

template <class Stage>
using stage_place_t = [:detail::place_of_stage_<Stage>():];

// True when each stage states its place.
template <class... Stages>
concept StagesStateTheirPlace = (!std::is_void_v<stage_place_t<Stages>> && ...);

template <class Ctx, class... Stages>
concept CtxFitsPipeline = ::foundation::effects::IsCtx<Ctx> && CtxStartsStageThreads<Ctx> && pipeline_chain<Stages...>
                       && StagesNameDistinctThreads<Stages...> && StagesRunUnder<Ctx, Stages...>
                       && ::foundation::effects::is_subrow(^^pipeline_row_union_t<Stages...>, ^^typename Ctx::row_type)
                       && StagesStateTheirPlace<Stages...>;

template <class Graph>
    requires StageGraphWellFormed<Graph>
using stage_graph_row_union_t = typename detail::stage_graph_row_union<std::remove_cvref_t<Graph>>::type;

namespace detail {

template <class Ctx, class... Stages>
[[nodiscard]] consteval bool do_graph_stages_fit_run_(StagePack<Stages...> /*stages*/) {
    return StagesNameDistinctThreads<Stages...> && StagesRunUnder<Ctx, Stages...>;
}

template <class... Stages>
[[nodiscard]] consteval bool do_graph_stages_state_their_place_(StagePack<Stages...> /*stages*/) {
    return StagesStateTheirPlace<Stages...>;
}

}  // namespace detail

// The stages of a graph name distinct stage brands, and each runs under the
// context of a run, as for a linear pipeline.
template <class Ctx, class Graph>
concept GraphStagesFitRun = detail::do_graph_stages_fit_run_<Ctx>(
    typename detail::stage_graph_traits<std::remove_cvref_t<Graph>>::stage_pack_type{});

// Each stage of a graph states its place, as each stage of a linear pipeline does.
template <class Graph>
concept GraphStagesStateTheirPlace = detail::do_graph_stages_state_their_place_(
    typename detail::stage_graph_traits<std::remove_cvref_t<Graph>>::stage_pack_type{});

template <class Ctx, class Graph>
concept CtxFitsPipelineDag =
    ::foundation::effects::IsCtx<Ctx> && CtxStartsStageThreads<Ctx> && StageGraphWellFormed<Graph>
    && GraphStagesFitRun<Ctx, Graph>
    && ::foundation::effects::is_subrow(^^stage_graph_row_union_t<Graph>, ^^typename Ctx::row_type)
    && GraphStagesStateTheirPlace<Graph>;

template <class Stage>
struct is_stage_inline_safe : std::false_type {};

template <class Stage>
inline constexpr bool is_stage_inline_safe_v = is_stage_inline_safe<std::remove_cvref_t<Stage>>::value;

namespace detail {

template <class Stage, bool = IsStage<Stage>>
struct stage_working_set_traits {
    static constexpr bool known = false;
    static constexpr std::size_t value = unknown_per_call_working_set;
};

template <class Stage>
struct stage_working_set_traits<Stage, true> {
private:
    using S = std::remove_cvref_t<Stage>;

public:
    static constexpr bool known = [] consteval {
        if constexpr (requires { S::aggregate_working_set_known; }) {
            return S::aggregate_working_set_known;
        } else {
            using In = typename S::consumer_handle_type;
            using Out = typename S::producer_handle_type;
            return HasStaticPerCallWorkingSet<In> && HasStaticPerCallWorkingSet<Out>;
        }
    }();

    static constexpr std::size_t value = [] consteval {
        if constexpr (requires { S::aggregate_per_call_working_set; }) {
            return S::aggregate_per_call_working_set;
        } else if constexpr (known) {
            using In = typename S::consumer_handle_type;
            using Out = typename S::producer_handle_type;
            return saturating_ws_add(per_call_working_set_of_v<In>, per_call_working_set_of_v<Out>);
        } else {
            return unknown_per_call_working_set;
        }
    }();
};

template <class... Stages>
[[nodiscard]] consteval std::size_t aggregate_stage_ws() noexcept {
    std::size_t total = 0;
    ((total = saturating_ws_add(total, stage_working_set_traits<std::remove_cvref_t<Stages>>::value)), ...);
    return total;
}

}  // namespace detail

template <class Stage>
inline constexpr bool stage_per_call_ws_known_v = detail::stage_working_set_traits<std::remove_cvref_t<Stage>>::known;

template <class Stage>
inline constexpr std::size_t stage_per_call_ws_v = detail::stage_working_set_traits<std::remove_cvref_t<Stage>>::value;

template <class... Stages>
inline constexpr bool aggregate_per_call_ws_known_v = (stage_per_call_ws_known_v<Stages> && ...);

template <class... Stages>
inline constexpr std::size_t aggregate_per_call_ws_v = detail::aggregate_stage_ws<std::remove_cvref_t<Stages>...>();

template <class... Stages>
inline constexpr bool is_pipeline_inline_safe_v = (is_stage_inline_safe_v<Stages> && ...);

enum class PipelineDispatchKind : std::uint8_t {
    Inline,
    ThreadPerStage,
};

// The mask that the stages of a run take their CPUs from: the mask of the
// caller with no CPU of avoided.  avoided holds the CPUs of the threads that
// feed the run, its producers.  A stage pinned to the CPU of a producer takes
// the time of the producer each time that it wakes, so no stage pins there.
// A mask that held only avoided CPUs gives the empty mask, and each stage of
// the run then runs unpinned.  The mask is read only through its doors, one
// CPU at a time.  Complexity: O(AffinityMask::kBits * AffinityMask::kWords),
// once for each run.
[[nodiscard]] constexpr ::foundation::algebra::lattices::AffinityMask
stage_mask_avoiding(::foundation::algebra::lattices::AffinityMask const& allowed,
                    ::foundation::algebra::lattices::AffinityMask const& avoided) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    using ::foundation::algebra::lattices::AffinityMask;
    AffinityMask kept{};
    for (uint16_t cpu = 0; cpu <= AffinityMask::kMaxCore; ++cpu) {
        if (allowed.contains(cpu) && !avoided.contains(cpu))
            kept = AffinityLattice::join(kept, AffinityMask::single(cpu));
    }
    return kept;
}

// The pin of one stage of a threaded run: the masks that its thread takes, or
// no value for a stage that runs on the mask of the caller.
using StagePin = ::foundation::core::Option<StageMasks>;

// The claim of the CPUs of the stages of one run, and the pin of each stage
// (the placement of the stages).  affinity is the mask of the caller, and
// avoided holds the CPUs of the threads that feed the run.
//   With a reservation (reserved_cpus_of of fixy/os/MachineModel.h) that
//   holds a CPU beside avoided, the candidates are one CPU of each free
//   trusted core of the reserved CPUs, and each stage pins to its one claimed
//   CPU.  The kernel moves no thread onto an isolated CPU, so the stage keeps it.
//   With no reservation, such as in the cpuset of a container, the candidates come
//   from the mask of the caller, and
//   each stage begins on the CPUs near its claimed CPU, cut to that
//   mask: the L3 group, else the node, else the whole mask (nearby_cpus_of of
//   fixy/os/MachineModel.h).  It keeps the CPUs of the node (node_cpus_of), so
//   the scheduler can take it out of a group that other threads fill.  The
//   processes of one host then share those CPUs
//   through the scheduler, and no two of them pin their stages to one CPU.  The
//   one exception is a mask of the caller with one CPU beside avoided: the
//   stages of each process then share that CPU, because no other CPU is left.
// The claim holds the CPUs of the stages in the table of the process in each
// case, so the pools of the process keep off them.  Complexity: the claim of
// claim_stage_cpus, and one walk of the L3 groups and of the nodes for each
// stage.
template <std::size_t Count>
[[nodiscard]] ::foundation::core::Record<StageCpuClaim<Count>, ::foundation::core::FixedArray<StagePin, Count>>
place_stages(CpuClaims& claims, ::fixy::topology::Topology const& host, ::fixy::topology::HostTrust const& trust,
             ::foundation::algebra::lattices::AffinityMask const& affinity,
             ::foundation::algebra::lattices::AffinityMask const& avoided) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    using ::foundation::algebra::lattices::AffinityMask;
    AffinityMask const allowed = stage_mask_avoiding(affinity, avoided);
    AffinityMask const reserved = AffinityLattice::meet(::fixy::topology::reserved_cpus_of(host, affinity), allowed);
    bool const is_reserved = !reserved.is_empty();
    AffinityMask const busy = AffinityLattice::join(avoided, claims.claimed());
    StageCpuClaim<Count> claim = claim_stage_cpus<Count>(
        claims, ::fixy::topology::one_cpu_of_each_trusted_core(host, trust, is_reserved ? reserved : allowed, busy),
        host.cache_clusters(), avoided, NodeCpus{::fixy::topology::nodes_of_cpus(host, trust, avoided)});
    ::foundation::core::FixedArray<StagePin, Count> pins{};
    for (::foundation::core::Index<Count> const stage : ::foundation::core::IndexRange<Count>{}) {
        for (::fixy::CpuIndex const cpu : claim.cpu_of(stage)) {
            AffinityMask const nearby = ::fixy::topology::nearby_cpus_of(host, trust, cpu, allowed);
            StageMasks const masks =
                is_reserved ? StageMasks{.begin = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(nearby)}
                            : StageMasks{.begin = nearby,
                                         .beside = NodeCpus{::fixy::topology::node_cpus_of(host, trust, cpu, allowed)}};
            pins.set(stage, StagePin::some(masks));
        }
    }
    return ::foundation::core::Record{std::move(claim), pins};
}

// True when the reserved CPUs of the affinity of a run, with no CPU of
// avoided and no claimed CPU, hold a free trusted core for each of Count
// stages (the placement of the stages).  Only then does each stage of the run
// keep a CPU of its own, so only then do the stages spin before they park.
// A stage of a host that each process shares, or of a reservation with too
// few cores, shares its CPUs, and a spin there takes the time of another
// thread.  Another run can claim a CPU at the same time, so the answer is a
// bound of the host, not a promise.  Complexity: linear in the CPUs of the
// mask, times the siblings of a CPU.
template <std::size_t Count>
[[nodiscard]] bool reserves_core_for_each_stage(CpuClaims const& claims, ::fixy::topology::Topology const& host,
                                                ::fixy::topology::HostTrust const& trust,
                                                ::foundation::algebra::lattices::AffinityMask const& affinity,
                                                ::foundation::algebra::lattices::AffinityMask const& avoided) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    ::foundation::algebra::lattices::AffinityMask const reserved = AffinityLattice::meet(
        ::fixy::topology::reserved_cpus_of(host, affinity), stage_mask_avoiding(affinity, avoided));
    return ::fixy::topology::one_cpu_of_each_trusted_core(host, trust, reserved,
                                                          AffinityLattice::join(avoided, claims.claimed()))
               .popcount()
        >= Count;
}

// True when the affinity of a run, with no CPU of avoided and no claimed CPU, holds
// a trusted core for each of Count stages, reserved or not.  Other processes can use
// these cores, so a stage does not spin on this answer.  It tells that the stages
// of the run need not take the time of each other.  Complexity: linear in the CPUs
// of the mask, times the siblings of a CPU.
template <std::size_t Count>
[[nodiscard]] bool allows_core_for_each_stage(CpuClaims const& claims, ::fixy::topology::Topology const& host,
                                              ::fixy::topology::HostTrust const& trust,
                                              ::foundation::algebra::lattices::AffinityMask const& affinity,
                                              ::foundation::algebra::lattices::AffinityMask const& avoided) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    return ::fixy::topology::one_cpu_of_each_trusted_core(host, trust, stage_mask_avoiding(affinity, avoided),
                                                          AffinityLattice::join(avoided, claims.claimed()))
               .popcount()
        >= Count;
}

// Gives the calling thread the masks of the pin of its stage.  A pin with no value
// does nothing, and a refused mask is tolerated.  The first
// mask moves the thread to the CPUs where it begins, and the second one only adds
// CPUs (StageMasks).  A stage on one reserved CPU takes one mask.
//
// The masks go through the context-gated surface of fixy/os/Sched.h rather than
// the raw system call.  Only a
// background or startup context is admitted there, so nothing on the hot path
// can repin a running thread.  The function runs one time at
// the start of a stage thread, so it stays out of line.  It is not cold: each
// stage thread calls it, and GCC takes a function that always calls a cold one for
// cold code as a whole.  The start of the thread and the body of the stage in it would
// then be code for size (test/shape/check_hot_sections.py).
template <class Ctx>
    requires ::fixy::sched::CtxFitsRuntimeAffinity<Ctx>
CRUCIBLE_NOINLINE void take_stage_masks(Ctx const& ctx,
                                        ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::sched_setaffinity> set_key,
                                        StagePin const& pin) noexcept {
    for (StageMasks const& masks : pin) {
        static_cast<void>(::fixy::sched::change_affinity_to_mask(ctx, set_key, masks.begin));
        if (masks.keep() == masks.begin) return;
        static_cast<void>(::fixy::sched::change_affinity_to_mask(ctx, set_key, masks.keep()));
    }
}

namespace detail {

// The system calls of the pins of the stages: the read of the affinity mask
// of the calling thread, and its set (fixy/os/GrantKey.h).
using pipeline_syscall_atoms =
    ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>>;

}  // namespace detail
}  // namespace fixy::concurrent

// The grant set of the pins of the stages (the grant sets of
// fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<fixy::concurrent::detail::pipeline_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace fixy::concurrent {

// The start call of a run of a pipeline: a call with no argument that gives
// nothing and does not throw.  The run lends it and calls it at most one time.
template <class Call>
concept StageStartCall = ::foundation::linear::LentNothrowCallTo<void, Call const&>;

namespace detail {

// The CPUs that the calling thread can run on.  A core that the process must
// not use, such as a reserved or an isolated core, is outside that mask, so
// no stage goes there.  An unreadable mask is the empty mask, and each stage
// then runs unpinned.  The context proves that the caller can start threads,
// which is the authority that a pin asks for.  The mask comes from
// read_affinity, the affinity door of fixy/os/Sched.h.  A caller with a place of
// the thread door gives the CPUs of its starter, because its place is for the
// caller alone (fixy/os/StarterCpus.h).
template <class Ctx>
    requires CtxStartsStageThreads<Ctx>
[[nodiscard]] ::foundation::algebra::lattices::AffinityMask caller_affinity_(Ctx const& ctx) noexcept {
    return ::fixy::thread::widen_own_mask(
        ::fixy::sched::read_affinity(
            ctx, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity, pipeline_syscall_atoms>())
            .value_or(::foundation::algebra::lattices::AffinityMask{}));
}

// The pins of a run whose stages all keep the CPUs of their starter.
struct NoStagePins final {};

// The start call of a run that tells nobody (run_stages).
struct NoStartCall final {
    constexpr void operator()() const noexcept {}
};

// What a linear pipeline and a graph do after their gate holds.  The two
// differ in their gate and in the claim that they fold into the row hash, and
// in nothing that runs, so each one holds its stages in this class as a
// private base.  The constructor is public: a caller that holds the stages
// can already run each one, so this class gives no power that the stages do
// not give.
template <class... Stages>
class StageRunner {
public:
    static constexpr std::size_t arity = sizeof...(Stages);
    // The name of the thread of each stage, in the order of the stages.
    using thread_names_type = ::foundation::core::FixedArray<::fixy::thread::ThreadName, arity>;
    static constexpr std::size_t aggregate_per_call_working_set = aggregate_per_call_ws_v<Stages...>;
    static constexpr bool inline_safe = is_pipeline_inline_safe_v<Stages...>;
    static constexpr bool aggregate_working_set_known = aggregate_per_call_ws_known_v<Stages...>;

    static_assert(((!is_stage_inline_safe_v<Stages> || stage_per_call_ws_known_v<Stages>) && ...),
                  "Pipeline inline opt-in requires both stage handles to expose "
                  "static constexpr per_call_working_set");

    [[nodiscard]] explicit constexpr StageRunner(Stages&&... stages) noexcept
        : stages_{std::forward<Stages>(stages)...} {}

    StageRunner(StageRunner const&) = delete("the stages hold linear endpoint handles");
    StageRunner& operator=(StageRunner const&) = delete("the stages hold linear endpoint handles");
    StageRunner(StageRunner&&) noexcept = default;
    StageRunner& operator=(StageRunner&&) noexcept = default;

    // The kind of the dispatch from the host facts of the cell of
    // fixy/concurrent/ParallelismRule.h, at each call.  The read probes
    // nothing, and before the load of the facts it reads the fallback facts.
    [[nodiscard]] static PipelineDispatchKind dispatch_kind() noexcept { return compute_dispatch_kind_(); }

    [[nodiscard]] static bool will_run_inline() noexcept { return dispatch_kind() == PipelineDispatchKind::Inline; }

    // The same question as will_run_inline, asked of a stated cache size
    // instead of the probed one, so a caller can assert at compile time that
    // its pipeline runs inline on the target it is built for.  The runtime
    // answer stays authoritative: on a host smaller than the assertion
    // assumed, dispatch quietly falls back to a thread per stage and only the
    // claim was wrong.  A branching graph sums the working set over every
    // stage, which is the worst case of one token reaching all of them, so a
    // wide fan-out counts each branch.
    template <std::size_t L1dBytes, std::size_t L2Bytes = L1dBytes>
    [[nodiscard]] static consteval bool will_run_inline_v() noexcept {
        if constexpr (!inline_safe || !aggregate_working_set_known) {
            return false;
        } else {
            return (aggregate_per_call_working_set <= L1dBytes) || (aggregate_per_call_working_set <= L2Bytes);
        }
    }

    template <std::size_t I>
        requires(I < arity)
    [[nodiscard]] constexpr auto& stage() & noexcept {
        return stages_.at(::foundation::core::index<I>());
    }

    template <std::size_t I>
        requires(I < arity)
    [[nodiscard]] constexpr auto const& stage() const& noexcept {
        return stages_.at(::foundation::core::index<I>());
    }

    // The class that holds this runner checks the context of the caller
    // against its own gate before it calls here.  The context also gives the
    // authority to read the affinity mask of the caller.
    // The run gives the error number of a stage thread that did not start.
    // Then no stage ran (the errors of fixy/os/ThreadTasks.h), and each stage
    // ends with the runner.
    //
    // The names give the thread of each stage its name, in the order of the
    // stages (ThreadName of fixy/os/ThreadTasks.h).  A stage with an empty
    // name keeps the name of the thread that runs the pipeline.  A run inline
    // starts no thread, so it names none.
    //
    // The run returns only after each stage ended.  So it makes the start call
    // one time on its caller, when the thread of each stage has started.  A run
    // inline makes the call before its first stage, and a run that gives an error
    // makes none.
    template <class Ctx, StageStartCall StartCall>
        requires CtxStartsStageThreads<Ctx>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run_stages(Ctx const& ctx, thread_names_type const& names,
               ::foundation::algebra::lattices::AffinityMask const& avoided, StartCall const& start_call) && noexcept {
        if (will_run_inline()) {
            ::foundation::linear::call_lent(start_call);
            std::move(*this).run_inline_(ctx, std::index_sequence_for<Stages...>{});
            return ::foundation::core::Unit{};
        }
        return std::move(*this).run_threaded_(ctx, names, avoided, start_call, std::index_sequence_for<Stages...>{});
    }

    // True when a threaded run on the caller, with no stage on a CPU of
    // avoided, has a reserved core for each stage (reserves_core_for_each_stage
    // on the topology that the load of the host facts keeps), so its stages
    // can spin.  Before the load no reservation is known, and the answer is
    // false.  The caller asks before the run, on the thread that starts the
    // run.
    template <class Ctx>
        requires CtxStartsStageThreads<Ctx>
    [[nodiscard]] static bool
    has_reserved_core_for_each_stage(Ctx const& ctx,
                                     ::foundation::algebra::lattices::AffinityMask const& avoided) noexcept {
        ::foundation::algebra::lattices::AffinityMask const affinity = caller_affinity_(ctx);
        return ParallelismRule::with_host_topology(
            [&affinity, &avoided](::fixy::topology::Topology const& host) noexcept {
                return reserves_core_for_each_stage<arity>(*process_cpu_claims(), host, ParallelismRule::host_trust(),
                                                           affinity, avoided);
            },
            []() noexcept { return false; });
    }

    // The same question for a core that other processes can use too
    // (allows_core_for_each_stage).  Before the load of the host facts the
    // answer is false.
    template <class Ctx>
        requires CtxStartsStageThreads<Ctx>
    [[nodiscard]] static bool
    has_core_for_each_stage(Ctx const& ctx, ::foundation::algebra::lattices::AffinityMask const& avoided) noexcept {
        ::foundation::algebra::lattices::AffinityMask const affinity = caller_affinity_(ctx);
        return ParallelismRule::with_host_topology(
            [&affinity, &avoided](::fixy::topology::Topology const& host) noexcept {
                return allows_core_for_each_stage<arity>(*process_cpu_claims(), host, ParallelismRule::host_trust(),
                                                         affinity, avoided);
            },
            []() noexcept { return false; });
    }

private:
    [[nodiscard]] static PipelineDispatchKind compute_dispatch_kind_() noexcept {
        if constexpr (inline_safe && aggregate_working_set_known) {
            // The count door gives one thread for a set in the private cache
            // of one core.  It is asked for two parts at least, so a
            // pipeline of one stage reads the same boundary.
            std::size_t const threads = ParallelismRule::count_threads(
                PartShape::own_threads, WorkBudget{.read_bytes = aggregate_per_call_working_set},
                arity < 2 ? std::size_t{2} : arity);
            if (threads == 1) return PipelineDispatchKind::Inline;
        }
        return PipelineDispatchKind::ThreadPerStage;
    }

    // The inline runner runs each stage on the caller.  A stage whose body
    // names a context of the thread of its stage gets one minted on the
    // caller, for that stage only.
    template <class Ctx, std::size_t... Is>
    void run_inline_(Ctx const& ctx, std::index_sequence<Is...>) && noexcept {
        ((void)std::move(stages_.at(::foundation::core::index<Is>())).run(ctx), ...);
    }

    // The start of one threaded stage, of the type of its place: the stage in the
    // Record of the runner and the context of the run.  Only the start of a stage
    // near its feeder holds a pin, which is none when no CPU is free for the stage
    // (place_stages).
    template <class Stage, class Ctx, class Place = stage_place_t<Stage>>
    struct stage_frame_;

    template <class Stage, class Ctx>
    struct stage_frame_<Stage, Ctx, OnTheCpusOfItsStarter> {
        Stage* stage = nullptr;
        Ctx const* ctx = nullptr;
    };

    template <class Stage, class Ctx>
    struct stage_frame_<Stage, Ctx, NearItsFeeder> {
        Stage* stage = nullptr;
        Ctx const* ctx = nullptr;
        StagePin pin{};
    };

    // The count of the stages before the position that begin near their feeder.  Only
    // such a stage claims a CPU, so the count is the position of its pin.
    [[nodiscard]] static consteval std::size_t count_placed_before_(std::size_t position) noexcept {
        std::size_t stage = 0;
        std::size_t placed = 0;
        auto const count = [&stage, &placed, position](bool is_placed) noexcept {
            if (stage < position && is_placed) ++placed;
            ++stage;
        };
        (count(std::is_same_v<stage_place_t<Stages>, NearItsFeeder>), ...);
        return placed;
    }

    // Position is the position of the stage in the run.
    template <std::size_t Position, class Stage, class Ctx, class Pins>
    [[nodiscard]] static stage_frame_<Stage, Ctx> frame_of_stage_(Stage& stage, Ctx const& ctx,
                                                                  [[maybe_unused]] Pins const& pins) noexcept {
        if constexpr (std::is_same_v<stage_place_t<Stage>, NearItsFeeder>) {
            return stage_frame_<Stage, Ctx>{&stage, &ctx,
                                            pins.at(::foundation::core::index<count_placed_before_(Position)>())};
        } else {
            return stage_frame_<Stage, Ctx>{&stage, &ctx};
        }
    }

    // Runs on the thread of one stage.  The thread moves the stage out of
    // the Record, so the stage lives on its own thread and ends there.  The
    // caller waits in the join, so it does not touch the Record while a
    // thread reads it.  A stage near its feeder takes its masks
    // with the context of its own thread, which the thread mints from the
    // context of the run, and the stage mints the context of its body from
    // the context of the run.  A body that moves storage: only this thread
    // empties the frame of the stage.
    template <class Stage, class Ctx>
    [[= ::foundation::linear::moves_own_storage{}]]
        CRUCIBLE_INLINE static void run_threaded_stage_(stage_frame_<Stage, Ctx> const& source) noexcept {
        Stage stage = std::move(*source.stage);
        if constexpr (std::is_same_v<stage_place_t<Stage>, NearItsFeeder>) {
            take_stage_masks(
                ::foundation::effects::detail::mint_thread_context_<stage_thread<Stage>>(*source.ctx),
                ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setaffinity, pipeline_syscall_atoms>(),
                source.pin);
        }
        std::move(stage).run(*source.ctx);
    }

    // The placement of the stages comes from the mask of the caller at each
    // run, with no CPU of avoided, on the topology that the load of the host
    // facts keeps (place_stages).  Each stage claims its CPU in the table of
    // the process (fixy/concurrent/StageCpus.h), so two runs at the same time
    // claim no CPU two times, no stage takes a CPU of avoided, and a mask that
    // the caller sets after the first run still applies.  A stage pins to one
    // CPU only on a reserved CPU of the process, and else it begins on
    // the CPUs near its CPU, such as its L3 group, so the stages of two processes
    // pile onto one CPU only when the mask of the caller holds no second CPU
    // beside avoided.  The candidates are one CPU of each free core by the
    // trust of the host (one_cpu_of_each_trusted_core of
    // fixy/os/MachineModel.h, and ParallelismRule::host_trust), and the
    // cluster of each CPU of avoided comes first, so the stages share the
    // last-level cache of the thread that feeds them, such as the foreground
    // thread, where that cluster has room.  Before the load no reservation is
    // known, so no stage pins.  The run gives its CPUs back after the join.
    // The threads start and join in src/fixy/os/ThreadTasks.cpp, the door of
    // fixy/os/ThreadTasks.h.  The stages wait on each other, so the run gives
    // the error of a stage thread that did not start, and then no stage ran.
    // The CPUs go back in each case.  A stage that keeps the CPUs of its starter
    // claims none, so a run of such stages reads no mask and no topology.
    template <class Ctx, StageStartCall StartCall, std::size_t... Is>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run_threaded_(Ctx const& ctx, thread_names_type const& names,
                  ::foundation::algebra::lattices::AffinityMask const& avoided, StartCall const& start_call,
                  std::index_sequence<Is...> positions) && noexcept {
        constexpr std::size_t placed = count_placed_before_(sizeof...(Is));
        if constexpr (placed == 0) {
            return start_stages_(ctx, names, NoStagePins{}, start_call, positions);
        } else {
            using Placement =
                ::foundation::core::Record<StageCpuClaim<placed>, ::foundation::core::FixedArray<StagePin, placed>>;
            ::foundation::algebra::lattices::AffinityMask const affinity = caller_affinity_(ctx);
            Placement placement = ParallelismRule::with_host_topology(
                [&affinity, &avoided](::fixy::topology::Topology const& host) noexcept -> Placement {
                    return place_stages<placed>(*process_cpu_claims(), host, ParallelismRule::host_trust(), affinity,
                                                avoided);
                },
                [&avoided]() noexcept -> Placement {
                    return Placement{
                        claim_stage_cpus<placed>(
                            *process_cpu_claims(), ::foundation::algebra::lattices::AffinityMask{},
                            ::foundation::core::View<::foundation::algebra::lattices::AffinityMask const>{}, avoided),
                        ::foundation::core::FixedArray<StagePin, placed>{}};
                });
            auto& [affinity_cpus, pins] = placement;
            ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started =
                start_stages_(ctx, names, pins, start_call, positions);
            give_back_stage_cpus(std::move(affinity_cpus));
            return started;
        }
    }

    // Starts the thread of each stage with its frame, makes the start call, and
    // joins the threads.
    template <class Ctx, class Pins, StageStartCall StartCall, std::size_t... Is>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start_stages_(Ctx const& ctx, thread_names_type const& names, Pins const& pins, StartCall const& start_call,
                  std::index_sequence<Is...>) noexcept {
        ::foundation::core::Record<stage_frame_<Stages, Ctx>...> frames{
            frame_of_stage_<Is>(stages_.at(::foundation::core::index<Is>()), ctx, pins)...};
        // Each task holds the name of its stage, which lives in the frame of
        // the caller until the join.
        ::fixy::thread::detail::thread_task tasks[sizeof...(Is)]{
            ::fixy::thread::detail::thread_task{::foundation::core::ErasedCall::of<&run_threaded_stage_<Stages, Ctx>>(
                                                    frames.at(::foundation::core::index<Is>())),
                                                &names.at(::foundation::core::index<Is>())}...};
        ::foundation::core::View<::fixy::thread::detail::thread_task> const threads =
            ::foundation::core::detail::view_of_array_(tasks);
        ::foundation::core::Alloc const alloc =
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx);
        ::fixy::thread::detail::CallProcess const process{};
        CRUCIBLE_TRY(started,
                     ::fixy::thread::detail::start_thread_tasks(threads, ::fixy::thread::ThreadOptions{}, alloc));
        ::foundation::linear::call_lent(start_call);
        // The start call can fork the process (the fork beside the threads of a call).
        process.expect_at_a_join(threads.size());
        ::fixy::thread::detail::join_thread_tasks(threads, alloc);
        return started;
    }

    ::foundation::core::Record<Stages...> stages_;
};

// The run-time half of the link check.  The concept makes sure that the
// two handles of a link name one channel type, and that each of them
// reports its identity or none of them does.  A link of two handles that
// report binds one channel instance, or the mint ends the process.  The
// check runs one time for each link, at the mint, and costs nothing on a
// push.
template <class Out, class In>
[[nodiscard]] constexpr bool link_binds_one_channel_(Out const& out, In const& in) noexcept {
    if constexpr (ReportsChannelIdentity<Out>) {
        auto const identity = out.channel_identity();
        return identity.is_bound() && identity == in.channel_identity();
    } else {
        return true;
    }
}

[[noreturn]] CRUCIBLE_COLD inline void pipeline_link_across_channels_abort_() noexcept {
    ::foundation::diag::report_violation_at_and_abort(
        ::foundation::diag::Category::LinearityViolation,
        "a pipeline joins two channels of one type. One call site minted the root of each channel, so the two "
        "channels have one brand, and the producer of one stage and the consumer of the next act on two channels.");
}

template <class From, std::size_t Output, class To, std::size_t Input>
constexpr void check_link_(From& from, To& to) noexcept {
    using from_ports = stage_ports<std::remove_cvref_t<From>>;
    using to_ports = stage_ports<std::remove_cvref_t<To>>;
    if (!link_binds_one_channel_(from_ports::template output<Output>(from), to_ports::template input<Input>(to)))
        [[unlikely]] {
        pipeline_link_across_channels_abort_();
    }
}

template <std::size_t... Is, class... Stages>
constexpr void check_chain_links_(std::index_sequence<Is...>, Stages&... stages) noexcept {
    (check_link_<Stages...[Is], 0, Stages...[Is + 1], 0>(stages...[Is], stages...[Is + 1]), ...);
}

template <class... Edges, class... Stages>
constexpr void check_graph_links_(EdgePack<Edges...>, Stages&... stages) noexcept {
    (check_link_<Stages...[Edges::from], Edges::from_output, Stages...[Edges::to], Edges::to_input>(
         stages...[Edges::from], stages...[Edges::to]),
     ...);
}

}  // namespace detail

template <class... Stages>
    requires pipeline_chain<Stages...>
class Pipeline : private detail::StageRunner<Stages...> {
    using runner_type = detail::StageRunner<Stages...>;

public:
    using row_discipline = ::fixy::row_discipline::pipeline;
    using row_payload = ::foundation::diag::row_payloads<Stages...>;
    using runner_type::aggregate_per_call_working_set;
    using runner_type::aggregate_working_set_known;
    using runner_type::arity;
    using runner_type::dispatch_kind;
    using runner_type::has_core_for_each_stage;
    using runner_type::has_reserved_core_for_each_stage;
    using typename runner_type::thread_names_type;
    using runner_type::inline_safe;
    using runner_type::stage;
    using runner_type::will_run_inline;
    using runner_type::will_run_inline_v;

    Pipeline(Pipeline const&) = delete(
        "Pipeline holds move-only Stages, each of which holds linear Permission tokens via its consumer/producer handles");
    Pipeline& operator=(Pipeline const&) = delete(
        "Pipeline holds move-only Stages, each of which holds linear Permission tokens via its consumer/producer handles");
    Pipeline(Pipeline&&) noexcept = default;
    Pipeline& operator=(Pipeline&&) noexcept = default;

    // The caller presents its own context, and the gate of the mint runs
    // again on it.  A pipeline can move to another thread after the mint,
    // so the context of the mint says nothing about the thread that starts
    // the stages.  The run gives the error number of a stage thread that did
    // not start, and then no stage ran.  The names give the thread of each
    // stage its name (run_stages).
    template <::foundation::effects::IsCtx RunCtx>
        requires CtxFitsPipeline<RunCtx, Stages...>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run(RunCtx const& ctx, thread_names_type const& names = thread_names_type{}) && noexcept {
        return static_cast<runner_type&&>(*this).run_stages(ctx, names, {}, detail::NoStartCall{});
    }

    // As run, and no stage pins to a CPU of avoided: the CPUs of the threads
    // that feed the run.  The run makes the start call when the thread of each
    // stage has started (run_stages).
    template <::foundation::effects::IsCtx RunCtx, StageStartCall StartCall = detail::NoStartCall>
        requires CtxFitsPipeline<RunCtx, Stages...>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run_avoiding(RunCtx const& ctx, ::foundation::algebra::lattices::AffinityMask const& avoided,
                 thread_names_type const& names = thread_names_type{},
                 StartCall const& start_call = StartCall{}) && noexcept {
        return static_cast<runner_type&&>(*this).run_stages(ctx, names, avoided, start_call);
    }

private:
    // Private because direct construction would skip the row admission and
    // produce a pipeline whose effects were never weighed against the context
    // that starts it.
    [[nodiscard]] explicit constexpr Pipeline(Stages&&... stages) noexcept
        : runner_type{std::forward<Stages>(stages)...} {}

    // The constraint must match the definition's exactly.  A friend whose
    // constraints differ declares a DIFFERENT template, so the friendship
    // attaches to nothing and the private constructor stays unreachable.
    // `mint_pipeline_dag` below keeps the same discipline against its own
    // gate.
    template <::foundation::effects::IsCtx MintCtx, class... MintStages>
        requires CtxFitsPipeline<MintCtx, std::remove_cvref_t<MintStages>...>
    friend constexpr auto mint_pipeline(MintCtx const&, MintStages&&...) noexcept;
};

// Declared ahead of the class below because the friend declaration inside it
// has to name this same concept.  Out of order, the friend declaration and the
// factory would not match and the factory could not reach the constructor.
namespace detail {

// Read only after CtxFitsPipelineDag holds, so Graph is a stage graph here.
template <class Graph, class... Stages>
concept graph_stage_pack_is = std::is_same_v<typename stage_graph_traits<std::remove_cvref_t<Graph>>::stage_pack_type,
                                             StagePack<std::remove_cvref_t<Stages>...>>;

}  // namespace detail

// A conjunction and not a folded value, so a refusal names the clause that
// failed: the context, the graph, or the pack of stages.
template <class Ctx, class Graph, class... Stages>
concept CtxFitsPipelineDagMint = CtxFitsPipelineDag<Ctx, Graph> && detail::graph_stage_pack_is<Graph, Stages...>;

template <class Graph>
    requires StageGraphWellFormed<Graph>
class PipelineDag;

template <class... Stages, class... Edges>
    requires StageGraphWellFormed<StageGraph<StagePack<Stages...>, EdgePack<Edges...>>>
class PipelineDag<StageGraph<StagePack<Stages...>, EdgePack<Edges...>>> : private detail::StageRunner<Stages...> {
    using runner_type = detail::StageRunner<Stages...>;

public:
    using graph_type = StageGraph<StagePack<Stages...>, EdgePack<Edges...>>;
    // The edges are the shape of the graph, which is part of the claim;
    // the stages are what it runs.
    using row_discipline = ::fixy::row_discipline::pipeline_dag<EdgePack<Edges...>>;
    using row_payload = ::foundation::diag::row_payloads<Stages...>;
    using runner_type::aggregate_per_call_working_set;
    using runner_type::aggregate_working_set_known;
    using runner_type::arity;
    using runner_type::dispatch_kind;
    using runner_type::has_core_for_each_stage;
    using runner_type::has_reserved_core_for_each_stage;
    using typename runner_type::thread_names_type;
    using runner_type::inline_safe;
    using runner_type::stage;
    using runner_type::will_run_inline;
    using runner_type::will_run_inline_v;

    static constexpr std::size_t edge_count = sizeof...(Edges);

    PipelineDag(PipelineDag const&) = delete("PipelineDag holds move-only Stages, each of which owns endpoint handles");
    PipelineDag&
    operator=(PipelineDag const&) = delete("PipelineDag holds move-only Stages, each of which owns endpoint handles");
    PipelineDag(PipelineDag&&) noexcept = default;
    PipelineDag& operator=(PipelineDag&&) noexcept = default;

    // As for a linear pipeline, the caller presents its own context, and the
    // run gives the error number of a stage thread that did not start, and the
    // names give the thread of each stage its name (run_stages).
    template <::foundation::effects::IsCtx RunCtx>
        requires CtxFitsPipelineDag<RunCtx, graph_type>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run(RunCtx const& ctx, thread_names_type const& names = thread_names_type{}) && noexcept {
        return static_cast<runner_type&&>(*this).run_stages(ctx, names, {}, detail::NoStartCall{});
    }

    // As run, and no stage pins to a CPU of avoided.  The run makes the start
    // call when the thread of each stage has started (run_stages).
    template <::foundation::effects::IsCtx RunCtx, StageStartCall StartCall = detail::NoStartCall>
        requires CtxFitsPipelineDag<RunCtx, graph_type>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run_avoiding(RunCtx const& ctx, ::foundation::algebra::lattices::AffinityMask const& avoided,
                 thread_names_type const& names = thread_names_type{},
                 StartCall const& start_call = StartCall{}) && noexcept {
        return static_cast<runner_type&&>(*this).run_stages(ctx, names, avoided, start_call);
    }

private:
    // Private because direct construction would skip the row admission and
    // produce a graph whose effects were never weighed against the context
    // that starts it.
    [[nodiscard]] explicit constexpr PipelineDag(Stages&&... stages) noexcept
        : runner_type{std::forward<Stages>(stages)...} {}

    template <::foundation::effects::IsCtx MintCtx, class MintGraph, class... MintStages>
        requires CtxFitsPipelineDagMint<MintCtx, MintGraph, MintStages...>
    friend constexpr auto mint_pipeline_dag(MintCtx const&, MintGraph, MintStages&&...) noexcept;
};

template <::foundation::effects::IsCtx Ctx, class... Stages>
    requires CtxFitsPipeline<Ctx, std::remove_cvref_t<Stages>...>
[[nodiscard]] constexpr auto mint_pipeline(Ctx const& /*ctx*/, Stages&&... stages) noexcept {
    // The requires clause checks the row and the channel type of each
    // link, and a refused row never reaches this body.  The body checks
    // the channel instance of each link.
    detail::check_chain_links_(std::make_index_sequence<sizeof...(Stages) - 1>{}, stages...);
    return Pipeline<std::remove_cvref_t<Stages>...>{std::forward<Stages>(stages)...};
}

template <::foundation::effects::IsCtx Ctx, class Graph, class... Stages>
    requires CtxFitsPipelineDagMint<Ctx, Graph, Stages...>
[[nodiscard]] constexpr auto mint_pipeline_dag(Ctx const& /*ctx*/, Graph, Stages&&... stages) noexcept {
    using graph_type = std::remove_cvref_t<Graph>;
    detail::check_graph_links_(typename detail::stage_graph_traits<graph_type>::edge_pack_type{}, stages...);
    return PipelineDag<graph_type>{std::forward<Stages>(stages)...};
}

}  // namespace fixy::concurrent
