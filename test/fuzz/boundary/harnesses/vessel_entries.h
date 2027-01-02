#pragma once

// The doors of the C entries of the vessel library.  A C caller gives the
// records of an op as CrucibleMeta records, the claims of an op as raw
// integers, each array as a pointer and a count, and a schema name as a C
// text.  Each door gives a checked value or a refusal.  The harness holds each
// answer against an oracle that it computes on its own:
//
//   decode     decode_ffi_meta gives a TensorMeta exactly when the record holds
//              each claim of TensorMeta, and the TensorMeta holds the fields of
//              the record
//   validate   validate_ffi_op gives an op exactly when the entry holds each
//              bound of the trust ladder and the count of the records is the
//              sum of the inputs and the outputs
//   array      as_array_typed gives a pointer exactly for a count of 0, or for a
//              pointer that is not null and that has the alignment of its
//              element.  No code reads through a pointer of the input
//   name       register_schema_name_typed refuses exactly a hash of 0, an empty
//              name, a name past SCHEMA_NAME_MAX and a name with a zero, a
//              refusal leaves the tables as they were, and each other code
//              agrees with the lookup of the tables and with the reserved
//              hashes of the generated table
//   handle     the table of handles (vigil_handles.h) lends the Vigil and its
//              recorder for exactly the live word of its slot, and gives stale for each
//              other word: a word of the input, a word with another
//              generation, a word with a bit between the index and the
//              generation, a word of another slot, and the word 0
//   cycle      the end of the Vigil of the slot and its admit again give the
//              next generation, and the old word is stale from then on
//   busy       an open nest of the Vigil makes the end and the release busy,
//              and the slot stays live
//   release    a release frees the slot, and the next hold claims it again
//
// The handle commands run on one thread, so they reach no wrong_thread:
// test_vigil_handles of the C++ tests runs the threads.
//
// The input is a list of commands.  Its first byte picks the state of the
// schema tables at the start of the input: both empty, and the global table
// open or sealed.  So the result of an input does not depend on the inputs
// before it.  The name command takes its text as the C entry takes it, up to
// the first zero, and the raw name command gives each byte to the door.

#include "../harness.h"
#include "tensor_meta_claims.h"

#include "../../../../vessel/torch/vessel_api_typed.h"
#include "../../../../vessel/torch/vigil_handles.h"

#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::fuzz::boundary {

namespace vessel_entries {

inline constexpr ::fixy::TextView kName{"vessel_entries"};

// The most commands of one input, and the most records of one op that the input holds.
inline constexpr std::size_t kMaxCommands = 64;
inline constexpr std::size_t kMaxRecordsOfAnOp = 8;

// The counts of the records of a wide op: past the records of a frame of the
// vessel, past 64, at the slots of a record stack and at the ports of a source,
// with one past each of the last two.  A count byte from kFirstWideCount on names one of
// them, and the op takes the records of the input again and again.
inline constexpr ::fixy::FixedArray<std::uint16_t, 8> kWideCounts{
    33, 65, kMostLiveRecords, kMostLiveRecords + 1, kMaxOpInputs, kMaxOpInputs + 1, kMaxOpRecords, kMaxOpRecords + 1};
inline constexpr std::uint8_t kFirstWideCount = 0xF0;

// The longest name of a command, past the bound of the door, so the fuzzer
// reaches the refusal of a long name.
inline constexpr std::size_t kMaxNameBytes = SCHEMA_NAME_MAX + 64;

enum class Command : std::uint8_t {
    Decode,
    Validate,
    Array,
    Name,
    RawName,
    HandleWord,
    Cycle,
    Busy,
    Release,
};
inline constexpr std::uint8_t kCommandCount = 9;

// The forms of the word of a handle command, from the live word of the slot
// and a word of the input.
enum class WordForm : std::uint8_t {
    Input,
    Live,
    OtherGeneration,
    MiddleBit,
    OtherSlot,
    Zero,
};
inline constexpr std::uint8_t kWordFormCount = 6;

// The form of the text of a name command: as the C entry reads a C text, up
// to the first zero, or each byte of the input.
enum class NameForm : std::uint8_t {
    CText,
    Raw,
};

// The state of the schema tables at the start of an input.
enum class TableState : std::uint8_t {
    GlobalOpen,
    GlobalSealed,
};

// The Vigil whose producer claim the registration takes.  The harness makes
// it once, on the thread of the harness, before the first input clears the
// tables.  The Vigil holds a value of one owner thread, so it is thread_local,
// and no other thread reaches it.  Its start seals the global table, and the
// clear of each input opens it again.  No thread of the Vigil reads a schema
// table.
[[nodiscard]] inline Vigil& harness_vigil() noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[harness-keeps-vigil](arena-member, loan-key-static, static-borrow, static-linear): the harness keeps one Vigil of its thread for each input, as the vessel does")
    thread_local Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, Vigil::Config{});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return vigil;
}

