// The C entries of libcrucible_vessel.so judge each pointer and count pair of
// a caller once, at the boundary, and give their refusal for a pair that
// breaks the rule of the arrays of vessel_api.h: the action REFUSED, or 0 with
// no write for an entry that writes into an array of the caller.  No pair
// ends the process at a contract check, and no pair records an op.  The test
// calls the entries through the C header, as a ctypes caller does.
#include "../vessel/torch/vessel_api.h"
#include "scratch_dir.h"

#include <crucible/MetaLog.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceLoader.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

int g_failures = 0;

// True in a test build, whose export checks each name of the tables again, as
// vessel_api.cpp reads the same switch: has_test_oracles of
// foundation/Platform.h.
constexpr bool kExportChecksNames = ::foundation::has_test_oracles;

#define EXPECT(cond, msg)                                                                          \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            ::fixy::report(::fixy::Sink::Err, "FAIL: {} -- {} ({}:{})\n", ::fixy::TextView{#cond}, \
                           ::fixy::TextView{msg}, ::fixy::TextView{__FILE__}, __LINE__);           \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (0)

// The schema hashes of the two ops of the loop.  The C entries take each hash
// other than zero.
constexpr uint64_t kScaleSchema = 0x5CA1E0001ULL;
constexpr uint64_t kAddSchema = 0xADD00002ULL;

// The crucible ordinal of float32, the tag of a double scalar, and the roles
// of a scalar (ScalarRole of crucible/Types.h).
constexpr int8_t kFloat = 6;
constexpr uint8_t kDoubleTag = 1;
constexpr uint8_t kStructural = 0;
constexpr uint8_t kData = 1;

// The tags and the roles of five structural integer scalars.
using ScalarBytes = ::fixy::FixedArray<uint8_t, 5>;

// The most iterations of the loop that forms a region.  The Vigil activates a
// region after two periods of the loop.
constexpr int kMaxIterations = 60;

// The two records of one op: an input and an output, each a contiguous float
// tensor of four elements.
using OpRecords = ::fixy::FixedArray<CrucibleMeta, 2>;

// The records of the two ops of the loop.
struct LoopRecords {
    OpRecords scale{};
    OpRecords add{};
};

// The state of the Vigil at a check of the out arrays.
enum class RegionPhase : uint8_t {
    NoRegion,
    Active,
};

// The bytes of an array of the caller, so that a case can give a pointer one
// byte past an aligned element.
template <class Element, std::size_t Count>
struct CallerBytes {
    ::fixy::HeapArray<std::byte, ::foundation::core::Alloc, alignof(Element)> bytes =
        ::fixy::mint_heap_array_zeroed<std::byte, alignof(Element)>(
            ::foundation::effects::testing::test().alloc,
            ::fixy::HeapCount<std::byte, alignof(Element)>::expect_fits(sizeof(Element) * Count + 1,
                                                                        "the count of the test fits a layout"));
};

// True when the loader reads the file of the exports beneath the root of the
// directory of the exports, the one root that the set of the load plans.  The
// directory is beneath no host root.
[[nodiscard]] bool loads_export_file() {
    ::fixy::fs::RootPlan plan{};
    static_cast<void>(plan.add<::fixy::fs::read_root_rights>(::fixy::absolute_path(CRUCIBLE_EXPORT_DIRECTORY))
                          .expect("the plan holds the directory of the exports"));
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_test_root_set(kTest, plan);
    return crucible::load_trace(kTest, roots.ref(), ::fixy::absolute_path(CRUCIBLE_EXPORT_FILE)).is_ok();
}

// A case of the record of the configuration (CrucibleConfiguration of
// vessel_api.h): the words of the record, the path of its host profiles, the
// status that the create of the record gives, and the label of the case.  A
// case of the defaults holds the reports FAILURES, the period of each event
// and the empty path, which names no directory, and it gives a Vigil.  The
// record of the defaults of create_vigil holds a null path.
// test_vessel_start_refusals has the cases of the memory helper and of the pad
// word.
//
// A case with foreign bytes holds an address that no process maps at the place
// of the path.  The shorter records of the versions 1 and 2 have such bytes
// behind them.  So a create that follows them ends the test.
struct RecordCase {
    uint32_t version = CRUCIBLE_CONFIGURATION_VERSION;
    uint32_t size = uint32_t{sizeof(CrucibleConfiguration)};
    uint32_t perf_reports = CRUCIBLE_PERF_REPORTS_FAILURES;
    uint32_t tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_PYTORCH;
    uint64_t pmu_period_hardware = 0;
    uint64_t recording_pause_ms = 10000;
    ::fixy::CText host_profiles{""};
    bool has_foreign_bytes = false;
    uint32_t expected = CRUCIBLE_HANDLE_LIVE;
    ::fixy::TextView label{"the record of the defaults, with the empty path, gives a Vigil"};
};

// The bytes of a path one character past the bound of 4096 characters of the
// create, with its zero.
constexpr std::size_t kLongPathBytes = 4103;

// A path of 4101 characters, one past the bound of the create, and its zero
// as its last character, so the view of the text is a C text.
[[nodiscard]] ::fixy::FixedText<kLongPathBytes> long_path_text() noexcept {
    ::fixy::FixedText<kLongPathBytes> path{};
    path.append('/').expect("one character fits");
    while (path.size() < kLongPathBytes - 1) {
        path.append('p').expect("the long path fits its text");
    }
    path.append('\0').expect("the zero fits the text");
    return path;
}

