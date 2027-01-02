// Crucible Vessel C API — ABI boundary for Python/ctypes.
//
// Wraps crucible::Vigil behind checked handles and C-compatible structs.
// TorchDispatchMode (Python) calls these functions to feed real ATen ops
// into Crucible's recording and dispatch pipeline.  A handle is a word of the
// table of handles (vessel/torch/vigil_handles.h), and each entry that takes
// one gives a CRUCIBLE_HANDLE_* status: a stale handle, a forged handle and a
// call on a wrong thread give a status, never an end of the process.
//
// CrucibleMeta has the layout of crucible::TensorMeta (176 bytes).  The C++
// side reads each record through CrucibleMeta and decodes it into a
// TensorMeta.  All enum types use the same int8_t ordinals as
// c10::ScalarType etc.
//
// ── Typed-boundary discipline ────────────────────────────────────────
//
// The C ABI fields below remain raw (`void*`, `const char*`) because
// ctypes consumers cannot interpret C++ wrapper types.  Inside C++,
// every value crossing this boundary is immediately re-typed via the
// helpers in vessel_api_typed.h and vigil_handles.h:
//
//   * CrucibleHandle          → Vigil&, for one call of a body, when the
//                               calling thread holds the live Vigil of the
//                               handle, via
//                               `vigil_handles.with_held_vigil(h, body)`.
//   * const CrucibleMeta*     → Tagged<const CrucibleMeta*, ABIBoundary>
//                               via `as_meta_typed(metas, n)`, and each
//                               record → TensorMeta via
//                               `decode_ffi_meta(record)`.
//   * each other array        → Tagged<E*, ABIBoundary> via
//                               `as_array_typed(first, n)`.  The door
//                               tests the pointer and the count, and the
//                               entry gives its refusal for a pair that
//                               breaks the rule of the arrays below.
//
// ── The arrays of a caller ───────────────────────────────────────────
//
// Each array is a pointer and a count.  A count of 0 reads and writes no
// element, so the pointer can then have any value.  A count above 0 needs a
// pointer that is not null and that has the alignment of the element type.
// An entry that gets another pair gives its refusal: the action REFUSED, or
// 0 with no write for an entry that writes into an array of the caller.
//   * CrucibleMeta::data_ptr  → Option<TensorDataKey>
//                               via `data_ptr_typed(typed_meta, i)`
//                               — provenance threads into
//                               TensorMeta-consuming code without
//                               changing the wire-struct layout.
//   * schema name lookup      → InternedSchemaName
//                               via `schema_name_typed(schema_hash)`
//                               — distinguishes the
//                               post-validation pointer from raw FFI
//                               input.
//
// ── The layout of the library ────────────────────────────────────────
//
// The layout note of the library holds the digest of the layout of the
// structs and of the function types below, and of the Vigil (the note of
// layout_note.h).  The build writes the digest and the layout of each struct
// below into the layout table beside the library, and the loader of
// crucible_native.py compares the note and its ctypes Structures with that
// table before the load (the layout of a library).  No version is written by
// hand.

#pragma once

// The opt-out region below exists only for the C++ compile, which loads the
// quarantine plugin.  A C compiler reads the declarations with no region.
#ifdef __cplusplus
#include <foundation/Quarantine.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

// Symbol visibility — must be visible for ctypes/dlsym.
#ifdef _MSC_VER
#define CRUCIBLE_VESSEL_API __declspec(dllexport)
#else
#define CRUCIBLE_VESSEL_API __attribute__((visibility("default")))
#endif

// Exception transparency for the C ABI boundary.  Every extern "C"
// function is noexcept, because a throw across a C ABI is undefined
// behavior.  A unit that includes the headers of PyTorch compiles with
// exceptions, and there the noexcept specification calls std::terminate
// before a raise of a callee goes across the boundary.  Each other unit,
// such as vessel_api.cpp, compiles with no exceptions, and the head of
// vessel/torch/CMakeLists.txt tells why no callee of such an entry raises.
// The macro is empty under a C compiler, because `noexcept` is C++-only
// syntax.
#ifdef __cplusplus
#define CRUCIBLE_VESSEL_NOEXCEPT noexcept
#else
#define CRUCIBLE_VESSEL_NOEXCEPT
#endif

#ifdef __cplusplus
CRUCIBLE_I_KNOW_WHAT_IM_DOING("C-HEADER[caller-ctypes-read](open-field): a C caller and ctypes read these declarations, so they hold only C types, and a field in C has no initializer.  The rule refuses an object of them that starts with no value")
#endif

// The handle of a Vigil: a word that crucible_create gives, and no address.
// The table of the handles checks each handle that an entry takes
// (vessel/torch/vigil_handles.h).  Bits 0 to 5 hold the index of a slot of
// the table, bits 32 to 63 hold the generation of the Vigil in that slot, and
// each other bit is zero.  The generation is odd: 1 for the first Vigil of a
// slot, and 2 more for each next one.  The word 0 never names a Vigil.
typedef uint64_t CrucibleHandle;

// The most live Vigils of one process.  A crucible_create past them gives
// CRUCIBLE_HANDLE_FULL.  A slot takes 2^31 - 1 Vigils, one after the other,
// and then it retires and takes no Vigil again.
enum {
    CRUCIBLE_VIGIL_SLOTS = 64
};

// The status of an entry that takes or gives a handle.  An entry with another
// status than LIVE changes nothing and writes no out value.
enum {
    // The entry ran on the live Vigil of the handle.
    CRUCIBLE_HANDLE_LIVE = 0,
    // No live Vigil has the handle: crucible_destroy ended it, no
    // crucible_create gave it, or it is 0 or forged.
    CRUCIBLE_HANDLE_STALE = 1,
    // Another thread holds the Vigil, or holds the producer role of another
    // live Vigil.  The first entry on a handle that no thread holds claims the
    // handle for its thread, and crucible_release_claim gives it up.
    CRUCIBLE_HANDLE_WRONG_THREAD = 2,
    // An op of the Vigil runs on this thread, so crucible_destroy and
    // crucible_release_claim cannot end it or give it up.
    CRUCIBLE_HANDLE_BUSY = 3,
    // Each of the CRUCIBLE_VIGIL_SLOTS slots holds a live Vigil or retired, so
    // crucible_create makes no Vigil.
    CRUCIBLE_HANDLE_FULL = 4,
    // An argument other than the handle breaks its rule: an eager word that
    // EagerNumerics does not name, an out pointer that is null or not
    // aligned for its type, or a read of crucible_op_addresses that the
    // replay cannot answer (no op matched since the start of the replay of a
    // region).
    CRUCIBLE_HANDLE_REFUSED = 5,
    // The Vigil records, and it does not replay a compiled region, so
    // crucible_op_addresses has no address to give.
    CRUCIBLE_HANDLE_NOT_REPLAYING = 6,
    // PyTorch raised an error in an entry of the dispatch library, and
    // crucible_dispatch_last_error gives its text.  The entry wrote no value.
    CRUCIBLE_HANDLE_FOREIGN_ERROR = 7,
    // The host refused a thread of the background pipeline, such as with no
    // thread or no mapping left for the process, so crucible_create makes no
    // Vigil.  No thread of the refused Vigil runs, and a later create can work.
    CRUCIBLE_HANDLE_NO_THREAD = 8,
    // The host refused the memory of the ring, of the metadata log, of the Vigil, of one
    // of its tables, of the scratch of its build stage, of the store of a configured root
    // or of the probe of the host in the first create, such as at a limit of the address
    // space or with no mapping left, so crucible_create makes no Vigil.  A later create
    // can work.  The pages of the refused ring, 5 MiB, stay in a cache of the process for
    // the next create.  A refusal of one small table of the metadata log ends the process
    // (mint_boxed_vigil of crucible/Vigil.h).  A refusal after the start costs a part of
    // the recording and ends no process.
    // For crucible_op_addresses, the host refused the pool of the active region.  The
    // Vigil then goes on with its replay, and a later call asks the host again.
    CRUCIBLE_HANDLE_NO_MEMORY = 9
};

