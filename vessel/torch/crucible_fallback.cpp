// Crucible native dispatcher fallback for DispatchKey::Crucible.
//
// Registers a boxed fallback that intercepts every ATen op when the key
// is enabled in TLS.  Reads CrucibleState to get the Vigil handle, extracts
// tensor metadata from the IValue stack, and feeds it to Vigil::dispatch_op().
//
// This is the C++ counterpart of crucible_mode.py (TorchDispatchMode).
// Where Python adds ~30-50us/op overhead, this path adds ~100ns/op.
//
// Build requirements:
//   - PyTorch fork with DispatchKey::Crucible + CrucibleState TLS
//   - Crucible headers (Vigil.h, TraceRing.h, MerkleDag.h, Types.h)
//
// Loaded via torch.ops.load_library() -- the TORCH_LIBRARY_IMPL registration
// fires on dlopen, no explicit init needed.

#include "copied_region.h"
#include "dispatch_api.h"
#include "eager_numerics.h"
#include "gil_cell.h"
#include "gil_held.h"
#include "layout_note.h"
#include "record_kernel.h"
#include "replay_api.h"
#include "session_steps.h"
#include "storage_generation.h"
#include "storage_positions.h"
#include "tensor_memory.h"
#include "vigil_handles.h"

#include <fixy/Core.h>
#include <fixy/Tagged.h>
#include <foundation/Quarantine.h>
#include <foundation/SlotCell.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/WindowStack.h>
#include <foundation/os/FpControl.h>
#include <foundation/reflect/Members.h>

#include <c10/core/CPUAllocator.h>
#include <c10/core/CrucibleState.h>
#include <c10/core/DefaultDtype.h>
#include <c10/core/StorageImpl.h>
#include <c10/core/impl/LocalDispatchKeySet.h>
#include <c10/core/impl/TorchDispatchModeTLS.h>

#include <ATen/PythonTorchFunctionTLS.h>
#include <ATen/ScalarOps.h>
#include <ATen/core/dispatch/Dispatcher.h>
#include <ATen/core/ivalue.h>
#include <ATen/core/stack.h>
#include <torch/library.h>
#include <torch/csrc/autograd/function.h>
#include <torch/csrc/autograd/graph_task.h>
#include <torch/csrc/autograd/variable.h>

#include <crucible/MerkleDag.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>

#include "vessel_api_typed.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <span>
#include <type_traits>
#include <utility>

namespace crucible::vessel {

// The count of the operators whose last definition went, in this process.  A plan holds
// handles and places of kernels in the entries of its ops, and an entry can end with
// its operator.  So a replay compares this count before it reads an entry.  The
// listener writes it with release, and a replay reads it with acquire.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::Atomic<uint64_t> ended_operators{0};

}  // namespace crucible::vessel

