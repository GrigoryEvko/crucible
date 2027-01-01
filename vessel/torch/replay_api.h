#pragma once

// The replay of a region through the ATen kernels, as the dispatch library
// gives it to the replay module (replay_module.cpp).
//
// A plan holds, for the region that one Vigil replays, the operator handle and
// the boxed arguments of each op of depth zero, the source of each external
// slot, and the value that the forward returns.  A source is a parameter or a
// buffer of the bound module, or a tensor argument of the forward.
// prepare_replay builds the plan from the tensors of the forward that the
// Vigil followed last, which ran under set_output_watch.  run_replay runs one
// forward through it and gives the tensor of the returned value.  drop_replay
// drops it.  The GIL guards the plans, so each entry that reads them takes the
// proof of it (gil_proof.h).  It runs on the thread that holds the Vigil of the
// handle.
//
// The outcome is a CRUCIBLE_REPLAY_* code (vessel_api.h), and the handle
// status a CRUCIBLE_HANDLE_* code.  An error of PyTorch gives the status
// FOREIGN_ERROR, and crucible_dispatch_last_error gives its text.  The two
// libraries and the module build together, so these C++ entries carry no
// layout note.

#include "gil_proof.h"
#include "vessel_api.h"

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>

#include <ATen/core/Tensor.h>
#include <c10/util/SmallVector.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace crucible::vessel::replay {

// The op that an outcome of a prepare names: its schema hash, and its index
// among the ops of the region, the nested ones too.  The hash 0 names no op.
struct RefusedOp {
    crucible::SchemaHash schema_hash{};
    uint32_t index = 0;
    uint32_t pad0 = 0;
};

// The handle status and the outcome of one replay entry.  For the outcomes
// ARGUMENT_KIND, HOST_READ, MUTATES_INPUT, RANDOM, DYNAMIC_SHAPE, HIDDEN_TENSOR and
// MISSING_KERNEL of a prepare, refused_op is the first op that the outcome names.
// can_draw is true for the outcome DONE of a prepare whose plan holds an op that
// can draw random numbers, such as an attention with a dropout of 0.
struct ReplayStatus {
    uint32_t handle_status = 0;
    uint32_t outcome = 0;
    RefusedOp refused_op{};
    bool can_draw = false;
    uint8_t pad0 = 0;
    uint16_t pad1 = 0;
    uint32_t pad2 = 0;
};

// The most plans of a process at one time.  A plan holds a reference of each
// weight of its model, so the count bounds the models and not their memory.
inline constexpr std::size_t kPlanPlaces = 256;

// The place of a plan among the plans of the process.  The replay module gives
// a place to one plan at a time.
using PlanPlace = ::fixy::Index<kPlanPlaces>;

// What the followed forward did with the default generator of the CPU.  The
// caller compares the state of the generator before the forward with the state
// after it, and equal states give none.
enum class ForwardDraws : uint8_t {
    none,
    some,
};

