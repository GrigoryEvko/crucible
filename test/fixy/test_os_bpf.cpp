// The bpf door, against the header of the kernel and the kernel itself.
//
// The header of the bpf door holds the words of <linux/bpf.h> and the parts of
// union bpf_attr that it fills, with no include of the kernel header.  This
// file compares each word and each offset with the kernel header, and it shows
// that a write that is not one entry of its map makes no call.  Then it
// makes the objects of the door: type records, a typed array map, a hash map,
// a freeze, a program that the verifier accepts and one that it refuses, and a
// run.  A process with no CAP_BPF in its effective set makes none of them, and
// the test then prints one skip line for that part and passes.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <foundation/effects/Effect.h>

#include <linux/bpf.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../perf_capabilities.h"

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;
namespace core = foundation::core;
using Errno = foundation::os::Errno;

using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

// The words of the door are the words of the kernel header.
static_assert(bpf::detail::kMapCreate == BPF_MAP_CREATE);
static_assert(bpf::detail::kMapLookupElement == BPF_MAP_LOOKUP_ELEM);
static_assert(bpf::detail::kMapUpdateElement == BPF_MAP_UPDATE_ELEM);
static_assert(bpf::detail::kProgramLoad == BPF_PROG_LOAD);
static_assert(bpf::detail::kProgramTestRun == BPF_PROG_TEST_RUN);
static_assert(bpf::detail::kRawTracepointOpen == BPF_RAW_TRACEPOINT_OPEN);
static_assert(bpf::detail::kTypeInfoLoad == BPF_BTF_LOAD);
static_assert(bpf::detail::kMapFreeze == BPF_MAP_FREEZE);
static_assert(bpf::detail::kNameBytes == BPF_OBJ_NAME_LEN);
static_assert(bpf::detail::kSleepable == BPF_F_SLEEPABLE);
static_assert(std::to_underlying(bpf::MapType::hash) == BPF_MAP_TYPE_HASH);
static_assert(std::to_underlying(bpf::MapType::array) == BPF_MAP_TYPE_ARRAY);
static_assert(std::to_underlying(bpf::MapType::stack_trace) == BPF_MAP_TYPE_STACK_TRACE);
static_assert(std::to_underlying(bpf::MapType::lru_hash) == BPF_MAP_TYPE_LRU_HASH);
static_assert(std::to_underlying(bpf::UntypedMapType::hash) == BPF_MAP_TYPE_HASH);
static_assert(std::to_underlying(bpf::UntypedMapType::array) == BPF_MAP_TYPE_ARRAY);
static_assert(std::to_underlying(bpf::UntypedMapType::percpu_hash) == BPF_MAP_TYPE_PERCPU_HASH);
static_assert(std::to_underlying(bpf::UntypedMapType::percpu_array) == BPF_MAP_TYPE_PERCPU_ARRAY);
static_assert(std::to_underlying(bpf::UntypedMapType::stack_trace) == BPF_MAP_TYPE_STACK_TRACE);
static_assert(std::to_underlying(bpf::UntypedMapType::lru_hash) == BPF_MAP_TYPE_LRU_HASH);
static_assert(bpf::is_per_cpu(bpf::UntypedMapType::percpu_hash) && bpf::is_per_cpu(bpf::UntypedMapType::percpu_array));
static_assert(!bpf::is_per_cpu(bpf::UntypedMapType::hash) && !bpf::is_per_cpu(bpf::UntypedMapType::array));
static_assert(!bpf::is_per_cpu(bpf::UntypedMapType::stack_trace) && !bpf::is_per_cpu(bpf::UntypedMapType::lru_hash));
static_assert(std::to_underlying(bpf::MapFlags::no_prealloc) == BPF_F_NO_PREALLOC);
static_assert(std::to_underlying(bpf::MapFlags::read_only_program) == BPF_F_RDONLY_PROG);
static_assert(std::to_underlying(bpf::MapFlags::mappable) == BPF_F_MMAPABLE);
static_assert(std::to_underlying(bpf::ProgramType::sched_cls) == BPF_PROG_TYPE_SCHED_CLS);
static_assert(std::to_underlying(bpf::ProgramType::tracepoint) == BPF_PROG_TYPE_TRACEPOINT);
static_assert(std::to_underlying(bpf::ProgramType::xdp) == BPF_PROG_TYPE_XDP);
static_assert(std::to_underlying(bpf::ProgramType::perf_event) == BPF_PROG_TYPE_PERF_EVENT);
static_assert(std::to_underlying(bpf::ProgramType::sock_ops) == BPF_PROG_TYPE_SOCK_OPS);
static_assert(std::to_underlying(bpf::ProgramType::sk_msg) == BPF_PROG_TYPE_SK_MSG);
static_assert(std::to_underlying(bpf::ProgramType::tracing) == BPF_PROG_TYPE_TRACING);
static_assert(std::to_underlying(bpf::ProgramType::syscall) == BPF_PROG_TYPE_SYSCALL);
static_assert(std::to_underlying(bpf::ExpectedAttach::raw_tracepoint) == BPF_TRACE_RAW_TP);
static_assert(std::to_underlying(bpf::UpdateFlag::any) == BPF_ANY);
static_assert(std::to_underlying(bpf::UpdateFlag::only_new) == BPF_NOEXIST);
static_assert(std::to_underlying(bpf::UpdateFlag::only_existing) == BPF_EXIST);
static_assert(sizeof(bpf::Instruction) == sizeof(::bpf_insn));