// Binary-compatible with crucible::TensorMeta (176 bytes).
// Field order and types must match exactly — verified via static_assert
// in the implementation.
typedef struct {
    int64_t sizes[8];
    int64_t strides[8];
    void* data_ptr;
    uint8_t ndim;
    int8_t dtype;  // crucible::ScalarType ordinal
    int8_t device_type;  // crucible::DeviceType ordinal
    int8_t device_idx;
    int8_t layout;  // crucible::Layout ordinal
    uint8_t requires_grad;  // tensor.requires_grad
    uint8_t flags;  // packed: is_leaf|is_contiguous|has_grad_fn|is_view|is_neg|is_conj
    uint8_t output_nr;  // autograd output number (which output of multi-output op)
    int64_t storage_offset;  // offset into underlying storage
    uint32_t version;  // tensor data version counter
    uint32_t pad0;  // zero
    uint64_t storage_nbytes;  // the size of the storage in bytes
    uint64_t grad_fn_hash;  // FNV-1a hash of the name of the C++ class of grad_fn
} CrucibleMeta;

// The action of a CrucibleDispatchResult: what the Vigil did with the op.
// A result with all bytes zero is a refused op, so no result claims a record
// that the Vigil did not take.
enum {
    // The thunk refused the op before the Vigil saw it:
    //   - a count that the records do not hold
    //   - a record that the decode refuses
    //   - at most 128 records, and fewer free slots in the record stack, which
    //     happens only in a call inside of recorded ops
    //   - more records, and a host with no memory for them
    //   - more tensors than the ports of an op (crucible_dispatch_op alone).
    // The Vigil holds no record of the op.  The caller runs the op eagerly.
    // The status and the op index are zero.
    CRUCIBLE_ACTION_REFUSED = 0,
    // The Vigil recorded the op.  The caller runs the op eagerly.  The status
    // and the op index are zero.
    CRUCIBLE_ACTION_RECORD = 1,
    // The Vigil replays a region and checked the guard of the op.  The status
    // gives the result of the guard, and the op index gives the position of
    // the op in the region.  An op with the status COMPLETE is the last op of
    // the region.
    CRUCIBLE_ACTION_COMPILED = 2
};

// The status of a CrucibleDispatchResult with the action COMPILED.
enum {
    // The op matches the region, and its outputs are ready.
    CRUCIBLE_STATUS_MATCH = 0,
    // A guard failed.  The Vigil records again.
    CRUCIBLE_STATUS_DIVERGED = 1,
    // The op ends the region, which ends the iteration.
    CRUCIBLE_STATUS_COMPLETE = 2
};

// Result of a dispatch entry of records (8 bytes, one register).
typedef struct {
    uint8_t action;  // CRUCIBLE_ACTION_*
    uint8_t status;  // CRUCIBLE_STATUS_*, zero for an action other than COMPILED
    // 1 when the next op starts an iteration of a region: this op completed a
    // region, or its dispatch activated one.  The caller of a records entry
    // then reads its eager word again and gives it to
    // crucible_observe_eager_numerics.  crucible_dispatch_mode_op does that
    // itself.  Zero for each other op.
    uint8_t enters_region;
    // CRUCIBLE_HANDLE_*: LIVE when the handle names a live Vigil that this
    // thread holds.  Another status comes with the action REFUSED.
    uint8_t handle_status;
    uint32_t op_index;  // the position of the op in the region for COMPILED, zero for another action
} CrucibleDispatchResult;

// Result of crucible_dispatch_mode_op: the result of the dispatch and the
// compiled state of the Vigil after the op.  The records entries keep their
// result of one register, so this field is in its own struct.
typedef struct {
    CrucibleDispatchResult dispatch;
    // 1 when the Vigil replays a compiled region after the op, as
    // crucible_read_status gives it.  Zero with each handle status of the
    // dispatch other than LIVE.
    uint8_t is_compiled;
    uint8_t pad0;  // zero
    uint16_t pad1;  // zero
} CrucibleModeOpResult;

// ── Layout digest ────────────────────────────────────────────────────

// The layout digest of the library: the digest of the layout of the types and
// of the C entries that the two vessel libraries share, which the layout note
// of the library holds too (the note of layout_note.h).  The loader reads the
// note before the load, and calls this entry after the load as its second
// guard.  A constant return.
CRUCIBLE_VESSEL_API uint64_t crucible_layout_digest(void) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Configuration ────────────────────────────────────────────────────

// The version of the layout of CrucibleConfiguration.
enum {
    CRUCIBLE_CONFIGURATION_VERSION = 3
};

// The thread of the library that gives its free memory back to the host
// (CrucibleConfiguration.memory_helper).
enum {
    // The library starts no such thread.  Free memory goes back only while a Vigil
    // lives.
    CRUCIBLE_MEMORY_HELPER_OFF = 0,
    // The library starts the thread when its allocator holds more than 10 MiB.
    CRUCIBLE_MEMORY_HELPER_ON = 1,
    // The library starts the thread at a take of 32 MiB or more, when its allocator
    // holds 256 MiB, in a process with two CPUs or more that had a Vigil or another
    // thread of the library before.  The thread then costs the program at most one
    // part in 1,000 of its time.  The value of a caller that states none.
    CRUCIBLE_MEMORY_HELPER_AUTOMATIC = 2
};

