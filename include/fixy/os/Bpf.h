#pragma once

// The bpf door of fixy: the objects of the BPF subsystem of the kernel, each
// a descriptor that a Handle of fixy/os/Handle.h owns.
//
//   mint_bpf_type_info(ctx, records, log)   the type records (BTF) of an
//                       object, which the kernel checks (BPF_BTF_LOAD)
//   mint_bpf_map<Key, Value>(ctx, shape)    a map of the C++ types Key and
//                       Value, whose sizes are the sizes of the types
//   mint_untyped_bpf_map(ctx, shape)        a map of bytes of the sizes of
//                       its shape, for a map that an object names
//   mint_bpf_program(ctx, shape, log)       a program that the verifier of
//                       the kernel accepts (BPF_PROG_LOAD)
//   name_map, name_map_byte, name_kernel_variable   the name of an object of
//                       the kernel in an instruction of a program
//   mint_bpf_raw_tracepoint_link(ctx, program)   the attach of a tracing
//                       program to its raw tracepoint (BPF_RAW_TRACEPOINT_OPEN)
//   mint_bpf_functions_link(ctx, program, side, functions)   the attach of one
//                       kprobe program to the entry or to the exit of many
//                       functions of the kernel, in one step (BPF_LINK_CREATE)
//   mint_bpf_tracing_link(ctx, program, side, functions)   the same attach of one
//                       tracing program, by the type ids of the functions
//   read_bpf_program_runs(ctx, program)     the runs of a program that the kernel
//                       skipped (BPF_OBJ_GET_INFO_BY_FD)
//   attach_bpf_program(ctx, program, event)   the attach of a program to a perf
//                       event of fixy/os/PerfEvent.h, which then holds it
//   lookup_bpf_map, update_bpf_map          the read and the write of one
//                       entry of a typed map
//   update_bpf_map_bytes                    the write of one entry of a map
//                       of bytes, of the sizes that the map holds
//   freeze_bpf_map(ctx, map)                the end of each write of the
//                       process (BPF_MAP_FREEZE)
//   run_bpf_program(ctx, program, context)  one run of a program by the
//                       process (BPF_PROG_TEST_RUN), for a syscall program
//
// Kinds and rights
//   A map is a Handle of the kind BpfMap<Key, Value>, so a door that reads a
//   map of one type takes no map of another type, no program and no link.  A
//   map of bytes is an UntypedMap, which keeps its sizes beside its handle.  A
//   map holds the rights read (a lookup), write (an update and a freeze) and
//   map (an mmap of a mappable array).  A program holds attach (an attach and
//   a run).  A link and the type records hold no right: the end of the link
//   ends the attach, and a make of a map or of a program reads the records
//   through their borrow.
//
// Logs
//   A load of type records or of a program takes a FixedText of the caller
//   for the log of the kernel, of at least kMinimumLogBytes characters.  The
//   kernel writes the log of a refusal there, and the refusal of the door
//   holds the error of the kernel and tells whether the log is whole.  A load
//   that the kernel accepts asks for no log, so its length plays no part.  The
//   caller reports the text through the report of the base.  The door writes
//   no log to a stream.
//
// The door file src/fixy/os/Bpf.cpp issues the calls with the raw primitive
// of foundation/os/Syscall.h, so this header includes no system header.  The
// records of detail hold the parts of union bpf_attr of the kernel that the
// door fills, and the test of the door compares their bytes with
// <linux/bpf.h>.  bpf is a feature call of foundation/os/KernelFloor.h, and
// each command and type of the door has a row of flag_floor.  A kernel or a
// process that refuses a call gives its error to the caller: eperm with no
// CAP_BPF, with no CAP_PERFMON for a tracing program and with no
// CAP_NET_ADMIN for a network program, einval for a type or a flag that the
// kernel lacks, and enosys for a kernel with no bpf.  A program with maps
// needs Linux 5.14, and its ProgramMaps needs the proof of that release, so an
// older kernel never sees the program.  Each descriptor of the kernel closes at
// execve.

#include <fixy/Qtt.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfExt.h>
#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <fixy/os/PerfEvent.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Lift.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::bpf {

namespace eff = ::foundation::effects;

// The entry of a map of bytes, whose sizes the shape of its make gives.
struct UntypedEntry final {};

// A key or a value of a typed map: a type that the kernel copies as bytes,
// whose each bit pattern is a value, so a copy from the kernel gives a value
// of the type.
template <class T>
concept MapEntry = !std::is_same_v<T, UntypedEntry> && ::foundation::core::CopyElement<T>
                && ::foundation::core::BitValid<T> && ::foundation::lifetime::ImplicitLifetimeThroughout<T>;

// The types of a typed map: the values of enum bpf_map_type of the kernel
// whose maps hold one value for each key.  A per-CPU map holds one value for
// each possible CPU, and a lookup writes them all, each in a room of a
// multiple of 8 bytes.  The room of a typed lookup is one object of the type
// of the value, so the enumeration has no per-CPU type.  A door that reads a
// per-CPU map needs a buffer for each possible CPU, with the count that the
// kernel gives.
enum class MapType : std::uint32_t {
    hash = 1,
    array = 2,
    stack_trace = 7,
    lru_hash = 9,
};

// The types of a map of bytes: the types of a typed map and the per-CPU types,
// because the programs of an object can hold such a map for themselves.
enum class UntypedMapType : std::uint32_t {
    hash = 1,
    array = 2,
    percpu_hash = 5,
    percpu_array = 6,
    stack_trace = 7,
    lru_hash = 9,
};

// True for a map with one value for each possible CPU.
[[nodiscard]] constexpr bool is_per_cpu(UntypedMapType type) noexcept {
    return type == UntypedMapType::percpu_hash || type == UntypedMapType::percpu_array;
}

// The flags of a map: the bits of map_flags of the kernel.
enum class MapFlags : std::uint32_t {
    none = 0,
    // BPF_F_NO_PREALLOC: a hash map that takes the room of an element at its
    // insert.
    no_prealloc = std::uint32_t{1} << 0U,
    // BPF_F_RDONLY_PROG: no program writes the map.
    read_only_program = std::uint32_t{1} << 7U,
    // BPF_F_MMAPABLE: an array map that the process can map.
    mappable = std::uint32_t{1} << 10U,
};

// The union of two sets of flags.
[[nodiscard]] constexpr MapFlags operator|(MapFlags left, MapFlags right) noexcept {
    return static_cast<MapFlags>(std::to_underlying(left) | std::to_underlying(right));
}

// The program types of the door: enum bpf_prog_type of the kernel.
enum class ProgramType : std::uint32_t {
    kprobe = 2,
    sched_cls = 3,
    tracepoint = 5,
    xdp = 6,
    perf_event = 7,
    sock_ops = 13,
    sk_msg = 16,
    tracing = 26,
    syscall = 31,
};

// The attach type that a program states at its load: enum bpf_attach_type
// of the kernel.  A tracing program of a raw tracepoint states raw_tracepoint, and one of
// many functions states the side of them, function_entries or function_exits.  A kprobe
// program of many functions states many_functions, and each other program of the door
// states none.
enum class ExpectedAttach : std::uint32_t {
    none = 0,
    raw_tracepoint = 23,
    many_functions = 42,
    function_entries = 59,
    function_exits = 60,
};

// The side of a function on which a program of many functions runs: the flags of
// BPF_LINK_CREATE for this attach.
enum class FunctionSide : std::uint32_t {
    entry = 0,
    exit = 1,
};

// The value that a program of many functions reads to know which function runs
// (bpf_get_attach_cookie).
enum class AttachCookie : std::uint64_t {
};

// One function of a program of many functions: its name in the symbols of the kernel,
// and its cookie.
struct TracedFunction final {
    ::foundation::core::CText name{""};
    AttachCookie cookie{0};
};

// One function of a tracing program of many functions: its id in the types of the kernel,
// and its cookie.
struct TracedFunctionType final {
    ::fixy::btf::TypeId function{0};
    std::uint32_t pad_after_function = 0;
    AttachCookie cookie{0};
};