// Each record of the door has the offsets of the fields of union bpf_attr.
using CreateRecord = bpf::detail::MapCreateAttributes;
static_assert(offsetof(CreateRecord, map_type) == offsetof(::bpf_attr, map_type));
static_assert(offsetof(CreateRecord, key_size) == offsetof(::bpf_attr, key_size));
static_assert(offsetof(CreateRecord, value_size) == offsetof(::bpf_attr, value_size));
static_assert(offsetof(CreateRecord, max_entries) == offsetof(::bpf_attr, max_entries));
static_assert(offsetof(CreateRecord, map_flags) == offsetof(::bpf_attr, map_flags));
static_assert(offsetof(CreateRecord, map_name) == offsetof(::bpf_attr, map_name));
static_assert(offsetof(CreateRecord, btf_fd) == offsetof(::bpf_attr, btf_fd));
static_assert(offsetof(CreateRecord, btf_key_type_id) == offsetof(::bpf_attr, btf_key_type_id));
static_assert(offsetof(CreateRecord, btf_value_type_id) == offsetof(::bpf_attr, btf_value_type_id));
using ElementRecord = bpf::detail::MapElementAttributes;
static_assert(offsetof(ElementRecord, map_fd) == offsetof(::bpf_attr, map_fd));
static_assert(offsetof(ElementRecord, key) == offsetof(::bpf_attr, key));
static_assert(offsetof(ElementRecord, value) == offsetof(::bpf_attr, value));
static_assert(offsetof(ElementRecord, flags) == offsetof(::bpf_attr, flags));
using TypeInfoRecord = bpf::detail::TypeInfoLoadAttributes;
static_assert(offsetof(TypeInfoRecord, btf) == offsetof(::bpf_attr, btf));
static_assert(offsetof(TypeInfoRecord, btf_log_buf) == offsetof(::bpf_attr, btf_log_buf));
static_assert(offsetof(TypeInfoRecord, btf_size) == offsetof(::bpf_attr, btf_size));
static_assert(offsetof(TypeInfoRecord, btf_log_size) == offsetof(::bpf_attr, btf_log_size));
static_assert(offsetof(TypeInfoRecord, btf_log_level) == offsetof(::bpf_attr, btf_log_level));
using LoadRecord = bpf::detail::ProgramLoadAttributes;
static_assert(offsetof(LoadRecord, prog_type) == offsetof(::bpf_attr, prog_type));
static_assert(offsetof(LoadRecord, insn_cnt) == offsetof(::bpf_attr, insn_cnt));
static_assert(offsetof(LoadRecord, insns) == offsetof(::bpf_attr, insns));
static_assert(offsetof(LoadRecord, license) == offsetof(::bpf_attr, license));
static_assert(offsetof(LoadRecord, log_level) == offsetof(::bpf_attr, log_level));
static_assert(offsetof(LoadRecord, log_size) == offsetof(::bpf_attr, log_size));
static_assert(offsetof(LoadRecord, log_buf) == offsetof(::bpf_attr, log_buf));
static_assert(offsetof(LoadRecord, prog_name) == offsetof(::bpf_attr, prog_name));
static_assert(offsetof(LoadRecord, expected_attach_type) == offsetof(::bpf_attr, expected_attach_type));
static_assert(offsetof(LoadRecord, prog_btf_fd) == offsetof(::bpf_attr, prog_btf_fd));
static_assert(offsetof(LoadRecord, func_info_rec_size) == offsetof(::bpf_attr, func_info_rec_size));
static_assert(offsetof(LoadRecord, func_info) == offsetof(::bpf_attr, func_info));
static_assert(offsetof(LoadRecord, func_info_cnt) == offsetof(::bpf_attr, func_info_cnt));
static_assert(offsetof(LoadRecord, line_info_rec_size) == offsetof(::bpf_attr, line_info_rec_size));
static_assert(offsetof(LoadRecord, line_info) == offsetof(::bpf_attr, line_info));
static_assert(offsetof(LoadRecord, line_info_cnt) == offsetof(::bpf_attr, line_info_cnt));
static_assert(offsetof(LoadRecord, attach_btf_id) == offsetof(::bpf_attr, attach_btf_id));
using RawRecord = bpf::detail::RawTracepointAttributes;
static_assert(offsetof(RawRecord, name) == offsetof(::bpf_attr, raw_tracepoint.name));
static_assert(offsetof(RawRecord, prog_fd) == offsetof(::bpf_attr, raw_tracepoint.prog_fd));
using RunRecord = bpf::detail::TestRunAttributes;
static_assert(offsetof(RunRecord, prog_fd) == offsetof(::bpf_attr, test.prog_fd));
static_assert(offsetof(RunRecord, retval) == offsetof(::bpf_attr, test.retval));
static_assert(offsetof(RunRecord, ctx_size_in) == offsetof(::bpf_attr, test.ctx_size_in));
static_assert(offsetof(RunRecord, ctx_size_out) == offsetof(::bpf_attr, test.ctx_size_out));
static_assert(offsetof(RunRecord, ctx_in) == offsetof(::bpf_attr, test.ctx_in));
static_assert(offsetof(RunRecord, ctx_out) == offsetof(::bpf_attr, test.ctx_out));

