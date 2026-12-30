// The bpf door, against the header of the kernel and the kernel itself.
//
// The header of the bpf door holds the words of <linux/bpf.h> and the parts of
// union bpf_attr that it fills, with no include of the kernel header.  This
// file compares each word and each offset with the kernel header, and it shows
// that a write that is not one entry of its map makes no call.  Then it
// makes the objects of the door: type records, a typed array map, a hash map,
// a freeze, a program that the verifier accepts and one that it refuses, a run,
// and an attach to an event of the own thread.  A process with no CAP_BPF or no
// CAP_PERFMON in its effective set makes none of them, and the test then prints
// one skip line for that part and ends with the exit code of a skip.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/os/PerfEvent.h>
#include <fixy/os/Process.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/permissions/Permission.h>

#include <linux/bpf.h>
#include <linux/perf_event.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "../perf_capabilities.h"

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;
namespace core = foundation::core;
namespace os = foundation::os;
using Errno = os::Errno;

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
static_assert(bpf::detail::kLinkCreate == BPF_LINK_CREATE);
static_assert(bpf::detail::kObjectInfo == BPF_OBJ_GET_INFO_BY_FD);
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
static_assert(std::to_underlying(bpf::ProgramType::kprobe) == BPF_PROG_TYPE_KPROBE);
static_assert(std::to_underlying(bpf::ProgramType::sched_cls) == BPF_PROG_TYPE_SCHED_CLS);
static_assert(std::to_underlying(bpf::ProgramType::tracepoint) == BPF_PROG_TYPE_TRACEPOINT);
static_assert(std::to_underlying(bpf::ProgramType::xdp) == BPF_PROG_TYPE_XDP);
static_assert(std::to_underlying(bpf::ProgramType::perf_event) == BPF_PROG_TYPE_PERF_EVENT);
static_assert(std::to_underlying(bpf::ProgramType::sock_ops) == BPF_PROG_TYPE_SOCK_OPS);
static_assert(std::to_underlying(bpf::ProgramType::sk_msg) == BPF_PROG_TYPE_SK_MSG);
static_assert(std::to_underlying(bpf::ProgramType::tracing) == BPF_PROG_TYPE_TRACING);
static_assert(std::to_underlying(bpf::ProgramType::syscall) == BPF_PROG_TYPE_SYSCALL);
static_assert(std::to_underlying(bpf::ExpectedAttach::raw_tracepoint) == BPF_TRACE_RAW_TP);
static_assert(std::to_underlying(bpf::ExpectedAttach::many_functions) == BPF_TRACE_KPROBE_MULTI);
static_assert(std::to_underlying(bpf::ExpectedAttach::function_entries) == BPF_TRACE_FENTRY_MULTI);
static_assert(std::to_underlying(bpf::ExpectedAttach::function_exits) == BPF_TRACE_FEXIT_MULTI);
static_assert(std::to_underlying(bpf::FunctionSide::entry) == 0);
static_assert(std::to_underlying(bpf::FunctionSide::exit) == BPF_F_KPROBE_MULTI_RETURN);
static_assert(std::to_underlying(bpf::UpdateFlag::any) == BPF_ANY);
static_assert(std::to_underlying(bpf::UpdateFlag::only_new) == BPF_NOEXIST);
static_assert(std::to_underlying(bpf::UpdateFlag::only_existing) == BPF_EXIST);
static_assert(sizeof(bpf::Instruction) == sizeof(::bpf_insn));
static_assert(bpf::detail::kLoadImmediate64 == (BPF_LD | BPF_DW | BPF_IMM));
static_assert(bpf::detail::kCall == (BPF_JMP | BPF_CALL));
static_assert(bpf::detail::kSetProgramOfEvent == PERF_EVENT_IOC_SET_BPF);
static_assert(bpf::detail::kNamesMapNumber == BPF_PSEUDO_MAP_FD);
static_assert(bpf::detail::kNamesMapNumberByte == BPF_PSEUDO_MAP_VALUE);
static_assert(bpf::detail::kNamesKernelVariable == BPF_PSEUDO_BTF_ID);
static_assert(bpf::detail::kNamesMap == BPF_PSEUDO_MAP_IDX);
static_assert(bpf::detail::kNamesMapByte == BPF_PSEUDO_MAP_IDX_VALUE);
static_assert(bpf::detail::kNamesKernelFunction == BPF_PSEUDO_KFUNC_CALL);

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
static_assert(offsetof(LoadRecord, attach_btf_obj_fd) == offsetof(::bpf_attr, attach_btf_obj_fd));
static_assert(offsetof(LoadRecord, core_relo_cnt) == offsetof(::bpf_attr, core_relo_cnt));
static_assert(offsetof(LoadRecord, fd_array) == offsetof(::bpf_attr, fd_array));
using RawRecord = bpf::detail::RawTracepointAttributes;
static_assert(offsetof(RawRecord, name) == offsetof(::bpf_attr, raw_tracepoint.name));
static_assert(offsetof(RawRecord, prog_fd) == offsetof(::bpf_attr, raw_tracepoint.prog_fd));
using FunctionsRecord = bpf::detail::FunctionsLinkAttributes;
static_assert(offsetof(FunctionsRecord, prog_fd) == offsetof(::bpf_attr, link_create.prog_fd));
static_assert(offsetof(FunctionsRecord, target_fd) == offsetof(::bpf_attr, link_create.target_fd));
static_assert(offsetof(FunctionsRecord, attach_type) == offsetof(::bpf_attr, link_create.attach_type));
static_assert(offsetof(FunctionsRecord, flags) == offsetof(::bpf_attr, link_create.flags));
static_assert(offsetof(FunctionsRecord, side) == offsetof(::bpf_attr, link_create.kprobe_multi.flags));
static_assert(offsetof(FunctionsRecord, cnt) == offsetof(::bpf_attr, link_create.kprobe_multi.cnt));
static_assert(offsetof(FunctionsRecord, syms) == offsetof(::bpf_attr, link_create.kprobe_multi.syms));
static_assert(offsetof(FunctionsRecord, addrs) == offsetof(::bpf_attr, link_create.kprobe_multi.addrs));
static_assert(offsetof(FunctionsRecord, cookies) == offsetof(::bpf_attr, link_create.kprobe_multi.cookies));
using TracingRecord = bpf::detail::TracingLinkAttributes;
static_assert(offsetof(TracingRecord, prog_fd) == offsetof(::bpf_attr, link_create.prog_fd));
static_assert(offsetof(TracingRecord, target_fd) == offsetof(::bpf_attr, link_create.target_fd));
static_assert(offsetof(TracingRecord, attach_type) == offsetof(::bpf_attr, link_create.attach_type));
static_assert(offsetof(TracingRecord, flags) == offsetof(::bpf_attr, link_create.flags));
static_assert(offsetof(TracingRecord, ids) == offsetof(::bpf_attr, link_create.tracing_multi.ids));
static_assert(offsetof(TracingRecord, cookies) == offsetof(::bpf_attr, link_create.tracing_multi.cookies));
static_assert(offsetof(TracingRecord, cnt) == offsetof(::bpf_attr, link_create.tracing_multi.cnt));
using InfoRecord = bpf::detail::ObjectInfoAttributes;
static_assert(offsetof(InfoRecord, bpf_fd) == offsetof(::bpf_attr, info.bpf_fd));
static_assert(offsetof(InfoRecord, info_len) == offsetof(::bpf_attr, info.info_len));
static_assert(offsetof(InfoRecord, info) == offsetof(::bpf_attr, info.info));
static_assert(offsetof(bpf::detail::ProgramInfo, recursion_misses) == offsetof(::bpf_prog_info, recursion_misses));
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
[[nodiscard]] constexpr core::FixedArray<std::uint8_t, kIntRecordsBytes> int_records() noexcept {
    return core::FixedArray<std::uint8_t, kIntRecordsBytes>{
        std::uint8_t{0x9F}, std::uint8_t{0xEB}, std::uint8_t{1},   std::uint8_t{0},  // magic, version, flags
        std::uint8_t{24},   std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // hdr_len
        std::uint8_t{0},    std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // type_off
        std::uint8_t{16},   std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // type_len
        std::uint8_t{16},   std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // str_off
        std::uint8_t{5},    std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // str_len
        std::uint8_t{1},    std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // name_off: "int"
        std::uint8_t{0},    std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{1},  // info: kind INT
        std::uint8_t{4},    std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{0},  // size: 4 bytes
        std::uint8_t{32},   std::uint8_t{0},    std::uint8_t{0},   std::uint8_t{1},  // 32 bits, signed
        std::uint8_t{0},    std::uint8_t{'i'},  std::uint8_t{'n'}, std::uint8_t{'t'}, std::uint8_t{0},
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
    core::FixedArray<std::uint8_t, kIntRecordsBytes> const records = int_records();
    CRUCIBLE_TEST_ASSERT(kTest, gives_object(bpf::mint_bpf_type_info(ctx, records.view(), log)));
    // A blob with a wrong magic word is refused, with the error of the kernel.
    core::FixedArray<std::uint8_t, kIntRecordsBytes> broken = int_records();
    broken.set(core::index<0>(), std::uint8_t{0});
    CRUCIBLE_TEST_ASSERT(kTest, !gives_object(bpf::mint_bpf_type_info(ctx, broken.view(), log)));
    ::fixy::check::pass(kTest, "  test_type_records: PASSED\n");
}

// The refusal of the load of the program shape with log.  A load with no
// refusal ends the test.
template <std::size_t Capacity>
[[nodiscard]] bpf::LoadRefusal refusal_of(IoBlockCtx const& ctx, bpf::ProgramShape const& shape,
                                          core::FixedText<Capacity>& log) noexcept {
    core::Option<bpf::LoadRefusal> refusal = bpf::mint_bpf_program(ctx, shape, log)
                                                 .match(
                                                     [](::fixy::Linear<bpf::ProgramHandle> held) noexcept {
                                                         bpf::ProgramHandle const program = std::move(held).consume();
                                                         return core::Option<bpf::LoadRefusal>{};
                                                     },
                                                     [](bpf::LoadRefusal found) noexcept { return core::some(found); });
    return std::move(refusal).expect("the kernel refuses the program");
}

// The log of a load.  A good load takes a buffer that its log would not fit.  A
// refusal keeps the error of the kernel when the log is cut, and a refusal for
// which the kernel writes nothing leaves no character of an earlier log.
void test_logs() {
    IoBlockCtx const ctx{eff::testing::test()};
    core::FixedArray<std::uint8_t, kIntRecordsBytes> const records = int_records();
    core::FixedText<bpf::kMinimumLogBytes> short_log{};
    CRUCIBLE_TEST_ASSERT(kTest, gives_object(bpf::mint_bpf_type_info(ctx, records.view(), short_log)));
    CRUCIBLE_TEST_ASSERT(kTest, short_log.size() == 0);

    // The verifier prints a line for each instruction, and the last one reads r3,
    // which no instruction set.
    core::FixedArray<bpf::Instruction, 24> reads_unset{};
    for (std::size_t place = 0; place < 23; ++place) {
        reads_unset.set(core::Index<24>::check(place).expect("the place is inside the program"),
                        bpf::Instruction{.opcode = 0xB7, .registers = 0x00, .immediate = 1});
    }
    reads_unset.set(core::index<23>(), bpf::Instruction{.opcode = 0xBF, .registers = 0x30});
    bpf::ProgramShape const refused{.instructions = reads_unset.view(), .license = "GPL", .name = "door_refused"};
    core::FixedText<4096> long_log{};
    bpf::LoadRefusal const whole = refusal_of(ctx, refused, long_log);
    CRUCIBLE_TEST_ASSERT(kTest, whole.is_log_whole && long_log.size() > bpf::kMinimumLogBytes);
    bpf::LoadRefusal const cut = refusal_of(ctx, refused, short_log);
    CRUCIBLE_TEST_ASSERT(kTest, cut.error == whole.error && cut.error != Errno::enospc);
    CRUCIBLE_TEST_ASSERT(kTest, !cut.is_log_whole && short_log.size() != 0);

    // The kernel takes no space in a name, and it says so with no log.
    bpf::ProgramShape const named{.instructions = kReturnSeven.view(), .license = "GPL", .name = "no space"};
    bpf::LoadRefusal const silent = refusal_of(ctx, named, long_log);
    CRUCIBLE_TEST_ASSERT(kTest, silent.error == Errno::einval && silent.is_log_whole);
    CRUCIBLE_TEST_ASSERT(kTest, long_log.size() == 0);
    ::fixy::check::pass(kTest, "  test_logs: PASSED\n");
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
    core::FixedArray<std::uint8_t, KeyBytes> const key{};
    core::FixedArray<std::uint8_t, ValueBytes> const value{};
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
    core::FixedArray<std::uint8_t, 4> const zero{};
    core::FixedArray<std::uint8_t, 16> const value{};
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

// The load r1 = 0 of a 64-bit immediate, which names no object.
inline constexpr bpf::InstructionPair kPlainLoad{.first = {.opcode = 0x18, .registers = 0x01}, .second = {}};

// The program of a load of r1, r0 = *(u32 *)r1 and exit.
using ReadingProgram = core::FixedArray<bpf::Instruction, 4>;
[[nodiscard]] constexpr ReadingProgram program_that_reads(bpf::InstructionPair const& load) noexcept {
    return ReadingProgram{load.first, load.second, bpf::Instruction{.opcode = 0x61, .registers = 0x10},
                          bpf::Instruction{.opcode = 0x95}};
}

// The names of a load, and the instructions that hold no plain load.
void test_names_objects_in_a_load() {
    constexpr bpf::ProgramMapIndex kThird{2};
    bpf::InstructionPair const map = bpf::name_map(kPlainLoad, kThird).expect("the load names no object");
    CRUCIBLE_TEST_ASSERT(kTest, bpf::source_register_of(map.first) == BPF_PSEUDO_MAP_IDX);
    CRUCIBLE_TEST_ASSERT(kTest, map.first.registers == 0x51 && map.first.immediate == 2 && map.second.immediate == 0);
    bpf::InstructionPair const byte = bpf::name_map_byte(kPlainLoad, kThird, 12).expect("the load names no object");
    CRUCIBLE_TEST_ASSERT(kTest, byte.first.registers == 0x61 && byte.first.immediate == 2);
    CRUCIBLE_TEST_ASSERT(kTest, byte.second.immediate == 12 && byte.second.opcode == 0);
    bpf::InstructionPair const variable =
        bpf::name_kernel_variable(kPlainLoad, ::fixy::btf::TypeId{99}).expect("the load names no object");
    CRUCIBLE_TEST_ASSERT(kTest, variable.first.registers == 0x31 && variable.first.immediate == 99);

    // A load that names an object already, another instruction, and a second
    // half that is an instruction of its own.
    CRUCIBLE_TEST_ASSERT(kTest, bpf::name_map(map, kThird).is_none());
    CRUCIBLE_TEST_ASSERT(
        kTest, bpf::name_map(bpf::InstructionPair{.first = kReturnSeven.at(core::index<0>())}, kThird).is_none());
    CRUCIBLE_TEST_ASSERT(
        kTest,
        bpf::name_map(bpf::InstructionPair{.first = kPlainLoad.first, .second = kPlainLoad.first}, kThird).is_none());
    ::fixy::check::pass(kTest, "  test_names_objects_in_a_load: PASSED\n");
}

// maps for a program, with the proof for the release that added the index.  The
// refusals of the door need no kernel of that release.
[[nodiscard]] bpf::ProgramMaps maps_of_a_program(core::View<bpf::UntypedMapRef<bpf::map_rights> const> maps) noexcept {
    return bpf::ProgramMaps{os::mint_flag_admitted<os::KernelFlag::bpf_map_index>(os::KernelVersion{5, 14, 0})
                                .expect("Linux 5.14 reads the maps of a program by index"),
                            maps};
}

// The load of instructions with maps must give the error expected and no log.
template <std::size_t Count>
void expect_load_error(IoBlockCtx const& ctx, core::FixedArray<bpf::Instruction, Count> const& instructions,
                       bpf::ProgramMaps maps, Errno expected) noexcept {
    core::FixedText<4096> log{};
    bpf::ProgramShape const shape{
        .instructions = instructions.view(), .maps = maps, .license = "GPL", .name = "door_refused"};
    bool const is_refused_as_expected =
        bpf::mint_bpf_program(ctx, shape, log)
            .match(
                [](::fixy::Linear<bpf::ProgramHandle> held) noexcept {
                    bpf::ProgramHandle const program = std::move(held).consume();
                    return false;
                },
                [expected](bpf::LoadRefusal refusal) noexcept { return refusal.error == expected; });
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as_expected && log.size() == 0);
}

// The door refuses each name that it cannot check with einval and before any
// call.  A process with no capability gets eperm from the kernel for each
// load, and one with the capability gets a program or a log of the verifier.
// So einval with no log is the answer of the door, and the test needs no
// capability.
void test_refuses_names_before_the_call() {
    IoBlockCtx const ctx{eff::testing::test()};
    bpf::UntypedMapHandle const empty{};
    core::FixedArray<bpf::UntypedMapRef<bpf::map_rights>, 1> const borrows{empty.ref()};
    bpf::ProgramMaps const one_map = maps_of_a_program(borrows.view());
    auto const named = [](std::uint8_t source, std::uint32_t second) noexcept {
        bpf::InstructionPair load = kPlainLoad;
        load.first.registers = core::wrapping_narrow<std::uint8_t>(0x01U | (std::uint32_t{source} << 4U));
        load.second.immediate = second;
        return program_that_reads(load);
    };
    // The kernel reads the descriptor of an index with no bound.
    bpf::InstructionPair const past =
        bpf::name_map(kPlainLoad, bpf::ProgramMapIndex{1}).expect("the load names no object");
    bpf::InstructionPair const byte_past =
        bpf::name_map_byte(kPlainLoad, bpf::ProgramMapIndex{1}, 0).expect("the load names no object");
    expect_load_error(ctx, program_that_reads(past), one_map, Errno::einval);
    expect_load_error(ctx, program_that_reads(byte_past), one_map, Errno::einval);
    expect_load_error(ctx, named(BPF_PSEUDO_MAP_IDX, 0), {}, Errno::einval);
    // The number of a descriptor: of a map, and of the type records of a module
    // for a variable and for a function.
    expect_load_error(ctx, named(BPF_PSEUDO_MAP_FD, 0), one_map, Errno::einval);
    expect_load_error(ctx, named(BPF_PSEUDO_MAP_VALUE, 0), one_map, Errno::einval);
    expect_load_error(ctx, named(BPF_PSEUDO_BTF_ID, 3), one_map, Errno::einval);
    core::FixedArray<bpf::Instruction, 2> const calls_module{
        bpf::Instruction{.opcode = 0x85, .registers = 0x20, .offset = 1, .immediate = 5},
        bpf::Instruction{.opcode = 0x95}};
    expect_load_error(ctx, calls_module, one_map, Errno::einval);
    // An empty handle has no descriptor.
    expect_load_error(ctx, named(BPF_PSEUDO_MAP_IDX, 0), one_map, Errno::ebadf);
    ::fixy::check::pass(kTest, "  test_refuses_names_before_the_call: PASSED\n");
}

// True when held is the error expected.  A link ends here.
[[nodiscard]] bool is_refusal(core::Result<::fixy::Linear<bpf::LinkHandle>, Errno> held, Errno expected) noexcept {
    return std::move(held).match(
        [](::fixy::Linear<bpf::LinkHandle> made) noexcept {
            bpf::LinkHandle const link = std::move(made).consume();
            return false;
        },
        [expected](Errno error) noexcept { return error == expected; });
}

// Each of the two attaches to many functions refuses an empty list, a list that is too long
// and an empty handle before any call, so this test needs no capability.
void test_refuses_a_list_of_functions_before_the_call() {
    IoBlockCtx const ctx{eff::testing::test()};
    bpf::ProgramHandle const program{};
    core::FixedArray<bpf::TracedFunction, bpf::kMostTracedFunctions + 1> const names{};
    core::FixedArray<bpf::TracedFunctionType, bpf::kMostTracedFunctions + 1> const types{};
    auto const expect_refusal = [&](std::size_t count, Errno expected) noexcept {
        auto const some_names = names.view().window(0, count).expect("the array holds the window");
        auto const some_types = types.view().window(0, count).expect("the array holds the window");
        for (bpf::FunctionSide const side :
             core::FixedArray<bpf::FunctionSide, 2>{bpf::FunctionSide::entry, bpf::FunctionSide::exit}) {
            CRUCIBLE_TEST_ASSERT(
                kTest, is_refusal(bpf::mint_bpf_functions_link(ctx, program.ref(), side, some_names), expected));
            CRUCIBLE_TEST_ASSERT(
                kTest, is_refusal(bpf::mint_bpf_tracing_link(ctx, program.ref(), side, some_types), expected));
        }
    };
    expect_refusal(0, Errno::einval);
    expect_refusal(names.size(), Errno::e2big);
    expect_refusal(1, Errno::ebadf);
    ::fixy::check::pass(kTest, "  test_refuses_a_list_of_functions_before_the_call: PASSED\n");
}

// A program reads its maps through their indexes: each of two maps gives its
// own bytes.
void test_programs_with_maps() {
    IoBlockCtx const ctx{eff::testing::test()};
    core::FixedText<4096> log{};
    bpf::UntypedMapShape const bytes{.type = bpf::UntypedMapType::array,
                                     .entries = bpf::EntryCount{1},
                                     .name = "door_named",
                                     .key_bytes = core::ByteCount{4},
                                     .value_bytes = core::ByteCount{8}};
    core::FixedArray<std::uint8_t, 4> const key{};
    core::FixedArray<std::uint8_t, 8> value{};
    auto first = bpf::mint_untyped_bpf_map(ctx, bytes).expect("the make of the first map").consume();
    auto second = bpf::mint_untyped_bpf_map(ctx, bytes).expect("the make of the second map").consume();
    value.set(core::index<4>(), std::uint8_t{41});
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map_bytes(ctx, first, key.view(), value.view()).is_ok());
    value.set(core::index<4>(), std::uint8_t{42});
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map_bytes(ctx, second, key.view(), value.view()).is_ok());

    core::FixedArray<bpf::UntypedMapRef<bpf::map_rights>, 2> const maps{first.ref(), second.ref()};
    for (std::uint32_t index = 0; index < 2; ++index) {
        ReadingProgram const instructions = program_that_reads(
            bpf::name_map_byte(kPlainLoad, bpf::ProgramMapIndex{index}, 4).expect("the load names no object"));
        bpf::ProgramShape const shape{.type = bpf::ProgramType::syscall,
                                      .instructions = instructions.view(),
                                      .maps = maps_of_a_program(maps.view()),
                                      .license = "GPL",
                                      .name = "door_reads"};
        auto program = bpf::mint_bpf_program(ctx, shape, log).expect("the load of the program").consume();
        std::uint64_t context = 0;
        CRUCIBLE_TEST_ASSERT(kTest,
                             bpf::run_bpf_program(ctx, program.ref(), context).expect("the run of the program").returned
                                 == 41 + index);
    }
    ::fixy::check::pass(kTest, "  test_programs_with_maps: PASSED\n");
}