// The most functions of one attach of the door.
inline constexpr std::size_t kMostTracedFunctions = 64;

// The count of the entries of a map.
using EntryCount = ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>;

// The name of a map or of a program: at most kMostNameCharacters characters.
// The kernel takes the letters, the digits, the underscore and the period,
// and a make with a longer name gives einval.
using ObjectName = ::foundation::core::TextView;
inline constexpr std::size_t kMostNameCharacters = 15;

// The least and the most room of a log of the kernel: the kernel refuses a
// smaller buffer for a log of the level 1, and a buffer of more than a
// quarter of the 32-bit range.
inline constexpr std::size_t kMinimumLogBytes = 128;
inline constexpr std::size_t kMostLogBytes = std::size_t{UINT32_MAX} >> 2U;

// The most calls of the kernel for one make of an object, when a signal ends the check of a
// program again and again.
inline constexpr std::uint32_t kMostMakeCalls = 5;

// The refusal of a load: the error of the kernel, and whether the log of the
// caller holds the whole log of the kernel.
struct LoadRefusal final {
    ::foundation::os::Errno error = ::foundation::os::Errno::einval;
    bool is_log_whole = true;
};

// The update flags of a map: BPF_ANY, BPF_NOEXIST and BPF_EXIST.
enum class UpdateFlag : std::uint64_t {
    any = 0,
    only_new = 1,
    only_existing = 2,
};

namespace detail {

// The words of <linux/bpf.h> that the door uses.  The test of the door
// compares each word with the word of the kernel header.
inline constexpr std::uint32_t kMapCreate = 0;  // BPF_MAP_CREATE
inline constexpr std::uint32_t kMapLookupElement = 1;  // BPF_MAP_LOOKUP_ELEM
inline constexpr std::uint32_t kMapUpdateElement = 2;  // BPF_MAP_UPDATE_ELEM
inline constexpr std::uint32_t kProgramLoad = 5;  // BPF_PROG_LOAD
inline constexpr std::uint32_t kProgramTestRun = 10;  // BPF_PROG_TEST_RUN
inline constexpr std::uint32_t kObjectInfo = 15;  // BPF_OBJ_GET_INFO_BY_FD
inline constexpr std::uint32_t kRawTracepointOpen = 17;  // BPF_RAW_TRACEPOINT_OPEN
inline constexpr std::uint32_t kTypeInfoLoad = 18;  // BPF_BTF_LOAD
inline constexpr std::uint32_t kMapFreeze = 22;  // BPF_MAP_FREEZE
inline constexpr std::uint32_t kLinkCreate = 28;  // BPF_LINK_CREATE
inline constexpr std::uint32_t kLogLevel = 1;  // the level of a log of the verifier
// BPF_F_SLEEPABLE: the kernel loads a syscall program only with this flag.
inline constexpr std::uint32_t kSleepable = std::uint32_t{1} << 4U;
inline constexpr std::size_t kNameBytes = 16;  // BPF_OBJ_NAME_LEN
// The opcode of a load of a 64-bit immediate, and the source registers with
// which it names an object of the kernel.
inline constexpr std::uint8_t kLoadImmediate64 = 0x18;  // BPF_LD | BPF_DW | BPF_IMM
inline constexpr std::uint8_t kNamesMapNumber = 1;  // BPF_PSEUDO_MAP_FD
inline constexpr std::uint8_t kNamesMapNumberByte = 2;  // BPF_PSEUDO_MAP_VALUE
inline constexpr std::uint8_t kNamesKernelVariable = 3;  // BPF_PSEUDO_BTF_ID
inline constexpr std::uint8_t kNamesMap = 5;  // BPF_PSEUDO_MAP_IDX
inline constexpr std::uint8_t kNamesMapByte = 6;  // BPF_PSEUDO_MAP_IDX_VALUE
// The opcode of a call, and the source register of a call of a function of
// the kernel.
inline constexpr std::uint8_t kCall = 0x85;  // BPF_JMP | BPF_CALL
inline constexpr std::uint8_t kNamesKernelFunction = 2;  // BPF_PSEUDO_KFUNC_CALL

// PERF_EVENT_IOC_SET_BPF of <linux/perf_event.h>, whose argument is the number
// of the descriptor of a program.
inline constexpr std::uint32_t kSetProgramOfEvent = 0x40042408;

// The part of union bpf_attr of BPF_MAP_CREATE that the door fills.
struct MapCreateAttributes final {
    std::uint32_t map_type = 0;
    std::uint32_t key_size = 0;
    std::uint32_t value_size = 0;
    std::uint32_t max_entries = 0;
    std::uint32_t map_flags = 0;
    std::uint32_t inner_map_fd = 0;
    std::uint32_t numa_node = 0;
    ::foundation::core::FixedArray<char, kNameBytes> map_name{};
    std::uint32_t map_ifindex = 0;
    std::uint32_t btf_fd = 0;
    std::uint32_t btf_key_type_id = 0;
    std::uint32_t btf_value_type_id = 0;
};

// The part of union bpf_attr of BPF_MAP_LOOKUP_ELEM and BPF_MAP_UPDATE_ELEM.
struct MapElementAttributes final {
    std::uint32_t map_fd = 0;
    std::uint32_t pad_after_map_fd = 0;
    std::uint64_t key = 0;
    std::uint64_t value = 0;
    std::uint64_t flags = 0;
};

// The part of union bpf_attr of BPF_MAP_FREEZE.
struct MapFreezeAttributes final {
    std::uint32_t map_fd = 0;
};

// The part of union bpf_attr of BPF_BTF_LOAD.
struct TypeInfoLoadAttributes final {
    std::uint64_t btf = 0;
    std::uint64_t btf_log_buf = 0;
    std::uint32_t btf_size = 0;
    std::uint32_t btf_log_size = 0;
    std::uint32_t btf_log_level = 0;
    std::uint32_t pad_after_log_level = 0;
};

// The part of union bpf_attr of BPF_PROG_LOAD.
struct ProgramLoadAttributes final {
    std::uint32_t prog_type = 0;
    std::uint32_t insn_cnt = 0;
    std::uint64_t insns = 0;
    std::uint64_t license = 0;
    std::uint32_t log_level = 0;
    std::uint32_t log_size = 0;
    std::uint64_t log_buf = 0;
    std::uint32_t kern_version = 0;
    std::uint32_t prog_flags = 0;
    ::foundation::core::FixedArray<char, kNameBytes> prog_name{};
    std::uint32_t prog_ifindex = 0;
    std::uint32_t expected_attach_type = 0;
    std::uint32_t prog_btf_fd = 0;
    std::uint32_t func_info_rec_size = 0;
    std::uint64_t func_info = 0;
    std::uint32_t func_info_cnt = 0;
    std::uint32_t line_info_rec_size = 0;
    std::uint64_t line_info = 0;
    std::uint32_t line_info_cnt = 0;
    std::uint32_t attach_btf_id = 0;
    std::uint32_t attach_btf_obj_fd = 0;
    std::uint32_t core_relo_cnt = 0;
    std::uint64_t fd_array = 0;
};

// The part of union bpf_attr of BPF_RAW_TRACEPOINT_OPEN.  A tracing program
// names its tracepoint at its load, so the name word stays zero.
struct RawTracepointAttributes final {
    std::uint64_t name = 0;
    std::uint32_t prog_fd = 0;
    std::uint32_t pad_after_prog_fd = 0;
};

// The part of union bpf_attr of BPF_LINK_CREATE for a program of many functions.  syms
// and cookies are the addresses of two arrays of cnt entries, and each entry of syms is
// the address of a name.
struct FunctionsLinkAttributes final {
    std::uint32_t prog_fd = 0;
    std::uint32_t target_fd = 0;
    std::uint32_t attach_type = 0;
    std::uint32_t flags = 0;
    std::uint32_t side = 0;
    std::uint32_t cnt = 0;
    std::uint64_t syms = 0;
    std::uint64_t addrs = 0;
    std::uint64_t cookies = 0;
};

// The part of union bpf_attr of BPF_LINK_CREATE for a tracing program of many functions.
// ids and cookies are the addresses of two arrays of cnt entries.
struct TracingLinkAttributes final {
    std::uint32_t prog_fd = 0;
    std::uint32_t target_fd = 0;
    std::uint32_t attach_type = 0;
    std::uint32_t flags = 0;
    std::uint64_t ids = 0;
    std::uint64_t cookies = 0;
    std::uint32_t cnt = 0;
    std::uint32_t pad_after_cnt = 0;
};

// The part of union bpf_attr of BPF_OBJ_GET_INFO_BY_FD.  The kernel writes the count of
// the bytes that it filled into info_len.
struct ObjectInfoAttributes final {
    std::uint32_t bpf_fd = 0;
    std::uint32_t info_len = 0;
    std::uint64_t info = 0;
};

// The start of struct bpf_prog_info up to the word recursion_misses.  The words before
// it hold sizes and addresses of rooms for more facts, and a zero asks for none.
struct ProgramInfo final {
    ::foundation::core::FixedArray<std::uint64_t, 26> words_before{};
    std::uint64_t recursion_misses = 0;
};

// The part of union bpf_attr of BPF_PROG_TEST_RUN.
struct TestRunAttributes final {
    std::uint32_t prog_fd = 0;
    std::uint32_t retval = 0;
    std::uint32_t data_size_in = 0;
    std::uint32_t data_size_out = 0;
    std::uint64_t data_in = 0;
    std::uint64_t data_out = 0;
    std::uint32_t repeat = 0;
    std::uint32_t duration = 0;
    std::uint32_t ctx_size_in = 0;
    std::uint32_t ctx_size_out = 0;
    std::uint64_t ctx_in = 0;
    std::uint64_t ctx_out = 0;
};

using CallKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::bpf>;

// The make of an object of the kernel: the command and its attributes.  The
// call gives the descriptor of the object.  BpfDoor is the one caller that
// keeps a descriptor.  The key names the call (fixy/os/GrantKey.h).
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
make_object_(CallKey key, std::uint32_t command, ::foundation::core::View<std::byte const> attributes) noexcept;

// The make of an object, also when a signal comes during the check of a program.  The
// verifier ends its check with eagain when a signal waits for the thread, and that error says
// nothing about the program.  The handler of the signal runs at the end of the call, so the
// next call starts the check again.  A thread whose signals come faster than the check of its
// program gets eagain after kMostMakeCalls calls.
[[nodiscard]] inline ::foundation::core::Result<int, ::foundation::os::Errno>
make_object_past_signals_(CallKey key, std::uint32_t command,
                          ::foundation::core::View<std::byte const> attributes) noexcept {
    using ::foundation::os::Errno;
    ::foundation::core::Result<int, Errno> made = make_object_(key, command, attributes);
    for (std::uint32_t calls = 1; calls < kMostMakeCalls; ++calls) {
        if (!made.is_err_and([](Errno error) noexcept { return error == Errno::eagain; })) break;
        made = make_object_(key, command, attributes);
    }
    return made;
}

// A command that gives no descriptor: a lookup, an update, a freeze and a run.
// The kernel writes the words that the command gives back, such as the value
// of a lookup and the return of a run, into the object of each address.  Each
// such object is a local of the door that is not const.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
issue_command_(CallKey key, std::uint32_t command, ::foundation::core::View<std::byte const> attributes) noexcept;

// Gives the program of the descriptor program to event.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
attach_to_event_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::ioctl> key, ::foundation::os::OpenNumber event,
                 std::uint32_t program) noexcept;