// What the caller does with the result of a replay.
enum class ReplayUse : uint8_t {
    // The result answers the call, so the plan must be proven for its inputs.
    answer,
    // A follow compares the result with the eager forward, so a plan that no
    // follow proved runs on each input, and other input bytes than those of
    // the prepare prove it.
    compare,
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[replay-calls-aten-kernels-region]: the replay calls the ATen kernels of a region through the dispatcher of PyTorch")

// The plan of the replayed region of the Vigil of handle for the parameters
// and the buffers bound, the tensor arguments args and the tensors returned of
// the last followed forward, each one time.  The last n_asked tensors of bound are the ones
// that the program holds and that the forward asked for a fact, such as its
// sizes.  A replay compares the place of each one, and no op takes one from
// there.  An undefined tensor in returned stands for an object
// that is no plain tensor.  A returned tensor that is a tensor of bound or of
// args itself is the result of each replay.  The outcome OUTPUT tells that no op
// of the region gave another returned tensor during the watch of its outputs,
// that it requires a gradient, that it views a tensor of bound or of args, or that
// two returned tensors are one value of the region.
// draws tells what that forward did with the generator, and an op that can draw
// gives the outcome RANDOM for a forward that drew.  The plan keeps a reference
// of each bound tensor.  Each outcome other than DONE leaves the place with no
// plan.
CRUCIBLE_API ReplayStatus prepare_replay(GilHeld const& gil, CrucibleHandle handle, PlanPlace place,
                                         std::span<at::Tensor const> bound, uint32_t n_asked,
                                         std::span<at::Tensor const> args, std::span<at::Tensor const> returned,
                                         ForwardDraws draws) noexcept;

// The tensors that a replay gives.  Most forwards return one, which needs no memory of the
// heap.
using ReplayResults = c10::SmallVector<at::Tensor, 1>;

// One forward through the plan at place for the tensor arguments args.  A place
// with no plan, or with the plan of another handle, gives STALE.  With
// the outcome DONE, results holds the tensor of each value that the followed
// forward returned, in the order of the prepare.  Each other outcome wrote no
// argument, no parameter and no buffer, and results holds nothing that counts.  The
// caller gives an empty list.  A plan that no follow proved gives
// UNPROVEN for the use answer when the input bytes are not those of the
// prepare.
CRUCIBLE_API ReplayStatus run_replay(GilHeld const& gil, CrucibleHandle handle, PlanPlace place,
                                     std::span<at::Tensor const> args, ReplayUse use, ReplayResults& results) noexcept;

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The state of the watch of a Vigil over one forward (Vigil::start_output_watch).
// A watched forward names its outputs to a prepare.  It is a divergence when it
// reads other storages than its region.
enum class OutputWatch : uint8_t {
    off,
    on,
};

// Starts or ends the watch of the Vigil of handle, and gives the handle status.
// The caller starts it before the forward that a prepare reads, and ends it
// after.  A watched forward also keeps the bytes of the tensors that its Python code
// makes from data (keep_made_tensor), up to drop_made_tensors.
CRUCIBLE_API uint32_t set_output_watch(GilHeld const& gil, CrucibleHandle handle, OutputWatch watch) noexcept;

// Drops the bytes that the last watched forward left (keep_made_tensor), after its
// prepare or its refusal.  Inside of a watched forward it changes nothing.
CRUCIBLE_API void drop_made_tensors(GilHeld const& gil) noexcept;

// The handle status, and the content hash of the region that the next forward
// of a wrapped module replays in the Vigil, or 0 when the Vigil records it.
struct ModelRegion {
    uint64_t content_hash = 0;
    uint32_t handle_status = 0;
    uint32_t pad0 = 0;
};

// The region of the wrapped module with the number model
// (Vigil::find_region_of_model).  The caller stands between two forwards.
CRUCIBLE_API ModelRegion region_of_model(GilHeld const& gil, CrucibleHandle handle, uint8_t model) noexcept;

// Looks for a refused op in the region of region_of_model before its next forward.  The
// outcome is the one that a prepare after a forward with no draw gives for the first such
// op, DONE with no such op, or NO_REGION.  A prepare needs a trace of the forward, and this
// scan needs none.  Linear in the ops of the region.
CRUCIBLE_API ReplayStatus scan_region_of_model(GilHeld const& gil, CrucibleHandle handle, uint8_t model) noexcept;

// The mark that an eager call of a wrapped module gives the Vigil: its entry,
// or its exit with a result or with an error.  The mark forgotten tells that the
// wrap of the module ended, so its number can go to another module.
enum class ForwardMark : uint8_t {
    entry,
    returned,
    raised,
    forgotten,
};

// Who reads the ops of the program between the exit of a forward and the next
// entry.
enum class OpsAfterExit : uint8_t {
    // The user attached a model to the session, and asked for the record of the
    // whole program with it.
    read,
    // The user asked for replays alone.
    unread,
};

// Marks the entry or the exit of a forward of the wrapped module with the
// number model (Vigil::mark_forward_entry and mark_forward_exit), and gives the
// handle status.  An entry also gives the Vigil the eager word of the thread,
// because a region that the last exit paused goes on at it.  The caller gives
// no exit to a forward whose iteration goes on after it.
//
// The mark forgotten calls Vigil::forget_model, and leaves the gate as it is.
//
// An entry with watch on starts the watch of the forward, and each exit ends a
// watch.  The caller asks for it in a sampled follow, whose eager forward tells
// whether the plan still holds.
//
// An entry opens the gate of the record of the thread: each op reaches the
// Vigil.  It closes the gate again for a forward that the recording leaves out,
// which only a session that permits no pause does.  An exit closes it when nobody
// reads the ops after it: after is unread, and no region can hold them
// (Vigil::can_hold_ops).  The ops then run as in a program with no session.  An
// exit that ends what stayed out opens the gate for the other readers.  A
// handle that the table refuses, such as one on another thread, leaves the gate as
// it is.
//
// A closed gate hides the writes of the program to its weights, and no replay
// needs to see them.  The kernels of a replay get the parameter and the buffer
// themselves (ReplayKernels::bound), so they read the bytes of that moment.  A
// weight with another storage or another layout fails the compare of
// run_replay, and the outcome is BINDING.  Another tensor in the place of a
// weight is a write to a watched dict of the module, and the outcome is STALE.
CRUCIBLE_API uint32_t mark_forward(GilHeld const& gil, CrucibleHandle handle, ForwardMark mark, uint8_t model,
                                   OpsAfterExit after, OutputWatch watch) noexcept;

// The name of the op of a schema hash, such as the refused_op of a prepare,
// which lives as long as the process, or none for a hash that no schema table
// of the process names.  The dispatch library defines it, so the module reads
// the schema tables of that library.  The type of the name is
// crucible::InternedSchemaName of crucible/SchemaTable.h.  This header names
// it in full, so the module does not include the tables, whose process-wide
// statics belong to the libraries.
CRUCIBLE_API ::fixy::Option<::fixy::Tagged<::fixy::CText, ::fixy::tags::source::Interned>>
schema_name_of(crucible::SchemaHash schema_hash) noexcept;

// True when a replay can stand for the ops that the calling thread would run:
// no mode of __torch_function__ or __torch_dispatch__, no autocast, no
// transform of functorch and no tracer changes them.  A prepare in another
// state gives DISPATCH_STATE, and so does a replay in another state than the
// one of its prepare.
CRUCIBLE_API bool has_plain_dispatch_state() noexcept;

// True when an eager forward of the calling thread leaves nothing to the session: grad mode
// is off, and no op reaches the recording kernels, whose gate mark_forward opens and closes.
CRUCIBLE_API bool runs_unseen() noexcept;

// Drops the plan at place, which a prepare for handle put there, and gives the
// handle status.  LIVE and STALE mean that the plan is gone: a plan whose Vigil
// ended belongs to no thread.  Each other status, such as WRONG_THREAD, leaves
// the plan where it is.
CRUCIBLE_API uint32_t drop_replay(GilHeld const& gil, CrucibleHandle handle, PlanPlace place) noexcept;

// Drops each plan, also the plan of a Vigil that ended, so no plan holds a
// tensor after the interpreter ends.
CRUCIBLE_API void drop_all_replays(GilHeld const& gil) noexcept;

}  // namespace crucible::vessel::replay
