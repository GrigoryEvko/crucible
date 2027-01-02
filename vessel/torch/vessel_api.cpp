// Crucible Vessel C API — implementation.
//
// Every C-ABI thunk crosses the FFI boundary through the typed doors of
// vigil_handles.h and vessel_api_typed.h:
//   * `vigil_handles.with_held_vigil(h, body)` checks the handle against the
//     table of live handles, and lends the Vigil to the body when the calling
//     thread holds it, or gives a refusal that the thunk gives as its status.
//   * `vessel::as_meta_typed(metas)` materializes a
//     `Tagged<const CrucibleMeta*, source::ABIBoundary>` from the
//     CrucibleMeta array, and `vessel::decode_ffi_records` makes a
//     TensorMeta from each record through the checks of
//     `vessel::decode_ffi_meta`.
//
// Review-enforced rule: no code reads a CrucibleMeta record as a TensorMeta,
// and each thunk that takes a handle reaches its Vigil only through the table
// of handles — grep for `held_vigil` / `as_meta_typed` to find every
// ABI-crossing site in O(1).

#include "entry_slots.h"
#include "layout_note.h"
#include "vessel_api.h"
#include "vessel_api_typed.h"
#include "vigil_handles.h"

#include <crucible/SchemaTable.h>
#include <crucible/TraceLoader.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Fs.h>
#include <fixy/os/LocalMemoryPolicy.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Path.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

// CrucibleDispatchResult is a small POD; size-pin is local to this
// file because the struct is only consumed at this boundary.
static_assert(sizeof(CrucibleDispatchResult) == 8);

// The C enumerators name the same statuses as crucible::ReplayStatus, so the
// encode below copies the status ordinal.
static_assert(CRUCIBLE_STATUS_MATCH == static_cast<int>(crucible::ReplayStatus::MATCH));
static_assert(CRUCIBLE_STATUS_DIVERGED == static_cast<int>(crucible::ReplayStatus::DIVERGED));
static_assert(CRUCIBLE_STATUS_COMPLETE == static_cast<int>(crucible::ReplayStatus::COMPLETE));

// CrucibleSlot has the 40 bytes and CrucibleBoundScalar the 16 bytes that
// vessel_api.h states, so a C caller and ctypes lay them out the same.
static_assert(sizeof(CrucibleSlot) == 40);
static_assert(sizeof(CrucibleBoundScalar) == 16);

// The C form of one slot of a memory plan.
[[nodiscard]] static CrucibleSlot encode_slot(const crucible::TensorSlot& slot) noexcept {
    CrucibleSlot encoded{};
    encoded.offset_bytes = slot.offset_bytes;
    encoded.nbytes = slot.nbytes;
    encoded.birth_op = slot.birth_op.raw();
    encoded.death_op = slot.death_op.raw();
    encoded.slot_id = slot.slot_id.raw();
    encoded.dtype = std::to_underlying(slot.dtype);
    encoded.device_type = std::to_underlying(slot.device_type);
    encoded.device_idx = slot.device_idx;
    encoded.layout = std::to_underlying(slot.layout);
    encoded.is_external = slot.is_external ? 1 : 0;
    return encoded;
}

// The C form of the answer of a dispatch.  The Vigil saw the op, so the
// action is RECORD or COMPILED, never REFUSED.
[[nodiscard]] static CrucibleDispatchResult encode_dispatch_result(const crucible::DispatchResult& result) noexcept {
    CrucibleDispatchResult encoded{};
    encoded.action = CRUCIBLE_ACTION_RECORD;
    result.match(
        [&encoded](crucible::MatchedStep step) noexcept {
            encoded.action = CRUCIBLE_ACTION_COMPILED;
            encoded.status = static_cast<uint8_t>(step.status());
            encoded.op_index = step.op_index().value().raw();
        },
        [] noexcept {});
    encoded.enters_region = result.enters_region() ? uint8_t{1} : uint8_t{0};
    return encoded;
}

namespace {

// The bytes of the file of an export, written in order from the first byte
// through the write lease of the image.  Each put writes the next bytes.  The
// size pass of the export counts each byte of the file, so each put fits, and
// the last put fills the image.  The mint of the image ends the process when
// a put does not fit or a byte has no write.
class ExportCursor {
public:
    explicit ExportCursor(::fixy::WriteLease<std::byte>& lease) noexcept : lease_{lease} {}

    // The bytes of a record.
    void put(::fixy::View<std::byte const> bytes) noexcept { lease_.put_run(bytes); }

    // The bytes of an encoded record, which the call can take as a temporary.
    template <std::size_t Count>
    void put(::fixy::FixedArray<std::byte, Count> const& record) noexcept {
        put(record.view());
    }

    // The bytes of one integer, little-endian, as the platform holds it.
    template <class Field>
    void put_field(Field value) noexcept {
        const auto field = ::fixy::bit_cast<::fixy::FixedArray<std::byte, sizeof(Field)>>(value);
        put(field.view());
    }

    // The characters of a text, one byte each.
    void put_text(::fixy::TextView text) noexcept {
        for (const char character : text) {
            lease_.put(static_cast<std::byte>(static_cast<unsigned char>(character)));
        }
    }

private:
    ::fixy::WriteLease<std::byte>& lease_;
};

// The reason of a refusal of sanitize_schema_name, for a report.
[[nodiscard]] ::fixy::TextView schema_name_error_text(crucible::SchemaNameError error) noexcept {
    switch (error) {
        case crucible::SchemaNameError::zero_hash:
            return "the hash is zero";
        case crucible::SchemaNameError::empty:
            return "the name is empty";
        case crucible::SchemaNameError::too_long:
            return "the name is longer than SCHEMA_NAME_MAX";
        case crucible::SchemaNameError::holds_zero:
            return "the name holds a zero";
        default:
            ::fixy::unreachable();
    }
}

// True in a test build, which arms the export check of each name of the
// tables as a test oracle.  A build with a sanitizer is a test build, and it
// runs the test oracles of the base (has_test_oracles of
// foundation/Platform.h).  A table takes a name only as an internal name or a
// Sanitized name, and each of the two types proves the checks of the validator
// of the loader.  So a Release build exports with no check.  Only the test
// door of a Sanitized name (mint_planted_schema_name) plants a name that the
// validator refuses.
constexpr bool kChecksExportedNames = ::foundation::has_test_oracles;

// True when the name of the hash passes sanitize_schema_name, the validator
// that the loader runs on each name of a file.  The export of a test build
// writes the name into a file only after this check.  A refused name gets a
// report with its hash and the reason.  Complexity: the length of the name.
[[nodiscard]] bool is_exportable_name(crucible::SchemaHash hash, crucible::InternedSchemaName const& name) noexcept {
    return crucible::sanitize_schema_name(hash,
                                          ::fixy::mint_tagged<::fixy::tags::source::External>(name.value().view()))
        .match([](crucible::SanitizedSchemaName) noexcept { return true; },
               [hash](crucible::SchemaNameError error) noexcept {
                   ::fixy::report(::fixy::Sink::Err,
                                  "crucible_export_crtrace: the schema table holds a name of the schema hash {} that "
                                  "a trace cannot hold ({}), so the export writes nothing\n",
                                  hash.raw(), schema_name_error_text(error));
                   return false;
               });
}

}  // namespace

// The C answer for an op that the thunk refused before the Vigil saw it.
// Each byte is zero, as the action REFUSED and the handle status LIVE are.
[[nodiscard]] static constexpr CrucibleDispatchResult refused_dispatch_result() noexcept {
    CrucibleDispatchResult refused{};
    refused.action = CRUCIBLE_ACTION_REFUSED;
    return refused;
}

// The C answer for a block of arguments that the entry cannot read: a null
// block, a block with no alignment of its type, or a pad word that is not
// zero.  The entry reads no handle, so the status names an argument other
// than the handle.
[[nodiscard]] static constexpr CrucibleDispatchResult refused_block_result() noexcept {
    CrucibleDispatchResult result = refused_dispatch_result();
    result.handle_status = CRUCIBLE_HANDLE_REFUSED;
    return result;
}

// The C answer for an op whose handle the table refused.
[[nodiscard]] static constexpr CrucibleDispatchResult
refused_dispatch_result(crucible::vessel::HandleRefusal refused) noexcept {
    CrucibleDispatchResult result = refused_dispatch_result();
    result.handle_status = static_cast<uint8_t>(crucible::vessel::handle_code_of(refused));
    return result;
}

// The status of a refusal of an address door of the Vigil.  A Vigil that
// records gives NOT_REPLAYING, and a host with no room for the pool gives
// NO_MEMORY.  A position past the op, and a call before the
// first match of a region, are arguments that break their rule, so they give
// REFUSED.  Each enumerator has its own case, so -Wswitch-enum refuses a new
// enumerator with no status.  The default arm is for a value that names no
// enumerator, which no door of the replay gives.
[[nodiscard]] static constexpr uint32_t status_of_refusal(crucible::AddressRefusal refusal) noexcept {
    switch (refusal) {
        case crucible::AddressRefusal::NotReplaying:
            return CRUCIBLE_HANDLE_NOT_REPLAYING;
        case crucible::AddressRefusal::NoMatchedOp:
            return CRUCIBLE_HANDLE_REFUSED;
        case crucible::AddressRefusal::NoPosition:
            return CRUCIBLE_HANDLE_REFUSED;
        case crucible::AddressRefusal::NoStorage:
            return CRUCIBLE_HANDLE_NO_MEMORY;
        default:
            ::fixy::unreachable();
    }
}

// The CRUCIBLE_HANDLE_* status of a create before the start of a Vigil: LIVE,
// or the refusal of the thread or of the table.  The thread of the session
// claims the Vigil before the session writes a structure of the process.  Two
// cheap tests refuse a wrong thread and a full table before the start of a
// Vigil: a thread that holds the producer role of another live Vigil, and no
// free slot.  The admit of the table makes the two refusals sure (create_vigil).
[[nodiscard]] static uint32_t create_refusal_of() noexcept {
    if (!::foundation::effects::host::ProducerClaim<crucible::Vigil>::can_caller_use_brand())
        return CRUCIBLE_HANDLE_WRONG_THREAD;
    if (!crucible::vessel::vigil_handles.has_free_slot()) return CRUCIBLE_HANDLE_FULL;
    return CRUCIBLE_HANDLE_LIVE;
}

// The parts of a Vigil::Config that a record of the configuration gives, and the
// setting of the memory helper of the process (CrucibleConfiguration of
// vessel_api.h, and configured_parts_of below).
struct ConfiguredParts {
    ::fixy::Option<::fixy::topology::ProfileDirectory> host_profiles{};
    crucible::perf::LoadOptions perf{};
    crucible::RecordPauses::Time longest_pause = crucible::RecordPauses::kPresetLongest;
    ::fixy::pages::MemoryHelper memory_helper = ::fixy::pages::MemoryHelper::automatic;
};