namespace {

// =====================================================================
// The dispatch-key layout that the PyTorch fork patch must produce
//
// The dispatcher gives the highest priority to the highest functionality
// key.  Crucible must therefore sit directly before EndOfFunctionalityKeys: a
// key that upstream appends after it demotes the recorder, and the build still
// succeeds and the fallback still fires, only later.  The patch also deletes
// DeferredInit and gives its slot to Crucible, so the functionality-key budget
// stays the same.  The compiler reads the patched enum here, so a re-indented
// header or an explicit enumerator value cannot hide a change.
//
// The checks name the enum of PyTorch, so they are in an ABI region.  The
// search of an enumerator by its identifier is the reflection door of the
// base (has_enumerator_named of foundation/core/Text.h).
// =====================================================================

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[checks-read-dispatch]: the checks read the dispatch keys that the PyTorch fork declares")
static_assert(std::to_underlying(c10::DispatchKey::Crucible) + 1
                  == std::to_underlying(c10::DispatchKey::EndOfFunctionalityKeys),
              "DispatchKey::Crucible is not the last functionality key: upstream added a key after it, so the "
              "recorder no longer has the top dispatch priority.  Move Crucible in "
              "patches/pytorch-crucible-integration.patch.");

// The positive control: a search that never finds a name would pass the next
// assertion for the wrong reason.
static_assert(::fixy::has_enumerator_named<c10::DispatchKey>("Crucible")
                  && ::fixy::has_enumerator_named<c10::DispatchKey>("EndOfFunctionalityKeys"),
              "the search of an enumerator of c10::DispatchKey finds no known key, so it proves nothing");

static_assert(!::fixy::has_enumerator_named<c10::DispatchKey>("DeferredInit"),
              "DispatchKey::DeferredInit survived the patch: the removal hunk did not apply, so Crucible widened "
              "the key budget instead of reusing the dead slot.  Repair "
              "patches/pytorch-crucible-integration.patch.");
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// The modes of the TLS state
//
// The PyTorch fork patch declares c10::CrucibleMode.  TlsMode of
// crucible_native.py mirrors its enumerators, and the loader compares the two
// after the load of this library through crucible_dispatch_mode_entry.  The
// table below reads the name and the value of each enumerator by reflection,
// so a change of the enum in the patch reaches that check with no edit here.
// crucible_dispatch_set_tls_mode refuses a value that names no enumerator,
// and the fallback ends the process on such a value.
//
// The table gives each name to ctypes as a C text, and it reads the enum of
// PyTorch, so it is in an ABI region.
// =====================================================================

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[ctypes-reads-name]: ctypes reads the name and the value of each mode of the TLS state of PyTorch")

// One enumerator of c10::CrucibleMode: its name with a terminating zero, and
// its value.
struct ModeEnumerator {
    const char* name = nullptr;
    uint8_t value = 0;
};

constexpr std::size_t kModeCount = std::meta::enumerators_of(^^c10::CrucibleMode).size();

// The enumerators of c10::CrucibleMode in the order of their declarations.
consteval ::fixy::FixedArray<ModeEnumerator, kModeCount> read_mode_enumerators() {
    ::fixy::FixedArray<ModeEnumerator, kModeCount> table{};
    std::size_t position = 0;
    for (const std::meta::info enumerator : std::meta::enumerators_of(^^c10::CrucibleMode)) {
        const ModeEnumerator mode{.name = std::define_static_string(std::meta::identifier_of(enumerator)),
                                  .value = std::to_underlying(std::meta::extract<c10::CrucibleMode>(enumerator))};
        table.set(::fixy::Index<kModeCount>::check(position).expect("the walk stays below the count of the modes"),
                  mode);
        ++position;
    }
    return table;
}

constexpr ::fixy::FixedArray<ModeEnumerator, kModeCount> kModeEnumerators = read_mode_enumerators();

// True when the value names an enumerator of c10::CrucibleMode.  Complexity:
// linear in the modes.
[[nodiscard]] constexpr bool is_named_mode(uint8_t raw) noexcept {
    for (const ModeEnumerator& mode : kModeEnumerators) {
        if (mode.value == raw) return true;
    }
    return false;
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// The refusals of the tensor kinds
//
// fill_meta counts each tensor of a kind that the record path does not read
// (tensor_kind.h), and the op of the tensor runs eagerly.  ctypes reads the
// name and the count of each kind through
// crucible_dispatch_tensor_refusal_entry.  The table reads the names of the
// enumerators by reflection, so a new kind reaches Python with no edit here.
// =====================================================================

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[names]: ctypes reads the name of each tensor kind as a C text")
static_assert(std::meta::enumerators_of(^^crucible::vessel::TensorKind).size() == crucible::vessel::kTensorKindCount,
              "kTensorKindCount counts each enumerator of TensorKind, and OtherKeys is the last one");

// The names of the kinds in the order of their declarations, each a C text
// with a terminating zero.
consteval ::fixy::FixedArray<const char*, crucible::vessel::kTensorKindCount> read_tensor_kind_names() {
    ::fixy::FixedArray<const char*, crucible::vessel::kTensorKindCount> names{};
    std::size_t position = 0;
    for (const std::meta::info enumerator : std::meta::enumerators_of(^^crucible::vessel::TensorKind)) {
        names.set(::fixy::Index<crucible::vessel::kTensorKindCount>::check(position).expect(
                      "the walk stays below the count of the kinds"),
                  std::define_static_string(std::meta::identifier_of(enumerator)));
        ++position;
    }
    return names;
}

constexpr ::fixy::FixedArray<const char*, crucible::vessel::kTensorKindCount> kTensorKindNames =
    read_tensor_kind_names();
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// The bridge this path shares with the unboxed kernels
//
// FNV-1a, the metadata fill, the shape hash, the slot limits and the phase
// derivation all live in record_kernel.h. Two spellings of any of them would
// let the boxed and the unboxed path write different entries for one
// operation, which is the property the whole design rests on. The names are
// pulled in here so the call sites below read as they did when the definitions
// were local.
//
// The schema hash must also match vessel_api.cpp's crucible_hash_string, so
// that hash("aten::mm.default") is the same value in the Python ctypes path.
// The guard word (compute_shape_hash of entry_slots.h) is one function for
// the three paths.
// =====================================================================

using crucible::vessel::argument_position_at;
using crucible::vessel::ArgumentPosition;
using crucible::vessel::DataArguments;
using crucible::vessel::DescribedTensor;
using crucible::vessel::RecordSeats;
using crucible::vessel::is_defined;
using crucible::vessel::is_structural_scalar;
using crucible::vessel::is_wrapped_number;
using crucible::vessel::kMaxSchemaArguments;
using crucible::vessel::kAfterCrucibleKeyset;
using crucible::vessel::MAX_INLINE_METAS;
using crucible::vessel::Number;
using crucible::vessel::NumberKind;
using crucible::vessel::opaque_seed;
using crucible::vessel::OpaqueKind;
using crucible::vessel::push_absent;
using crucible::vessel::push_list;
using crucible::vessel::push_number;
using crucible::vessel::push_opaque;
using crucible::vessel::push_text;
using crucible::vessel::record_without_seat;
using crucible::vessel::result_type_of;
using crucible::vessel::ScalarArgs;
using crucible::vessel::scalar_result_meta;
using crucible::vessel::slot_of_device;
using crucible::vessel::tensor_of;
using crucible::vessel::text_of;
using crucible::vessel::with_number;
using crucible::vessel::fnv1a_text;
using crucible::vessel::schema_hash_of_fold;
using crucible::vessel::compute_shape_hash;
using crucible::vessel::fill_meta;
using crucible::vessel::is_foreach_op_name;
using crucible::vessel::push_wrapped_number;
using crucible::vessel::training_phase_now;
using crucible::vessel::TensorDescription;

// =====================================================================
// Room of the internal names
//
// The unboxed kernel of each operator of the generated table registers the
// name of the operator as an internal name when the operator first records,
// and after the seal of the global table that name goes to the late table.
// An internal name that finds no place ends the process, and names from
// outside fill the late table only up to its room of internal names
// (SCHEMA_INTERNAL_ROOM_SHARE of crucible/SchemaTable.h).  So the build
// stops when the names of the generated table do not fit that room.
// =====================================================================

// The bytes of the names of the operators of the generated table, each name
// with its zero.  The walk reads each row of each part, as the parts lie in
// the table.  Complexity: the rows of the table, at compile time.
[[nodiscard]] static consteval std::size_t generated_name_bytes() noexcept {
    std::size_t total = 0;
    for (const ::fixy::View<crucible::vessel::OpEntry const> part : crucible::vessel::aten_op_parts) {
        for (const crucible::vessel::OpEntry& row : part)
            total += crucible::vessel::name_parts_of(row).full_size() + 1;
    }
    return total;
}

static_assert(crucible::vessel::kAtenOpCount <= crucible::LateSchemaTable::kInternalRoomNames,
              "each operator of the generated table finds a place in the room of internal names of the late table");
static_assert(generated_name_bytes() <= crucible::LateSchemaTable::kInternalRoomBytes.raw(),
              "the names of the generated table fit the bytes of the room of internal names of the late table");

// =====================================================================
// Schema hash cache
//
// One process-wide table: the key of an operator gives its schema hash and
// its two flags.  Each fact depends only on the operator, so each thread
// reads the same table.  The table is not thread-local, because the
// TLS block of this library goes into the static TLS of the process (the
// contract flag of foundation has the initial-exec model), and dlopen finds
// only a small surplus there with the default glibc tunables.
//
// A slot is empty, claimed by the one thread that writes it, ready, or
// retired.  The writer writes the key, the hash and the flags, then stores
// the state ready with release order.  A reader loads the state with acquire
// order, so it reads the facts only after they are complete.  The key, the
// hash and the flags of a ready slot never change again, and a retired slot
// never changes again.  A hit at the home slot of an operator is one acquire
// load and one comparison.  A lookup reads at most SCHEMA_CACHE_PROBES slots,
// and an operator with no ready slot in that window gets its facts computed
// again.
//
// is_foreach is a substring search over the operator name, which the unboxed
// path answers at compile time.  The table keeps the hot boxed path at one
// slot read.
//
// The key of an operator is the address of its c10::OperatorName, which
// OperatorHandle::operator_name() gives as a reference into the
// OperatorEntry of the dispatcher.  The dispatcher keeps one OperatorEntry
// for each operator while the operator has a registration.  The address
// names one schema only while that schema is registered.  When the last
// definition of an operator goes, the dispatcher can free its entry, and a
// later operator can get an entry at that address.  An implementation can
// also keep the entry, and a later definition then gives the same entry a
// different schema.  So the dispatcher calls SchemaCacheListener before it
// removes a schema, and the listener retires each slot of that key.  A
// lookup then reads no fact of the old schema.
//
// The address of the OperatorHandle itself is not a key.  A call through
// torch.ops gives the fallback a copy of the handle on the stack of the
// caller, so two operators that Python calls at one stack depth give one
// handle address.
//
// The key is the AddressKey of the operator name (operator_key_of).  A key
// compares and gives a hash, and no pointer comes back from it, so the cache
// never reads through the address.  A slot holds the full key and a lookup
// compares it.  An empty slot holds the key of the null address
// (AddressKey::of_null), and no operator name has the address zero.  Each
// address is a key, so an AddressKey has no niche, and an Option of it would
// add a word to the slot.  The constant keeps the slot at 32 bytes, so the
// cache stays in the first-level cache.

// The key of an operator: the address of its operator name.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[address-operator-name]: the address of the operator name of PyTorch keys the cache")
[[nodiscard]] static ::fixy::AddressKey operator_key_of(const c10::OperatorName& name) noexcept {
    return ::fixy::mint_address_key(&name);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The states of a slot, and the bits of its flags.  A retired slot held the
// facts of a schema that the dispatcher removed.  A lookup passes it as it
// passes a ready slot of a different key, and no writer claims it again.  A
// slot with FLAG_REFUSED holds an operator whose name the door of an outside
// name refused (record_schema_miss), and its other facts are zero.
static constexpr uint64_t SLOT_EMPTY = 0;
static constexpr uint64_t SLOT_CLAIMED = 1;
static constexpr uint64_t SLOT_READY = 2;
static constexpr uint64_t SLOT_RETIRED = 3;
static constexpr uint64_t FLAG_MUTABLE = 1;
static constexpr uint64_t FLAG_FOREACH = 2;
static constexpr uint64_t FLAG_REFUSED = 4;
// The data arguments of the schema (DataArguments of entry_slots.h) are in
// the high 32 bits of the flags.
static constexpr uint32_t FLAG_DATA_ARGUMENTS_SHIFT = 32;

// A slot.  The release store of the state makes the three facts visible to the
// acquire load of a reader, and each fact is an Atomic too, so two threads can
// use one slot at the same time.
struct SchemaHashSlot {
    ::fixy::Atomic<uint64_t> state{SLOT_EMPTY};
    ::fixy::Atomic<::fixy::AddressKey> key{::fixy::AddressKey::of_null()};
    ::fixy::Atomic<crucible::SchemaHash> hash{};
    ::fixy::Atomic<uint64_t> flags{0};
};

static_assert(sizeof(SchemaHashSlot) == 32, "SchemaHashSlot holds four words and no padding.  An AddressKey "
                                            "holds one word.");
static_assert(::foundation::transfer::Synchronized<SchemaHashSlot>,
              "each field of a SchemaHashSlot is an Atomic, so each thread uses the slot at the same time");

static constexpr uint32_t SCHEMA_CACHE_CAP = 2048;
static constexpr uint32_t SCHEMA_CACHE_MASK = SCHEMA_CACHE_CAP - 1;
static constexpr uint32_t SCHEMA_CACHE_PROBES = 8;
// constinit: the table has no dynamic initializer, so no access waits for one.
// The table is one object for the process with no CRUCIBLE_PROCESS_WIDE
// marker: only libcrucible_dispatch.so compiles this unit, and the object has
// internal linkage, on which the marker has no effect.  A copy in a second
// library would be correct too, because a cache that misses only computes the
// facts again and fills its own slot.
static constinit ::fixy::FixedArray<SchemaHashSlot, SCHEMA_CACHE_CAP> schema_cache{};

// The slot of a probe, for a read.  The mask keeps it below SCHEMA_CACHE_CAP,
// so the optimizer removes the check.
[[nodiscard]] static SchemaHashSlot const& read_schema_slot(uint64_t probe) noexcept {
    return schema_cache.at(::fixy::Index<SCHEMA_CACHE_CAP>::check(probe & SCHEMA_CACHE_MASK)
                               .expect("a masked probe is below SCHEMA_CACHE_CAP"));
}

// Lends the slot of a probe to body in place, and gives the result of body.
// The cache is process-wide and each thread probes it at the same time: each
// field of a slot is an Atomic, and a thread writes the facts only after its
// claim of the state.
template <class Body>
static decltype(auto) with_schema_slot(uint64_t probe, Body&& body) noexcept {
    return schema_cache.with_element(::fixy::Index<SCHEMA_CACHE_CAP>::check(probe & SCHEMA_CACHE_MASK)
                                         .expect("a masked probe is below SCHEMA_CACHE_CAP"),
                                     static_cast<Body&&>(body));
}

// The first slot of the probe window of a key.  The hash of the key mixes
// each bit of the address into the low bits, and the mask takes them.  Each
// reader compares the key itself, and no integer of the address leaves the
// AddressKey.
[[nodiscard]] static uint64_t home_probe(::fixy::AddressKey const& key) noexcept {
    return key.hash() & SCHEMA_CACHE_MASK;
}

struct SchemaInfo {
    crucible::SchemaHash hash;
    bool is_mutable = false;
    bool is_foreach = false;
    // The arguments whose slots are data, with the structural scalars of
    // entry_slots.h taken out.
    DataArguments data_arguments{};
};

// The data arguments of a schema with the rows of kStructuralScalars of the
// schema taken out.  O(arguments * rows), once for each schema.
[[nodiscard]] static DataArguments without_structural_scalars(crucible::SchemaHash schema_hash,
                                                              DataArguments by_type) noexcept {
    DataArguments kept{};
    for (uint32_t position = 0; position < kMaxSchemaArguments; ++position) {
        for (const ArgumentPosition at : argument_position_at(position)) {
            if (by_type.role(position) == crucible::ScalarRole::DATA && !is_structural_scalar(schema_hash, at))
                kept = kept.with_data(at);
        }
    }
    return kept;
}

// The word of the flags of a slot: the facts of an operator, or FLAG_REFUSED
// for an operator with a refused name.
[[nodiscard]] static uint64_t flags_of(::fixy::Option<SchemaInfo> const& facts) noexcept {
    return facts.match(
        [](SchemaInfo const& info) noexcept {
            return (info.is_mutable ? FLAG_MUTABLE : 0) | (info.is_foreach ? FLAG_FOREACH : 0)
                 | (uint64_t{info.data_arguments.bits()} << FLAG_DATA_ARGUMENTS_SHIFT);
        },
        [] noexcept { return FLAG_REFUSED; });
}

// Keeps the facts of an operator, or its refusal, in the first empty slot of
// the window of its key.  The thread whose claim succeeds is the one writer of
// the slot.  Two threads that miss the same operator at one time can fill two
// slots, and each slot holds the same facts.  A window with no empty slot
// keeps nothing, and the next call of the operator misses again.
// O(SCHEMA_CACHE_PROBES).
static void keep_schema_facts(::fixy::AddressKey const& key, ::fixy::Option<SchemaInfo> const& facts) noexcept {
    const crucible::SchemaHash schema_hash = facts.match([](SchemaInfo const& info) noexcept { return info.hash; },
                                                         [] noexcept { return crucible::SchemaHash{}; });
    const uint64_t flags = flags_of(facts);
    const uint64_t idx = home_probe(key);
    for (uint32_t probe = 0; probe < SCHEMA_CACHE_PROBES; ++probe) {
        const bool is_claimed =
            with_schema_slot(idx + probe, [&key, schema_hash, flags](SchemaHashSlot& slot) noexcept {
                if (!slot.state.cas_acq_rel(SLOT_EMPTY, SLOT_CLAIMED).is_ok()) return false;
                slot.key.store_release(key);
                slot.hash.store_release(schema_hash);
                slot.flags.store_release(flags);
                slot.state.store_release(SLOT_READY);
                return true;
            });
        if (is_claimed) return;
    }
}

// The two parts of the name of an operator of PyTorch, as the dispatcher
// gives them: "namespace::name" and the overload, which can be empty.  The
// parts are outside data, so each one keeps the tag of its boundary.
using OperatorNamePart = ::fixy::Tagged<::fixy::TextView, ::fixy::tags::source::ABIBoundary>;

struct OperatorNameParts {
    OperatorNamePart base{};
    OperatorNamePart overload{};
};

// The reason of a refusal of the door of an outside name, for a report.
[[nodiscard]] static ::fixy::TextView refusal_text(crucible::vessel::OutsideNameRefusal refused) noexcept {
    switch (refused) {
        case crucible::vessel::OutsideNameRefusal::zero_hash:
            return "the schema hash of the name is zero";
        case crucible::vessel::OutsideNameRefusal::empty:
            return "the name has no character";
        case crucible::vessel::OutsideNameRefusal::too_long:
            return "the name is longer than SCHEMA_NAME_MAX characters";
        case crucible::vessel::OutsideNameRefusal::holds_zero:
            return "the name holds a zero byte";
        case crucible::vessel::OutsideNameRefusal::reserved:
            return "an operator of the generated table has the schema hash of the name";
        case crucible::vessel::OutsideNameRefusal::collision:
            return "the schema tables hold a different name of the schema hash";
        case crucible::vessel::OutsideNameRefusal::full:
            return "the schema table has no room for a new name";
        default:
            ::fixy::unreachable();
    }
}

// The first characters of a part of a name, for a report.
[[nodiscard]] static ::fixy::TextView shown_part(::fixy::TextView part) noexcept {
    constexpr std::size_t kShownCharacters = 64;
    return part.window(0, ::fixy::min(part.size(), kShownCharacters)).expect("the window is inside the part");
}

// Keeps the refusal of an operator in the schema cache, and reports it.  The
// cache keeps the refusal, so the report comes one time for each operator,
// and the fallback runs the door one time.  Cold: a refused name is rare.
CRUCIBLE_COLD static void refuse_schema_name(::fixy::AddressKey const& key, OperatorNameParts const& name,
                                             crucible::vessel::OutsideNameRefusal refused) noexcept {
    keep_schema_facts(key, ::fixy::none);
    const ::fixy::TextView base = name.base.value();
    const ::fixy::TextView overload = name.overload.value();
    const bool has_overload = overload.size() != 0;
    const std::size_t characters = base.size() + (has_overload ? 1 + overload.size() : 0);
    ::fixy::report(::fixy::Sink::Err,
                   "crucible: the fallback records no operation of the operator {}{}{} ({} characters), and the "
                   "operator runs eagerly: {}\n",
                   shown_part(base), has_overload ? ::fixy::TextView{"."} : ::fixy::TextView{}, shown_part(overload),
                   characters, refusal_text(refused));
}

// The facts of an operator that the cache does not hold, from the two parts
// of its name, the mutability of its schema and the data arguments that the
// types of its schema give.  A library or a Python module can define an
// operator with any name at run time, so the name is outside data.  The door
// of an outside name (register_outside_schema_name of vessel_api_typed.h)
// checks the name and registers it for the trace reader.  A refused name
// gives no facts: the operator runs eagerly, and the fallback records no
// operation of it.  The first empty slot of the window of the key keeps the
// facts or the refusal, so the door runs one time for each operator.  The
// helper is cold, and it copies no character of the name: the table copies
// the two parts.  Complexity: the length of the name, and O(log n) in the
// rows of the generated table.
CRUCIBLE_COLD static ::fixy::Option<SchemaInfo> record_schema_miss(crucible::Vigil& vigil,
                                                                   OperatorNameParts const& name, bool mutable_op,
                                                                   DataArguments data_by_type,
                                                                   ::fixy::AddressKey const& key) {
    // The full name "namespace::name.overload" in its two parts, and its
    // schema hash, the fold of the name, of the dot and of the overload.  The
    // door of the schema hash maps a fold of zero, so a name never gives the
    // sentinel of no schema (schema_hash_of_fold of entry_slots.h).
    const crucible::SchemaNameParts parts{::fixy::side_as<crucible::side::SchemaBaseName>(name.base.value()),
                                          ::fixy::side_as<crucible::side::SchemaOverload>(name.overload.value())};
    const uint64_t name_fold = fnv1a_text(parts.name());
    const uint64_t fold =
        parts.overload().size() == 0 ? name_fold : fnv1a_text(parts.overload(), fnv1a_text(".", name_fold));
    const crucible::SchemaHash schema_hash = schema_hash_of_fold(crucible::SchemaHash{fold}).value();

    // The tables take names only from a thread that holds a Vigil's producer
    // claim, which the caller checked.  The global table is sealed by now,
    // so the name goes to the late table, which the vessel library reads.
    // The parts keep the tag of their boundary.
    return crucible::vessel::register_outside_schema_name(vigil, schema_hash,
                                                          ::fixy::mint_tagged<::fixy::tags::source::ABIBoundary>(parts))
        .match(
            [&name, &key, schema_hash, mutable_op, data_by_type](::fixy::Unit) noexcept {
                // Half of what the phase derivation reads to name an
                // operation an optimizer operation.  The overload never
                // carries the infix, so the base name is the whole question.
                const SchemaInfo info{schema_hash, mutable_op, is_foreach_op_name(name.base.value()),
                                      without_structural_scalars(schema_hash, data_by_type)};
                keep_schema_facts(key, ::fixy::some(info));
                return ::fixy::Option<SchemaInfo>::some(info);
            },
            [&name, &key](crucible::vessel::OutsideNameRefusal refused) noexcept {
                refuse_schema_name(key, name, refused);
                return ::fixy::Option<SchemaInfo>{::fixy::none};
            });
}

// The arguments of a schema whose slots are data by their types: an argument
// of the type Scalar or float, an optional of one, or a list of one (the role
// of a scalar argument, entry_slots.h).  The unboxed kernels read the same
// role from the C++ types of the arguments (role_of_kind of
// record_kernel.h).  The types are of PyTorch, so the read is in an ABI
// region.  O(arguments), once for each schema.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[role-reads-argument]: the role reads the argument types of the schema of PyTorch")
[[nodiscard]] static DataArguments data_arguments_of(const c10::FunctionSchema& schema) {
    DataArguments data{};
    const auto& arguments = schema.arguments();
    for (size_t position = 0; position < arguments.size(); ++position) {
        c10::TypePtr type = arguments[position].real_type();
        if (const auto optional = type->cast<c10::OptionalType>()) type = optional->getElementType();
        if (const auto list = type->cast<c10::ListType>()) type = list->getElementType();
        const bool is_data = type->kind() == c10::TypeKind::NumberType || type->kind() == c10::TypeKind::FloatType;
        if (!is_data) continue;
        for (const ArgumentPosition at : argument_position_at(position))
            data = data.with_data(at);
    }
    return data;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The lookup stays a call, and GCC can inline the whole body into
// crucibleFallback, which adds about 1000 instructions there.  A cold helper
// for the slow path with the probe inline gave the fallback 156 instructions
// more than this call.  The slow path is the cold record_schema_miss.  The
// handle and the schema are of PyTorch, so the reads of them are in ABI
// regions.  An operator whose name the door of an outside name refused gives
// no facts (record_schema_miss).
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[lookup-takes-operator]: the lookup takes the operator handle and the schema of PyTorch")
[[nodiscard, gnu::noinline]] static ::fixy::Option<SchemaInfo>
get_schema_info(crucible::Vigil& vigil, const c10::OperatorHandle& op, const c10::FunctionSchema& schema) {
    // The address of the operator name is the cache key.
    const c10::OperatorName& name = op.operator_name();
    const ::fixy::AddressKey key = operator_key_of(name);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    const uint64_t idx = home_probe(key);
    for (uint32_t probe = 0; probe < SCHEMA_CACHE_PROBES; ++probe) {
        SchemaHashSlot const& slot = read_schema_slot(idx + probe);
        const uint64_t state = slot.state.load_acquire();
        // The compare reads the whole key of the slot, not only its index.
        // Two operators whose keys give one index take two slots of the
        // window, and neither one reads the facts of the other.  A retired
        // slot of this key is not ready, so the lookup passes it.
        if (state == SLOT_READY && slot.key.load_acquire() == key) [[likely]] {
            const uint64_t flags = slot.flags.load_acquire();
            if ((flags & FLAG_REFUSED) != 0) [[unlikely]]
                return ::fixy::none;
            return ::fixy::some(
                SchemaInfo{slot.hash.load_acquire(), (flags & FLAG_MUTABLE) != 0, (flags & FLAG_FOREACH) != 0,
                           DataArguments::from_bits(static_cast<uint32_t>(flags >> FLAG_DATA_ARGUMENTS_SHIFT))});
        }
        if (state == SLOT_EMPTY) break;
    }

    // Cache miss.  PyTorch gives the two parts of the name in std::string
    // objects.  Authoritative mutability from schema alias annotations.
    // Catches both in-place ops (add_.Tensor: self(a!)) and out= variants
    // (add.out: out(a!)). FunctionSchema::is_mutable() checks if any
    // argument has AliasInfo with isWrite() == true.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[pytorch-operator-name]: PyTorch gives the operator name in two std::string parts")
    const OperatorNamePart base_name = ::fixy::mint_tagged<::fixy::tags::source::ABIBoundary>(
        ::fixy::mint_foreign_text(name.name.data(), ::fixy::ElementCount{name.name.size()}));
    const OperatorNamePart overload = ::fixy::mint_tagged<::fixy::tags::source::ABIBoundary>(
        ::fixy::mint_foreign_text(name.overload_name.data(), ::fixy::ElementCount{name.overload_name.size()}));
    const bool mutable_op = schema.is_mutable();
    const DataArguments data_by_type = data_arguments_of(schema);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return record_schema_miss(vigil, OperatorNameParts{.base = base_name, .overload = overload}, mutable_op,
                              data_by_type, key);
}

// Retires each ready slot of the key, so no lookup reads its facts again.
// O(SCHEMA_CACHE_PROBES).
//
// A writer claims the first empty slot of the window, and no slot turns
// empty again.  So each slot of the key comes before the first empty slot of
// its window, and the walk stops there.  The walk reads the key of a slot
// only when the slot is ready, so it reads no key that a writer writes.  A
// writer that fills a slot of this key at the same time runs the operator
// while the dispatcher removes its schema, which PyTorch does not permit.
static void retire_schema_slots(::fixy::AddressKey const& key) noexcept {
    const uint64_t idx = home_probe(key);
    for (uint32_t probe = 0; probe < SCHEMA_CACHE_PROBES; ++probe) {
        SchemaHashSlot const& slot = read_schema_slot(idx + probe);
        const uint64_t state = slot.state.load_acquire();
        if (state == SLOT_EMPTY) break;
        if (state == SLOT_READY && slot.key.load_acquire() == key) {
            with_schema_slot(idx + probe,
                             [](SchemaHashSlot& held) noexcept { held.state.store_release(SLOT_RETIRED); });
        }
    }
}

// Ends each fact of the operator with a key: the slots of its schema, and each plan.
static void note_ended_operator(::fixy::AddressKey const& key) noexcept {
    retire_schema_slots(key);
    static_cast<void>(crucible::vessel::ended_operators.fetch_add_acq_rel(1));
}

// The dispatcher calls onOperatorDeregistered when the last definition of an
// operator goes, before it removes the schema and before it can free the
// entry.  The listener retires the slots of the operator, so a later schema
// at the address of the same operator name gets its facts computed again.  It
// also ends each plan (ended_operators).
// The dispatcher holds its lock during each call, so the calls of the
// listener run one at a time.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[dispatcher-pytorch-calls]: the dispatcher of PyTorch calls a listener through its virtual functions")
class SchemaCacheListener final : public c10::OpRegistrationListener {
public:
    void onOperatorRegistered(const c10::OperatorHandle&) override {}
    void onOperatorDeregistered(const c10::OperatorHandle& op) override {
        note_ended_operator(operator_key_of(op.operator_name()));
    }
};

// The handle keeps the listener in the dispatcher until this library unloads.
// The dispatcher exists before the first static object of this library, so
// it outlives the handle.
const c10::RegistrationHandleRAII schema_cache_listener =
    c10::Dispatcher::singleton().addRegistrationListener(std::make_unique<SchemaCacheListener>());
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// Stack extraction: pull TensorMeta + ScalarArgs from IValue stack
//
// Returns the OpRecordCounts (how many input metas were written).
// Output metas are appended AFTER redispatch (need actual results).
// =====================================================================

// The slots of the records of one operation of the fallback, the inputs and
// then the outputs: the ViewMut of the window of a foreign frame of the record
// stack of the Vigil, or of the list of the cold path.  Each caller erases the
// brand of its window, so the record is one instance for the two paths.  A
// slot of a frame holds the record of an earlier operation until the
// extraction writes it, and each reader reads only the slots that the
// extraction wrote.  nest is the open nest of the operation, for a tensor that
// finds no slot (record_without_seat of record_kernel.h).
template <class Brand>
struct MetaSlots final {
    ::fixy::ViewMut<crucible::TensorMeta, Brand, MAX_INLINE_METAS> slots;
    ::fixy::Ref<crucible::VigilOpNest const> nest;
};

// The slots of a window for the operation of a nest, with the brand of the window erased.
template <class Brand>
[[nodiscard]] static MetaSlots<::foundation::brand::DefaultBrand>
slots_for(::fixy::ViewMut<crucible::TensorMeta, Brand, MAX_INLINE_METAS>&& window,
          crucible::VigilOpNest const& nest) noexcept {
    return {.slots = ::fixy::erase_brand(std::move(window)), .nest = ::fixy::erase_brand(::fixy::to(nest))};
}

// The slots of the cold path, on the stack of its call.
using InlineMetas = ::foundation::core::WindowStack<crucible::TensorMeta, MAX_INLINE_METAS>;

// Lends the slot at position to body in place, and gives the result of body.
// Each caller tests the position against MAX_INLINE_METAS first, so the
// optimizer removes the check.
template <class Brand, class Body>
static decltype(auto) with_inline_slot(MetaSlots<Brand>& metas, uint32_t position, Body&& body) noexcept {
    return crucible::vessel::with_frame_slot(
        metas.slots,
        ::fixy::Index<MAX_INLINE_METAS>::check(position).expect("a count below MAX_INLINE_METAS names a slot"),
        static_cast<Body&&>(body));
}

// The first count records of the slots.  The extraction keeps each count at
// most MAX_INLINE_METAS.
template <class Brand>
[[nodiscard]] static ::fixy::View<const crucible::TensorMeta> first_records(MetaSlots<Brand> const& metas,
                                                                            uint32_t count) noexcept {
    return ::fixy::View<const crucible::TensorMeta>{metas.slots.view()}.window(0, count).expect(
        "the extraction keeps each count at most MAX_INLINE_METAS");
}

struct ExtractionResult {
    // The counts of the records in the slots, and the tensors past the ports of an op.
    RecordSeats<MAX_INLINE_METAS, true> seats;
    ScalarArgs<true> scalars;
    // refused when fill_meta refuses a tensor: its rank or an extent is past the
    // bound of a meta, or an enumeration names no crucible enumerator.  The
    // fallback then records nothing.  wide when the run of the operation holds
    // the records.
    TensorDescription description = TensorDescription::described;

    // Writes the meta of a tensor into the slot at position.
    template <class Brand, DescribedTensor Tensor>
    void describe_at(uint32_t position, Tensor const& tensor, MetaSlots<Brand>& metas) noexcept {
        if (!with_inline_slot(metas, position,
                              [&tensor](crucible::TensorMeta& slot) noexcept { return fill_meta(slot, tensor); })) {
            description = TensorDescription::refused;
        }
    }

    // Records a tensor that finds no slot, as the unboxed path does
    // (Recording::add_without_seat).
    template <class Brand, DescribedTensor Tensor>
    CRUCIBLE_NOINLINE void add_without_seat(crucible::RecordSide side, Tensor const& tensor,
                                            MetaSlots<Brand> const& metas) noexcept {
        crucible::TensorMeta meta{};
        if (!fill_meta(meta, tensor)) {
            description = TensorDescription::refused;
            return;
        }
        record_without_seat(*metas.nest, seats, metas.slots.view(), side, meta, description);
    }

    // One defined input tensor.
    template <class Brand, DescribedTensor Tensor>
    void add_input(Tensor const& tensor, MetaSlots<Brand>& metas) {
        seats.seat_input(
            [this, &tensor, &metas](uint32_t position) noexcept { describe_at(position, tensor, metas); },
            [this, &tensor, &metas] noexcept { add_without_seat(crucible::RecordSide::input, tensor, metas); });
    }

    // The tensor argument at position: an input, with the value of a wrapped
    // number in a slot, or an absent slot.
    template <class Brand, DescribedTensor Tensor>
    void add_tensor(Tensor const& tensor, uint32_t position, MetaSlots<Brand>& metas) {
        if (!is_defined(tensor)) return push_absent(scalars, position);
        add_input(tensor, metas);
        if (is_wrapped_number(tensor)) [[unlikely]]
            push_wrapped_number(scalars, description, tensor);
    }

    // One element of a list of tensors: an input, or an absent slot at its
    // place.
    template <class Brand, DescribedTensor Tensor>
    void add_element(Tensor const& tensor, uint32_t position, uint32_t index, MetaSlots<Brand>& metas) {
        if (is_defined(tensor))
            add_input(tensor, metas);
        else
            push_absent(scalars, position, index);
    }

    // A list of tensors or of optional tensors.
    template <class List, class Brand>
    void add_tensors(List&& list, uint32_t position, MetaSlots<Brand>& metas) {
        push_list(scalars, list, [this, position, &metas](const auto& element, uint32_t index) {
            add_element(tensor_of(element), position, index, metas);
        });
    }

    // A list of integers, and a list of doubles.
    template <class List>
    void add_integers(List&& list, crucible::ScalarRole role) {
        push_list(scalars, list,
                  [this, role](int64_t element, uint32_t) { scalars.push(element, crucible::ScalarType2::INT, role); });
    }
    template <class List>
    void add_doubles(List&& list, crucible::ScalarRole role) {
        push_list(scalars, list, [this, role](double element, uint32_t) {
            scalars.push(::fixy::bit_cast<int64_t>(element), crucible::ScalarType2::FLOAT, role);
        });
    }

    // One output tensor.  An undefined one gives no record.
    template <class Brand, DescribedTensor Tensor>
    void add_output(Tensor const& tensor, MetaSlots<Brand>& metas) {
        if (!is_defined(tensor)) return;
        seats.seat_result(
            [this, &tensor, &metas](uint32_t position) noexcept { describe_at(position, tensor, metas); },
            [this, &tensor, &metas] noexcept { add_without_seat(crucible::RecordSide::output, tensor, metas); });
    }

    template <class List, class Brand>
    void add_outputs(List&& list, MetaSlots<Brand>& metas) {
        for (auto&& element : list)
            add_output(tensor_of(element), metas);
    }

    // A result that is one number, such as the value of _local_scalar_dense:
    // a meta of rank zero, as on the unboxed path (record_scalar_result).
    template <class Brand>
    void add_scalar_output(NumberKind kind, MetaSlots<Brand>& metas) noexcept {
        for (const crucible::ScalarType dtype : result_type_of(kind)) {
            seats.seat_result(
                [dtype, &metas](uint32_t position) noexcept {
                    with_inline_slot(metas, position, [dtype](crucible::TensorMeta& slot) noexcept {
                        slot = scalar_result_meta(dtype);
                    });
                },
                [this, dtype, &metas] noexcept {
                    record_without_seat(*metas.nest, seats, metas.slots.view(), crucible::RecordSide::output,
                                        scalar_result_meta(dtype), description);
                });
        }
    }
};

// What the modes of the thread and the operator tell of one op, which the
// flags of its entry hold.  An ABI region reads them from PyTorch.
struct OpModes {
    crucible::TrainingPhase phase{};
    bool is_inference_mode = false;
    bool is_grad_enabled = false;
    bool is_mutable = false;
    // The op runs under a torch function or a torch dispatch mode, or on a
    // subclass of a tensor.
    bool has_torch_function = false;
};

// The five bits of per-op context of an entry: the phase, then the inference
// mode, the gradient mode, the mutation and the torch function.
[[nodiscard]] static crucible::OpFlags op_flags_of(OpModes modes) noexcept {
    crucible::OpFlags flags = crucible::OpFlags{}.with_phase(modes.phase);
    if (modes.is_inference_mode) flags = flags.with_inference_mode();
    if (modes.is_grad_enabled) flags = flags.with_grad_enabled();
    if (modes.is_mutable) flags = flags.with_mutable();
    if (modes.has_torch_function) flags = flags.with_torch_function();
    return flags;
}

// The trace entry of one op of the boxed fallback, from its schema hash, its
// flags, its extraction and the records of its inputs.  The flags go in
// before the scalar slots, because the slots write the tag of slot 4 into
// op_flags.  The guard word reads the scalar slots and the counts.  Linear in
// the inputs and the scalars.
template <class Brand>
[[nodiscard]] static crucible::TraceRing::Entry
boxed_entry_of(crucible::SchemaHash schema_hash, crucible::OpFlags flags, ExtractionResult const& extracted,
               MetaSlots<Brand> const& metas, crucible::OpDepth depth, crucible::EntryMarks marks) noexcept {
    crucible::TraceRing::Entry built{};
    built.schema_hash = schema_hash;
    const crucible::OpRecordCounts counts = extracted.seats.counts();
    built.num_inputs = counts.inputs;
    built.num_outputs = counts.outputs;
    built.op_flags = flags;
    crucible::vessel::write_scalar_slots(built, extracted.scalars, extracted.seats.overflow());
    built.shape_hash =
        compute_shape_hash(first_records(metas, counts.inputs), built, depth, marks, extracted.scalars.lists);
    return built;
}

// The entry of an operation whose slots do not hold each of its records: none for a
// refused one, and the one of append_wide_entry for a wide one.
CRUCIBLE_COLD static void append_rare_boxed_entry(ExtractionResult const& extracted, crucible::SchemaHash schema_hash,
                                                  crucible::OpFlags flags, crucible::VigilOpNest const& nest,
                                                  crucible::ScopeHash scope_hash) noexcept {
    if (extracted.description == TensorDescription::wide)
        crucible::vessel::append_wide_entry(schema_hash, flags, extracted.scalars, extracted.seats.overflow(), nest,
                                            scope_hash);
}

// Gives the operation to the Vigil, as append_built_entry_ of record_dispatch.h
// does: its tail just before its dispatch, and the read of the eager word after
// it, when the operation enters a region.  A usual operation has no tail.
CRUCIBLE_INLINE static void dispatch_boxed_op(crucible::VigilOpNest const& nest, ExtractionResult const& extracted,
                                              crucible::ValidatedOp const& certified, crucible::ScopeHash scope_hash) {
    if (crucible::vessel::gives_tail(extracted.scalars, extracted.seats.overflow())) [[unlikely]]
        crucible::vessel::give_scalar_tail(nest.record_stack(), extracted.scalars, extracted.seats.overflow());
    const crucible::DispatchResult result = crucible::Vigil::dispatch_nested_op(nest, certified, scope_hash);
    if (result.enters_region()) [[unlikely]]
        crucible::vessel::observe_eager_numerics(*nest.vigil(), nest.context());
}

// The readers of the boxed stack of PyTorch, in an ABI region.  Each one asks a
// boxed value for its tag, and gives the value to the code that records it.
// The readers of record_kernel.h read a tensor, a number, a text and a device,
// so record_argument there pushes the same slots for the same value.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[extraction-reads-boxed]: the extraction reads the boxed stack of an operator of PyTorch")
[[nodiscard]] static size_t depth_of(torch::jit::Stack const& stack) noexcept { return stack.size(); }

[[nodiscard]] static c10::IValue const& value_at(torch::jit::Stack const& stack, size_t place) noexcept {
    return stack[place];
}

// The kind of a boxed value that no slot can hold.
[[nodiscard]] static OpaqueKind opaque_kind_of(c10::IValue const& value) noexcept {
    if (value.isGenerator()) return OpaqueKind::generator;
    if (value.isStorage()) return OpaqueKind::storage;
    return value.isStream() ? OpaqueKind::stream : OpaqueKind::other;
}

// Pushes the slot of a boxed value that is no tensor, no list and not None
// (the slots of an argument with no plain value, entry_slots.h).  Each tag
// gives a slot, so also a value of a kind that this file does not name.  An
// integer past the range of int64_t has a tag of its own, which isScalar does
// not name.
static void push_boxed_value(ScalarArgs<true>& scalars, c10::IValue const& value, crucible::ScalarRole role) {
    if (value.isScalar() || value.isUnsigned()) [[likely]] {
        return with_number(value.toScalar(),
                           [&scalars, role](Number number) { return push_number(scalars, number, role); });
    }
    if (value.isString()) return push_text(scalars, text_of(value.toStringView()));
    if (value.isDevice()) return scalars.push(slot_of_device(value.toDevice()), crucible::ScalarType2::INT, role);
    return push_opaque(scalars, opaque_seed(opaque_kind_of(value)));
}

// Records the argument at a position of the schema.  An absent optional boxes
// into None, whatever its payload.  A Scalar[] argument boxes into a list of
// numbers, a bool[n] into a list of bools, and a SymInt[] with a symbolic
// element into a list of its elements, and each element contributes as an
// argument of its own does.
template <class Brand>
static void record_boxed_argument(ExtractionResult& extracted, MetaSlots<Brand>& metas, c10::IValue const& value,
                                  uint32_t position, crucible::ScalarRole role) {
    if (value.isTensor()) return extracted.add_tensor(value.toTensor(), position, metas);
    if (value.isTensorList()) return extracted.add_tensors(value.toTensorList(), position, metas);
    if (value.isOptionalTensorList()) return extracted.add_tensors(value.toOptionalTensorList(), position, metas);
    if (value.isNone()) return push_absent(extracted.scalars, position);
    if (value.isIntList()) return extracted.add_integers(value.toIntList(), role);
    if (value.isDoubleList()) return extracted.add_doubles(value.toDoubleList(), role);
    if (value.isList()) {
        return push_list(extracted.scalars, value.toList(), [&extracted, role](c10::IValue const& element, uint32_t) {
            return push_boxed_value(extracted.scalars, element, role);
        });
    }
    return push_boxed_value(extracted.scalars, value, role);
}

// Records one result.  A result that is neither a tensor, a list of tensors nor
// a number gives no record, as on the unboxed path (record_result).
template <class Brand>
static void record_boxed_result(ExtractionResult& extracted, MetaSlots<Brand>& metas, c10::IValue const& value) {
    if (value.isTensor()) return extracted.add_output(value.toTensor(), metas);
    if (value.isTensorList()) return extracted.add_outputs(value.toTensorList(), metas);
    if (value.isScalar() || value.isUnsigned()) {
        return with_number(value.toScalar(), [&extracted, &metas](Number number) {
            return extracted.add_scalar_output(number.kind, metas);
        });
    }
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Records the arguments of an operation, which the stack holds from args_begin
// on.  The role of each slot of an argument comes from its type in the schema,
// and not from the tag of its boxed value: an int and a Scalar that holds an
// integer box into the same tag.
template <class Stack, class Brand>
[[nodiscard]] static ExtractionResult extract_inputs(Stack const& stack, size_t args_begin, size_t num_args,
                                                     DataArguments data_arguments, MetaSlots<Brand>& metas) {
    ExtractionResult extracted{};
    for (size_t place = 0; place < num_args; ++place) {
        record_boxed_argument(extracted, metas, value_at(stack, args_begin + place),
                              ::fixy::narrow<uint32_t>(place).expect("a schema has fewer arguments"),
                              data_arguments.role(place));
    }
    return extracted;
}

// Records the results of an operation, which are the last values of the stack.
template <class Stack, class Brand>
static void extract_outputs(Stack const& stack, size_t num_returns, MetaSlots<Brand>& metas,
                            ExtractionResult& extracted) {
    const size_t depth = depth_of(stack);
    if (depth < num_returns) return;
    for (size_t place = depth - num_returns; place < depth; ++place)
        record_boxed_result(extracted, metas, value_at(stack, place));
}

// =====================================================================
// The fallback
//
// The redispatch goes to the keys after the recorder, kAfterCrucibleKeyset
// of record_kernel.h, as for the unboxed kernels.  The three functions below
// take the operator handle, the boxed stack and the TLS state of PyTorch, so
// they are in an ABI region.
// =====================================================================

// Records one operation in the slots, runs it, and gives it to the Vigil.
// The slots hold the inputs from the extraction until the dispatch to the
// Vigil, and an operation that the redispatch runs can record other
// operations in between.  So each caller gives slots that no such operation
// writes: a frame of the record stack of the Vigil, or a list on the stack of
// the cold path.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[boxed-fallback-takes]: the boxed fallback takes the operator handle and the stack of PyTorch")
template <class Brand>
static void record_boxed_op(const c10::OperatorHandle& op, c10::DispatchKeySet dispatch_keys, torch::jit::Stack& stack,
                            c10::CrucibleState& state, crucible::VigilOpNest const& nest, MetaSlots<Brand> metas) {
    crucible::Vigil& vigil = *nest.vigil();
    const auto& schema = op.schema();
    // Runs the operation at the keys after the recorder, and records nothing.
    const auto run_unrecorded = [&op, dispatch_keys, &stack] {
        op.redispatchBoxed(dispatch_keys & kAfterCrucibleKeyset, &stack);
    };

    // -- Extract input tensor metadata + scalars ----------------------
    const auto num_args = schema.arguments().size();
    // Guard: schema.arguments().size() > stack.size() should never happen
    // with a well-formed dispatcher, but protect against underflow (UB).
    if (num_args > stack.size()) [[unlikely]] {
        run_unrecorded();
        return;
    }
    const auto args_begin = stack.size() - num_args;

    // -- Compute hashes, mutability and the data arguments -------------
    // An operator with a refused name runs eagerly, and the fallback records
    // nothing, as for a tensor that fill_meta refuses below.
    CRUCIBLE_LET_ELSE(facts, get_schema_info(vigil, op, schema), run_unrecorded());
    const auto [schema_hash, is_mutable, is_foreach, data_arguments] = facts;

    ExtractionResult extracted = extract_inputs(stack, args_begin, num_args, data_arguments, metas);

    // -- Execute eagerly (Tier 1: always redispatch) ------------------
    op.redispatchBoxed(dispatch_keys & kAfterCrucibleKeyset, &stack);

    // -- Extract output tensor metadata -------------------------------
    extract_outputs(stack, schema.returns().size(), metas, extracted);

    // -- Build TraceRing::Entry ---------------------------------------
    //
    // The flags of the op: five fields of per-op context (op_flags_of).
    const crucible::OpFlags flags =
        op_flags_of(OpModes{.phase = training_phase_now(is_foreach),
                            .is_inference_mode = c10::InferenceMode::is_enabled(),
                            .is_grad_enabled = c10::GradMode::is_enabled(),
                            .is_mutable = is_mutable,
                            .has_torch_function = dispatch_keys.has(c10::DispatchKey::Python)});

    // -- Scope hash from TLS (set by Python module hooks) -------------
    const auto scope_hash = crucible::ScopeHash{state.scope_hash()};

    // A tensor that fill_meta refuses has no meta, so the operation stays out
    // of the ring.  It already ran eagerly above.  The slots do not hold each
    // record of a wide operation, so it has an entry of its own.
    if (extracted.description != TensorDescription::described) [[unlikely]]
        return append_rare_boxed_entry(extracted, schema_hash, flags, nest, scope_hash);

    // The marks of the front end go to the first op that reaches the Vigil
    // after them.  The ops that the redispatch ran reached the Vigil before
    // this op, so the take comes after the redispatch.  An op of an iteration
    // that the recording leaves out gets no marks and no entry.
    CRUCIBLE_LET_ELSE(marks, vigil.take_entry_marks(nest.context()));

    // The entry is built in the storage of its seal, so no code writes it
    // after the checks of the ladder.  The records of the inputs hold the
    // inputs as they were before the redispatch, and no operation of the
    // redispatch wrote them.
    const crucible::TraceRing::SealedEntry entry{
        ::fixy::build_sealed,
        [&]() noexcept { return boxed_entry_of(schema_hash, flags, extracted, metas, nest.depth(), marks); }};

    // -- Dispatch to Vigil --------------------------------------------
    //
    // COMPILED path: checks guards (~2ns), ignores metas.
    // RECORDING path: appends to ring + MetaLog (~15ns), uses metas.
    //
    // The trust ladder.  Every field of the Entry was read out of the
    // ATen stack and the live c10 query surface, which is a foreign
    // runtime, so the Entry starts at the first tag and reaches a
    // recording entry point only by passing the same checks the C ABI
    // thunks pass.  The operation already ran eagerly above, so a
    // rejected Entry costs the trace this operation and costs the caller
    // nothing.
    //
    // dispatch_nested_op takes the open nest of the operation, whose door
    // checked the thread before the extraction.  The ladder takes the one
    // writer of the records by move, so no code writes them after the mint.
    // The extraction keeps each count at most MAX_INLINE_METAS.
    crucible::vessel::validate_ffi_op(
        crucible::mint_ffi_entry(entry),
        ::foundation::core::take_prefix_up_to(std::move(metas.slots), extracted.seats.counts().total()))
        .match([&] [[gnu::always_inline]] (
                   crucible::ValidatedOp certified) { dispatch_boxed_op(nest, extracted, certified, scope_hash); },
               [] noexcept {});
}

// Records one operation through a list on the stack of this call.  The
// fallback takes this path only when the record stack of the Vigil has fewer
// free slots than MAX_INLINE_METAS, which a deep nest of boxed operations
// needs.  The records are the records of the frame path, and the list costs a
// fill of each of its slots.  The list is in this function, so the frame of
// crucibleFallback holds no list.  The op can raise, and its arm captures the
// stack of PyTorch and the Vigil, so the list lends its run through its
// foreign door, which an unwind ends too.  A new list holds no window, so the
// window of MAX_INLINE_METAS fits.
CRUCIBLE_COLD static void record_boxed_op_on_stack(const c10::OperatorHandle& op, c10::DispatchKeySet dispatch_keys,
                                                   torch::jit::Stack& stack, c10::CrucibleState& state,
                                                   crucible::VigilOpNest const& nest) {
    InlineMetas slots{};
    slots.with_foreign_window<MAX_INLINE_METAS>(
        [&](auto window) {
            record_boxed_op(op, dispatch_keys, stack, state, nest, slots_for(std::move(window), nest));
        },
        [] { ::fixy::unreachable(); });
}

void crucibleFallback(const c10::OperatorHandle& op, c10::DispatchKeySet dispatch_keys, torch::jit::Stack* stack) {
    auto& state = c10::CrucibleState::get_tls_state();

    // -- Fast path: INACTIVE -- pure passthrough, zero work -----------
    if (state.mode() == c10::CrucibleMode::INACTIVE) [[likely]] {
        op.redispatchBoxed(dispatch_keys & kAfterCrucibleKeyset, stack);
        return;
    }
    // The set entry refuses a value that names no mode, and the code of
    // PyTorch sets only an enumerator, so each other value is a defect.  The
    // check comes after the fast path, so the passthrough pays nothing for it.
    CRUCIBLE_FATAL_INVARIANT(is_named_mode(std::to_underlying(state.mode())));

    // -- Get Vigil from TLS context -----------------------------------
    //
    // The context of the TLS state holds the handle of the Vigil of the
    // thread, as crucible_dispatch_set_tls_context stored it.  The table of
    // the handles gives the Vigil only to the thread that holds the handle
    // (with_recorder of vigil_slots.h).  A context of no handle, a handle
    // of an ended Vigil, and a handle that another thread holds give no
    // Vigil, and the op runs eagerly.
    //
    // -- Foreign thread: execute, do not record -----------------------
    //
    // The ring behind Vigil is single-producer and the recorded op order is
    // the trace's identity: it fixes the region content hash, the memory
    // plan and the replay order.  Two threads appending to it produce a
    // torn ring, and two threads appending to any ring produce an op order
    // that depends on how they interleaved, which is a different trace on
    // every run.
    //
    // The autograd engine of this runtime runs a backward pass on a worker
    // thread of its own, one per device.  GraphTask captures the caller's
    // at::ThreadLocalState and the worker restores it before each node, and
    // c10::impl::LocalDispatchKeySet is a member of that state.  So the
    // Crucible key travels to the worker thread and this handler fires
    // there, for every backward op of a model on an accelerator.
    //
    // Whether c10::CrucibleState travels the same way is a property of the
    // fork this file builds against.  If it does not, the worker reads
    // INACTIVE and returns at the mode branch above, and this branch is
    // never reached.  If it does, this branch is what keeps the worker off
    // the ring.  Either way the outcome below is the one that holds.
    //
    // A foreign thread executes its op eagerly and leaves the ring alone.
    // The trace is then short by the ops of that thread, which is a trace
    // that is incomplete and reproducible.  Recording them would make it
    // complete and irreproducible, and the pipeline behind it — content
    // addressing, the memory plan, bit-exact replay — is built on the
    // reproducibility rather than on the completeness.
    //
    // A recording session closes that window upstream instead of widening
    // this door.  CrucibleNative holds the autograd engine on the thread
    // that calls backward() for every window, the replayed ones included,
    // so the backward pass has one producer and arrives here on that
    // thread.  A replayed dispatch records nothing but it advances the
    // replay cursor, so a window turned away here leaves the cursor
    // standing still until the next op fails its guard.  Refer to
    // the serialisation note in vessel/torch/crucible_native.py.  This
    // branch then carries the sessions that do not arm that guard, and any
    // thread the engine still owns outside a backward pass.
    //
    // The table refuses a thread that does not hold the handle, with no read
    // of the Vigil.  That refusal is this branch, the second body below.
    //
    // The thread holds the handle, so it holds the producer role of the
    // Vigil, and the door of the nest confirms its claim.  The nest gives the
    // record stack of the Vigil and the dispatch to it.
    //
    // The nest holds the depth of the operation until the operation returns
    // or unwinds, as in the unboxed kernels of record_kernel.h.  Each
    // operation that the redispatch runs gets a depth one more.  When the
    // operation raises, or record_boxed_op refuses it, the close of the nest
    // gives the opaque op in its place (Vigil::with_foreign_op_nest).
    //
    // The frame holds MAX_INLINE_METAS slots from the extraction of the
    // inputs to the dispatch.  An operation that the redispatch runs opens
    // its frame past these slots, and its frame closes before the redispatch
    // returns.  An unwind of a PyTorch error closes the frame too.  The arm
    // runs the operator, which can raise, and it captures the stack of
    // PyTorch and the Vigil, so the frame is a foreign frame.
    crucible::vessel::with_recorder(
        crucible::vessel::ThreadOfOp{.recording = crucible::vessel::ThreadRecording::on,
                                     .handle = crucible::vessel::handle_of_tls(state)},
        [&] [[gnu::always_inline]] (crucible::VigilRecorder & recorder) {
            recorder.with_foreign_op_nest([&] [[gnu::always_inline]] (crucible::VigilOpNest const& nest) {
                nest.record_stack().with_foreign_frame<MAX_INLINE_METAS>(
                    [&](auto slots) {
                        record_boxed_op(op, dispatch_keys, *stack, state, nest, slots_for(std::move(slots), nest));
                    },
                    [&] { record_boxed_op_on_stack(op, dispatch_keys, *stack, state, nest); });
            });
        },
        [&] { op.redispatchBoxed(dispatch_keys & kAfterCrucibleKeyset, stack); });
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// Registration
//
// One line: catches every op in every namespace.  Fires on dlopen.  The
// blocks are the registration macro of PyTorch, so they are in an ABI region.
// =====================================================================

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[blocks-pytorch-register]: the blocks of PyTorch register the fallback and the passthrough kernels")
TORCH_LIBRARY_IMPL(_, Crucible, m) { m.fallback(torch::CppFunction::makeFromBoxedFunction<&crucibleFallback>()); }

// Profiler ops: passthrough (do not record).
// These are injected by PyTorch's profiling infrastructure and would
// pollute the trace with zero-tensor ops that break iteration detection.
// A fallthrough covers one overload, so each overload of the namespace has
// its own line.  The record_function scope of an optimizer step calls
// _record_function_exit._RecordFunction.  test_profiler_ops.py asks the
// dispatcher for each overload of the namespace, so an overload that PyTorch
// adds later fails that test until it has a line here.
TORCH_LIBRARY_IMPL(profiler, Crucible, m) {
    m.impl("_record_function_enter", torch::CppFunction::makeFallthrough());
    m.impl("_record_function_enter_new", torch::CppFunction::makeFallthrough());
    m.impl("_record_function_exit", torch::CppFunction::makeFallthrough());
    m.impl("_record_function_exit._RecordFunction", torch::CppFunction::makeFallthrough());
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// Tracing completeness notes
//
// What IS captured by DispatchKey::Crucible fallback:
//   [x] Forward pass ATen ops (mm, conv2d, relu, etc.)
//   [~] Backward/autograd decomposed ops (mm, addmm, threshold_backward, etc.)
//       The autograd engine decomposes backward into native ATen ops that
//       all go through the dispatcher. DispatchKey::Crucible is above
//       AutogradCPU/AutogradCUDA in the priority table, so this handler
//       fires on them.
//
//       Whether they are RECORDED depends on which thread runs them, and
//       that is a property of the device rather than of the op:
//
//         - A backward pass over CPU tensors runs on the thread that called
//           backward(), because that thread serves the engine's CPU ready
//           queue itself. It is the recording thread, so these ops are
//           recorded.
//         - A backward pass over accelerator tensors runs on the engine's
//           per-device worker thread by default. GraphTask carries the
//           caller's at::ThreadLocalState to it, and LocalDispatchKeySet is
//           part of that state, so the Crucible key arrives and this
//           handler fires — on a thread that is not the recording thread.
//
//       Closing that gap is not a matter of admitting the worker thread to
//       the ring. Two threads have no defined emission order, so a trace
//       that contains both is a different trace on every run. It needs a
//       recording path that gives the backward window its own single
//       producer, and a recording session now arranges one: it holds the
//       engine on the thread that calls backward(), for every window the
//       Vigil sees rather than for the recorded ones alone.
//       Engine::ready_queue sends every node to the graph task's CPU ready
//       queue when multithreading is off, and the calling thread drives
//       that queue, so one thread produces the whole window. Refer to the
//       serialisation note in vessel/torch/crucible_native.py.
//
//       Measured on cuda:0 over 12 iterations of the MiniGPT in
//       examples/record_cuda.py, against a CPU control. Without the guard
//       the recorded region held 285 ops and 51 distinct schemas, and the
//       control recorded 7 backward schemas the accelerator arm did not.
//       With it the region holds 801 ops and 65 schemas and the count of
//       missing backward schemas is 0. A shape with the token table on the
//       host, which runs its backward pass on two threads at once by
//       default, reaches 898 ops and 0 missing backward schemas. Both
//       shapes replay that region from iteration 2 to iteration 11 with no
//       divergence, which is what says the region holds a whole period and
//       nothing else.
//
//       Holding the engine for the recorded windows alone is not enough,
//       and the measurement says so. A replayed dispatch records nothing,
//       but it advances the replay cursor one op at a time. With the guard
//       lifted under replay, the engine-driven window arrived on a worker
//       thread and reached no cursor, so the cursor stood still at index
//       286 of the 801-op region, holding aten::zero_ from that window,
//       while the op that arrived next was
//       aten::_foreach_mul_.Scalar from the optimizer. That is a schema
//       mismatch, the hard divergence tier. Over 12 iterations it cost 3
//       divergences on each accelerator shape and left the Vigil recording
//       rather than compiled. The published region was the whole 801 ops
//       either way. What was short was the stream that replayed it.
//
//       A session that does not arm that guard keeps the old behavior: the
//       recorded trace is forward plus optimizer, with the backward window
//       absent from it. That window is a gap in the trace, not a corruption
//       of it, because the op order that is recorded is still exactly the
//       order one thread produced.
//   [x] Optimizer ops (SGD: add_, mul_, addcdiv_; Adam: mul_, add_, etc.)
//       optimizer.step() wraps ops in torch.no_grad(), but ops still dispatch
//       through Crucible. no_grad() only affects autograd key, not Crucible.
//   [x] Loss function ops (nll_loss, cross_entropy decomposed, mse_loss, etc.)
//   [x] In-place ops (add_, relu_, copy_, etc.) — same dispatch path
//   [x] View ops (reshape, transpose, expand, slice, etc.) — same dispatch
//   [x] Gradient accumulation ops (add_ on .grad tensors)
//
// What IS filtered (passthrough, not recorded):
//   [x] profiler::_record_function_enter_new/exit — bookkeeping noise
//
// Also captured (no special handling required):
//   [x] aten::_foreach_* ops (fused optimizer ops like _foreach_add_,
//       _foreach_mul_) — go through the ATen dispatcher. TensorList args
//       are unpacked by extract_inputs() isTensorList() handler.
//   [x] aten::empty, aten::zeros, aten::ones — allocation ops that produce
//       fresh tensors. Recorded for correct DFG birth tracking.
//   [x] aten::t, aten::reshape, aten::view — view/alias ops. Recorded for
//       ALIAS edge construction and stride change tracking.
//   [x] aten::lift_fresh — compiler-inserted materialization op. Mostly a
//       no-op in eager mode. Recorded (harmless in iteration signature).
//   [x] AccumulateGrad — NOT an ATen op (autograd Node), but the resulting
//       add_/copy_ on .grad tensors IS dispatched and recorded.
//
// What requires attention for future phases:
//   [ ] aten::detach, aten::alias — metadata-only ops that create no
//       computation. Currently recorded (contributes to op count accuracy)
//       but could be filtered for cleaner traces. Keep for now: they carry
//       data_ptr for correct dataflow edge construction.
//   [x] Communication ops (all_reduce, broadcast, etc.) — a collective of a
//       ProcessGroup calls an operator of the c10d namespace through the
//       dispatcher.  ProcessGroup::allreduce of PyTorch 2.16.0 calls
//       c10d::allreduce_ (torch/csrc/distributed/c10d/ProcessGroup.hpp), and
//       the wildcard fallback above catches it as each other operator.  The
//       record holds the call of the collective and its tensors.  The
//       transfer that the backend (ProcessGroupNCCL, etc.) runs below the
//       dispatcher is not an operator, and no record holds it.
//   [ ] Custom autograd Functions (torch.autograd.Function) — the forward()
//       contains ATen ops that ARE dispatched. The backward() also contains
//       ATen ops that ARE dispatched. But the Function call itself is not
//       an ATen op. The ops inside both forward/backward are fully captured.
//   [ ] torch.compile / Inductor — if the model is compiled with
//       torch.compile, Inductor fuses ops into triton kernels. These fused
//       ops bypass the ATen dispatcher entirely. Crucible and torch.compile
//       are mutually exclusive execution strategies.
// =====================================================================

}  // anonymous namespace

// =====================================================================
// Exported TLS accessors (called from Python via ctypes or pybind11)
//
// libcrucible_dispatch.so links against libc10 (which defines the
// CrucibleState thread_local).  Python calls these after dlopen to
// set the Vigil handle and mode without additional fork modifications.
// =====================================================================

namespace crucible::vessel {

// The count of the refused tensors of each kind in the process: one table for
// the process (CRUCIBLE_PROCESS_WIDE).  Each count is an Atomic: each
// recording thread adds to it with a fetch_add, and the C entry reads it with
// acquire order.  constinit: the table has no dynamic initializer.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::FixedArray<::fixy::Atomic<uint64_t>, kTensorKindCount>
    tensor_refusal_counts{};

// The doors that the kernels of register.cpp call.  This unit includes
// the whole Vigil and the handle table for its own work, so no shard compiles them.
crucible::WideRecords::Added keep_wide_record(crucible::VigilOpNest const& nest, crucible::RecordSide side,
                                              crucible::TensorMeta const& meta,
                                              ::fixy::View<const crucible::TensorMeta> held,
                                              crucible::OpRecordCounts counts) noexcept {
    return nest.vigil()->add_wide_record(nest.context(), nest.depth(), side, meta, held, counts);
}

void append_wide_entry(crucible::SchemaHash schema_hash, crucible::OpFlags op_flags, ScalarArgs<true> const& scalars,
                       TensorOverflow const& overflow, crucible::VigilOpNest const& nest,
                       crucible::ScopeHash scope_hash) noexcept {
    // The steps of append_built_entry_ of record_dispatch.h, with the records of the run.
    crucible::Vigil& vigil = *nest.vigil();
    CRUCIBLE_LET_ELSE(marks, vigil.take_entry_marks(nest.context()));
    crucible::OpRecordStack& stack = nest.record_stack();
    const crucible::OpRecordCounts counts = stack.wide_records().counts(nest.depth());
    crucible::TraceRing::Entry built{};
    built.schema_hash = schema_hash;
    built.num_inputs = counts.inputs;
    built.num_outputs = counts.outputs;
    built.op_flags = op_flags;
    write_scalar_slots(built, scalars, overflow);
    built.shape_hash =
        compute_shape_hash(stack.wide_records().inputs(nest.depth()), built, nest.depth(), marks, scalars.lists);
    if (gives_tail(scalars, overflow)) give_scalar_tail(stack, scalars, overflow);
    const crucible::DispatchResult result = vigil.dispatch_wide_op(nest.context(), built, scope_hash, nest.depth());
    if (result.enters_region()) observe_eager_numerics(vigil, nest.context());
}

void register_recorded_name(crucible::VigilRecorder& recorder, crucible::InternalSchemaName const& name) {
    recorder.vigil()->register_schema_name(name);
}

::fixy::Option<::fixy::Ref<crucible::VigilRecorder>> RecorderDoor::claim_(VigilHandle handle) noexcept {
    return vigil_handles.claim_recorder_(handle);
}

}  // namespace crucible::vessel

void crucible::vessel::count_tensor_refusal(TensorKind kind) noexcept {
    tensor_refusal_counts.with_element(
        ::fixy::Index<kTensorKindCount>::check(std::to_underlying(kind)).expect("each kind is below the count"),
        [](::fixy::Atomic<uint64_t>& count) noexcept { static_cast<void>(count.fetch_add_acq_rel(1)); });
}

// The read of storage_generation_at (gil_held.h).  The address is
// UntypedStorage._cdata, which Python gives under the GIL.  The caller holds
// the GIL during the read, so no Python thread drops the storage or gives the
// tensor a new storage until the read ends.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[read-takes-address]: the read takes the address of a StorageImpl that the C caller gives")
crucible::StorageGeneration crucible::vessel::storage_generation_at(const GilHeld& /*gil*/, void* storage) noexcept {
    CRUCIBLE_PRE(storage != nullptr);
    return generation_of(*static_cast<const c10::StorageImpl*>(storage));
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The rank of the record of a tensor that a meta cannot describe: past each
// rank of a meta, so the trust ladder refuses the record.
constexpr uint8_t kRefusedRecordRank = 255;

// The record of a filled meta (encode_ffi_meta).  The record of a tensor that
// the meta does not describe has the refused rank.
[[nodiscard]] CrucibleMeta encode_filled_meta(crucible::TensorMeta const& meta, bool is_described) noexcept {
    CrucibleMeta record{};
    crucible::vessel::encode_ffi_meta(meta, record);
    if (!is_described) record.ndim = kRefusedRecordRank;
    return record;
}

}  // namespace

// The record of the tensor at the address tensor (gil_held.h).  The handle of
// the read takes one reference of the tensor.  A null address stops at the
// check of the precondition, before the cast.  The check holds under each
// contract semantic, so no build reads through a null address, and the
// compiler sees no path with one.  Linear in kMaxTensorNDim.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[fill-takes-address]: the fill takes the address of a TensorImpl that a C caller gives")
CrucibleMeta crucible::vessel::fill_ffi_meta_at(const GilHeld& /*gil*/, void* tensor) {
    CRUCIBLE_FATAL_INVARIANT(tensor != nullptr);
    const at::Tensor held{c10::intrusive_ptr<c10::TensorImpl, c10::UndefinedTensorImpl>::unsafe_reclaim_from_nonowning(
        static_cast<c10::TensorImpl*>(tensor))};
    crucible::TensorMeta meta{};
    // The fill reads the address through the proof of the tensor, which never
    // materializes the storage.  A tensor of a refused kind has no address.
    const bool is_described = fill_meta(meta, held);
    return encode_filled_meta(meta, is_described);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The engine gives the id of the graph task of the calling thread, or -1 when
// the thread runs no graph task.  The read takes no lock and no reference.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[autograd-engine-pytorch]: the autograd engine of PyTorch keeps the graph task of each thread")
bool crucible::vessel::is_in_backward_pass() noexcept { return torch::autograd::get_current_graph_task_id() != -1; }
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// ── The error of a foreign call ─────────────────────────────────────
//
// PyTorch reports an error with a C++ exception, such as the TORCH_CHECK of a
// kernel that refuses its input.  ctypes calls each C entry with no C++
// unwind, so each entry is noexcept, and an exception that leaves one ends the
// process.  An entry that calls PyTorch code that can throw runs that call in
// run_foreign_call, which holds the one try and catch of the tree.  The catch
// writes the text of the error into the slot of the calling thread and gives
// CRUCIBLE_HANDLE_FOREIGN_ERROR, and crucible_dispatch_last_error gives the
// text to the caller.  The record paths of an op run under the dispatcher of
// PyTorch, which catches the errors of PyTorch itself, so they need no catch.
// The slot and its writer hold only base types, so only the reads of the text
// of an exception and the catch stand in the region of the class ABI.
namespace crucible::vessel {

// The most bytes of the text of the slot.  The slot is a cell of the thread
// slots (StaticSlotCell of foundation/SlotCell.h), so it takes none of the
// static TLS of the library, whose limit is 256 bytes (the rule static-tls).
inline constexpr std::size_t kForeignErrorBytes = 208;

// The most characters of the text of an exception that a catch arm reads
// before the zero of the text.  A text that passes it keeps its first
// characters, and its full length reads as kForeignErrorTextBound + 1.
inline constexpr ::fixy::ElementCount kForeignErrorTextBound{65536};

// The last error of PyTorch on one thread: the first kForeignErrorBytes bytes
// of its text, their count, the full length of the text that PyTorch gave, and
// the live generation of the slot of the thread that wrote it.  Only the catch
// arms of run_foreign_call write it, so no hot path writes it.
struct ForeignErrorSlot {
    ::fixy::FixedArray<char, kForeignErrorBytes> text{};
    uint32_t size = 0;
    uint32_t full_length = 0;
    uint32_t writer_generation = 0;
    uint32_t pad = 0;
};

// One slot for each thread slot of the process (CRUCIBLE_PROCESS_WIDE): only
// this library writes and reads it.  The next owner of a slot finds the
// generation of a thread that ended, so it reads no error.  The first write of
// a thread claims its slot, which registers a hook of the end of the thread
// with the lock of the loader and a block of malloc.  A catch arm of a C entry
// writes, and no start function of a library calls such an entry.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::StaticSlotCell<ForeignErrorSlot> const foreign_errors{};

// The live generation of the slot of the calling thread, which claims the slot
// at its first call.
[[nodiscard]] inline uint32_t generation_of_calling_thread() noexcept {
    return ::foundation::current_thread_slot_key().generation().raw();
}

}  // namespace crucible::vessel

namespace {

using crucible::vessel::foreign_errors;
using crucible::vessel::ForeignErrorSlot;
using crucible::vessel::generation_of_calling_thread;
using crucible::vessel::kForeignErrorBytes;
using crucible::vessel::kForeignErrorTextBound;

// The text of an error, and the full length of the text that PyTorch gave.
// A full length past the size of the text names a text that the read cut.
struct ForeignErrorText {
    ::fixy::TextView text{};
    std::size_t full_length = 0;
};

// The error text of a text that no read cut.
[[nodiscard]] constexpr ForeignErrorText make_whole_error_text(::fixy::TextView text) noexcept {
    return ForeignErrorText{.text = text, .full_length = text.size()};
}

// Keeps the text of an error in the slot of the calling thread, cut to
// kForeignErrorBytes bytes, with the full length of the text.  Linear in the
// bytes that the slot keeps.
void remember_foreign_error(ForeignErrorText error) noexcept {
    const uint32_t generation = generation_of_calling_thread();
    ForeignErrorSlot& slot = foreign_errors.own();
    uint32_t kept = 0;
    for (const char character : error.text) {
        if (kept == kForeignErrorBytes) break;
        slot.text.set(::fixy::Index<kForeignErrorBytes>::check(kept).expect("the loop ends at the capacity"),
                      character);
        ++kept;
    }
    slot.size = kept;
    slot.full_length = ::fixy::saturating_narrow<uint32_t>(error.full_length);
    slot.writer_generation = generation;
}

// The last error of PyTorch on one thread, by value: the kept bytes of its text,
// and the full length of the text that PyTorch gave.
struct LastForeignError {
    ::fixy::FixedText<kForeignErrorBytes> text{};
    uint32_t full_length = 0;
};

// The last error of the calling thread, or an empty one.  A text of a thread that
// ended before the calling thread took its slot is no error of this thread.  Linear
// in the bytes that the slot keeps.
[[nodiscard]] LastForeignError last_error_of_calling_thread() noexcept {
    const uint32_t generation = generation_of_calling_thread();
    const ForeignErrorSlot& slot = foreign_errors.own();
    LastForeignError last{};
    if (slot.writer_generation != generation) return last;
    for (const char character : slot.text.view()) {
        if (last.text.size() == slot.size || last.text.append(character).is_err()) break;
    }
    last.full_length = slot.full_length;
    return last;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[pytorch-reports-error]: PyTorch reports an error with a C++ exception, and a C entry gives a status")
namespace {

// The text of an exception, which ends at its zero.  The door of a foreign C
// text (mint_foreign_c_text of foundation/core/Region.h) reads at most
// kForeignErrorTextBound characters and then one more.  A refusal proves that
// the door read each of them and found no zero, so the first
// kForeignErrorTextBound characters are a run that the read can keep.  Then
// the full length is kForeignErrorTextBound + 1.  A null text, which no
// exception of the standard library gives, reads as a fixed text.
// Complexity: one read of each character up to the zero, at most
// kForeignErrorTextBound + 1 reads.
[[nodiscard]] ForeignErrorText text_of_exception(const char* text) noexcept {
    const ::fixy::ForeignCText read = ::fixy::mint_foreign_c_text(text, kForeignErrorTextBound);
    return read.match(
        [](::fixy::Option<::fixy::ForeignText> const& found) noexcept {
            return found.match(
                [](::fixy::ForeignText const& characters) noexcept {
                    return make_whole_error_text(characters.characters());
                },
                [] noexcept {
                    return make_whole_error_text(::fixy::mint_static_text("an exception with a null text"));
                });
        },
        [text](::fixy::ForeignCTextRefusal) noexcept {
            return ForeignErrorText{.text = ::fixy::mint_foreign_text(text, kForeignErrorTextBound).characters(),
                                    .full_length = kForeignErrorTextBound.raw() + 1};
        });
}

// The status that body gives, or FOREIGN_ERROR when PyTorch raised an error
// in body.  body gives a CRUCIBLE_HANDLE_* status.
template <class Body>
[[nodiscard]] uint32_t run_foreign_call(Body&& body) noexcept {
    try {
        return body();
    } catch (const c10::Error& error) {
        remember_foreign_error(text_of_exception(error.what_without_backtrace()));
    } catch (const std::exception& error) {
        remember_foreign_error(text_of_exception(error.what()));
    } catch (...) {
        remember_foreign_error(
            make_whole_error_text(::fixy::mint_static_text("an exception that is not a std::exception")));
    }
    return CRUCIBLE_HANDLE_FOREIGN_ERROR;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// ── The replay of a region through the kernels of ATen ──────────────
//
// prepare_replay (replay_api.h) builds the plan of the active region of a
// Vigil: the op handle and the template of the arguments of each op of depth
// zero, and the source of each external slot.  run_replay then runs one
// forward of a bound module through that plan.  The replay keeps a table of
// tensors by value (RegionValues): a slot holds a storage, and each view of
// that storage is a value of its own.  It binds the external slots first, then
// runs each op of depth zero through its ATen kernel at the CPU key.  An op of
// a larger depth runs inside its parent, so the replay does not run it again.
// The replay module (replay_module.cpp) calls the three entries of
// replay_api.h.
//
// The copy of the region, the plan and its checks hold base types.  The lines
// that hold a tensor, an operator handle, a schema, a boxed value or the boxed
// stack of PyTorch stand in the ABI region of the replay.
//
// The plans of the Vigils are one object of the process (replay_plans), whose
// marker needs a named namespace, so the replay is in one.  Each function of
// it is static, apart from the entries of replay_api.h.

namespace crucible::vessel::replay {

// True when two records describe one view of a storage: the rank, the sizes,
// the strides, the storage offset, the element type, the device, the layout,
// and the negative and the conjugate bit.  Two tensors of one storage with one
// view name the same elements, so a kernel reads the same values through each.
[[nodiscard]] static bool has_same_view(crucible::TensorMeta const& now,
                                        crucible::TensorMeta const& recorded) noexcept {
    return now.ndim == recorded.ndim && now.sizes == recorded.sizes && now.strides == recorded.strides
        && now.storage_offset == recorded.storage_offset && now.dtype == recorded.dtype
        && now.device_type == recorded.device_type && now.device_idx == recorded.device_idx
        && now.layout == recorded.layout && now.flags.is_neg() == recorded.flags.is_neg()
        && now.flags.is_conj() == recorded.flags.is_conj();
}

// Where the value of one argument of a schema comes from in the record.
enum class ArgumentSource : uint8_t {
    // The next input record.
    Tensor,
    // The next input record, or a NONE scalar slot.
    OptionalTensor,
    // A scalar slot of the tag INT.
    Integer,
    // A scalar slot of the tag FLOAT.
    Float,
    // A scalar slot of the tag BOOL.
    Bool,
    // A scalar slot of any tag but NONE.
    Scalar,
    // One scalar slot of the tag INT for each element: the record flattens a
    // list of integers, such as the size of a view or the normalized shape
    // of a layer norm (extract_inputs).
    IntegerList,
    // A scalar slot of the tag INT that holds a text (text_slot).
    Text,
    // A scalar slot of the tag INT that holds a device (device_slot).
    Device,
    // The next input record for each element, or the absent slot of the element
    // for an undefined tensor and for None.  The element of a list of optional
    // tensors boxes into None when it is absent.
    TensorList,
    OptionalTensorList,
    // A kind that the record does not hold.
    Refused,
};

// The source of a schema argument, and whether an absent value of it can sit
// in a NONE scalar slot.
struct ArgumentPlan {
    ArgumentSource source = ArgumentSource::Refused;
    bool is_optional = false;
};

// Puts a value after the last element of a list that the caller keeps below
// its cap.
template <class Element, std::size_t Cap>
static void append_below_cap(::fixy::FixedList<Element, Cap>& list, Element value) noexcept {
    const bool is_appended = list.append(value).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_appended);
}

// The op of a refusal, for the caller of a prepare.
[[nodiscard]] static RefusedOp refused_op_of(OpHead const& op) noexcept {
    return RefusedOp{.schema_hash = op.schema_hash, .index = op.index};
}

// Gives each tensor of the ops of depth zero the request for a gradient that it had in the
// followed forward, and each op its grad mode there (Vigil::find_watched_requests).  A region can
// serve a forward with other requests or modes than its recording, as after
// model.requires_grad_(False), because its name leaves them out.  Linear in the tensors.
static void take_followed_requests(CopiedRegion& region, crucible::Vigil const& vigil,
                                   crucible::VigilFgCtx const& fg) noexcept {
    region.has_followed_requests = region.ops.take_requests(
        [&vigil, &fg](crucible::OpIndex op) noexcept { return vigil.find_watched_requests(fg, op); });
}

// The copy of the region that the Vigil replays (copy_region) with the requests of the followed
// forward (take_followed_requests), or none when it replays none.  Each door of the Vigil lends
// to a body that does not reach the Vigil, so the scalars leave their door as a copy before the
// read of the region.  Linear in the region and its scalars.
[[nodiscard]] static ::fixy::Option<CopiedRegion> copy_replayed_region(crucible::Vigil& vigil,
                                                                       crucible::VigilFgCtx const& fg,
                                                                       ::foundation::effects::Alloc alloc) noexcept {
    const ::fixy::HeapArray<crucible::Vigil::BoundScalar> scalars =
        vigil.with_bound_scalars(fg, [alloc](BoundScalarView bound) noexcept {
            return ::fixy::mint_heap_array_copy<crucible::Vigil::BoundScalar>(alloc, bound);
        });
    CRUCIBLE_LET_ELSE(
        copied, (vigil.context().with_active_region([&scalars, alloc](crucible::RegionNode const& replayed) noexcept {
            return copy_region(replayed, scalars.view(), alloc);
        })),
        ::fixy::none);
    take_followed_requests(copied, vigil, fg);
    return ::fixy::some(std::move(copied));
}

// The copy of the region that the next forward of a model replays (copy_region), or none.
// Its scalars are the ones of the recording, which decide no refusal of an op.  Linear in
// the region.
[[nodiscard]] static ::fixy::Option<CopiedRegion>
copy_region_of_model(crucible::Vigil& vigil, crucible::VigilFgCtx const& fg,
                     crucible::IterationDetector::ModelNumber model) noexcept {
    const ::fixy::InitLoadCtx init{::foundation::effects::host::InitOwner::mint_init_context()};
    return vigil.with_region_of_model(fg, model, [alloc = init.cap().alloc](crucible::RegionNode const& own) noexcept {
        return copy_region(own, BoundScalarView{}, alloc);
    });
}

inline constexpr uint32_t kTagInt = 0;
inline constexpr uint32_t kTagFloat = 1;
inline constexpr uint32_t kTagBool = 2;
inline constexpr uint32_t kTagNone = 3;

// True when the input at position of an op is a wrapped number: a Python
// number that PyTorch wraps into a CPU tensor of rank zero, such as the 2.0 of
// x * 2.0.  Its record has no data address (describe_wrapped_number of
// record_kernel.h), so the plan gives it no slot.  The record puts its value
// in a data scalar slot at the place of the argument (push_wrapped_number),
// and the replay builds the wrapped number from that slot (decode_arguments).
// A tensor of no element has no data address either, but its rank is at
// least one.
[[nodiscard]] static bool is_wrapped_input(RecordedOp const& op, uint32_t position) noexcept {
    const crucible::TensorMeta meta = input_meta_of(op, position);
    return !crucible::SlotId::from_raw(input_slot_of(op, position)).is_valid() && meta.ndim == 0
        && meta.data_ptr.is_none();
}

// True for the record of a tensor with no element, such as torch.zeros(0) and
// x[:, :0].  PyTorch gives it no data address, also when its storage has bytes, so
// the trace gives it no slot.  Linear in the rank.
[[nodiscard]] static bool has_no_element(crucible::TensorMeta const& meta) noexcept {
    if (!meta.data_ptr.is_none()) return false;
    for (uint8_t axis = 0; axis < meta.ndim; ++axis) {
        if (crucible::raw_tensor_dim(meta.sizes[axis]) == 0) return true;
    }
    return false;
}

// The slot of a tensor of an op among the values of a region of slot_count slots
// (RegionValues).  The trace gives a tensor with no element no slot.  All of them share
// the one slot after the slots of the plan, where the storage and the view tell two of
// them apart (is_same_value).  None for another tensor with no slot.
[[nodiscard]] static ::fixy::Option<uint32_t> value_slot_of(uint32_t slot, crucible::TensorMeta const& meta,
                                                            uint32_t slot_count) noexcept {
    if (slot < slot_count) return ::fixy::some(slot);
    if (has_no_element(meta)) return ::fixy::some(slot_count);
    return ::fixy::none;
}

// The place of a tensor that a call of a plan checks: the rank, the sizes,
// the strides, the storage offset, the element type, the device and the
// layout, each as the integer of its PyTorch enum, the negative and the
// conjugate bit as the bits of crucible::meta_flags, and the gradient state as
// the bits of grad_state (tensor_kind.h).  The check reads them from the
// TensorImpl with no record of the tensor.  Python reads the gradient state with
// no op, as x.requires_grad does, so a forward can branch on it.
//
// PlaceScalars holds each field but the lanes.
struct PlaceScalars {
    int64_t storage_offset = 0;
    uint8_t ndim = 0;
    int8_t dtype = 0;
    int8_t device_type = 0;
    int8_t device_index = 0;
    int8_t layout = 0;
    uint8_t value_bits = 0;
    uint8_t grad_bits = 0;
    uint8_t pad0 = 0;

    [[nodiscard]] bool operator==(PlaceScalars const&) const noexcept = default;
};
using PlaceLanes = ::fixy::FixedArray<int64_t, crucible::kMaxTensorNDim>;
struct TensorPlace {
    // The lanes below the rank.  Each other lane holds zero.
    PlaceLanes sizes{};
    PlaceLanes strides{};
    PlaceScalars scalars{};
};

// The source of the tensor of an external slot at each call: the tensor at
// position in the block of the call.  A position below n_bound is a tensor that
// the program holds, and each other position a tensor argument of the forward.
// place is the place of the tensor at the prepare.  storage is the storage of a
// bound source at the prepare, and an argument has none.  An asked tensor has
// one too (CallTensors): when it shares the storage of a buffer, an op can have
// read either one, and the plan binds the buffer.
//
// is_alias is true when the tensor asks for a gradient and the input of the record
// does not.  The forward then read an alias that no op made, such as weight.data, and
// each call gives the op such an alias of the live tensor.  The plan holds no alias,
// so it keeps no storage that the program left.
struct SlotSource {
    // The value of the slot that the tensor is (RegionValues).
    uint32_t value = 0;
    uint32_t position = 0;
    TensorPlace place{};
    ::fixy::Option<::fixy::AddressKey> storage{::fixy::none};
    bool is_alias = false;
    uint8_t pad0 = 0;
    uint16_t pad1 = 0;
    uint32_t pad2 = 0;
};

// The counts of the tensors of a call (CallTensors): the tensors that the
// program holds, the ones among them that the forward made, which come first, the
// asked ones, which come last, and all of them.
struct CallCounts {
    uint32_t bound = 0;
    uint32_t made = 0;
    uint32_t asked = 0;
    uint32_t tensors = 0;

    // True for the position of an asked tensor.
    [[nodiscard]] constexpr bool is_asked(uint32_t position) const noexcept {
        return position < bound && position >= bound - asked;
    }
};

// Values of one op: at most its inputs and its outputs.
using OpValueList = ::fixy::FixedList<uint32_t, kReplayMaxTensors>;

// The value of each input and of each output of one op of depth zero
// (RegionValues), and the values that no later op reads
// (list_released_values).  A wrapped number has no value.  views_result is true
// for an op that makes a view of the storage of a returned tensor
// (is_view_of_result).  asking holds the positions of the outputs that ask for a
// gradient in the record, and checked those whose tensor can have another request
// than the record (take_output_requests).
struct OpValues {
    ::fixy::FixedArray<uint32_t, kReplayMaxTensors> inputs{};
    ::fixy::FixedArray<uint32_t, kReplayMaxTensors> outputs{};
    OpValueList released{};
    ::fixy::BitSet<kReplayMaxTensors> asking{};
    ::fixy::BitSet<kReplayMaxTensors> checked{};
    bool views_result = false;
    uint8_t pad0 = 0;
    uint16_t pad1 = 0;
};

// One tensor of the result of a forward: its value, and the slot of the storage of that
// value, or none for a tensor of the call.
struct BoundResult {
    uint32_t value = 0;
    ::fixy::Option<crucible::SlotId> slot{};
};

// The sources of a plan: the first count elements of sources, the values of
// each op of depth zero, in order, the count of the values of the region, and
// the tensors that the forward returns.  No two of them have one value.
struct BoundSources {
    ::fixy::HeapArray<SlotSource, ::fixy::HandedOn> sources{};
    ::fixy::HeapArray<OpValues, ::fixy::HandedOn> ops{};
    uint32_t count = 0;
    uint32_t value_count = 0;
    ::fixy::HeapArray<BoundResult, ::fixy::HandedOn> results{};
};

// A tensor that the followed forward returned: the slot of its storage and
// its view.  slot is none for a result that no op of the region gave
// (Vigil::find_watched_slot), such as an object that is no tensor, a parameter or a
// tensor that the module kept from an earlier call, and for a tensor that requires a
// gradient, because a replay gives none that does.  It is none too for a tensor
// of an inference mode that is not the one of the caller, because a replay makes
// each tensor in the mode of the caller.
//
// call_position is the position of a result that is a tensor of the call
// itself, such as the argument.  The other members then hold nothing, because a
// replay gives the same object back.
struct ReturnedTensor {
    crucible::TensorMeta view{};
    ::fixy::Option<crucible::SlotId> slot{};
    ::fixy::Option<uint32_t> call_position{};
};

// The place of one tensor argument of an op: its position in the boxed
// stack, and the input of the op whose tensor goes there.
struct TensorBinding {
    uint32_t position = 0;
    uint32_t input = 0;
};

// The place of one element of a list of tensors of an op: the position of the
// list in the boxed stack, the index of the element, and the input of the op
// whose tensor goes there.
struct ElementBinding {
    uint32_t position = 0;
    uint32_t element = 0;
    uint32_t input = 0;
};

// True for two records of one slot that are one value of the region: an equal view and an
// equal request for a gradient, and for two tensors with no element also one storage.  Their
// slot tells no storage, because they have no data address, and the generation of the storage
// does.
//
// A kernel can read the request of a tensor, and then compute in another way.  The product of
// torch.matmul does so, and its two ways can round in two ways.  So a weight and its
// detached alias are two values, although they name the same bytes.
[[nodiscard]] static bool is_same_value(crucible::TensorMeta const& now,
                                        crucible::TensorMeta const& recorded) noexcept {
    return has_same_view(now, recorded) && now.requires_grad == recorded.requires_grad
        && (!recorded.data_ptr.is_none() || now.storage_generation == recorded.storage_generation);
}

// The values of a region.  A slot holds a storage, and the ops of a region
// read and make views of it, such as x and x.t().  A value is one view of the
// storage of one slot with one request for a gradient (is_same_value), so the
// replay keeps one tensor for each value.  Two tensors of one value name the same
// bytes in the same way and ask alike, so an op can read either one.  A replay
// gives each tensor that an op makes the request of its record
// (OpValues::checked).  An op that writes in place writes the
// storage, and each value of the slot then reads the new bytes.  An op that
// changes the view of its own argument would change the tensor of a value,
// so the prepare refuses it (keeps_written_views).
//
// The values of a slot are a chain through the list, from the newest one on.
// A find is linear in the values of its slot.
class RegionValues {
public:
    // No value: the end of a chain, and the chain of a slot with no value.
    static constexpr uint32_t kNoValue = UINT32_MAX;

    // The values of a region of slot_count slots, at most most_values of them.
    RegionValues(::foundation::effects::Alloc alloc, uint32_t slot_count, uint32_t most_values) noexcept
        : newest_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of_width(slot_count), kNoValue)},
          values_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<Value>::of_width(most_values), Value{})} {}

    // The value of a view of the storage of a slot below the slot count, or
    // none when no value of the slot has the view.
    [[nodiscard]] ::fixy::Option<uint32_t> find(uint32_t slot, crucible::TensorMeta const& view) const noexcept {
        uint32_t value = *newest_.get(slot).expect("a slot below the slots of the plan");
        while (value != kNoValue) {
            const auto held = values_.get(value).expect("a chain names a value of the list");
            if (is_same_value(held->view, view)) return ::fixy::some(value);
            value = held->older;
        }
        return ::fixy::none;
    }

    // Adds the value of a view that find does not give, and gives it.
    [[nodiscard]] uint32_t add(uint32_t slot, crucible::TensorMeta const& view) noexcept {
        const uint32_t value = count_;
        CRUCIBLE_FATAL_INVARIANT(value < values_.size());
        values_.set(value,
                    Value{.view = view, .older = *newest_.get(slot).expect("a slot below the slots of the plan")});
        newest_.set(slot, value);
        ++count_;
        return value;
    }

    [[nodiscard]] uint32_t find_or_add(uint32_t slot, crucible::TensorMeta const& view) noexcept {
        for (uint32_t const value : find(slot, view))
            return value;
        return add(slot, view);
    }

    // Adds a value that no find gives, so no op reads it or makes it again.
    [[nodiscard]] uint32_t add_hidden() noexcept {
        CRUCIBLE_FATAL_INVARIANT(count_ < values_.size());
        return count_++;
    }

    [[nodiscard]] uint32_t count() const noexcept { return count_; }

private:
    struct Value {
        crucible::TensorMeta view{};
        uint32_t older = kNoValue;
    };

    ::fixy::HeapArray<uint32_t, ::fixy::WithHolder> newest_{};
    ::fixy::HeapArray<Value, ::fixy::WithHolder> values_{};
    uint32_t count_ = 0;
};

// ── The decisions of the replay on own data ─────────────────────────────
//
// The ABI region below reads the schema of each op into ArgumentShape values
// and the tensors of a call into own records.  The functions here decide on
// those values alone: the boxed arguments of an op, the writes of its
// inputs, the slots of a region, and the sources of the external slots of a
// call.  So the region holds only the reads of PyTorch and the calls of its
// kernels.

// What the replay reads of one argument of a schema: where its value comes
// from in the record, whether it is a list of tensors, whether the op writes
// it, and whether its type is a plain bool.
struct ArgumentShape {
    ArgumentPlan plan{};
    bool is_tensor_list = false;
    bool is_written = false;
    bool is_bool = false;
};

// The most arguments of a schema that a replay reads.  A schema with more is
// refused.
inline constexpr uint32_t kReplayMaxArguments = 64;
using ArgumentShapes = ::fixy::FixedList<ArgumentShape, kReplayMaxArguments>;

// The absent arguments of an op, by their position in the schema: each
// argument with an absent slot of its own (absent_slot of entry_slots.h), so an
// undefined tensor too.  The slot of an absent element of a list and the slot
// of an opaque argument hold a value past each position, so they name no
// argument here.  Linear in the scalars of the op.
using ArgumentSet = ::fixy::BitSet<kReplayMaxArguments>;
[[nodiscard]] static ArgumentSet absent_arguments_of(RecordedOp const& op) noexcept {
    ArgumentSet absent{};
    for (uint32_t slot = 0; slot < op.num_scalars; ++slot) {
        if (scalar_tag_at(op, slot) != kTagNone) continue;
        const uint64_t place = ::fixy::bit_cast<uint64_t>(scalar_at(op, slot));
        for (const ::fixy::Index<kReplayMaxArguments> argument : ::fixy::Index<kReplayMaxArguments>::check(place))
            absent.set(argument);
    }
    return absent;
}

// True when an absent slot names the argument at a position of the schema.
[[nodiscard]] static bool is_absent(ArgumentSet const& absent, uint32_t argument) noexcept {
    return absent.test(::fixy::Index<kReplayMaxArguments>::check(argument).expect("the shapes hold fewer arguments"));
}

// True when the argument is a tensor or an optional tensor, which takes an
// input of the op unless it is absent.
[[nodiscard]] static bool is_tensor_argument(ArgumentShape const& shape) noexcept {
    return shape.plan.source == ArgumentSource::Tensor || shape.plan.source == ArgumentSource::OptionalTensor;
}

[[nodiscard]] static bool is_tensor_list_source(ArgumentSource source) noexcept {
    return source == ArgumentSource::TensorList || source == ArgumentSource::OptionalTensorList;
}

// The kind of the boxed value of one argument.
enum class StepKind : uint8_t {
    // The tensor of the input at index of the op.
    tensor,
    // A wrapped number of the tag tag and the bits value.
    wrapped,
    // An absent optional.
    none,
    // An integer, a float of the bits value, or a bool.
    integer,
    floating,
    boolean,
    // A Scalar of the tag tag and the bits value.
    scalar,
    // A list of length integers, from the scalar at index on.
    integer_list,
    // The text or the device of the slot value.
    text,
    device,
    // A list of length tensors, from the element at index on
    // (DecodedArguments::elements).
    tensor_list,
    optional_tensor_list,
};

// The boxed value of one argument, from the record of an op.
struct ArgumentStep {
    StepKind kind = StepKind::none;
    uint32_t tag = 0;
    int64_t value = 0;
    uint32_t index = 0;
    uint32_t length = 0;
};
using ArgumentSteps = ::fixy::FixedList<ArgumentStep, kReplayMaxArguments>;

// Appends one step to steps.  The steps hold one step for each argument of a
// schema, and the shapes hold at most kReplayMaxArguments arguments.
static void append_step(ArgumentSteps& steps, ArgumentStep step) noexcept { append_below_cap(steps, step); }

// The step of a scalar slot of the tag tag and the bits value, for the
// source of a plan, or none when the tag does not fit the source.
[[nodiscard]] static ::fixy::Option<ArgumentStep> scalar_step(ArgumentSource source, uint32_t tag,
                                                              int64_t value) noexcept {
    switch (source) {
        case ArgumentSource::Integer:
            if (tag != kTagInt) return ::fixy::none;
            return ::fixy::some(ArgumentStep{.kind = StepKind::integer, .tag = tag, .value = value});
        case ArgumentSource::Float:
            if (tag != kTagFloat) return ::fixy::none;
            return ::fixy::some(ArgumentStep{.kind = StepKind::floating, .tag = tag, .value = value});
        case ArgumentSource::Bool:
            if (tag != kTagBool) return ::fixy::none;
            return ::fixy::some(ArgumentStep{.kind = StepKind::boolean, .tag = tag, .value = value});
        case ArgumentSource::Scalar:
            return ::fixy::some(ArgumentStep{.kind = StepKind::scalar, .tag = tag, .value = value});
        case ArgumentSource::Text:
            if (tag != kTagInt) return ::fixy::none;
            return ::fixy::some(ArgumentStep{.kind = StepKind::text, .tag = tag, .value = value});
        case ArgumentSource::Device:
            // A replay calls each kernel at the CPU key, so it gives no other
            // device.
            if (tag != kTagInt || device_type_of_slot(value) != ::fixy::bit_cast<int8_t>(crucible::DeviceType::CPU))
                return ::fixy::none;
            return ::fixy::some(ArgumentStep{.kind = StepKind::device, .tag = tag, .value = value});
        case ArgumentSource::Tensor:
        case ArgumentSource::OptionalTensor:
        case ArgumentSource::IntegerList:
        case ArgumentSource::TensorList:
        case ArgumentSource::OptionalTensorList:
        case ArgumentSource::Refused:
        default:
            return ::fixy::none;
    }
}

// The input of an element of a list of tensors that is None.
inline constexpr uint32_t kNoInput = UINT32_MAX;

// The most elements of the lists of tensors of one op.  An op with more is
// refused.
inline constexpr uint32_t kReplayMaxListElements = 32;
using ListElements = ::fixy::FixedList<uint32_t, kReplayMaxListElements>;

// The boxed arguments of one op: one step for each argument of its schema, and
// the elements of its lists of tensors, one list after the other.  Each element
// is the input at an index of the op, or kNoInput for None.  A step of a list
// of tensors names its elements by the first one and the count.
struct DecodedArguments {
    ArgumentSteps steps{};
    ListElements elements{};
};

// The next input, the next scalar and the next list length of a decode.
struct DecodeCursor {
    uint32_t input = 0;
    uint32_t scalar = 0;
    uint32_t list = 0;
};

// True when the next scalar is the slot of an absent argument, or of an absent
// element of a list, at a place.  The cursor then passes the slot.
[[nodiscard]] static bool take_absent(RecordedOp const& op, uint32_t position, uint32_t element,
                                      DecodeCursor& cursor) noexcept {
    if (cursor.scalar >= op.num_scalars || scalar_tag_at(op, cursor.scalar) != kTagNone
        || scalar_at(op, cursor.scalar) != absent_slot(position, element))
        return false;
    ++cursor.scalar;
    return true;
}

// The step of a tensor argument, from the next input.  A wrapped number
// (is_wrapped_input) takes the next scalar slot too, which holds its value.
[[nodiscard]] static ::fixy::Option<ArgumentStep> take_tensor(RecordedOp const& op, DecodeCursor& cursor) noexcept {
    if (cursor.input >= op.num_inputs) return ::fixy::none;
    const uint32_t input = cursor.input;
    ++cursor.input;
    if (!is_wrapped_input(op, input)) return ::fixy::some(ArgumentStep{.kind = StepKind::tensor, .index = input});
    if (cursor.scalar >= op.num_scalars) return ::fixy::none;
    const uint32_t tag = scalar_tag_at(op, cursor.scalar);
    if (tag != kTagInt && tag != kTagFloat && tag != kTagBool) return ::fixy::none;
    const int64_t value = scalar_at(op, cursor.scalar);
    ++cursor.scalar;
    return ::fixy::some(ArgumentStep{.kind = StepKind::wrapped, .tag = tag, .value = value});
}

// The length of the next list: the one that the tail holds, or lone_length for
// the one list of an op whose tail holds none.
[[nodiscard]] static ::fixy::Option<uint32_t> take_list_length(RecordedOp const& op, uint32_t lone_length,
                                                               DecodeCursor& cursor) noexcept {
    if (op.num_lengths == 0) return ::fixy::some(lone_length);
    if (cursor.list >= op.num_lengths) return ::fixy::none;
    const uint32_t length = op.lengths.at(
        ::fixy::Index<crucible::kMaxTailLists>::check(cursor.list).expect("a list below the count of the lengths"));
    ++cursor.list;
    return ::fixy::some(length);
}

// The step of a list of length integers, from the next scalars.  Linear in the
// length.
[[nodiscard]] static ::fixy::Option<ArgumentStep> take_integers(RecordedOp const& op, uint32_t length,
                                                                DecodeCursor& cursor) noexcept {
    if (length > op.num_scalars - cursor.scalar) return ::fixy::none;
    const uint32_t first = cursor.scalar;
    for (uint32_t element = 0; element < length; ++element) {
        if (scalar_tag_at(op, first + element) != kTagInt) return ::fixy::none;
    }
    cursor.scalar += length;
    return ::fixy::some(ArgumentStep{.kind = StepKind::integer_list, .index = first, .length = length});
}

// The step of a list of length tensors at a position of the schema, with its
// elements at the end of elements.  Each element is the next input, or None
// when the next scalar is the absent slot of that element.  Linear in the
// length.
[[nodiscard]] static ::fixy::Option<ArgumentStep> take_tensors(RecordedOp const& op, uint32_t position, uint32_t length,
                                                               DecodeCursor& cursor, ListElements& elements) noexcept {
    const uint32_t first = ::fixy::narrow<uint32_t>(elements.size()).expect("a list below its cap");
    for (uint32_t element = 0; element < length; ++element) {
        uint32_t input = kNoInput;
        if (!take_absent(op, position, element, cursor)) {
            if (cursor.input >= op.num_inputs || is_wrapped_input(op, cursor.input)) return ::fixy::none;
            input = cursor.input;
            ++cursor.input;
        }
        if (elements.append(input).is_err()) return ::fixy::none;
    }
    return ::fixy::some(ArgumentStep{.kind = StepKind::tensor_list, .index = first, .length = length});
}

// What the arguments of a schema take of the records of one op: the inputs of
// its tensors, the scalar slots with one argument or one element each, the
// absent elements among these slots, and its lists.
struct ArgumentCounts {
    uint32_t tensors = 0;
    uint32_t fixed_slots = 0;
    uint32_t absent_elements = 0;
    uint32_t lists = 0;
};

// The counts of an op, or none for an argument that a replay cannot give: a
// refused kind, or an undefined tensor, which is an absent argument that is no
// optional.  Linear in the arguments, the inputs and the scalars.
[[nodiscard]] static ::fixy::Option<ArgumentCounts>
count_arguments(RecordedOp const& op, ::fixy::View<ArgumentShape const> shapes, ArgumentSet const& absent) noexcept {
    ArgumentCounts counts{};
    // The value of each wrapped number takes one scalar slot.
    for (uint32_t position = 0; position < op.num_inputs; ++position) {
        if (is_wrapped_input(op, position)) ++counts.fixed_slots;
    }
    for (uint32_t slot = 0; slot < op.num_scalars; ++slot) {
        if (scalar_tag_at(op, slot) == kTagNone && is_element_slot(scalar_at(op, slot))) ++counts.absent_elements;
    }
    counts.fixed_slots += counts.absent_elements;
    uint32_t argument = 0;
    for (ArgumentShape const& shape : shapes) {
        const ArgumentSource source = shape.plan.source;
        const bool is_absent_argument = is_absent(absent, argument);
        ++argument;
        if (is_absent_argument ? !shape.plan.is_optional : source == ArgumentSource::Refused) return ::fixy::none;
        if (is_absent_argument)
            ++counts.fixed_slots;
        else if (is_tensor_argument(shape))
            ++counts.tensors;
        else if (source == ArgumentSource::IntegerList || is_tensor_list_source(source))
            ++counts.lists;
        else
            ++counts.fixed_slots;
    }
    return ::fixy::some(counts);
}

// The step of the argument at a position of the schema, or none when the next
// records do not fit its shape.  Linear in the length of a list.
[[nodiscard]] static ::fixy::Option<ArgumentStep> take_argument(RecordedOp const& op, ArgumentShape const& shape,
                                                                uint32_t position, ArgumentCounts const& counts,
                                                                DecodeCursor& cursor, ListElements& elements) noexcept {
    const ArgumentSource source = shape.plan.source;
    if (is_tensor_argument(shape)) return take_tensor(op, cursor);
    if (source == ArgumentSource::IntegerList) {
        CRUCIBLE_LET_ELSE(length, take_list_length(op, op.num_scalars - counts.fixed_slots, cursor), ::fixy::none);
        return take_integers(op, length, cursor);
    }
    if (is_tensor_list_source(source)) {
        const uint32_t lone_length = op.num_inputs - counts.tensors + counts.absent_elements;
        CRUCIBLE_LET_ELSE(length, take_list_length(op, lone_length, cursor), ::fixy::none);
        CRUCIBLE_LET_ELSE(list, take_tensors(op, position, length, cursor, elements), ::fixy::none);
        if (source == ArgumentSource::OptionalTensorList) list.kind = StepKind::optional_tensor_list;
        return ::fixy::some(list);
    }
    if (cursor.scalar >= op.num_scalars) return ::fixy::none;
    const uint32_t slot = cursor.scalar;
    ++cursor.scalar;
    // An opaque slot has the tag NONE, and it fits no source.
    if (scalar_tag_at(op, slot) == kTagNone) return ::fixy::none;
    return scalar_step(source, scalar_tag_at(op, slot), scalar_at(op, slot));
}

// The boxed value of each argument of a schema over the records of one op, in
// order, into decoded, or false for an argument that the records do not hold.
// A tensor takes the next input (take_tensor).  An absent argument takes one
// slot, which names its position (absent_arguments_of), so each other tensor
// argument has an input.
//
// The record flattens a list of integers into one INT slot for each element,
// and a list of tensors into one input for each element, with no length.  The
// length that a schema states, such as int[2], binds no caller: sum takes
// int[1] dim and a list of two dims.  An op with two or more lists keeps the
// length of each in its tail (the LENGTH scalars of crucible/ScalarTail.h), and
// each list takes its length in the order of the lists, such as the stride,
// the padding and the dilation of a convolution.  An op with one list keeps no
// length, and its list takes the slots or the inputs that the other arguments
// leave.  An absent optional list counts as no list.  Linear in the arguments
// of the schema, the inputs and the scalar slots.
[[nodiscard]] static bool decode_arguments(RecordedOp const& op, ::fixy::View<ArgumentShape const> shapes,
                                           DecodedArguments& decoded) noexcept {
    const ArgumentSet absent = absent_arguments_of(op);
    CRUCIBLE_LET_ELSE(counts, count_arguments(op, shapes, absent), false);
    if (counts.tensors > op.num_inputs || counts.fixed_slots > op.num_scalars
        || (counts.lists > 1 && op.num_lengths == 0))
        return false;
    DecodeCursor cursor{};
    uint32_t position = 0;
    for (ArgumentShape const& shape : shapes) {
        if (is_absent(absent, position)) {
            // The slots come in the order of the arguments, so the next slot
            // is the one that names this argument.
            if (!take_absent(op, position, kNoElement, cursor)) return false;
            append_step(decoded.steps, ArgumentStep{.kind = StepKind::none});
        } else {
            CRUCIBLE_LET_ELSE(step, take_argument(op, shape, position, counts, cursor, decoded.elements), false);
            append_step(decoded.steps, step);
        }
        ++position;
    }
    return cursor.input == op.num_inputs && cursor.scalar == op.num_scalars && cursor.list == op.num_lengths;
}

// The ops that read a tensor value on the host, by their names with the
// overload.  A Python branch or a Python number from a tensor value needs such
// a read, such as bool(x.sum() > 0), which runs aten::is_nonzero and then
// aten::_local_scalar_dense, or t.item().
inline constexpr ::fixy::FixedArray<::fixy::TextView, 5> kHostReadOpNames{
    ::fixy::TextView{"aten::_local_scalar_dense"}, ::fixy::TextView{"aten::item"}, ::fixy::TextView{"aten::is_nonzero"},
    ::fixy::TextView{"aten::equal"}, ::fixy::TextView{"aten::allclose"}};

// True when the op of the schema hash reads a tensor value on the host.
// Linear in kHostReadOpNames and their characters.
[[nodiscard]] static bool is_host_read(crucible::SchemaHash schema_hash) noexcept {
    for (::fixy::TextView const name : kHostReadOpNames) {
        if (schema_hash_of_name(name).value() == schema_hash) return true;
    }
    return false;
}

// The ops that write the running statistics of a batch norm with no write in
// their schema, by their names with the overload, in the order of
// crucible::kSilentWriterSchemas.  On the CPU, batch_norm runs native_batch_norm
// through _batch_norm_impl_index, and its schema states running_mean and
// running_var as Tensor?, not Tensor(a!).
inline constexpr ::fixy::FixedArray<::fixy::TextView, 6> kSilentWriterNames{
    ::fixy::TextView{"aten::native_batch_norm"},
    ::fixy::TextView{"aten::cudnn_batch_norm"},
    ::fixy::TextView{"aten::miopen_batch_norm"},
    ::fixy::TextView{"aten::batch_norm_gather_stats"},
    ::fixy::TextView{"aten::batch_norm_gather_stats_with_counts"},
    ::fixy::TextView{"aten::batch_norm_update_stats"}};
static_assert(
    [] consteval {
        for (::fixy::Index<6> const place : ::fixy::IndexRange<6>{}) {
            if (schema_hash_of_name(kSilentWriterNames.at(place)).value() != crucible::kSilentWriterSchemas.at(place))
                return false;
        }
        return true;
    }(),
    "each silent writer of the core has the hash of its name");

// True when the op writes the running statistics of a batch norm with no
// write in its schema: an op of kSilentWriterNames whose one bool
// argument, training, is true, and with an external input past the first.
// An absent optional tensor takes a NONE scalar slot and no input, so the
// first input is the input of the norm, and the inputs past it are the
// weight, the bias and the statistics that the call gives.  The record does
// not tell the running statistics from the weight and the bias, so an
// external weight with no statistics gives true too, and the forward runs
// eagerly.  A listed schema with another count of bool arguments gives true,
// because the bool scalar then does not name training.  Linear in the
// arguments of the schema, the scalars and the inputs of the op.
[[nodiscard]] static bool writes_statistics(RecordedOp const& op, ::fixy::View<ArgumentShape const> shapes) noexcept {
    if (!crucible::is_silent_writer(op.schema_hash)) return false;
    uint32_t bool_arguments = 0;
    for (ArgumentShape const& shape : shapes) {
        if (shape.is_bool) ++bool_arguments;
    }
    if (bool_arguments != 1) return true;
    bool is_training = false;
    for (uint32_t position = 0; position < op.num_scalars; ++position) {
        if (scalar_tag_at(op, position) == kTagBool && scalar_at(op, position) != 0) is_training = true;
    }
    bool has_external_operand = false;
    for (uint32_t position = 1; position < op.num_inputs; ++position) {
        if (is_external_input(op, position)) has_external_operand = true;
    }
    return is_training && has_external_operand;
}

// True when the schema writes an argument.  Linear in the arguments.
[[nodiscard]] static bool writes_any_argument(::fixy::View<ArgumentShape const> shapes) noexcept {
    for (ArgumentShape const& shape : shapes) {
        if (shape.is_written) return true;
    }
    return false;
}

// Whether an op writes an input of an external slot: an argument, a
// parameter or a buffer.
enum class InputWrite : uint8_t {
    // The op writes no external input.
    none,
    // The op writes an external input.
    external,
    // The inputs of the record do not align with the arguments of the schema:
    // an op past the caps of a copy, two lists of tensors, or a count that does
    // not match.
    unknown,
};

// The external write of an op.  The tensor arguments of the schema take the
// inputs of the op in order, as decode_arguments binds them, and a list of
// tensors takes one input for each of its tensors.  With one list, the list
// takes the inputs that the other tensor arguments leave.  So the written
// argument names its inputs, and the plan marks each external input.  An op
// that writes an internal slot, such as relu_ on an activation, writes no
// external input.  Linear in the arguments of the schema and the inputs.
[[nodiscard]] static InputWrite external_write_of(RecordedOp const& op,
                                                  ::fixy::View<ArgumentShape const> shapes) noexcept {
    if (op.is_refused != 0) return InputWrite::unknown;
    const ArgumentSet absent = absent_arguments_of(op);
    uint32_t tensors = 0;
    uint32_t lists = 0;
    uint32_t argument = 0;
    for (ArgumentShape const& shape : shapes) {
        if (shape.is_tensor_list)
            ++lists;
        else if (is_tensor_argument(shape) && !is_absent(absent, argument))
            ++tensors;
        ++argument;
    }
    const uint32_t input_count = op.num_inputs;
    if (lists > 1 || input_count < tensors) return InputWrite::unknown;
    // The inputs of the one list.
    const uint32_t spare = input_count - tensors;
    if (lists == 0 && spare != 0) return InputWrite::unknown;
    uint32_t next_input = 0;
    argument = 0;
    for (ArgumentShape const& shape : shapes) {
        const bool is_one_tensor = is_tensor_argument(shape) && !is_absent(absent, argument);
        ++argument;
        const uint32_t taken = shape.is_tensor_list ? spare : uint32_t{is_one_tensor};
        for (uint32_t element = 0; element < taken; ++element) {
            if (next_input >= input_count) return InputWrite::unknown;
            if (shape.is_written && is_external_input(op, next_input)) return InputWrite::external;
            ++next_input;
        }
    }
    return next_input == input_count ? InputWrite::none : InputWrite::unknown;
}

// The generator that an operator can draw random numbers from.
enum class DrawSource : uint8_t {
    // None: the operator draws nothing, or it decomposes into other ops, and
    // each of them has a source of its own.
    none,
    // The default generator of the device of its tensors.
    default_generator,
    // A generator among its arguments, and the record does not hold which one.
    argument,
};

// True when the record tells that each tensor of the op is on the CPU.  An op
// that a copy cannot hold gives false.  Linear in the records of the op.
[[nodiscard]] static bool is_on_cpu(RecordedOp const& op) noexcept {
    if (op.is_refused != 0) return false;
    for (uint32_t position = 0; position < op.num_inputs; ++position) {
        if (input_meta_of(op, position).device_type != crucible::DeviceType::CPU) return false;
    }
    for (uint32_t position = 0; position < op.num_outputs; ++position) {
        if (output_meta_of(op, position).device_type != crucible::DeviceType::CPU) return false;
    }
    return true;
}

// False when the op drew no random number in the followed forward, and true
// when it drew one or when nothing tells that it did not.  PyTorch gives a
// source to an operator whatever its arguments are, such as an attention with
// a dropout of 0.  The forward tells of the default generator of the CPU only.
// So an op on another device and an op with a generator among its arguments
// give true.  can_draw becomes true for an op with a source.  Linear in the
// records of the op.
[[nodiscard]] static bool draws_in_forward(RecordedOp const& op, DrawSource source, ForwardDraws forward,
                                           bool& can_draw) noexcept {
    if (source == DrawSource::none) return false;
    can_draw = true;
    return source == DrawSource::argument || forward == ForwardDraws::some || !is_on_cpu(op);
}

// True for the detach_ at the end of torch.tensor and of new_tensor: an op detach_
// whose argument has the slot of the argument of a lift_fresh.  Linear in the ops.
[[nodiscard]] static bool ends_made_tensor(CopiedRegion const& region, RecordedOp const& op) noexcept {
    if (op.schema_hash != kDetachHash || op.num_inputs != 1) return false;
    for (OpHead const& other : region.ops.heads()) {
        if (other.schema_hash == kLiftFreshHash && other.num_inputs == 1
            && input_slot_of(region.ops.op_of(other), 0) == input_slot_of(op, 0))
            return true;
    }
    return false;
}

// Whether an op has a kernel or a fallback at each key of the dispatcher at which a
// replay looks for another kernel (KernelPlaces).  PyTorch registers a fallback for each
// key above the CPU, and a library registers into the same table, so the prepare asks.
struct KernelPresence {
    bool backend_select = false;
    bool autograd = false;
    bool inplace_or_view = false;
    bool cpu = false;

    [[nodiscard]] constexpr bool is_whole() const noexcept {
        return backend_select && autograd && inplace_or_view && cpu;
    }
};

// What the dispatcher and the followed forward tell of one op.
struct OperatorFacts {
    // The schema hash names an operator of the dispatcher.
    bool has_operator = false;
    // The op drew random numbers in the followed forward (draws_in_forward).
    bool draws_random = false;
    // The sizes of an output depend on the values of the inputs.
    bool has_dynamic_shape = false;
    // The op ends the make of a tensor from data of Python (ends_made_tensor).
    bool ends_made_tensor = false;
    KernelPresence kernels{};
};

// The outcome of the facts of one op for the scan of scan_refused_ops:
// HOST_READ, RANDOM, MUTATES_INPUT, DYNAMIC_SHAPE, MISSING_KERNEL or DONE.  Only an op
// of depth zero gives MISSING_KERNEL, because a plan holds no other one.  A forward can read
// a size of an output as a Python number, as x.nonzero().size(0) does, and no
// op tells it.  So an op whose sizes depend on its inputs gives DYNAMIC_SHAPE,
// also when the forward reads no size.
//
// An op of depth zero whose inputs do not align with its schema passes, and
// check_calls refuses it, because the decode of its arguments refuses the same
// shapes.  No check refuses a nested op later, so a nested op whose inputs do
// not align with its schema and whose schema writes an argument gives
// MUTATES_INPUT.  A nested op can write an input that its op of depth zero
// states no write of, as native_batch_norm writes the running statistics of
// batch_norm in training mode (writes_statistics).  The detach_ of a tensor that
// Python code made writes no byte, and the plan holds that tensor.  Linear in the
// arguments of the schema and the inputs.
[[nodiscard]] static uint32_t refusal_of(RecordedOp const& op, OpDepth depth, OperatorFacts facts,
                                         ::fixy::View<ArgumentShape const> shapes) noexcept {
    if (is_host_read(op.schema_hash)) return CRUCIBLE_REPLAY_HOST_READ;
    if (!facts.has_operator) return CRUCIBLE_REPLAY_DONE;
    if (facts.draws_random) return CRUCIBLE_REPLAY_RANDOM;
    const InputWrite write = external_write_of(op, shapes);
    const bool is_unknown_write =
        depth == OpDepth::nested && write == InputWrite::unknown && writes_any_argument(shapes);
    const bool is_external_write = write == InputWrite::external && !facts.ends_made_tensor;
    if (is_external_write || is_unknown_write || writes_statistics(op, shapes)) return CRUCIBLE_REPLAY_MUTATES_INPUT;
    if (facts.has_dynamic_shape) return CRUCIBLE_REPLAY_DYNAMIC_SHAPE;
    return depth == OpDepth::top && !facts.kernels.is_whole() ? CRUCIBLE_REPLAY_MISSING_KERNEL : CRUCIBLE_REPLAY_DONE;
}

// DONE when a replay can run each op of the region, else the outcome of the
// first op that it refuses, with that op in refused_op:
// HOST_READ for a read of a tensor value on the host, RANDOM for an op that
// draws random numbers, MUTATES_INPUT for an op that writes an external slot,
// and DYNAMIC_SHAPE for an op whose output sizes depend on values, each at any
// depth, and MISSING_KERNEL for an op of depth zero with no kernel at a watched
// key.  refusal_at gives the outcome of one op at its depth (refusal_of).
// An op with no operator of the dispatcher passes the scan, and check_calls
// refuses it after.  Linear in the ops of the region and their arguments.
template <class RefusalAt>
[[nodiscard]] static uint32_t scan_refused_ops_with(CopiedRegion const& region, RefusedOp& refused_op,
                                                    RefusalAt&& refusal_at) {
    for (OpHead const& head : region.ops.heads()) {
        const uint32_t outcome = refusal_at(region.ops.op_of(head), OpDepth::top);
        if (outcome != CRUCIBLE_REPLAY_DONE) {
            refused_op = refused_op_of(head);
            return outcome;
        }
    }
    for (OpHead const& head : region.nested.heads()) {
        const uint32_t outcome = refusal_at(region.nested.op_of(head), OpDepth::nested);
        if (outcome != CRUCIBLE_REPLAY_DONE) {
            refused_op = refused_op_of(head);
            return outcome;
        }
    }
    return CRUCIBLE_REPLAY_DONE;
}

// The ops that read the storage behind an argument, and not only its elements.  They
// can give elements for an argument with none, such as x[:, :0].as_strided(...).
// Each other view of a tensor with no element has none.
inline constexpr ::fixy::FixedArray<::fixy::TextView, 5> kStorageReadOpNames{
    ::fixy::TextView{"aten::as_strided"}, ::fixy::TextView{"aten::as_strided_copy"},
    ::fixy::TextView{"aten::as_strided_scatter"}, ::fixy::TextView{"aten::_reshape_alias"},
    ::fixy::TextView{"aten::_reshape_alias_copy"}};

// True for an op of kStorageReadOpNames with an input that has no element.  Such an
// input has no slot, so the plan does not know which storage the op reads.  Linear in
// the names and the inputs.
[[nodiscard]] static bool reads_storage_of_empty(RecordedOp const& op) noexcept {
    bool has_empty_input = false;
    for (uint32_t position = 0; position < op.num_inputs; ++position)
        has_empty_input = has_empty_input || has_no_element(input_meta_of(op, position));
    if (!has_empty_input) return false;
    for (::fixy::TextView const name : kStorageReadOpNames) {
        if (schema_hash_of_name(name).value() == op.schema_hash) return true;
    }
    return false;
}

// ARGUMENT_KIND when an op of the region is refused by its copy or reads the storage
// behind a tensor with no element, or HIDDEN_TENSOR when the op has a tensor that no
// record names, with that op in refused_op.  NO_REGION for a region with no plan or
// no op, or an input or an output past the slots of its plan that has an element, else
// DONE.  Linear in the ops and their records.
[[nodiscard]] static uint32_t check_region_slots(CopiedRegion const& region, RefusedOp& refused_op) noexcept {
    for (OpHead const& head : region.ops.heads()) {
        if (head.is_refused != 0 || reads_storage_of_empty(region.ops.op_of(head))) {
            refused_op = refused_op_of(head);
            return head.hides_tensor != 0 ? CRUCIBLE_REPLAY_HIDDEN_TENSOR : CRUCIBLE_REPLAY_ARGUMENT_KIND;
        }
    }
    if (!region.has_plan || region.ops.size() == 0) return CRUCIBLE_REPLAY_NO_REGION;
    for (OpHead const& head : region.ops.heads()) {
        const RecordedOp op = region.ops.op_of(head);
        for (uint32_t position = 0; position < op.num_inputs; ++position) {
            if (is_wrapped_input(op, position)) continue;
            if (value_slot_of(input_slot_of(op, position), input_meta_of(op, position), region.slot_count).is_none())
                return CRUCIBLE_REPLAY_NO_REGION;
        }
        for (uint32_t position = 0; position < op.num_outputs; ++position) {
            if (value_slot_of(output_slot_of(op, position), output_meta_of(op, position), region.slot_count).is_none())
                return CRUCIBLE_REPLAY_NO_REGION;
        }
    }
    return CRUCIBLE_REPLAY_DONE;
}

// DONE when each op of depth zero has its tensors on the CPU and is_callable
// gives true for it, else ARGUMENT_KIND, with the first other op in refused_op.
// Linear in the ops and their records.
//
// A replay calls each kernel at the CPU key (run_kernels), and a kernel of the
// CPU reads the address of a tensor as an address of the host.  So a region with
// a tensor on another device gets no plan.
template <class IsCallable>
[[nodiscard]] static uint32_t check_calls_with(CopiedRegion const& region, RefusedOp& refused_op,
                                               IsCallable&& is_callable) {
    for (OpHead const& head : region.ops.heads()) {
        const RecordedOp op = region.ops.op_of(head);
        if (is_on_cpu(op) && is_callable(op)) continue;
        refused_op = refused_op_of(head);
        return CRUCIBLE_REPLAY_ARGUMENT_KIND;
    }
    return CRUCIBLE_REPLAY_DONE;
}

// The place of each tensor argument of an op in its boxed stack, which holds
// one value for each step.  Linear in the arguments.
[[nodiscard]] static ::fixy::FixedList<TensorBinding, kReplayMaxTensors>
tensor_bindings_of(DecodedArguments const& decoded) noexcept {
    ::fixy::FixedList<TensorBinding, kReplayMaxTensors> bindings{};
    uint32_t position = 0;
    for (ArgumentStep const& step : decoded.steps.view()) {
        if (step.kind == StepKind::tensor)
            append_below_cap(bindings, TensorBinding{.position = position, .input = step.index});
        ++position;
    }
    return bindings;
}

// The place of each tensor in the lists of tensors of an op.  An element that
// is None has no binding, and it stays empty in each call.  Linear in the
// arguments and the elements.
[[nodiscard]] static ::fixy::FixedList<ElementBinding, kReplayMaxTensors>
element_bindings_of(DecodedArguments const& decoded) noexcept {
    ::fixy::FixedList<ElementBinding, kReplayMaxTensors> bindings{};
    uint32_t position = 0;
    for (ArgumentStep const& step : decoded.steps.view()) {
        const bool is_list = step.kind == StepKind::tensor_list || step.kind == StepKind::optional_tensor_list;
        for (uint32_t element = 0; is_list && element < step.length; ++element) {
            const uint32_t input = *decoded.elements.get(step.index + element).expect("an element of the list");
            if (input == kNoInput) continue;
            append_below_cap(bindings, ElementBinding{.position = position, .element = element, .input = input});
        }
        ++position;
    }
    return bindings;
}

// No position among the bound tensors of a plan (take_bound_sources).
inline constexpr uint32_t kNoPosition = UINT32_MAX;

// The position of the bound tensor of each input of one op, or kNoPosition for an input that
// is no bound tensor.
using InputPositions = ::fixy::FixedArray<uint32_t, kReplayMaxTensors>;

// The bindings of the op at an index whose input is no bound tensor.  put(binding, position)
// puts the bound tensor at a position into the place of each other binding.  ops holds the
// positions of each op.  Linear in the bindings.
template <class Binding, class Put>
[[nodiscard]] static ::fixy::FixedList<Binding, kReplayMaxTensors>
place_bound_tensors(::fixy::FixedList<Binding, kReplayMaxTensors> const& bindings,
                    ::fixy::HeapArray<InputPositions, ::fixy::WithHolder> const& ops, std::size_t index, Put&& put) {
    InputPositions const& inputs = *ops.get(index).expect("each op of the region has its inputs");
    ::fixy::FixedList<Binding, kReplayMaxTensors> others{};
    for (Binding const& binding : bindings.view()) {
        const uint32_t position = inputs.at(tensor_index(binding.input));
        if (position == kNoPosition)
            append_below_cap(others, binding);
        else
            put(binding, position);
    }
    return others;
}

// True when an output of the op is the value of the input at input: the slot
// and the view of the two are equal.  Linear in the outputs.
[[nodiscard]] static bool has_output_of_input(RecordedOp const& op, uint32_t input) noexcept {
    for (uint32_t position = 0; position < op.num_outputs; ++position) {
        if (output_slot_of(op, position) == input_slot_of(op, input)
            && has_same_view(output_meta_of(op, position), input_meta_of(op, input)))
            return true;
    }
    return false;
}

// True when each argument that the op writes keeps its view.  An op such as
// t_ or resize_ changes the sizes, the strides or the storage of its own
// argument.  The tensor of the value would then name other elements, and an op
// that reads the value later would read them.  The record gives the view of an
// argument before the op, and the view of the result after it, so a written
// argument that comes back as a result with an equal view kept it.  An op that
// writes an argument and does not give it back gives false, so an op that
// writes a list of tensors does too.  decoded holds the step of each argument
// of shapes (decode_arguments).  Linear in the arguments and the outputs.
[[nodiscard]] static bool keeps_written_views(RecordedOp const& op, ::fixy::View<ArgumentShape const> shapes,
                                              DecodedArguments const& decoded) noexcept {
    uint32_t argument = 0;
    for (ArgumentStep const& step : decoded.steps.view()) {
        const bool is_written = shapes.get(argument).expect("each argument has one step")->is_written;
        const bool is_list = step.kind == StepKind::tensor_list || step.kind == StepKind::optional_tensor_list;
        if (is_written && (is_list || (step.kind == StepKind::tensor && !has_output_of_input(op, step.index))))
            return false;
        ++argument;
    }
    return true;
}

// True when an input of the op has the negative or the conjugate bit.
// PyTorch applies the bit in a fallback above the CPU key, so a kernel that a
// replay calls at the CPU key would read the bytes with no sign change and no
// conjugate.  Linear in the inputs.
[[nodiscard]] static bool has_value_bit_input(RecordedOp const& op) noexcept {
    for (uint32_t position = 0; position < op.num_inputs; ++position) {
        const crucible::TensorMeta meta = input_meta_of(op, position);
        if (meta.flags.is_neg() || meta.flags.is_conj()) return true;
    }
    return false;
}

// The lane of an axis below the rank of a tensor of a supported kind.  The mint
// bounds the rank by kMaxTensorNDim.
[[nodiscard]] static ::fixy::Index<crucible::kMaxTensorNDim> lane_of_axis(uint8_t axis) noexcept {
    return ::fixy::Index<crucible::kMaxTensorNDim>::check(axis).expect("an axis below the rank cap");
}

// Writes the sizes or the strides of a tensor of a supported kind into the
// first lanes.  Linear in the run.
static void fill_place_lanes(PlaceLanes& lanes, ::fixy::View<int64_t const> run) noexcept {
    uint8_t axis = 0;
    for (const int64_t extent : run) {
        lanes.set(lane_of_axis(axis), extent);
        ++axis;
    }
}

// True when the first lanes hold the run.  The compare reads each lane of the
// tensor where it stands, so no copy of the lanes exists.  Linear in the run.
[[nodiscard]] static bool holds_place_lanes(PlaceLanes const& lanes, ::fixy::View<int64_t const> run) noexcept {
    uint8_t axis = 0;
    for (const int64_t extent : run) {
        if (lanes.at(lane_of_axis(axis)) != extent) return false;
        ++axis;
    }
    return true;
}

// The own scalars of the place of a tensor of a supported kind: the rank, the
// storage offset, the negative and the conjugate bit, and the gradient state.
// The region writes the element type, the device and the layout, which are
// enums of PyTorch.  O(1).
[[nodiscard]] static PlaceScalars own_scalars_of(SupportedTensor const& tensor) noexcept {
    PlaceScalars scalars{};
    scalars.storage_offset = tensor.storage_offset();
    scalars.ndim = tensor.rank();
    scalars.value_bits = static_cast<uint8_t>((tensor.is_neg() ? crucible::meta_flags::IS_NEG : 0)
                                              | (tensor.is_conj() ? crucible::meta_flags::IS_CONJ : 0));
    scalars.grad_bits = tensor.gradient_bits();
    return scalars;
}

// One tensor that the program holds and that a plan reads: its position among the bound
// tensors, its facts at the prepare (with_tensor_facts), and in the lanes its sizes and right
// after them its strides.  Each other lane holds zero.  Each call compares the tensor with its
// row (holds_each_row).
inline constexpr uint32_t kRowLanes = 2 * crucible::kMaxTensorNDim;
struct alignas(64) BoundRow {
    TensorFacts facts{};
    uint32_t position = 0;
    uint32_t pad0 = 0;
    ::fixy::FixedArray<int64_t, kRowLanes> lanes{};
    ::fixy::FixedArray<uint64_t, 3> pad1{};
};

// The checked lane of a row.  The rank of a tensor with facts is at most kMaxTensorNDim.
[[nodiscard]] CRUCIBLE_INLINE static ::fixy::Index<kRowLanes> row_lane(uint32_t lane) noexcept {
    return ::fixy::Index<kRowLanes>::check(lane).expect("a lane below twice the rank cap");
}

// The row of each bound tensor at the positions, in their order.  with_facts(position, body)
// gives body the facts, the sizes and the strides of the tensor at a position, and false for a
// tensor with no facts.  Each source of a plan has facts.  Linear in the positions and the ranks.
template <class WithFacts>
[[nodiscard]] static ::fixy::HeapArray<BoundRow>
build_rows(::fixy::HeapArray<uint32_t, ::fixy::WithHolder> const& positions, ::foundation::effects::Alloc alloc,
           WithFacts&& with_facts) {
    return ::fixy::mint_heap_array_with<BoundRow>(
        alloc, ::fixy::HeapCount<BoundRow>::expect_fits(positions.size(), "the rows of a plan fit a layout"),
        [&positions, &with_facts](std::size_t index) noexcept {
            BoundRow row{.position = *positions.get(index).expect("a position for each row")};
            const bool has_facts =
                with_facts(row.position, [&row](TensorFacts const& facts, ::fixy::View<int64_t const> sizes,
                                                ::fixy::View<int64_t const> strides) noexcept {
                    row.facts = facts;
                    uint32_t lane = 0;
                    for (const int64_t size : sizes)
                        row.lanes.set(row_lane(lane++), size);
                    for (const int64_t stride : strides)
                        row.lanes.set(row_lane(lane++), stride);
                    return true;
                });
            CRUCIBLE_FATAL_INVARIANT(has_facts);
            return row;
        });
}

// True when a row holds the facts, the sizes and the strides of its tensor of now.  The rank
// is one of the facts, so the two name the same lanes.  Most tensors have one axis or two, so
// the loops take one extent at a time.  Linear in the rank.
[[nodiscard]] CRUCIBLE_INLINE static bool holds_row(BoundRow const& row, TensorFacts const& facts,
                                                    ::fixy::View<int64_t const> sizes,
                                                    ::fixy::View<int64_t const> strides) noexcept {
    if (!(facts == row.facts)) return false;
    uint32_t lane = 0;
#pragma GCC novector
    for (const int64_t size : sizes)
        if (row.lanes.at(row_lane(lane++)) != size) return false;
#pragma GCC novector
    for (const int64_t stride : strides)
        if (row.lanes.at(row_lane(lane++)) != stride) return false;
    return true;
}

// The rows between the ask for the memory of a row and its turn, and the most rows of a plan
// that asks for nothing (holds_each_row).
inline constexpr std::size_t kRowsAhead = 4;
inline constexpr std::size_t kFewRows = 32;

// True when each bound tensor of a plan has the facts of its row.  with_facts is the one of
// build_rows.
//
// A row names a tensor, and the tensor names its storage and its autograd metadata.  The
// kernels of a large model leave none of them in the cache.  So ask_tensor(position) asks the
// cache for the tensor of a row, and ask_parts(position), which reads the tensor, asks for the
// objects that it names.  Each has kRowsAhead rows of time to come.  A model with few weights
// has small kernels, which leave them in the cache, so its walk asks for nothing.  Linear in
// the rows and the ranks.
template <class AskTensor, class AskParts, class WithFacts>
[[nodiscard]] static bool holds_each_row(::fixy::View<BoundRow const> rows, AskTensor&& ask_tensor,
                                         AskParts&& ask_parts, WithFacts&& with_facts) noexcept {
    const bool is_large = rows.size() > kFewRows;
    for (std::size_t index = 0; is_large && index < 2 * kRowsAhead; ++index)
        for (auto const early : rows.get(index))
            ask_tensor(early->position);
    for (std::size_t index = 0; is_large && index < kRowsAhead; ++index)
        for (auto const early : rows.get(index))
            ask_parts(early->position);
    std::size_t index = 0;
    for (BoundRow const& row : rows) {
        if (is_large) {
            for (auto const later : rows.get(index + 2 * kRowsAhead))
                ask_tensor(later->position);
            for (auto const next : rows.get(index + kRowsAhead))
                ask_parts(next->position);
        }
        if (!with_facts(row.position, [&row](TensorFacts const& facts, ::fixy::View<int64_t const> sizes,
                                             ::fixy::View<int64_t const> strides) noexcept {
                return holds_row(row, facts, sizes, strides);
            }))
            return false;
        ++index;
    }
    return true;
}

// The facts of one tensor of a call that the binding of a source reads: the
// key of its storage, its record and its place, or none for a tensor that a
// record cannot describe.
struct CallTensorFacts {
    ::fixy::Option<::fixy::AddressKey> storage{::fixy::none};
    crucible::TensorMeta layout{};
    TensorPlace place{};
    // The count of the tensors that hold the storage (fill_storage_holders).
    uint64_t storage_holders = 0;
    bool is_described = false;
};

// The values that an op reads or makes, each one time.  A wrapped number has
// no value.  Quadratic in the inputs and the outputs, which are few.
[[nodiscard]] static OpValueList values_of(RecordedOp const& op, OpValues const& values) noexcept {
    OpValueList listed{};
    for (uint32_t position = 0; position < op.num_inputs; ++position) {
        if (is_wrapped_input(op, position)) continue;
        const uint32_t value = values.inputs.at(tensor_index(position));
        if (!listed.view().contains(value)) append_below_cap(listed, value);
    }
    for (uint32_t position = 0; position < op.num_outputs; ++position) {
        const uint32_t value = values.outputs.at(tensor_index(position));
        if (!listed.view().contains(value)) append_below_cap(listed, value);
    }
    return listed;
}

// The mark of a value that no op releases.
inline constexpr uint32_t kNoOp = UINT32_MAX;

// True for an op that reads and gives a tensor with the storage of a returned tensor.  A view
// op of this kind makes that tensor, or the base of it.  Linear in the outputs times the
// inputs and the returned tensors.
[[nodiscard]] static bool is_view_of_result(RecordedOp const& op,
                                            ::fixy::HeapArray<BoundResult> const& results) noexcept {
    for (uint32_t output = 0; output < op.num_outputs; ++output) {
        const uint32_t slot = output_slot_of(op, output);
        bool is_returned = false;
        for (BoundResult const& result : results)
            is_returned = is_returned || result.slot == ::fixy::some(crucible::SlotId{slot});
        for (uint32_t input = 0; is_returned && input < op.num_inputs; ++input) {
            if (input_slot_of(op, input) == slot) return true;
        }
    }
    return false;
}

// True when an input of an op has the slot and the view of its output at a position, and another
// request for a gradient.  An op that writes in place with grad mode on is one, and so is
// detach_.  Its output is the tensor of that input, so one tensor is two values.  Linear in the
// inputs.
[[nodiscard]] static bool changes_request(RecordedOp const& op, uint32_t output) noexcept {
    const crucible::TensorMeta made = output_meta_of(op, output);
    for (uint32_t input = 0; input < op.num_inputs; ++input) {
        const crucible::TensorMeta read = input_meta_of(op, input);
        if (input_slot_of(op, input) == output_slot_of(op, output) && has_same_view(read, made)
            && read.requires_grad != made.requires_grad)
            return true;
    }
    return false;
}

// Fills asking and checked of the values of an op (OpValues).  Each view of a tensor that asks
// for a gradient asks too, and so does each new tensor that the forward made with grad mode on.
// Linear in the outputs times the inputs.
static void take_output_requests(RecordedOp const& op, OpValues& values) noexcept {
    for (uint32_t output = 0; output < op.num_outputs; ++output) {
        const ::fixy::Index<kReplayMaxTensors> place = tensor_index(output);
        const bool is_asking = output_meta_of(op, output).requires_grad;
        if (is_asking) values.asking.set(place);
        if (is_asking || changes_request(op, output)) values.checked.set(place);
    }
}

// Tells each op whether it makes a view of a returned tensor (is_view_of_result) and
// the requests of its outputs (take_output_requests), and
// lists for it the values that no later op reads or makes, into the
// released of its values.  A value that the forward returns is in no list.
// A view and its base are two values, and each tensor holds its storage by
// itself.  So the storage lives until the last op of its last view, also when
// the tensor of the base goes before.  Linear in the ops and the values.
static void list_released_values(CopiedRegion const& region, BoundSources& sources,
                                 ::foundation::effects::Alloc alloc) noexcept {
    ::fixy::HeapArray<uint32_t> last_ops =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of_width(sources.value_count), kNoOp);
    uint32_t op_index = 0;
    for (OpHead const& head : region.ops.heads()) {
        const OpValueList used = values_of(region.ops.op_of(head),
                                           *sources.ops.get(op_index).expect("each op of the region has its values"));
        for (uint32_t const value : used.view())
            last_ops.set(value, op_index);
        ++op_index;
    }
    for (BoundResult const& result : sources.results)
        last_ops.set(result.value, kNoOp);
    op_index = 0;
    for (OpHead const& head : region.ops.heads()) {
        const RecordedOp op = region.ops.op_of(head);
        OpValues values = *sources.ops.get(op_index).expect("each op of the region has its values");
        const OpValueList used = values_of(op, values);
        for (uint32_t const value : used.view()) {
            if (*last_ops.get(value).expect("a value below the count of the values") == op_index)
                append_below_cap(values.released, value);
        }
        values.views_result = is_view_of_result(op, sources.results);
        take_output_requests(op, values);
        sources.ops.set(op_index, values);
        ++op_index;
    }
}

// The positions of the bound tensors that take_bound_sources took, in the order of their
// values.  positions holds one for each value, or kNoPosition.  Linear in the values.
[[nodiscard]] static ::fixy::HeapArray<uint32_t> list_taken_positions(::fixy::HeapArray<uint32_t> const& positions,
                                                                      ::foundation::effects::Alloc alloc) noexcept {
    uint32_t count = 0;
    for (uint32_t const position : positions)
        count += position == kNoPosition ? 0 : 1;
    ::fixy::HeapArray<uint32_t> taken =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of_width(count), kNoPosition);
    uint32_t row = 0;
    for (uint32_t const position : positions) {
        if (position == kNoPosition) continue;
        taken.set(row, position);
        ++row;
    }
    return taken;
}

// The position of the bound tensor of each input of each op, from the position of each value
// (take_bound_sources).  Linear in the inputs.
[[nodiscard]] static ::fixy::HeapArray<InputPositions>
list_input_positions(CopiedRegion const& region, ::fixy::HeapArray<OpValues> const& ops,
                     ::fixy::HeapArray<uint32_t> const& positions, ::foundation::effects::Alloc alloc) noexcept {
    return ::fixy::mint_heap_array_with<InputPositions>(
        alloc, ::fixy::HeapCount<InputPositions>::expect_fits(ops.size(), "the inputs of the ops fit a layout"),
        [&region, &ops, &positions](std::size_t index) noexcept {
            const RecordedOp op = region.ops.op_of(*region.ops.heads().get(index).expect("an op of the region"));
            OpValues const& values = *ops.get(index).expect("each op of the region has its values");
            InputPositions inputs{};
            for (uint32_t input = 0; input < op.num_inputs; ++input) {
                const uint32_t value = values.inputs.at(tensor_index(input));
                inputs.set(tensor_index(input), is_wrapped_input(op, input)
                                                    ? kNoPosition
                                                    : *positions.get(value).expect("a value of the region"));
            }
            return inputs;
        });
}

// The bound tensors of a plan that no call puts into the table of the values
// (take_bound_sources): the position of the one of each input of each op, and the positions of
// all of them, each one time.
struct BoundPlaces {
    ::fixy::HeapArray<InputPositions, ::fixy::WithHolder> inputs;
    ::fixy::HeapArray<uint32_t, ::fixy::WithHolder> taken;
};

// Takes each bound tensor that the forward does not return out of the sources of a plan, and
// gives their places.  The plan holds these tensors in the arguments of its ops (pack_ops),
// so a call puts none of them into the table of the values.  sources keeps the tensor
// arguments of the forward and the bound tensors that it returned (bind_results).
//
// An op can make the value of a bound tensor too, such as a slice of a weight with each of its
// rows.  The two tensors name the same bytes in the same way and ask for a gradient alike
// (RegionValues), so each op of the value reads the bound tensor.  The table takes the one that
// the op made, and the last op of the value releases it.  No op releases the value of another
// bound tensor.  A detached alias of a weight that asks for a gradient is another value, and an
// op that read the alias reads it from the table.  Linear in the sources, the values and the
// tensors of the ops.
[[nodiscard]] static BoundPlaces take_bound_sources(CopiedRegion const& region, uint32_t n_bound, BoundSources& sources,
                                                    ::foundation::effects::Alloc alloc) noexcept {
    const auto value_count = ::fixy::HeapCount<uint8_t>::of_width(sources.value_count);
    ::fixy::HeapArray<uint8_t> is_returned = ::fixy::mint_heap_array(alloc, value_count, uint8_t{0});
    for (BoundResult const& result : sources.results)
        is_returned.set(result.value, uint8_t{1});
    ::fixy::HeapArray<uint32_t> positions =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of_width(sources.value_count), kNoPosition);
    uint32_t n_kept = 0;
    for (uint32_t index = 0; index < sources.count; ++index) {
        const SlotSource source = *sources.sources.get(index).expect("a source below the count");
        const bool is_kept = source.position >= n_bound || source.is_alias
                          || *is_returned.get(source.value).expect("a value of the region") != 0;
        if (!is_kept) {
            positions.set(source.value, source.position);
            continue;
        }
        sources.sources.set(n_kept, source);
        ++n_kept;
    }
    sources.count = n_kept;
    // The first array has a place for each input of the region.
    ::fixy::HeapArray<SlotSource> kept = ::fixy::mint_heap_array_with<SlotSource>(
        alloc, ::fixy::HeapCount<SlotSource>::of_width(n_kept), [&sources](std::size_t index) noexcept {
            return *sources.sources.get(index).expect("a source below the count");
        });
    sources.sources = std::move(kept);
    ::fixy::HeapArray<uint8_t> is_made = ::fixy::mint_heap_array(alloc, value_count, uint8_t{0});
    std::size_t op_index = 0;
    for (OpHead const& head : region.ops.heads()) {
        OpValues const& values = *sources.ops.get(op_index).expect("each op of the region has its values");
        for (uint32_t output = 0; output < head.num_outputs; ++output)
            is_made.set(values.outputs.at(tensor_index(output)), uint8_t{1});
        ++op_index;
    }
    for (op_index = 0; op_index < sources.ops.size(); ++op_index) {
        OpValues values = *sources.ops.get(op_index).expect("each op of the region has its values");
        OpValueList released{};
        for (uint32_t const value : values.released.view()) {
            const bool is_bound = *positions.get(value).expect("a value of the region") != kNoPosition;
            if (!is_bound || *is_made.get(value).expect("a value of the region") != 0)
                append_below_cap(released, value);
        }
        values.released = released;
        sources.ops.set(op_index, values);
    }
    return {.inputs = list_input_positions(region, sources.ops, positions, alloc),
            .taken = list_taken_positions(positions, alloc)};
}

// The record of the tensor with no element at a position of an op, with the storage that
// it had in the followed forward, or none when the watch did not meet it.  position
// counts the inputs and then the outputs.  Such a tensor has no slot, so the generation
// of its storage tells which tensor it is (Vigil::find_watched_empty).
[[nodiscard]] static ::fixy::Option<crucible::TensorMeta> followed_empty_of(crucible::Vigil const& vigil,
                                                                            crucible::VigilFgCtx const& fg,
                                                                            RecordedOp const& op,
                                                                            uint32_t position) noexcept {
    crucible::TensorMeta meta = tensor_meta_of(op, position);
    CRUCIBLE_LET_ELSE(storage, vigil.find_watched_empty(fg, crucible::OpIndex{op.index}, position), ::fixy::none);
    if (!storage.is_known()) return ::fixy::none;
    meta.storage_generation = storage;
    return ::fixy::some(meta);
}

// Counts the tensors that hold the storage of a tensor into holders, and gives false for a
// tensor with no storage that the record path reads.
//
// The object of Python of a storage holds it too, and it is no tensor.  Each
// untyped_storage() makes that object, also one in the trace of the session itself, and
// the storage then keeps it.  So a buffer that nobody shares can have two holders.
[[nodiscard]] static bool fill_storage_holders(uint64_t& holders,
                                               ::fixy::Result<SupportedTensor, TensorKind> minted) noexcept {
    return std::move(minted).match(
        [&holders](SupportedTensor tensor) noexcept {
            if (!tensor.is_defined()) return false;
            holders = tensor.storage_use_count() - (tensor.has_storage_object() ? 1 : 0);
            return true;
        },
        [](TensorKind) noexcept { return false; });
}

// The position of the tensor of a call with the storage and the view of an input with no
// element, or none, such as for a tensor that the program holds in no buffer.  is_only is
// false when the op could have read another tensor: a second one of the call has both, or
// a tensor outside of the call holds the storage, such as an attribute or one on a
// logger.  The program can give that one rows, and no compare of the found one sees it.
// facts_at gives the facts of the tensor at a position.  Linear in the tensors of the
// call.
template <class FactsAt>
[[nodiscard]] static ::fixy::Option<StorageMatch>
find_empty_source(CallCounts counts, crucible::TensorMeta const& input, FactsAt&& facts_at) noexcept {
    ::fixy::Option<StorageMatch> found{::fixy::none};
    uint64_t sharing_tensors = 0;
    uint64_t holders = 0;
    for (uint32_t position = counts.made; position < counts.tensors; ++position) {
        if (counts.is_asked(position)) continue;
        const CallTensorFacts facts = facts_at(position);
        if (!facts.is_described || facts.layout.storage_generation != input.storage_generation) continue;
        ++sharing_tensors;
        holders = facts.storage_holders;
        if (!has_same_view(facts.layout, input)) continue;
        found = ::fixy::some(StorageMatch{.position = position, .is_only = found.is_none()});
    }
    CRUCIBLE_LET_ELSE(match, std::move(found), ::fixy::none);
    return ::fixy::some(
        StorageMatch{.position = match.position, .is_only = match.is_only && holders == sharing_tensors});
}

// What the sources of a region tell of one returned tensor: the source that is the tensor
// itself, and whether the tensor views the storage of a tensor of the call.
struct ReturnedMatch {
    ::fixy::Option<SlotSource> source{};
    bool is_outside = false;
};

// Notes the source of a slot for each returned tensor.  Linear in the returned tensors.
static void note_returned_source(::fixy::View<ReturnedTensor const> returned, crucible::SlotId slot,
                                 SlotSource const& source, ::fixy::HeapArray<ReturnedMatch>& matches) noexcept {
    std::size_t index = 0;
    for (ReturnedTensor const& tensor : returned) {
        ReturnedMatch match = *matches.get(index).expect("one match for each returned tensor");
        if (tensor.slot == ::fixy::some(slot)) match.is_outside = true;
        if (tensor.call_position == ::fixy::some(source.position)) match.source = ::fixy::some(source);
        matches.set(index, match);
        ++index;
    }
}

// The value of each returned tensor, into bound, and DONE.  A tensor that is no source and
// no value of an op gives OUTPUT.  So does a view of a tensor of the call: eager gives a
// view that shares the version counter of its base, and the view of a replay has a counter
// of its own, so autograd would not see a later write into the base.  Two returned tensors
// with one value give OUTPUT too, because a replay would give one object for the two.
// Quadratic in the returned tensors.
[[nodiscard]] static uint32_t bind_results(uint32_t slot_count, ::fixy::View<ReturnedTensor const> returned,
                                           ::fixy::HeapArray<ReturnedMatch> const& matches, RegionValues& values,
                                           BoundSources& bound) noexcept {
    std::size_t index = 0;
    for (ReturnedTensor const& tensor : returned) {
        ReturnedMatch match = *matches.get(index).expect("one match for each returned tensor");
        BoundResult result{.value = 0, .slot = tensor.slot};
        if (tensor.call_position.is_some()) {
            // An op can make a view with the view of its argument, which takes the
            // value of the argument.  So the result has a value of its own, and the
            // replay gives the tensor of the call back.
            CRUCIBLE_LET_ELSE(source, std::move(match.source), uint32_t{CRUCIBLE_REPLAY_OUTPUT});
            source.value = values.add_hidden();
            source.is_alias = false;
            bound.sources.set(bound.count, source);
            ++bound.count;
            result.value = source.value;
        } else {
            CRUCIBLE_LET_ELSE(slot, ::fixy::Option<crucible::SlotId>{tensor.slot}, uint32_t{CRUCIBLE_REPLAY_OUTPUT});
            if (match.is_outside || slot.raw() >= slot_count) return CRUCIBLE_REPLAY_OUTPUT;
            CRUCIBLE_LET_ELSE(value, values.find(slot.raw(), tensor.view), uint32_t{CRUCIBLE_REPLAY_OUTPUT});
            result.value = value;
        }
        for (BoundResult const& earlier : bound.results.view().window(0, index).expect("the results so far")) {
            if (earlier.value == result.value) return CRUCIBLE_REPLAY_OUTPUT;
        }
        bound.results.set(index, result);
        ++index;
    }
    return CRUCIBLE_REPLAY_DONE;
}

// Makes each source so far of the tensor at a position an alias, with the place that the tensor
// has now.  The forward read a tensor that it made before it asked for a gradient, and the one
// copy of the plan asks from now on.  No returned tensor has such a source
// (note_returned_source), because the forward returns no copy of the plan.  Linear in the
// sources.
static void turn_into_aliases(BoundSources& bound, uint32_t position, TensorPlace const& place) noexcept {
    for (uint32_t index = 0; index < bound.count; ++index) {
        SlotSource source = *bound.sources.get(index).expect("a source below the count");
        if (source.position != position) continue;
        source.is_alias = true;
        source.place = place;
        bound.sources.set(index, source);
    }
}

// The value of each input and each output of the ops, and the source of each
// value that no op makes, into out, and DONE.
//
// An input is the value that an op of depth zero before it read or made with
// the slot, the view and the gradient request of the input (RegionValues).  An
// input with no such value needs a source: the one tensor of the call whose storage
// is the storage that the last followed forward bound to the slot
// (Vigil::read_external_data), and whose view and request are those of the input.
// A tensor that asks also serves an input that does not (SlotSource::is_alias).
// No such tensor gives BINDING, such as a view that an op made below depth zero
// or outside of the record.  Two tensors of the storage give AMBIGUOUS, such
// as a buffer that views a parameter.  The slot of an input with no element tells no
// storage (value_slot_of), so the storage that it had in the followed forward tells its
// source (followed_empty_of, find_empty_source).  Each argument of the call must be a
// source.  Each returned tensor must be a source itself or a value that an op made, and
// one that is neither gives OUTPUT (bind_results).
//
// A tensor that the forward made from data (MakeWatch) can have ended since, and another
// one can have its address.  So the storage that the watch met in the slot tells it
// (Vigil::find_watched_storage, find_made), and never the address.  Its source is the copy
// of the plan, which nobody else can move, so that source has no storage to compare.  A
// result that is such a tensor gives OUTPUT, because eager gives a new one at each call.
//
// An asked tensor that no op takes has a source too, with a value that no op
// reads, because the forward read a fact of it, such as its sizes, or because it
// has the bytes of a bound tensor.  Each replay compares its place and its storage.
// A tensor that a record cannot describe has no place and gives BINDING.
//
// live_key_of gives the key of the address that the Vigil gives for a slot,
// storage_at the storage key of the tensor at a position of the call, facts_at
// its facts, and are_same tells whether two positions hold one tensor.  find_made gives
// the position of the made tensor with a storage, or none.  try_ask_gradient_at makes the copy
// at a position ask for a gradient, because the maker of a tensor sets its request after the
// copy of its bytes.  It gives false for a copy that cannot ask in the mode of the caller.
// counts tells how the positions of the call divide (CallTensors).  Linear in the tensors of
// the call, in the inputs of the ops times the views of one slot and the made tensors, and in
// the asked tensors times the sources.
template <class LiveKeyOf, class StorageAt, class FactsAt, class AreSame, class FindMade, class TryAskGradientAt>
[[nodiscard]] static uint32_t
bind_sources_with(CopiedRegion const& region, CallCounts counts, ::fixy::View<ReturnedTensor const> returned,
                  crucible::Vigil& vigil, crucible::VigilFgCtx const& fg, ::foundation::effects::Alloc alloc,
                  BoundSources& out, LiveKeyOf&& live_key_of, StorageAt&& storage_at, FactsAt&& facts_at,
                  AreSame&& are_same, FindMade&& find_made, TryAskGradientAt&& try_ask_gradient_at) {
    // With no request of the followed forward, no record tells a weight from its detached alias.
    // Each op has room for its requests (Vigil::WatchedRequests): check_region_slots refused an
    // op of more than kReplayMaxTensors tensors (head_of).
    if (!region.has_followed_requests) return CRUCIBLE_REPLAY_BINDING;
    uint32_t input_total = 0;
    uint32_t output_total = 0;
    for (OpHead const& head : region.ops.heads()) {
        input_total += head.num_inputs;
        output_total += head.num_outputs;
    }
    // Each returned tensor of the call adds one source and one value, and so does each
    // asked tensor.
    const uint32_t n_returned = ::fixy::narrow<uint32_t>(returned.size()).expect("the returned tensors of one call");
    const uint32_t more = n_returned + counts.asked;
    BoundSources bound{
        .sources =
            ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<SlotSource>::of_width(input_total + more), SlotSource{}),
        .ops = ::fixy::mint_heap_array(
            alloc, ::fixy::HeapCount<OpValues>::expect_fits(region.ops.size(), "the values of the ops fit a layout"),
            OpValues{}),
        .count = 0,
        .value_count = 0,
        .results = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<BoundResult>::of_width(n_returned), BoundResult{})};
    // The slot after the last one is the one of the tensors with no element.
    RegionValues values{alloc, region.slot_count + 1, input_total + output_total + more};
    const StoragePositions storages{alloc, counts.tensors, [&counts, &storage_at](uint32_t position) noexcept {
                                        return position < counts.made || counts.is_asked(position)
                                                 ? ::fixy::Option<::fixy::AddressKey>{::fixy::none}
                                                 : storage_at(position);
                                    }};
    ::fixy::HeapArray<ReturnedMatch> matches =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<ReturnedMatch>::of_width(n_returned), ReturnedMatch{});
    const uint32_t n_args = counts.tensors - counts.bound;
    ::fixy::HeapArray<uint8_t> is_arg_used =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint8_t>::of_width(n_args), uint8_t{0});
    std::size_t op_index = 0;
    for (OpHead const& head : region.ops.heads()) {
        const RecordedOp op = region.ops.op_of(head);
        OpValues op_values{};
        for (uint32_t position = 0; position < op.num_inputs; ++position) {
            // A wrapped number has no slot: the kernel holds its value.
            if (is_wrapped_input(op, position)) continue;
            crucible::TensorMeta view = input_meta_of(op, position);
            const uint32_t slot = value_slot_of(input_slot_of(op, position), view, region.slot_count)
                                      .expect("the check of the slots passed the op");
            const bool is_empty = slot == region.slot_count;
            if (is_empty) {
                CRUCIBLE_LET_ELSE(followed, followed_empty_of(vigil, fg, op, position),
                                  uint32_t{CRUCIBLE_REPLAY_BINDING});
                view = followed;
            }
            const ::fixy::Option<uint32_t> known = values.find(slot, view);
            if (known.is_some()) {
                for (uint32_t const value : known)
                    op_values.inputs.set(tensor_index(position), value);
                continue;
            }
            if (!is_empty && !is_external_input(op, position)) return CRUCIBLE_REPLAY_BINDING;
            // The storage of the input in the followed forward.
            const ::fixy::Option<crucible::StorageKey> followed =
                is_empty ? ::fixy::Option<crucible::StorageKey>::some(crucible::storage_key(view))
                         : vigil.find_watched_storage(fg, crucible::SlotId{slot});
            const ::fixy::Option<uint32_t> made = followed.match(
                [&find_made](crucible::StorageKey const& storage) noexcept { return find_made(storage); },
                [] noexcept { return ::fixy::Option<uint32_t>{::fixy::none}; });
            ::fixy::Option<StorageMatch> matched{::fixy::none};
            ::fixy::Option<::fixy::AddressKey> live_key{::fixy::none};
            if (made.is_some()) {
                for (uint32_t const place : made) {
                    if (view.requires_grad && !try_ask_gradient_at(place)) return CRUCIBLE_REPLAY_BINDING;
                    if (view.requires_grad) turn_into_aliases(bound, place, facts_at(place).place);
                    matched = ::fixy::some(StorageMatch{.position = place, .is_only = true});
                }
            } else if (is_empty) {
                matched = find_empty_source(counts, view, facts_at);
            } else {
                CRUCIBLE_LET_ELSE(live, vigil.read_external_data(fg, crucible::SlotId{slot}),
                                  uint32_t{CRUCIBLE_REPLAY_BINDING});
                const ::fixy::AddressKey key = live_key_of(live);
                matched = storages.find(key);
                live_key = ::fixy::some(key);
            }
            CRUCIBLE_LET_ELSE(match, std::move(matched), uint32_t{CRUCIBLE_REPLAY_BINDING});
            if (!match.is_only) return CRUCIBLE_REPLAY_AMBIGUOUS;
            const uint32_t found = match.position;
            const CallTensorFacts facts = facts_at(found);
            if (!facts.is_described || !has_same_view(facts.layout, view)) return CRUCIBLE_REPLAY_BINDING;
            if ((facts.place.scalars.grad_bits & grad_state::HAS_TANGENT) != 0) return CRUCIBLE_REPLAY_BINDING;
            const bool is_bound = found < counts.bound;
            if (view.requires_grad && !facts.layout.requires_grad) return CRUCIBLE_REPLAY_BINDING;
            if (!is_bound) is_arg_used.set(found - counts.bound, uint8_t{1});
            const uint32_t value = values.add(slot, view);
            op_values.inputs.set(tensor_index(position), value);
            const SlotSource source{.value = value,
                                    .position = found,
                                    .place = facts.place,
                                    .storage = is_bound ? live_key : ::fixy::Option<::fixy::AddressKey>{::fixy::none},
                                    .is_alias = facts.layout.requires_grad && !view.requires_grad};
            note_returned_source(returned, crucible::SlotId{slot}, source, matches);
            bound.sources.set(bound.count, source);
            ++bound.count;
        }
        for (uint32_t position = 0; position < op.num_outputs; ++position) {
            crucible::TensorMeta view = output_meta_of(op, position);
            const uint32_t slot = value_slot_of(output_slot_of(op, position), view, region.slot_count)
                                      .expect("the check of the slots passed the op");
            if (slot == region.slot_count) {
                CRUCIBLE_LET_ELSE(followed, followed_empty_of(vigil, fg, op, op.num_inputs + position),
                                  uint32_t{CRUCIBLE_REPLAY_BINDING});
                view = followed;
            }
            op_values.outputs.set(tensor_index(position), values.find_or_add(slot, view));
        }
        bound.ops.set(op_index, op_values);
        ++op_index;
    }
    for (uint8_t const is_used : is_arg_used) {
        if (is_used == 0) return CRUCIBLE_REPLAY_BINDING;
    }
    for (uint32_t position = counts.bound - counts.asked; position < counts.bound; ++position) {
        bool is_source = false;
        for (SlotSource const& source : bound.sources.view().window(0, bound.count).expect("the sources so far"))
            is_source = is_source || are_same(source.position, position);
        if (is_source) continue;
        const CallTensorFacts facts = facts_at(position);
        if (!facts.is_described) return CRUCIBLE_REPLAY_BINDING;
        bound.sources.set(bound.count, SlotSource{.value = values.add_hidden(),
                                                  .position = position,
                                                  .place = facts.place,
                                                  .storage = storage_at(position)});
        ++bound.count;
    }
    const uint32_t outcome = bind_results(region.slot_count, returned, matches, values, bound);
    if (outcome != CRUCIBLE_REPLAY_DONE) return outcome;
    bound.value_count = values.count();
    list_released_values(region, bound, alloc);
    out = std::move(bound);
    return CRUCIBLE_REPLAY_DONE;
}