// The fields of a CrucibleMeta in the order of the C struct, as the writer of
// the seeds puts them.  A CrucibleMeta holds C arrays and a pointer, so the
// reads and the writes of its fields are in an ABI region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[harness-reads-writes]: the harness reads and writes the fields of a CrucibleMeta of a C caller")

[[nodiscard]] inline CrucibleMeta take_record(InputCursor& cursor) noexcept {
    CrucibleMeta record{};
    for (std::size_t lane = 0; lane < kMaxTensorNDim; ++lane)
        record.sizes[lane] = cursor.take<std::int64_t>();
    for (std::size_t lane = 0; lane < kMaxTensorNDim; ++lane)
        record.strides[lane] = cursor.take<std::int64_t>();
    record.data_ptr = std::bit_cast<void*>(cursor.take<std::uintptr_t>());
    record.ndim = cursor.take<std::uint8_t>();
    record.dtype = cursor.take<std::int8_t>();
    record.device_type = cursor.take<std::int8_t>();
    record.device_idx = cursor.take<std::int8_t>();
    record.layout = cursor.take<std::int8_t>();
    record.requires_grad = cursor.take<std::uint8_t>();
    record.flags = cursor.take<std::uint8_t>();
    record.output_nr = cursor.take<std::uint8_t>();
    record.storage_offset = cursor.take<std::int64_t>();
    record.version = cursor.take<std::uint32_t>();
    record.pad0 = cursor.take<std::uint32_t>();
    record.storage_nbytes = cursor.take<std::uint64_t>();
    record.grad_fn_hash = cursor.take<std::uint64_t>();
    return record;
}

inline void append_record(SeedWriter& seed, CrucibleMeta const& record) noexcept {
    for (std::size_t lane = 0; lane < kMaxTensorNDim; ++lane)
        seed.append_raw(record.sizes[lane]);
    for (std::size_t lane = 0; lane < kMaxTensorNDim; ++lane)
        seed.append_raw(record.strides[lane]);
    seed.append_raw(std::bit_cast<std::uintptr_t>(record.data_ptr));
    seed.append_raw(record.ndim);
    seed.append_raw(record.dtype);
    seed.append_raw(record.device_type);
    seed.append_raw(record.device_idx);
    seed.append_raw(record.layout);
    seed.append_raw(record.requires_grad);
    seed.append_raw(record.flags);
    seed.append_raw(record.output_nr);
    seed.append_raw(record.storage_offset);
    seed.append_raw(record.version);
    seed.append_raw(record.pad0);
    seed.append_raw(record.storage_nbytes);
    seed.append_raw(record.grad_fn_hash);
}

// The oracle of the decode: true when the record holds each claim of a
// TensorMeta (decode_tensor_meta of crucible/TensorMeta.h states them).
[[nodiscard]] inline bool holds_each_claim(CrucibleMeta const& record) noexcept {
    if (record.ndim > kMaxTensorNDim) return false;
    for (std::size_t lane = 0; lane < kMaxTensorNDim; ++lane) {
        const std::int64_t size = record.sizes[lane];
        const std::int64_t stride = record.strides[lane];
        const bool is_held = lane < record.ndim ? size <= kMaxTensorDimExtent && stride <= kMaxTensorDimExtent
                                                : size == 0 && stride == 0;
        if (!is_held) return false;
    }
    const bool is_each_enumerator = ::fixy::enum_from<ScalarType>(record.dtype).is_some()
                                 && ::fixy::enum_from<DeviceType>(record.device_type).is_some()
                                 && ::fixy::enum_from<Layout>(record.layout).is_some();
    constexpr std::uint8_t kNamedFlags = meta_flags::IS_LEAF | meta_flags::IS_CONTIGUOUS | meta_flags::HAS_GRAD_FN
                                       | meta_flags::IS_VIEW | meta_flags::IS_NEG | meta_flags::IS_CONJ;
    return is_each_enumerator && record.device_idx >= -1 && record.requires_grad <= 1
        && (record.flags & ~kNamedFlags) == 0;
}