// The cases of the record of the configuration: each case breaks one rule of
// the record, or keeps each rule.  long_path is the C text of a path past the
// bound of the create.  The create refuses another version or size, a
// reports value past EACH_STEP, a memory value with no name, and a path that
// is relative, holds a ".." part or passes 4096 characters.  It gives a Vigil
// for an empty path, an absolute path, a period, each reports value, each
// memory value and each longest pause.
[[nodiscard]] ::fixy::FixedArray<RecordCase, 14> record_cases(::fixy::CText long_path) noexcept {
    constexpr uint32_t kRefusedStatus = CRUCIBLE_HANDLE_REFUSED;
    return ::fixy::FixedArray<RecordCase, 14>{
        RecordCase{.version = CRUCIBLE_CONFIGURATION_VERSION + 1,
                   .expected = kRefusedStatus,
                   .label = "a record of another version is refused"},
        RecordCase{.size = 40, .expected = kRefusedStatus, .label = "a record of another size is refused"},
        RecordCase{.version = 1,
                   .size = 48,
                   .has_foreign_bytes = true,
                   .expected = kRefusedStatus,
                   .label = "the record of version 1 is refused, and nothing follows the bytes behind it"},
        RecordCase{.version = 2,
                   .size = 56,
                   .has_foreign_bytes = true,
                   .expected = kRefusedStatus,
                   .label = "the record of version 2 is refused, and nothing follows the bytes behind it"},
        RecordCase{.size = 48,
                   .has_foreign_bytes = true,
                   .expected = kRefusedStatus,
                   .label = "a record of another size is refused before a read of its path"},
        RecordCase{.perf_reports = 3, .expected = kRefusedStatus, .label = "a reports value past EACH_STEP is refused"},
        RecordCase{.tensor_memory = 2, .expected = kRefusedStatus, .label = "a memory value with no name is refused"},
        RecordCase{.tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_CRUCIBLE,
                   .recording_pause_ms = 0,
                   .label = "a record that asks for the tensors of Crucible and permits no pause gives a Vigil"},
        RecordCase{.host_profiles = ::fixy::CText{"relative/profiles"},
                   .expected = kRefusedStatus,
                   .label = "a relative path of the host profiles is refused"},
        RecordCase{.host_profiles = ::fixy::CText{"/tmp/../profiles"},
                   .expected = kRefusedStatus,
                   .label = "a path of the host profiles with a .. part is refused"},
        RecordCase{.host_profiles = long_path,
                   .expected = kRefusedStatus,
                   .label = "a path of the host profiles past 4096 characters is refused"},
        RecordCase{.perf_reports = CRUCIBLE_PERF_REPORTS_NONE,
                   .pmu_period_hardware = 20000,
                   .host_profiles = ::fixy::CText{CRUCIBLE_EXPORT_DIRECTORY},
                   .label = "a record with an absolute path, the reports NONE and a period gives a Vigil"},
        RecordCase{.perf_reports = CRUCIBLE_PERF_REPORTS_EACH_STEP,
                   .recording_pause_ms = UINT64_MAX,
                   .label = "a record with the reports EACH_STEP and the longest pause of all gives a Vigil"},
        RecordCase{},
    };
}

// The end of one create: its status, the handle that it wrote, and the
// status of the destroy of that handle.
struct CreateOutcome {
    uint32_t status = CRUCIBLE_HANDLE_REFUSED;
    CrucibleHandle handle = 0;
    uint32_t destroyed = CRUCIBLE_HANDLE_REFUSED;
};

// Whether a create gave the status that a case expects: a LIVE create wrote a
// handle that the destroy ended, and each other create wrote no handle.
[[nodiscard]] constexpr bool is_create_as_expected(uint32_t expected, CreateOutcome const& outcome) noexcept {
    if (outcome.status != expected) return false;
    if (outcome.status == CRUCIBLE_HANDLE_LIVE) return outcome.handle != 0 && outcome.destroyed == CRUCIBLE_HANDLE_LIVE;
    return outcome.handle == 0;
}

// The C entries take and give the raw pointers of the C interface, and a
// CrucibleMeta holds C arrays and a pointer, so each call of an entry and each
// write of a record is in an ABI region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[case-calls-entries]: the case calls the C entries of the vessel library with raw pointers")

// One call of crucible_dispatch_op_ex with an argument block that holds these
// arguments (CrucibleDispatchArgs), with the pad words zero.
[[nodiscard]] CrucibleDispatchResult dispatch_ex(CrucibleHandle handle, uint64_t schema_hash, uint16_t num_inputs,
                                                 uint16_t num_outputs, const CrucibleMeta* metas, uint32_t n_metas,
                                                 const int64_t* values, const uint8_t* tags, const uint8_t* roles,
                                                 uint16_t num_scalars, uint8_t op_flags) noexcept {
    const CrucibleDispatchArgs block{.handle = handle,
                                     .schema_hash = schema_hash,
                                     .metas = metas,
                                     .scalar_values = values,
                                     .scalar_tags = tags,
                                     .scalar_roles = roles,
                                     .list_lengths = nullptr,
                                     .n_metas = n_metas,
                                     .num_inputs = num_inputs,
                                     .num_outputs = num_outputs,
                                     .num_scalars = num_scalars,
                                     .op_flags = op_flags,
                                     .n_lists = 0,
                                     .pad1 = 0};
    return crucible_dispatch_op_ex(&block);
}

// The record of a contiguous float tensor of four elements at a synthetic
// address.  No code reads through the address.
[[nodiscard]] CrucibleMeta record_at(crucible::SyntheticAddress address) noexcept {
    CrucibleMeta record{};
    record.sizes[0] = 4;
    record.strides[0] = 1;
    record.data_ptr = std::bit_cast<void*>(std::to_underlying(address));
    record.ndim = 1;
    record.dtype = kFloat;
    record.device_idx = -1;
    record.flags = 0x02;
    record.storage_nbytes = 16;
    return record;
}

// The action of one call of crucible_dispatch_op with an array of the records.
template <std::size_t Count>
[[nodiscard]] uint8_t action_of_op(CrucibleHandle handle, uint16_t inputs, uint16_t outputs,
                                   ::fixy::FixedArray<CrucibleMeta, Count> const& records) noexcept {
    return crucible_dispatch_op(handle, kScaleSchema, inputs, outputs, &records.at(::fixy::index<0>()), Count).action;
}

// The place of the array of a caller in its bytes: the first byte, which has
// the alignment of the element, or one byte past it, which does not.
enum class Place : uint8_t {
    Aligned,
    OneBytePast,
};

// Calls entry with the array at place in bytes, and gives the result of
// entry.  The pointer stays in the call.  An entry that writes an element
// starts its life in the bytes, and no entry reads through a pointer one
// byte past the first byte.
template <class Element, std::size_t Count, class Entry>
[[nodiscard]] auto call_with_array(CallerBytes<Element, Count>& bytes, Place place, Entry&& entry) noexcept {
    auto [result, held] = ::fixy::with_mut(std::move(bytes.bytes), [place, entry](auto run) noexcept {
        std::byte* const first = ::foundation::core::foreign_first(run);
        return entry(std::bit_cast<Element*>(place == Place::Aligned ? first : first + 1));
    });
    bytes.bytes = std::move(held);
    return result;
}

// The value of an entry whose status is not LIVE, in the helpers below.
constexpr uint32_t kRefused = UINT32_MAX;

// The record of the configuration of the defaults: the reports FAILURES, the
// memory helper AUTOMATIC, the period of each event and no directory of the host
// profiles.
constexpr CrucibleConfiguration kDefaultConfiguration{
    .version = CRUCIBLE_CONFIGURATION_VERSION,
    .size = sizeof(CrucibleConfiguration),
    .perf_reports = CRUCIBLE_PERF_REPORTS_FAILURES,
    .tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_PYTORCH,
    .memory_helper = CRUCIBLE_MEMORY_HELPER_AUTOMATIC,
    .pad0 = 0,
    .pmu_period_hardware = 0,
    .pmu_period_dynamic = 0,
    .pmu_period_software = 0,
    .recording_pause_ms = 10000,
    .host_profiles = nullptr,
};

// The handle of a new Vigil for the eager word 0 and the configuration of
// the defaults, or 0 when the create gives another status than LIVE.
[[nodiscard]] CrucibleHandle create_vigil() noexcept {
    CrucibleHandle handle = 0;
    return crucible_create(0, &kDefaultConfiguration, &handle) == CRUCIBLE_HANDLE_LIVE ? handle : 0;
}