// The address of the first byte of a run, as the kernel reads it in an
// attribute word.
[[nodiscard]] std::uint64_t address_of_bytes_(::foundation::core::View<std::byte const> bytes) noexcept;
[[nodiscard]] std::uint64_t address_of_room_(::foundation::core::View<char> room) noexcept;
[[nodiscard]] std::uint64_t address_of_text_(::foundation::core::CText text) noexcept;

// The name of an object as the 16 bytes of the kernel, with a zero at its end.
[[nodiscard]] ::foundation::core::FixedArray<char, kNameBytes> name_bytes_(ObjectName name) noexcept;

// The count of the characters of a log before its first zero.
[[nodiscard]] std::size_t log_length_(::foundation::core::View<char> room) noexcept;

// The bytes of a record or of a value, for an address word of the kernel.  The
// View borrows the object, so a temporary object binds to the deleted form.
template <class Record>
[[nodiscard]] ::foundation::core::View<std::byte const> bytes_of_(Record const& record
                                                                  CRUCIBLE_LIFETIMEBOUND) noexcept {
    return ::foundation::core::detail::storage_of_object_(record);
}

template <class Record>
void bytes_of_(Record const&&) = delete("the bytes of a temporary object end at the end of the full expression");

// A count as a word of the kernel, or e2big for a count past its 32 bits.
[[nodiscard]] inline ::foundation::core::Result<std::uint32_t, ::foundation::os::Errno>
kernel_count_(std::size_t count) noexcept {
    using Word = ::foundation::core::Result<std::uint32_t, ::foundation::os::Errno>;
    return ::foundation::core::narrow<std::uint32_t>(count).match(
        [](std::uint32_t word) noexcept -> Word { return word; },
        []() noexcept -> Word { return ::foundation::core::err(::foundation::os::Errno::e2big); });
}

}  // namespace detail

// The rows of the call.  The catalog of fixy/atoms/Syscall.h puts bpf in the
// privilege family, which lifts to IO and Block.
using bpf_row_t = eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::bpf>>;

template <typename Ctx>
concept CtxFitsBpfCall = eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, bpf_row_t>;

// The gate of a load with a log: a context of the call, and a log of
// kMinimumLogBytes to kMostLogBytes characters.
template <typename Ctx, std::size_t Capacity>
concept CtxFitsBpfLoad = CtxFitsBpfCall<Ctx> && (Capacity >= kMinimumLogBytes) && (Capacity <= kMostLogBytes);

// The gate of an attach and a run: a context of the call, and a borrow that
// holds the right attach.
template <typename Ctx, ::fixy::os::RightSet Rights>
concept CtxFitsBpfAttach = CtxFitsBpfCall<Ctx> && ::fixy::os::HoldsRights<Rights, ::fixy::os::RightSet::attach>;

// The gate of an attach to a perf event.  The attach is an ioctl of the event,
// which the catalog puts in the file family, and that family lifts to IO and
// Block.  The borrow of the event holds the right to it.
using bpf_event_attach_row_t = eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::ioctl>>;

template <typename Ctx, ::fixy::os::RightSet ProgramRights, ::fixy::os::RightSet EventRights>
concept CtxFitsBpfEventAttach = eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, bpf_event_attach_row_t>
                             && ::fixy::os::HoldsRights<ProgramRights, ::fixy::os::RightSet::attach>
                             && ::fixy::os::HoldsRights<EventRights, ::fixy::os::RightSet::ioctl_perf>;

// The rights of each object (the kinds and rights).
inline constexpr ::fixy::os::RightSet map_rights =
    ::fixy::os::RightSet::read | ::fixy::os::RightSet::write | ::fixy::os::RightSet::map;
inline constexpr ::fixy::os::RightSet program_rights = ::fixy::os::RightSet::attach;

// The handles of the door, and their borrows.
template <class Key, class Value>
using MapHandle = ::fixy::os::Handle<::fixy::os::kind::BpfMap<Key, Value>, map_rights>;
template <class Key, class Value, ::fixy::os::RightSet Rights>
using MapRef = ::fixy::os::HandleRef<::fixy::os::kind::BpfMap<Key, Value>, Rights>;
using UntypedMapHandle = MapHandle<UntypedEntry, UntypedEntry>;
template <::fixy::os::RightSet Rights>
using UntypedMapRef = MapRef<UntypedEntry, UntypedEntry, Rights>;
using ProgramHandle = ::fixy::os::Handle<::fixy::os::kind::BpfProgram, program_rights>;
template <::fixy::os::RightSet Rights>
using ProgramRef = ::fixy::os::HandleRef<::fixy::os::kind::BpfProgram, Rights>;
using LinkHandle = ::fixy::os::Handle<::fixy::os::kind::BpfLink, ::fixy::os::RightSet::none>;
using TypeInfoHandle = ::fixy::os::Handle<::fixy::os::kind::BpfTypeInfo, ::fixy::os::RightSet::none>;
using TypeInfoRef = ::fixy::os::HandleRef<::fixy::os::kind::BpfTypeInfo, ::fixy::os::RightSet::none>;