// The kernels that an operator has in the dispatcher: a composite one, one of the
// CPU, and the one that links a view to its base (the key ADInplaceOrView).
// writes_argument is true for an op that writes into one of its arguments.
// is_grad_enabled tells the grad mode of the op in the followed forward, and
// is_inference_mode the mode of the caller.
struct KernelFacts {
    bool is_composite = false;
    bool has_cpu = false;
    bool makes_view = false;
    bool writes_argument = false;
    bool is_grad_enabled = false;
    bool is_inference_mode = false;
};

// The state of the dispatcher that eager gives the kernel of one op.
//
// Each kernel runs below the autograd layer, with the keys of that layer
// excluded, so its inner ops go to their kernels at once.  A composite kernel,
// such as the one of reshape, runs above the layer, and its inner ops link their
// views.
//
// The kernel that links a view to its base also keeps that no_grad made the view.
// So a later write into the result with grad mode on raises the error of eager.
// It costs one more kernel, so only a view of the storage of a returned tensor has it
// (OpValues::views_result).  In inference mode PyTorch makes no such link.
//
// The caller of a replay has grad mode off.  Some kernels read that mode and then compute by
// another path, with other bits, such as the one of an LSTM layer.  So an op that the forward ran
// with grad mode on has the mode on here too.  A composite one then makes its graph, as in eager.
// Only a composite op that writes into an argument keeps the mode of the caller.  A value that
// asks for a gradient is a leaf here (settle_request), and autograd refuses a write into a leaf.
struct KernelState {
    bool is_below_autograd = true;
    bool can_link_base = false;
    bool is_grad_enabled = false;
};