// The claims of a TensorMeta that the decode gave for the record: the claims
// of its type, and each field of the record.
inline void claim_decoded(CrucibleMeta const& record, TensorMeta const& meta) noexcept {
    claim_meta_in_range(as_harness(kName), meta);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.ndim == record.ndim);
    for (std::size_t lane = 0; lane < kMaxTensorNDim; ++lane) {
        CRUCIBLE_FUZZ_CLAIM(kName, raw_tensor_dim(meta.sizes[lane]) == record.sizes[lane]);
        CRUCIBLE_FUZZ_CLAIM(kName, raw_tensor_dim(meta.strides[lane]) == record.strides[lane]);
    }
    CRUCIBLE_FUZZ_CLAIM(kName, meta.data_ptr == external_data_ptr(record.data_ptr));
    CRUCIBLE_FUZZ_CLAIM(kName, static_cast<std::int8_t>(meta.dtype) == record.dtype);
    CRUCIBLE_FUZZ_CLAIM(kName, static_cast<std::int8_t>(meta.device_type) == record.device_type);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.device_idx == normalize_device_index(meta.device_type, record.device_idx));
    CRUCIBLE_FUZZ_CLAIM(kName, static_cast<std::int8_t>(meta.layout) == record.layout);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.requires_grad == (record.requires_grad == 1));
    CRUCIBLE_FUZZ_CLAIM(kName, meta.flags == record.flags);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.output_nr == record.output_nr);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.storage_offset == record.storage_offset);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.version == record.version);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.storage_nbytes == record.storage_nbytes);
    CRUCIBLE_FUZZ_CLAIM(kName, raw_grad_fn_hash(meta) == record.grad_fn_hash);
    CRUCIBLE_FUZZ_CLAIM(kName, meta.storage_generation == StorageGeneration{});
}

// The array door for one element type, over the bits of a pointer of the
// input.  The pointer is a value only, and no code reads through it.
template <class Element>
inline void check_array_of(std::uint64_t bits, std::uint32_t count) noexcept {
    Element* const first = std::bit_cast<Element*>(bits);
    const ::fixy::Option<vessel::TypedArray<Element>> typed = vessel::as_array_typed(first, count);
    const bool is_expected = count == 0 || (bits != 0 && bits % alignof(Element) == 0);
    CRUCIBLE_FUZZ_CLAIM(kName, typed.is_some() == is_expected);
    for (const vessel::TypedArray<Element> pointer : typed) {
        CRUCIBLE_FUZZ_CLAIM(kName, count == 0 ? pointer.value() == nullptr : pointer.value() == first);
    }
}