// The status of the destroy of a handle.
[[nodiscard]] uint32_t destroy_vigil(CrucibleHandle handle) noexcept { return crucible_destroy(handle); }

// One create with the record, and the destroy of the handle that it wrote.
// The destroy of the handle 0 of a refused create ends no Vigil.
[[nodiscard]] CreateOutcome create_of(CrucibleConfiguration const* record) noexcept {
    CrucibleHandle handle = 0;
    uint32_t const status = crucible_create(0, record, &handle);
    return CreateOutcome{.status = status, .handle = handle, .destroyed = destroy_vigil(handle)};
}

// One create with the record of the case (record_cases).
[[nodiscard]] CreateOutcome create_of_case(RecordCase const& item) noexcept {
    CrucibleConfiguration const record{
        .version = item.version,
        .size = item.size,
        .perf_reports = item.perf_reports,
        .tensor_memory = item.tensor_memory,
        .memory_helper = CRUCIBLE_MEMORY_HELPER_AUTOMATIC,
        .pad0 = 0,
        .pmu_period_hardware = item.pmu_period_hardware,
        .pmu_period_dynamic = 0,
        .pmu_period_software = 0,
        .recording_pause_ms = item.recording_pause_ms,
        .host_profiles = item.has_foreign_bytes ? std::bit_cast<const char*>(uintptr_t{0x10})
                                                : ::foundation::core::foreign_c_str(item.host_profiles),
    };
    return create_of(&record);
}

// One create with no record.
[[nodiscard]] CreateOutcome create_of_no_record() noexcept { return create_of(nullptr); }

// The count that crucible_active_region_slots writes, or kRefused.
[[nodiscard]] uint32_t slots_of(CrucibleHandle handle, CrucibleSlot* out, uint32_t capacity) noexcept {
    uint32_t count = 0;
    return crucible_active_region_slots(handle, out, capacity, &count) == CRUCIBLE_HANDLE_LIVE ? count : kRefused;
}

// The count that crucible_bound_scalars writes, or kRefused.
[[nodiscard]] uint32_t bound_of(CrucibleHandle handle, CrucibleBoundScalar* out, uint32_t capacity) noexcept {
    uint32_t count = 0;
    return crucible_bound_scalars(handle, out, capacity, &count) == CRUCIBLE_HANDLE_LIVE ? count : kRefused;
}

// The status of crucible_plan_schema on the block plan.
[[nodiscard]] uint32_t plan_status(CrucibleHandle handle, CrucibleSchemaPlan& plan) noexcept {
    return crucible_plan_schema(handle, &plan);
}

// The code that crucible_register_schema_name writes, or kRefused.
[[nodiscard]] uint32_t register_code(CrucibleHandle handle, uint64_t hash, const char* name) noexcept {
    uint32_t code = 0;
    return crucible_register_schema_name(handle, hash, name, &code) == CRUCIBLE_HANDLE_LIVE ? code : kRefused;
}

// The result of crucible_export_crtrace to path with the vessel root
// vessel_root, or a result of kRefused in each word.  The binary directory of
// the test is beneath no host root, so an export there names it as its vessel
// root.
[[nodiscard]] CrucibleExportResult export_result(CrucibleHandle handle, const char* path,
                                                 const char* vessel_root = CRUCIBLE_EXPORT_DIRECTORY) noexcept {
    CrucibleExportResult result{.is_written = 0, .is_flushed = 0, .num_ops = 0, .bg_iterations = 0};
    if (crucible_export_crtrace(handle, path, vessel_root, &result) == CRUCIBLE_HANDLE_LIVE) return result;
    return CrucibleExportResult{
        .is_written = kRefused, .is_flushed = kRefused, .num_ops = kRefused, .bg_iterations = kRefused};
}

// The status block of a live handle (crucible_read_status), or no value.
[[nodiscard]] ::fixy::Option<CrucibleStatus> status_of(CrucibleHandle handle) noexcept {
    CrucibleStatus status{};
    if (crucible_read_status(handle, &status) != CRUCIBLE_HANDLE_LIVE) return ::fixy::none;
    return ::fixy::Option<CrucibleStatus>::some(status);
}

// The compiled flag of the status block (crucible_read_status), or kRefused.
[[nodiscard]] uint32_t compiled_of(CrucibleHandle handle) noexcept {
    for (const CrucibleStatus& status : status_of(handle))
        return status.is_compiled;
    return kRefused;
}

// True when each byte of bytes is zero, so no entry wrote into them.
template <class Element, std::size_t Count>
[[nodiscard]] bool is_untouched(CallerBytes<Element, Count> const& bytes) noexcept {
    for (const std::byte byte : bytes.bytes.view()) {
        if (byte != std::byte{0}) return false;
    }
    return true;
}

// One iteration of the loop: a scale with one data scalar, then an add.
void run_iteration(CrucibleHandle handle, LoopRecords const& loop) noexcept {
    const ::fixy::FixedArray<int64_t, 1> step{std::bit_cast<int64_t>(0.5)};
    const ::fixy::FixedArray<uint8_t, 1> step_tag{kDoubleTag};
    const ::fixy::FixedArray<uint8_t, 1> step_role{kData};
    static_cast<void>(dispatch_ex(handle, kScaleSchema, 1, 1, &loop.scale.at(::fixy::index<0>()), 2,
                                  &step.at(::fixy::index<0>()), &step_tag.at(::fixy::index<0>()),
                                  &step_role.at(::fixy::index<0>()), 1, 0));
    static_cast<void>(crucible_dispatch_op(handle, kAddSchema, 1, 1, &loop.add.at(::fixy::index<0>()), 2));
}