// The setting of the helper word of a record, or no value for a word past
// CRUCIBLE_MEMORY_HELPER_AUTOMATIC.
[[nodiscard]] static ::fixy::Option<::fixy::pages::MemoryHelper> memory_helper_of(uint32_t word) noexcept {
    using Setting = ::fixy::Option<::fixy::pages::MemoryHelper>;
    switch (word) {
        case CRUCIBLE_MEMORY_HELPER_OFF:
            return Setting::some(::fixy::pages::MemoryHelper::off);
        case CRUCIBLE_MEMORY_HELPER_ON:
            return Setting::some(::fixy::pages::MemoryHelper::on);
        case CRUCIBLE_MEMORY_HELPER_AUTOMATIC:
            return Setting::some(::fixy::pages::MemoryHelper::automatic);
        default:
            return ::fixy::none;
    }
}

// The reports of the perf layer of the reports word of a record, or no value
// for a word past CRUCIBLE_PERF_REPORTS_EACH_STEP.
[[nodiscard]] static ::fixy::Option<crucible::perf::LoadReports> reports_of(uint32_t word) noexcept {
    using Reports = ::fixy::Option<crucible::perf::LoadReports>;
    switch (word) {
        case CRUCIBLE_PERF_REPORTS_NONE:
            return Reports::some(crucible::perf::LoadReports::none);
        case CRUCIBLE_PERF_REPORTS_FAILURES:
            return Reports::some(crucible::perf::LoadReports::failures);
        case CRUCIBLE_PERF_REPORTS_EACH_STEP:
            return Reports::some(crucible::perf::LoadReports::each_step);
        default:
            return ::fixy::none;
    }
}

// The sample period of the period word of a record, or no value for 0, the
// period of the event.
[[nodiscard]] static ::fixy::Option<::foundation::core::NonZeroCount> period_of(uint64_t word) noexcept {
    return ::foundation::core::NonZeroCount::check(::fixy::ElementCount{word});
}

// The proof that a record of the configuration has the version and the size of
// this library.  Another version keeps other bytes, or no byte at all, where
// this one has a field.  So the words of a record hold this proof, and the one
// door to it tests the two words that each version has.
class KnownRecord final {
public:
    // The proof as an Option<KnownRecord>, or no value for another version or
    // size.  The body deduces the Option, because the class is complete there.
    [[nodiscard]] static constexpr auto check(uint32_t version, uint32_t size) noexcept {
        using Known = ::fixy::Option<KnownRecord>;
        const bool is_known = version == CRUCIBLE_CONFIGURATION_VERSION && size == sizeof(CrucibleConfiguration);
        return is_known ? Known::some(KnownRecord{}) : Known{};
    }

private:
    explicit constexpr KnownRecord() noexcept = default;
};

// The words of a known record of the configuration that a C caller gives, and
// the foreign text of its path of the host profiles, which is no value for a
// null path (configuration_words_of reads them).
struct ConfigurationWords {
    KnownRecord record;
    uint32_t perf_reports = 0;
    uint32_t tensor_memory = 0;
    uint32_t memory_helper = 0;
    uint32_t pad0 = 0;
    uint64_t pmu_period_hardware = 0;
    uint64_t pmu_period_dynamic = 0;
    uint64_t pmu_period_software = 0;
    uint64_t recording_pause_ms = 0;
    ::fixy::Option<::fixy::ForeignText> host_profiles{};
};

// The parts of the words of a record, or no value for no words and for a
// record that breaks its rule (CrucibleConfiguration of vessel_api.h).  The
// path checks of the base refuse a relative path and a ".." part, and a null
// path and an empty path name no directory.
[[nodiscard]] static ::fixy::Option<ConfiguredParts>
configured_parts_of(::fixy::Option<ConfigurationWords> given) noexcept {
    using Parts = ::fixy::Option<ConfiguredParts>;
    CRUCIBLE_LET_ELSE(words, std::move(given), ::fixy::none);
    if (words.tensor_memory > CRUCIBLE_TENSOR_MEMORY_OF_CRUCIBLE || words.pad0 != 0) return ::fixy::none;
    CRUCIBLE_LET_ELSE(reports, reports_of(words.perf_reports), ::fixy::none);
    CRUCIBLE_LET_ELSE(memory_helper, memory_helper_of(words.memory_helper), ::fixy::none);
    ConfiguredParts parts{};
    parts.perf.reports = reports;
    parts.memory_helper = memory_helper;
    parts.perf.pmu_periods = crucible::perf::PmuPeriods{
        .hardware = period_of(words.pmu_period_hardware),
        .dynamic = period_of(words.pmu_period_dynamic),
        .software = period_of(words.pmu_period_software),
    };
    // A time past the largest count of nanoseconds gives that count, which no pause reaches.
    parts.longest_pause =
        crucible::RecordPauses::Time{::fixy::saturating_mul(words.recording_pause_ms, uint64_t{1000000})};
    return words.host_profiles.match(
        [&parts](::fixy::ForeignText const& characters) noexcept -> Parts {
            if (characters.characters().size() == 0) return Parts::some(std::move(parts));
            return ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(characters))
                .ok()
                .match(
                    [&parts](::fixy::AbsolutePath path) noexcept -> Parts {
                        ::fixy::topology::ProfileDirectory directory{};
                        if (directory.append(path.value().c_text().view()).is_err()) return ::fixy::none;
                        parts.host_profiles = ::fixy::Option<::fixy::topology::ProfileDirectory>::some(directory);
                        return Parts::some(std::move(parts));
                    },
                    [] noexcept -> Parts { return ::fixy::none; });
        },
        [&parts]() noexcept { return Parts::some(std::move(parts)); });
}

static_assert(
    crucible::vessel::kVigilSlots < ::fixy::thread::kMemoryPolicyUsers,
    "each slot of the table of the handles is one user of the memory policy of a thread, and a create is one more");

// The user of the memory policy of a thread for a create whose Vigil has no slot yet.
static constexpr ::fixy::thread::MemoryPolicyUser kPolicyUserOfCreate{::fixy::index<crucible::vessel::kVigilSlots>()};

// The user of the memory policy of a thread for the Vigil of a handle: its slot in the table.
[[nodiscard]] static ::fixy::thread::MemoryPolicyUser policy_user_of(CrucibleHandle h) noexcept {
    return ::fixy::thread::MemoryPolicyUser::check(h & crucible::vessel::kSlotIndexMask)
        .expect("the mask of a handle leaves the index of a slot");
}

// Gives the calling thread MPOL_LOCAL for its create, so the kernel does not scan the memory of the program in the
// recording thread (fixy/os/LocalMemoryPolicy.h).  The threads of the pipeline start after this step, so they inherit
// the policy and keep it.  Their pages lie where the default policy puts them, and the kernel does not scan in them.
static void join_memory_policy(::fixy::InitLoadCtx const& init, ::fixy::concurrent::HostFacts const& facts) noexcept {
    static_cast<void>(::fixy::thread::join_local_memory_policy(
        init, ::fixy::thread::MemoryNodeCount{::fixy::saturating_narrow<uint32_t>(facts.numa_nodes)},
        kPolicyUserOfCreate));
}

// The CRUCIBLE_MEMORY_POLICY_* word of the Vigil of the handle on the calling thread.
[[nodiscard]] static uint32_t memory_policy_word_of(CrucibleHandle h) noexcept {
    switch (::fixy::thread::memory_policy_of(policy_user_of(h))) {
        case ::fixy::thread::MemoryPolicyAnswer::not_joined:
            return CRUCIBLE_MEMORY_POLICY_NOT_JOINED;
        case ::fixy::thread::MemoryPolicyAnswer::local:
            return CRUCIBLE_MEMORY_POLICY_LOCAL;
        case ::fixy::thread::MemoryPolicyAnswer::own_policy:
            return CRUCIBLE_MEMORY_POLICY_OF_PROGRAM;
        case ::fixy::thread::MemoryPolicyAnswer::one_node:
            return CRUCIBLE_MEMORY_POLICY_ONE_NODE;
        case ::fixy::thread::MemoryPolicyAnswer::refused:
            return CRUCIBLE_MEMORY_POLICY_REFUSED;
        default:
            ::fixy::unreachable();
    }
}

// A new Vigil of the eager word and of the parts of the configuration in the
// table of the handles, built through the init context of the session, and
// its handle.  Else the refusal of a thread of its pipeline, or the refusal of
// the admit of the table, and each one ends the new Vigil.  The setting of the
// memory helper comes before the first take of the new Vigil.  CreateRefusal holds
// the CRUCIBLE_HANDLE_* status of a refusal.  The calling thread holds the new
// Vigil, so it gets the memory policy of a recording thread.  It gets the policy
// before the start of the pipeline, so no system call stands between that start
// and the return.  The mint of the Vigil finds the host facts loaded.
struct CreateRefusal {
    uint32_t status = CRUCIBLE_HANDLE_REFUSED;
};
[[nodiscard]] static ::fixy::Result<CrucibleHandle, CreateRefusal>
create_vigil(::fixy::InitLoadCtx const& init, crucible::EagerNumerics eager, ConfiguredParts&& parts) noexcept {
    using Created = ::fixy::Result<CrucibleHandle, CreateRefusal>;
    ::fixy::pages::set_memory_helper(init, parts.memory_helper);
    crucible::Vigil::Config config{};
    config.eager = eager;
    config.host_profiles = std::move(parts.host_profiles);
    config.perf = parts.perf;
    config.longest_pause = parts.longest_pause;
    constexpr auto refuse_memory = [](::fixy::AllocError /*refused*/) noexcept {
        return CreateRefusal{.status = CRUCIBLE_HANDLE_NO_MEMORY};
    };
    CRUCIBLE_TRY(
        facts,
        ::fixy::concurrent::ParallelismRule::try_load_host_facts(init, config.host_profiles).map_err(refuse_memory));
    join_memory_policy(init, facts);
    Created created =
        crucible::mint_boxed_vigil(init, std::move(config))
            .match(
                [](::fixy::Box<crucible::Vigil> vigil) noexcept -> Created {
                    return crucible::vessel::vigil_handles.admit(std::move(vigil))
                        .match(
                            [](crucible::vessel::VigilHandle handle) noexcept -> Created {
                                ::fixy::thread::hand_over_local_memory_policy(kPolicyUserOfCreate,
                                                                              policy_user_of(handle.raw()));
                                return handle.raw();
                            },
                            [](crucible::vessel::HandleRefusal refused) noexcept -> Created {
                                return ::fixy::err(CreateRefusal{.status = crucible::vessel::handle_code_of(refused)});
                            });
                },
                [](crucible::VigilRefusal refused) noexcept -> Created {
                    bool const is_thread = refused == crucible::VigilRefusal::no_thread;
                    return ::fixy::err(
                        CreateRefusal{.status = is_thread ? CRUCIBLE_HANDLE_NO_THREAD : CRUCIBLE_HANDLE_NO_MEMORY});
                });
    // A refused create still has its use here.  After an admit the slot has it, and this step makes no call.
    ::fixy::thread::leave_local_memory_policy(kPolicyUserOfCreate);
    return created;
}