// The lines that a load of the perf layer reports
// (CrucibleConfiguration.perf_reports).
enum {
    // No line.
    CRUCIBLE_PERF_REPORTS_NONE = 0,
    // A line for each facade that does not come up.
    CRUCIBLE_PERF_REPORTS_FAILURES = 1,
    // The lines of FAILURES, a line for each step of a load, and the log of
    // the verifier for a program that it refuses.
    CRUCIBLE_PERF_REPORTS_EACH_STEP = 2
};

// Who gives the memory of the CPU tensors of PyTorch
// (CrucibleConfiguration.tensor_memory).
enum {
    // The allocator that PyTorch has.
    CRUCIBLE_TENSOR_MEMORY_OF_PYTORCH = 0,
    // The heap of Crucible, for each tensor after the open of the session.
    CRUCIBLE_TENSOR_MEMORY_OF_CRUCIBLE = 1
};

// The configuration of one Vigil, which the caller gives at each create: the
// reports of the perf layer, the setting of the memory helper, the sample periods
// of the PMU events and the directory of the host profiles.  Python reads them
// from the environment of the process, and the library reads no environment.
//   version              CRUCIBLE_CONFIGURATION_VERSION
//   size                 sizeof(CrucibleConfiguration)
//   perf_reports         a CRUCIBLE_PERF_REPORTS_* value
//   tensor_memory        a CRUCIBLE_TENSOR_MEMORY_* value.  Only
//                        crucible_dispatch_open_session reads it, at the first
//                        session that it opens in the process.  The answer
//                        holds for the process, so a later value changes
//                        nothing
//   memory_helper        a CRUCIBLE_MEMORY_HELPER_* value.  The process has one
//                        setting, and the last create gives it.  With OFF, the
//                        create waits until that thread ended.  AUTOMATIC does
//                        the same for a thread that runs in a process with one
//                        core
//   pmu_period_hardware, pmu_period_dynamic, pmu_period_software
//                        the sample period of each class of PMU event, or 0
//                        for the period of the event
//   recording_pause_ms   the longest pause of the program at a full buffer of
//                        the recording, in milliseconds.  The program sleeps
//                        until the background gives room, so the recording
//                        loses no op.  0 permits no pause.  The recording then
//                        leaves out a whole iteration when it has no room for
//                        one.  It still can lose single ops in these cases, and
//                        no region holds the iteration of a lost op:
//                          - a program with no mark of an iteration
//                          - a program that repeats no iteration
//                          - an iteration that is larger than the one before it
//                          - an iteration of more than 65,536 ops, or with more
//                            records than a third of the metadata log
//                          - the iteration in which a finished region waits for
//                            the point where its replay starts
//   host_profiles        the absolute path of the directory of the host
//                        profiles, with its zero, or null or an empty text for
//                        no directory.  The first Vigil of the process reads
//                        the profile of its host there, and with no directory
//                        it reads no profile
// A record with another version or size, a reports value past EACH_STEP, a
// memory value with no name, a helper value past AUTOMATIC, a pad word that is
// not zero, and a path that is not absolute, holds a ".." part or has more than
// 4096 characters break the rule of the record.
typedef struct {
    uint32_t version;
    uint32_t size;
    uint32_t perf_reports;
    uint32_t tensor_memory;
    uint32_t memory_helper;
    uint32_t pad0;  // zero
    uint64_t pmu_period_hardware;
    uint64_t pmu_period_dynamic;
    uint64_t pmu_period_software;
    uint64_t recording_pause_ms;
    const char* host_profiles;
} CrucibleConfiguration;

// ── Lifecycle ────────────────────────────────────────────────────────

// Makes a Vigil, starts its background thread, and writes its handle to out.
// eager_numerics: the eager word of the front end at the attach, which
// crucible_dispatch_eager_numerics of the dispatch library gives.  EagerNumerics
// of crucible/NumericalRecipe.h names its fields.  The Vigil records each region
// under this word.  A word with a bit that no field names gives REFUSED.
// configuration: the record of the configuration of the Vigil.  A null record,
// and a record that breaks its rule (CrucibleConfiguration), give REFUSED.
// The calling thread holds the Vigil: it is the producer thread of each op of
// the Vigil.  Each live Vigil of the process has one producer thread, so a
// create on a second thread, while a Vigil of another thread lives, gives
// WRONG_THREAD.  With CRUCIBLE_VIGIL_SLOTS live Vigils, the call gives FULL,
// and so does a process whose free slots all retired.  A thread of the
// background pipeline that the host refuses gives NO_THREAD.  Refused memory gives
// NO_MEMORY for the parts that the status names, and it ends the process for the
// others.  The call returns when each thread of the pipeline runs.  The calling
// thread gets a memory policy for the life of the Vigil (CRUCIBLE_MEMORY_POLICY_*),
// and the threads of the pipeline inherit it.  A refused create leaves no policy.
CRUCIBLE_VESSEL_API uint32_t crucible_create(uint32_t eager_numerics, const CrucibleConfiguration* configuration,
                                             CrucibleHandle* out) CRUCIBLE_VESSEL_NOEXCEPT;

// Ends the Vigil of the handle, and joins its background thread.  The handle
// is then stale, also for a second call.  BUSY while an op of the Vigil runs
// on this thread.
CRUCIBLE_VESSEL_API uint32_t crucible_destroy(CrucibleHandle h) CRUCIBLE_VESSEL_NOEXCEPT;

// The calling thread gives up its hold of the Vigil and the producer role.
// The next entry or op of the handle, on any thread, holds it again.  BUSY
// while an op of the Vigil runs on this thread.  CrucibleMode calls it at the
// exit of the mode, so a live mode object outside its context holds no
// thread.
CRUCIBLE_VESSEL_API uint32_t crucible_release_claim(CrucibleHandle h) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Hashing ──────────────────────────────────────────────────────────

// The schema hash of the op name of a null-terminated string: the FNV-1a
// 64-bit fold of its bytes, with the fold zero mapped to the fold of the
// empty text (schema_hash_of_fold of entry_slots.h).  So a name never gives
// zero, the sentinel of no schema.  A null pointer gives zero, which each C
// entry refuses.
CRUCIBLE_VESSEL_API uint64_t crucible_hash_string(const char* s) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Dispatch ─────────────────────────────────────────────────────────