[[nodiscard]] constexpr KernelState kernel_state_of(KernelFacts const& facts) noexcept {
    const bool is_below_autograd = !facts.is_composite || facts.has_cpu;
    return KernelState{.is_below_autograd = is_below_autograd,
                       .can_link_base = is_below_autograd && facts.makes_view && !facts.is_inference_mode,
                       .is_grad_enabled = facts.is_grad_enabled && (is_below_autograd || !facts.writes_argument)};
}

// True for an op whose view of a returned tensor takes the kernel that links it to its base.
[[nodiscard]] constexpr bool links_base(KernelState const& state, OpValues const& values) noexcept {
    return state.can_link_base && values.views_result;
}

// True when take gives true for the value of each returned tensor, in order.
template <class Take>
[[nodiscard]] static bool holds_each_result(::fixy::HeapArray<BoundResult> const& results, Take&& take) {
    for (BoundResult const& result : results) {
        if (!take(result.value)) return false;
    }
    return true;
}

// What the replay does with one op of depth zero, apart from its kernel, its arguments and its
// values (OpValues): the place of each tensor that a call puts into the boxed stack, the place
// of each one that it puts into a list of tensors there, the count of the outputs, and the
// state of the kernel.  A bound tensor has no binding, because the arguments of the plan hold
// it (take_bound_sources).  gives_list is true for an op whose result is one list of tensors.
struct OpBindings {
    ::fixy::FixedList<TensorBinding, kReplayMaxTensors> tensors{};
    ::fixy::FixedList<ElementBinding, kReplayMaxTensors> elements{};
    uint32_t num_outputs = 0;
    bool gives_list = false;
    KernelState state{};
};