// The pairs of the two dispatch entries.  The handle has no active region.
void test_dispatch_pairs(CrucibleHandle handle) {
    const OpRecords records{record_at(crucible::SyntheticAddress{0x10000}),
                            record_at(crucible::SyntheticAddress{0x20000})};
    const CrucibleMeta* const metas = &records.at(::fixy::index<0>());
    const ::fixy::FixedArray<int64_t, 5> values{1, 2, 3, 4, 5};
    const int64_t* const scalars = &values.at(::fixy::index<0>());
    const ScalarBytes tag_bytes{};
    const ScalarBytes role_bytes{};
    const uint8_t* const tags = &tag_bytes.at(::fixy::index<0>());
    const uint8_t* const roles = &role_bytes.at(::fixy::index<0>());
    CallerBytes<CrucibleMeta, 1> meta_bytes{};
    CallerBytes<int64_t, 1> scalar_bytes{};
    const auto misaligned_meta_action = [handle](CrucibleMeta* record) noexcept {
        return crucible_dispatch_op(handle, kAddSchema, 1, 0, record, 1).action;
    };
    const auto misaligned_meta_ex_action = [handle, scalars, tags, roles](CrucibleMeta* record) noexcept {
        return dispatch_ex(handle, kScaleSchema, 1, 0, record, 1, scalars, tags, roles, 1, 0).action;
    };
    const auto misaligned_scalar_action = [handle, metas, tags, roles](int64_t* values_at) noexcept {
        return dispatch_ex(handle, kScaleSchema, 1, 1, metas, 2, values_at, tags, roles, 1, 0).action;
    };
    const auto ex_action = [handle, metas](const int64_t* values_at, const uint8_t* tags_at, const uint8_t* roles_at,
                                           uint16_t count) noexcept {
        return dispatch_ex(handle, kScaleSchema, 1, 1, metas, 2, values_at, tags_at, roles_at, count, 0).action;
    };
    const auto flags_action = [handle, metas](uint8_t op_flags) noexcept {
        return dispatch_ex(handle, kScaleSchema, 1, 1, metas, 2, nullptr, nullptr, nullptr, 0, op_flags).action;
    };

    // The cases that the old entries recorded or judged with a contract
    // check come first, in the order of their defect.
    EXPECT(ex_action(nullptr, tags, roles, 5) == CRUCIBLE_ACTION_REFUSED,
           "a null scalar array with a count above 0 is refused, not recorded with zero values");
    EXPECT(ex_action(scalars, nullptr, roles, 5) == CRUCIBLE_ACTION_REFUSED,
           "a null tag array with a count above 0 is refused");
    EXPECT(ex_action(scalars, tags, nullptr, 5) == CRUCIBLE_ACTION_REFUSED,
           "a null role array with a count above 0 is refused");
    EXPECT(call_with_array(scalar_bytes, Place::OneBytePast, misaligned_scalar_action) == CRUCIBLE_ACTION_REFUSED,
           "a misaligned scalar array with a count above 0 is refused");
    // The arrays hold five elements, so a read past them is a defect that
    // AddressSanitizer reports.
    EXPECT(ex_action(scalars, tags, roles, uint16_t{CRUCIBLE_MAX_FFI_SCALARS + 1}) == CRUCIBLE_ACTION_REFUSED,
           "a count past CRUCIBLE_MAX_FFI_SCALARS is refused before a read of the arrays");
    const ScalarBytes unnamed_tag{0, 0, 4, 0, 0};
    const ScalarBytes unnamed_role{0, 0, 0, 2, 0};
    EXPECT(ex_action(scalars, &unnamed_tag.at(::fixy::index<0>()), roles, 5) == CRUCIBLE_ACTION_REFUSED,
           "a tag that names no ScalarType2 is refused");
    EXPECT(ex_action(scalars, tags, &unnamed_role.at(::fixy::index<0>()), 5) == CRUCIBLE_ACTION_REFUSED,
           "a role that names no ScalarRole is refused");
    const ScalarBytes mixed_roles{kStructural, kData, kData, kStructural, kData};
    EXPECT(ex_action(scalars, tags, &mixed_roles.at(::fixy::index<0>()), 5) == CRUCIBLE_ACTION_RECORD,
           "five scalars with data slots record");
    const ::fixy::FixedArray<int64_t, CRUCIBLE_MAX_FFI_SCALARS> many_values{};
    const ::fixy::FixedArray<uint8_t, CRUCIBLE_MAX_FFI_SCALARS> many_bytes{};
    EXPECT(ex_action(&many_values.at(::fixy::index<0>()), &many_bytes.at(::fixy::index<0>()),
                     &many_bytes.at(::fixy::index<0>()), uint16_t{CRUCIBLE_MAX_FFI_SCALARS})
               == CRUCIBLE_ACTION_RECORD,
           "CRUCIBLE_MAX_FFI_SCALARS scalars record, with the scalars past the fifth in the overflow digest");
    EXPECT(crucible_dispatch_op(handle, kAddSchema, 0, 0, metas, 0).action == CRUCIBLE_ACTION_RECORD,
           "a meta array with a count of 0 reads no record, and the op with no tensor records");
    EXPECT(call_with_array(meta_bytes, Place::OneBytePast, misaligned_meta_action) == CRUCIBLE_ACTION_REFUSED,
           "a misaligned meta array with a count above 0 is refused");
    EXPECT(crucible_dispatch_op(handle, kAddSchema, 1, 1, nullptr, 2).action == CRUCIBLE_ACTION_REFUSED,
           "a null meta array with a count above 0 is refused");
    EXPECT(ex_action(scalars, tags, roles, 0) == CRUCIBLE_ACTION_RECORD,
           "scalar arrays with a count of 0 read no value");
    EXPECT(ex_action(nullptr, nullptr, nullptr, 0) == CRUCIBLE_ACTION_RECORD,
           "null scalar arrays with a count of 0 record");
    EXPECT(dispatch_ex(handle, kScaleSchema, 1, 1, nullptr, 2, scalars, tags, roles, 1, 0).action
               == CRUCIBLE_ACTION_REFUSED,
           "a null meta array with a count above 0 is refused by the extended entry");
    EXPECT(dispatch_ex(handle, kScaleSchema, 0, 0, metas, 0, scalars, tags, roles, 1, 0).action
               == CRUCIBLE_ACTION_RECORD,
           "a meta array with a count of 0 reads no record in the extended entry");
    EXPECT(call_with_array(meta_bytes, Place::OneBytePast, misaligned_meta_ex_action) == CRUCIBLE_ACTION_REFUSED,
           "a misaligned meta array with a count above 0 is refused by the extended entry");
    // The array holds two records, so a read of a third is a defect that
    // AddressSanitizer reports.
    const CrucibleDispatchResult null_block = crucible_dispatch_op_ex(nullptr);
    EXPECT(null_block.action == CRUCIBLE_ACTION_REFUSED && null_block.handle_status == CRUCIBLE_HANDLE_REFUSED,
           "a null argument block is refused with the handle status REFUSED");
    const CrucibleDispatchArgs padded{.handle = handle,
                                      .schema_hash = kScaleSchema,
                                      .metas = metas,
                                      .scalar_values = nullptr,
                                      .scalar_tags = nullptr,
                                      .scalar_roles = nullptr,
                                      .list_lengths = nullptr,
                                      .n_metas = 2,
                                      .num_inputs = 1,
                                      .num_outputs = 1,
                                      .num_scalars = 0,
                                      .op_flags = 0,
                                      .n_lists = 0,
                                      .pad1 = 1};
    EXPECT(crucible_dispatch_op_ex(&padded).handle_status == CRUCIBLE_HANDLE_REFUSED,
           "an argument block with a pad word that is not zero is refused");
    EXPECT(dispatch_ex(handle, kScaleSchema, 2, 1, metas, 2, nullptr, nullptr, nullptr, 0, 0).action
               == CRUCIBLE_ACTION_REFUSED,
           "counts of the inputs and the outputs that do not add up to the records are refused");

    // The flags of the caller: each bit that the native paths set records,
    // and a bit of the tag of slot 4 is the entry's own.
    EXPECT(flags_action(crucible::OpFlags{}
                            .with_inference_mode()
                            .with_mutable()
                            .with_phase(crucible::TrainingPhase::OTHER)
                            .with_torch_function()
                            .with_grad_enabled()
                            .bits())
               == CRUCIBLE_ACTION_RECORD,
           "each flag that the native paths set records");
    EXPECT(flags_action(crucible::OpFlags{}.with_fifth_tag(crucible::ScalarType2::FLOAT).bits())
               == CRUCIBLE_ACTION_REFUSED,
           "a bit of the tag of slot 4 in the flags of the caller is refused");
    EXPECT(flags_action(uint8_t{0x80}) == CRUCIBLE_ACTION_REFUSED,
           "the high bit of the tag of slot 4 in the flags of the caller is refused");

    // More records than a frame of a native path has slots: each one is a
    // record of the op, and a broken one refuses the op.
    ::fixy::FixedArray<CrucibleMeta, 40> wide{};
    for (::fixy::Index<40> position : ::fixy::FixedArray<CrucibleMeta, 40>::indices())
        wide.set(position, record_at(crucible::SyntheticAddress{0x100000 + 0x1000 * position.raw()}));
    EXPECT(dispatch_ex(handle, kScaleSchema, 39, 1, &wide.at(::fixy::index<0>()), 40, nullptr, nullptr, nullptr, 0, 0)
                   .action
               == CRUCIBLE_ACTION_RECORD,
           "an op of 39 inputs and one output records");
    CrucibleMeta broken = record_at(crucible::SyntheticAddress{0x200000});
    broken.requires_grad = 2;
    wide.set(::fixy::index<36>(), broken);
    EXPECT(dispatch_ex(handle, kScaleSchema, 39, 1, &wide.at(::fixy::index<0>()), 40, nullptr, nullptr, nullptr, 0, 0)
                   .action
               == CRUCIBLE_ACTION_REFUSED,
           "an op with an input that the decode refuses is refused");
}