inline void check_array(InputCursor& cursor) noexcept {
    const std::uint64_t bits = cursor.take<std::uint64_t>();
    const std::uint32_t count = cursor.take<std::uint32_t>();
    switch (cursor.take<std::uint8_t>() % 4U) {
        case 0:
            check_array_of<const CrucibleMeta>(bits, count);
            break;
        case 1:
            check_array_of<const std::int64_t>(bits, count);
            break;
        case 2:
            check_array_of<CrucibleSlot>(bits, count);
            break;
        default:
            check_array_of<CrucibleBoundScalar>(bits, count);
            break;
    }
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

inline void check_decode(InputCursor& cursor) noexcept {
    const CrucibleMeta record = take_record(cursor);
    const ::fixy::Option<TensorMeta> decoded = vessel::decode_ffi_meta(record);
    CRUCIBLE_FUZZ_CLAIM(kName, decoded.is_some() == holds_each_claim(record));
    for (const TensorMeta& meta : decoded)
        claim_decoded(record, meta);
}

// One op of the C entries: the claims of its entry and its records.  The
// thunk refuses a word of data slots past the inline slots and a record that
// the decode refuses before the ladder, so the command stops there too.
inline void check_validate(InputCursor& cursor) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{cursor.take<std::uint64_t>()};
    entry.num_inputs = cursor.take<std::uint16_t>();
    entry.num_outputs = cursor.take<std::uint16_t>();
    entry.num_scalar_args = cursor.take<std::uint8_t>();
    const std::uint8_t slot_bits = cursor.take<std::uint8_t>();
    bool is_slot_word = false;
    for (const DataSlots data : DataSlots::from_bits(slot_bits)) {
        entry.set_data_slots(data);
        is_slot_word = true;
    }
    const std::uint8_t count_byte = cursor.take<std::uint8_t>();
    const std::size_t count = count_byte < kFirstWideCount
                                ? count_byte % (kMaxRecordsOfAnOp + 1)
                                : kWideCounts.at(::fixy::Index<kWideCounts.size()>::mask(count_byte));
    ::fixy::FixedList<TensorMeta, kMaxRecordsOfAnOp> read{};
    for (std::size_t position = 0; position < ::fixy::min(count, kMaxRecordsOfAnOp); ++position) {
        ::fixy::Option<TensorMeta> decoded = vessel::decode_ffi_meta(take_record(cursor));
        if (decoded.is_none()) return;
        if (read.append(std::move(decoded).expect("the test above found the meta")).is_err()) return;
    }
    if (!is_slot_word) return;
    ::fixy::HeapArray<TensorMeta> records = ::fixy::mint_heap_array_with<TensorMeta>(
        test_alloc(), ::fixy::HeapCount<TensorMeta>::expect_fits(count, "the records of an op fit a layout"),
        [&read](std::size_t position) noexcept {
            return *read.view().get(position % read.size()).expect("an op with a record read one");
        });

    const bool is_entry_held = entry.schema_hash.raw() != 0 && entry.num_inputs <= kMaxOpInputs
                            && entry.num_outputs <= kMaxOpOutputs && entry.num_scalar_args <= 5
                            && (slot_bits >> entry.num_scalar_args) == 0;
    const bool is_count_held = std::size_t{entry.num_inputs} + std::size_t{entry.num_outputs} == count;
    // The entry is sealed, the list moves into a frame, and the ladder takes
    // the one writer of its records by move, as a thunk does.
    const TraceRing::SealedEntry sealed{::fixy::build_sealed, [&entry]() noexcept { return entry; }};
    (void)::fixy::with_mut(
        std::move(records), [&sealed, &entry, count, is_entry_held, is_count_held](auto run) noexcept {
            const bool is_certified =
                vessel::validate_ffi_op(mint_ffi_entry(sealed), std::move(run))
                    .match(
                        [&entry, count](ValidatedOp certified) noexcept {
                            CRUCIBLE_FUZZ_CLAIM(kName, certified.metas().size() == count);
                            CRUCIBLE_FUZZ_CLAIM(kName, certified.entry().schema_hash == entry.schema_hash);
                            return true;
                        },
                        [] noexcept { return false; });
            CRUCIBLE_FUZZ_CLAIM(kName, is_certified == (is_entry_held && is_count_held));
        });
}

// The count of the names of the two schema tables.
[[nodiscard]] inline std::size_t names_held() noexcept {
    return std::size_t{global_schema_table.count()} + std::size_t{late_schema_table.count()};
}