// Packed ops of a plan
//
// Each call walks over the ops of its plan one time, and the kernels of a large model leave
// nothing of the plan in the cache.  So each use of a value stands in one array, in the order in
// which a call needs them (for_each_use).  A packed op tells only how many uses of each kind
// belong to it, and one cursor goes over the array from its start to its end (PlanWalk).  Then
// a call loads few lines, and the processor loads the next ones ahead.

// One op: the count of its arguments and of its uses of each kind, and its facts.  has_checked
// is true when an output has a request to check.
//
// The ops with grad mode on stand in runs, and only the first op of a run and the first op after it
// switch the mode (switches_mode).  So a block of a forward pays for the mode one time.  An op that
// keeps the mode of the caller (kernel_state_of) has the mode off, so it ends the run before it.
//
// has_list_or_switch is true for an op that puts a tensor into a list, that gives a list, or that
// switches the mode.  So a call asks each other op one question for all of them.
struct PackedOp {
    uint16_t argument_count = 0;
    uint8_t put_count = 0;
    uint8_t list_put_count = 0;
    uint8_t output_count = 0;
    uint8_t released_count = 0;
    bool gives_list = false;
    bool has_checked = false;
    bool is_below_autograd = true;
    bool links_base = false;
    bool is_grad_enabled = false;
    bool switches_mode = false;
    bool has_list_or_switch = false;
    ::fixy::FixedArray<uint8_t, 3> pad{};
};

// The request for a gradient that an output must have.  none stands for an output that gets the
// request of its record from the op itself (OpValues::checked and asking).
enum class RequestCheck : uint8_t {
    none,
    refuses,
    asks,
};

// One use of a value of the call by an op.  position is the place of a tensor argument in the
// boxed stack, or the place of its list there, and element is its place in that list.
struct ValueUse {
    uint32_t value = 0;
    uint16_t element = 0;
    uint8_t position = 0;
    RequestCheck check = RequestCheck::none;
};

// take(use) for each use of an op, in the order in which a call needs them: the tensors that go
// into the stack, in the order of their positions, the ones that go into lists, the outputs, and
// the values that no later op reads.  Linear in the uses.
template <class Take>
static void for_each_use(OpBindings const& bindings, OpValues const& values, Take&& take) noexcept {
    const auto narrow_position = [](uint32_t position) noexcept {
        return ::fixy::narrow<uint8_t>(position).expect("a schema has less than 256 arguments");
    };
    // The loop of a call copies the other arguments up to the position of each tensor, so the
    // positions of an op must rise.
    uint32_t least_position = 0;
    for (TensorBinding const& binding : bindings.tensors.view()) {
        CRUCIBLE_FATAL_INVARIANT(binding.position >= least_position);
        least_position = binding.position + 1;
        take(ValueUse{.value = values.inputs.at(tensor_index(binding.input)),
                      .position = narrow_position(binding.position)});
    }
    for (ElementBinding const& binding : bindings.elements.view())
        take(ValueUse{.value = values.inputs.at(tensor_index(binding.input)),
                      .element = ::fixy::narrow<uint16_t>(binding.element).expect("the lists of one op are short"),
                      .position = narrow_position(binding.position)});
    for (uint32_t output = 0; output < bindings.num_outputs; ++output) {
        const ::fixy::Index<kReplayMaxTensors> place = tensor_index(output);
        take(ValueUse{.value = values.outputs.at(place),
                      .check = !values.checked.test(place) ? RequestCheck::none
                             : values.asking.test(place)   ? RequestCheck::asks
                                                           : RequestCheck::refuses});
    }
    for (uint32_t const value : values.released.view())
        take(ValueUse{.value = value});
}

// The tensors and the scalars in the records of some ops.  Most arguments of an op have one of
// them, so the count is about the one of the arguments.  Linear in the ops.
[[nodiscard]] static std::size_t count_record_slots(CopiedOps const& ops) noexcept {
    std::size_t count = 0;
    for (OpHead const& head : ops.heads())
        count = ::fixy::strict_add(count, std::size_t{head.num_tensors()} + head.num_scalars);
    return count;
}

// What a prepare keeps while it packs the ops of a region one after the other: the uses of the ops
// so far, and the grad mode of the last one.
class PackedRun {
public:
    // Room for the most uses of the ops.  values holds the values of each op.  Linear in the ops.
    PackedRun(CopiedOps const& ops, ::fixy::HeapArray<OpValues, ::fixy::WithHolder> const& values,
              ::foundation::effects::Alloc alloc) noexcept
        : uses_{::fixy::mint_heap_array(
              alloc,
              ::fixy::HeapCount<ValueUse>::expect_fits(count_most_(ops, values), "the uses of a plan fit a layout"),
              ValueUse{})} {}

    // Puts a use behind the others.  A use past the room stops the process.  O(1).
    void append(ValueUse const& use) noexcept {
        uses_.set(count_, use);
        ++count_;
    }

    // Takes the grad mode of the next op.  True when the op before it has the other one.  The first op
    // comes after the caller, whose mode is off.  O(1).
    [[nodiscard]] bool take_mode(bool is_on) noexcept {
        const bool is_switch = is_on != is_mode_on_;
        is_mode_on_ = is_on;
        return is_switch;
    }

    // A copy of the uses with no more room than they need.  Linear in them.
    [[nodiscard]] ::fixy::HeapArray<ValueUse> copy_uses(::foundation::effects::Alloc alloc) const noexcept {
        return ::fixy::mint_heap_array_copy<ValueUse>(alloc, uses_.view().window(0, count_).expect("the uses so far"));
    }

private:
    // Each tensor of an op has at most one use as an argument or an output, and a released value one more.
    [[nodiscard]] static std::size_t
    count_most_(CopiedOps const& ops, ::fixy::HeapArray<OpValues, ::fixy::WithHolder> const& values) noexcept {
        std::size_t count = 0;
        for (OpHead const& head : ops.heads())
            count = ::fixy::strict_add(count, std::size_t{head.num_tensors()});
        for (OpValues const& own : values)
            count = ::fixy::strict_add(count, own.released.size());
        return count;
    }

    ::fixy::HeapArray<ValueUse, ::fixy::WithHolder> uses_;
    std::size_t count_ = 0;
    bool is_mode_on_ = false;
};

// Packs an op with its bindings, its values and the count of its arguments: its uses go behind
// the ones in run, and the rest is the result.  Linear in the uses.
[[nodiscard]] static PackedOp pack_op(OpBindings const& bindings, OpValues const& values, std::size_t argument_count,
                                      PackedRun& run) noexcept {
    const auto narrow_count = [](std::size_t count) noexcept {
        return ::fixy::narrow<uint8_t>(count).expect("an op has at most kReplayMaxTensors items of a kind");
    };
    for_each_use(bindings, values, [&run](ValueUse const& use) noexcept { run.append(use); });
    const bool switches_mode = run.take_mode(bindings.state.is_grad_enabled);
    return PackedOp{.argument_count = ::fixy::narrow<uint16_t>(argument_count).expect("the arguments of one schema"),
                    .put_count = narrow_count(bindings.tensors.size()),
                    .list_put_count = narrow_count(bindings.elements.size()),
                    .output_count = narrow_count(bindings.num_outputs),
                    .released_count = narrow_count(values.released.size()),
                    .gives_list = bindings.gives_list,
                    .has_checked = !values.checked.is_empty(),
                    .is_below_autograd = bindings.state.is_below_autograd,
                    .links_base = links_base(bindings.state, values),
                    .is_grad_enabled = bindings.state.is_grad_enabled,
                    .switches_mode = switches_mode,
                    .has_list_or_switch = bindings.elements.size() != 0 || bindings.gives_list || switches_mode};
}

