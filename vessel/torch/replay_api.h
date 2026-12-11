#pragma once

// The replay of a region through the ATen kernels, as the dispatch library
// gives it to the replay module (replay_module.cpp).
//
// A plan holds, for the active region of one Vigil, the operator handle and
// the boxed arguments of each op of depth zero, and the source of each
// external slot: a parameter or a buffer of the bound module, or a tensor
// argument of the forward.  prepare_replay builds the plan from the tensors
// of the forward that the Vigil followed last.  run_replay runs one forward
// through it and gives the first output of the last op.  drop_replay drops
// it.  Each entry runs under the GIL, on the thread that holds the Vigil of
// the handle.
//
// The outcome is a CRUCIBLE_REPLAY_* code (vessel_api.h), and the handle
// status a CRUCIBLE_HANDLE_* code.  An error of PyTorch gives the status
// FOREIGN_ERROR, and crucible_dispatch_last_error gives its text.  The two
// libraries and the module build together, so these C++ entries carry no
// layout note.

#include "vessel_api.h"

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>

#include <ATen/core/Tensor.h>

#include <cstdint>
#include <span>

namespace crucible::vessel::replay {

// The handle status and the outcome of one replay entry.  For the outcomes
// HOST_READ, MUTATES_INPUT and RANDOM of a prepare, refused_op holds the
// schema hash of the first op that the outcome names, and else 0.
struct ReplayStatus {
    uint32_t handle_status = 0;
    uint32_t outcome = 0;
    crucible::SchemaHash refused_op{};
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[replay-calls-aten-kernels-region]: the replay calls the ATen kernels of a region through the dispatcher of PyTorch")

// The plan of the active region of the Vigil of handle for the parameters
// and the buffers bound and the tensor arguments args.  The plan keeps a
// reference of each bound tensor.  Each outcome other than DONE leaves the
// handle with no plan.
CRUCIBLE_API ReplayStatus prepare_replay(CrucibleHandle handle, std::span<at::Tensor const> bound,
                                         std::span<at::Tensor const> args) noexcept;

// One forward through the plan of handle for the tensor arguments args.  With
// the outcome DONE, result holds the first output of the last op.  Each other
// outcome ran no op.
CRUCIBLE_API ReplayStatus run_replay(CrucibleHandle handle, std::span<at::Tensor const> args,
                                     at::Tensor& result) noexcept;

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The name of the op of a schema hash, such as the refused_op of a prepare,
// which lives as long as the process, or none for a hash that no schema table
// of the process names.  The dispatch library defines it, so the module reads
// the schema tables of that library.  The type of the name is
// crucible::InternedSchemaName of crucible/SchemaTable.h.  This header names
// it in full, so the module does not include the tables, whose process-wide
// statics belong to the libraries.
CRUCIBLE_API ::fixy::Option<::fixy::Tagged<::fixy::CText, ::fixy::tags::source::Interned>>
schema_name_of(crucible::SchemaHash schema_hash) noexcept;

// Drops the plan of handle, and gives the handle status.
CRUCIBLE_API uint32_t drop_replay(CrucibleHandle handle) noexcept;

// Drops each plan, also the plan of a Vigil that ended, so no plan holds a
// tensor after the interpreter ends.  The caller holds the GIL.
CRUCIBLE_API void drop_all_replays() noexcept;

}  // namespace crucible::vessel::replay
