#pragma once

// The C ABI of libcrucible_dispatch.so: the TLS accessors, the training
// phase, the schema accessors and the doors of the generation allocator,
// which crucible_native.py binds by name through ctypes.  crucible_fallback.cpp
// defines each one.
//
// The layout note of each vessel library folds the name and the type of each
// entry of this header and of vessel_api.h (shared_layout.h), so the loader
// refuses a library whose entries differ from the entries of the build.  The
// entries hold only C types, so the unit of the note reads them with no
// header of PyTorch.
//
// Each entry is noexcept, because ctypes has no C++ unwind, and the unit of
// the note checks that at compile time.  An entry that calls PyTorch code that
// can throw gives CRUCIBLE_HANDLE_FOREIGN_ERROR for an error of PyTorch, and
// crucible_dispatch_last_error then gives the text of that error.

#include "vessel_api.h"

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>

#include <cstdint>

extern "C" {

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI: ctypes binds these entries by name, so they take and give only C types")

CRUCIBLE_API uint64_t crucible_dispatch_layout_digest() noexcept;
CRUCIBLE_API uint32_t crucible_dispatch_mode_entry(uint32_t i, uint8_t* out_value, const char** out_name) noexcept;
CRUCIBLE_API uint32_t crucible_dispatch_set_tls_mode(uint8_t mode) noexcept;
// The handle of the TLS context is a CrucibleHandle of vessel_api.h, a word,
// and the set gives a CRUCIBLE_HANDLE_* status.
CRUCIBLE_API uint32_t crucible_dispatch_set_tls_context(uint64_t handle) noexcept;
CRUCIBLE_API uint8_t crucible_dispatch_get_tls_mode() noexcept;
CRUCIBLE_API uint64_t crucible_dispatch_get_tls_context() noexcept;
CRUCIBLE_API void crucible_dispatch_set_tls_scope(uint64_t scope_hash) noexcept;
CRUCIBLE_API uint64_t crucible_dispatch_get_tls_scope() noexcept;
// Each entry of the two schema tables of the process in one call: the global
// table, then the late table, in the order of each table.  The calling thread
// holds the Vigil of handle for the read, as each entry that takes a handle:
// only the thread that holds the Vigils writes the tables, so no write runs
// during the read.  A stale handle gives STALE, and a handle on another
// thread gives WRONG_THREAD, each with no write.  out_count gets the count of
// the entries.  When capacity holds them all, the entry writes each one into
// out and gives LIVE.  When capacity is short, it writes no element and gives
// REFUSED, and the caller calls again with a capacity of the count.  A null
// out_count, and a capacity above 0 with an out that is null or not aligned,
// give REFUSED and write nothing.  Each name points into the table:
// the name of an entry is a HeapText of its own (SchemaEntry of
// crucible/SchemaTable.h), so an insert that moves the entries moves the
// owners and not the characters.  The two tables are objects of the process,
// and no code that ships removes a name, so each name lives until the end of
// the process.  test_schema_entries reads the old names again after more
// registrations.
CRUCIBLE_API uint32_t crucible_dispatch_schema_entries(uint64_t handle, CrucibleSchemaEntry* out, uint32_t capacity,
                                                       uint32_t* out_count) noexcept;
// The eager word of the calling thread, and a CRUCIBLE_HANDLE_* status:
// FOREIGN_ERROR for an error of PyTorch, and REFUSED for a null out_bits or a
// precision that the vessel does not name.
CRUCIBLE_API uint32_t crucible_dispatch_eager_numerics(uint32_t* out_bits) noexcept;
// The text of the last error of PyTorch on the calling thread, which an entry
// gave as FOREIGN_ERROR.  The entry writes at most capacity - 1 bytes and a
// zero, and out_length gets the full length of the text of PyTorch, so a
// length above the bytes written shows a cut.  REFUSED for a null pointer or a
// capacity of 0.
CRUCIBLE_API uint32_t crucible_dispatch_last_error(char* out, uint32_t capacity, uint32_t* out_length) noexcept;
// The open of a session (CrucibleSession of vessel_api.h) in one call: the
// read of the eager word of the thread, the create of the Vigil under it, and
// then the steps of the options of the block: the attach of the generation
// allocator, and the set of the TLS mode RECORD and of the TLS context.  The
// status is the status of the first step that did not give LIVE, and step
// names it.  The open then undoes each step before it, in the reverse order,
// so a failed open leaves no live Vigil, no attached allocator and no TLS
// state.  A null block, an option bit with no name and a pad word that is not
// zero give REFUSED, and the entry writes nothing.
CRUCIBLE_API uint32_t crucible_dispatch_open_session(CrucibleSession* io) noexcept;
// The close of a session in one call, for the block of its open: the clear
// of the TLS mode, context and scope (the option RECORD), the detach of the
// generation allocator (the option ALLOCATOR), and the end of the Vigil of a
// handle that is not 0.  The status is the status of the first step that did
// not give LIVE, and step names it.  The close writes handle 0 after the end
// of the Vigil.  A null block, an option bit with no name and a pad word that
// is not zero give REFUSED, and the entry writes nothing.
CRUCIBLE_API uint32_t crucible_dispatch_close_session(CrucibleSession* io) noexcept;
CRUCIBLE_API uint64_t crucible_dispatch_cpu_allocator() noexcept;
CRUCIBLE_API uint64_t crucible_dispatch_generation_allocator() noexcept;
CRUCIBLE_API uint64_t crucible_dispatch_inner_allocator() noexcept;
CRUCIBLE_API uint32_t crucible_dispatch_storage_generation(void* storage) noexcept;
// One op of CrucibleMode in one call: the block of the op
// (CrucibleModeOpArgs of vessel_api.h) gives the tensors, the records and the
// scalars.  The entry fills the record of each tensor in metas, as the native
// paths fill it (fill_meta of record_kernel.h).  A record of a tensor that a
// meta cannot describe gets the rank 255, past each rank of a meta, so the
// trust ladder refuses it.  The entry reads the op flags from the thread as
// the native paths read them, and dispatches the op through
// crucible_dispatch_op_ex.  On region entry it gives the Vigil the eager word
// of the thread.  The result (CrucibleModeOpResult) holds the result of the
// dispatch and the compiled state.  The entry reads the tensors only while
// the calling thread holds the GIL.  A null block, a pad word that is not
// zero, a null array with a count above 0, and a thread with no GIL give the
// action REFUSED with the handle status REFUSED.  An error of PyTorch gives
// the handle status FOREIGN_ERROR.
CRUCIBLE_API CrucibleModeOpResult crucible_dispatch_mode_op(const CrucibleModeOpArgs* args) noexcept;
// Marks the entry of a forward of a wrapped module on the Vigil of a handle:
// the next op that reaches the Vigil takes the mark into its guard word, and
// the iteration detector takes the phase of a period at it
// (Vigil::mark_forward_entry).  The calling thread holds the Vigil.  A handle
// that the table refuses gives its status.
CRUCIBLE_API uint32_t crucible_dispatch_mark_forward_entry(CrucibleHandle handle) noexcept;
// The plan of the replay of the active region of the Vigil for a bound module
// (CrucibleReplayArgs of vessel_api.h, with no output).  The calling thread
// holds the Vigil, and it followed the last forward eagerly, so each external
// slot of the region holds the storage of that forward.  The cursor of the
// Vigil is at the start of its region, else the outcome is PHASE.  The plan
// takes the op handle and the template of the arguments of each op of depth
// zero, and the source of each external slot: the one tensor of the block
// whose storage the slot holds.  No such tensor gives BINDING, and two give
// AMBIGUOUS.  An argument that the record does not hold gives ARGUMENT_KIND.
// The plan keeps the handle, the content hash of the region and the dispatch
// state of the thread as its key.  A refusal leaves the handle with no plan.
// The block rules and the errors are those of crucible_dispatch_replay_region.
CRUCIBLE_API uint32_t crucible_dispatch_replay_prepare(CrucibleReplayArgs* io) noexcept;
// One forward of a bound module through the plan of the active region, in
// one call.  The calling thread holds the Vigil, and the cursor of the Vigil
// is at the start of its region, else the outcome is PHASE.  A plan of
// another region, or no plan, gives STALE, and another inference mode or
// autocast than the prepare gives DISPATCH_STATE.  Each source must have the
// layout of the prepare, and each parameter or buffer its storage, else
// BINDING.  The entry then runs each op of depth zero, in order, through its
// ATen kernel at the CPU key, with the Crucible key excluded, and sets output
// to the result of the last op.  Grad mode gives GRAD_MODE.  Each outcome
// other than DONE ran no op (CRUCIBLE_REPLAY_*).  The entry reads the tensors
// only while the calling thread holds the GIL.  A null block, a pad word that
// is not zero, a null array with a count above 0, a null output and a thread
// with no GIL give REFUSED.  An error of PyTorch gives FOREIGN_ERROR.
CRUCIBLE_API uint32_t crucible_dispatch_replay_region(CrucibleReplayArgs* io) noexcept;
// Drops the plan of the replay of a handle.  The calling thread holds the
// Vigil, and the GIL.  A handle that the table refuses gives its status.
CRUCIBLE_API uint32_t crucible_dispatch_replay_drop(CrucibleHandle handle) noexcept;

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"