// The tag of the mapping of the array below.
struct MappedArrayTag final {
    using permission_row = eff::Row<>;
};

// An array with the flag mappable maps read-only and shared, and the mapping
// shows a write of its map.  A range past its end is refused, and so is an array
// with no such flag.
void test_maps_an_array_in_memory() {
    IoBlockCtx const ctx{eff::testing::test()};
    constexpr std::uint32_t kEntries = 512;
    constexpr core::ByteCount kPage{4096};
    static_assert(kEntries * sizeof(std::uint64_t) == kPage.raw());
    // The kernel rounds the bytes of an array up to whole pages, of 64 KiB at
    // most.
    constexpr core::ByteCount kPastTheEnd{std::size_t{1} << 20U};
    bpf::MapShape const mappable{.type = bpf::MapType::array,
                                 .entries = bpf::EntryCount{kEntries},
                                 .flags = bpf::MapFlags::mappable,
                                 .name = "door_mapped"};
    bpf::MapShape const plain{.type = bpf::MapType::array, .entries = bpf::EntryCount{kEntries}, .name = "door_plain"};
    auto const map =
        bpf::mint_bpf_map<std::uint32_t, std::uint64_t>(ctx, mappable).expect("a mappable array").consume();
    auto const other = bpf::mint_bpf_map<std::uint32_t, std::uint64_t>(ctx, plain).expect("a plain array").consume();

    auto owner = foundation::permissions::mint_permission_root<MappedArrayTag>();
    using Brand = std::remove_cvref_t<decltype(owner)>::brand_type;
    using Mapping = ::fixy::OwnedMmap<MappedArrayTag, ::fixy::mmap::prot::ReadOnly, ::fixy::mmap::share::Shared, Brand>;
    constexpr ::fixy::fs::FileOffset kStart{0};
    CRUCIBLE_TEST_ASSERT(kTest, Mapping::mint_region(ctx, owner, map.ref(), kPastTheEnd, kStart).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, Mapping::mint_region(ctx, owner, other.ref(), kPage, kStart).is_err());
    {
        Mapping const mapping =
            Mapping::mint_region(ctx, owner, map.ref(), kPage, kStart).expect("the map of the array");
        CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map(ctx, map.ref(), std::uint32_t{3}, std::uint64_t{77}).is_ok());
        auto const words = mapping.view_at<std::uint64_t const, 4>(0).expect("the first words");
        CRUCIBLE_TEST_ASSERT(kTest, words.load_acquire(core::index<3>()) == 77);
        CRUCIBLE_TEST_ASSERT(kTest, words.load_acquire(core::index<2>()) == 0);
    }
    foundation::linear::drop(std::move(owner));

    // A region that only reads takes no permission.  So two of them stand at one time, and each
    // one shows the word.
    using ReadMapping = ::fixy::OwnedMmap<MappedArrayTag, ::fixy::mmap::prot::ReadOnly, ::fixy::mmap::share::Shared,
                                          ::fixy::mmap::KernelWritten>;
    CRUCIBLE_TEST_ASSERT(kTest, ReadMapping::mint_region(ctx, map.ref(), kPastTheEnd, kStart).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, ReadMapping::mint_region(ctx, other.ref(), kPage, kStart).is_err());
    ReadMapping const first = ReadMapping::mint_region(ctx, map.ref(), kPage, kStart).expect("the first map");
    ReadMapping const second = ReadMapping::mint_region(ctx, map.ref(), kPage, kStart).expect("the second map");
    auto const shows_the_word = [](ReadMapping const& mapping) noexcept {
        auto const words = mapping.view_at<std::uint64_t const, 4>(0).expect("the first words");
        return words.load_acquire(core::index<3>()) == 77;
    };
    CRUCIBLE_TEST_ASSERT(kTest, shows_the_word(first) && shows_the_word(second));
    ::fixy::check::pass(kTest, "  test_maps_an_array_in_memory: PASSED\n");
}