// Unified dispatch: records in RECORDING mode, checks guards in COMPILED.
// metas: array of CrucibleMeta, [inputs..., outputs...].
// n_metas: num_inputs + num_outputs.
// The thunk computes the guard word of the op from the records of its inputs
// and from its scalars, as the native recording paths do.  The caller gives no
// guard word.
// An op that the checks of the thunk refuse gives the action REFUSED, such as
// a pair of metas and n_metas that breaks the rule of the arrays above.  The
// Vigil then records the opaque op in its place (kOpaqueOpSchema of
// crucible/Types.h), because the caller ran the op and its reads are in no
// record.  A handle that names no live Vigil that this thread holds gives the
// action REFUSED and its status in handle_status, and no Vigil records an op.
CRUCIBLE_VESSEL_API CrucibleDispatchResult crucible_dispatch_op(CrucibleHandle h, uint64_t schema_hash,
                                                                uint16_t num_inputs, uint16_t num_outputs,
                                                                const CrucibleMeta* metas,
                                                                uint32_t n_metas) CRUCIBLE_VESSEL_NOEXCEPT;

// The most scalars of one op that crucible_dispatch_op_ex reads from its
// caller.  A _foreach_ op over the parameter tensors of a model gives one
// scalar for each tensor, so the bound holds the scalar lists of large
// models.  It also bounds the read of the three scalar arrays of a caller
// that gives a wrong count.
enum {
    CRUCIBLE_MAX_FFI_SCALARS = 4096,
    // The most list arguments of one op that crucible_dispatch_op_ex reads
    // from its caller: the most arguments of a schema of the table of
    // aten_op_table.h.
    CRUCIBLE_MAX_FFI_LISTS = 32
};

// The arguments of one call of crucible_dispatch_op_ex, in one block.  A
// caller keeps one block for each shape of an op, with the arrays that its
// pointers name, and writes only the fields that change from call to call.
// list_lengths holds n_lists lengths: the count of the elements of each list
// argument of the op, in the order of its arguments, which the guard word
// folds (ListShape of entry_slots.h).  The pad word is zero, and the entry
// refuses a block with a pad word that is not zero.  ctypes has no const, so
// its mirror (crucible_native.py) declares each pointer of the block with
// POINTER of its element type.
typedef struct {
    CrucibleHandle handle;
    uint64_t schema_hash;
    const CrucibleMeta* metas;
    const int64_t* scalar_values;
    const uint8_t* scalar_tags;
    const uint8_t* scalar_roles;
    const uint64_t* list_lengths;
    uint32_t n_metas;
    uint16_t num_inputs;
    uint16_t num_outputs;
    uint16_t num_scalars;
    uint8_t op_flags;
    uint8_t n_lists;
    uint32_t pad1;
} CrucibleDispatchArgs;

// The bits of op_traits of CrucibleModeOpArgs.
enum {
    // The schema of the op is mutable (FunctionSchema::is_mutable).
    CRUCIBLE_OP_TRAIT_MUTABLE = 1,
    // The op is a fused multi-tensor op, whose name holds _foreach_.
    CRUCIBLE_OP_TRAIT_FOREACH = 2,
    // An argument of the op is a tensor subclass with __torch_dispatch__.
    CRUCIBLE_OP_TRAIT_SUBCLASS = 4
};

// The arguments of one op of CrucibleMode for crucible_dispatch_mode_op, in
// one block.  The caller keeps one block for each shape of an op, as for
// CrucibleDispatchArgs.  tensors holds n_metas words: the address of the
// TensorImpl of each tensor (Tensor._cdata of Python), or 0 for a record that
// the caller wrote, such as the record of a Python number.  The entry fills
// the record of each tensor into metas.  op_traits holds the
// CRUCIBLE_OP_TRAIT_* bits.  The entry reads the other fields of the op flags
// from the thread.  list_lengths and n_lists are those of CrucibleDispatchArgs.
// The pad word is zero.
typedef struct {
    CrucibleHandle handle;
    uint64_t schema_hash;
    void* const* tensors;
    CrucibleMeta* metas;
    const int64_t* scalar_values;
    const uint8_t* scalar_tags;
    const uint8_t* scalar_roles;
    const uint64_t* list_lengths;
    uint32_t n_metas;
    uint16_t num_inputs;
    uint16_t num_outputs;
    uint16_t num_scalars;
    uint8_t op_traits;
    uint8_t n_lists;
    uint32_t pad1;
} CrucibleModeOpArgs;

// One entry of a schema table, for crucible_dispatch_schema_entries: the
// schema hash and its name, a C text.
typedef struct {
    uint64_t hash;
    const char* name;
} CrucibleSchemaEntry;

// The options of a session (CrucibleSession.options).
enum {
    // The TLS state of the calling thread records into the Vigil of the
    // session: the open sets the mode RECORD and the context, and the close
    // clears the mode, the context and the scope.
    CRUCIBLE_SESSION_OPTION_RECORD = 1
};

// The step of crucible_dispatch_open_session or crucible_dispatch_close_session
// that gave the status of the entry (CrucibleSession.step).
enum {
    // Each step gave LIVE.
    CRUCIBLE_SESSION_STEP_DONE = 0,
    // The read of the eager word of the thread (crucible_dispatch_eager_numerics).
    CRUCIBLE_SESSION_STEP_EAGER_NUMERICS = 1,
    // The create of the Vigil (crucible_create).
    CRUCIBLE_SESSION_STEP_CREATE = 2,
    // The set of the TLS mode RECORD.
    CRUCIBLE_SESSION_STEP_TLS_MODE = 3,
    // The set of the TLS context to the handle of the Vigil.
    CRUCIBLE_SESSION_STEP_TLS_CONTEXT = 4,
    // The end of the Vigil (crucible_destroy).
    CRUCIBLE_SESSION_STEP_DESTROY = 5
};

// One session of a Vigil, for crucible_dispatch_open_session and
// crucible_dispatch_close_session.  The caller gives options, a set of
// CRUCIBLE_SESSION_OPTION_* bits, and the record of the configuration of the
// Vigil, and it keeps the block from the open to the close.  The open reads
// the record for the create of the Vigil (crucible_create), and it writes
// handle, eager_numerics and step.  The close reads handle and options, and it
// writes step, and handle 0 when the Vigil ended.  The close does not read the
// record.  The pad word is zero.
typedef struct {
    CrucibleHandle handle;
    uint32_t eager_numerics;
    uint8_t options;
    uint8_t step;
    uint16_t pad0;
    const CrucibleConfiguration* configuration;
} CrucibleSession;