// The types of a key and of a value in the type records of an object, which
// the kernel checks against the sizes of the map at its make.  A borrow has
// no empty value, so the records have no initializer, and each MapTypeIds
// names its records.
struct MapTypeIds final {
    TypeInfoRef records;
    ::fixy::btf::TypeId key{0};
    ::fixy::btf::TypeId value{0};
};

// What a map is, other than the types of its entries.
struct MapShape final {
    MapType type = MapType::array;
    EntryCount entries{0};
    MapFlags flags = MapFlags::none;
    ObjectName name{};
    ::foundation::core::Option<MapTypeIds> types{};
};

// The shape of a map of bytes: the parts of a MapShape with a type that can be
// per-CPU, and the sizes of a key and of a value.
struct UntypedMapShape final {
    UntypedMapType type = UntypedMapType::array;
    EntryCount entries{0};
    MapFlags flags = MapFlags::none;
    ObjectName name{};
    ::foundation::core::Option<MapTypeIds> types{};
    ::foundation::core::ByteCount key_bytes{0};
    ::foundation::core::ByteCount value_bytes{0};
};

// A map of bytes: its handle, its type, and the sizes of its key and of its
// value, as its make gave them to the kernel.  The kernel reads as many bytes
// as the map says, so a write of bytes takes the sizes from the map and from no
// argument of the caller.  Only mint_untyped_bpf_map makes an open map.
class UntypedMap final {
public:
    // The closed map of shape.  It holds no descriptor and makes no claim, so
    // the constructor is public, as the one of an empty Handle is.
    explicit UntypedMap(UntypedMapShape const& shape) noexcept : UntypedMap{UntypedMapHandle{}, shape} {}

    UntypedMap(UntypedMap const&) = delete("a map has one owner: a copy would close its descriptor two times");
    UntypedMap&
    operator=(UntypedMap const&) = delete("a map has one owner: a copy would close its descriptor two times");

    // A move takes the descriptor, and the source is the closed map of the
    // same shape.
    UntypedMap(UntypedMap&&) noexcept = default;
    UntypedMap& operator=(UntypedMap&&) noexcept = default;
    ~UntypedMap() = default;

    [[nodiscard]] bool is_open() const noexcept { return handle_.is_open(); }

    // The borrow of the handle, for a freeze, an mmap and a make of a program.
    [[nodiscard]] UntypedMapRef<map_rights> ref() const& noexcept { return handle_.ref(); }
    void ref() const&& = delete("the borrow of a temporary map dangles at the end of the full expression");

    [[nodiscard]] UntypedMapType type() const noexcept { return type_; }
    [[nodiscard]] ::foundation::core::ByteCount key_bytes() const noexcept { return key_bytes_; }
    [[nodiscard]] ::foundation::core::ByteCount value_bytes() const noexcept { return value_bytes_; }

    // The types of the key and of the value in the type records of the make, or
    // void for a map whose make named no types.  mint_typed_bpf_map_ref of
    // fixy/os/BpfTypedMap.h compares them with two C++ types.
    [[nodiscard]] ::fixy::btf::TypeId key_type() const noexcept { return key_type_; }
    [[nodiscard]] ::fixy::btf::TypeId value_type() const noexcept { return value_type_; }

private:
    template <class Kind, ::fixy::os::RightSet Rights>
    friend struct MakeDoor_;

    // The map of handle, whose make had the shape shape.
    UntypedMap(UntypedMapHandle handle, UntypedMapShape const& shape) noexcept
        : handle_{std::move(handle)},
          type_{shape.type},
          key_bytes_{shape.key_bytes},
          value_bytes_{shape.value_bytes},
          key_type_{shape.types.match([](MapTypeIds const& types) noexcept { return types.key; },
                                      []() noexcept { return ::fixy::btf::TypeId{0}; })},
          value_type_{shape.types.match([](MapTypeIds const& types) noexcept { return types.value; },
                                        []() noexcept { return ::fixy::btf::TypeId{0}; })} {}

    UntypedMapHandle handle_{};
    UntypedMapType type_ = UntypedMapType::array;
    ::foundation::core::ByteCount key_bytes_{0};
    ::foundation::core::ByteCount value_bytes_{0};
    ::fixy::btf::TypeId key_type_{0};
    ::fixy::btf::TypeId value_type_{0};
};

// One instruction of a program, as the kernel reads it: the opcode, the
// registers, the offset and the immediate (struct bpf_insn).
struct Instruction final {
    std::uint8_t opcode = 0;
    std::uint8_t registers = 0;
    std::uint16_t offset = 0;
    std::uint32_t immediate = 0;
};

// An instruction and the next one, which is the second half of a load of a
// 64-bit immediate.
struct InstructionPair final {
    Instruction first{};
    Instruction second{};
};

// The source register of instruction, in the high four bits of its registers.
[[nodiscard]] constexpr std::uint8_t source_register_of(Instruction instruction) noexcept {
    return ::foundation::core::wrapping_narrow<std::uint8_t>(instruction.registers >> 4U);
}

// The index of a map in the maps of a program (ProgramShape::maps).
struct ProgramMapTag final {};
using ProgramMapIndex = ::foundation::core::Id<ProgramMapTag, std::uint32_t>;

// The most maps of one program: MAX_USED_MAPS of the kernel.
inline constexpr std::size_t kMostProgramMaps = 64;

// True when load is a load of a 64-bit immediate that names no object of the
// kernel.  A compiler writes such a load for each object that the loader of
// the program must name.
[[nodiscard]] constexpr bool is_plain_immediate_load(InstructionPair const& load) noexcept {
    return load.first.opcode == detail::kLoadImmediate64 && source_register_of(load.first) == 0
        && load.first.offset == 0 && load.second.opcode == 0 && load.second.registers == 0 && load.second.offset == 0;
}

namespace detail {

// load with the name source and the two immediates of the name, or no value
// when load is no plain load of an immediate.
[[nodiscard]] constexpr ::foundation::core::Option<InstructionPair>
name_in_load_(InstructionPair load, std::uint8_t source, std::uint32_t first, std::uint32_t second) noexcept {
    if (!is_plain_immediate_load(load)) return ::foundation::core::none;
    std::uint32_t const registers = load.first.registers | (std::uint32_t{source} << 4U);
    load.first.registers = ::foundation::core::wrapping_narrow<std::uint8_t>(registers);
    load.first.immediate = first;
    load.second.immediate = second;
    return ::foundation::core::some(load);
}

}  // namespace detail

// The names that a load of a 64-bit immediate gives to an object of the
// kernel.  The kernel puts the address of the object in the place of the
// immediate at the load of the program.  Each function gives no value for an
// instruction that is no plain load of an immediate.
//
//   name_map                the map at index in the maps of the program
//   name_map_byte           the byte at offset of the one entry of an array map
//   name_kernel_variable    the variable whose type is variable in the type
//                           records of the running kernel
//
// The name of a map is an index and no number of a descriptor.  So the
// instructions stay plain data, and mint_bpf_program checks each index.
[[nodiscard]] constexpr ::foundation::core::Option<InstructionPair> name_map(InstructionPair load,
                                                                             ProgramMapIndex index) noexcept {
    return detail::name_in_load_(load, detail::kNamesMap, index.raw(), 0);
}

[[nodiscard]] constexpr ::foundation::core::Option<InstructionPair>
name_map_byte(InstructionPair load, ProgramMapIndex index, std::uint32_t offset) noexcept {
    return detail::name_in_load_(load, detail::kNamesMapByte, index.raw(), offset);
}

[[nodiscard]] constexpr ::foundation::core::Option<InstructionPair>
name_kernel_variable(InstructionPair load, ::fixy::btf::TypeId variable) noexcept {
    return detail::name_in_load_(load, detail::kNamesKernelVariable, variable.raw(), 0);
}