inline void check_name(InputCursor& cursor, NameForm form) noexcept {
    const std::uint64_t hash = cursor.take<std::uint64_t>();
    const std::size_t length = cursor.take<std::uint16_t>() % (kMaxNameBytes + 1);
    ::fixy::FixedText<kMaxNameBytes> text{};
    for (const std::byte byte : cursor.take_bytes(length)) {
        const char character = static_cast<char>(byte);
        // The C entry reads its name with strnlen, up to the first zero.
        if (form == NameForm::CText && character == '\0') break;
        text.append(character).expect("the text holds kMaxNameBytes characters");
    }
    const ::fixy::TextView name = text.view();
    const std::size_t held_before = names_held();
    const int code = vessel::register_schema_name_typed(harness_vigil(), hash,
                                                        ::fixy::mint_tagged<::fixy::tags::source::ABIBoundary>(name));

    const bool is_refused =
        hash == 0 || name.size() == 0 || name.size() > SCHEMA_NAME_MAX || ::fixy::find(name, '\0').is_some();
    CRUCIBLE_FUZZ_CLAIM(kName, (code == CRUCIBLE_SCHEMA_NAME_REFUSED) == is_refused);
    const ::fixy::Option<InternedSchemaName> held = schema_name(SchemaHash{hash});
    const bool is_held_name =
        held.match([name](InternedSchemaName const& found) noexcept { return found.value().view() == name; },
                   [] noexcept { return false; });
    switch (code) {
        case CRUCIBLE_SCHEMA_NAME_REGISTERED:
            CRUCIBLE_FUZZ_CLAIM(kName, is_held_name);
            CRUCIBLE_FUZZ_CLAIM(kName, names_held() <= held_before + 1);
            break;
        case CRUCIBLE_SCHEMA_NAME_COLLISION:
            // A different name of a held hash, or of the hash of an operator
            // of the generated table (the reserved hashes).
            CRUCIBLE_FUZZ_CLAIM(kName, (held.is_some() && !is_held_name)
                                           || vessel::kAtenNameReserve.is_reserved_for_other_name(
                                               SchemaHash{hash}, SchemaNameParts{name}));
            CRUCIBLE_FUZZ_CLAIM(kName, names_held() == held_before);
            break;
        case CRUCIBLE_SCHEMA_NAME_FULL:
            CRUCIBLE_FUZZ_CLAIM(kName, held.is_none());
            CRUCIBLE_FUZZ_CLAIM(kName, names_held() == held_before);
            break;
        case CRUCIBLE_SCHEMA_NAME_REFUSED:
            CRUCIBLE_FUZZ_CLAIM(kName, names_held() == held_before);
            break;
        default:
            CRUCIBLE_FUZZ_CLAIM(kName, code >= CRUCIBLE_SCHEMA_NAME_REGISTERED && code <= CRUCIBLE_SCHEMA_NAME_FULL);
            break;
    }
}

// The table of the handle commands: one slot, which holds one Vigil of the
// harness, and the word of its live Vigil.  The Vigil cycles through the slot:
// withdraw gives its Box, and admit takes the Box again with the next
// generation, so no command makes a Vigil.  The state lives on the thread of
// the harness, so the generation grows across the inputs, and each oracle
// reads the live word of the state.
struct HandleState {
    vessel::VigilHandleTable<1> table{};
    std::uint64_t live_word = 0;
};

[[nodiscard]] inline HandleState& handle_state() noexcept {
    thread_local HandleState state{};
    if (state.live_word == 0) {
        ::fixy::Box<Vigil> vigil =
            ::fixy::mint_box_built<Vigil>(::foundation::effects::testing::test().alloc, []() noexcept {
                return mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, Vigil::Config{});
            });
        state.live_word = state.table.admit(std::move(vigil)).expect("the slot of the harness is free").raw();
    }
    return state;
}

// The word of a handle command.
[[nodiscard]] inline std::uint64_t word_of_form(WordForm form, std::uint64_t live, std::uint64_t input) noexcept {
    constexpr std::uint64_t kGenerationBits = ~((std::uint64_t{1} << vessel::kGenerationShift) - 1);
    switch (form) {
        case WordForm::Input:
            return input;
        case WordForm::Live:
            return live;
        case WordForm::OtherGeneration:
            return (live & ~kGenerationBits) | (input & kGenerationBits);
        case WordForm::MiddleBit:
            return live | (input & ~kGenerationBits & ~vessel::kSlotIndexMask);
        case WordForm::OtherSlot:
            return (live & ~vessel::kSlotIndexMask) | (input & vessel::kSlotIndexMask);
        case WordForm::Zero:
            return 0;
        default:
            ::fixy::unreachable();
    }
}