// The outcome of a replay of a region (replay_api.h and the replay module).
// Each outcome other than DONE ran no op, and the caller runs the forward
// eagerly.
enum {
    // The replay ran each op of the region and gave the output.
    CRUCIBLE_REPLAY_DONE = 0,
    // The Vigil replays no region, or its region has no memory plan.
    CRUCIBLE_REPLAY_NO_REGION = 1,
    // Grad mode is on, and a replay of the region keeps no autograd graph.
    CRUCIBLE_REPLAY_GRAD_MODE = 2,
    // An op of the region has an argument that the record does not hold,
    // such as a list or a string, so no replay can rebuild its call.  Or it
    // changes the view of its own argument, as aten::t_, gives a result that is
    // no tensor, or reads an input with the negative or the conjugate bit,
    // which its kernel does not apply.
    CRUCIBLE_REPLAY_ARGUMENT_KIND = 3,
    // An input of the region that no op of depth zero made matches no
    // parameter, no buffer and no argument of the forward, an argument is
    // left over, or a bound tensor has another storage, another view or another
    // request for a gradient than the record.
    CRUCIBLE_REPLAY_BINDING = 4,
    // The followed forward returned something other than one tensor of the
    // class torch.Tensor that is a known value of the region, such as a tuple,
    // a dict, a parameter or a tensor that the module kept.  Or the tensor
    // requires a gradient, or it is a view of a parameter, of a buffer or of an
    // argument: a replay gives no tensor with a link to autograd or to a tensor
    // of the caller.  Or the forward made it under an inference mode of its own,
    // or it is a view that the forward made with grad mode on, and a replay makes
    // each tensor in the mode of the caller.  A forward that returns the argument
    // itself replays, because the replay gives the same object back.
    CRUCIBLE_REPLAY_OUTPUT = 5,
    // The call is a part of an iteration that began before it, such as the
    // forward of a teacher in a training loop, so its ops belong to the region
    // of the iteration.  Or the forward before it raised an error, and the
    // Vigil still stands inside its region.  The plan stays, and it can answer a
    // later call.
    CRUCIBLE_REPLAY_PHASE = 6,
    // The plan can answer no more: a watched object changed after its prepare,
    // or the plan ended.  The caller runs the forward eagerly and prepares a
    // plan again.
    CRUCIBLE_REPLAY_STALE = 7,
    // A state of the thread changes the ops that PyTorch runs: a mode of
    // __torch_function__ or __torch_dispatch__, autocast, a transform of
    // functorch or a tracer.  Or inference mode or the default element type
    // differs from the state of the prepare of the plan.
    CRUCIBLE_REPLAY_DISPATCH_STATE = 8,
    // Two tensors of the call hold the storage of one external slot, such as
    // a buffer that views a parameter, so the prepare cannot tell the source
    // of the slot.
    CRUCIBLE_REPLAY_AMBIGUOUS = 9,
    // An op of the region reads a tensor value on the host, such as
    // aten::_local_scalar_dense of .item(), so the forward can branch on a
    // value that a replay does not see.  The prepare gives the op.
    CRUCIBLE_REPLAY_HOST_READ = 10,
    // An op of the region writes an argument, a parameter or a buffer in
    // place, so the forward is no pure function of its inputs.  The prepare
    // gives the op.
    CRUCIBLE_REPLAY_MUTATES_INPUT = 11,
    // An op of the region drew random numbers in the followed forward, so a
    // replay would draw others.  An op that can draw and that drew nothing,
    // such as an attention with a dropout of 0, does not give this outcome.  An
    // op gives it too when nothing tells that it drew nothing: it takes a
    // generator as an argument, or it ran on a device other than the CPU.  The
    // prepare gives the op.
    CRUCIBLE_REPLAY_RANDOM = 12,
    // The sizes of an output of an op depend on the values of its inputs, as
    // for aten::nonzero.  The forward can read such a size as a Python number
    // with no op, and a replay would repeat the number of the followed
    // forward.  The prepare gives the op.
    CRUCIBLE_REPLAY_DYNAMIC_SHAPE = 13,
    // A kernel of the plan raised an error of PyTorch, and the library dropped
    // the plan.  The error of the eager forward has the class that a caller
    // catches, such as an IndexError, so the caller runs the forward eagerly.
    // crucible_dispatch_last_error gives the text of the error of the kernel.
    CRUCIBLE_REPLAY_KERNEL_ERROR = 14,
    // No follow compared the plan on other inputs than those of its prepare,
    // and the input bytes of the call are other ones.  No op ran, and the
    // caller sends the call to a follow.
    CRUCIBLE_REPLAY_UNPROVEN = 15,
    // The process holds the most plans that it can hold (kPlanPlaces of
    // replay_api.h).  The end of a plan gives its place back, so a later
    // prepare can build one.
    CRUCIBLE_REPLAY_NO_PLACE = 16,
    // An op of the region has a tensor that a replay cannot name: it has more
    // tensors than a replay copies (kReplayMaxTensors of copied_region.h), or an
    // argument that can hold a tensor, such as a storage.  So no replay can
    // give the op each of its tensors.  The prepare gives the op.
    CRUCIBLE_REPLAY_HIDDEN_TENSOR = 17,
    // CPython gives no event for a change of a class that the forward reads, so
    // no watch would end the plan (is_silent_type of replay_module.cpp).
    CRUCIBLE_REPLAY_SILENT_TYPE = 18,
    // An op of the region has no kernel at one of the keys of the dispatcher at
    // which a replay looks for another kernel (KernelPlaces of
    // crucible_fallback.cpp).  PyTorch gives each op a kernel or a fallback there.
    // The prepare gives the op.
    CRUCIBLE_REPLAY_MISSING_KERNEL = 19
};

// Extended dispatch with scalar arguments and op flags, with its arguments in
// one block (CrucibleDispatchArgs).  The entry writes the entry that the
// native recording paths write for the same op.  A null block gives the
// action REFUSED with the handle status REFUSED.
//
// metas holds n_metas records: num_inputs inputs, then num_outputs outputs.
// The entry keeps the records of the first 4,096 inputs and of the first 4,096
// outputs, the ports of an op (crucible/OpRecords.h).  The inputs past them
// fold into the overflow digest, and the outputs past them have no record, as
// on the native paths.  n_metas other than num_inputs plus num_outputs, a
// record that the decode refuses, or a host with no memory for more records
// than the record stack holds, gives the action REFUSED.
//
// The op gives each of its scalars, in the order of the schema, as three
// arrays of num_scalars entries:
//   scalar_values: the value (a double as its bits)
//   scalar_tags:   the tag (ScalarType2 of crucible/TraceRing.h): 0 an integer,
//                  1 a double, 2 a bool, 3 an argument that boxes into None
//   scalar_roles:  the role (ScalarRole of crucible/Types.h): 1 a data scalar,
//                  whose argument has the type Scalar or float in the schema
//                  and for which crucible_is_structural_scalar gives 0, and 0
//                  a structural scalar
// The entry folds the scalars as the native recording paths do
// (write_scalar_slots of entry_slots.h): the first five stay inline, and the
// scalars past them fold into the overflow digest.  A count above
// CRUCIBLE_MAX_FFI_SCALARS, a null array with a count above 0, a tag or a role
// that names no value, gives the action REFUSED.  The guard word reads the tag
// of a data scalar but not its value, and the replay binds its value.
//
// op_flags holds the byte of OpFlags of crucible/OpFlags.h with the five
// fields that the native paths set: the inference mode at bit 0, the
// mutability at bit 1, the training phase in bits 2 and 3, the torch function
// mode at bit 4 and the gradient mode at bit 5.  A bit of the tag of slot 4 in
// bits 6 and 7, which the entry writes, gives the action REFUSED.
CRUCIBLE_VESSEL_API CrucibleDispatchResult crucible_dispatch_op_ex(const CrucibleDispatchArgs* args)
    CRUCIBLE_VESSEL_NOEXCEPT;