// The records of the functions and of the lines of a program, as the type
// records of its object give them (bpf_func_info and bpf_line_info).  The
// kernel counts the offset of a record in instructions from the first
// instruction of the program, and an object counts it in bytes from the start
// of the section.  Each ProgramRecords names the type records of its object
// (the borrow of MapTypeIds).
struct ProgramRecords final {
    TypeInfoRef records;
    ::foundation::core::View<::fixy::btf::FunctionRecord const> functions{};
    ::foundation::core::View<::fixy::btf::LineRecord const> lines{};
};

// The proof that the running kernel reads the maps of a program by their index.
// mint_flag_admitted of foundation/os/FlagAdmitted.h gives it from the release.
using MapIndexProof = ::foundation::os::FlagAdmitted<::foundation::os::KernelFlag::bpf_map_index>;

// The maps of a program, which its instructions name by their index.  The
// kernel reads an index since Linux 5.14, and an older one refuses the program
// with e2big, far from the cause.  So a list of maps needs the proof, and a
// program with no map needs none.
class ProgramMaps final {
public:
    constexpr ProgramMaps() noexcept = default;
    constexpr ProgramMaps(MapIndexProof, ::foundation::core::View<UntypedMapRef<map_rights> const> maps) noexcept
        : maps_{maps} {}

    [[nodiscard]] constexpr ::foundation::core::View<UntypedMapRef<map_rights> const> view() const noexcept {
        return maps_;
    }

private:
    ::foundation::core::View<UntypedMapRef<map_rights> const> maps_{};
};

// What a program is: its type, its attach, its instructions, its maps, its
// license and its name.  An instruction names a map by its index in maps
// (name_map).  attach_type_id is the id in the types of the kernel of the
// event of a tracing program, such as btf_trace_sched_switch, and zero for
// each other program.  license is a text with a zero at its end.
struct ProgramShape final {
    ProgramType type = ProgramType::syscall;
    ExpectedAttach attach = ExpectedAttach::none;
    ::foundation::core::View<Instruction const> instructions{};
    ProgramMaps maps{};
    ::foundation::core::CText license{""};
    ObjectName name{};
    ::foundation::core::Option<ProgramRecords> records{};
    ::fixy::btf::TypeId attach_type_id{0};
};

// The result of a run of a program: the value of its return.
struct RunResult final {
    std::uint32_t returned = 0;
};

// The runs of a program that the kernel skipped, because the program was busy.
struct ProgramRuns final {
    std::uint64_t skipped = 0;
};

// The door to the makes of bpf.  No object of it exists.  Its member is
// private, and its friend is the door of the handles below.  A Handle
// befriends this class, so a handle of a BPF object comes only from a mint
// of this header, after its gate.
class BpfDoor final : ::foundation::NoObject<BpfDoor> {
    template <class Kind, ::fixy::os::RightSet Rights>
    friend struct MakeDoor_;

    // A handle of the kind Kind of the descriptor that a make gave.
    template <class Kind, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<::fixy::os::Handle<Kind, Rights>, ::foundation::os::Errno>
    admit_(::foundation::core::Result<int, ::foundation::os::Errno> made) noexcept {
        return ::fixy::fs::detail::OpenedDescriptorDoor::admit<::fixy::fs::OpenedType::of_call>(
            std::move(made), [](::fixy::fs::OpenedDescriptor<::fixy::fs::OpenedType::of_call> descriptor) noexcept {
                return ::fixy::os::Handle<Kind, Rights>{std::move(descriptor)};
            });
    }
};

// The make of a handle of the kind Kind: a command of the door file, and the
// admit of its descriptor.  Only the mints below call it, after their gate.
template <class Kind, ::fixy::os::RightSet Rights>
struct MakeDoor_ final : ::foundation::NoObject<MakeDoor_<Kind, Rights>> {
    [[nodiscard]] static ::foundation::core::Result<Linear<::fixy::os::Handle<Kind, Rights>>, ::foundation::os::Errno>
    make(detail::CallKey key, std::uint32_t command, ::foundation::core::View<std::byte const> attributes) noexcept {
        return BpfDoor::admit_<Kind, Rights>(detail::make_object_past_signals_(key, command, attributes))
            .map([](::fixy::os::Handle<Kind, Rights> handle) noexcept {
                return mint_linear<::fixy::os::Handle<Kind, Rights>>(std::move(handle));
            });
    }

    // The map of bytes of a make with the shape shape and its attributes.
    [[nodiscard]] static ::foundation::core::Result<Linear<UntypedMap>, ::foundation::os::Errno>
    make_untyped(detail::CallKey key, ::foundation::core::View<std::byte const> attributes,
                 UntypedMapShape const& shape) noexcept
        requires std::is_same_v<::fixy::os::Handle<Kind, Rights>, UntypedMapHandle>
    {
        return make(key, detail::kMapCreate, attributes).map([&shape](Linear<UntypedMapHandle> handle) noexcept {
            return mint_linear<UntypedMap>(UntypedMap{std::move(handle).consume(), shape});
        });
    }
};

namespace detail {

// The number of the descriptor of a borrow, for a word of an attribute.  The
// borrow of an empty or a closed handle gives ebadf.
template <class Kind, ::fixy::os::RightSet Rights>
[[nodiscard]] ::foundation::core::Result<std::uint32_t, ::foundation::os::Errno>
descriptor_word_(::fixy::os::HandleRef<Kind, Rights> borrow) noexcept {
    CRUCIBLE_TRY(number, ::fixy::os::detail::HandleDoor::number_of(borrow));
    using Word = ::foundation::core::Result<std::uint32_t, ::foundation::os::Errno>;
    return ::foundation::core::narrow<std::uint32_t>(number.raw())
        .match([](std::uint32_t word) noexcept -> Word { return word; },
               []() noexcept -> Word { return ::foundation::core::err(::foundation::os::Errno::ebadf); });
}

// The attributes of a map of the shape shape, a MapShape or an
// UntypedMapShape, and of the sizes key_bytes and value_bytes.  A size past
// the word of the kernel gives e2big, and a long name einval.
template <class Shape>
[[nodiscard]] ::foundation::core::Result<MapCreateAttributes, ::foundation::os::Errno>
map_attributes_(Shape const& shape, std::size_t key_bytes, std::size_t value_bytes) noexcept {
    CRUCIBLE_TRY(key_size, kernel_count_(key_bytes));
    CRUCIBLE_TRY(value_size, kernel_count_(value_bytes));
    if (shape.name.size() > kMostNameCharacters) return ::foundation::core::err(::foundation::os::Errno::einval);
    MapCreateAttributes attributes{.map_type = std::to_underlying(shape.type),
                                   .key_size = key_size,
                                   .value_size = value_size,
                                   .max_entries = shape.entries.raw(),
                                   .map_flags = std::to_underlying(shape.flags),
                                   .map_name = name_bytes_(shape.name)};
    using Filled = ::foundation::core::Result<MapCreateAttributes, ::foundation::os::Errno>;
    return shape.types.match(
        [&attributes](MapTypeIds const& types) noexcept -> Filled {
            CRUCIBLE_TRY(records, descriptor_word_(types.records));
            attributes.btf_fd = records;
            attributes.btf_key_type_id = types.key.raw();
            attributes.btf_value_type_id = types.value.raw();
            return attributes;
        },
        [&attributes]() noexcept -> Filled { return attributes; });
}

// The descriptors of the maps of a program, in their order, for the word
// fd_array of the kernel.
using MapDescriptors = ::foundation::core::FixedArray<std::uint32_t, kMostProgramMaps>;

// The descriptors of maps.  More than kMostProgramMaps maps give e2big, and an
// empty or a closed handle gives ebadf.
[[nodiscard]] inline ::foundation::core::Result<MapDescriptors, ::foundation::os::Errno>
map_descriptors_(::foundation::core::View<UntypedMapRef<map_rights> const> maps) noexcept {
    MapDescriptors descriptors{};
    std::size_t place = 0;
    for (UntypedMapRef<map_rights> const map : maps) {
        CRUCIBLE_TRY(descriptor, descriptor_word_(map));
        CRUCIBLE_LET_ELSE(index, ::foundation::core::Index<kMostProgramMaps>::check(place),
                          ::foundation::core::err(::foundation::os::Errno::e2big));
        descriptors.set(index, descriptor);
        ++place;
    }
    return descriptors;
}

// True when each name in instructions is one that the door can check: an index
// below map_count, or an object of the running kernel.  The kernel reads the
// descriptor of an index from fd_array with no bound, so an index past the
// list would read other bytes of the process.  A number of a descriptor in an
// instruction names an object that no handle of the door holds, so the door
// refuses each one: a map by its number, and a variable or a function of a
// module.  Complexity: linear in instructions.
[[nodiscard]] bool names_only_known_objects_(::foundation::core::View<Instruction const> instructions,
                                             std::size_t map_count) noexcept;

// The object of a load, or the refusal with the log of the kernel in log.
// load(room) makes the object, and asks for a log when room holds a character.
//
// The first load asks for no log.  The kernel refuses a good object with enospc
// when its log is longer than the room, and it writes each log one line at a
// time.  A refusal loads the object a second time for the log alone, so it
// holds the error of the first load, and enospc of the second tells that the
// log is cut.
template <class Handle, std::size_t Capacity, class Load>
[[nodiscard]] ::foundation::core::Result<Linear<Handle>, LoadRefusal>
load_and_explain_(::foundation::core::FixedText<Capacity>& log, Load&& load) noexcept {
    using Loaded = ::foundation::core::Result<Linear<Handle>, LoadRefusal>;
    using ::foundation::os::Errno;
    return ::foundation::linear::call_lent(load, ::foundation::core::View<char>{})
        .match([](Linear<Handle> held) noexcept -> Loaded { return held; },
               [&load, &log](Errno error) noexcept -> Loaded {
                   // The kernel writes no log for some refusals.  The zero at
                   // the start then ends the log, and no character of an
                   // earlier one stays.
                   log.clear();
                   static_cast<void>(log.append('\0'));
                   ::foundation::core::View<char> const room = ::foundation::core::detail::buffer_of_text_(log);
                   Loaded explained =
                       ::foundation::linear::call_lent(load, room).map_err([error](Errno again) noexcept {
                           return LoadRefusal{.error = error, .is_log_whole = again != Errno::enospc};
                       });
                   ::foundation::core::detail::text_resize_(log, log_length_(room));
                   return explained;
               });
}

}  // namespace detail