// True when the table lends the Vigil of the handle to a C entry.  Each refusal is stale.
[[nodiscard]] inline bool lends_vigil(vessel::VigilHandle handle) noexcept {
    return handle_state().table.with_held_vigil(
        handle, [](Vigil&) noexcept { return true; },
        [](vessel::HandleRefusal refused) noexcept {
            CRUCIBLE_FUZZ_CLAIM(kName, refused == vessel::HandleRefusal::stale);
            CRUCIBLE_FUZZ_CLAIM(kName, vessel::handle_code_of(refused) == CRUCIBLE_HANDLE_STALE);
            return false;
        });
}

// True when the table lends the recorder of the Vigil of the handle to an op.
[[nodiscard]] inline bool lends_recorder(vessel::VigilHandle handle) noexcept {
    return handle_state().table.with_recorder(
        handle, [](VigilRecorder&) noexcept { return true; }, [] noexcept { return false; });
}

// A hold and an op of one word: the Vigil and its recorder for exactly the live
// word, and stale for each other word.
inline void check_handle_word(InputCursor& cursor) noexcept {
    HandleState& state = handle_state();
    const std::uint64_t input = cursor.take<std::uint64_t>();
    const auto form = ::fixy::enum_at<WordForm>(std::size_t{cursor.take<std::uint8_t>()} % kWordFormCount)
                          .expect("an index below the count of the forms names a form");
    const vessel::VigilHandle handle{word_of_form(form, state.live_word, input)};
    const bool is_live_word = handle.raw() == state.live_word;
    CRUCIBLE_FUZZ_CLAIM(kName, lends_vigil(handle) == is_live_word);
    CRUCIBLE_FUZZ_CLAIM(kName, lends_recorder(handle) == is_live_word);
    CRUCIBLE_FUZZ_CLAIM(kName, !state.table.has_free_slot());
}

// The end of the Vigil of the slot and its admit again: the next live
// generation, which is the old one plus 2, and the old word stale.
inline void cycle_slot() noexcept {
    HandleState& state = handle_state();
    const vessel::VigilHandle old_word{state.live_word};
    ::fixy::Box<Vigil> vigil =
        state.table.withdraw(old_word).expect("the harness holds its Vigil, and no op of it runs");
    CRUCIBLE_FUZZ_CLAIM(kName, state.table.has_free_slot());
    CRUCIBLE_FUZZ_CLAIM(kName, !lends_recorder(old_word));
    const vessel::VigilHandle new_word = state.table.admit(std::move(vigil)).expect("the slot is free");
    const vessel::LiveVigilGeneration old_generation =
        vessel::LiveVigilGeneration::check(old_word.raw() >> vessel::kGenerationShift)
            .expect("the handle of a live Vigil has a live generation");
    CRUCIBLE_FUZZ_CLAIM(
        kName,
        new_word
            == vessel::handle_of(vessel::VigilSlotIndex::check(0).expect("slot 0"),
                                 old_generation.freed().expect("the slot of the harness did not retire").started()));
    CRUCIBLE_FUZZ_CLAIM(kName, new_word.raw() == old_word.raw() + (std::uint64_t{2} << vessel::kGenerationShift));
    CRUCIBLE_FUZZ_CLAIM(kName, !lends_vigil(old_word));
    state.live_word = new_word.raw();
}

// True when the refusal is busy.
[[nodiscard]] inline bool is_busy_refusal(vessel::HandleRefusal refused) noexcept {
    return refused == vessel::HandleRefusal::busy;
}

// An open nest of the Vigil makes the end and the release busy.
inline void check_busy() noexcept {
    HandleState& state = handle_state();
    const vessel::VigilHandle live{state.live_word};
    const auto is_busy = [](vessel::HandleRefusal refused) noexcept { return is_busy_refusal(refused); };
    const bool has_recorder = state.table.with_recorder(
        live,
        [&state, live, is_busy](VigilRecorder& recorder) noexcept {
            recorder.with_op_nest([&state, live, is_busy](VigilOpNest const&) noexcept {
                CRUCIBLE_FUZZ_CLAIM(kName, state.table.withdraw(live).match(
                                               [](::fixy::Box<Vigil> ended) noexcept {
                                                   static_cast<void>(ended);
                                                   return false;
                                               },
                                               is_busy));
                CRUCIBLE_FUZZ_CLAIM(
                    kName, state.table.release(live).match([](::fixy::Unit) noexcept { return false; }, is_busy));
            });
            return true;
        },
        [] noexcept { return false; });
    CRUCIBLE_FUZZ_CLAIM(kName, has_recorder && lends_recorder(live));
}