// The type records of one type, int of 4 bytes: the header of 24 bytes, one
// record of 16 bytes, and the strings "" and "int".
inline constexpr std::size_t kIntRecordsBytes = 24 + 16 + 5;
[[nodiscard]] constexpr core::FixedArray<std::byte, kIntRecordsBytes> int_records() noexcept {
    return core::FixedArray<std::byte, kIntRecordsBytes>{
        std::byte{0x9F}, std::byte{0xEB}, std::byte{1},   std::byte{0},  // magic, version, flags
        std::byte{24},   std::byte{0},    std::byte{0},   std::byte{0},  // hdr_len
        std::byte{0},    std::byte{0},    std::byte{0},   std::byte{0},  // type_off
        std::byte{16},   std::byte{0},    std::byte{0},   std::byte{0},  // type_len
        std::byte{16},   std::byte{0},    std::byte{0},   std::byte{0},  // str_off
        std::byte{5},    std::byte{0},    std::byte{0},   std::byte{0},  // str_len
        std::byte{1},    std::byte{0},    std::byte{0},   std::byte{0},  // name_off: "int"
        std::byte{0},    std::byte{0},    std::byte{0},   std::byte{1},  // info: kind INT
        std::byte{4},    std::byte{0},    std::byte{0},   std::byte{0},  // size: 4 bytes
        std::byte{32},   std::byte{0},    std::byte{0},   std::byte{1},  // 32 bits, signed
        std::byte{0},    std::byte{'i'},  std::byte{'n'}, std::byte{'t'}, std::byte{0},
    };
}

// The program r0 = 7; exit, and the program exit, which reads r0 unset.
inline constexpr core::FixedArray<bpf::Instruction, 2> kReturnSeven{
    bpf::Instruction{.opcode = 0xB7, .registers = 0x00, .offset = 0, .immediate = 7},
    bpf::Instruction{.opcode = 0x95, .registers = 0x00, .offset = 0, .immediate = 0},
};
inline constexpr core::FixedArray<bpf::Instruction, 1> kExitOnly{
    bpf::Instruction{.opcode = 0x95, .registers = 0x00, .offset = 0, .immediate = 0},
};

// True when a make gave its object.  The object ends here, and its handle
// closes the descriptor.
template <class Handle, class Error>
[[nodiscard]] bool gives_object(core::Result<::fixy::Linear<Handle>, Error>&& made) noexcept {
    return std::move(made).match(
        [](::fixy::Linear<Handle> held) noexcept {
            Handle const handle = std::move(held).consume();
            return handle.is_open();
        },
        [](Error) noexcept { return false; });
}

void test_type_records() {
    IoBlockCtx const ctx{eff::testing::test()};
    core::FixedText<4096> log{};
    core::FixedArray<std::byte, kIntRecordsBytes> const records = int_records();
    CRUCIBLE_TEST_ASSERT(kTest, gives_object(bpf::mint_bpf_type_info(ctx, records.view(), log)));
    // A blob with a wrong magic word is refused, with the error of the kernel.
    core::FixedArray<std::byte, kIntRecordsBytes> broken = int_records();
    broken.set(core::index<0>(), std::byte{0});
    CRUCIBLE_TEST_ASSERT(kTest, !gives_object(bpf::mint_bpf_type_info(ctx, broken.view(), log)));
    ::fixy::check::pass(kTest, "  test_type_records: PASSED\n");
}