// 1 when the argument at position of the operator of schema_hash is a
// structural scalar by the list of the vessel (kStructuralScalars of
// vessel/torch/entry_slots.h), although its type is Scalar or float: its
// value changes the shape of an output or picks the arm of the kernel.  0 for
// each other argument.  A caller of crucible_dispatch_op_ex reads the role of
// each slot through it, as the native recording paths do.
CRUCIBLE_VESSEL_API int crucible_is_structural_scalar(uint64_t schema_hash, uint32_t position) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Control and queries ──────────────────────────────────────────────
//
// Each entry below that takes a handle gives a CRUCIBLE_HANDLE_* status, and
// it writes its value to out only with the status LIVE.  An out pointer that
// is null or not aligned for its type gives REFUSED.

// Waits until the background thread completes the work for each ring entry
// that exists at the call, and for each exit of a forward before the call.  That
// work includes the build and the publication of a region, also of the region of
// the last forward.  The wait spins, and then it parks in the kernel.  out: 1 when
// the work is complete, and 0 when the background thread stopped before it
// completed the work.  The call does not wait for a stopped background.  In a
// child of a fork the background thread runs only in the parent, so an op that
// the child recorded gives 0, also with no wait.  When the host refuses the
// background the memory for the next op, the call gives 0 too, and the first such
// refusal of a Vigil writes one line on the error output.  A later call asks for the
// memory again.
CRUCIBLE_VESSEL_API uint32_t crucible_flush(CrucibleHandle h, uint32_t* out) CRUCIBLE_VESSEL_NOEXCEPT;

// The memory policy that the create of a Vigil gave its thread (crucible_read_memory_policy).  The policy MPOL_LOCAL keeps
// the scan of the NUMA balancing of the kernel out of the recording thread.  Each new page still lies on the node of the
// thread that touches it first.  A refused policy is no error: the session records as with each other word.
enum {
    // The create gave this thread no policy: the thread took the Vigil after a release of another hold.
    CRUCIBLE_MEMORY_POLICY_NOT_JOINED = 0,
    // The thread has MPOL_LOCAL until the end of its last Vigil, or until it gives them up.
    CRUCIBLE_MEMORY_POLICY_LOCAL = 1,
    // The program or numactl gave the thread a policy before, and it stays.
    CRUCIBLE_MEMORY_POLICY_OF_PROGRAM = 2,
    // The host has one memory node, so the kernel does not scan.
    CRUCIBLE_MEMORY_POLICY_ONE_NODE = 3,
    // The kernel or a filter of system calls refused the policy, such as in a container of Docker with no CAP_SYS_NICE.
    CRUCIBLE_MEMORY_POLICY_REFUSED = 4
};

// out: the CRUCIBLE_MEMORY_POLICY_* word of the Vigil on the calling thread.  The entry makes no system call, so it does
// not see a policy that the program set after the create.  A dispatch reads the status of the Vigil, and this word is not
// in that status, so no op pays for it.
CRUCIBLE_VESSEL_API uint32_t crucible_read_memory_policy(CrucibleHandle h, uint32_t* out) CRUCIBLE_VESSEL_NOEXCEPT;

// What the recording holds of the last forward with an exit
// (CrucibleStatus.last_forward).
enum {
    // Each op of the forward, or no forward had an exit.  A region can hold it.
    CRUCIBLE_FORWARD_WHOLE = 0,
    // The forward has more ops than a region holds (Vigil::has_too_long_forward).
    // This value comes before the next two, because more room changes nothing.
    CRUCIBLE_FORWARD_TOO_LONG = 1,
    // The recording refused an op of the forward or the records of one, or it
    // left the forward out (Vigil::has_forward_with_refused_ops).
    CRUCIBLE_FORWARD_REFUSED_OPS = 2,
    // The forward has more records than the metadata log holds for one iteration
    // (Vigil::has_forward_past_the_log).
    CRUCIBLE_FORWARD_PAST_LOG = 3
};