// A release frees the slot, and the next hold claims the slot again.
inline void check_release() noexcept {
    HandleState& state = handle_state();
    const vessel::VigilHandle live{state.live_word};
    CRUCIBLE_FUZZ_CLAIM(kName, state.table.release(live).is_ok());
    CRUCIBLE_FUZZ_CLAIM(kName, lends_vigil(live));
}

// A record of a C caller with two lanes and the rank.  The decode takes the rank 2,
// and it refuses a rank past kMaxTensorNDim.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[append-commands]: the harness reads and writes the fields of a CrucibleMeta of a C caller")
[[nodiscard]] inline CrucibleMeta seed_record(std::uint8_t rank) noexcept {
    CrucibleMeta record{};
    record.sizes[0] = 3;
    record.sizes[1] = 5;
    record.strides[0] = 5;
    record.strides[1] = 1;
    record.data_ptr = std::bit_cast<void*>(std::uintptr_t{0x2000});
    record.ndim = rank;
    record.dtype = static_cast<std::int8_t>(ScalarType::Float);
    record.device_idx = -1;
    record.flags = meta_flags::IS_CONTIGUOUS;
    record.storage_nbytes = 60;
    return record;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Writes an op with one data scalar into seed.  The count byte tells the records
// of the op (check_validate).  O(min(inputs + outputs, kMaxRecordsOfAnOp)).
inline void append_op(SeedWriter& seed, std::uint16_t inputs, std::uint16_t outputs, std::uint8_t count_byte) noexcept {
    seed.append_raw(Command::Validate);
    seed.append_raw(std::uint64_t{0xABCD});
    seed.append_raw(inputs);
    seed.append_raw(outputs);
    seed.append_raw(std::uint8_t{1});
    seed.append_raw(std::uint8_t{1});
    seed.append_raw(count_byte);
    for (std::size_t record = 0; record < ::fixy::min(std::size_t{inputs} + outputs, kMaxRecordsOfAnOp); ++record)
        append_record(seed, seed_record(2));
}

// Writes an op of each wide count into seed, with its inputs first, and an op
// with one input too many.
inline void append_wide_ops(SeedWriter& seed) noexcept {
    std::uint8_t count_byte = kFirstWideCount;
    for (const std::uint16_t count : kWideCounts) {
        const std::uint16_t inputs = ::fixy::min(count, kMaxOpInputs);
        append_op(seed, inputs, ::fixy::narrow<std::uint16_t>(count - inputs).expect("the outputs fit 16 bits"),
                  count_byte);
        if (count == kMaxOpInputs + 1) append_op(seed, count, 0, count_byte);
        ++count_byte;
    }
}

// Writes one command of each kind into seed.
inline void append_commands(SeedWriter& seed) noexcept {
    seed.append_raw(Command::Decode);
    append_record(seed, seed_record(2));
    seed.append_raw(Command::Decode);
    append_record(seed, seed_record(kMaxTensorNDim + 1));
    append_op(seed, 1, 1, 2);

    seed.append_raw(Command::Array);
    seed.append_raw(std::uint64_t{0x1000});
    seed.append_raw(std::uint32_t{3});
    seed.append_raw(std::uint8_t{0});
    seed.append_raw(Command::Array);
    seed.append_raw(std::uint64_t{0x1001});
    seed.append_raw(std::uint32_t{1});
    seed.append_raw(std::uint8_t{1});
    seed.append_raw(Command::Array);
    seed.append_raw(std::uint64_t{0});
    seed.append_raw(std::uint32_t{0});
    seed.append_raw(std::uint8_t{2});

    const auto append_name = [&seed](Command command, std::uint64_t hash, ::fixy::TextView name) noexcept {
        seed.append_raw(command);
        seed.append_raw(hash);
        seed.append_raw(::fixy::narrow<std::uint16_t>(name.size()).expect("the length of a name fits 16 bits"));
        seed.append_text(name);
    };
    append_name(Command::Name, 0xC1, "aten::first");
    append_name(Command::Name, 0xC1, "aten::first");
    append_name(Command::Name, 0xC1, "aten::second");
    append_name(Command::Name, 0, "aten::zero");
    // A raw name with a zero before its last letter: the C entry would cut
    // it, and the door refuses it.
    seed.append_raw(Command::RawName);
    seed.append_raw(std::uint64_t{0xC2});
    seed.append_raw(std::uint16_t{3});
    seed.append_raw(std::uint8_t{'a'});
    seed.append_raw(std::uint8_t{0});
    seed.append_raw(std::uint8_t{'b'});

    // A handle word of each form, then a cycle of the slot, a busy end, a
    // release, and the live word and the forms again after the cycle.
    const auto append_word = [&seed](WordForm form, std::uint64_t input) noexcept {
        seed.append_raw(Command::HandleWord);
        seed.append_raw(input);
        seed.append_raw(std::to_underlying(form));
    };
    for (std::uint8_t form = 0; form < kWordFormCount; ++form)
        append_word(::fixy::enum_at<WordForm>(std::size_t{form}).expect("a form"), std::uint64_t{0x0000000700000001});
    seed.append_raw(Command::Cycle);
    seed.append_raw(Command::Busy);
    seed.append_raw(Command::Release);
    append_word(WordForm::Live, 0);
    append_word(WordForm::OtherGeneration, std::uint64_t{1} << vessel::kGenerationShift);
}

}  // namespace vessel_entries