// The pairs of the two entries that write into an array of the caller, with
// and with no active region.
void test_out_pairs(CrucibleHandle handle, RegionPhase phase) {
    CallerBytes<CrucibleSlot, 8> slots{};
    CallerBytes<CrucibleBoundScalar, 4> bound{};
    CallerBytes<CrucibleSlot, 4> slot_bytes{};
    CallerBytes<CrucibleBoundScalar, 4> bound_bytes{};

    const auto slots_with = [handle](uint32_t capacity) noexcept {
        return [handle, capacity](CrucibleSlot* out) noexcept { return slots_of(handle, out, capacity); };
    };
    const auto bound_with = [handle](uint32_t capacity) noexcept {
        return [handle, capacity](CrucibleBoundScalar* out) noexcept { return bound_of(handle, out, capacity); };
    };

    const uint32_t slot_count = slots_of(handle, nullptr, 0);
    const uint32_t bound_count = bound_of(handle, nullptr, 0);
    EXPECT(slot_count != kRefused && bound_count != kRefused, "a read of the count of a live handle gives LIVE");
    EXPECT(slots_of(handle, nullptr, 4) == kRefused, "a null out array with a capacity above 0 gives REFUSED");
    EXPECT(call_with_array(slot_bytes, Place::OneBytePast, slots_with(4)) == kRefused,
           "a misaligned out array with a capacity above 0 gives REFUSED");
    EXPECT(is_untouched(slot_bytes), "the entry writes nothing into a misaligned out array");
    EXPECT(call_with_array(slots, Place::Aligned, slots_with(0)) == slot_count,
           "an out array with a capacity of 0 is a read of the count");
    EXPECT(call_with_array(slots, Place::Aligned, slots_with(8)) == slot_count,
           "an aligned out array with a capacity above 0 gives the count");

    EXPECT(bound_of(handle, nullptr, 4) == kRefused, "a null out array of bound scalars gives REFUSED");
    EXPECT(call_with_array(bound_bytes, Place::OneBytePast, bound_with(4)) == kRefused,
           "a misaligned out array of bound scalars gives REFUSED");
    EXPECT(is_untouched(bound_bytes), "the entry writes nothing into a misaligned out array of bound scalars");
    EXPECT(call_with_array(bound, Place::Aligned, bound_with(4)) == bound_count,
           "an aligned out array of bound scalars gives the count");

    // With an active region the plan has slots and the scale has a data slot,
    // so a refusal and a count of zero differ.
    if (phase == RegionPhase::Active) {
        EXPECT(slot_count > 0, "the plan of the active region has slots");
        EXPECT(bound_count > 0, "the active region has a data slot");
    }
}

// The file of the exports of the test, under the binary directory of the
// test, and its name in that directory.
constexpr ::foundation::os::AbsoluteCText kExportFile{CRUCIBLE_EXPORT_FILE};
constexpr ::fixy::CText kExportName{"crtrace-c-entries.bin"};

// The hashes of the names of the export case.
constexpr uint64_t kLongSchema = 0x10E6000000000001ULL;
constexpr uint64_t kTooLongSchema = 0x10E6000000000002ULL;
constexpr uint64_t kEmptyStoredSchema = 0x10E6000000000003ULL;

// The bytes that the export writes for the name of kLongSchema: the hash, the
// length and SCHEMA_NAME_MAX characters n.
[[nodiscard]] ::fixy::FixedText<crucible::SCHEMA_NAME_MAX + 16> long_name_record() noexcept {
    ::fixy::FixedText<crucible::SCHEMA_NAME_MAX + 16> record{};
    const auto hash_bytes = ::fixy::bit_cast<::fixy::FixedArray<std::byte, sizeof(uint64_t)>>(kLongSchema);
    const auto length_bytes =
        ::fixy::bit_cast<::fixy::FixedArray<std::byte, sizeof(uint16_t)>>(uint16_t{crucible::SCHEMA_NAME_MAX});
    for (const std::byte byte : hash_bytes.view())
        EXPECT(record.append(static_cast<char>(byte)).is_ok(), "the record holds the bytes of the hash");
    for (const std::byte byte : length_bytes.view())
        EXPECT(record.append(static_cast<char>(byte)).is_ok(), "the record holds the bytes of the length");
    for (std::size_t character = 0; character < crucible::SCHEMA_NAME_MAX; ++character)
        EXPECT(record.append('n').is_ok(), "the record holds the characters of the name");
    return record;
}

// True when the file of the exports holds the bytes of record.  A file that
// does not read holds nothing.  The text of the file holds four names of
// SCHEMA_NAME_MAX characters, so the function keeps its own frame, and the
// frame of its caller stays below the limit of the stack of one function.
template <std::size_t Capacity>
[[nodiscard, gnu::noinline]] bool export_file_holds(::fixy::FixedText<Capacity> const& record) noexcept {
    ::fixy::FixedText<4 * crucible::SCHEMA_NAME_MAX> file{};
    if (::foundation::os::read_file(kTest.cap().io, kTest.cap().block, kExportFile, file).is_err()) return false;
    return ::fixy::find(file.view(), record.view()).is_some();
}