// The status of a Vigil in one block, which crucible_read_status writes.  The
// owner of each field, and the load that reads it:
//   - is_compiled: 1 while the Vigil replays a region, 0 while it records.
//     The foreground publishes the mode with a release store, and the read is
//     an acquire load (ModeCell).  A region that the background published and
//     the foreground has not aligned to yet reads 0
//   - last_forward: a CRUCIBLE_FORWARD_* value, which tells if the recording of
//     the last forward with an exit can give a region.  The foreground owns it,
//     and the read runs under the claim of the calling thread
//   - compiled_iterations and diverged_count: the foreground counts the
//     complete iterations in COMPILED mode and the divergences.  Each read is
//     an acquire load of its monotonic counter
//   - bg_iterations: the background thread counts the iteration boundaries
//     that it found, and the read is an acquire load (iterations_completed)
//   - periodicity_boundaries, forward_mark_boundaries and
//     step_mark_boundaries: the boundaries of each source of the iteration
//     detector: the periodicity of the stream, a mark of the entry of a
//     forward, and a mark of the step of an optimizer.  The background
//     thread counts them, and each read is an acquire load
//     (boundary_sources)
//   - replay_cursor: the count of the ops of the active region that the
//     foreground matched in the current iteration, zero at the start of an
//     iteration and with no region.  The read runs under the claim of the
//     calling thread
//   - ring_size and metalog_size: the foreground moves the head of the ring
//     and of the metadata log, and the background moves the tail.  Each read
//     loads both with acquire order, so the count is a bound that the other
//     thread can move at once (Stale)
//   - active_num_ops, active_content_hash and active_pool_bytes: the active
//     region, which the foreground owns.  The read runs under the claim of the
//     calling thread.  Each is 0 when the Vigil has no active region, and the
//     pool is 0 when the region has no plan.
//   - ring_drops: the ops that a full trace ring refused.  The foreground
//     counts them, and the read is an acquire load
//   - metalog_capacity, metalog_refused_ops and metalog_refused_records: the
//     records that the metadata log holds, which its budget gives, and the
//     ops and records that the log refused at that capacity.  The foreground
//     counts the refusals, and each read is an acquire load
//   - metalog_refused_tails: the ops that a full tail ring refused, which the
//     trace ring does not hold.  The foreground counts them, and the read is an
//     acquire load
//   - metalog_late_segments and metalog_populate_refusals: the background
//     holds free segments of the log with pages for the foreground.  The first
//     field counts each segment that the foreground took without pages, and the
//     second each populate that the kernel refused.  Each read is an acquire
//     load.
//   - lost_forwards: the whole forwards that gave no region because the program
//     ran many short ones while the background was behind.  The background
//     counts them, and the read is an acquire load.  The field stays at its
//     largest value when the count passes it
//   - recording_pauses, recording_pause_ns and longest_pause_ns: the pauses of
//     the program at a full buffer of the recording, their sum and the longest
//     one.  limited_pauses counts the ones that ended at the longest time of
//     the configuration, with no room.  The foreground counts them, and each
//     read is an acquire load (Vigil::record_pauses)
//   - iterations_left_out: the whole iterations that the recording left out,
//     because it had no room for one and the configuration permits no pause.
//     Its owner and its read are those of recording_pauses
//   - iterations_past_log: the iterations that gave no region because the
//     metadata log cannot hold their records.  The background counts them, and
//     the read is an acquire load
//   - foreign_ops: the ops that a thread other than the one of the Vigil ran
//     in the session.  Each one ran eagerly, and the recording does not hold
//     it.  Each such thread counts its own ops, and the read is an acquire
//     load.  These two fields stay at their largest value too
// The block is no atomic snapshot: the entry reads each field of the
// background thread one at a time, so two of them can come from two moments,
// and they need not agree with the foreground fields of the same block.  So a
// caller derives no field from another, such as a ring count from
// bg_iterations.  The two pad bytes are zero.
typedef struct {
    uint64_t compiled_iterations;
    uint64_t diverged_count;
    uint64_t active_content_hash;
    uint64_t active_pool_bytes;
    uint64_t ring_drops;
    uint64_t metalog_capacity;
    uint64_t metalog_refused_ops;
    uint64_t metalog_refused_records;
    uint64_t metalog_refused_tails;
    uint64_t metalog_late_segments;
    uint64_t metalog_populate_refusals;
    uint64_t recording_pauses;
    uint64_t recording_pause_ns;
    uint64_t longest_pause_ns;
    uint64_t limited_pauses;
    uint64_t iterations_left_out;
    uint32_t bg_iterations;
    uint32_t ring_size;
    uint32_t metalog_size;
    uint32_t active_num_ops;
    uint8_t is_compiled;
    uint8_t last_forward;
    uint16_t pad1;
    uint32_t periodicity_boundaries;
    uint32_t forward_mark_boundaries;
    uint32_t step_mark_boundaries;
    uint32_t replay_cursor;
    uint32_t lost_forwards;
    uint32_t iterations_past_log;
    uint32_t foreign_ops;
} CrucibleStatus;

// out: the status of the Vigil (CrucibleStatus).  One call reads each field,
// so a caller that needs two or more of them makes one call.
CRUCIBLE_VESSEL_API uint32_t crucible_read_status(CrucibleHandle h, CrucibleStatus* out) CRUCIBLE_VESSEL_NOEXCEPT;

// Give the eager word of the front end, in the layout of crucible_create.  The
// caller reads the word when a dispatch result has enters_region, and gives it
// here.  A changed word stops the replay of a region of the old word, which
// counts one divergence, and the Vigil records the next regions under the new
// word.  A word that crucible_create refuses gives REFUSED, and it changes
// nothing.
CRUCIBLE_VESSEL_API uint32_t crucible_observe_eager_numerics(CrucibleHandle h,
                                                             uint32_t eager_numerics) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Schema name registration ─────────────────────────────────────────

// The result of crucible_register_schema_name.
enum {
    // The table holds the name for the hash: a first registration, or the
    // same name again.
    CRUCIBLE_SCHEMA_NAME_REGISTERED = 0,
    // The call gives no name to register: a hash of zero, a null name, or a
    // name that is empty or longer than 65535 bytes (SCHEMA_NAME_MAX of
    // crucible/SchemaTable.h).  The table is as it was.
    CRUCIBLE_SCHEMA_NAME_REFUSED = 1,
    // The table holds a different name for the hash, or an operator of the
    // generated table of the vessel has the hash and a different name.  The
    // tables keep each name that they hold, and they refuse this one.
    CRUCIBLE_SCHEMA_NAME_COLLISION = 2,
    // The table holds the most names that it can hold, and the hash is not
    // one of them.  It keeps each name, and it refuses this one.
    CRUCIBLE_SCHEMA_NAME_FULL = 3
};

// The plan of the schema of one op name in one block, which
// crucible_plan_schema fills.  The caller gives name, a C text.  The entry
// writes schema_hash (crucible_hash_string of the name), name_result (the
// CRUCIBLE_SCHEMA_NAME_* code of its registration under that hash), and
// structural_positions: bit i is set when the argument at position i is a
// structural scalar by the list of the vessel (crucible_is_structural_scalar),
// for each position below 32, the positions that the native paths give a
// role.  The struct has no padding.
typedef struct {
    const char* name;
    uint64_t schema_hash;
    uint32_t structural_positions;
    uint32_t name_result;
} CrucibleSchemaPlan;

// io: the plan of the schema of io->name (CrucibleSchemaPlan) in one call: its
// hash, the registration of the name under it, and its structural positions.
// A null block or a null name gives REFUSED, and the entry writes nothing.
// The tables take names only from the thread that holds the Vigil h.
CRUCIBLE_VESSEL_API uint32_t crucible_plan_schema(CrucibleHandle h, CrucibleSchemaPlan* io) CRUCIBLE_VESSEL_NOEXCEPT;

// Register an op name for a schema hash, for the labels of trace
// visualization and diagnostics.  out: a CRUCIBLE_SCHEMA_NAME_* code.  The
// tables take names only from the thread that holds the Vigil h.
CRUCIBLE_VESSEL_API uint32_t crucible_register_schema_name(CrucibleHandle h, uint64_t schema_hash, const char* name,
                                                           uint32_t* out) CRUCIBLE_VESSEL_NOEXCEPT;

// Lookup the registered name for a schema hash. Returns NULL if unknown.
CRUCIBLE_VESSEL_API const char* crucible_schema_name(uint64_t schema_hash) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Compiled mode accessors ──────────────────────────────────────────