// The end of the Vigil of the handle, and a CRUCIBLE_HANDLE_* status.  The
// end of the Box that withdraw gives ends the Vigil and joins its background
// thread.  The recording thread leaves the memory policy of the Vigil after
// that, so no scan of the kernel makes the end longer.  Another thread that
// ends a Vigil has no use of the policy, so its own policy stays.
[[nodiscard]] static uint32_t destroy_vigil(CrucibleHandle h) noexcept {
    const uint32_t status =
        crucible::vessel::vigil_handles.withdraw(crucible::vessel::VigilHandle{h})
            .match([](::fixy::Box<crucible::Vigil>) noexcept -> uint32_t { return CRUCIBLE_HANDLE_LIVE; },
                   [](crucible::vessel::HandleRefusal refused) noexcept {
                       return crucible::vessel::handle_code_of(refused);
                   });
    if (status == CRUCIBLE_HANDLE_LIVE) ::fixy::thread::leave_local_memory_policy(policy_user_of(h));
    return status;
}

// The release of the producer claim of the Vigil of the handle, and a
// CRUCIBLE_HANDLE_* status.  The thread leaves the memory policy of the Vigil.
// The next thread that claims the Vigil gets no policy, because an op makes no
// system call.
[[nodiscard]] static uint32_t release_vigil_claim(CrucibleHandle h) noexcept {
    return crucible::vessel::vigil_handles.release(crucible::vessel::VigilHandle{h})
        .match(
            [h](::fixy::Unit) noexcept -> uint32_t {
                ::fixy::thread::leave_local_memory_policy(policy_user_of(h));
                return CRUCIBLE_HANDLE_LIVE;
            },
            [](crucible::vessel::HandleRefusal refused) noexcept { return crucible::vessel::handle_code_of(refused); });
}

// The C caller owns the Vigil of a handle from crucible_create to
// crucible_destroy, and it gives the texts, the arrays and the out values as
// raw pointers.  The functions up to crucible_hash_string take these pointers
// in an opt-out region of the class ABI.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[answer]: a C entry takes and gives the raw pointers of the C caller")

// The status of an entry that writes one value of the Vigil of a handle to
// out: the value that read gives on the live Vigil that the calling thread
// holds.  An out that is null or not aligned for Value gives REFUSED, and no
// entry writes out with another status than LIVE.
template <class Value, class Read>
    requires crucible::vessel::TakesVigil<Read>
[[nodiscard]] static uint32_t answer(CrucibleHandle handle, Value* out, Read&& read) noexcept {
    CRUCIBLE_LET_ELSE(checked, crucible::vessel::as_array_typed(out, 1), CRUCIBLE_HANDLE_REFUSED);
    Value* const target = checked.value();
    // The gates of a lend stand on read, and only this body writes the record of the C caller.
    return crucible::vessel::vigil_handles.with_foreign_held_vigil(
        crucible::vessel::VigilHandle{handle},
        [target, &read](crucible::Vigil& vigil) noexcept -> uint32_t {
            *target = read(vigil);
            return CRUCIBLE_HANDLE_LIVE;
        },
        crucible::vessel::answer_refusal);
}

// The address of a slot of the replay as the C caller sees it: the first byte
// of its storage, or null for a slot with none.
[[nodiscard]] static void* address_of_slot(::fixy::Option<::fixy::RunAddress> address) noexcept {
    return address.match([](::fixy::RunAddress found) noexcept { return ::foundation::core::foreign_pointer(found); },
                         [] noexcept -> void* { return nullptr; });
}

// The addresses of one side of the current op of the replay: the count of the
// positions that the op has on Side, and the first addresses, at most
// capacity, in the array out of the C caller.  The first position that the op
// does not have ends the walk.  The caller already read the mode of the
// replay, so the only refusal here is NoPosition.  The count saturates at
// UINT16_MAX, the last position of a side.  Linear in the positions.
template <crucible::SlotSide Side>
[[nodiscard]] static uint16_t write_side_addresses(crucible::Vigil& vigil, void** out, uint16_t capacity) noexcept {
    uint16_t count = 0;
    for (;;) {
        ::fixy::Option<void*> address{::fixy::none};
        vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::SlotPosition<Side>{count})
            .match(
                [&address](::fixy::Option<::fixy::RunAddress> found) noexcept {
                    address = ::fixy::Option<void*>::some(address_of_slot(found));
                },
                [](crucible::AddressRefusal) noexcept {});
        if (address.is_none()) return count;
        if (count < capacity) out[count] = std::move(address).value_or(nullptr);
        if (count == UINT16_MAX) return count;
        ++count;
    }
}

// ── FFI entry validation ─────────────────────────────────────────────
//
// The checks and the retag that carries an Entry from the first trust
// tag to the second live in vessel_api_typed.h, beside the rest of the
// boundary's rules and shared with the two PyTorch adapters.  The two
// thunks below build an Entry, mint the first tag over it, and reach a
// recording entry point only through validate_ffi_op.
//
// ── Schema names ─────────────────────────────────────────────────────
//
// crucible_create() constructs a Vigil, whose constructor calls
// BackgroundThread::start(), whose first statement seals the global
// SchemaTable.  A name arrives when its operator first runs, which is after
// that, so crucible::register_schema_name puts it in the late table
// (crucible/SchemaTable.h).  The two tables are one pair for the process, so
// the names that libcrucible_dispatch.so registers while it records are here
// too.  crucible_export_crtrace() writes the union of the two tables, and
// crucible_schema_name() reads through both.

// The bound of the path of the directory of the host profiles of a record of
// the configuration, in characters before its zero: PATH_MAX of Linux.
constexpr ::fixy::ElementCount kHostProfilesCharacters{4096};

// The words of the record at configuration, or no value for a null record, for
// one with another version or size, and for a path that passes the bound.  The
// test of the version and the size reads the first eight bytes, and it comes
// before each other read (KnownRecord).  The door of a foreign C text reads the
// path with a bound of kHostProfilesCharacters characters and then the zero.
// configured_parts_of checks the words outside this region.
[[nodiscard]] static ::fixy::Option<ConfigurationWords>
configuration_words_of(const CrucibleConfiguration* configuration) noexcept {
    CRUCIBLE_LET_ELSE(checked, crucible::vessel::as_array_typed(configuration, 1), ::fixy::none);
    CRUCIBLE_LET_ELSE(known, KnownRecord::check(checked.value()->version, checked.value()->size), ::fixy::none);
    CRUCIBLE_LET_ELSE(path, ::fixy::mint_foreign_c_text(checked.value()->host_profiles, kHostProfilesCharacters),
                      ::fixy::none);
    return ::fixy::Option<ConfigurationWords>::some(ConfigurationWords{
        .record = known,
        .perf_reports = checked.value()->perf_reports,
        .tensor_memory = checked.value()->tensor_memory,
        .memory_helper = checked.value()->memory_helper,
        .pad0 = checked.value()->pad0,
        .pmu_period_hardware = checked.value()->pmu_period_hardware,
        .pmu_period_dynamic = checked.value()->pmu_period_dynamic,
        .pmu_period_software = checked.value()->pmu_period_software,
        .recording_pause_ms = checked.value()->recording_pause_ms,
        .host_profiles = path,
    });
}

// ── C API implementation ─────────────────────────────────────────────