// True when the file of the exports exists and reads.  The function keeps its
// own frame, as export_file_holds does.
[[nodiscard, gnu::noinline]] bool export_file_exists() noexcept {
    ::fixy::FixedText<4 * crucible::SCHEMA_NAME_MAX> file{};
    return ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, kExportFile, file).is_ok();
}

// Removes the file of the exports from the binary directory of the test, as
// the root of a set of the test.
void remove_export_file() noexcept {
    const ::fixy::fs::DirectoryHandle directory = ::crucible::test::open_planned_root<::fixy::fs::directory_rights>(
                                                      kTest, ::fixy::absolute_path(CRUCIBLE_EXPORT_DIRECTORY))
                                                      .expect("the binary directory opens");
    EXPECT(::fixy::fs::unlink_at(kTest, directory.ref(), kExportName).is_ok(), "the file of the exports goes");
}

// The C entry and the export take a name of SCHEMA_NAME_MAX characters, and
// the loader reads the file of the export.  The C entry refuses one character
// more.  The table refuses an internal name that starts with a zero, so only
// a Sanitized name that no validator made puts an empty name in the table.
// The export of a test build refuses such a name, because the loader refuses
// an empty name: the export gives 0 and writes no file.  A Release build has
// no such check, so the case of the planted name runs only in a test build.
// The old export wrote the file with the length 0, and the old C entry
// refused each name past 256 characters.
void test_export_writes_only_names_that_the_loader_takes(CrucibleHandle handle) {
    // Each text holds its characters and the zero that ends a C text.
    ::fixy::FixedText<crucible::SCHEMA_NAME_MAX + 1> longest{};
    ::fixy::FixedText<crucible::SCHEMA_NAME_MAX + 2> too_long{};
    for (std::size_t character = 0; character < crucible::SCHEMA_NAME_MAX; ++character)
        EXPECT(longest.append('n').is_ok() && too_long.append('n').is_ok(), "each text holds the characters");
    EXPECT(longest.append('\0').is_ok() && too_long.append('n').is_ok() && too_long.append('\0').is_ok(),
           "each text holds its end");
    const ::fixy::CText longest_name = ::fixy::mint_c_text(longest.view()).expect("the text ends with its zero");
    const ::fixy::CText too_long_name = ::fixy::mint_c_text(too_long.view()).expect("the text ends with its zero");
    EXPECT(register_code(handle, kLongSchema, ::foundation::core::foreign_c_str(longest_name))
               == CRUCIBLE_SCHEMA_NAME_REGISTERED,
           "the C entry takes a name of SCHEMA_NAME_MAX characters");
    EXPECT(register_code(handle, kTooLongSchema, ::foundation::core::foreign_c_str(too_long_name))
               == CRUCIBLE_SCHEMA_NAME_REFUSED,
           "the C entry refuses a name of one character past SCHEMA_NAME_MAX");

    // A relative path reads the current directory of the process, so the C
    // entry refuses it and writes no file.  With no vessel root, the binary
    // directory of the test is beneath no root of the export, so the C entry
    // refuses it too.
    EXPECT(export_result(handle, ::foundation::core::foreign_c_str(kExportName)).is_written == 0,
           "the export refuses a relative path");
    EXPECT(export_result(handle, ::foundation::core::foreign_c_str(kExportFile.c_text()), nullptr).is_written == 0,
           "the export refuses a path beneath no root");
    EXPECT(!export_file_exists(), "an export beneath no root writes no file");
    EXPECT(export_result(handle, ::foundation::core::foreign_c_str(kExportFile.c_text())).is_written == 1,
           "the export writes the longest name");
    EXPECT(export_file_holds(long_name_record()), "the file holds the hash, the length and the longest name");
    EXPECT(loads_export_file(), "the loader reads the file of the export");
    remove_export_file();

    // The tables are process-wide, so the export of the library reads a name
    // that this binary registers.  The global table is sealed, so the name
    // goes to the late table.  The test door skips sanitize_schema_name,
    // which refuses a name that holds a zero.
    constexpr crucible::VigilFgCtx kForeground = ::foundation::effects::testing::foreground<crucible::Vigil>();
    if (kExportChecksNames) {
        ::fixy::FixedText<8> leading_zero{};
        EXPECT(leading_zero.append('\0').is_ok() && leading_zero.append('a').is_ok()
                   && leading_zero.append('b').is_ok(),
               "the text holds a zero and two letters");
        EXPECT(leading_zero.size() == 3, "the view of the name holds the zero");
        const crucible::SanitizedSchemaName unchecked =
            crucible::mint_planted_schema_name(kTest, crucible::SchemaHash{kEmptyStoredSchema}, leading_zero.view());
        EXPECT(crucible::register_schema_name(kForeground, unchecked).is_ok(), "the table takes the Sanitized name");
        const auto stored = crucible::schema_name(crucible::SchemaHash{kEmptyStoredSchema});
        const bool is_stored_empty = stored.match(
            [](crucible::InternedSchemaName const& found) noexcept { return found.value().view().size() == 0; },
            [] noexcept { return false; });
        EXPECT(is_stored_empty, "the table keeps the Sanitized name as an empty name");

        EXPECT(export_result(handle, ::foundation::core::foreign_c_str(kExportFile.c_text())).is_written == 0,
               "the export of a test build refuses an empty name");
        EXPECT(!export_file_exists(), "a refused export writes no file");
    }

    // A table with no such name exports again.  The late table takes more
    // names than the 1024 of two tables of SCHEMA_TABLE_CAP names, the export
    // writes each of them, and the loader reads the file.  The old late table
    // gave the full refusal to the 513th name, and the old loader refused a
    // name table of more than 1024 names.
    crucible::late_schema_table.clear(
        crucible::TableReopen<crucible::LateSchemaTable>{::foundation::effects::testing::test()});
    constexpr uint32_t kLateNames = 2 * crucible::SCHEMA_TABLE_CAP + 76;
    constexpr uint64_t kFirstLateHash = 0x1A7E000000000000ULL;
    for (uint32_t index = 0; index < kLateNames; ++index) {
        ::fixy::FixedText<32> name{};
        static_cast<void>(::fixy::format(name, "aten::late_{}", index).expect("the name fits in its text"));
        const crucible::SchemaHash hash{kFirstLateHash + index};
        const crucible::SanitizedSchemaName late_name =
            crucible::sanitize_schema_name(hash, ::fixy::mint_tagged<::fixy::tags::source::ABIBoundary>(name.view()))
                .expect("each name of the case passes the validator");
        EXPECT(crucible::register_schema_name(kForeground, late_name).is_ok(), "the late table takes each name");
    }
    EXPECT(export_result(handle, ::foundation::core::foreign_c_str(kExportFile.c_text())).is_written == 1,
           "the export writes a table of valid names");
    EXPECT(loads_export_file(), "the loader reads a table of more than 1024 names");
    remove_export_file();
    crucible::late_schema_table.clear(
        crucible::TableReopen<crucible::LateSchemaTable>{::foundation::effects::testing::test()});
}