// Three seeds: one command of each kind with the global schema table open,
// the same commands with the global table sealed, so the names go to the late
// table, as for the C entry of a live Vigil, and the wide ops.
[[nodiscard]] inline SeedList seeds_vessel_entries() noexcept {
    using vessel_entries::TableState;
    SeedList seeds = empty_seed_list();
    for (const TableState state : ::fixy::FixedArray<TableState, 2>{TableState::GlobalOpen, TableState::GlobalSealed}) {
        SeedWriter seed{};
        seed.append_raw(state);
        vessel_entries::append_commands(seed);
        add_seed(seeds, seed.finish());
    }
    SeedWriter wide{};
    wide.append_raw(TableState::GlobalOpen);
    vessel_entries::append_wide_ops(wide);
    add_seed(seeds, wide.finish());
    return seeds;
}

inline void run_vessel_entries(::fixy::View<std::byte const> bytes) noexcept {
    using vessel_entries::Command;
    InputCursor cursor{bytes};
    // The Vigils start before the clear, so their seal of the global table
    // comes before the state of each input.
    static_cast<void>(vessel_entries::harness_vigil());
    static_cast<void>(vessel_entries::handle_state());
    global_schema_table.clear(TableReopen<SchemaTable>{::foundation::effects::testing::test()});
    late_schema_table.clear(TableReopen<LateSchemaTable>{::foundation::effects::testing::test()});
    if (cursor.take<std::uint8_t>() % 2U == std::to_underlying(vessel_entries::TableState::GlobalSealed))
        global_schema_table.seal(kHarnessCtx);

    for (std::size_t step = 0; step < vessel_entries::kMaxCommands && !cursor.is_empty(); ++step) {
        switch (::fixy::enum_at<Command>(std::size_t{cursor.take<std::uint8_t>()} % vessel_entries::kCommandCount)
                    .expect("an index below the count of the commands names a command")) {
            case Command::Decode:
                vessel_entries::check_decode(cursor);
                break;
            case Command::Validate:
                vessel_entries::check_validate(cursor);
                break;
            case Command::Array:
                vessel_entries::check_array(cursor);
                break;
            case Command::Name:
                vessel_entries::check_name(cursor, vessel_entries::NameForm::CText);
                break;
            case Command::RawName:
                vessel_entries::check_name(cursor, vessel_entries::NameForm::Raw);
                break;
            case Command::HandleWord:
                vessel_entries::check_handle_word(cursor);
                break;
            case Command::Cycle:
                vessel_entries::cycle_slot();
                break;
            case Command::Busy:
                vessel_entries::check_busy();
                break;
            case Command::Release:
                vessel_entries::check_release();
                break;
            default:
                ::fixy::unreachable();
        }
    }
}

}  // namespace crucible::fuzz::boundary