// The walk of a call over the runs of its plan, from the first op to the last one.  For each op,
// the call takes the parts in the order of these functions, which is the one of for_each_use.  One
// cursor goes over the arguments and one over the uses, and a step past an end stops the process.
// An argument of the plan has an empty value in the place of each tensor of a call.
template <class Argument>
class PlanWalk {
public:
    PlanWalk(::fixy::View<Argument const> arguments, ::fixy::View<ValueUse const> uses) noexcept
        : run_{arguments}, arguments_{arguments.begin()}, uses_{uses.begin()} {}

    // push(argument) for each argument of the op, in order: an argument of the plan, or
    // tensor_of(value) in the place of a tensor of the call.  Linear in the arguments.
    template <class Push, class TensorOf>
    CRUCIBLE_INLINE void take_arguments(PackedOp const& op, Push&& push, TensorOf&& tensor_of) {
        uint32_t position = 0;
        for (uint32_t count = op.put_count; count != 0; --count) {
            ValueUse const& put = take_(uses_);
            for (; position < put.position; ++position)
                push(take_(arguments_));
            static_cast<void>(take_(arguments_));
            ++position;
            push(tensor_of(put.value));
        }
        for (; position < op.argument_count; ++position)
            push(take_(arguments_));
    }

    // run(), between fill(list, element, value) and empty(list, element, value) for each tensor of the
    // call in a list of tensors: the argument with the list, the place there, and the value.  An op
    // with no such tensor (PackedOp::has_list_or_switch) needs no call of it.  Linear in the tensors.
    template <class Fill, class Empty, class Run>
    void with_filled_lists(PackedOp const& op, Fill&& fill, Empty&& empty, Run&& run) {
        look_at_elements_(op, fill);
        run();
        look_at_elements_(op, empty);
        for (uint32_t count = op.list_put_count; count != 0; --count)
            static_cast<void>(take_(uses_));
    }

    // move(position, value) for each output, and then settle(value, asks) for each one whose
    // request the replay checks.  So each output stands in its place before the first request
    // changes.  Linear in the outputs.
    template <class Move, class Settle>
    CRUCIBLE_INLINE void take_outputs(PackedOp const& op, Move&& move, Settle&& settle) {
        const ::foundation::core::ViewCursor<ValueUse const> first = uses_;
        for (uint32_t position = 0; position < op.output_count; ++position)
            move(position, take_(uses_).value);
        if (op.has_checked) [[unlikely]]
            settle_checked_(first, op.output_count, settle);
    }

    // release(value) for each value that no later op reads.  Linear in them.
    template <class Release>
    CRUCIBLE_INLINE void take_released(PackedOp const& op, Release&& release) {
        for (uint32_t count = op.released_count; count != 0; --count)
            release(take_(uses_).value);
    }

private:
    // The element of a cursor, which stands at the next one then.
    template <class Element>
    [[nodiscard]] CRUCIBLE_INLINE static Element& take_(::foundation::core::ViewCursor<Element>& cursor) noexcept {
        Element& element = *cursor;
        ++cursor;
        return element;
    }

    // body(list, element, value) for the tensors in lists of an op whose arguments the walk took.
    template <class Body>
    CRUCIBLE_INLINE void look_at_elements_(PackedOp const& op, Body&& body) const {
        ::foundation::core::ViewCursor<ValueUse const> uses = uses_;
        const std::size_t first = run_.size() - arguments_.remaining() - op.argument_count;
        for (uint32_t count = op.list_put_count; count != 0; --count) {
            ValueUse const& put = take_(uses);
            body(*run_.get(first + put.position).expect("a list of the op"), put.element, put.value);
        }
    }

    // settle(value, asks) for each of count outputs whose request the replay checks.  Cold: few ops have one.
    template <class Settle>
    CRUCIBLE_COLD static void settle_checked_(::foundation::core::ViewCursor<ValueUse const> made, uint32_t count,
                                              Settle&& settle) {
        for (; count != 0; --count) {
            ValueUse const& output = take_(made);
            if (output.check != RequestCheck::none) settle(output.value, output.check == RequestCheck::asks);
        }
    }

    ::fixy::View<Argument const> run_;
    ::foundation::core::ViewCursor<Argument const> arguments_;
    ::foundation::core::ViewCursor<ValueUse const> uses_;
};

// A mode of the thread that some steps switch.  Turn(is_on) sets the mode, and the mode is off before
// the first step.  The end of the object turns a mode off that is still on.  So the mode is off again
// after each exit of the steps, also after an error of PyTorch.
template <auto Turn>
class ModeOfSteps {
public:
    ModeOfSteps() noexcept = default;
    ~ModeOfSteps() {
        if (is_on_) Turn(false);
    }
    ModeOfSteps(ModeOfSteps const&) = delete("one object ends the mode of its steps");
    ModeOfSteps& operator=(ModeOfSteps const&) = delete("one object ends the mode of its steps");

    // body() as the next step.  A step that switches the mode has the mode is_on, and each other step
    // has the one of the step before it.
    template <class Body>
    CRUCIBLE_INLINE void run_step(bool is_switch, bool is_on, Body&& body) {
        if (is_switch) {
            is_on_ = is_on;
            Turn(is_on);
        }
        body();
    }

private:
    bool is_on_ = false;
};

// True when is_same holds for two of count things: the thing at a position and
// one before it.  Quadratic in count: no call for one, and one call for two.
template <class IsSame>
[[nodiscard]] static bool has_equal_pair(std::size_t count, IsSame&& is_same) noexcept {
    for (std::size_t position = 1; position < count; ++position) {
        for (std::size_t earlier = 0; earlier < position; ++earlier) {
            if (is_same(position, earlier)) return true;
        }
    }
    return false;
}

// The values that value_of gives for the indexes below count, each one time, in the order of
// the first ones.  Linear in count times the values.
template <class Value, class ValueOf>
[[nodiscard]] static ::fixy::HeapArray<Value> list_distinct(std::size_t count, ::foundation::effects::Alloc alloc,
                                                            ValueOf&& value_of) noexcept {
    ::fixy::HeapArray<Value> found = ::fixy::mint_heap_array(
        alloc, ::fixy::HeapCount<Value>::expect_fits(count, "the values of a region fit a layout"), Value{});
    uint32_t n_found = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const Value value = value_of(index);
        bool is_found = false;
        for (Value const& earlier : found.view().window(0, n_found).expect("the values so far"))
            is_found = is_found || earlier == value;
        if (is_found) continue;
        found.set(n_found, value);
        ++n_found;
    }
    return ::fixy::mint_heap_array_with<Value>(
        alloc, ::fixy::HeapCount<Value>::of_width(n_found),
        [&found](std::size_t index) noexcept { return *found.get(index).expect("a value below the count"); });
}

// True when holds gives true for each position below count.  The walk stops at
// the first false.  Linear in count.
template <class Holds>
[[nodiscard]] static bool holds_below(std::size_t count, Holds&& holds) {
    for (std::size_t position = 0; position < count; ++position) {
        if (!holds(position)) return false;
    }
    return true;
}

// True for a result that a replay can give: a dense tensor that requires no
// gradient, of the inference mode of the caller when that mode is on, and of
// none when it is off.
[[nodiscard]] static bool is_result_of_replay(SupportedTensor const& returned, bool is_inference_mode) noexcept {
    return returned.kind() == (is_inference_mode ? TensorKind::DenseInference : TensorKind::Dense)
        && !returned.requires_grad();
}

// The first position below count for which holds gives true, or none.  Linear in
// count.
template <class Holds>
[[nodiscard]] static ::fixy::Option<uint32_t> find_position(uint32_t count, Holds&& holds) {
    for (uint32_t position = 0; position < count; ++position) {
        if (holds(position)) return ::fixy::some(position);
    }
    return ::fixy::none;
}

// The outcome of a call for its input bytes: run() for a proven plan.  A call
// of a plan that no follow proved compares its input bytes with those of the
// prepare (has_warm_bytes).  Equal bytes run, because they can only give the
// result that the first follows compared.  Other bytes give refuse() for the
// use answer.  A follow runs on them after prove(), and its caller drops the
// plan when the compare with the eager forward fails.
template <class HasWarmBytes, class Refuse, class Prove, class Run>
[[nodiscard]] static uint32_t run_on_inputs(bool is_proven, ReplayUse use, HasWarmBytes&& has_warm_bytes,
                                            Refuse&& refuse, Prove&& prove, Run&& run) {
    if (!is_proven && !has_warm_bytes()) [[unlikely]] {
        if (use == ReplayUse::answer) return refuse();
        prove();
    }
    return run();
}

// The outcome of the checks of a prepare in order: that of the first check that
// refuses, and no later check runs, or DONE.  Linear in the checks.
template <class... Checks>
[[nodiscard]] static uint32_t run_checks(Checks&&... checks) {
    uint32_t outcome = CRUCIBLE_REPLAY_DONE;
    static_cast<void>(((outcome = checks(), outcome == CRUCIBLE_REPLAY_DONE) && ...));
    return outcome;
}

// Ends the value in the slot at place.  The slot is empty before the value ends,
// because the end of a value can run code that reads the slots.
template <class Value, std::size_t Count>
static void drop_value(crucible::vessel::GilHeld const& gil, crucible::vessel::GilSlots<Value, Count>& slots,
                       ::fixy::Index<Count> place) noexcept {
    static_cast<void>(slots.exchange(gil, place, ::fixy::Option<Value>{::fixy::none}));
}

// The answer of body(value) for the value in the slot at place, or absent for
// an empty slot.  The value leaves its slot for the body and comes back after it,
// so an error of PyTorch in the body drops the value.
template <class Value, std::size_t Count, class Answer, class Body>
[[nodiscard]] static Answer with_taken_value(crucible::vessel::GilHeld const& gil,
                                             crucible::vessel::GilSlots<Value, Count>& slots,
                                             ::fixy::Index<Count> place, Answer absent, Body&& body) {
    CRUCIBLE_LET_ELSE(value, slots.exchange(gil, place, ::fixy::Option<Value>{::fixy::none}), absent);
    const Answer answer = body(value);
    static_cast<void>(slots.exchange(gil, place, ::fixy::some(std::move(value))));
    return answer;
}

// Calls the function of boxed for the kind of a step, with the own data of the
// step.  A list of integers and a text give a function that calls its body for
// each element.  A tensor has no value before the call, so it is empty, as an
// absent optional is.  Linear in the elements.
template <class Boxed>
static void push_argument(RecordedOp const& op, ArgumentStep const& step, Boxed& boxed) {
    switch (step.kind) {
        case StepKind::wrapped:
            return boxed.push_wrapped(step.tag, step.value);
        case StepKind::integer:
            return boxed.push_integer(step.value);
        case StepKind::floating:
            return boxed.push_floating(::fixy::bit_cast<double>(step.value));
        case StepKind::boolean:
            return boxed.push_boolean(step.value != 0);
        case StepKind::scalar:
            return boxed.push_scalar(step.tag, step.value);
        case StepKind::integer_list:
            return boxed.push_integer_list([&op, &step](auto&& body) {
                for (uint32_t element = 0; element < step.length; ++element)
                    body(scalar_at(op, step.index + element));
            });
        case StepKind::text:
            return boxed.push_text([&step](auto&& body) {
                const auto held = text_of_slot(step.value);
                for (char const character : held.view())
                    body(character);
            });
        case StepKind::device:
            return boxed.push_device(device_type_of_slot(step.value), device_index_of_slot(step.value));
        case StepKind::tensor_list:
            return boxed.push_tensor_list(step.length);
        case StepKind::optional_tensor_list:
            return boxed.push_optional_tensor_list(step.length);
        case StepKind::tensor:
        case StepKind::none:
        default:
            return boxed.push_empty();
    }
}

// Pushes each argument of an op into boxed, in the order of the schema.  Linear
// in the arguments and their elements.
template <class Boxed>
static void push_arguments(RecordedOp const& op, DecodedArguments const& decoded, Boxed& boxed) {
    for (ArgumentStep const& step : decoded.steps.view())
        push_argument(op, step, boxed);
}

// The key of the plan of a replay: the handle of the Vigil, with its
// generation, and the place of the plan in the process.
struct PlanKey {
    CrucibleHandle handle = 0;
    PlanPlace place = ::fixy::index<0>();
};

// The handle status of a replay entry: that of body(vigil), on the thread that holds
// the Vigil of the handle, or the status of the refusal.
template <class Body>
[[nodiscard]] static uint32_t call_on_vigil(crucible::vessel::GilHeld const& /*gil*/, CrucibleHandle handle,
                                            Body&& body) noexcept {
    // A body of a replay can hold tensors of PyTorch.
    return crucible::vessel::vigil_handles.with_foreign_held_vigil(crucible::vessel::VigilHandle{handle}, body,
                                                                   crucible::vessel::answer_refusal);
}

// The addresses that make a kernel, as numbers: its functor, its boxed function and
// its unboxed one.  They hold no part of the kernel, because a library can go from
// the process with its kernels before a plan does.
struct KernelWords {
    uint64_t functor = 0;
    uint64_t boxed = 0;
    uint64_t unboxed = 0;

    [[nodiscard]] bool operator==(KernelWords const&) const noexcept = default;
};

// The words of the kernels of an op, one for each key of KernelPlaces.
struct OpKernelWords {
    KernelWords backend_select{};
    KernelWords autograd{};
    KernelWords inplace_or_view{};
    KernelWords cpu{};

    [[nodiscard]] bool operator==(OpKernelWords const&) const noexcept = default;
};

// True when a plan of the Vigil of owner can answer a call of the Vigil of caller: no
// operator of the process ended since the prepare, and each operator of the plan has the
// kernels of the prepare.  read gives the words of the kernels of one operator of now.  It
// reads the entry of the operator, which can end with it, so the compare of the count comes
// first.  Linear in the operators.
//
// The compare and the read are two steps.  So no thread can unload the library of an op
// while a forward runs.  Eager has the same limit, because a call holds a handle to the
// same entry.
template <class Operators, class Read>
[[nodiscard]] static bool is_live_plan(CrucibleHandle owner, CrucibleHandle caller, uint64_t ended_at_prepare,
                                       Operators const& operators, Read&& read) {
    if (owner != caller || ended_at_prepare != ended_operators.load_acquire()) return false;
    for (auto const& one : operators)
        if (!(read(one) == one.kernels)) return false;
    return true;
}

// The makes of the tensors that the Python code of a watched forward makes from data, such
// as torch.tensor([2.0]).  Python writes the bytes of such a tensor and no op does, and
// PyTorch then gives it to aten::lift_fresh.  So no op of a region can make it again.
// The pins hold each Python value that the forward read, so each call that a plan
// answers would make the same bytes, and the plan holds a copy of the tensor (made_copies).
//
// PyTorch gives other data to aten::lift_fresh too.  So the detach_ after it decides whether
// the tensor counts.  No code of the program has the tensor before that, so its bytes are the
// ones of the make.
//
// A key names a storage by its address and by its generation.  The process gives a known
// generation to one storage alone, so a later storage at the same address has another key.
// So nothing keeps the tensor of the program or its storage alive.
struct MakeWatch {
    // The Vigil of the watched forward, or none.
    ::fixy::Option<CrucibleHandle> armed{::fixy::none};
    // The storage of a lift_fresh, up to the next step.
    ::fixy::Option<crucible::StorageKey> lifted{::fixy::none};
    // The storages of the tensors that the last watched forward made, in the order of
    // made_copies.  A forward with more of them gets no plan, because the prepare finds no
    // source for the others.
    static constexpr std::size_t kMostMade = 256;
    ::fixy::FixedList<crucible::StorageKey, kMostMade> made{};

    // Takes a step of a make in the watched forward.  storage is the one of the tensor of the
    // step, or none for a tensor that no plan can hold.  Gives true when the step ends a make,
    // and the caller then puts the copy of the tensor behind the others.
    [[nodiscard]] bool take_step(MakeStep step, ::fixy::Option<crucible::StorageKey> const& storage) noexcept {
        const ::fixy::Option<crucible::StorageKey> last = lifted;
        lifted = step == MakeStep::lift_fresh ? storage : ::fixy::Option<crucible::StorageKey>{::fixy::none};
        if (step != MakeStep::detach || last != storage) return false;
        for (crucible::StorageKey const& ended : storage)
            return made.append(ended).is_ok();
        return false;
    }

    // The position of the made tensor with a storage, or none.  Linear in the made tensors.
    [[nodiscard]] ::fixy::Option<uint32_t> find(crucible::StorageKey const& storage) const noexcept {
        uint32_t position = 0;
        for (crucible::StorageKey const& other : made) {
            if (other == storage) return ::fixy::some(position);
            ++position;
        }
        return ::fixy::none;
    }
};
CRUCIBLE_PROCESS_WIDE inline constinit crucible::vessel::GilCell<MakeWatch> make_watch{};

// Takes a step of a make in a forward of the Vigil of caller.  find_storage() gives the
// storage of the tensor of the step, or none for a tensor that no plan can hold, and
// keep_copy(gil) puts its copy behind the others.  A thread without the GIL runs no code of
// the watched forward, so its step changes nothing, and so does a step of another forward.
template <class FindStorage, class KeepCopy>
static void note_make_step(MakeStep step, CrucibleHandle caller, FindStorage&& find_storage,
                           KeepCopy&& keep_copy) noexcept {
    crucible::vessel::mint_gil_held().match(
        [step, caller, &find_storage, &keep_copy](crucible::vessel::GilHeld gil) noexcept {
            const bool is_watched = make_watch.with(
                gil, [caller](MakeWatch const& watch) noexcept { return watch.armed == ::fixy::some(caller); });
            if (!is_watched) return;
            const ::fixy::Option<crucible::StorageKey> storage = find_storage();
            const bool ends_make = make_watch.with(
                gil, [step, &storage](MakeWatch& watch) noexcept { return watch.take_step(step, storage); });
            if (ends_make) keep_copy(gil);
        },
        [] noexcept {});
}

// The position of the made tensor with a storage, or none (MakeWatch::find).
[[nodiscard]] static ::fixy::Option<uint32_t> find_made_tensor(crucible::vessel::GilHeld const& gil,
                                                               crucible::StorageKey const& storage) noexcept {
    return make_watch.with(gil, [&storage](MakeWatch const& watch) noexcept { return watch.find(storage); });
}

