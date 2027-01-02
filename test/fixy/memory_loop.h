#pragma once

// Loops whose processes share the places of a memory part (the loop of fixy/concurrent/StageNet.h).
// A start of a content is a send into the part, and its end is a receive.  With too few places each of
// the first four loops stops, or two contents stand in one place.  With one more place it is right.
//
// The last loops hold a stage that waits on a cell beside its channels (the cells of a stage in
// fixy/concurrent/StageShape.h).
//
// test_loop_room.cpp checks each loop.  Fixtures neg_stage_loop_* check the wrong forms.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/StageNet.h>
#include <foundation/alloc/PlaceFacts.h>

#include "stage_loop_fakes.h"

#include <cstddef>

namespace memory_loop {

namespace alloc = ::foundation::alloc;
namespace cc = ::fixy::concurrent;
namespace loop = ::stage_loop_fakes;

// A part whose start refuses at a full place, so its caller waits.
template <class Content, std::size_t Places>
struct Part {
    using value_type = Content;
    static constexpr alloc::NoLoss no_loss = alloc::NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval alloc::PlaceFacts place_facts() noexcept {
        return {.places = ::fixy::ElementCount{Places}};
    }
};
template <class Content, std::size_t Places>
using Memory = cc::LoopCell<Content, Part<Content, Places>>;

// A queue of messages between two processes.
template <int Name, std::size_t Places>
struct Messages {
    static constexpr std::size_t channel_capacity = Places;
    static constexpr std::size_t sure_room = Places;
};
using Ops = Messages<0, 64>;
using Work = Messages<1, 64>;
using Flush = Messages<2, 1>;

// A switch of the plan that starts the next pool before it ends the old one.
struct Pool {};
template <std::size_t Places>
using SwitchOfPools = cc::StageLoop<
    cc::LoopProcess<loop::ForegroundName, cc::SendsOn<Memory<Pool, Places>>, cc::SendsOn<Memory<Pool, Places>>,
                    cc::ReceivesOn<Memory<Pool, Places>>, cc::ReceivesOn<Memory<Pool, Places>>>>;

// The publish stage ends a region only after a flush, and the foreground flushes only after it started
// the next region.
struct Region {};
template <std::size_t Places>
using LeaseUntilFlush =
    cc::StageLoop<cc::LoopProcess<loop::ForegroundName, cc::SendsOn<Memory<Region, Places>>, cc::SendsOn<Work>,
                                  cc::SendsOn<Memory<Region, Places>>, cc::SendsOn<Flush>>,
                  cc::LoopProcess<loop::PublishName, cc::ReceivesOn<Work>, cc::ReceivesOn<Flush>,
                                  cc::ReceivesOn<Memory<Region, Places>>, cc::ReceivesOn<Memory<Region, Places>>>>;

// An iteration of three ops.  The build ends the records of an iteration only when it has all of them.
struct Record {};
template <std::size_t Places>
using IterationInLog = cc::StageLoop<
    cc::LoopProcess<loop::ForegroundName, cc::SendsOn<Memory<Record, Places>>, cc::SendsOn<Ops>,
                    cc::SendsOn<Memory<Record, Places>>, cc::SendsOn<Ops>, cc::SendsOn<Memory<Record, Places>>,
                    cc::SendsOn<Ops>>,
    cc::LoopProcess<loop::DetectName, cc::ReceivesOn<Ops>, cc::ReceivesOn<Ops>, cc::ReceivesOn<Ops>, cc::SendsOn<Work>>,
    cc::LoopProcess<loop::BuildName, cc::ReceivesOn<Work>, cc::ReceivesOn<Memory<Record, Places>>,
                    cc::ReceivesOn<Memory<Record, Places>>, cc::ReceivesOn<Memory<Record, Places>>>>;

// A build stage that keeps the buffer of a work until it has the next work.
struct Buffer {};
template <std::size_t Places>
using KeptBuffer =
    cc::StageLoop<cc::LoopProcess<loop::DetectName, cc::SendsOn<Memory<Buffer, Places>>, cc::SendsOn<Work>,
                                  cc::SendsOn<Memory<Buffer, Places>>, cc::SendsOn<Work>>,
                  cc::LoopProcess<loop::BuildName, cc::ReceivesOn<Work>, cc::ReceivesOn<Work>,
                                  cc::ReceivesOn<Memory<Buffer, Places>>, cc::ReceivesOn<Memory<Buffer, Places>>>>;

// A build stage that waits for the room of its region beside its channels.
struct RegionRoom {};
using Room = Memory<RegionRoom, 1>;
struct WaitingBuild {
    using waits_on = cc::CellNames<RegionRoom>;
};
inline void waiting_body(loop::EdgeConsumer<2>&&, loop::EdgeProducer<3>&&,
                         cc::stage_context_t<::fixy::BgDrainCtx, WaitingBuild> const&) noexcept {}
using WaitingStage = cc::Stage<&waiting_body, ::fixy::BgDrainCtx>;

// The loop around that stage, whose build process waits on the cell and whose publish process gives it
// room.  With the cell of another name, the loop holds no wait of the stage.
template <class Cell>
using LoopOfWaitingStage = cc::StageLoop<
    cc::LoopProcess<loop::DetectName, cc::OutputsOf<loop::DetectStage>>,
    cc::LoopProcess<loop::BuildName, cc::InputsOf<WaitingStage>, cc::OutputsOf<WaitingStage>, cc::ReceivesOn<Cell>>,
    cc::LoopProcess<loop::PublishName, cc::InputsOf<loop::PublishStage>, cc::SendsOn<Cell>>>;
struct OtherRoom {};
using SeenWait = LoopOfWaitingStage<Room>;
using UnseenWait = LoopOfWaitingStage<Memory<OtherRoom, 1>>;

// The same loop over the edges of the graph of a pipeline.
using WaitingGraph =
    cc::pipeline_graph_t<cc::Pipeline<loop::DrainStage, loop::DetectStage, WaitingStage, loop::PublishStage>>;
template <class Cell>
using EdgesOfWaitingStage =
    cc::StageLoop<cc::LoopProcess<loop::DrainName, cc::StageEdges<WaitingGraph, 0>>,
                  cc::LoopProcess<loop::DetectName, cc::StageEdges<WaitingGraph, 1>>,
                  cc::LoopProcess<loop::BuildName, cc::StageEdges<WaitingGraph, 2>, cc::ReceivesOn<Cell>>,
                  cc::LoopProcess<loop::PublishName, cc::StageEdges<WaitingGraph, 3>, cc::SendsOn<Cell>>>;

}  // namespace memory_loop