// Loads the type records of an object.  The kernel checks each record, and a
// refusal holds the error and tells whether log holds the whole log of the
// kernel.  Complexity: one call, a second one for the log of a refusal, and the
// check of the kernel is linear in the records.
template <eff::IsCtx Ctx, std::size_t Capacity>
    requires CtxFitsBpfLoad<Ctx, Capacity>
[[nodiscard]] inline ::foundation::core::Result<Linear<TypeInfoHandle>, LoadRefusal>
mint_bpf_type_info(Ctx const& ctx, ::foundation::core::View<std::uint8_t const> records,
                   ::foundation::core::FixedText<Capacity>& log) noexcept {
    log.clear();
    CRUCIBLE_LET_ELSE(size, detail::kernel_count_(records.size()).ok(),
                      ::foundation::core::err(LoadRefusal{.error = ::foundation::os::Errno::e2big}));
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return detail::load_and_explain_<TypeInfoHandle>(
        log, [key, records, size](::foundation::core::View<char> room) noexcept {
            bool const has_log = room.size() != 0;
            detail::TypeInfoLoadAttributes const attributes{
                .btf = detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(records)),
                .btf_log_buf = detail::address_of_room_(room),
                .btf_size = size,
                .btf_log_size = has_log ? std::uint32_t{Capacity} : 0,
                .btf_log_level = has_log ? detail::kLogLevel : 0};
            return MakeDoor_<::fixy::os::kind::BpfTypeInfo, ::fixy::os::RightSet::none>::make(
                key, detail::kTypeInfoLoad, detail::bytes_of_(attributes));
        });
}

// Makes a map of the key Key and the value Value.  The kernel refuses a shape
// whose type and flags do not go together, such as mappable for a hash map,
// with einval.
template <MapEntry Key, MapEntry Value, eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<MapHandle<Key, Value>>, ::foundation::os::Errno>
mint_bpf_map(Ctx const& ctx, MapShape const& shape) noexcept {
    CRUCIBLE_TRY(attributes, detail::map_attributes_(shape, sizeof(Key), sizeof(Value)));
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return MakeDoor_<::fixy::os::kind::BpfMap<Key, Value>, map_rights>::make(key, detail::kMapCreate,
                                                                             detail::bytes_of_(attributes));
}

// Makes a map of bytes of the sizes of shape.
template <eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<UntypedMap>, ::foundation::os::Errno>
mint_untyped_bpf_map(Ctx const& ctx, UntypedMapShape const& shape) noexcept {
    CRUCIBLE_TRY(attributes, detail::map_attributes_(shape, shape.key_bytes.raw(), shape.value_bytes.raw()));
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return MakeDoor_<::fixy::os::kind::BpfMap<UntypedEntry, UntypedEntry>, map_rights>::make_untyped(
        key, detail::bytes_of_(attributes), shape);
}

// Loads a program.  The verifier of the kernel checks each path of it, and a
// refusal holds the error and tells whether log holds the whole log of the
// verifier.  An instruction that names a map past the maps of shape, or an
// object by the number of its descriptor, gives einval and no call.
// Complexity: one call, a second one for the log of a refusal, one pass over
// the instructions, and the check of the verifier is bounded by its limit of
// instructions.
template <eff::IsCtx Ctx, std::size_t Capacity>
    requires CtxFitsBpfLoad<Ctx, Capacity>
[[nodiscard]] inline ::foundation::core::Result<Linear<ProgramHandle>, LoadRefusal>
mint_bpf_program(Ctx const& ctx, ProgramShape const& shape, ::foundation::core::FixedText<Capacity>& log) noexcept {
    log.clear();
    CRUCIBLE_LET_ELSE(count, detail::kernel_count_(shape.instructions.size()).ok(),
                      ::foundation::core::err(LoadRefusal{.error = ::foundation::os::Errno::e2big}));
    ::foundation::core::View<UntypedMapRef<map_rights> const> const maps = shape.maps.view();
    if (!detail::names_only_known_objects_(shape.instructions, maps.size())) {
        return ::foundation::core::err(LoadRefusal{.error = ::foundation::os::Errno::einval});
    }
    CRUCIBLE_TRY(descriptors, detail::map_descriptors_(maps).map_err(
                                  [](::foundation::os::Errno error) noexcept { return LoadRefusal{.error = error}; }));
    detail::ProgramLoadAttributes attributes{
        .prog_type = std::to_underlying(shape.type),
        .insn_cnt = count,
        .insns = detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(shape.instructions)),
        .license = detail::address_of_text_(shape.license),
        .prog_name = detail::name_bytes_(shape.name),
        .expected_attach_type = std::to_underlying(shape.attach),
        .attach_btf_id = shape.attach_type_id.raw()};
    if (shape.type == ProgramType::syscall) attributes.prog_flags = detail::kSleepable;
    // A program with no map leaves the word at zero, so a kernel before Linux
    // 5.14, which lacks the word, takes the program too.
    if (maps.size() != 0) attributes.fd_array = detail::address_of_bytes_(detail::bytes_of_(descriptors));
    using Filled = ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>;
    Filled filled = shape.records.match(
        [&attributes](ProgramRecords const& records) noexcept -> Filled {
            CRUCIBLE_TRY(descriptor, detail::descriptor_word_(records.records));
            attributes.prog_btf_fd = descriptor;
            CRUCIBLE_TRY(functions, detail::kernel_count_(records.functions.size()));
            attributes.func_info_rec_size = std::uint32_t{sizeof(::fixy::btf::FunctionRecord)};
            attributes.func_info =
                detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(records.functions));
            attributes.func_info_cnt = functions;
            CRUCIBLE_TRY(lines, detail::kernel_count_(records.lines.size()));
            attributes.line_info_rec_size = std::uint32_t{sizeof(::fixy::btf::LineRecord)};
            attributes.line_info =
                detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(records.lines));
            attributes.line_info_cnt = lines;
            return ::foundation::core::Unit{};
        },
        []() noexcept -> Filled { return ::foundation::core::Unit{}; });
    using Loaded = ::foundation::core::Result<Linear<ProgramHandle>, LoadRefusal>;
    if (filled.is_err()) {
        return std::move(filled).match(
            [](::foundation::core::Unit) noexcept -> Loaded {
                return ::foundation::core::err(LoadRefusal{.error = ::foundation::os::Errno::einval});
            },
            [](::foundation::os::Errno error) noexcept -> Loaded {
                return ::foundation::core::err(LoadRefusal{.error = error});
            });
    }
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return detail::load_and_explain_<ProgramHandle>(
        log, [key, &attributes](::foundation::core::View<char> room) noexcept {
            bool const has_log = room.size() != 0;
            attributes.log_buf = detail::address_of_room_(room);
            attributes.log_size = has_log ? std::uint32_t{Capacity} : 0;
            attributes.log_level = has_log ? detail::kLogLevel : 0;
            return MakeDoor_<::fixy::os::kind::BpfProgram, program_rights>::make(key, detail::kProgramLoad,
                                                                                 detail::bytes_of_(attributes));
        });
}