// The export folds the flush and the counts of the status into its result.
// A relative path writes no file, and the flush and the counts still come
// back.  The counts are those of crucible_read_status after the flush: the
// ops of the active region, 0 with no region, and the iterations of the
// background.
void test_export_folds_the_status(CrucibleHandle handle, RegionPhase phase) {
    const CrucibleExportResult result = export_result(handle, ::foundation::core::foreign_c_str(kExportName));
    EXPECT(result.is_flushed == 1 && result.is_written == 0, "the export flushes, and writes no relative path");
    EXPECT((result.num_ops == 0) == (phase == RegionPhase::NoRegion), "the export counts the ops of the region");
    bool is_read = false;
    for (const CrucibleStatus& status : status_of(handle)) {
        is_read = true;
        EXPECT(result.num_ops == status.active_num_ops && result.bg_iterations == status.bg_iterations,
               "the counts of the export are the counts of the status after the flush");
        EXPECT(uint64_t{status.periodicity_boundaries} + status.forward_mark_boundaries + status.step_mark_boundaries
                   == status.bg_iterations,
               "after the flush, each iteration of the background has one source");
        EXPECT(phase != RegionPhase::NoRegion || status.replay_cursor == 0, "with no region, the replay cursor is 0");
    }
    EXPECT(is_read, "the status of the live handle reads");
}

// The plan of a schema holds what the three single entries give: the hash of
// crucible_hash_string, the code of crucible_register_schema_name, and the
// bit of each position below 32 that crucible_is_structural_scalar names.
// aten::arange.start names its positions 0 and 1, and aten::add.Tensor none.
// A null block or a null name is refused, and a refusal writes nothing.
void test_schema_plans(CrucibleHandle handle) {
    for (const char* const name :
         ::fixy::FixedArray<const char*, 5>{"aten::arange.start", "aten::arange.start_step", "aten::pow.Tensor_Scalar",
                                            "aten::linalg_vector_norm", "aten::add.Tensor"}) {
        CrucibleSchemaPlan plan{.name = name, .schema_hash = 0, .structural_positions = 0, .name_result = 7};
        EXPECT(plan_status(handle, plan) == CRUCIBLE_HANDLE_LIVE, "the plan of a live handle is live");
        uint32_t structural_positions = 0;
        for (uint32_t position = 0; position < 32; ++position)
            if (crucible_is_structural_scalar(plan.schema_hash, position) != 0)
                structural_positions |= uint32_t{1} << position;
        EXPECT(plan.schema_hash == crucible_hash_string(name) && plan.schema_hash != 0,
               "the plan gives the hash of crucible_hash_string");
        EXPECT(plan.name_result == CRUCIBLE_SCHEMA_NAME_REGISTERED
                   && register_code(handle, plan.schema_hash, name) == CRUCIBLE_SCHEMA_NAME_REGISTERED,
               "the plan registers the name, and the single entry finds it registered");
        EXPECT(plan.structural_positions == structural_positions,
               "the plan gives the bit of each structural position of the single entry");
    }
    CrucibleSchemaPlan arange{
        .name = "aten::arange.start", .schema_hash = 0, .structural_positions = 0, .name_result = 0};
    EXPECT(plan_status(handle, arange) == CRUCIBLE_HANDLE_LIVE && arange.structural_positions == 0b11,
           "aten::arange.start has the structural positions 0 and 1");
    CrucibleSchemaPlan empty{.name = "", .schema_hash = 0, .structural_positions = 0, .name_result = 0};
    EXPECT(plan_status(handle, empty) == CRUCIBLE_HANDLE_LIVE && empty.name_result == CRUCIBLE_SCHEMA_NAME_REFUSED,
           "the plan of an empty name gives the code REFUSED of the registration");
    CrucibleSchemaPlan unnamed{.name = nullptr, .schema_hash = 7, .structural_positions = 7, .name_result = 7};
    EXPECT(crucible_plan_schema(handle, nullptr) == CRUCIBLE_HANDLE_REFUSED, "a plan with no block is refused");
    EXPECT(plan_status(handle, unnamed) == CRUCIBLE_HANDLE_REFUSED && unnamed.schema_hash == 7
               && unnamed.structural_positions == 7 && unnamed.name_result == 7,
           "a plan with no name is refused, and writes nothing");
}

// The pairs of a handle with no region, from create to destroy.
void test_pairs_with_no_region() {
    const CrucibleHandle handle = create_vigil();
    if (handle == 0) {
        EXPECT(handle != 0, "crucible_create gives a handle for the eager word 0");
        return;
    }
    test_dispatch_pairs(handle);
    test_schema_plans(handle);
    test_out_pairs(handle, RegionPhase::NoRegion);
    test_export_folds_the_status(handle, RegionPhase::NoRegion);
    EXPECT(destroy_vigil(handle) == CRUCIBLE_HANDLE_LIVE, "the holder destroys its Vigil");
}