// The addresses of the current op of the replay in one block, which
// crucible_op_addresses fills.  The caller gives two arrays and their
// capacities.  The entry writes num_inputs and num_outputs, the counts of the
// current op, and the first addresses of each side, at most the capacity of
// its array.  An address is the first byte of the storage of the slot.  A
// view at an offset starts storage_offset elements later.  An address is
// null for a slot with none.  A capacity of 0 reads only the counts, and its
// array can then be null.
typedef struct {
    void** inputs;
    void** outputs;
    uint16_t input_capacity;
    uint16_t output_capacity;
    uint16_t num_inputs;
    uint16_t num_outputs;
} CrucibleOpAddresses;

// io: the addresses of the slots of each input and each output of the
// current op of the replay (CrucibleOpAddresses), in one call.  While the
// Vigil records, the status is NOT_REPLAYING.  A call before the first match
// of a region, a null block, and a capacity above 0 with an array that is
// null or not aligned give REFUSED.  A status other than LIVE writes nothing.
//
// The pool of a region takes its memory at the first call after the replay of
// the region begins, and each byte of it reads zero then.  So a program that
// never calls the entry pays no memory for a pool.  With no room for the pool
// the status is NO_MEMORY.
CRUCIBLE_VESSEL_API uint32_t crucible_op_addresses(CrucibleHandle h, CrucibleOpAddresses* io) CRUCIBLE_VESSEL_NOEXCEPT;

// ── Trace export ────────────────────────────────────────────────────

// The result of crucible_export_crtrace in one block.  is_flushed: 1 when the
// flush of the export completed, and 0 when it did not (crucible_flush).
// num_ops and bg_iterations: the ops of the active region, 0 for no active
// region, and the iterations that the background completed, each read after the
// flush.  is_written: 1 when the export wrote the file, and 0 when it wrote
// nothing.
typedef struct {
    uint32_t is_written;
    uint32_t is_flushed;
    uint32_t num_ops;
    uint32_t bg_iterations;
} CrucibleExportResult;

// Export the active compiled region as .crtrace binary, in one call.
// Flushes the ring first, then serializes the RegionNode's TraceEntry
// data to disk.  Format: 16B header + 88B/op + 176B/meta + schema table.
// Some equal iterations in a row have one region (crucible/RegionBase.h), and the file
// then shows the first one of them, with its data scalars and its tensor versions.
// The file goes to a temporary file in the directory of path, and a rename
// puts it at path, so a reader of path sees the whole old file or the whole
// new file.  A stop of the process in the export can leave the temporary file
// beside path.  It is no trace, and no later export removes it, because a writer
// on another host can own it.
// The file holds one iteration as the Vigil recorded it.  A replay leaves no
// record, so the modes and the data scalars of a later iteration are not in it.
// vessel_root: the directory beneath which the export can write, the value of
// CRUCIBLE_VESSEL_ROOT that the Python side reads, or NULL for none.  The
// directory of path must be beneath the vessel root or beneath the temporary
// directory of the host, and a directory beneath neither gives a report that
// names CRUCIBLE_VESSEL_ROOT.
// out: the result (CrucibleExportResult).  The export writes nothing after a
// flush that did not complete, for no active region, for a path or a vessel
// root that is not absolute, for a path beneath no root, and on an error of
// the file.  The tables hold only names that the loader takes
// (sanitize_schema_name of crucible/SchemaTable.h).  A test build checks each
// name again, and a name that the loader refuses then gives is_written 0, and
// the export writes nothing.
CRUCIBLE_VESSEL_API uint32_t crucible_export_crtrace(CrucibleHandle h, const char* path, const char* vessel_root,
                                                     CrucibleExportResult* out) CRUCIBLE_VESSEL_NOEXCEPT;

// ── The memory plan of the active region ─────────────────────────────

// One slot of the memory plan of the active region (crucible::TensorSlot of
// crucible/MerkleDag.h), 40 bytes.  An external slot keeps the storage that it
// had before the region, so it takes no bytes of the pool.  An op index is the
// position of the op in the region, in the order of crucible_export_crtrace.
typedef struct {
    uint64_t offset_bytes;  // the offset of the slot in the pool, zero for an external slot
    uint64_t nbytes;  // the bytes of the storage of the slot
    uint32_t birth_op;  // the first op of the region that uses the slot
    uint32_t death_op;  // the last op of the region that uses the slot
    uint32_t slot_id;  // the id of the slot in the region
    int8_t dtype;  // crucible::ScalarType ordinal
    int8_t device_type;  // crucible::DeviceType ordinal
    int8_t device_idx;
    int8_t layout;  // crucible::Layout ordinal
    uint8_t is_external;  // 1 for a slot whose storage lives before the region
    uint8_t pad0;  // zero
    uint16_t pad1;  // zero
    uint32_t pad2;  // zero
} CrucibleSlot;

// The slots of the memory plan of the active region, in the order of the
// plan.  The call writes the first slots into out, at most capacity of them,
// and writes the count of the slots of the plan to out_count: 0 when the
// Vigil has no active region or the region has no plan.  out is null only with
// a capacity of 0, for a read of the count.  A pair of out and capacity that
// breaks the rule of the arrays above gives REFUSED, and the call writes
// nothing.
CRUCIBLE_VESSEL_API uint32_t crucible_active_region_slots(CrucibleHandle h, CrucibleSlot* out, uint32_t capacity,
                                                          uint32_t* out_count) CRUCIBLE_VESSEL_NOEXCEPT;

// ── The data scalars of the replayed region ──────────────────────────

// One data scalar of the region of the last activation or switch (BoundScalar
// of crucible/Vigil.h), 16 bytes.  A data scalar holds a scalar of the type
// Scalar, float or double, such as a step size, and the replay binds its value
// at each iteration.  An op index is the position of the op in the region, in
// the order of crucible_export_crtrace.  The scalars of an op come in the
// order of their positions.
typedef struct {
    uint32_t op_index;
    uint32_t slot;  // the position of the scalar among the scalar arguments of the op, 0 to 255
    int64_t value;  // the bits of the value that the replay bound last, as a slot of a trace holds them
} CrucibleBoundScalar;

// The data slots of the region of the last activation or switch, in the order
// of the ops and of the slots.  The call writes the first slots into out, at
// most capacity of them, and writes the count of the data slots to out_count.
// out is null only with a capacity of 0, for a read of the count.  A pair of
// out and capacity that breaks the rule of the arrays above gives REFUSED,
// and the call writes nothing.
CRUCIBLE_VESSEL_API uint32_t crucible_bound_scalars(CrucibleHandle h, CrucibleBoundScalar* out, uint32_t capacity,
                                                    uint32_t* out_count) CRUCIBLE_VESSEL_NOEXCEPT;

#ifdef __cplusplus
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}
#endif