// Attaches a tracing program to the raw tracepoint that its load named.  The
// program runs at each event of the tracepoint while the link is open.
template <eff::IsCtx Ctx, ::fixy::os::RightSet Rights>
    requires CtxFitsBpfAttach<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<LinkHandle>, ::foundation::os::Errno>
mint_bpf_raw_tracepoint_link(Ctx const& ctx, ProgramRef<Rights> program) noexcept {
    CRUCIBLE_TRY(descriptor, detail::descriptor_word_(program));
    detail::RawTracepointAttributes const attributes{.prog_fd = descriptor};
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return MakeDoor_<::fixy::os::kind::BpfLink, ::fixy::os::RightSet::none>::make(key, detail::kRawTracepointOpen,
                                                                                  detail::bytes_of_(attributes));
}

// Attaches a kprobe program to one side of each function of functions, in one step.  The
// load of the program stated many_functions.  The program runs at that side of each of
// them while the link is open, and the end of the link ends all of it in one step.  The
// kernel attaches all of them or none: a name that it does not have, or a function that
// it cannot trace, refuses the whole call.  A list with no function gives einval, and one
// of more than kMostTracedFunctions gives e2big, with no call.
//
// The kernel runs the program with preemption off, so no task loses its CPU inside of it.
// A tracing program and, on Linux 7.2, the program of a system call tracepoint run with
// preemption on.  The kernel skips each run of a program that is busy on its CPU, so a
// task that loses its CPU inside of one hides the events of each other task there
// (read_bpf_program_runs).  Complexity: linear in the functions.
template <eff::IsCtx Ctx, ::fixy::os::RightSet Rights>
    requires CtxFitsBpfAttach<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<LinkHandle>, ::foundation::os::Errno>
mint_bpf_functions_link(Ctx const& ctx, ProgramRef<Rights> program, FunctionSide side,
                        ::foundation::core::View<TracedFunction const> functions) noexcept {
    if (functions.is_empty()) return ::foundation::core::err(::foundation::os::Errno::einval);
    ::foundation::core::FixedList<std::uint64_t, kMostTracedFunctions> names{};
    ::foundation::core::FixedList<std::uint64_t, kMostTracedFunctions> cookies{};
    for (TracedFunction const& traced : functions) {
        bool const is_kept = names.append(detail::address_of_text_(traced.name)).is_ok()
                          && cookies.append(std::to_underlying(traced.cookie)).is_ok();
        if (!is_kept) return ::foundation::core::err(::foundation::os::Errno::e2big);
    }
    CRUCIBLE_TRY(count, detail::kernel_count_(names.size()));
    CRUCIBLE_TRY(descriptor, detail::descriptor_word_(program));
    detail::FunctionsLinkAttributes const attributes{
        .prog_fd = descriptor,
        .attach_type = std::to_underlying(ExpectedAttach::many_functions),
        .side = std::to_underlying(side),
        .cnt = count,
        .syms = detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(names.view())),
        .cookies = detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(cookies.view()))};
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return MakeDoor_<::fixy::os::kind::BpfLink, ::fixy::os::RightSet::none>::make(key, detail::kLinkCreate,
                                                                                  detail::bytes_of_(attributes));
}

// Attaches a tracing program to one side of each function of functions, in one step.  The
// load of the program stated the same side: function_entries or function_exits.  The
// attach, its end and its refusals are the ones of mint_bpf_functions_link.
//
// The kernel calls the program from the function itself, so a function with no program
// pays nothing, and the attach leaves no memory for each thread.  It runs the program with
// preemption on, and it skips and counts each run of a program that is busy on its CPU
// (read_bpf_program_runs).  A call that is inside of a function at the attach runs no exit
// program.  Linux 7.2 has this attach.  Up to Linux 7.2.9, another attach to a function
// also drops the exit programs of each call that is inside of it, with no count.
// Complexity: linear in the functions.
template <eff::IsCtx Ctx, ::fixy::os::RightSet Rights>
    requires CtxFitsBpfAttach<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<LinkHandle>, ::foundation::os::Errno>
mint_bpf_tracing_link(Ctx const& ctx, ProgramRef<Rights> program, FunctionSide side,
                      ::foundation::core::View<TracedFunctionType const> functions) noexcept {
    if (functions.is_empty()) return ::foundation::core::err(::foundation::os::Errno::einval);
    ::foundation::core::FixedList<std::uint32_t, kMostTracedFunctions> ids{};
    ::foundation::core::FixedList<std::uint64_t, kMostTracedFunctions> cookies{};
    for (TracedFunctionType const& traced : functions) {
        bool const is_kept =
            ids.append(traced.function.raw()).is_ok() && cookies.append(std::to_underlying(traced.cookie)).is_ok();
        if (!is_kept) return ::foundation::core::err(::foundation::os::Errno::e2big);
    }
    CRUCIBLE_TRY(count, detail::kernel_count_(ids.size()));
    CRUCIBLE_TRY(descriptor, detail::descriptor_word_(program));
    ExpectedAttach const attach =
        side == FunctionSide::entry ? ExpectedAttach::function_entries : ExpectedAttach::function_exits;
    detail::TracingLinkAttributes const attributes{
        .prog_fd = descriptor,
        .attach_type = std::to_underlying(attach),
        .ids = detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(ids.view())),
        .cookies = detail::address_of_bytes_(::foundation::core::detail::storage_of_run_(cookies.view())),
        .cnt = count};
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return MakeDoor_<::fixy::os::kind::BpfLink, ::fixy::os::RightSet::none>::make(key, detail::kLinkCreate,
                                                                                  detail::bytes_of_(attributes));
}

// Attaches a program to a perf event.  A tracepoint program takes the event of
// a tracepoint, and a perf_event program takes an event with a period, whose
// samples run it.  The kernel gives einval for a program of another type, and
// eexist for an event with a period that has a program.  The event holds the
// program, so the end of the event ends the attach, and the handle of the
// program can end before.
template <eff::IsCtx Ctx, ::fixy::os::RightSet ProgramRights, ::fixy::os::RightSet EventRights>
    requires CtxFitsBpfEventAttach<Ctx, ProgramRights, EventRights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
attach_bpf_program(Ctx const& ctx, ProgramRef<ProgramRights> program,
                   ::fixy::perf::PerfEventRef<EventRights> event) noexcept {
    CRUCIBLE_TRY(program_word, detail::descriptor_word_(program));
    CRUCIBLE_TRY(event_number, ::fixy::os::detail::HandleDoor::number_of(event));
    return detail::attach_to_event_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::ioctl>(ctx), event_number,
                                    program_word);
}