extern "C" {

uint64_t crucible_layout_digest(void) noexcept { return crucible::vessel::library_layout_digest(); }

// A new Vigil of the configuration (configuration_words_of,
// configured_parts_of, create_refusal_of,
// create_vigil), whose handle goes to out.  The create runs at the start of a
// session, so it opens the init door one time, after the checks.
uint32_t crucible_create(uint32_t eager_numerics, const CrucibleConfiguration* configuration,
                         CrucibleHandle* out) noexcept {
    CRUCIBLE_LET_ELSE(checked, crucible::vessel::as_array_typed(out, 1), CRUCIBLE_HANDLE_REFUSED);
    CrucibleHandle* const target = checked.value();
    CRUCIBLE_LET_ELSE(parts, configured_parts_of(configuration_words_of(configuration)), CRUCIBLE_HANDLE_REFUSED);
    CRUCIBLE_LET_ELSE(eager, crucible::decode_eager_word(eager_numerics), CRUCIBLE_HANDLE_REFUSED);
    const uint32_t checked_status = create_refusal_of();
    if (checked_status != CRUCIBLE_HANDLE_LIVE) return checked_status;
    const ::fixy::InitLoadCtx init{::foundation::effects::host::InitOwner::mint_init_context()};
    return create_vigil(init, eager, std::move(parts))
        .match(
            [target](CrucibleHandle handle) noexcept -> uint32_t {
                *target = handle;
                return CRUCIBLE_HANDLE_LIVE;
            },
            [](CreateRefusal refused) noexcept { return refused.status; });
}

// The end of the Vigil of the handle (destroy_vigil).
uint32_t crucible_destroy(CrucibleHandle h) noexcept { return destroy_vigil(h); }

// The release of the producer claim of the Vigil of the handle
// (release_vigil_claim).
uint32_t crucible_release_claim(CrucibleHandle h) noexcept { return release_vigil_claim(h); }

uint64_t crucible_hash_string(const char* s) noexcept {
    if (!s) return 0;
    uint64_t fold = crucible::vessel::kFnvOffset;
    while (*s)
        fold = crucible::vessel::fnv1a_step(fold, static_cast<uint8_t>(*s++));
    return crucible::vessel::schema_hash_of_fold(crucible::SchemaHash{fold}).value().raw();
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"

// The guard word of the entry of a C caller, from the records of its inputs
// that the decode gave and from the scalar slots of the entry.  The thunk
// computes the word, so the guard of an op of the C path never trusts a word
// of the caller that its records do not show.  An op whose count of inputs is
// more than its records gives the word of the records that it has, and the
// trust ladder then refuses the op.
//
// Always inline, as the word is a part of the record of each op of the two entries.
[[nodiscard]] CRUCIBLE_INLINE static crucible::ShapeHash
guard_word_of(crucible::TraceRing::Entry const& entry, ::fixy::View<const crucible::TensorMeta> records,
              crucible::OpDepth depth, crucible::EntryMarks marks, crucible::vessel::ListShape const& lists) noexcept {
    const size_t input_count = ::fixy::min(size_t{entry.num_inputs}, records.size());
    return crucible::vessel::compute_shape_hash(
        records.window(0, input_count).expect("the count of the inputs is at most the count of the records"), entry,
        depth, marks, lists);
}

// Gives the opaque op in the place of an op that a C entry refused.  The caller
// ran the op, so its reads belong to the trace, and the op opens no nest that
// would give the opaque op (VigilRecorder::with_op_nest).  Cold: a refused op is
// rare.
CRUCIBLE_COLD static void give_refused_op(crucible::Vigil& vigil) noexcept {
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    vigil.give_opaque_op(vigil.op_record_stack(fg).depth());
}

// The answer of an entry of a dispatch on the Vigil of a handle: the answer
// that body gives on the live Vigil that the calling thread holds, or the
// action REFUSED with the status of the refusal of the table.  The check of
// the handle comes first, so a result with the status LIVE names a live
// handle.  For an op that body refuses, the Vigil gets the opaque op, so the
// trace never misses an op with no sign.
template <class Body>
[[nodiscard]] static CrucibleDispatchResult on_dispatch_vigil(CrucibleHandle handle, Body&& body) noexcept {
    // The body holds the records of the C caller, so the door is the foreign one.
    return crucible::vessel::vigil_handles.with_foreign_held_vigil(
        crucible::vessel::VigilHandle{handle},
        [&body](crucible::Vigil& vigil) noexcept -> CrucibleDispatchResult {
            const CrucibleDispatchResult result = body(vigil);
            if (result.action == CRUCIBLE_ACTION_REFUSED) [[unlikely]]
                give_refused_op(vigil);
            return result;
        },
        [](crucible::vessel::HandleRefusal refused) noexcept { return refused_dispatch_result(refused); });
}

// The records of a C caller that the entry of its op keeps: the first counts.inputs
// inputs, and the first counts.outputs records after skipped_inputs more inputs.
struct KeptRecords {
    crucible::OpRecordCounts counts{};
    uint32_t skipped_inputs = 0;
};

// The meta of the record of a C caller at a position, or none when the decode
// refuses it.  The door of the records checked the pointer, and the caller gives a
// position below the count of the records.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[fold-reads-records]: the fold reads the records of a C caller past the kept records")
[[nodiscard]] static ::fixy::Option<crucible::TensorMeta> decode_record_at(crucible::vessel::TypedMeta metas,
                                                                           uint32_t position) noexcept {
    return crucible::vessel::decode_ffi_meta(crucible::vessel::metas_from_typed(metas)[position]);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The door of an op with more records than the whole record stack.  They go into
// a run of the Vigil, as the ones of a native path do (crucible/OpRecords.h).  The
// other steps are the ones of dispatch_records.  A refused op leaves its run to
// the opaque op in its place, which ends it (give_refused_op).  Cold: few ops have
// so many tensors.  Linear in the records.
template <class Fill, class GiveTail>
[[nodiscard]] CRUCIBLE_COLD static CrucibleDispatchResult
dispatch_past_the_stack(crucible::Vigil& vigil, Fill const& fill, GiveTail const& give_tail,
                        crucible::vessel::TypedMeta metas_typed, KeptRecords kept, crucible::EntryMarks marks,
                        crucible::vessel::ListShape const& lists) noexcept {
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    const crucible::OpDepth depth = vigil.op_record_stack(fg).depth();
    for (uint32_t position = 0; position < kept.counts.total(); ++position) {
        const bool is_input = position < kept.counts.inputs;
        CRUCIBLE_LET_ELSE(meta, decode_record_at(metas_typed, is_input ? position : position + kept.skipped_inputs),
                          refused_dispatch_result());
        if (vigil.add_wide_record(fg, depth, is_input ? crucible::RecordSide::input : crucible::RecordSide::output,
                                  meta, {}, {})
            != crucible::WideRecords::Added::kept)
            return refused_dispatch_result();
    }
    crucible::TraceRing::Entry built{};
    fill(built);
    if (!crucible::entry_is_well_formed(built)) return refused_dispatch_result();
    crucible::OpRecordStack& record_stack = vigil.op_record_stack(fg);
    built.shape_hash =
        crucible::vessel::compute_shape_hash(record_stack.wide_records().inputs(depth), built, depth, marks, lists);
    give_tail(record_stack);
    return encode_dispatch_result(vigil.dispatch_wide_op(fg, built, crucible::ScopeHash{}, depth));
}

// The trust ladder of the two entries of a dispatch.  Every field of the
// entry comes from a caller this process does not control, so the Entry
// starts at the first tag and reaches the second only by passing the checks.
// An op that a check refuses gives the action REFUSED, so the caller knows
// that the Vigil holds the opaque op in its place (on_dispatch_vigil).
//
// The calling thread holds the Vigil, so it holds the producer role, and the
// mint of the context takes its fast path.  The mint runs before the decode,
// because the decode writes the record slots that the producer thread owns.
//
// The op borrows its records, so the thunk opens a frame of n_metas slots on
// the record stack of the Vigil and decodes the records of the caller into
// it.  The decode and the mint take the one writer of the slots by move, so
// no code writes the records after the mint.  An op with more records than the
// whole stack goes through dispatch_past_the_stack.  A count that does not fit
// the free slots, or a record that the decode refuses, records nothing.
//
// The arm builds the entry in the storage of its seal: fill writes the fields
// of the caller, and the arm writes the guard word from the decoded records.
// The entry is the one named return of the build, so the seal copies no
// entry, and no code writes the entry after the checks.
//
// The op runs no other op through this entry, so it opens no nest.  Its depth
// is the count of the nests that are open when it arrives.
//
// The two entries share the ladder, and each entry gives its own fill.  So the
// frame body of each instance has one caller, and the compiler inlines the
// ladder, the frame door and the body into each entry.  The record of one op
// then makes no call that the inline code of one entry did not make.
//
// give_tail gives the tail of the op to the record stack just before the
// dispatch (give_scalar_tail of entry_slots.h), so a refused op gives no tail.
// lists holds the lengths of the list arguments, which the guard word folds.
// kept_of gives the KeptRecords, which only an op with no frame needs.
template <class Fill, class GiveTail, class KeptOf>
[[nodiscard]] CRUCIBLE_INLINE static CrucibleDispatchResult
dispatch_records(crucible::Vigil& vigil, Fill const& fill, GiveTail const& give_tail,
                 crucible::vessel::TypedMeta metas_typed, uint32_t count, KeptOf const& kept_of,
                 crucible::vessel::ListShape const& lists) noexcept {
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    crucible::OpRecordStack& record_stack = vigil.op_record_stack(fg);
    const crucible::OpDepth depth = record_stack.depth();
    // The marks of the front end go to the first op that reaches the Vigil
    // after them, as on the other two record paths.  An op of an iteration that
    // the recording leaves out gets no entry, and its caller runs it as each
    // recorded op.
    CRUCIBLE_LET_ELSE(op_entry_marks, vigil.take_entry_marks(fg),
                      encode_dispatch_result(crucible::DispatchResult::record()));
    // The answer for an op that gets no frame.
    bool has_frame = true;
    const auto refuse_frame = [&has_frame] [[gnu::always_inline]] () noexcept {
        has_frame = false;
        return refused_dispatch_result();
    };
    // The arm dispatches to the Vigil, which the store check of a frame door
    // refuses as a capture, so the frame is a foreign frame of the C entry.
    const auto dispatch_in_frame = [&] [[gnu::always_inline]] () noexcept {
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[frame-entry-lends]: the frame of a C entry lends its slots to the decode and the dispatch")
        return record_stack.with_foreign_frame(
            ::foundation::core::WindowCount{count},
            [&] [[gnu::always_inline]] (auto slots) noexcept {
                return crucible::vessel::decode_ffi_records(metas_typed, std::move(slots))
                    .match(
                        [&] [[gnu::always_inline]] (auto records) noexcept {
                            const crucible::TraceRing::SealedEntry sealed{
                                ::fixy::build_sealed, [&]() noexcept {
                                    crucible::TraceRing::Entry built{};
                                    fill(built);
                                    built.shape_hash =
                                        guard_word_of(built, records.view(), depth, op_entry_marks, lists);
                                    return built;
                                }};
                            return crucible::vessel::validate_ffi_op(crucible::mint_ffi_entry(sealed),
                                                                     std::move(records))
                                .match(
                                    [&] [[gnu::always_inline]] (crucible::ValidatedOp op) noexcept {
                                        give_tail(record_stack);
                                        return encode_dispatch_result(vigil.dispatch_op_pure(
                                            fg, op, crucible::ScopeHash{}, crucible::CallsiteHash{}, depth));
                                    },
                                    [] noexcept { return refused_dispatch_result(); });
                        },
                        [] noexcept { return refused_dispatch_result(); });
            },
            refuse_frame);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    };
    const CrucibleDispatchResult result = dispatch_in_frame();
    // An op with more records than the stack has slots.  Its counts must name the
    // records of the caller, so no read passes their array.  Only the arm with no
    // frame comes here, so a usual op keeps nothing alive for this call.
    if (!has_frame) [[unlikely]] {
        const KeptRecords kept = kept_of();
        if (count > crucible::kStackRecords && count == kept.counts.total())
            return dispatch_past_the_stack(vigil, fill, give_tail, metas_typed, kept, op_entry_marks, lists);
    }
    return result;
}

// The scalars of a caller of crucible_dispatch_op_ex, folded as the native
// recording paths fold them (ScalarArgs<true> of entry_slots.h).  So the
// three paths write one entry for one op: the first five scalars stay inline,
// the scalars past them fold into the overflow digest, and the data scalars
// past them go into the tail of the op.  The door of the
// arrays checked each pointer, so each array holds count elements.  The fold
// pushes into the scalars of the caller, so the scalars and their tail are
// never copied.  A tag that names no ScalarType2, or a role that names no
// ScalarRole, gives false, and the caller then refuses the op.  O(count).
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[fold-reads-three]: the fold reads the three scalar arrays of a C caller")
[[nodiscard]] static bool fold_ffi_scalars(crucible::vessel::TypedArray<const int64_t> values,
                                           crucible::vessel::TypedArray<const uint8_t> tags,
                                           crucible::vessel::TypedArray<const uint8_t> roles, uint16_t count,
                                           crucible::vessel::ScalarArgs<true>& scalars) noexcept {
    const ::fixy::View<const int64_t> value_view =
        ::fixy::mint_foreign_view(values.value(), ::fixy::ElementCount{count});
    const ::fixy::View<const uint8_t> tag_view = ::fixy::mint_foreign_view(tags.value(), ::fixy::ElementCount{count});
    const ::fixy::View<const uint8_t> role_view = ::fixy::mint_foreign_view(roles.value(), ::fixy::ElementCount{count});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    std::size_t position = 0;
    for (const int64_t value : value_view) {
        CRUCIBLE_LET_ELSE(
            tag,
            ::fixy::enum_from<crucible::ScalarType2>(*tag_view.get(position).expect("the tags hold count elements")),
            false);
        CRUCIBLE_LET_ELSE(
            role,
            ::fixy::enum_from<crucible::ScalarRole>(*role_view.get(position).expect("the roles hold count elements")),
            false);
        scalars.push(value, tag, role);
        ++position;
    }
    return true;
}

// The lengths of the list arguments of a caller of crucible_dispatch_op_ex,
// folded as the native recording paths fold them (ListShape of
// entry_slots.h).  The door of the array checked the pointer, so the array
// holds count lengths.  O(count).
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[fold-reads-lists]: the fold reads the list lengths of a C caller")
static void fold_ffi_lists(crucible::vessel::TypedArray<const uint64_t> lengths, uint8_t count,
                           crucible::vessel::ListShape& lists) noexcept {
    const ::fixy::View<const uint64_t> length_view =
        ::fixy::mint_foreign_view(lengths.value(), ::fixy::ElementCount{count});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    for (const uint64_t length : length_view)
        lists.fold(length);
}

// The tensors of a caller of crucible_dispatch_op_ex past the ports of an op,
// which get no record, as on the native recording paths.  No value when the
// decode refuses such an input.  The counts of the caller add up to its records.
// Cold: no operator of PyTorch has so many tensors in a usual program.
// O(num_inputs + num_outputs).
[[nodiscard]] CRUCIBLE_COLD static ::fixy::Option<crucible::vessel::TensorOverflow>
fold_ffi_overflow(crucible::vessel::TypedMeta metas, uint16_t num_inputs, uint16_t num_outputs) noexcept {
    crucible::vessel::RecordSeats<0, true> seats{};
    for (uint32_t position = crucible::kMaxOpInputs; position < num_inputs; ++position) {
        CRUCIBLE_LET_ELSE(meta, decode_record_at(metas, position), ::fixy::none);
        seats.leave_out(crucible::RecordSide::input, meta);
    }
    for (uint32_t position = crucible::kMaxOpOutputs; position < num_outputs; ++position)
        seats.leave_out(crucible::RecordSide::output, crucible::TensorMeta{});
    return ::fixy::Option<crucible::vessel::TensorOverflow>::some(seats.overflow());
}

namespace {

// The three figures of the active region in the status of a Vigil, each 0
// when the Vigil has no active region.  The pool is 0 for a region with no
// plan.
struct ActiveRegionFigures {
    uint32_t num_ops = 0;
    uint32_t pad = 0;
    uint64_t content_hash = 0;
    uint64_t pool_bytes = 0;
};

// The CRUCIBLE_FORWARD_* value of the last forward with an exit.
[[nodiscard]] uint8_t last_forward_of(crucible::Vigil const& vigil) noexcept {
    if (vigil.has_too_long_forward()) return CRUCIBLE_FORWARD_TOO_LONG;
    if (vigil.has_forward_with_refused_ops()) return CRUCIBLE_FORWARD_REFUSED_OPS;
    if (vigil.has_forward_past_the_log()) return CRUCIBLE_FORWARD_PAST_LOG;
    return CRUCIBLE_FORWARD_WHOLE;
}

// The status of a Vigil (crucible_read_status).  Each field comes from the
// getter of the Vigil that its owner states, with the acquire load of that
// getter (CrucibleStatus of vessel_api.h).  The active region is read once,
// under the producer context of the claim of the calling thread.  .peek()
// unwraps each Stale bound of a ring to its word.
[[nodiscard]] CrucibleStatus status_of(crucible::Vigil& vigil, crucible::vessel::VigilHandle handle) noexcept {
    CrucibleStatus status{};
    status.is_compiled = vigil.is_compiled() ? uint8_t{1} : uint8_t{0};
    status.last_forward = last_forward_of(vigil);
    status.compiled_iterations = vigil.compiled_iterations();
    status.diverged_count = vigil.diverged_count();
    status.bg_iterations = vigil.bg_iterations_completed();
    using Source = crucible::IterationDetector::BoundarySource;
    status.periodicity_boundaries = vigil.bg_boundaries_from(Source::periodicity);
    status.forward_mark_boundaries = vigil.bg_boundaries_from(Source::forward_mark);
    status.step_mark_boundaries = vigil.bg_boundaries_from(Source::iteration_mark);
    status.replay_cursor = vigil.replay_cursor(vigil.mint_producer_context());
    status.ring_size = vigil.ring_size().peek();
    status.metalog_size = vigil.meta_log_size().peek();
    status.ring_drops = vigil.ring_drops();
    const crucible::Vigil::MetaLogFigures log_figures = vigil.meta_log_figures();
    status.metalog_capacity = log_figures.capacity;
    status.metalog_refused_ops = log_figures.refused_ops;
    status.metalog_refused_records = log_figures.refused_records;
    status.metalog_refused_tails = log_figures.refused_tails;
    status.metalog_late_segments = log_figures.late_segments;
    status.metalog_populate_refusals = log_figures.populate_refusals;
    status.lost_forwards = ::fixy::saturating_narrow<uint32_t>(vigil.lost_forwards());
    const crucible::RecordPauses::Figures pauses = vigil.record_pauses();
    status.recording_pauses = pauses.count;
    status.recording_pause_ns = pauses.total.raw();
    status.longest_pause_ns = pauses.longest.raw();
    status.limited_pauses = pauses.limited;
    status.iterations_left_out = pauses.left_out;
    status.iterations_past_log = vigil.iterations_past_the_log();
    // The table of the handles counts these ops, because no foreign thread reaches the Vigil.
    status.foreign_ops = ::fixy::saturating_narrow<uint32_t>(crucible::vessel::vigil_handles.foreign_ops(handle));
    const ActiveRegionFigures region_figures =
        vigil
            .with_active_region(vigil.mint_producer_context(),
                                [](crucible::RegionNode const& region) noexcept {
                                    ActiveRegionFigures figures{.num_ops = region.num_ops(),
                                                                .content_hash = region.content_hash.raw()};
                                    for (const crucible::DagRef<crucible::MemoryPlan const> plan : region.plan) {
                                        figures.pool_bytes = plan->pool_bytes;
                                    }
                                    return figures;
                                })
            .value_or(ActiveRegionFigures{});
    status.active_num_ops = region_figures.num_ops;
    status.active_content_hash = region_figures.content_hash;
    status.active_pool_bytes = region_figures.pool_bytes;
    return status;
}

// The eager word on the Vigil, and a CRUCIBLE_HANDLE_* status.  The context
// of the producer claim gates the change of the word, as it gates a
// dispatch.  A word that crucible_create refuses changes nothing.
[[nodiscard]] uint32_t observe_eager_word(crucible::Vigil& vigil, uint32_t bits) noexcept {
    CRUCIBLE_LET_ELSE(eager, crucible::decode_eager_word(bits), CRUCIBLE_HANDLE_REFUSED);
    vigil.observe_eager_numerics(vigil.mint_producer_context(), eager);
    return CRUCIBLE_HANDLE_LIVE;
}

// The result of an export before its write: the flush through the init
// context of the caller, then the counts of the getters of
// crucible_read_status.  A flush that did not complete leaves the region
// unsure, and is_flushed then tells the export to write nothing.
[[nodiscard]] CrucibleExportResult flushed_export_of(crucible::Vigil& vigil, ::fixy::InitLoadCtx const& io) noexcept {
    CrucibleExportResult result{.is_written = 0, .is_flushed = 0, .num_ops = 0, .bg_iterations = 0};
    result.is_flushed = vigil.flush(io).is_ok() ? 1U : 0U;
    result.bg_iterations = vigil.bg_iterations_completed();
    result.num_ops = vigil
                         .with_active_region(
                             vigil.mint_producer_context(),
                             [](crucible::RegionNode const& region) noexcept -> uint32_t { return region.num_ops(); })
                         .value_or(uint32_t{0});
    return result;
}

}  // namespace

extern "C" {

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[crucible-dispatch-op]: a C entry takes and gives the raw pointers of the C caller")
CrucibleDispatchResult crucible_dispatch_op(CrucibleHandle handle, uint64_t schema_hash, uint16_t num_inputs,
                                            uint16_t num_outputs, const CrucibleMeta* metas,
                                            uint32_t n_metas) noexcept {
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return on_dispatch_vigil(handle, [&](crucible::Vigil& vigil) noexcept {
        // The pointer and the count of the records come from the caller.  A
        // count above 0 with a null pointer, or with a pointer that does not
        // have the alignment of a CrucibleMeta, gives the action REFUSED in
        // each build (as_meta_typed).  A count of 0 reads no record.
        CRUCIBLE_LET_ELSE(checked_metas, crucible::vessel::as_meta_typed(metas, n_metas), refused_dispatch_result());
        // C→C++ boundary: the raw uint64_t becomes a strong hash type.  The
        // ladder writes the guard word from the decoded records.
        return dispatch_records(
            vigil,
            [&](crucible::TraceRing::Entry& entry) noexcept {
                entry.schema_hash = crucible::SchemaHash{schema_hash};
                entry.num_inputs = num_inputs;
                entry.num_outputs = num_outputs;
            },
            [](crucible::OpRecordStack&) noexcept {}, checked_metas, n_metas,
            [&]() noexcept { return KeptRecords{.counts = {.inputs = num_inputs, .outputs = num_outputs}}; },
            crucible::vessel::ListShape{});
    });
}

// The dispatch of the fields of one argument block (crucible_dispatch_op_ex).
// It stays out of line, so the entry that reads the block stays small, and
// GCC inlines the same doors into this body as into an entry of its own.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[fields-argument-block]: the fields of an argument block hold the raw pointers of the C caller")
CRUCIBLE_NOINLINE static CrucibleDispatchResult
dispatch_block_fields(CrucibleHandle handle, uint64_t schema_hash, uint16_t num_inputs, uint16_t num_outputs,
                      const CrucibleMeta* metas, uint32_t n_metas, const int64_t* scalar_values,
                      const uint8_t* scalar_tags, const uint8_t* scalar_roles, uint16_t num_scalars, uint8_t op_flags,
                      const uint64_t* list_lengths, uint8_t n_lists) noexcept {
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return on_dispatch_vigil(handle, [&](crucible::Vigil& vigil) noexcept -> CrucibleDispatchResult {
        // The counts and the flags come from the caller, so a count past the
        // bound, counts that do not add up to the records, or a flag that the
        // caller does not give, gives the action REFUSED before a read of an
        // array.
        if (num_scalars > uint16_t{CRUCIBLE_MAX_FFI_SCALARS}) return refused_dispatch_result();
        if (uint32_t{num_inputs} + uint32_t{num_outputs} != n_metas) return refused_dispatch_result();
        // The caller gives the five fields of the front end, and the tag of
        // slot 4 is the entry's own (OpFlags::from_caller_byte).
        CRUCIBLE_LET_ELSE(flags, crucible::OpFlags::from_caller_byte(op_flags).ok(), refused_dispatch_result());
        // The four arrays of the caller, tested as in crucible_dispatch_op.  A
        // count above 0 with a null pointer, or with a pointer that does not
        // have the alignment of its element, gives the action REFUSED.  A
        // count of 0 reads no element.
        CRUCIBLE_LET_ELSE(checked_values, crucible::vessel::as_array_typed(scalar_values, num_scalars),
                          refused_dispatch_result());
        CRUCIBLE_LET_ELSE(checked_tags, crucible::vessel::as_array_typed(scalar_tags, num_scalars),
                          refused_dispatch_result());
        CRUCIBLE_LET_ELSE(checked_roles, crucible::vessel::as_array_typed(scalar_roles, num_scalars),
                          refused_dispatch_result());
        crucible::vessel::ScalarArgs<true> scalars{};
        if (!fold_ffi_scalars(checked_values, checked_tags, checked_roles, num_scalars, scalars))
            return refused_dispatch_result();
        // The lengths of the list arguments, folded as the native paths fold
        // them.  A count past the bound gives the action REFUSED.
        if (n_lists > uint8_t{CRUCIBLE_MAX_FFI_LISTS}) return refused_dispatch_result();
        CRUCIBLE_LET_ELSE(checked_lengths, crucible::vessel::as_array_typed(list_lengths, n_lists),
                          refused_dispatch_result());
        fold_ffi_lists(checked_lengths, n_lists, scalars.lists);
        CRUCIBLE_LET_ELSE(metas_typed, crucible::vessel::as_meta_typed(metas, n_metas), refused_dispatch_result());

        // The entry keeps the records of the native paths (extract_inputs and
        // extract_outputs of crucible_fallback.cpp).
        const crucible::OpRecordCounts kept{.inputs = ::fixy::min(num_inputs, crucible::kMaxOpInputs),
                                            .outputs = ::fixy::min(num_outputs, crucible::kMaxOpOutputs)};
        crucible::vessel::TensorOverflow overflow{};
        if (kept.total() != n_metas) [[unlikely]] {
            CRUCIBLE_LET_ELSE(past_the_ports, fold_ffi_overflow(metas_typed, num_inputs, num_outputs),
                              refused_dispatch_result());
            overflow = past_the_ports;
        }

        // The trust ladder of crucible_dispatch_op (dispatch_records).  The
        // fill holds the small values by value.
        return dispatch_records(
            vigil,
            [&, flags, kept](crucible::TraceRing::Entry& entry) noexcept {
                // C→C++ boundary: the raw uint64_t becomes a strong hash type.
                // The ladder writes the guard word from the decoded records
                // and the scalar slots.
                entry.schema_hash = crucible::SchemaHash{schema_hash};
                entry.num_inputs = kept.inputs;
                entry.num_outputs = kept.outputs;
                // The flags come before the scalar slots, because the tag of
                // slot 4 is in op_flags.
                entry.op_flags = flags;
                crucible::vessel::write_scalar_slots(entry, scalars, overflow);
            },
            [&scalars, &overflow](crucible::OpRecordStack& stack) noexcept {
                if (crucible::vessel::gives_tail(scalars, overflow)) [[unlikely]]
                    crucible::vessel::give_scalar_tail(stack, scalars, overflow);
            },
            metas_typed, kept.total(),
            [&]() noexcept {
                return KeptRecords{.counts = kept, .skipped_inputs = uint32_t{num_inputs} - kept.inputs};
            },
            scalars.lists);
    });
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[crucible-dispatch-op-ex]: a C entry takes and gives the raw pointers of the C caller")
CrucibleDispatchResult crucible_dispatch_op_ex(const CrucibleDispatchArgs* args) noexcept {
    // The entry reads each field of the block one time, so a field that the
    // caller writes during the call changes nothing that the entry reads.
    CRUCIBLE_LET_ELSE(checked_args, crucible::vessel::as_array_typed(args, 1), refused_block_result());
    const CrucibleDispatchArgs& block = *checked_args.value();
    const bool has_pad = block.pad1 != 0;
    if (has_pad) return refused_block_result();
    return dispatch_block_fields(block.handle, block.schema_hash, block.num_inputs, block.num_outputs, block.metas,
                                 block.n_metas, block.scalar_values, block.scalar_tags, block.scalar_roles,
                                 block.num_scalars, block.op_flags, block.list_lengths, block.n_lists);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The position of the C caller is a number, and a position past the
// arguments of a schema is no structural scalar.
int crucible_is_structural_scalar(uint64_t schema_hash, uint32_t position) noexcept {
    for (const crucible::vessel::ArgumentPosition at : crucible::vessel::argument_position_at(position)) {
        return crucible::vessel::is_structural_scalar(crucible::SchemaHash{schema_hash}, at) ? 1 : 0;
    }
    return 0;
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[crucible-flush]: a C entry takes and gives the raw pointers of the C caller")

// The flush waits on a thread of the caller, outside the hot path, and it
// parks in the kernel after its spin.  The door of the init context gives the
// Block and the Nondet of the wait.  1 when the background processed each op
// that the ring held, and 0 for each refusal of the flush (FlushRefusal).
uint32_t crucible_flush(CrucibleHandle h, uint32_t* out) noexcept {
    return answer(h, out, [](crucible::Vigil& vigil) noexcept -> uint32_t {
        const ::fixy::InitLoadCtx waiter{::foundation::effects::host::InitOwner::mint_init_context()};
        return vigil.flush(waiter).is_ok() ? 1U : 0U;
    });
}

// The status of the Vigil of the handle (status_of).
uint32_t crucible_read_status(CrucibleHandle h, CrucibleStatus* out) noexcept {
    return answer(h, out, [h](crucible::Vigil& vigil) noexcept -> CrucibleStatus {
        return status_of(vigil, crucible::vessel::VigilHandle{h});
    });
}

// The memory policy of the calling thread for the Vigil of the handle (memory_policy_word_of).
uint32_t crucible_read_memory_policy(CrucibleHandle h, uint32_t* out) noexcept {
    return answer(h, out, [h](crucible::Vigil&) noexcept -> uint32_t { return memory_policy_word_of(h); });
}

// The eager word on the Vigil of the handle (observe_eager_word).
uint32_t crucible_observe_eager_numerics(CrucibleHandle h, uint32_t eager_numerics) noexcept {
    return crucible::vessel::vigil_handles.with_held_vigil(
        crucible::vessel::VigilHandle{h},
        [eager_numerics](crucible::Vigil& vigil) noexcept -> uint32_t {
            return observe_eager_word(vigil, eager_numerics);
        },
        crucible::vessel::answer_refusal);
}

// The read of position 0 of the outputs gives the mode of the replay: a Vigil
// that records gives NOT_REPLAYING, a call before the first match gives
// REFUSED, and a host with no room for the pool gives NO_MEMORY, each with no
// write.  That read also takes the block of the pool, so no later read of the
// call can lack it.  An op with no output reads NoPosition there,
// which is a count of 0.  Only the thread that holds the Vigil changes its
// mode, and that thread runs this entry, so the mode stays the same for the
// walk.  The C caller knows the device of its own tensor.  Linear in the
// positions of the op.
uint32_t crucible_op_addresses(CrucibleHandle h, CrucibleOpAddresses* io) noexcept {
    CRUCIBLE_LET_ELSE(checked_io, crucible::vessel::as_array_typed(io, 1), CRUCIBLE_HANDLE_REFUSED);
    CrucibleOpAddresses& block = *checked_io.value();
    CRUCIBLE_LET_ELSE(checked_inputs, crucible::vessel::as_array_typed(block.inputs, block.input_capacity),
                      CRUCIBLE_HANDLE_REFUSED);
    CRUCIBLE_LET_ELSE(checked_outputs, crucible::vessel::as_array_typed(block.outputs, block.output_capacity),
                      CRUCIBLE_HANDLE_REFUSED);
    void** const inputs = checked_inputs.value();
    void** const outputs = checked_outputs.value();
    // The body writes the addresses of the pool into the arrays of the caller, which is the work of this entry.
    return crucible::vessel::vigil_handles.with_foreign_held_vigil(
        crucible::vessel::VigilHandle{h},
        [&block, inputs, outputs](crucible::Vigil& vigil) noexcept -> uint32_t {
            const uint32_t mode =
                vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::OutputPosition{0})
                    .match([](::fixy::Option<::fixy::RunAddress>) noexcept { return uint32_t{CRUCIBLE_HANDLE_LIVE}; },
                           [](crucible::AddressRefusal refusal) noexcept {
                               return refusal == crucible::AddressRefusal::NoPosition ? uint32_t{CRUCIBLE_HANDLE_LIVE}
                                                                                      : status_of_refusal(refusal);
                           });
            if (mode != CRUCIBLE_HANDLE_LIVE) return mode;
            block.num_inputs = write_side_addresses<crucible::SlotSide::input>(vigil, inputs, block.input_capacity);
            block.num_outputs = write_side_addresses<crucible::SlotSide::output>(vigil, outputs, block.output_capacity);
            return CRUCIBLE_HANDLE_LIVE;
        },
        crucible::vessel::answer_refusal);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The most characters of a schema name that crucible_register_schema_name
// reads before the zero of the name: SCHEMA_NAME_MAX, the bound of
// sanitize_schema_name.
constexpr ::fixy::ElementCount kSchemaNameCharacters{crucible::SCHEMA_NAME_MAX};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[crucible-register-schema-name]: a C entry takes and gives the raw pointers of the C caller")
uint32_t crucible_register_schema_name(CrucibleHandle h, uint64_t schema_hash, const char* name,
                                       uint32_t* out) noexcept {
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

    // The C caller gives a C text with no count.  The door of a foreign C
    // text (mint_foreign_c_text of foundation/core/Region.h) reads at most
    // kSchemaNameCharacters characters of the name and then one more, so a
    // text with no zero from a malformed caller cannot lead the read into
    // foreign memory.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[caller-name-pointer]: the C caller gives the name as a C text with no count")
    ::fixy::ForeignCText read = ::fixy::mint_foreign_c_text(name, kSchemaNameCharacters);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

    // A null name and a name past the bound are refused here, with the code
    // that the sanitizer gives a name past the bound.
    // register_schema_name_typed gives each other name to the door of an
    // outside name (register_outside_schema_name of vessel_api_typed.h),
    // which runs sanitize_schema_name, the sanitizer of the boundary.  It
    // refuses the zero hash and the empty name.  A sealed global table sends
    // the name to the late table, so no seal drops it.
    const auto refused = [](crucible::Vigil&) noexcept -> uint32_t { return CRUCIBLE_SCHEMA_NAME_REFUSED; };
    CRUCIBLE_LET_ELSE(found, std::move(read), answer(h, out, refused));
    CRUCIBLE_LET_ELSE(characters, std::move(found), answer(h, out, refused));
    const auto name_text = ::fixy::mint_tagged<::fixy::tags::source::ABIBoundary>(characters);

    // The tables take names only from the thread that holds this Vigil.  A
    // different name of a held hash comes back as a collision, and the table
    // keeps its first name.  A different name of the hash of an operator of the generated
    // table comes back as a collision too, and the tables stay as they were.
    // A new hash in a full table comes back as full, and the table keeps each
    // name that it holds.
    return answer(h, out, [schema_hash, &name_text](crucible::Vigil& vigil) noexcept -> uint32_t {
        return static_cast<uint32_t>(crucible::vessel::register_schema_name_typed(vigil, schema_hash, name_text));
    });
}

// The plan of a schema takes its hash from crucible_hash_string and its
// registration from crucible_register_schema_name, so it holds the rules of
// each.  Its structural positions come from one walk of the rows of the list
// (structural_positions_of), with the answer of crucible_is_structural_scalar
// at each position.  The entry writes the block only after the registration
// gives LIVE.  Linear in the length of the name and in the rows of the list.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[crucible-plan-schema]: a C entry takes and gives the raw pointers of the C caller")
uint32_t crucible_plan_schema(CrucibleHandle h, CrucibleSchemaPlan* io) noexcept {
    CRUCIBLE_LET_ELSE(checked_io, crucible::vessel::as_array_typed(io, 1), CRUCIBLE_HANDLE_REFUSED);
    CrucibleSchemaPlan& plan = *checked_io.value();
    if (plan.name == nullptr) return CRUCIBLE_HANDLE_REFUSED;
    const uint64_t schema_hash = crucible_hash_string(plan.name);
    uint32_t name_result = 0;
    const uint32_t status = crucible_register_schema_name(h, schema_hash, plan.name, &name_result);
    if (status != CRUCIBLE_HANDLE_LIVE) return status;
    plan.schema_hash = schema_hash;
    plan.structural_positions = crucible::vessel::structural_positions_of(crucible::SchemaHash{schema_hash});
    plan.name_result = name_result;
    return CRUCIBLE_HANDLE_LIVE;
}

const char* crucible_schema_name(uint64_t schema_hash) noexcept {
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    // crucible::schema_name reads through both tables.  A caller cannot tell
    // which one accepted the registration, and should not have to.  An
    // unknown hash gives NULL.
    for (const crucible::InternedSchemaName& name : crucible::schema_name(crucible::SchemaHash{schema_hash})) {
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[ctypes-reads-name-text-up-zero]: ctypes reads the name as a C text up to its zero")
        return ::foundation::core::foreign_c_str(name.value());
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }
    return nullptr;
}

// The image of the trace of a region (the body follows export_trace_of).
[[nodiscard]] static ::fixy::Option<::fixy::HeapArray<std::byte>>
trace_image_of(crucible::RegionNode const& region, ::foundation::effects::Alloc alloc) noexcept;

// Reports why the export finds no root of its set that takes the write of the
// directory of its trace.
CRUCIBLE_COLD static void report_export_refusal(::foundation::os::RootRefusal refusal) noexcept {
    if (refusal == ::foundation::os::RootRefusal::outside_every_root) {
        ::fixy::report(::fixy::Sink::Err,
                       "crucible_export_crtrace: the directory of the trace is beneath no root of the export, so the "
                       "export writes nothing.  Name a directory that holds it in CRUCIBLE_VESSEL_ROOT, or write the "
                       "trace beneath the temporary directory of the host.\n");
        return;
    }
    ::fixy::report(::fixy::Sink::Err,
                   "crucible_export_crtrace: the root of the directory of the trace does not take the write "
                   "(error {}), so the export writes nothing.\n",
                   ::foundation::os::error_number(::foundation::os::error_of(refusal)));
}

// The bound of a path of the C caller of the export, in characters before its
// zero: PATH_MAX of Linux.
constexpr ::fixy::ElementCount kExportPathCharacters{4096};

// The export of crucible_export_crtrace on the Vigil that the calling thread
// holds, after the flush of the entry: 1 when it wrote the file, and 0 when it
// wrote nothing.  vessel_root is the directory that the caller names as the
// vessel root, the value of CRUCIBLE_VESSEL_ROOT on the Python side, or null
// for no vessel root.  The C entry gives the init context of the file.
//
// The door of a foreign C text (mint_foreign_c_text of
// foundation/core/Region.h) reads each text of the caller with a bound of
// kExportPathCharacters characters, PATH_MAX of Linux, and then the zero.  So
// a text whose caller left out the zero reads no foreign byte past the bound.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[export-trace]: a C entry takes and gives the raw pointers of the C caller")
[[nodiscard]] static uint32_t export_trace_of(crucible::Vigil& held, const char* path, const char* vessel_root,
                                              const ::fixy::InitLoadCtx& io) noexcept {
    auto [path_read, root_read] = ::fixy::Record{::fixy::mint_foreign_c_text(path, kExportPathCharacters),
                                                 ::fixy::mint_foreign_c_text(vessel_root, kExportPathCharacters)};
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

    // A null path, and a path or a vessel root past the bound, give 0.  A
    // null vessel root, and an empty one, name no vessel root.
    CRUCIBLE_LET_ELSE(path_found, std::move(path_read), 0);
    CRUCIBLE_LET_ELSE(path_characters, std::move(path_found), 0);
    const auto path_text = ::fixy::mint_tagged<::fixy::tags::source::External>(path_characters);
    CRUCIBLE_LET_ELSE(root_found, std::move(root_read), 0);

    // The root plan of the export holds the vessel root when the caller names
    // one, beside the host roots of each set.  A vessel root that is no
    // absolute path with no ".." part, or that does not fit a root, gives 0.
    ::fixy::fs::RootPlan plan{};
    const bool is_planned = root_found.match(
        [&plan](::fixy::ForeignText const& root_characters) noexcept {
            if (root_characters.characters().size() == 0) return true;
            return ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(root_characters))
                .map_err([](::fixy::PathTraversalError) noexcept { return ::foundation::os::Errno::einval; })
                .and_then([&plan](::fixy::AbsolutePath root) noexcept {
                    return plan.add<::fixy::fs::durable_directory_rights>(root);
                })
                .is_ok();
        },
        [] noexcept { return true; });
    if (!is_planned) {
        ::fixy::report(::fixy::Sink::Err,
                       "crucible_export_crtrace: CRUCIBLE_VESSEL_ROOT names no absolute path with no \"..\" part "
                       "that fits a root, so the export writes nothing.\n");
        return 0;
    }

    // The path checks of the base refuse a ".." part and a relative path, as
    // each other open of a path that a caller gives.  The Python side makes a
    // relative path of a user absolute before it calls this entry.
    using Sanitized = ::fixy::fs::FinalPath;
    const ::fixy::Option<Sanitized> sanitized =
        ::fixy::sanitize_absolute_path(path_text)
            .map_err([](::fixy::PathTraversalError) noexcept { return ::foundation::os::Errno::einval; })
            .and_then([](::fixy::AbsolutePath checked) noexcept { return ::fixy::fs::split_final_path(checked); })
            .ok();
    if (sanitized.is_none()) return 0;
    const auto vigil = ::fixy::to(held);

    // The image of the trace of the active region, built in the body that
    // lends the region, so no link of the region outlives its lease.
    using Image = ::fixy::Option<::fixy::HeapArray<std::byte>>;
    CRUCIBLE_LET_ELSE(written,
                      vigil
                          ->with_active_region(vigil->mint_producer_context(),
                                               [alloc = io.cap().alloc](crucible::RegionNode const& region) noexcept {
                                                   return trace_image_of(region, alloc);
                                               })
                          .match([](Image built) noexcept { return built; }, [] noexcept { return Image{}; }),
                      0);

    // The export mints its set at each call: the host roots, and the vessel
    // root when the caller names one.  It locates the directory part beneath
    // a root of the set, opens it beneath the number of that root, writes a
    // temporary file beside the target, syncs it, renames it onto the target
    // and syncs the directory (the durable replace of fixy/os/Fs.h).  The
    // commit links a file with no name beneath the proc root of the set when
    // the kernel refuses its descriptor.  So a crash or a full disk leaves
    // the old trace whole, and each error of a step gives 0.  A directory
    // beneath no root gives a report that names CRUCIBLE_VESSEL_ROOT.
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_root_set(io, plan);
    const ::fixy::View<std::byte const> file_image = written.view();
    using Durable = ::fixy::fs::RootedPath<::fixy::fs::durable_directory_rights>;
    const bool is_written = sanitized.match(
        [&io, &roots, file_image](const Sanitized& checked) noexcept {
            return ::fixy::fs::locate<::fixy::fs::durable_directory_rights>(roots.ref(), checked.parent)
                .match(
                    [&io, &roots, &checked, file_image](Durable rooted) noexcept {
                        return ::fixy::fs::open_directory_at(io, rooted)
                            .and_then(
                                [&io, &roots, &checked, file_image](::fixy::fs::DurableDirectory directory) noexcept
                                    -> ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> {
                                    CRUCIBLE_TRY(proc, ::fixy::fs::open_proc_root(io, roots.ref()));
                                    return ::fixy::fs::replace_file_at<::fixy::fs::atomicity::Rename>(
                                        io, proc.ref(), directory.ref(), checked.name.c_text(), file_image);
                                })
                            .is_ok();
                    },
                    [](::foundation::os::RootRefusal refusal) noexcept {
                        report_export_refusal(refusal);
                        return false;
                    });
        },
        [] noexcept { return false; });
    return is_written ? 1U : 0U;
}

// The image of the trace of a region in the file format of crucible_export_crtrace,
// or none for a region with no op or a name that the loader refuses.  The buffer
// of the image takes the allocation of the caller.
[[nodiscard]] static ::fixy::Option<::fixy::HeapArray<std::byte>>
trace_image_of(crucible::RegionNode const& region, ::foundation::effects::Alloc alloc) noexcept {
    if (region.num_ops() == 0) return ::fixy::none;
    const uint32_t num_ops = region.num_ops();

    // Count total tensor metas across all ops.
    uint32_t total_metas = 0;
    for (const crucible::TraceEntry& te : region.ops.view()) {
        total_metas += static_cast<uint32_t>(te.num_inputs() + te.num_outputs());
    }

    // Schema name table: the union of the two tables described above.
    // A hash registered before the seal and again after it appears in
    // both, so the late table's copy is skipped -- the reader keys by
    // hash and a second record for one hash is a malformed trace.
    const auto& table = crucible::global_schema_table;
    const auto& late = crucible::late_schema_table;
    const auto is_in_global = [&table](crucible::SchemaHash hash) noexcept { return table.lookup(hash).is_some(); };

    // Each name of the tables passed the validator of the loader, or the
    // consteval check of an internal name, on its own hash.  So the export
    // writes no file that the loader refuses.  A test build checks each name
    // again before the first byte (kChecksExportedNames), and a refused name
    // makes the export write nothing.
    if (kChecksExportedNames) {
        for (const crucible::SchemaEntry& entry : table.entries()) {
            if (!is_exportable_name(entry.hash, table.name_of(entry))) return ::fixy::none;
        }
        for (const crucible::SchemaEntry& entry : late.entries()) {
            if (!is_in_global(entry.hash) && !is_exportable_name(entry.hash, late.name_of(entry))) return ::fixy::none;
        }
    }

    // The count is written before the records, so it has to be the
    // post-dedup count, not the sum of the two sizes.  The size pass counts
    // each byte of the file, so one buffer holds the file.
    constexpr size_t kNameHead = sizeof(uint64_t) + sizeof(uint16_t);
    uint32_t num_names = table.count();
    size_t name_bytes = 0;
    for (const crucible::SchemaEntry& entry : table.entries())
        name_bytes += kNameHead + table.name_of(entry).value().size();
    for (const crucible::SchemaEntry& entry : late.entries()) {
        if (is_in_global(entry.hash)) continue;
        num_names++;
        name_bytes += kNameHead + late.name_of(entry).value().size();
    }
    // The tails of the ops, one record for each op with a tail.
    uint32_t num_tails = 0;
    for (const crucible::TraceEntry& te : region.ops.view()) {
        if (te.num_tail_scalars() != 0) ++num_tails;
    }
    // The counts come from the trace, so the size of the image takes the
    // checked forms.  A size that does not fit gives no image, and the export
    // writes no file (is_written 0).  No trace reaches that arm: the three
    // counts are uint32_t and each record is at most TRACE_META_BYTES, so the
    // records stay below 2^42 bytes, and each name adds at most kNameHead and
    // a length of 16 bits to the tables of a fixed capacity.  The check below
    // computes that bound with the checked forms, so a larger record or a larger
    // cap of a schema table that breaks it fails the build.
    constexpr auto kFixedBytes = crucible::TRACE_HEADER_BYTES + crucible::TRACE_TAIL_COUNT_BYTES + sizeof(uint32_t);
    static_assert(
        [] consteval {
            constexpr uint64_t kLargestCount = 0xFFFFFFFF;
            constexpr uint64_t kLargestName = 0xFFFF;
            constexpr uint64_t kNames = uint64_t{crucible::SCHEMA_TABLE_CAP} + crucible::LATE_SCHEMA_TABLE_CAP;
            CRUCIBLE_LET_ELSE(largest_ops,
                              ::fixy::checked_mul(kLargestCount, uint64_t{sizeof(crucible::TraceOpRecord)}), false);
            CRUCIBLE_LET_ELSE(largest_metas, ::fixy::checked_mul(kLargestCount, crucible::TRACE_META_BYTES), false);
            CRUCIBLE_LET_ELSE(largest_tails, ::fixy::checked_mul(kLargestCount, crucible::TRACE_TAIL_BYTES), false);
            CRUCIBLE_LET_ELSE(largest_names, ::fixy::checked_mul(kNames, uint64_t{kNameHead} + kLargestName), false);
            CRUCIBLE_LET_ELSE(largest_records, ::fixy::checked_add(largest_ops, largest_metas), false);
            CRUCIBLE_LET_ELSE(largest_body, ::fixy::checked_add(largest_records, largest_tails), false);
            CRUCIBLE_LET_ELSE(largest_named, ::fixy::checked_add(largest_body, largest_names), false);
            return ::fixy::checked_add(largest_named, uint64_t{kFixedBytes}).is_some();
        }(),
        "the largest image of a trace must fit in 64 bits: uint32 counts of ops, metas and tails, and the names of "
        "both schema tables at their caps");
    CRUCIBLE_LET_ELSE(op_bytes, ::fixy::checked_mul(size_t{num_ops}, sizeof(crucible::TraceOpRecord)), ::fixy::none);
    CRUCIBLE_LET_ELSE(meta_bytes, ::fixy::checked_mul(size_t{total_metas}, crucible::TRACE_META_BYTES), ::fixy::none);
    CRUCIBLE_LET_ELSE(tail_bytes, ::fixy::checked_mul(size_t{num_tails}, crucible::TRACE_TAIL_BYTES), ::fixy::none);
    CRUCIBLE_LET_ELSE(record_bytes, ::fixy::checked_add(op_bytes, meta_bytes), ::fixy::none);
    CRUCIBLE_LET_ELSE(body_bytes, ::fixy::checked_add(record_bytes, tail_bytes), ::fixy::none);
    CRUCIBLE_LET_ELSE(named_bytes, ::fixy::checked_add(body_bytes, name_bytes), ::fixy::none);
    CRUCIBLE_LET_ELSE(file_bytes, ::fixy::checked_add(named_bytes, kFixedBytes), ::fixy::none);

    // The cursor writes each byte of the image one time, in order, through the
    // write lease of a new buffer.  The mint ends the process when the writer
    // leaves a byte with no write, so the image is full when the mint returns.
    const auto write_image = [&](::fixy::WriteLease<std::byte>& lease) noexcept {
        ExportCursor cursor{lease};

        // Header: "CRTR" + version + num_ops + num_metas = 16B.
        cursor.put(crucible::encode_trace_header(num_ops, total_metas));

        // Op records: 88B each (TraceOpRecord layout).
        for (const crucible::TraceEntry& te : region.ops.view()) {
            crucible::TraceOpRecord rec{};
            rec.schema_hash = te.schema_hash;
            rec.shape_hash = te.shape_hash;
            rec.scope_hash = te.scope_hash;
            rec.callsite_hash = te.callsite_hash;
            rec.depth = te.depth;
            rec.scalar_types = te.scalar_kinds.tags();
            rec.data_slots = te.scalar_kinds.data_slots().bits();
            rec.num_inputs = te.num_inputs();
            rec.num_outputs = te.num_outputs();
            rec.num_scalars = te.num_scalar_args();
            rec.grad_enabled = te.grad_enabled ? 1 : 0;
            // The byte of the stored flags, which OpFlags::from_record reads
            // back.
            rec.inference_mode = te.flags.bits();
            // The record stores the first five scalars: each lane of the record
            // takes the scalar at its position, when the entry holds one.  An
            // absent array leaves the zeros of the record.
            const ::fixy::View<const int64_t> scalars = te.scalar_args();
            for (const ::fixy::Index<5> lane : ::fixy::IndexRange<5>{}) {
                for (const auto value : scalars.get(lane.raw())) {
                    rec.scalar_values.set(lane, *value);
                }
            }
            cursor.put(crucible::encode_trace_op(rec));
        }

        // Meta records: TRACE_META_BYTES each (TensorMeta layout).
        for (const crucible::TraceEntry& te : region.ops.view()) {
            for (const auto& m : te.input_metas())
                cursor.put(crucible::encode_trace_meta(m));
            for (const auto& m : te.output_metas())
                cursor.put(crucible::encode_trace_meta(m));
        }

        // Tail records: TRACE_TAIL_BYTES each, in the order of the ops.
        cursor.put_field(num_tails);
        uint32_t op_index = 0;
        for (const crucible::TraceEntry& te : region.ops.view()) {
            if (te.num_tail_scalars() != 0) cursor.put(crucible::encode_trace_tail(crucible::tail_of_op(te), op_index));
            ++op_index;
        }

        cursor.put_field(num_names);
        const auto write_entry = [&cursor](crucible::SchemaHash hash,
                                           crucible::InternedSchemaName const& interned) noexcept {
            const ::fixy::TextView name = interned.value().view();
            cursor.put_field(hash.raw());
            cursor.put_field(static_cast<uint16_t>(name.size()));
            cursor.put_text(name);
        };
        for (const crucible::SchemaEntry& entry : table.entries())
            write_entry(entry.hash, table.name_of(entry));
        for (const crucible::SchemaEntry& entry : late.entries())
            if (!is_in_global(entry.hash)) write_entry(entry.hash, late.name_of(entry));
    };
    return ::fixy::Option<::fixy::HeapArray<std::byte>>::some(::fixy::mint_heap_array_written<std::byte>(
        alloc, ::fixy::HeapCount<std::byte>::expect_fits(file_bytes, "the image of the schema names fits a layout"),
        write_image));
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[crucible-export-crtrace]: a C entry takes and gives the raw pointers of the C caller")

// The export runs on a thread of the caller, outside the hot path.  The flush
// parks, and the open and the write wait on the disk.  The door of the init
// context gives the Block and the Nondet of the wait, the allocation of the
// buffer and the right to open and to write the file.
// The export flushes first (flushed_export_of), and it writes the trace only
// after a flush.
uint32_t crucible_export_crtrace(CrucibleHandle h, const char* path, const char* vessel_root,
                                 CrucibleExportResult* out) noexcept {
    return answer(h, out, [path, vessel_root](crucible::Vigil& vigil) noexcept {
        const ::fixy::InitLoadCtx io{::foundation::effects::host::InitOwner::mint_init_context()};
        CrucibleExportResult result = flushed_export_of(vigil, io);
        if (result.is_flushed == 1U) result.is_written = export_trace_of(vigil, path, vessel_root, io);
        return result;
    });
}

// The plan is in the memory of the active region, which lives while the
// Vigil keeps it active.  O(n) in the slots that the call writes.  A
// capacity above 0 with a null out, or with an out that does not have the
// alignment of a CrucibleSlot, gives REFUSED, and the call writes nothing
// (as_array_typed).
uint32_t crucible_active_region_slots(CrucibleHandle h, CrucibleSlot* out, uint32_t capacity,
                                      uint32_t* out_count) noexcept {
    CRUCIBLE_LET_ELSE(checked_out, crucible::vessel::as_array_typed(out, capacity), CRUCIBLE_HANDLE_REFUSED);
    CrucibleSlot* const first = checked_out.value();
    return answer(h, out_count, [first, capacity](crucible::Vigil& vigil) noexcept -> uint32_t {
        return vigil
            .with_active_region(vigil.mint_producer_context(),
                                [first, capacity](crucible::RegionNode const& region) noexcept -> uint32_t {
                                    for (const crucible::DagRef<crucible::MemoryPlan const> plan : region.plan) {
                                        uint32_t written = 0;
                                        for (const crucible::TensorSlot& slot : plan->slots.view()) {
                                            if (written == capacity) break;
                                            first[written] = encode_slot(slot);
                                            ++written;
                                        }
                                        return plan->num_slots();
                                    }
                                    return 0;
                                })
            .value_or(uint32_t{0});
    });
}

// A capacity above 0 with a null out, or with an out that does not have the
// alignment of a CrucibleBoundScalar, gives REFUSED, and the call writes
// nothing.
uint32_t crucible_bound_scalars(CrucibleHandle h, CrucibleBoundScalar* out, uint32_t capacity,
                                uint32_t* out_count) noexcept {
    CRUCIBLE_LET_ELSE(checked_out, crucible::vessel::as_array_typed(out, capacity), CRUCIBLE_HANDLE_REFUSED);
    CrucibleBoundScalar* const first = checked_out.value();
    return answer(h, out_count, [first, capacity](crucible::Vigil& vigil) noexcept -> uint32_t {
        const crucible::VigilFgCtx fg = vigil.mint_producer_context();
        return vigil.with_bound_scalars(
            fg, [first, capacity](::fixy::View<const crucible::Vigil::BoundScalar> bound) noexcept -> uint32_t {
                uint32_t written = 0;
                for (const crucible::Vigil::BoundScalar& source : bound) {
                    if (written == capacity) break;
                    first[written] = CrucibleBoundScalar{
                        .op_index = source.op.raw(), .slot = uint32_t{source.position}, .value = source.value};
                    ++written;
                }
                return ::fixy::narrow<uint32_t>(bound.size()).expect("a region holds fewer data slots than 2^32");
            });
    });
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"