// The shape of a map of bytes of the type type, with one entry, a key of 4
// bytes and a value of 16 bytes.
[[nodiscard]] bpf::UntypedMapShape shape_of_bytes(bpf::UntypedMapType type) noexcept {
    return bpf::UntypedMapShape{.type = type,
                                .entries = bpf::EntryCount{1},
                                .name = "door_bytes",
                                .key_bytes = core::ByteCount{4},
                                .value_bytes = core::ByteCount{16}};
}

// The error of a write of a key of KeyBytes and a value of ValueBytes bytes
// into map.  A write with no error ends the test.
template <std::size_t KeyBytes, std::size_t ValueBytes>
[[nodiscard]] Errno write_error(IoBlockCtx const& ctx, bpf::UntypedMap const& map) noexcept {
    core::FixedArray<std::byte, KeyBytes> const key{};
    core::FixedArray<std::byte, ValueBytes> const value{};
    return bpf::update_bpf_map_bytes(ctx, map, key.view(), value.view()).err().expect("the door refuses the write");
}

// The kernel reads as many bytes for a write as the map says, and one value for
// each possible CPU for a per-CPU map.  So the door refuses a write of another
// size and each write of a per-CPU map, and it makes no call.  The map here is
// closed.  A write that reaches the descriptor gives ebadf, as the write of the
// right sizes shows, and the call comes after the descriptor.  So einval proves
// that no call was made, and the test needs no capability.
void test_refuses_a_write_of_other_bytes_with_no_call() {
    IoBlockCtx const ctx{eff::testing::test()};
    std::size_t per_cpu_types = 0;
    ::fixy::for_each_enumerator_text<bpf::UntypedMapType>(
        [&](bpf::UntypedMapType type, core::TextView /*name*/) noexcept {
            bpf::UntypedMap const closed{shape_of_bytes(type)};
            CRUCIBLE_TEST_ASSERT(kTest, !closed.is_open() && closed.type() == type);
            Errno const expected = bpf::is_per_cpu(type) ? Errno::einval : Errno::ebadf;
            CRUCIBLE_TEST_ASSERT(kTest, (write_error<4, 16>(ctx, closed)) == expected);
            CRUCIBLE_TEST_ASSERT(kTest, (write_error<4, 8>(ctx, closed)) == Errno::einval);
            CRUCIBLE_TEST_ASSERT(kTest, (write_error<4, 17>(ctx, closed)) == Errno::einval);
            CRUCIBLE_TEST_ASSERT(kTest, (write_error<3, 16>(ctx, closed)) == Errno::einval);
            per_cpu_types += bpf::is_per_cpu(type) ? 1U : 0U;
        });
    CRUCIBLE_TEST_ASSERT(kTest, per_cpu_types == 2);
    ::fixy::check::pass(kTest, "  test_refuses_a_write_of_other_bytes_with_no_call: PASSED\n");
}