namespace detail {

// The lookup of the bytes of key into value, or no value when the map holds no
// such key (enoent).
template <class Kind, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
[[nodiscard]] ::foundation::core::Result<bool, ::foundation::os::Errno>
lookup_element_(Ctx const& ctx, ::fixy::os::HandleRef<Kind, Rights> map, ::foundation::core::View<std::byte const> key,
                ::foundation::core::View<std::byte const> value) noexcept {
    CRUCIBLE_TRY(descriptor, descriptor_word_(map));
    MapElementAttributes attributes{
        .map_fd = descriptor, .key = address_of_bytes_(key), .value = address_of_bytes_(value)};
    auto const call = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    using Found = ::foundation::core::Result<bool, ::foundation::os::Errno>;
    return issue_command_(call, kMapLookupElement, bytes_of_(attributes))
        .match([](::foundation::core::Unit) noexcept -> Found { return true; },
               [](::foundation::os::Errno error) noexcept -> Found {
                   if (error == ::foundation::os::Errno::enoent) return false;
                   return ::foundation::core::err(error);
               });
}

// The update of the bytes of key with the bytes of value.
template <class Kind, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
update_element_(Ctx const& ctx, ::fixy::os::HandleRef<Kind, Rights> map, ::foundation::core::View<std::byte const> key,
                ::foundation::core::View<std::byte const> value, UpdateFlag flag) noexcept {
    CRUCIBLE_TRY(descriptor, descriptor_word_(map));
    MapElementAttributes attributes{.map_fd = descriptor,
                                    .key = address_of_bytes_(key),
                                    .value = address_of_bytes_(value),
                                    .flags = std::to_underlying(flag)};
    auto const call = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return issue_command_(call, kMapUpdateElement, bytes_of_(attributes));
}

}  // namespace detail

// The value of key in a typed map, or no value when the map holds no such key.
// The kernel copies the value into the result.
template <MapEntry Key, MapEntry Value, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx> && ::fixy::os::HoldsRights<Rights, ::fixy::os::RightSet::read>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Option<Value>, ::foundation::os::Errno>
lookup_bpf_map(Ctx const& ctx, MapRef<Key, Value, Rights> map, Key const& key) noexcept {
    Value value{};
    CRUCIBLE_TRY(is_found, detail::lookup_element_(ctx, map, detail::bytes_of_(key), detail::bytes_of_(value)));
    if (!is_found) return ::foundation::core::Option<Value>{};
    return ::foundation::core::some(value);
}

// Writes value at key in a typed map.
template <MapEntry Key, MapEntry Value, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx> && ::fixy::os::HoldsRights<Rights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
update_bpf_map(Ctx const& ctx, MapRef<Key, Value, Rights> map, Key const& key, Value const& value,
               UpdateFlag flag = UpdateFlag::any) noexcept {
    return detail::update_element_(ctx, map, detail::bytes_of_(key), detail::bytes_of_(value), flag);
}

// Writes the bytes value at the bytes key in a map of bytes, such as the first
// value of a data section of an object.  The kernel reads as many bytes as the
// sizes of the map, so a run of another size gives einval and no call.  For a
// per-CPU map it reads one value for each possible CPU, so such a map gives
// einval and no call too.
template <eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
update_bpf_map_bytes(Ctx const& ctx, UntypedMap const& map, ::foundation::core::View<std::uint8_t const> key,
                     ::foundation::core::View<std::uint8_t const> value, UpdateFlag flag = UpdateFlag::any) noexcept {
    bool const has_sizes_of_map = key.size() == map.key_bytes().raw() && value.size() == map.value_bytes().raw();
    if (!has_sizes_of_map || is_per_cpu(map.type())) {
        return ::foundation::core::err(::foundation::os::Errno::einval);
    }
    return detail::update_element_(ctx, map.ref(), ::foundation::core::detail::storage_of_run_(key),
                                   ::foundation::core::detail::storage_of_run_(value), flag);
}

// Ends each write of the process to a map.  The programs of the map keep their
// writes unless the map has the flag read_only_program.
template <class Key, class Value, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx> && ::fixy::os::HoldsRights<Rights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
freeze_bpf_map(Ctx const& ctx, MapRef<Key, Value, Rights> map) noexcept {
    CRUCIBLE_TRY(descriptor, detail::descriptor_word_(map));
    detail::MapFreezeAttributes attributes{.map_fd = descriptor};
    auto const call = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx);
    return detail::issue_command_(call, detail::kMapFreeze, detail::bytes_of_(attributes));
}

// The context of a run of a syscall program: a record that the kernel copies
// as bytes, of at most 65535 bytes, the limit of the kernel.
template <class T>
concept RunContext = MapEntry<T> && (sizeof(T) <= 65535);

// Runs a syscall program one time with context as its context, and gives the
// value of its return.  The kernel copies the context back into context, so
// the program gives values to the process through it.  The kernel refuses a
// run of each other program type with einval.
//
// The form with a key is for a source file: its caller mints the key of the
// call from its context in a header (fixy/os/GrantKey.h).
template <RunContext Context, ::fixy::os::RightSet Rights>
    requires ::fixy::os::HoldsRights<Rights, ::fixy::os::RightSet::attach>
[[nodiscard]] inline ::foundation::core::Result<RunResult, ::foundation::os::Errno>
run_bpf_program(detail::CallKey call, ProgramRef<Rights> program, Context& context) noexcept {
    CRUCIBLE_TRY(descriptor, detail::descriptor_word_(program));
    detail::TestRunAttributes attributes{.prog_fd = descriptor,
                                         .ctx_size_in = std::uint32_t{sizeof(Context)},
                                         .ctx_in = detail::address_of_bytes_(detail::bytes_of_(context))};
    CRUCIBLE_TRY(done, detail::issue_command_(call, detail::kProgramTestRun, detail::bytes_of_(attributes)));
    static_cast<void>(done);
    return RunResult{.returned = attributes.retval};
}

template <RunContext Context, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsBpfAttach<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<RunResult, ::foundation::os::Errno>
run_bpf_program(Ctx const& ctx, ProgramRef<Rights> program, Context& context) noexcept {
    return run_bpf_program(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx), program, context);
}

// The runs of program that the kernel skipped since its load, on each CPU and for each
// process of the host.  The kernel skips a run when the program is busy on that CPU.  So
// a program that counts events counted each of them while this number did not change.  A
// kernel before Linux 6.7 does not count each skipped run, and then the read gives
// eopnotsupp.
//
// The form with a key is for a source file, as the one of run_bpf_program is.
template <::fixy::os::RightSet Rights>
[[nodiscard]] inline ::foundation::core::Result<ProgramRuns, ::foundation::os::Errno>
read_bpf_program_runs(detail::CallKey call, ProgramRef<Rights> program) noexcept {
    namespace os = ::foundation::os;
    bool const is_counted = os::mint_flag_admitted<os::KernelFlag::bpf_skipped_runs>(os::running_kernel()).is_some();
    if (!is_counted) return ::foundation::core::err(os::Errno::eopnotsupp);
    CRUCIBLE_TRY(descriptor, detail::descriptor_word_(program));
    detail::ProgramInfo info{};
    detail::ObjectInfoAttributes attributes{.bpf_fd = descriptor,
                                            .info_len = std::uint32_t{sizeof(info)},
                                            .info = detail::address_of_bytes_(detail::bytes_of_(info))};
    CRUCIBLE_TRY(done, detail::issue_command_(call, detail::kObjectInfo, detail::bytes_of_(attributes)));
    static_cast<void>(done);
    if (attributes.info_len < sizeof(info)) return ::foundation::core::err(::foundation::os::Errno::eopnotsupp);
    return ProgramRuns{.skipped = info.recursion_misses};
}

template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsBpfCall<Ctx>
[[nodiscard]] inline ::foundation::core::Result<ProgramRuns, ::foundation::os::Errno>
read_bpf_program_runs(Ctx const& ctx, ProgramRef<Rights> program) noexcept {
    return read_bpf_program_runs(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx), program);
}

}  // namespace fixy::bpf