// The program of a load of the address of a counter into r1, which adds one to
// the counter and gives zero.
using CountingProgram = core::FixedArray<bpf::Instruction, 6>;
[[nodiscard]] constexpr CountingProgram program_that_counts(bpf::InstructionPair const& load) noexcept {
    return CountingProgram{load.first,
                           load.second,
                           bpf::Instruction{.opcode = 0xb7, .registers = 0x02, .immediate = 1},
                           bpf::Instruction{.opcode = 0xdb, .registers = 0x21},
                           bpf::Instruction{.opcode = 0xb7},
                           bpf::Instruction{.opcode = 0x95}};
}
inline constexpr CountingProgram kPlainCount = program_that_counts(kPlainLoad);
static_assert(kPlainCount.at(core::index<2>()).opcode == (BPF_ALU64 | BPF_MOV | BPF_K));
static_assert(kPlainCount.at(core::index<3>()).opcode == (BPF_STX | BPF_DW | BPF_ATOMIC));

// Writes a page range that no earlier code of the process wrote, so the thread
// takes a page fault.
void take_page_faults() {
    constexpr std::size_t kFreshBytes = std::size_t{8} << 20U;
    core::HeapArray<std::uint8_t> const pages = core::mint_heap_array(
        eff::testing::test().alloc, core::HeapCount<std::uint8_t>::constant<kFreshBytes>(), std::uint8_t{1});
    CRUCIBLE_TEST_ASSERT(kTest, pages.size() == kFreshBytes);
}