// The handle is outside data, so each entry checks it and gives a status.  A
// destroyed handle, the handle 0 and a forged word give STALE from each entry,
// and no entry reads the Vigil, writes an out value or ends the process.  The
// old handle was the address of the Vigil, so a query of the handle 0 ended
// the process and a second destroy freed the Vigil two times.
void test_stale_handles() {
    CrucibleHandle out_handle = 0;
    EXPECT(crucible_create(0, &kDefaultConfiguration, nullptr) == CRUCIBLE_HANDLE_REFUSED,
           "a create with no out pointer is refused");
    EXPECT(crucible_create(1U << 31, &kDefaultConfiguration, &out_handle) == CRUCIBLE_HANDLE_REFUSED && out_handle == 0,
           "a create of an eager word that EagerNumerics does not name is refused, and writes no handle");
    const CrucibleHandle handle = create_vigil();
    EXPECT(handle != 0, "crucible_create gives a handle for the eager word 0");
    CrucibleStatus status{};
    status.foreign_ops = 7;
    EXPECT(crucible_read_status(handle, nullptr) == CRUCIBLE_HANDLE_REFUSED, "a query with no out pointer is refused");
    EXPECT(crucible_read_status(handle, &status) == CRUCIBLE_HANDLE_LIVE && status.is_compiled == 0
               && status.compiled_iterations == 0 && status.diverged_count == 0 && status.active_num_ops == 0
               && status.lost_forwards == 0 && status.recording_pauses == 0 && status.recording_pause_ns == 0
               && status.longest_pause_ns == 0 && status.limited_pauses == 0 && status.iterations_left_out == 0
               && status.iterations_past_log == 0 && status.foreign_ops == 0,
           "a query of the live handle writes each field of the block, its last word too");
    EXPECT(status.metalog_capacity == crucible::MetaLog::DEFAULT_CAPACITY && status.metalog_refused_ops == 0
               && status.metalog_refused_records == 0 && status.metalog_refused_tails == 0
               && status.metalog_populate_refusals == 0 && status.ring_drops == 0
               && status.last_forward == CRUCIBLE_FORWARD_WHOLE,
           "a new Vigil holds a log of the default budget, and the block counts no refusal and no drop");
    EXPECT(destroy_vigil(handle) == CRUCIBLE_HANDLE_LIVE, "the first destroy ends the Vigil");

    const CrucibleHandle forged = handle + (uint64_t{1} << 32);
    for (const CrucibleHandle stale : ::fixy::FixedArray<CrucibleHandle, 3>{handle, CrucibleHandle{0}, forged}) {
        uint32_t flag = 7;
        CrucibleStatus stale_status{};
        stale_status.diverged_count = 7;
        stale_status.is_compiled = 7;
        EXPECT(destroy_vigil(stale) == CRUCIBLE_HANDLE_STALE, "a destroy of a stale handle frees nothing");
        EXPECT(crucible_release_claim(stale) == CRUCIBLE_HANDLE_STALE, "a release of a stale handle is stale");
        EXPECT(crucible_read_status(stale, &stale_status) == CRUCIBLE_HANDLE_STALE && stale_status.is_compiled == 7
                   && stale_status.diverged_count == 7,
               "a status of a stale handle writes no out value");
        CrucibleSchemaPlan stale_plan{
            .name = "aten::add.Tensor", .schema_hash = 7, .structural_positions = 0, .name_result = 0};
        EXPECT(plan_status(stale, stale_plan) == CRUCIBLE_HANDLE_STALE && stale_plan.schema_hash == 7,
               "a plan of a stale handle writes no out value");
        EXPECT(crucible_flush(stale, &flag) == CRUCIBLE_HANDLE_STALE, "a flush of a stale handle is stale");
        EXPECT(crucible_observe_eager_numerics(stale, 0) == CRUCIBLE_HANDLE_STALE, "an eager word of a stale handle");
        EXPECT(slots_of(stale, nullptr, 0) == kRefused, "the slots of a stale handle are refused");
        const CrucibleDispatchResult result = crucible_dispatch_op(stale, kAddSchema, 0, 0, nullptr, 0);
        EXPECT(result.action == CRUCIBLE_ACTION_REFUSED && result.handle_status == CRUCIBLE_HANDLE_STALE,
               "a dispatch of a stale handle is refused with the status STALE");
    }
}

// The pairs of the out arrays of a handle that replays a region.  A loop of
// two ops over three tensors runs until the Vigil replays its region.  The
// records of the loop are the same in each iteration.
void test_pairs_with_a_region() {
    const CrucibleHandle handle = create_vigil();
    if (handle == 0) {
        EXPECT(handle != 0, "crucible_create gives a handle for the eager word 0");
        return;
    }
    const LoopRecords loop{
        .scale = {record_at(crucible::SyntheticAddress{0x10000}), record_at(crucible::SyntheticAddress{0x20000})},
        .add = {record_at(crucible::SyntheticAddress{0x20000}), record_at(crucible::SyntheticAddress{0x30000})}};
    bool is_compiled = false;
    for (int iteration = 0; iteration < kMaxIterations && !is_compiled; ++iteration) {
        run_iteration(handle, loop);
        is_compiled = compiled_of(handle) == 1;
        uint32_t is_flushed = 0;
        if (!is_compiled) static_cast<void>(crucible_flush(handle, &is_flushed));
    }
    EXPECT(is_compiled, "the loop of the C entries replays a region");
    if (is_compiled) test_out_pairs(handle, RegionPhase::Active);
    if (is_compiled) test_export_folds_the_status(handle, RegionPhase::Active);
    if (is_compiled) test_export_writes_only_names_that_the_loader_takes(handle);
    EXPECT(destroy_vigil(handle) == CRUCIBLE_HANDLE_LIVE, "the holder destroys its Vigil");
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Count records of their own addresses.
template <std::size_t Count>
[[nodiscard]] ::fixy::FixedArray<CrucibleMeta, Count> records_of_many() noexcept {
    ::fixy::FixedArray<CrucibleMeta, Count> records{};
    for (::fixy::Index<Count> position : ::fixy::FixedArray<CrucibleMeta, Count>::indices())
        records.set(position, record_at(crucible::SyntheticAddress{0x300000 + 0x1000 * position.raw()}));
    return records;
}

// An op with more records than the record stack has slots.  The counts of the
// caller must add up to its records.  Counts that name more of them than the array
// holds read none past it: each array has its exact size, so AddressSanitizer
// reports such a read.
void test_counts_past_the_record_stack() {
    constexpr uint16_t kPastTheStack = crucible::kStackRecords + 1;
    const CrucibleHandle handle = create_vigil();
    const auto many = records_of_many<kPastTheStack>();
    EXPECT(action_of_op(handle, kPastTheStack - 1, 1, many) == CRUCIBLE_ACTION_RECORD,
           "an op with one record more than the record stack records");
    EXPECT(action_of_op(handle, kPastTheStack, 1, many) == CRUCIBLE_ACTION_REFUSED,
           "counts that name one record more than the array holds are refused");
    EXPECT(action_of_op(handle, 2, 1, many) == CRUCIBLE_ACTION_REFUSED,
           "counts that name fewer records than the array holds are refused");
    EXPECT(action_of_op(handle, 200, 1, records_of_many<2>()) == CRUCIBLE_ACTION_REFUSED,
           "counts of many records beside an array of two are refused");
    EXPECT(destroy_vigil(handle) == CRUCIBLE_HANDLE_LIVE, "the holder destroys its Vigil");
}

// The create takes the record of the configuration of the Vigil, and it
// refuses a null record and each record that breaks its rule
// (record_cases).  A refused create writes no handle and makes no Vigil.
void test_create_takes_the_record_of_the_configuration() {
    EXPECT(is_create_as_expected(CRUCIBLE_HANDLE_REFUSED, create_of_no_record()),
           "a create with no record of the configuration is refused");
    ::fixy::FixedText<kLongPathBytes> const path = long_path_text();
    ::fixy::CText const long_path = ::fixy::mint_c_text(path.view()).expect("the long path ends with its zero");
    ::fixy::FixedArray<RecordCase, 14> const cases = record_cases(long_path);
    for (RecordCase const& item : cases.view()) {
        EXPECT(is_create_as_expected(item.expected, create_of_case(item)), item.label);
    }
}

}  // namespace

int main() {
    test_create_takes_the_record_of_the_configuration();
    test_counts_past_the_record_stack();
    test_pairs_with_no_region();
    test_stale_handles();
    test_pairs_with_a_region();
    if (g_failures != 0) {
        ::fixy::report(::fixy::Sink::Err, "test_vessel_c_entries: FAIL ({})\n", g_failures);
        return EXIT_FAILURE;
    }
    ::fixy::check::pass(kTest, "test_vessel_c_entries: PASS\n");
    return EXIT_SUCCESS;
}