// The storage of the tensor whose record fill(meta) writes, or none for a tensor with no
// record and for a storage with no known generation, which names no storage after its end.
template <class Fill>
[[nodiscard]] static ::fixy::Option<crucible::StorageKey> known_storage_of(Fill&& fill) noexcept {
    crucible::TensorMeta meta{};
    if (!fill(meta) || !meta.storage_generation.is_known()) return ::fixy::none;
    return ::fixy::some(crucible::storage_key(meta));
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[replay-calls-aten](enum-cast, stale-borrow): the replay calls the ATen kernels of a region through the dispatcher of PyTorch.  The type of a device comes from the record of a device.  The stack and the table own each tensor that they hold, so a read after a change of them reads no freed one")

// The tensors of one call of a plan by their position: first the copies of the n_made
// tensors that the forward made from data (MakeWatch), the parameters and the buffers of
// the bound module, then the n_asked tensors that the forward asked for a fact, and then
// its tensor arguments.  The caller holds each tensor for the call.  returned holds the
// tensors that the followed forward of a prepare returned, each one time.  One of them is
// undefined for an object that is no plain tensor.  A call that a replay answers has none.
struct CallTensors {
    std::span<at::Tensor const> bound;
    std::span<at::Tensor const> args;
    uint32_t n_asked = 0;
    uint32_t n_made = 0;
    std::span<at::Tensor const> returned{};

    [[nodiscard]] uint32_t n_bound() const noexcept {
        return ::fixy::narrow<uint32_t>(bound.size()).expect("the bound tensors of one module");
    }
    [[nodiscard]] uint32_t n_tensors() const noexcept {
        return ::fixy::narrow<uint32_t>(bound.size() + args.size()).expect("the tensors of one call");
    }
};

// The tensor at position of a call.
[[nodiscard]] static at::Tensor const& tensor_of_call(CallTensors const& call, uint32_t position) {
    CRUCIBLE_FATAL_INVARIANT(position < call.n_tensors());
    return position < call.bound.size() ? call.bound[position] : call.args[position - call.bound.size()];
}

// True when two positions of a call hold the same tensor object.
[[nodiscard]] static bool are_same_at(CallTensors const& call, uint32_t one, uint32_t other) {
    return tensor_of_call(call, one).is_same(tensor_of_call(call, other));
}

// The record of the tensor at position of a call, into meta.  False for a
// tensor that a record cannot describe.
[[nodiscard]] static bool fill_meta_at(crucible::TensorMeta& meta, CallTensors const& call, uint32_t position) {
    return fill_meta(meta, tensor_of_call(call, position));
}

// The key of the address of the first byte of the storage of a tensor, or
// none for an undefined tensor and for a tensor of a kind that the record path
// does not read (tensor_kind.h).  The key reads no byte of the storage, and
// the read of the address never materializes the storage.
[[nodiscard]] static ::fixy::Option<::fixy::AddressKey> storage_key_of(at::Tensor const& tensor) noexcept {
    return mint_supported_tensor(tensor).match(
        [](SupportedTensor supported) noexcept -> ::fixy::Option<::fixy::AddressKey> {
            if (!supported.is_defined()) return ::fixy::none;
            return ::fixy::some(::fixy::mint_address_key(supported.storage_base()));
        },
        [](TensorKind) noexcept -> ::fixy::Option<::fixy::AddressKey> { return ::fixy::none; });
}

// The key of the address of the first byte of the storage of the tensor at
// position of a call, which the replay binds an external slot to
// (CrucibleContext::bind_external_read_), as storage_key_of gives it.
[[nodiscard]] static ::fixy::Option<::fixy::AddressKey> storage_key_at(CallTensors const& call, uint32_t position) {
    return storage_key_of(tensor_of_call(call, position));
}

// The scalars of the place of a tensor of a supported kind (tensor_kind.h):
// own_scalars_of, and the enums of PyTorch.  A supported tensor is strided.
// O(1).
[[nodiscard]] static PlaceScalars place_scalars_of(SupportedTensor const& tensor) noexcept {
    PlaceScalars scalars = own_scalars_of(tensor);
    scalars.dtype = static_cast<int8_t>(tensor.scalar_type());
    scalars.device_type = static_cast<int8_t>(tensor.device().type());
    scalars.device_index = tensor.device().index();
    scalars.layout = static_cast<int8_t>(c10::Layout::Strided);
    return scalars;
}

// The place of the tensor at position of a call, into place.  False for an
// undefined tensor and for a tensor of a kind that the record path does not
// read, such as one of a rank past kMaxTensorNDim.  Linear in the rank.
[[nodiscard]] static bool fill_place_at(TensorPlace& place, CallTensors const& call, uint32_t position) noexcept {
    return mint_supported_tensor(tensor_of_call(call, position))
        .match(
            [&place](SupportedTensor supported) noexcept {
                if (!supported.is_defined()) return false;
                place.scalars = place_scalars_of(supported);
                fill_place_lanes(place.sizes, supported.sizes());
                fill_place_lanes(place.strides, supported.strides());
                return true;
            },
            [](TensorKind) noexcept { return false; });
}

// True when a tensor of a supported kind has the place.  A tensor of another
// kind has no place.  One mint on each call, then the compare of the scalars,
// and then of the lanes below the rank, which the scalars hold.  Linear in the
// rank.
[[nodiscard]] static bool has_place(at::Tensor const& tensor, TensorPlace const& place) noexcept {
    return mint_supported_tensor(tensor).match(
        [&place](SupportedTensor supported) noexcept {
            return supported.is_defined() && place_scalars_of(supported) == place.scalars
                && holds_place_lanes(place.sizes, supported.sizes())
                && holds_place_lanes(place.strides, supported.strides());
        },
        [](TensorKind) noexcept { return false; });
}

// The key of an address that the Vigil gives for an external slot
// (Vigil::read_external_data).
[[nodiscard]] static ::fixy::AddressKey key_of(crucible::TensorData const& data) noexcept {
    return ::fixy::mint_address_key(::foundation::core::foreign_pointer(data.address()));
}

// True when grad mode is on for the calling thread.
[[nodiscard]] static bool is_grad_mode_enabled() noexcept { return c10::GradMode::is_enabled(); }

// The state of the calling thread beside grad mode that changes what an op of
// a forward runs.  A replay calls each kernel at the CPU key, so it runs no
// code that PyTorch puts above that key for the thread.
//
// included and excluded are the words of the two key sets of the thread.
// Inference mode, autocast on a device, a transform of functorch such as vmap,
// the tracer of TorchScript, functionalization and a mode of
// __torch_dispatch__ each change one of them, so one compare of two words
// sees each of these states, also one that this file does not name.
// function_modes is the count of the modes of __torch_function__ on the stack
// of the thread, such as the default device of torch.set_default_device.
// These modes run in Python above the dispatcher and change no key.
// default_dtype is the element type that a new tensor and a Python number
// take.
// fp_mode is the rounding and the flush of subnormal numbers of the thread, which
// torch.set_flush_denormal sets.  A kernel runs in the mode of the call in a replay
// too.  But Python computes numbers in the forward, and a plan holds them as the mode
// of the prepare gave them.
//
// is_recording is true while the gate of the record is open (RecordGate), and
// included never holds its key.  A replay excludes that key, so the gate changes
// no kernel of it, and has_same_results does not read it.
struct DispatchState {
    uint64_t included = 0;
    uint64_t excluded = 0;
    int64_t function_modes = 0;
    int64_t default_dtype = -1;
    ::foundation::core::FpMode fp_mode{};
    bool is_recording = false;

    // True when a forward in the two states runs the same kernels on the same numbers of
    // Python.
    [[nodiscard]] bool has_same_results(DispatchState const& other) const noexcept {
        return included == other.included && excluded == other.excluded && function_modes == other.function_modes
            && default_dtype == other.default_dtype && fp_mode == other.fp_mode;
    }
};

// The dispatch state of the calling thread, which runs the Python of a forward.  O(1):
// four reads of the thread and one of the process.
//
// PyTorch exports no function that gives the two key sets.  So this function
// reads its thread-local variable, and no other function of this file does.
// libc10 opens before this library, so the read calls __tls_get_addr of the
// dynamic loader.  A replay reads the state one time.
[[nodiscard]] static DispatchState read_dispatch_state() {
    const c10::impl::LocalDispatchKeySet keys = c10::impl::tls_local_dispatch_key_set();
    return DispatchState{.included = keys.included_.remove(c10::DispatchKey::Crucible).raw_repr(),
                         .excluded = keys.excluded_.raw_repr(),
                         .function_modes = at::impl::PythonTorchFunctionTLS::stack_len(),
                         .default_dtype = static_cast<int8_t>(c10::get_default_dtype_as_scalartype()),
                         .fp_mode = ::foundation::os::FpControlWord::read().mode(),
                         .is_recording = keys.included_.has(c10::DispatchKey::Crucible)};
}

// A private member of a class of PyTorch, for a fact that no function of it gives.  The
// names are the ones of PyTorch 2.16.  A version with another name stops the build.
[[nodiscard]] static consteval std::meta::info private_member_of(std::meta::info type, char const* name) {
    return ::foundation::reflect::member_named_in(type, std::meta::access_context::unchecked(), name);
}

[[nodiscard]] CRUCIBLE_INLINE static KernelWords words_of(c10::KernelFunction const& kernel) noexcept {
    c10::BoxedKernel const& boxed = kernel.[:private_member_of(^^c10::KernelFunction, "boxed_kernel_func_"):];
    return KernelWords{
        .functor = std::bit_cast<uint64_t>(boxed.[:private_member_of(^^c10::BoxedKernel, "functor_"):].get()),
        .boxed = std::bit_cast<uint64_t>(boxed.[:private_member_of(^^c10::BoxedKernel, "boxed_kernel_func_"):]),
        .unboxed =
            std::bit_cast<uint64_t>(kernel.[:private_member_of(^^c10::KernelFunction, "unboxed_kernel_func_"):])};
}

// The places of the kernels of an op in its table, for each key at which a plain
// forward on the CPU can find one.  Eager starts at a key above the CPU, and a replay
// at the CPU.  So a kernel that a library of C++ or of Python registers after the
// prepare can move the one and not the other, and a plan compares all four.
//
// No other key counts.  One that a thread turns on, such as autocast, Functionalize or
// PythonDispatcher, is a part of the state that each call compares, and a thread with
// such a key gets no plan (is_plain_state).  A tensor with another key gets none
// either (classify_tensor).  An op that the kernel of this one runs goes through the
// dispatcher in a replay too, so only the ops that a plan holds count.
//
// The table is a part of the entry of the op, and the dispatcher holds each entry in a
// node of a list, so no registration moves it.  The entry can end only after the last
// definition of the op went, and the plan ends before that (is_live_plan).
struct KernelPlaces {
    c10::KernelFunction const* backend_select = nullptr;
    c10::KernelFunction const* autograd = nullptr;
    c10::KernelFunction const* inplace_or_view = nullptr;
    c10::KernelFunction const* cpu = nullptr;

    [[nodiscard]] bool operator==(KernelPlaces const&) const noexcept = default;
};

// One operator of a plan: the places of its kernels, and their words at the prepare
// (is_live_plan).  Many ops of a plan have one operator, and one look at its entry is enough
// for all of them.
struct PlanOperator {
    KernelPlaces places{};
    OpKernelWords kernels{};

    [[nodiscard]] bool operator==(PlanOperator const&) const noexcept = default;
};

// The words of the kernels that stand in the places of now.  O(1): sixteen loads.
[[nodiscard]] CRUCIBLE_INLINE static OpKernelWords read_kernels(KernelPlaces const& places) noexcept {
    return OpKernelWords{.backend_select = words_of(*places.backend_select),
                         .autograd = words_of(*places.autograd),
                         .inplace_or_view = words_of(*places.inplace_or_view),
                         .cpu = words_of(*places.cpu)};
}

// Whether an op has a kernel or a fallback for a key.
[[nodiscard]] static bool has_kernel(c10::OperatorHandle const& handle, c10::DispatchKey key) {
    return handle.hasComputedKernelForDispatchKey(key);
}

[[nodiscard]] static KernelPresence kernels_present(c10::OperatorHandle const& handle) {
    return KernelPresence{.backend_select = has_kernel(handle, c10::DispatchKey::BackendSelect),
                          .autograd = has_kernel(handle, c10::DispatchKey::AutogradCPU),
                          .inplace_or_view = has_kernel(handle, c10::DispatchKey::ADInplaceOrView),
                          .cpu = has_kernel(handle, c10::DispatchKey::CPU)};
}

// The place of the kernel of an op for a key of KernelPlaces.  The scan of the prepare
// gave no plan for an op with no kernel there (MISSING_KERNEL), so the check holds.
[[nodiscard]] static c10::KernelFunction const* place_of_kernel(c10::OperatorHandle const& handle,
                                                                c10::DispatchKey key) {
    CRUCIBLE_FATAL_INVARIANT(has_kernel(handle, key));
    return &handle.lookup(c10::DispatchKeySet{key});
}

[[nodiscard]] static KernelPlaces places_of_kernels(c10::OperatorHandle const& handle) {
    return KernelPlaces{.backend_select = place_of_kernel(handle, c10::DispatchKey::BackendSelect),
                        .autograd = place_of_kernel(handle, c10::DispatchKey::AutogradCPU),
                        .inplace_or_view = place_of_kernel(handle, c10::DispatchKey::ADInplaceOrView),
                        .cpu = place_of_kernel(handle, c10::DispatchKey::CPU)};
}

// Whether the ops of the calling thread reach the recording kernels.
enum class RecordGate : uint8_t {
    closed,
    open,
};

// Opens or closes the gate of the record of the calling thread: the key of
// Crucible in its included key set.  With a closed gate an op takes the path of
// a program with no session.  The TLS mode stays as it is, so a body of
// unrecorded() records nothing with either gate.  O(1).
static void set_record_gate(RecordGate gate) {
    c10::impl::tls_set_dispatch_key_included(c10::DispatchKey::Crucible, gate == RecordGate::open);
}

// True when the state includes a key past the ones of each thread and the key of the
// session, such as the one of a mode of __torch_dispatch__, which sees each op.
[[nodiscard]] static bool has_added_key(DispatchState const& state) noexcept {
    return (state.included & ~c10::default_included_set.raw_repr()) != 0;
}

// True when a replay can stand for the ops of the state: no function mode,
// no added key (has_added_key), and no excluded key past the ones of each thread
// and the autograd keys, which inference mode excludes.
[[nodiscard]] static bool is_plain_state(DispatchState const& state) noexcept {
    const c10::DispatchKeySet excluded = c10::DispatchKeySet::from_raw_repr(state.excluded);
    return state.function_modes == 0 && !has_added_key(state)
        && (excluded - c10::autograd_dispatch_keyset) == c10::default_excluded_set;
}

// The source of a type of a schema argument that is no Optional.
[[nodiscard]] static ArgumentSource plain_source_of(c10::Type const& type) noexcept {
    const c10::TypeKind kind = type.kind();
    if (kind == c10::TypeKind::TensorType) return ArgumentSource::Tensor;
    if (kind == c10::TypeKind::IntType || kind == c10::TypeKind::SymIntType || kind == c10::TypeKind::ScalarTypeType
        || kind == c10::TypeKind::LayoutType || kind == c10::TypeKind::MemoryFormatType)
        return ArgumentSource::Integer;
    if (kind == c10::TypeKind::FloatType) return ArgumentSource::Float;
    if (kind == c10::TypeKind::BoolType) return ArgumentSource::Bool;
    if (kind == c10::TypeKind::NumberType) return ArgumentSource::Scalar;
    if (kind == c10::TypeKind::StringType) return ArgumentSource::Text;
    if (kind == c10::TypeKind::DeviceObjType) return ArgumentSource::Device;
    if (kind == c10::TypeKind::ListType) {
        c10::Type const& element = *type.castRaw<c10::ListType>()->getElementType();
        if (element.kind() == c10::TypeKind::IntType || element.kind() == c10::TypeKind::SymIntType)
            return ArgumentSource::IntegerList;
        if (element.kind() == c10::TypeKind::TensorType) return ArgumentSource::TensorList;
        if (element.kind() == c10::TypeKind::OptionalType
            && element.castRaw<c10::OptionalType>()->getElementType()->kind() == c10::TypeKind::TensorType)
            return ArgumentSource::OptionalTensorList;
    }
    return ArgumentSource::Refused;
}

[[nodiscard]] static ArgumentPlan plan_of(c10::Argument const& argument) noexcept {
    c10::Type const& type = *argument.real_type();
    const bool is_optional = type.kind() == c10::TypeKind::OptionalType;
    c10::Type const& payload = is_optional ? *type.castRaw<c10::OptionalType>()->getElementType() : type;
    const ArgumentSource source = plain_source_of(payload);
    if (source == ArgumentSource::Tensor && is_optional)
        return ArgumentPlan{.source = ArgumentSource::OptionalTensor, .is_optional = true};
    return ArgumentPlan{.source = source, .is_optional = is_optional};
}

// The operator of a schema hash, or none when its name is in no schema table
// or names no operator of the dispatcher.  The answer is the std::optional of
// the dispatcher: the Option of the base takes no type of PyTorch.
[[nodiscard]] static std::optional<c10::OperatorHandle> operator_of_hash(crucible::SchemaHash schema_hash) {
    for (const crucible::InternedSchemaName& name : crucible::schema_name(schema_hash)) {
        const std::string_view full{::foundation::core::foreign_c_str(name.value())};
        const std::size_t scope = full.find("::");
        const std::size_t dot = full.find('.', scope == std::string_view::npos ? 0 : scope + 2);
        const std::string_view base = full.substr(0, dot);
        const std::string_view overload = dot == std::string_view::npos ? std::string_view{} : full.substr(dot + 1);
        return c10::Dispatcher::singleton().findSchema(c10::OperatorName{std::string{base}, std::string{overload}});
    }
    return std::nullopt;
}

// True when an argument is a list of tensors, such as Tensor[] or Tensor?[],
// or an optional one: the record holds one input for each tensor of it.
[[nodiscard]] static bool is_tensor_list(c10::Argument const& argument) {
    c10::Type const& type = *argument.real_type();
    c10::Type const& list =
        type.kind() == c10::TypeKind::OptionalType ? *type.castRaw<c10::OptionalType>()->getElementType() : type;
    if (list.kind() != c10::TypeKind::ListType) return false;
    c10::Type const& element = *list.castRaw<c10::ListType>()->getElementType();
    c10::Type const& payload = element.kind() == c10::TypeKind::OptionalType
                                 ? *element.castRaw<c10::OptionalType>()->getElementType()
                                 : element;
    return payload.kind() == c10::TypeKind::TensorType;
}

// The shape of one argument of a schema.
[[nodiscard]] static ArgumentShape shape_of(c10::Argument const& argument) {
    return ArgumentShape{.plan = plan_of(argument),
                         .is_tensor_list = is_tensor_list(argument),
                         .is_written = argument.alias_info() != nullptr && argument.alias_info()->isWrite(),
                         .is_bool = argument.real_type()->kind() == c10::TypeKind::BoolType};
}

// The shapes of the arguments of a schema into shapes, or false for a schema
// of more than kReplayMaxArguments arguments.  Linear in the arguments.
[[nodiscard]] static bool read_shapes(c10::FunctionSchema const& schema, ArgumentShapes& shapes) {
    for (c10::Argument const& argument : schema.arguments()) {
        if (shapes.append(shape_of(argument)).is_err()) return false;
    }
    return true;
}

// The scalar of PyTorch of a scalar slot of the tag tag and the bits value.
[[nodiscard]] static c10::Scalar scalar_of(uint32_t tag, int64_t value) {
    if (tag == kTagInt) return c10::Scalar{value};
    if (tag == kTagFloat) return c10::Scalar{::fixy::bit_cast<double>(value)};
    return c10::Scalar{value != 0};
}

// The boxed arguments of one op, with one value of PyTorch for each argument
// that push_argument gives.  The build of a wrapped number calls no op of the
// dispatcher, so no op of the build reaches the Vigil.  The kernels read the
// tensor and write no byte of it, so each call takes the one tensor of the
// plan.  A tensor and an absent optional are an empty value, and a list of
// tensors holds empty tensors.
struct BoxedArguments {
    torch::jit::Stack values{};

    void push_empty() { values.emplace_back(); }
    void push_wrapped(uint32_t tag, int64_t value) {
        values.emplace_back(at::native::wrapped_scalar_tensor(scalar_of(tag, value)));
    }
    void push_integer(int64_t value) { values.emplace_back(value); }
    void push_floating(double value) { values.emplace_back(value); }
    void push_boolean(bool value) { values.emplace_back(value); }
    void push_scalar(uint32_t tag, int64_t value) { values.emplace_back(scalar_of(tag, value)); }
    void push_device(int8_t type, int8_t index) {
        values.emplace_back(c10::Device{static_cast<c10::DeviceType>(type), index});
    }
    template <class ForEach>
    void push_integer_list(ForEach&& for_each) {
        c10::List<int64_t> elements;
        for_each([&elements](int64_t element) { elements.push_back(element); });
        values.emplace_back(std::move(elements));
    }
    template <class ForEach>
    void push_text(ForEach&& for_each) {
        std::string text;
        for_each([&text](char character) { text.push_back(character); });
        values.emplace_back(std::move(text));
    }
    void push_tensor_list(uint32_t length) {
        c10::List<at::Tensor> tensors;
        tensors.resize(length);
        values.emplace_back(std::move(tensors));
    }
    void push_optional_tensor_list(uint32_t length) {
        c10::List<std::optional<at::Tensor>> tensors;
        tensors.resize(length);
        values.emplace_back(std::move(tensors));
    }
};

// The kernel of one packed op of depth zero.  An operator handle has no empty value, so the handle
// has no initializer: pack_ops gives it.
struct KernelStep {
    c10::OperatorHandle handle;
    PackedOp op{};
};

// One boxed argument of an op in a plan.  The prepare builds it one time: a scalar argument or a
// bound tensor (take_bound_sources), or an empty value in the place of each other tensor.
struct PlanArgument {
    c10::IValue value{};

    // Puts a tensor into a place of an argument that is a list of tensors.  Each copy of the
    // argument shares the list.
    void set_element(uint16_t element, at::Tensor tensor) const { value.toList().set(element, std::move(tensor)); }
};

// The kernels of a plan, which no call changes.  arguments holds the boxed arguments of each
// op, one op after the other.  A call copies the ones of an op into its stack and puts the
// tensor of each input in its place.
struct ReplayKernels {
    ::fixy::HeapArray<KernelStep, ::fixy::UntilReplaced> steps{};
    ::fixy::HeapArray<PlanArgument, ::fixy::UntilReplaced> arguments{};
    ::fixy::HeapArray<ValueUse, ::fixy::UntilReplaced> uses{};
    // Each operator of the ops, one time (list_operators).
    ::fixy::HeapArray<PlanOperator, ::fixy::UntilReplaced> operators{};
    // The parameters and the buffers of the bound module at the prepare, in
    // the order of their positions.
    std::vector<at::Tensor> bound{};
    // The row of each bound tensor that an op reads or that the forward asked for a fact, in
    // the order of the first reads.  A call compares each one (holds_row), so a parameter
    // whose data moved gives BINDING.  A bound tensor that the forward returned has a source
    // in the place of a row (take_bound_sources).
    ::fixy::HeapArray<BoundRow, ::fixy::UntilReplaced> rows{};
};

// True when the schema returns count tensors and no other value.  A list of
// one tensor is one output in the record and no tensor in the boxed stack, so
// it gives false.  Linear in the returns.
[[nodiscard]] static bool returns_tensors(c10::FunctionSchema const& schema, uint32_t count) {
    for (c10::Argument const& returned : schema.returns()) {
        if (returned.real_type()->kind() != c10::TypeKind::TensorType) return false;
    }
    return schema.returns().size() == count;
}

// True when the schema returns one list of tensors and no other value, such as
// split and chunk.  The record holds one output for each tensor of it.
[[nodiscard]] static bool returns_tensor_list(c10::FunctionSchema const& schema) {
    return schema.returns().size() == 1
        && plain_source_of(*schema.returns().front().real_type()) == ArgumentSource::TensorList;
}

// True when a call of the operator at the CPU key gives an input with the
// negative or the conjugate bit to a kernel that does not apply it
// (has_value_bit_input).  An operator with a kernel of
// CompositeImplicitAutograd runs other operators through the dispatcher, and
// the fallback of the bit then runs for each of them, as in the eager forward.
[[nodiscard]] static bool loses_value_bit(RecordedOp const& op, c10::OperatorHandle const& handle) {
    return has_value_bit_input(op) && !handle.hasKernelForDispatchKey(c10::DispatchKey::CompositeImplicitAutograd);
}

// True when an op names an operator of the dispatcher whose schema takes the
// records of the op, returns its outputs as tensors, keeps the view of each
// argument that it writes, and applies the value bits of its inputs.  Linear
// in the arguments.
[[nodiscard]] static bool can_call(RecordedOp const& op) {
    const std::optional<c10::OperatorHandle> handle = operator_of_hash(op.schema_hash);
    if (!handle.has_value()) return false;
    c10::FunctionSchema const& schema = handle->schema();
    ArgumentShapes shapes{};
    DecodedArguments decoded{};
    return read_shapes(schema, shapes) && decode_arguments(op, shapes.view(), decoded)
        && (returns_tensors(schema, op.num_outputs) || returns_tensor_list(schema))
        && keeps_written_views(op, shapes.view(), decoded) && !loses_value_bit(op, *handle);
}

// DONE when a replay can call each op of depth zero (can_call), else
// ARGUMENT_KIND, with the first other op in refused_op.  Linear in the ops and
// the arguments of each.
[[nodiscard]] static uint32_t check_calls(CopiedRegion const& region, RefusedOp& refused_op) {
    return check_calls_with(region, refused_op, [](RecordedOp const& op) { return can_call(op); });
}

// The source of the draws of an operator: an argument of the type Generator, or
// else the default generator for an operator with the tag
// nondeterministic_seeded.  An operator with a kernel of
// CompositeImplicitAutograd decomposes into other ops, which reach the Vigil
// as its nested ops, so its own tag says nothing: the scan reads the nested
// ops.  Thus aten::dropout of a module in eval mode, which draws nothing,
// replays, and its draws in train mode are a nested op, such as
// aten::native_dropout or aten::bernoulli_.  Linear in the arguments of the
// schema.
[[nodiscard]] static DrawSource draw_source_of(c10::OperatorHandle const& handle) {
    if (handle.hasKernelForDispatchKey(c10::DispatchKey::CompositeImplicitAutograd)) return DrawSource::none;
    for (c10::Argument const& argument : handle.schema().arguments()) {
        c10::Type const& type = *argument.real_type();
        c10::Type const& payload =
            type.kind() == c10::TypeKind::OptionalType ? *type.castRaw<c10::OptionalType>()->getElementType() : type;
        if (payload.kind() == c10::TypeKind::GeneratorType) return DrawSource::argument;
    }
    return handle.hasTag(at::Tag::nondeterministic_seeded) ? DrawSource::default_generator : DrawSource::none;
}

// True when the sizes of an output of the operator depend on the values of its
// inputs: it carries the tag dynamic_output_shape, as aten::nonzero and
// aten::unique_dim do.  The scan reads the nested ops of an operator with a
// kernel of CompositeImplicitAutograd, as for the draws (draw_source_of).
[[nodiscard]] static bool has_dynamic_shape(c10::OperatorHandle const& handle) {
    return handle.hasTag(at::Tag::dynamic_output_shape)
        && !handle.hasKernelForDispatchKey(c10::DispatchKey::CompositeImplicitAutograd);
}

// The outcome of one op for the scan of scan_refused_ops (refusal_of), from
// its operator of the dispatcher.  An op with more arguments than a replay
// reads gives ARGUMENT_KIND, because no shape tells which input it writes.
// forward tells of the draws of the followed forward, and can_draw becomes
// true for an op with a source of draws.  Linear in the arguments of its schema
// and its inputs.
[[nodiscard]] static uint32_t refusal_of_op(CopiedRegion const& region, RecordedOp const& op, OpDepth depth,
                                            ForwardDraws forward, bool& can_draw) {
    const std::optional<c10::OperatorHandle> handle = operator_of_hash(op.schema_hash);
    const bool has_operator = handle.has_value();
    ArgumentShapes shapes{};
    if (has_operator && !read_shapes(handle->schema(), shapes)) return CRUCIBLE_REPLAY_ARGUMENT_KIND;
    const DrawSource source = has_operator ? draw_source_of(*handle) : DrawSource::none;
    const OperatorFacts facts{.has_operator = has_operator,
                              .draws_random = draws_in_forward(op, source, forward, can_draw),
                              .has_dynamic_shape = has_operator && has_dynamic_shape(*handle),
                              .ends_made_tensor = ends_made_tensor(region, op),
                              .kernels = has_operator ? kernels_present(*handle) : KernelPresence{}};
    return refusal_of(op, depth, facts, shapes.view());
}

// The scan of the ops of a region (scan_refused_ops_with), with the outcome
// of each op from its operator of the dispatcher (refusal_of_op).
[[nodiscard]] static uint32_t scan_refused_ops(CopiedRegion const& region, ForwardDraws forward, bool& can_draw,
                                               RefusedOp& refused_op) {
    return scan_refused_ops_with(region, refused_op,
                                 [&region, forward, &can_draw](RecordedOp const& op, OpDepth depth) {
                                     return refusal_of_op(region, op, depth, forward, can_draw);
                                 });
}

// Packs the ops of a region that check_calls took into the kernels of a plan.  inputs holds the
// position among bound of the bound tensor of each input (list_input_positions), and values the
// values of each op.  One stack takes the arguments of all ops, so an op needs no block of its
// own.  Linear in the ops and the arguments of each.
static void pack_ops(CopiedOps const& ops, ::fixy::HeapArray<InputPositions, ::fixy::WithHolder> const& inputs,
                     ::fixy::HeapArray<OpValues, ::fixy::WithHolder> const& values, std::span<at::Tensor const> bound,
                     ::foundation::effects::Alloc alloc, ReplayKernels& kernels) {
    BoxedArguments boxed{};
    boxed.values.reserve(count_record_slots(ops));
    PackedRun run{ops, values, alloc};
    kernels.steps = ::fixy::mint_heap_array_with<KernelStep>(
        alloc, ::fixy::HeapCount<KernelStep>::expect_fits(ops.size(), "the steps of a plan fit a layout"),
        [&ops, &inputs, &values, &boxed, &run, bound](std::size_t index) noexcept {
            const RecordedOp op = ops.op_of(*ops.heads().get(index).expect("an op of the region"));
            const std::optional<c10::OperatorHandle> handle = operator_of_hash(op.schema_hash);
            CRUCIBLE_FATAL_INVARIANT(handle.has_value());
            c10::OperatorHandle const& known = *handle;
            c10::FunctionSchema const& schema = known.schema();
            ArgumentShapes shapes{};
            DecodedArguments decoded{};
            const bool is_built = read_shapes(schema, shapes) && decode_arguments(op, shapes.view(), decoded);
            CRUCIBLE_FATAL_INVARIANT(is_built);
            // A tensor takes an empty value in the stack, and a list of tensors
            // a list of empty ones.  Then each bound tensor goes to its place, and
            // the bindings put the other tensors of each call there.
            const std::size_t first = boxed.values.size();
            push_arguments(op, decoded, boxed);
            const OpBindings bindings{
                .tensors = place_bound_tensors(tensor_bindings_of(decoded), inputs, index,
                                               [&boxed, bound, first](TensorBinding const& binding, uint32_t position) {
                                                   boxed.values[first + binding.position] = bound[position];
                                               }),
                .elements = place_bound_tensors(
                    element_bindings_of(decoded), inputs, index,
                    [&boxed, bound, first](ElementBinding const& binding, uint32_t position) {
                        boxed.values[first + binding.position].toList().set(binding.element, bound[position]);
                    }),
                .num_outputs = op.num_outputs,
                .gives_list = returns_tensor_list(schema),
                .state = kernel_state_of(KernelFacts{
                    .is_composite = known.hasKernelForDispatchKey(c10::DispatchKey::CompositeImplicitAutograd),
                    .has_cpu = known.hasKernelForDispatchKey(c10::DispatchKey::CPU),
                    .makes_view = known.hasKernelForDispatchKey(c10::DispatchKey::ADInplaceOrView),
                    .writes_argument = schema.is_mutable(),
                    .is_grad_enabled = op.is_grad_enabled != 0,
                    .is_inference_mode = c10::InferenceMode::is_enabled()})};
            return KernelStep{.handle = known,
                              .op = pack_op(bindings, *values.get(index).expect("the values of an op"),
                                            boxed.values.size() - first, run)};
        });
    kernels.uses = run.copy_uses(alloc);
    kernels.arguments = ::fixy::mint_heap_array_with<PlanArgument>(
        alloc,
        ::fixy::HeapCount<PlanArgument>::expect_fits(boxed.values.size(), "the arguments of a plan fit a layout"),
        [&boxed](std::size_t place) noexcept { return PlanArgument{.value = std::move(boxed.values[place])}; });
}

// True when each bound tensor of a plan has the facts of its row (holds_each_row).
[[nodiscard]] static bool holds_bound_tensors(::fixy::View<BoundRow const> rows,
                                              std::span<at::Tensor const> bound) noexcept {
    return holds_each_row(
        rows, [bound](uint32_t position) noexcept { prefetch_tensor(bound[position]); },
        [bound](uint32_t position) noexcept { prefetch_tensor_parts(bound[position]); },
        [bound](uint32_t position, auto&& body) noexcept { return with_tensor_facts(bound[position], body); });
}

// Each operator of the ops of a region that check_calls took, one time, in the order of the
// first ops (list_distinct).
[[nodiscard]] static ::fixy::HeapArray<PlanOperator> list_operators(CopiedRegion const& region,
                                                                    ::foundation::effects::Alloc alloc) {
    return list_distinct<PlanOperator>(region.ops.size(), alloc, [&region](std::size_t index) noexcept {
        const KernelPlaces places = places_of_kernels(
            operator_of_hash(region.ops.op_of(*region.ops.heads().get(index).expect("an op of the region")).schema_hash)
                .value());
        return PlanOperator{.places = places, .kernels = read_kernels(places)};
    });
}

// The table takes the tensor of each source of a call, and true, when each
// source has the place of the prepare and each bound source the storage of
// the prepare.  Else false, and the caller refuses the call.  Each tensor takes
// one reference.  A source that is an alias gives a tensor with the bytes of its own
// and no gradient state (SlotSource::is_alias).  Linear in the sources and their ranks.
[[nodiscard]] static bool bind_call_sources(std::vector<at::Tensor>& table, ::fixy::View<SlotSource const> sources,
                                            CallTensors const& call) {
    for (SlotSource const& source : sources) {
        at::Tensor const& tensor = tensor_of_call(call, source.position);
        // An argument of the forward has no storage to compare.
        if (!has_place(tensor, source.place) || (source.storage.is_some() && storage_key_of(tensor) != source.storage))
            [[unlikely]]
            return false;
        if (source.is_alias) [[unlikely]]
            table[source.value] = tensor.variable_data();
        else
            table[source.value] = tensor;
    }
    return true;
}

// Replaces the one result of an op, a list of tensors, by its tensors, so the
// stack holds each tensor in the order of the outputs of the record.  True when
// the list has count tensors.  The record holds no undefined tensor of a list,
// so a kernel that gives one has another count.  Linear in the list.
[[nodiscard]] static bool spread_list(torch::jit::Stack& stack, std::size_t count) {
    const c10::IValue list = std::move(stack.front());
    stack.assign_range(list.toListRef());
    return stack.size() == count;
}

// Gives the entry of the table for a tensor that an op of a replay gave its request for a
// gradient.  A kernel below the autograd layer gives a view with no link to its base and a new
// tensor with no graph, and neither asks.  A composite kernel with grad mode on gives a tensor
// with a graph, which asks as the one of its record does.
//
// An op that gives its argument back gives a tensor that somebody else can name: the entry of the
// argument, which is another value, or the program, for a weight.  Each of them keeps its
// request.  So the entry takes an alias of its own, and only a tensor that nobody else names gets
// the request itself.
static void settle_request(at::Tensor& made, bool asks) {
    if (made.requires_grad() == asks) return;
    if (made.use_count() > 1) made = made.variable_data();
    static_cast<void>(made.set_requires_grad(asks));
}

// Calls the kernel of an op on its boxed arguments.  The results take their place in the stack.
// True, because only an op that gives a list can give other results than its record
// (call_kernel_with_lists).
[[nodiscard]] CRUCIBLE_INLINE static bool call_kernel(KernelStep const& step, torch::jit::Stack& stack) {
    const c10::DispatchKeySet cpu{c10::DispatchKey::CPU};
    // The keys of autograd and the key ADInplaceOrView.
    const c10::impl::ExcludeDispatchKeyGuard below{step.op.is_below_autograd ? kInferenceAbsentKeys
                                                                             : c10::DispatchKeySet{}};
    step.handle.redispatchBoxed(step.op.links_base ? cpu.add(c10::DispatchKey::ADInplaceOrView) : cpu, &stack);
    return true;
}

// The same for an op with a list, or for one that switches the grad mode
// (PackedOp::has_list_or_switch): with the tensors of the call in its lists, and after its switch.
// False when the op gives a list of another length than its record.  The function is out of the loop
// of the ops, so each other op pays one test.  It is not cold, because models join and divide
// tensors with each call.  Linear in the tensors of the lists.
template <class GradMode>
[[nodiscard]] CRUCIBLE_NOINLINE static bool
call_kernel_with_lists(KernelStep const& step, PlanWalk<PlanArgument>& walk, torch::jit::Stack& stack,
                       std::vector<at::Tensor> const& table, GradMode& grad_mode) {
    walk.with_filled_lists(
        step.op,
        [&table](PlanArgument const& list, uint16_t element, uint32_t value) {
            list.set_element(element, table[value]);
        },
        [](PlanArgument const& list, uint16_t element, uint32_t /*value*/) { list.set_element(element, at::Tensor{}); },
        [&step, &stack, &grad_mode] {
            grad_mode.run_step(step.op.switches_mode, step.op.is_grad_enabled,
                               [&step, &stack] { static_cast<void>(call_kernel(step, stack)); });
        });
    return !step.op.gives_list || spread_list(stack, step.op.output_count);
}

// The ops of a plan, each one in the state of eager (KernelState), with the
// Crucible key excluded, so no op of the replay reaches the Vigil.  The table
// holds the tensor of each source of the call (bind_call_sources), and it takes
// the tensor of each value that an op makes.  The stack holds the boxed
// arguments of the op that runs.  results takes the tensor of each value that the
// followed forward returned, in order.  An op that gives a list of another length than its
// record gives OUTPUT, and the forward runs eagerly.  That is safe after some
// ops, because a plan writes no tensor of the caller.
//
// The stack shares the lists of tensors of the plan, so a call allocates no list.  The tensors of
// the call go into the lists before the op.  After it an undefined tensor takes each place again,
// and the bound tensors of pack_ops stay.  So the plan holds no argument and no result of a
// call after it.  An error of the kernel drops the plan with its lists.
//
// The table drops each tensor right after its last op (PackedOp::released_count), so
// a replay holds no more memory than the eager forward.  The table and the stack
// end with the call on each path, also after an error of PyTorch.  The table
// holds one tensor for each value of the plan, so a view and its base are two
// tensors of one storage, and an op that writes in place writes the bytes of
// both.  Each output has the request for a gradient of its record
// (RequestCheck), because a later kernel can read that.  Linear in the ops and
// the arguments of each.  The loop is a function of its own, so it shares its
// registers with no other part of the call.
[[nodiscard]] CRUCIBLE_NOINLINE static uint32_t
run_kernels(ReplayKernels const& kernels, ::fixy::HeapArray<BoundResult, ::fixy::HandedOn> const& returned,
            std::vector<at::Tensor>& table, ReplayResults& results) {
    const c10::impl::ExcludeDispatchKeyGuard no_crucible{c10::DispatchKey::Crucible};
    torch::jit::Stack stack{};
    stack.reserve(kReplayMaxTensors);
    PlanWalk<PlanArgument> walk{kernels.arguments.view(), kernels.uses.view()};
    // The caller has grad mode off (enter_replay).  Between two ops of a run the mode stays on, and
    // nothing of this loop outside of a kernel reads it: not the arguments, not the move of the
    // outputs, not settle_request and not the release.
    ModeOfSteps<c10::GradMode::set_enabled> grad_mode{};
    for (KernelStep const& step : kernels.steps) {
        stack.clear();
        walk.take_arguments(
            step.op, [&stack](auto&& argument) { stack.push_back(std::forward<decltype(argument)>(argument).value); },
            [&table](uint32_t value) { return PlanArgument{.value = table[value]}; });
        if (!(step.op.has_list_or_switch ? call_kernel_with_lists(step, walk, stack, table, grad_mode)
                                         : call_kernel(step, stack))) [[unlikely]]
            return CRUCIBLE_REPLAY_OUTPUT;
        // Each output moves out of the stack, so only the table holds it.
        walk.take_outputs(
            step.op,
            [&stack, &table](uint32_t position, uint32_t value) {
                table[value] = std::move(stack[position]).toTensor();
            },
            [&table](uint32_t value, bool asks) { settle_request(table[value], asks); });
        walk.take_released(step.op, [&table](uint32_t value) { table[value].reset(); });
    }
    // No op released these tensors, and no two results have one value.
    return holds_each_result(returned,
                             [&table, &results](uint32_t value) {
                                 results.push_back(std::move(table[value]));
                                 return results.back().defined();
                             })
             ? CRUCIBLE_REPLAY_DONE
             : CRUCIBLE_REPLAY_OUTPUT;
}

// The plan of the replay of the active region of one Vigil (prepare_replay).
// The dispatch state of the prepare is a part of its key too: a call under
// another state gives DISPATCH_STATE.  A call after a library registered a kernel
// for an op of the plan gives STALE (KernelPlaces), and so does one after the last
// definition of any operator went (ended_operators).
//
// The binding reads the live tensors that the wrapper passes on each call,
// never an address cached in the plan.  The storage of each bound source is
// only a check: a parameter or a buffer whose storage moved gives BINDING, and
// the wrapper prepares again.
//
// The plan holds copies and op handles, and no part of the region, so the
// region can end before it.
//
// warm_inputs holds a copy of each argument of the prepare until a follow
// proves the plan on other bytes (run_plan).  The first follows of a plan
// compare the replay with the eager forward on the inputs of the prepare, and
// inputs such as zeros can give equal bits for a wrong plan.  An empty list
// marks a proven plan.  The list of a forward with no tensor argument is empty
// from the prepare on: no input of such a forward can vary, so the first follows
// prove its plan.
//
// A plan can hold an op that has a source of draws (DrawSource), such as an
// attention with a dropout of 0.  The followed forward drew nothing, and on the
// CPU such an op draws by its numbers and its sizes, which the plan fixes.  So a
// replay draws nothing.  The caller of a follow measures that
// (ReplayStatus::can_draw).
struct ReplayPlan {
    PlanKey key{};
    DispatchState state{};
    uint64_t ended_operators = 0;
    uint32_t n_bound = 0;
    uint32_t n_args = 0;
    BoundSources sources{};
    ReplayKernels kernels{};
    std::vector<at::Tensor> warm_inputs{};
};

// The plans, one for each place.  The replay module gives each plan its place, and
// it gives the place to no other plan before drop_replay.  Only the thread that
// holds the Vigil of a plan reads, writes or drops it, under the GIL, or any
// thread after the end of that Vigil.  A replay takes the plan out of its place for
// the run of the kernels and puts it back after, so an error of PyTorch in a kernel
// drops the plan.
//
// A plan holds copies of the ops of its region and no part of the region.  So
// the region can leave the cache of the Vigil, and the store can end it.
//
// Each place holds a box, so a replay moves one pointer out of its place and back.
using PlanBox = ::fixy::Box<ReplayPlan>;
CRUCIBLE_PROCESS_WIDE inline constinit crucible::vessel::GilSlots<PlanBox, kPlanPlaces> replay_plans{};

// One tensor that the followed forward of a call returned: its position in the
// call, or the slot that holds its storage and its view, as the watch of the
// forward tells them.  An undefined tensor stands for a result that is no plain
// tensor.  A tensor with a function of autograd requires a gradient too.  Linear
// in the tensors of the call and the outputs of the region.
[[nodiscard]] static ReturnedTensor returned_tensor_of(CallTensors const& call, at::Tensor const& returned,
                                                       crucible::Vigil& vigil, crucible::VigilFgCtx const& fg) {
    // Each tensor of a call is defined, so no position holds an undefined result.
    ReturnedTensor facts{.call_position = find_position(call.n_tensors(), [&call, &returned](uint32_t position) {
                             return tensor_of_call(call, position).is_same(returned);
                         })};
    const bool is_plain = mint_supported_tensor(returned).match(
        [mode = c10::InferenceMode::is_enabled()](SupportedTensor plain) noexcept {
            return is_result_of_replay(plain, mode);
        },
        [](TensorKind) noexcept { return false; });
    if (facts.call_position.is_some() || !is_plain || !fill_meta(facts.view, returned)) return facts;
    facts.slot = vigil.find_watched_slot(fg, crucible::storage_key(facts.view));
    return facts;
}

// Each returned tensor of a call (returned_tensor_of), in order.
[[nodiscard]] static ::fixy::HeapArray<ReturnedTensor> list_returned_tensors(CallTensors const& call,
                                                                             crucible::Vigil& vigil,
                                                                             crucible::VigilFgCtx const& fg,
                                                                             ::foundation::effects::Alloc alloc) {
    return ::fixy::mint_heap_array_with<ReturnedTensor>(
        alloc,
        ::fixy::HeapCount<ReturnedTensor>::expect_fits(call.returned.size(), "the returned tensors fit a layout"),
        [&call, &vigil, &fg](std::size_t index) noexcept {
            return returned_tensor_of(call, call.returned[index], vigil, fg);
        });
}

// The values of the ops of a region, the sources of the values that no op
// makes, and the values of the returned tensors, into out, and DONE.
// bind_sources_with decides, and this function reads the tensors of the call
// for it, with the bounds of that function.
[[nodiscard]] static uint32_t bind_sources(crucible::vessel::GilHeld const& gil, CopiedRegion const& region,
                                           CallTensors const& block, crucible::Vigil& vigil,
                                           crucible::VigilFgCtx const& fg, ::foundation::effects::Alloc alloc,
                                           BoundSources& out) {
    const ::fixy::HeapArray<ReturnedTensor> returned = list_returned_tensors(block, vigil, fg, alloc);
    return bind_sources_with(
        region,
        CallCounts{
            .bound = block.n_bound(), .made = block.n_made, .asked = block.n_asked, .tensors = block.n_tensors()},
        returned.view(), vigil, fg, alloc, out, [](crucible::TensorData const& live) noexcept { return key_of(live); },
        [&block](uint32_t position) noexcept { return storage_key_at(block, position); },
        [&block](uint32_t position) noexcept {
            CallTensorFacts facts{};
            facts.is_described =
                fill_meta_at(facts.layout, block, position) && fill_place_at(facts.place, block, position)
                && fill_storage_holders(facts.storage_holders, mint_supported_tensor(tensor_of_call(block, position)));
            return facts;
        },
        [&block](uint32_t one, uint32_t other) noexcept { return are_same_at(block, one, other); },
        [&gil](crucible::StorageKey const& storage) noexcept { return find_made_tensor(gil, storage); },
        [&block](uint32_t position) {
            // PyTorch gives a tensor of an inference mode no request outside of such a mode.
            at::Tensor const& copy = tensor_of_call(block, position);
            return (!copy.is_inference() || c10::InferenceMode::is_enabled())
                && copy.set_requires_grad(true).requires_grad();
        });
}

// The plan of the active region for the tensors of one call (prepare_replay)
// into plan, and DONE, or the outcome that refuses it.  draws tells of the
// generator across the followed forward.  status takes the refused op and
// whether an op of the plan can draw.  Linear in the ops of the region and the
// arguments of each, and then the bounds of bind_sources_with.
[[nodiscard]] static uint32_t prepare_plan(crucible::vessel::GilHeld const& gil, CopiedRegion const& region,
                                           CallTensors const& block, crucible::Vigil& vigil,
                                           crucible::VigilFgCtx const& fg, ::foundation::effects::Alloc alloc,
                                           ForwardDraws draws, ReplayPlan& plan, ReplayStatus& status) {
    // A mode can add its own ops to the region, so the state of the thread
    // comes before the ops.
    plan.state = read_dispatch_state();
    if (!is_plain_state(plan.state)) return CRUCIBLE_REPLAY_DISPATCH_STATE;
    // An op that a replay refuses breaks the contract of the forward, so the
    // scan comes before each other check of the region.
    return run_checks(
        [&region, draws, &status] { return scan_refused_ops(region, draws, status.can_draw, status.refused_op); },
        [&region, &status] { return check_region_slots(region, status.refused_op); },
        [&region, &status] { return check_calls(region, status.refused_op); },
        [&gil, &region, &block, &vigil, &fg, alloc, &plan] {
            return bind_sources(gil, region, block, vigil, fg, alloc, plan.sources);
        },
        [&region, &block, alloc, &plan]() -> uint32_t {
            plan.n_bound = block.n_bound();
            plan.n_args = block.n_tensors() - block.n_bound();
            const BoundPlaces places = take_bound_sources(region, plan.n_bound, plan.sources, alloc);
            // The packed ops hold what a call reads of these values, so the values end here.
            const ::fixy::HeapArray<OpValues, ::fixy::WithHolder> ops = std::move(plan.sources.ops);
            pack_ops(region.ops, places.inputs, ops, block.bound, alloc, plan.kernels);
            plan.kernels.operators = list_operators(region, alloc);
            plan.kernels.rows =
                build_rows(places.taken, alloc, [bound = block.bound](uint32_t position, auto&& body) noexcept {
                    return with_tensor_facts(bound[position], body);
                });
            return CRUCIBLE_REPLAY_DONE;
        });
}

// True when two arguments of a call are one tensor.  A forward can branch on
// x is y, which runs no op.  The prepare gives AMBIGUOUS for such a call, so
// each plan stands for a forward whose arguments are distinct tensors.
// Quadratic in the arguments: no compare for one, and one compare for two.
[[nodiscard]] static bool has_equal_arguments(std::span<at::Tensor const> args) noexcept {
    return has_equal_pair(args.size(), [args](std::size_t position, std::size_t earlier) noexcept {
        return args[position].unsafeGetTensorImpl() == args[earlier].unsafeGetTensorImpl();
    });
}

// A copy of the bytes of a tensor in one run of memory.  It runs with the Crucible key
// excluded, so its op does not reach the Vigil.  Linear in the bytes.
[[nodiscard]] static at::Tensor copy_of(at::Tensor const& tensor) {
    const c10::impl::ExcludeDispatchKeyGuard no_crucible{c10::DispatchKey::Crucible};
    return tensor.clone(at::MemoryFormat::Contiguous);
}

// A copy of each argument of a prepare (copy_of).  Linear in the bytes.
[[nodiscard]] static std::vector<at::Tensor> copy_inputs(std::span<at::Tensor const> args) {
    std::vector<at::Tensor> copies{};
    copies.reserve(args.size());
    for (at::Tensor const& argument : args)
        copies.push_back(copy_of(argument));
    return copies;
}

// The bytes of a tensor that lies in one run of memory of the host.  Each tensor
// of a plan is on the CPU: the prepare refuses a region with a tensor on another
// device (check_calls_with), each argument of a prepare is a source of an op of
// the region (bind_sources_with), and a later call with an argument on another
// device gives BINDING before the compare of the bytes (bind_call_sources).
[[nodiscard]] static ::fixy::View<std::byte const> bytes_in(at::Tensor const& tensor) {
    return ::fixy::mint_foreign_view(static_cast<std::byte const*>(tensor.const_data_ptr()),
                                     ::fixy::ElementCount{tensor.nbytes()});
}

// The copies of the tensors that the last watched forward made from data (MakeWatch), up to
// drop_made_tensors.  No code of the program sees a copy, so the end of one runs no code of
// Python.  The first watch makes the list.
using MadeCopies = ::foundation::core::Immortal<std::vector<at::Tensor>>;
CRUCIBLE_PROCESS_WIDE inline constinit crucible::vessel::GilCell<MadeCopies> made_copies{};

// Takes each copy out of the list, and ends them after the frame of the list.
static void empty_made_copies(crucible::vessel::GilHeld const& gil) noexcept {
    const std::vector<at::Tensor> ended = made_copies.with(gil, [](MadeCopies& copies) noexcept {
        if (copies.is_filled()) return std::exchange(*copies.get(), std::vector<at::Tensor>{});
        static_cast<void>(copies.fill());
        return std::vector<at::Tensor>{};
    });
}

// The storage of a tensor whose copy a plan can hold in its place, or none.  The tensor lies
// in one run, and its storage has a known generation, which names it after its end.  The
// storage also owns its bytes.  torch.from_numpy gives a tensor that shares them with an
// object of Python, and that object can change them with no op.
//
// The tensor has no object of Python.  PyTorch makes that object after the last op of
// torch.tensor and of new_tensor.  So no code of the program can have the tensor, and a
// detach_ that the program causes later, such as the one of the setter of _grad_fn, ends no
// make.
//
// The thread has no mode of the dispatcher that would see the op of the copy
// (has_added_key).  A forward under such a mode gets no plan (is_plain_state).
// torch.tensor excludes the key of the tracer around its detach_, so the state here is
// never the plain one.
[[nodiscard]] static ::fixy::Option<crucible::StorageKey> storage_of_new_tensor(at::Tensor const& tensor) noexcept {
    if (!mint_supported_tensor(tensor).match(
            [](SupportedTensor supported) noexcept {
                return supported.is_defined() && supported.is_contiguous() && supported.storage_impl().resizable();
            },
            [](TensorKind) noexcept { return false; })
        || tensor.unsafeGetTensorImpl()->pyobj_slot()->load_pyobj() != nullptr || has_added_key(read_dispatch_state()))
        return ::fixy::none;
    return known_storage_of([&tensor](crucible::TensorMeta& meta) noexcept { return fill_meta(meta, tensor); });
}

void keep_made_tensor(MakeStep step, at::Tensor const& made) noexcept {
    note_make_step(
        step, CrucibleHandle{crucible_dispatch_get_tls_context()},
        [&made] noexcept { return storage_of_new_tensor(made); },
        [&made](crucible::vessel::GilHeld const& gil) noexcept {
            made_copies.with(gil,
                             [copy = copy_of(made)](MadeCopies& copies) noexcept { copies.get()->push_back(copy); });
        });
}

// True when each argument of a call has the bytes of its copy.  Each argument
// has the place of the prepare, so the two have one count of bytes.  The
// compare stops at the first difference.  An argument that does not lie in one
// run of memory takes a copy first.  Linear in the bytes up to the difference.
[[nodiscard]] static bool has_warm_inputs(std::vector<at::Tensor> const& copies, std::span<at::Tensor const> args) {
    const c10::impl::ExcludeDispatchKeyGuard no_crucible{c10::DispatchKey::Crucible};
    return holds_below(args.size(), [&copies, args](std::size_t position) {
        const at::Tensor run = args[position].contiguous();
        return ::fixy::equal(bytes_in(run), bytes_in(copies[position]));
    });
}

// One forward through a plan (run_replay), with the tensor arguments of the
// call and the bound tensors of the prepare.  The caller checked the key of
// the plan.  The arguments must be distinct tensors, each source must have the
// place of the prepare, and each bound source its storage, else BINDING and no
// op runs.  A plan that no follow proved gives UNPROVEN and runs no op for
// other input bytes than those of the prepare (run_on_inputs), and the caller
// sends the call to a follow.  Linear in the sources, the ops and the arguments
// of each, and quadratic in the arguments of the call.
//
// The end of inference_mode puts back the key set of its start.  So a loop that
// enters it for each batch opens the gate of the record again and again.  When
// the gate was closed at the prepare and no region can hold an op, the replay
// closes it, as the exit of an eager forward does (mark_forward).
[[nodiscard]] static uint32_t run_plan(ReplayPlan& plan, std::span<at::Tensor const> args, ReplayUse use,
                                       crucible::Vigil const& vigil, ReplayResults& results) {
    if (args.size() != plan.n_args || has_equal_arguments(args)) return CRUCIBLE_REPLAY_BINDING;
    const DispatchState state = read_dispatch_state();
    if (!state.has_same_results(plan.state)) return CRUCIBLE_REPLAY_DISPATCH_STATE;
    if (state.is_recording && !plan.state.is_recording && !vigil.can_hold_ops()) set_record_gate(RecordGate::closed);
    const ::fixy::View<SlotSource const> sources =
        plan.sources.sources.view().window(0, plan.sources.count).expect("the sources of the plan");
    // The tensor of each value of the call (RegionValues).  It ends with the
    // call on each path, so the plan holds no tensor of a call.
    std::vector<at::Tensor> table(plan.sources.value_count);
    if (!holds_bound_tensors(plan.kernels.rows.view(), plan.kernels.bound)
        || !bind_call_sources(table, sources, CallTensors{.bound = plan.kernels.bound, .args = args}))
        return CRUCIBLE_REPLAY_BINDING;
    return run_on_inputs(
        plan.warm_inputs.empty(), use,
        [&warm_inputs = plan.warm_inputs, args] { return has_warm_inputs(warm_inputs, args); },
        [] { return uint32_t{CRUCIBLE_REPLAY_UNPROVEN}; }, [&warm_inputs = plan.warm_inputs] { warm_inputs.clear(); },
        [&kernels = plan.kernels, &returned = plan.sources.results, &table, &results] {
            return run_kernels(kernels, returned, table, results);
        });
}

// The prepare of the plan of the region that the Vigil of key replays, for the
// tensors of the call, into the place of key, which holds no plan (prepare_replay).  A newer
// region that the background published, and that the Vigil does not replay yet, is not it.
// The plan keeps a reference of each bound tensor, and a copy of each one that the forward
// made from data (MakeWatch).  A refusal leaves the place with no plan.  prepare_plan gives
// the parts of status.
[[nodiscard]] static uint32_t prepare_entry(crucible::vessel::GilHeld const& gil, crucible::Vigil& vigil,
                                            crucible::VigilFgCtx const& fg, PlanKey key, CallTensors const& block,
                                            ForwardDraws draws, ReplayStatus& status) {
    const ::fixy::InitLoadCtx init{::foundation::effects::host::InitOwner::mint_init_context()};
    const ::foundation::effects::Alloc alloc = init.cap().alloc;
    CRUCIBLE_LET_ELSE(region, copy_replayed_region(vigil, fg, alloc), uint32_t{CRUCIBLE_REPLAY_NO_REGION});
    ReplayPlan plan{.key = key,
                    .state = {},
                    .ended_operators = ended_operators.load_acquire(),
                    .n_bound = 0,
                    .n_args = 0,
                    .sources = {},
                    .kernels = {},
                    .warm_inputs = {}};
    std::vector<at::Tensor> bound = made_copies.with(gil, [](MadeCopies& copies) noexcept {
        return copies.is_filled() ? *copies.get() : std::vector<at::Tensor>{};
    });
    const uint32_t n_made = ::fixy::narrow<uint32_t>(bound.size()).expect("the tensors of one forward");
    bound.append_range(block.bound);
    const uint32_t outcome = prepare_plan(
        gil, region,
        CallTensors{
            .bound = bound, .args = block.args, .n_asked = block.n_asked, .n_made = n_made, .returned = block.returned},
        vigil, fg, alloc, draws, plan, status);
    if (outcome != CRUCIBLE_REPLAY_DONE) return outcome;
    plan.kernels.bound = std::move(bound);
    plan.warm_inputs = copy_inputs(block.args);
    static_cast<void>(
        replay_plans.exchange(gil, key.place, ::fixy::some(::fixy::mint_box<ReplayPlan>(alloc, std::move(plan)))));
    return CRUCIBLE_REPLAY_DONE;
}

// One forward through the plan at the place of key, or STALE for a plan of
// another Vigil, for one whose ops have other kernels now (is_live_plan), and for a
// place with no plan.  After an error of PyTorch, the
// next call is STALE (with_taken_value).
//
// A replay does not ask which region the background published last.  A plan is
// whole without its region, and each fact that a forward reads has its own
// compare: the pins and the watch of the replay module, the state of the
// dispatcher, and the place and the storage of each source.  A new region says
// only that some eager forwards ran.
[[nodiscard]] static uint32_t replay_entry(crucible::vessel::GilHeld const& gil, PlanKey key,
                                           std::span<at::Tensor const> args, ReplayUse use,
                                           crucible::Vigil const& vigil, ReplayResults& results) {
    return with_taken_value(gil, replay_plans, key.place, uint32_t{CRUCIBLE_REPLAY_STALE},
                            [key, args, use, &vigil, &results](PlanBox& plan) {
                                return is_live_plan(plan->key.handle, key.handle, plan->ended_operators,
                                                    plan->kernels.operators,
                                                    [](PlanOperator const& one) { return read_kernels(one.places); })
                                         ? run_plan(*plan, args, use, vigil, results)
                                         : uint32_t{CRUCIBLE_REPLAY_STALE};
                            });
}

// The common part of the replay entries: the Vigil of the handle, grad mode
// and the place of the call in the program, then body(vigil, fg), which gives
// the outcome.  An error of PyTorch gives the handle status FOREIGN_ERROR, and
// crucible_dispatch_last_error gives its text.
template <class Body>
[[nodiscard]] static ReplayStatus enter_replay(crucible::vessel::GilHeld const& gil, CrucibleHandle handle,
                                               Body&& body) noexcept {
    ReplayStatus status{};
    status.handle_status = call_on_vigil(gil, handle, [&status, &body](crucible::Vigil& vigil) noexcept -> uint32_t {
        return run_foreign_call([&status, &body, &vigil]() -> uint32_t {
            if (is_grad_mode_enabled()) {
                status.outcome = CRUCIBLE_REPLAY_GRAD_MODE;
                return uint32_t{CRUCIBLE_HANDLE_LIVE};
            }
            const crucible::VigilFgCtx fg = vigil.mint_producer_context();
            // A replay leaves no op for the record.  So a forward inside an
            // iteration, such as the one of a teacher in a training loop, runs
            // its ops: else the region of the iteration would lack them.  The
            // prepare reads the slots of a region that ended, and the cursor is
            // at zero then.
            if (!vigil.is_between_forwards() || vigil.replay_cursor(fg) != 0) {
                status.outcome = CRUCIBLE_REPLAY_PHASE;
                return uint32_t{CRUCIBLE_HANDLE_LIVE};
            }
            // The body can run code of Python, which can end the session, and no nest is open.
            // So nothing reads the Vigil after it (the lend of a Vigil in vigil_handles.h).
            status.outcome = body(vigil, fg);
            return uint32_t{CRUCIBLE_HANDLE_LIVE};
        });
    });
    return status;
}

ReplayStatus prepare_replay(GilHeld const& gil, CrucibleHandle handle, PlanPlace place,
                            std::span<at::Tensor const> bound, uint32_t n_asked, std::span<at::Tensor const> args,
                            std::span<at::Tensor const> returned, ForwardDraws draws) noexcept {
    // The end of a plan can run code of a program, which can end the Vigil.  So the plan of
    // the place ends before any code here holds the Vigil.
    drop_value(gil, replay_plans, place);
    ReplayStatus prepared{};
    const ReplayStatus status = enter_replay(
        gil, handle,
        [&gil, handle, place, bound, n_asked, args, returned, draws,
         &prepared](crucible::Vigil& vigil, crucible::VigilFgCtx const& fg) -> uint32_t {
            return prepare_entry(gil, vigil, fg, PlanKey{.handle = handle, .place = place},
                                 CallTensors{.bound = bound, .args = args, .n_asked = n_asked, .returned = returned},
                                 draws, prepared);
        });
    return ReplayStatus{.handle_status = status.handle_status,
                        .outcome = status.outcome,
                        .refused_op = prepared.refused_op,
                        .can_draw = prepared.can_draw};
}

ReplayStatus run_replay(GilHeld const& gil, CrucibleHandle handle, PlanPlace place, std::span<at::Tensor const> args,
                        ReplayUse use, ReplayResults& results) noexcept {
    return enter_replay(gil, handle,
                        [&gil, handle, place, args, use, &results](crucible::Vigil& vigil,
                                                                   crucible::VigilFgCtx const& /*fg*/) -> uint32_t {
                            return replay_entry(gil, PlanKey{.handle = handle, .place = place}, args, use, vigil,
                                                results);
                        });
}

::fixy::Option<crucible::InternedSchemaName> schema_name_of(crucible::SchemaHash schema_hash) noexcept {
    return crucible::schema_name(schema_hash);
}

uint32_t drop_replay(GilHeld const& gil, CrucibleHandle handle, PlanPlace place) noexcept {
    const uint32_t handle_status = call_on_vigil(gil, handle, [&gil, place](crucible::Vigil& /*vigil*/) noexcept {
        drop_value(gil, replay_plans, place);
        return uint32_t{CRUCIBLE_HANDLE_LIVE};
    });
    if (handle_status == CRUCIBLE_HANDLE_STALE) drop_value(gil, replay_plans, place);
    return handle_status;
}

void drop_all_replays(GilHeld const& gil) noexcept {
    for (const PlanPlace place : ::fixy::IndexRange<kPlanPlaces>{})
        drop_value(gil, replay_plans, place);
}

bool has_plain_dispatch_state() noexcept { return is_plain_state(read_dispatch_state()); }

bool runs_unseen() noexcept {
    return !is_grad_mode_enabled() && !c10::impl::tls_is_dispatch_key_included(c10::DispatchKey::Crucible);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

ReplayStatus scan_region_of_model(GilHeld const& gil, CrucibleHandle handle, uint8_t model) noexcept {
    ReplayStatus scanned{};
    const ReplayStatus status = enter_replay(
        gil, handle, [model, &scanned](crucible::Vigil& vigil, crucible::VigilFgCtx const& fg) -> uint32_t {
            CRUCIBLE_LET_ELSE(region, copy_region_of_model(vigil, fg, crucible::IterationDetector::ModelNumber{model}),
                              uint32_t{CRUCIBLE_REPLAY_NO_REGION});
            return scan_refused_ops(region, ForwardDraws::none, scanned.can_draw, scanned.refused_op);
        });
    scanned.handle_status = status.handle_status;
    scanned.outcome = status.outcome;
    return scanned;
}

uint32_t set_output_watch(GilHeld const& gil, CrucibleHandle handle, OutputWatch watch) noexcept {
    // Also when the Vigil of the forward ended inside of it.
    make_watch.with(gil, [](MakeWatch& held) noexcept { held.armed = ::fixy::none; });
    return call_on_vigil(gil, handle, [&gil, handle, watch](crucible::Vigil& vigil) noexcept -> uint32_t {
        const crucible::VigilFgCtx fg = vigil.mint_producer_context();
        if (watch == OutputWatch::on) {
            make_watch.with(gil,
                            [handle](MakeWatch& held) noexcept { held = MakeWatch{.armed = ::fixy::some(handle)}; });
            empty_made_copies(gil);
            vigil.start_output_watch(fg);
        } else {
            vigil.end_output_watch(fg);
        }
        return CRUCIBLE_HANDLE_LIVE;
    });
}

void drop_made_tensors(GilHeld const& gil) noexcept {
    const bool is_armed = make_watch.with(gil, [](MakeWatch& held) noexcept {
        if (held.armed.is_some()) return true;
        held = MakeWatch{};
        return false;
    });
    if (!is_armed) empty_made_copies(gil);
}

ModelRegion region_of_model(GilHeld const& gil, CrucibleHandle handle, uint8_t model) noexcept {
    uint64_t content_hash = 0;
    const uint32_t handle_status =
        call_on_vigil(gil, handle, [model, &content_hash](crucible::Vigil& vigil) noexcept -> uint32_t {
            const crucible::VigilFgCtx fg = vigil.mint_producer_context();
            content_hash = vigil.find_region_of_model(fg, crucible::IterationDetector::ModelNumber{model}).raw();
            return CRUCIBLE_HANDLE_LIVE;
        });
    return ModelRegion{.content_hash = content_hash, .handle_status = handle_status};
}

uint32_t mark_forward(GilHeld const& gil, CrucibleHandle handle, ForwardMark mark, uint8_t model, OpsAfterExit after,
                      OutputWatch watch) noexcept {
    return call_on_vigil(gil, handle, [mark, model, after, watch](crucible::Vigil& vigil) noexcept {
        return run_foreign_call([mark, model, after, watch, &vigil]() -> uint32_t {
            const crucible::VigilFgCtx fg = vigil.mint_producer_context();
            if (mark == ForwardMark::forgotten) {
                vigil.forget_model(fg, crucible::IterationDetector::ModelNumber{model});
            } else if (mark == ForwardMark::entry) {
                set_record_gate(RecordGate::open);
                vigil.mark_forward_entry(fg, crucible::IterationDetector::ModelNumber{model});
                observe_eager_numerics(vigil, fg);
                if (watch == OutputWatch::on) vigil.start_output_watch(fg);
                // The recording leaves this forward out, so its ops run as in a program with no session.
                if (!vigil.can_hold_ops()) set_record_gate(RecordGate::closed);
            } else {
                const bool was_left_out = vigil.is_left_out();
                vigil.mark_forward_exit(fg, crucible::IterationDetector::ModelNumber{model},
                                        mark == ForwardMark::raised ? crucible::ForwardExit::raised
                                                                    : crucible::ForwardExit::returned);
                vigil.end_output_watch(fg);
                // The entry of a forward that stays out closed the gate.  What stays out can end at this exit,
                // and then somebody reads the ops after it.
                if (after == OpsAfterExit::unread && !vigil.can_hold_ops())
                    set_record_gate(RecordGate::closed);
                else if (was_left_out && !vigil.is_left_out())
                    set_record_gate(RecordGate::open);
            }
            return CRUCIBLE_HANDLE_LIVE;
        });
    });
}

}  // namespace crucible::vessel::replay

// ── The decisions of the C entries on own data ──────────────────────
//
// The C entries below read the TLS state of PyTorch and the arguments of
// ctypes in an ABI region.  The functions here decide on the values that the
// region reads, and they give the region the values that it writes back.
namespace crucible::vessel::entries {

// What the TLS state of PyTorch tells of the calling thread at the record of
// one op.
struct ThreadModes {
    bool is_grad_enabled = false;
    bool is_inference_mode = false;
    // A torch dispatch mode is on the stack of the thread.
    bool has_dispatch_mode = false;
};

// The op flags of one op of CrucibleMode, from its traits and the modes of
// the thread, as entry_op_flags of record_kernel.h reads them.
[[nodiscard]] static crucible::OpFlags mode_op_flags(uint8_t op_traits, ThreadModes modes) noexcept {
    const bool is_foreach = (op_traits & CRUCIBLE_OP_TRAIT_FOREACH) != 0;
    return op_flags_of(
        OpModes{.phase = derive_training_phase(is_foreach, modes.is_grad_enabled),
                .is_inference_mode = modes.is_inference_mode,
                .is_grad_enabled = modes.is_grad_enabled,
                .is_mutable = (op_traits & CRUCIBLE_OP_TRAIT_MUTABLE) != 0,
                .has_torch_function = (op_traits & CRUCIBLE_OP_TRAIT_SUBCLASS) != 0 || modes.has_dispatch_mode});
}

// The arguments of crucible_dispatch_op_ex for one op of CrucibleMode.
[[nodiscard]] static CrucibleDispatchArgs dispatch_args_of(CrucibleModeOpArgs const& block,
                                                           crucible::OpFlags flags) noexcept {
    return CrucibleDispatchArgs{.handle = block.handle,
                                .schema_hash = block.schema_hash,
                                .metas = block.metas,
                                .scalar_values = block.scalar_values,
                                .scalar_tags = block.scalar_tags,
                                .scalar_roles = block.scalar_roles,
                                .list_lengths = block.list_lengths,
                                .n_metas = block.n_metas,
                                .num_inputs = block.num_inputs,
                                .num_outputs = block.num_outputs,
                                .num_scalars = block.num_scalars,
                                .op_flags = flags.bits(),
                                .n_lists = block.n_lists,
                                .pad1 = 0};
}

// The mark of the end of the step of an optimizer on the Vigil of the handle,
// and a CRUCIBLE_HANDLE_* status.  The calling thread holds the Vigil, so it is
// the producer thread of the Vigil.  The gate of the record opens with it, and
// it stays open, because a region is a whole iteration from here on.  Only an
// iteration that the recording leaves out closes it up to the next mark
// (Vigil::can_hold_ops).
[[nodiscard]] static uint32_t mark_iteration(CrucibleHandle handle) noexcept {
    return vigil_handles.with_held_vigil(
        VigilHandle{handle},
        [](crucible::Vigil& vigil) noexcept -> uint32_t {
            replay::set_record_gate(replay::RecordGate::open);
            vigil.mark_iteration_entry(vigil.mint_producer_context());
            if (!vigil.can_hold_ops()) replay::set_record_gate(replay::RecordGate::closed);
            return CRUCIBLE_HANDLE_LIVE;
        },
        answer_refusal);
}

// The count of the entries of the two schema tables.  Each table holds at
// most 65536 names (crucible/SchemaTable.h), so the count fits a uint32_t.
[[nodiscard]] static uint32_t schema_entry_count() noexcept {
    return ::fixy::narrow<uint32_t>(crucible::global_schema_table.entries().size()
                                    + crucible::late_schema_table.entries().size())
        .expect("the two schema tables hold at most 2^17 names");
}

// Body on the hash and the name of each entry of the global schema table,
// then of each entry of the late table.  Linear in the entries.
template <class Body>
static void for_each_schema_entry(Body&& body) noexcept {
    crucible::SchemaTable const& global = crucible::global_schema_table;
    for (const crucible::SchemaEntry& entry : global.entries())
        body(entry.hash, global.name_of(entry));
    crucible::LateSchemaTable const& late = crucible::late_schema_table;
    for (const crucible::SchemaEntry& entry : late.entries())
        body(entry.hash, late.name_of(entry));
}

// The C record of one entry of a schema table: its hash, and its name as a C
// text that the C caller reads up to its zero.  The name lives in the pool of
// its table, a table of the process, so the C text keeps its address until
// the end of the process.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[record-gives-name]: the C record of a schema entry gives ctypes its name as a C text")
[[nodiscard]] static CrucibleSchemaEntry schema_entry_of(crucible::SchemaHash hash,
                                                         crucible::InternedSchemaName const& name) noexcept {
    return CrucibleSchemaEntry{.hash = hash.raw(), .name = ::foundation::core::foreign_c_str(name.value())};
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::vessel::entries

// The C entries of dispatch_api.h, which is the whole C ABI of this library.
// The layout note of the library holds the digest of their types
// (layout_note.cpp).
extern "C" {

// The C entries take and give the raw pointers of ctypes, and they read and
// write the TLS state of PyTorch, so the block is in an ABI region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[entries-give-ctypes](enum-cast): the C entries give ctypes the TLS state of PyTorch and the names of the schemas.  An entry casts a mode only after is_named_mode() found its enumerator")

namespace {

// The steps of a session (session_steps.h) on the entries of the two
// libraries.  The create and the destroy are entries of the vessel library,
// which this library links, and the two share the table of the handles
// (vigil_handles.h).  The step for the memory of the tensors comes from
// tensor_memory.h.
struct LibrarySessionSteps : crucible::vessel::TensorMemoryStep {
    [[nodiscard]] uint32_t read_eager_numerics(uint32_t& eager) noexcept {
        return crucible_dispatch_eager_numerics(&eager);
    }
    [[nodiscard]] uint32_t create(uint32_t eager, const CrucibleSession& session, CrucibleHandle& handle) noexcept {
        return crucible_create(eager, session.configuration, &handle);
    }
    [[nodiscard]] uint32_t set_record_mode() noexcept {
        c10::CrucibleState::get_tls_state().set_mode(c10::CrucibleMode::RECORD);
        return CRUCIBLE_HANDLE_LIVE;
    }
    [[nodiscard]] uint32_t set_context(CrucibleHandle handle) noexcept {
        return crucible_dispatch_set_tls_context(handle);
    }
    void clear_tls() noexcept {
        c10::CrucibleState& state = c10::CrucibleState::get_tls_state();
        state.set_mode(c10::CrucibleMode::INACTIVE);
        state.set_context(nullptr);
        state.set_scope_hash(0);
    }
    [[nodiscard]] uint32_t destroy(CrucibleHandle handle) noexcept { return crucible_destroy(handle); }
};

}  // namespace

// The layout digest of the library, which its layout note holds too.  The
// loader calls it after the load, as the second guard of the note.
CRUCIBLE_API uint64_t crucible_dispatch_layout_digest() noexcept { return crucible::vessel::library_layout_digest(); }

// The eager word of the calling thread (EagerNumerics of
// crucible/NumericalRecipe.h): the bits that read_eager_numerics of
// eager_numerics.h gives.  The attach reads it, and gives it to
// crucible_create of the vessel library.
CRUCIBLE_API uint32_t crucible_dispatch_eager_numerics(uint32_t* out_bits) noexcept {
    if (out_bits == nullptr) return CRUCIBLE_HANDLE_REFUSED;
    *out_bits = crucible::vessel::read_eager_numerics().bits();
    return CRUCIBLE_HANDLE_LIVE;
}

// The text of the last error of PyTorch on the calling thread
// (dispatch_api.h).
CRUCIBLE_API uint32_t crucible_dispatch_last_error(char* out, uint32_t capacity, uint32_t* out_length) noexcept {
    if (out == nullptr || out_length == nullptr || capacity == 0) return CRUCIBLE_HANDLE_REFUSED;
    const LastForeignError last = last_error_of_calling_thread();
    std::size_t written = 0;
    for (const char character : last.text.view()) {
        if (written + 1 == capacity) break;
        out[written++] = character;
    }
    out[written] = '\0';
    *out_length = last.full_length;
    return CRUCIBLE_HANDLE_LIVE;
}

// ── The sessions and the generation of a storage ────────────────────
//
// The open and the close of a session run the steps of session_steps.h.  The
// generation of a storage is a read for the tests: the storage is the address
// of a c10::StorageImpl, which Python gives as UntypedStorage._cdata, and the
// read gives the word of crucible::StorageGeneration that fill_meta gives the
// storage at that time (storage_generation.h).

// The open of a session on the steps of the two libraries (dispatch_api.h).
CRUCIBLE_API uint32_t crucible_dispatch_open_session(CrucibleSession* io) noexcept {
    if (io == nullptr) return CRUCIBLE_HANDLE_REFUSED;
    LibrarySessionSteps steps{};
    return crucible::vessel::open_session(steps, *io);
}

// The close of a session on the steps of the two libraries (dispatch_api.h).
CRUCIBLE_API uint32_t crucible_dispatch_close_session(CrucibleSession* io) noexcept {
    if (io == nullptr) return CRUCIBLE_HANDLE_REFUSED;
    LibrarySessionSteps steps{};
    return crucible::vessel::close_session(steps, *io);
}

// The version of the storage generation of the loaded libc10.  The call
// references the symbol, and the library binds each symbol at its load, so a
// libc10 with no generation fails that load.
CRUCIBLE_API uint32_t crucible_dispatch_storage_generation_abi() noexcept {
    return c10::impl::storage_generation_abi_version();
}

// The generation of the storage reads the StorageImpl only while the calling
// thread holds the GIL (gil_held.h).  ctypes keeps the GIL only for a PyDLL
// entry (GIL_ENTRIES of crucible_native.py).  A call with no GIL and a null
// storage read nothing, and they give 0.  The word 0 is the generation none of
// crucible/Types.h, and a read of a real storage never gives it: a known
// generation is at least 1.  So 0 tells the caller that the entry read
// nothing.
CRUCIBLE_API uint32_t crucible_dispatch_storage_generation(void* storage) noexcept {
    if (storage == nullptr) return 0;
    return crucible::vessel::mint_gil_held().match(
        [storage](crucible::vessel::GilHeld gil) noexcept {
            return crucible::vessel::storage_generation_at(gil, storage).raw();
        },
        [] noexcept { return 0U; });
}

// One op of CrucibleMode in one call (dispatch_api.h).  The entry reads each
// tensor only while the calling thread holds the GIL, as the generation of a
// storage does.  It fills the record of each tensor, a position of 0 keeps
// the record of the caller, and it reads the op flags from the thread as
// entry_op_flags of record_kernel.h reads them.  Then it gives the op to
// crucible_dispatch_op_ex, the one body of the dispatch of records, reads the
// compiled state through crucible_read_status, and on region entry gives the
// Vigil the eager word of the thread.  The calls to the vessel library are C
// calls, with no ctypes between them.  An error of PyTorch gives the handle
// status FOREIGN_ERROR.  Linear in n_metas.
CRUCIBLE_API CrucibleModeOpResult crucible_dispatch_mode_op(const CrucibleModeOpArgs* args) noexcept {
    CrucibleModeOpResult refused{};
    refused.dispatch.action = CRUCIBLE_ACTION_REFUSED;
    refused.dispatch.handle_status = CRUCIBLE_HANDLE_REFUSED;
    CRUCIBLE_LET_ELSE(checked_args, crucible::vessel::as_array_typed(args, 1), refused);
    const CrucibleModeOpArgs& block = *checked_args.value();
    if (block.pad1 != 0) return refused;
    if (block.n_metas > 0 && (block.tensors == nullptr || block.metas == nullptr)) return refused;
    CrucibleModeOpResult result = refused;
    const uint32_t status = crucible::vessel::mint_gil_held().match(
        [&block, &result](crucible::vessel::GilHeld gil) noexcept {
            return run_foreign_call([&gil, &block, &result] {
                for (uint32_t position = 0; position < block.n_metas; ++position) {
                    if (block.tensors[position] != nullptr)
                        block.metas[position] = crucible::vessel::fill_ffi_meta_at(gil, block.tensors[position]);
                }
                const crucible::vessel::entries::ThreadModes modes{
                    .is_grad_enabled = c10::GradMode::is_enabled(),
                    .is_inference_mode = c10::InferenceMode::is_enabled(),
                    .has_dispatch_mode = c10::impl::TorchDispatchModeTLS::stack_len() > 0};
                const CrucibleDispatchArgs dispatch = crucible::vessel::entries::dispatch_args_of(
                    block, crucible::vessel::entries::mode_op_flags(block.op_traits, modes));
                result.dispatch = crucible_dispatch_op_ex(&dispatch);
                if (result.dispatch.handle_status != CRUCIBLE_HANDLE_LIVE) return uint32_t{CRUCIBLE_HANDLE_LIVE};
                CrucibleStatus vigil_status{};
                const uint32_t read = crucible_read_status(block.handle, &vigil_status);
                if (read != CRUCIBLE_HANDLE_LIVE) return read;
                result.is_compiled = vigil_status.is_compiled;
                if (result.dispatch.enters_region == 0) return uint32_t{CRUCIBLE_HANDLE_LIVE};
                return crucible_observe_eager_numerics(block.handle, crucible::vessel::read_eager_numerics().bits());
            });
        },
        [] noexcept { return uint32_t{CRUCIBLE_HANDLE_REFUSED}; });
    if (status != CRUCIBLE_HANDLE_LIVE)
        result.dispatch.handle_status =
            ::fixy::narrow<uint8_t>(status).expect("a CRUCIBLE_HANDLE_* status fits its byte");
    return result;
}

// The mark of the end of the step of an optimizer (dispatch_api.h,
// mark_iteration).
CRUCIBLE_API uint32_t crucible_dispatch_mark_iteration_entry(CrucibleHandle handle) noexcept {
    return crucible::vessel::entries::mark_iteration(handle);
}

// The tensor kind i, in the order of the declarations of TensorKind of
// tensor_kind.h: the count of its refused tensors in the process, and its
// name, a C text with a terminating zero.  A supported kind counts 0.  Gives 1
// for a kind, and 0 with no write when i is past the last one.
CRUCIBLE_API uint32_t crucible_dispatch_tensor_refusal_entry(uint32_t i, uint64_t* out_count,
                                                             const char** out_name) noexcept {
    CRUCIBLE_LET_ELSE(index, ::fixy::Index<crucible::vessel::kTensorKindCount>::check(i), 0);
    if (out_count != nullptr) *out_count = crucible::vessel::tensor_refusal_counts.at(index).load_acquire();
    if (out_name != nullptr) *out_name = kTensorKindNames.at(index);
    return 1;
}

// The enumerator i of c10::CrucibleMode, in the order of the declarations:
// its value and its name, a C text with a terminating zero.  Gives 1 for an
// enumerator, and 0 with no write when i is past the last one.  The loader
// compares the modes with TlsMode of crucible_native.py.
CRUCIBLE_API uint32_t crucible_dispatch_mode_entry(uint32_t i, uint8_t* out_value, const char** out_name) noexcept {
    CRUCIBLE_LET_ELSE(index, ::fixy::Index<kModeCount>::check(i), 0);
    const ModeEnumerator& mode = kModeEnumerators.at(index);
    if (out_value != nullptr) *out_value = mode.value;
    if (out_name != nullptr) *out_name = mode.name;
    return 1;
}

// Sets the mode of the TLS state of the calling thread and gives 1, or gives
// 0 and keeps the mode when the value names no enumerator of
// c10::CrucibleMode.
CRUCIBLE_API uint32_t crucible_dispatch_set_tls_mode(uint8_t mode) noexcept {
    if (!is_named_mode(mode)) return 0;
    c10::CrucibleState::get_tls_state().set_mode(static_cast<c10::CrucibleMode>(mode));
    return 1;
}

// Sets the handle of the Vigil of the TLS state of the calling thread, and
// gives a CRUCIBLE_HANDLE_* status.  The handle 0 clears the context and gives
// LIVE.  Each other handle must name a live Vigil that the calling thread
// holds, or claims here, and a refused handle keeps the context.  The context
// keeps the handle as its bits, and no code reads them as an address.
CRUCIBLE_API uint32_t crucible_dispatch_set_tls_context(uint64_t handle) noexcept {
    c10::CrucibleState& state = c10::CrucibleState::get_tls_state();
    if (handle == 0) {
        state.set_context(nullptr);
        return CRUCIBLE_HANDLE_LIVE;
    }
    // The state of PyTorch holds addresses, so the door is the foreign one.
    return crucible::vessel::vigil_handles.with_foreign_held_vigil(
        crucible::vessel::VigilHandle{handle},
        [&state, handle](crucible::Vigil& /*vigil*/) noexcept -> uint32_t {
            state.set_context(std::bit_cast<void*>(handle));
            return CRUCIBLE_HANDLE_LIVE;
        },
        crucible::vessel::answer_refusal);
}

CRUCIBLE_API uint8_t crucible_dispatch_get_tls_mode() noexcept {
    return static_cast<uint8_t>(c10::CrucibleState::get_tls_state().mode());
}

// The handle of the TLS state of the calling thread, or 0.
CRUCIBLE_API uint64_t crucible_dispatch_get_tls_context() noexcept {
    return std::bit_cast<uint64_t>(c10::CrucibleState::get_tls_state().context());
}

CRUCIBLE_API void crucible_dispatch_set_tls_scope(uint64_t scope_hash) noexcept {
    c10::CrucibleState::get_tls_state().set_scope_hash(scope_hash);
}

CRUCIBLE_API uint64_t crucible_dispatch_get_tls_scope() noexcept {
    return c10::CrucibleState::get_tls_state().scope_hash();
}

// ── Schema table accessors ──────────────────────────────────────────
//
// The names of the operators this process recorded, for a caller that
// lists them.  The two schema tables are one pair for the process
// (crucible/SchemaTable.h), shared with libcrucible_vessel.so.  The entries
// of the global table come first, then the entries of the late table.  A
// hash registered before the seal and again after it is listed two times.
// Call these on the thread that records, or after it stops.

// Each entry of the two schema tables (dispatch_api.h).  Each writer of the
// tables registers through the foreground context of a Vigil, which only the
// producer thread of the live Vigils holds (Vigil::register_schema_name).  The
// entry holds the Vigil of the handle for the whole read, so no other thread
// holds a Vigil and no other thread writes the tables while it reads.  The
// proof rests on the rule that no two threads hold live Vigils at the same
// time, so a change that lets Vigils record on two threads gives the tables a
// concurrent form first.  Linear
// in the entries.  The count of each table fits a uint32_t, because each
// table holds at most 65536 names (crucible/SchemaTable.h).
CRUCIBLE_API uint32_t crucible_dispatch_schema_entries(uint64_t handle, CrucibleSchemaEntry* out, uint32_t capacity,
                                                       uint32_t* out_count) noexcept {
    if (out_count == nullptr) return CRUCIBLE_HANDLE_REFUSED;
    CRUCIBLE_LET_ELSE(checked_out, crucible::vessel::as_array_typed(out, capacity), CRUCIBLE_HANDLE_REFUSED);
    CrucibleSchemaEntry* const first = checked_out.value();
    // An entry of the caller holds the address of a name, so the door is the foreign one.
    return crucible::vessel::vigil_handles.with_foreign_held_vigil(
        crucible::vessel::VigilHandle{handle},
        [first, capacity, out_count](crucible::Vigil& /*vigil*/) noexcept -> uint32_t {
            const uint32_t count = crucible::vessel::entries::schema_entry_count();
            *out_count = count;
            if (count > capacity) return CRUCIBLE_HANDLE_REFUSED;
            uint32_t written = 0;
            crucible::vessel::entries::for_each_schema_entry(
                [first, &written](crucible::SchemaHash hash, crucible::InternedSchemaName const& name) noexcept {
                    first[written] = crucible::vessel::entries::schema_entry_of(hash, name);
                    ++written;
                });
            return CRUCIBLE_HANDLE_LIVE;
        },
        crucible::vessel::answer_refusal);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"