// An event of the page faults of the thread runs its program at each fault.
// The event holds the program after the end of the handle of the program, and
// the end of the event ends the attach.  A program of another type is refused.
void test_attaches_to_an_event() {
    using IdentityCtx =
        eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
    IdentityCtx const ctx{eff::testing::test()};
    auto const load = [&ctx](bpf::ProgramShape const& shape) noexcept {
        core::FixedText<4096> log{};
        return bpf::mint_bpf_program(ctx, shape, log).expect("the load of the program").consume();
    };
    bpf::UntypedMap const counter =
        bpf::mint_untyped_bpf_map(ctx, bpf::UntypedMapShape{.type = bpf::UntypedMapType::array,
                                                            .entries = bpf::EntryCount{1},
                                                            .name = "door_faults",
                                                            .key_bytes = core::ByteCount{4},
                                                            .value_bytes = core::ByteCount{8}})
            .expect("the make of the counter")
            .consume();
    core::FixedArray<bpf::UntypedMapRef<bpf::map_rights>, 1> const borrows{counter.ref()};
    bpf::ProgramMaps const maps = maps_of_a_program(borrows.view());
    bpf::InstructionPair const address =
        bpf::name_map_byte(kPlainLoad, bpf::ProgramMapIndex{0}, 0).expect("the load names no object");

    ReadingProgram const reads = program_that_reads(address);
    bpf::ProgramHandle const reader = load(bpf::ProgramShape{.type = bpf::ProgramType::syscall,
                                                             .instructions = reads.view(),
                                                             .maps = maps,
                                                             .license = "GPL",
                                                             .name = "door_reader"});
    auto const count = [&ctx, &reader]() noexcept {
        std::uint64_t context = 0;
        return bpf::run_bpf_program(ctx, reader.ref(), context).expect("the run of the reader").returned;
    };

    ::fixy::perf::Event const page_faults{.type = ::fixy::perf::PmuType{PERF_TYPE_SOFTWARE},
                                          .config = ::fixy::perf::EventConfig{PERF_COUNT_SW_PAGE_FAULTS}};
    std::uint32_t while_attached = 0;
    {
        ::fixy::perf::PerfEventHandle const event =
            ::fixy::perf::mint_perf_event(ctx, page_faults, ::fixy::perf::SamplePeriod{1},
                                          ::fixy::process::current_thread(ctx))
                .expect("the event of the own thread")
                .consume();
        CRUCIBLE_TEST_ASSERT(kTest, bpf::attach_bpf_program(ctx, reader.ref(), event.ref()).err()
                                        == core::some(Errno::einval));
        CountingProgram const counts = program_that_counts(address);
        {
            bpf::ProgramHandle const counting = load(bpf::ProgramShape{.type = bpf::ProgramType::perf_event,
                                                                       .instructions = counts.view(),
                                                                       .maps = maps,
                                                                       .license = "GPL",
                                                                       .name = "door_counter"});
            CRUCIBLE_TEST_ASSERT(kTest, bpf::attach_bpf_program(ctx, counting.ref(), event.ref()).is_ok());
            // One event with a period has one program at most.
            CRUCIBLE_TEST_ASSERT(kTest, bpf::attach_bpf_program(ctx, counting.ref(), event.ref()).err()
                                            == core::some(Errno::eexist));
        }
        std::uint32_t const before = count();
        take_page_faults();
        while_attached = count();
        CRUCIBLE_TEST_ASSERT(kTest, while_attached > before);
    }
    std::uint32_t const at_the_end = count();
    take_page_faults();
    CRUCIBLE_TEST_ASSERT(kTest, count() == at_the_end);

    // A closed event has no descriptor.
    ::fixy::perf::PerfEventHandle const closed{};
    CRUCIBLE_TEST_ASSERT(kTest,
                         bpf::attach_bpf_program(ctx, reader.ref(), closed.ref()).err() == core::some(Errno::ebadf));
    ::fixy::check::pass(kTest, "  test_attaches_to_an_event: {} runs, PASSED\n", while_attached);
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_os_bpf:\n");
    test_refuses_a_write_of_other_bytes_with_no_call();
    test_names_objects_in_a_load();
    test_refuses_names_before_the_call();
    test_refuses_a_list_of_functions_before_the_call();
    constexpr std::uint64_t kWanted =
        crucible::test::perf_capabilities_detail::kBpf | crucible::test::perf_capabilities_detail::kPerfmon;
    if ((crucible::test::effective_capabilities() & kWanted) != kWanted) {
        ::fixy::report(::fixy::Sink::Out,
                       "[skipped] the objects of the bpf door: the process lacks CAP_BPF or CAP_PERFMON\n");
        return crucible::test::kSkippedExit;
    }
    test_type_records();
    test_logs();
    test_typed_maps();
    test_programs();
    test_programs_with_maps();
    test_maps_an_array_in_memory();
    test_attaches_to_an_event();
    ::fixy::check::pass(kTest, "test_os_bpf: all PASSED\n");
    return 0;
}