void test_typed_maps() {
    IoBlockCtx const ctx{eff::testing::test()};
    bpf::MapShape const array{.type = bpf::MapType::array, .entries = bpf::EntryCount{4}, .name = "door_array"};
    auto map = bpf::mint_bpf_map<std::uint32_t, std::uint64_t>(ctx, array).expect("the make of the array").consume();
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map(ctx, map.ref(), std::uint32_t{2}, std::uint64_t{42}).is_ok());
    auto found = bpf::lookup_bpf_map(ctx, map.ref(), std::uint32_t{2}).expect("the lookup of the array");
    CRUCIBLE_TEST_ASSERT(kTest, std::move(found).value_or(0) == 42);
    // A key past the entries of an array is refused, with the error of the
    // kernel.
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map(ctx, map.ref(), std::uint32_t{9}, std::uint64_t{1}).is_err());
    // A frozen map refuses each write of the process.
    CRUCIBLE_TEST_ASSERT(kTest, bpf::freeze_bpf_map(ctx, map.ref()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map(ctx, map.ref(), std::uint32_t{1}, std::uint64_t{1}).is_err());

    // A hash map gives no value for a key that it does not hold.
    bpf::MapShape const hash{.type = bpf::MapType::hash, .entries = bpf::EntryCount{8}, .name = "door_hash"};
    auto hashed =
        bpf::mint_bpf_map<std::uint64_t, std::uint32_t>(ctx, hash).expect("the make of the hash map").consume();
    auto const missing = bpf::lookup_bpf_map(ctx, hashed.ref(), std::uint64_t{5}).expect("the lookup of the hash");
    CRUCIBLE_TEST_ASSERT(kTest, missing.is_none());
    CRUCIBLE_TEST_ASSERT(
        kTest,
        bpf::update_bpf_map(ctx, hashed.ref(), std::uint64_t{5}, std::uint32_t{9}, bpf::UpdateFlag::only_new).is_ok());
    CRUCIBLE_TEST_ASSERT(
        kTest,
        bpf::update_bpf_map(ctx, hashed.ref(), std::uint64_t{5}, std::uint32_t{9}, bpf::UpdateFlag::only_new).is_err());
    // A map of bytes takes a write of the sizes of its make.  A move takes the
    // descriptor, and the source stays the closed map of the same sizes.
    bpf::UntypedMap untyped = bpf::mint_untyped_bpf_map(ctx, shape_of_bytes(bpf::UntypedMapType::array))
                                  .expect("the make of the map of bytes")
                                  .consume();
    core::FixedArray<std::byte, 4> const zero{};
    core::FixedArray<std::byte, 16> const value{};
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map_bytes(ctx, untyped, zero.view(), value.view()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, (write_error<4, 8>(ctx, untyped)) == Errno::einval);
    bpf::UntypedMap const moved = std::move(untyped);
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map_bytes(ctx, moved, zero.view(), value.view()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, moved.key_bytes() == core::ByteCount{4} && moved.value_bytes() == core::ByteCount{16});
    // The door makes a per-CPU map of bytes for the programs of an object, and
    // it refuses the write of one value into it.
    bpf::UntypedMap const counters = bpf::mint_untyped_bpf_map(ctx, shape_of_bytes(bpf::UntypedMapType::percpu_array))
                                         .expect("the make of the per-CPU map")
                                         .consume();
    CRUCIBLE_TEST_ASSERT(kTest, counters.is_open() && (write_error<4, 16>(ctx, counters)) == Errno::einval);
    // A name of more than 15 characters is refused with no call.
    bpf::MapShape const long_name{
        .type = bpf::MapType::array, .entries = bpf::EntryCount{1}, .name = "a_name_too_long_"};
    CRUCIBLE_TEST_ASSERT(kTest, !gives_object(bpf::mint_bpf_map<std::uint32_t, std::uint32_t>(ctx, long_name)));
    ::fixy::check::pass(kTest, "  test_typed_maps: PASSED\n");
}

void test_programs() {
    IoBlockCtx const ctx{eff::testing::test()};
    core::FixedText<4096> log{};
    bpf::ProgramShape const seven{
        .type = bpf::ProgramType::syscall, .instructions = kReturnSeven.view(), .license = "GPL", .name = "door_seven"};
    auto program = bpf::mint_bpf_program(ctx, seven, log).expect("the load of the program").consume();
    std::uint64_t context = 0;
    auto run = bpf::run_bpf_program(ctx, program.ref(), context);
    CRUCIBLE_TEST_ASSERT(kTest, std::move(run).expect("the run of the program").returned == 7);

    // The verifier refuses a program that reads r0 before a write of it, and
    // the log tells why.
    bpf::ProgramShape const unset{
        .type = bpf::ProgramType::syscall, .instructions = kExitOnly.view(), .license = "GPL", .name = "door_unset"};
    CRUCIBLE_TEST_ASSERT(kTest, !gives_object(bpf::mint_bpf_program(ctx, unset, log)));
    CRUCIBLE_TEST_ASSERT(kTest, log.size() > 0);
    ::fixy::check::pass(kTest, "  test_programs: the refusal of the verifier: {}\n", log.view());

    // A syscall program names no tracepoint, so its attach to one is refused.
    CRUCIBLE_TEST_ASSERT(kTest, !gives_object(bpf::mint_bpf_raw_tracepoint_link(ctx, program.ref())));
    ::fixy::check::pass(kTest, "  test_programs: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_os_bpf:\n");
    test_refuses_a_write_of_other_bytes_with_no_call();
    if ((crucible::test::effective_capabilities() & crucible::test::perf_capabilities_detail::kBpf) == 0) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the objects of the bpf door: the process lacks CAP_BPF\n");
        return crucible::test::kSkippedExit;
    }
    test_type_records();
    test_typed_maps();
    test_programs();
    ::fixy::check::pass(kTest, "test_os_bpf: all PASSED\n");
    return 0;
}
