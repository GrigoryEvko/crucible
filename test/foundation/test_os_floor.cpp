// Tests of the door directory of the base floor: the file door of
// foundation/os/File.h, the path of foundation/os/PathText.h, the kernel
// floor of foundation/os/KernelFloor.h and the null page of
// foundation/os/NullPage.h.  test_os_directory tests the doors of
// foundation/os/Directory.h.
//
// The start-up check of the kernel floor runs before main in each program
// that links the raw system call primitive, with the start-up check of the
// null page, so this test runs only on a kernel and a host that the checks
// admit.

#include <foundation/os/Auxiliary.h>
#include <foundation/os/File.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFallbacks.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/NullPage.h>
#include <foundation/os/PathText.h>
#include <foundation/os/Vdso.h>

#include <foundation/Platform.h>
#include <foundation/core/Algorithms.h>
#include <foundation/effects/Effect.h>

#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The context of the test, whose tags IO and Block the doors take.
constexpr ::foundation::effects::Test kTest = ::foundation::effects::testing::test();

// /proc/sys/kernel/ostype holds the name of the kernel and a newline.
void test_reads_a_whole_file() {
    core::FixedText<64> text;
    bool const has_read = os::read_file(kTest.io, kTest.block, "/proc/sys/kernel/ostype", text).is_ok();
    CRUCIBLE_FATAL_INVARIANT(has_read);
    CRUCIBLE_FATAL_INVARIANT(text.view() == core::TextView{"Linux\n"});
}

// A buffer that is full before the end of the file ends the read.
void test_stops_at_a_full_buffer() {
    core::FixedText<2> text;
    bool const has_read = os::read_file(kTest.io, kTest.block, "/proc/sys/kernel/ostype", text).is_ok();
    CRUCIBLE_FATAL_INVARIANT(has_read);
    CRUCIBLE_FATAL_INVARIANT(text.view() == core::TextView{"Li"});
}

// The open of a missing file gives the error of the kernel, and the text
// holds no character.
void test_gives_the_error_of_the_open() {
    core::FixedText<8> text;
    bool const is_missing =
        os::read_file(kTest.io, kTest.block, "/proc/sys/kernel/the-floor-test-names-no-file", text)
            .match([](core::Unit) { return false; }, [](os::Errno error) { return error == os::Errno::enoent; });
    CRUCIBLE_FATAL_INVARIANT(is_missing);
    CRUCIBLE_FATAL_INVARIANT(text.size() == 0);
}

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/foundation/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// A kernel with OPENAT2_REGULAR refuses a directory in the open with EFTYPE.
// On an older kernel the directory opens, and its read gives EISDIR: the door
// closes the descriptor and gives the error of the read.  qemu user mode gives
// the program the release of the host, and it drops OPENAT2_REGULAR with no
// error.  So the test admits the answer of an older kernel under the emulator
// too, and a kernel must give the answer of its release.
void test_gives_the_error_of_the_read() {
    core::FixedText<8> text;
    os::Errno const expected =
        os::judge_flag(os::KernelFlag::open_regular_only, os::running_kernel()) == os::FlagVerdict::admitted
            ? os::Errno::eftype
            : os::Errno::eisdir;
    bool const is_directory =
        os::read_file(kTest.io, kTest.block, "/proc", text)
            .match([](core::Unit) { return false; },
                   [expected](os::Errno error) {
                       return error == expected || (kIsUnderEmulator && error == os::Errno::eisdir);
                   });
    CRUCIBLE_FATAL_INVARIANT(is_directory);
    CRUCIBLE_FATAL_INVARIANT(text.size() == 0);
}

// The doors open and close one descriptor for each read, so many reads
// leave no descriptor open: the process has a limit of descriptors far
// below the count of reads.
void test_closes_each_descriptor() {
    for (int read = 0; read < 70000; ++read) {
        core::FixedText<8> text;
        bool const has_read = os::read_file(kTest.io, kTest.block, "/proc/sys/kernel/ostype", text).is_ok();
        CRUCIBLE_FATAL_INVARIANT(has_read);
    }
}

// The start-up hook keeps the auxiliary vector before main, so the door gives
// the page size and the clock ticks that a read of the file after main gives.
// The types 6 and 17 are AT_PAGESZ and AT_CLKTCK of <linux/auxvec.h>.  An
// entry is two words of 8 bytes, and the platform is little-endian.
// Complexity: linear in the bytes of the vector.
void test_keeps_the_auxiliary_vector() {
    constexpr std::uint64_t kPageSizeType = 6;
    constexpr std::uint64_t kClockTickType = 17;
    constexpr std::uint64_t kVdsoImageType = 33;
    constexpr std::size_t kEntryBytes = 16;
    constexpr std::size_t kWordBytes = 8;
    core::FixedText<4096> auxiliary;
    CRUCIBLE_FATAL_INVARIANT(os::read_file(kTest.io, kTest.block, "/proc/self/auxv", auxiliary).is_ok());
    std::uint64_t page_size = 0;
    std::uint64_t clock_ticks = 0;
    std::uint64_t vdso_image = 0;
    std::uint64_t type = 0;
    std::uint64_t value = 0;
    std::size_t position = 0;
    for (char const character : auxiliary.view()) {
        std::size_t const in_entry = position % kEntryBytes;
        std::uint64_t const byte = core::bit_cast<unsigned char>(character);
        if (in_entry < kWordBytes) {
            type |= byte << (8 * in_entry);
        } else {
            value |= byte << (8 * (in_entry - kWordBytes));
        }
        if (in_entry == kEntryBytes - 1) {
            if (type == kPageSizeType) page_size = value;
            if (type == kClockTickType) clock_ticks = value;
            if (type == kVdsoImageType) vdso_image = value;
            type = 0;
            value = 0;
        }
        ++position;
    }
    CRUCIBLE_FATAL_INVARIANT(page_size > 0 && clock_ticks > 0);
    CRUCIBLE_FATAL_INVARIANT(os::read_auxiliary(os::AuxiliaryEntry::page_size).value_or(0) == page_size);
    CRUCIBLE_FATAL_INVARIANT(os::read_auxiliary(os::AuxiliaryEntry::clock_ticks_per_second).value_or(0) == clock_ticks);
    // A process with no vDSO has no entry, and the door then gives no value.
    CRUCIBLE_FATAL_INVARIANT(os::read_auxiliary(os::AuxiliaryEntry::vdso_image).value_or(0) == vdso_image);
}

// A path holds each piece in order, and its CText reads the same characters.
void test_builds_a_path() {
    os::PathText<32> path;
    CRUCIBLE_FATAL_INVARIANT(path.append(core::CText{"/proc/"}).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append_decimal(42).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append_decimal(0).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append('x').is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.size() == 10);
    CRUCIBLE_FATAL_INVARIANT(path.c_text().view() == core::TextView{"/proc/420x"});

    // The largest 64-bit value has 20 digits, the most that a value has.
    os::PathText<64> widest;
    CRUCIBLE_FATAL_INVARIANT(widest.append_decimal(core::max_of<std::uint64_t>).is_ok());
    CRUCIBLE_FATAL_INVARIANT(widest.c_text().view() == core::TextView{"18446744073709551615"});
    CRUCIBLE_FATAL_INVARIANT(widest.append_decimal(10000000000000000000ULL).is_ok());
    CRUCIBLE_FATAL_INVARIANT(widest.size() == 40);
}

// An append that does not fit gives enametoolong, and an append of a zero
// byte gives einval.  The path keeps the characters that it held before.
void test_refuses_an_append_that_does_not_fit() {
    os::PathText<4> path;
    CRUCIBLE_FATAL_INVARIANT(path.append(core::CText{"abc"}).is_ok());
    bool const is_too_long =
        path.append(core::CText{"de"})
            .match([](core::Unit) { return false; }, [](os::Errno error) { return error == os::Errno::enametoolong; });
    CRUCIBLE_FATAL_INVARIANT(is_too_long);
    CRUCIBLE_FATAL_INVARIANT(path.append_decimal(12345).is_err());
    bool const is_zero = path.append('\0').match([](core::Unit) { return false; },
                                                 [](os::Errno error) { return error == os::Errno::einval; });
    CRUCIBLE_FATAL_INVARIANT(is_zero);
    CRUCIBLE_FATAL_INVARIANT(path.c_text().view() == core::TextView{"abc"});
    CRUCIBLE_FATAL_INVARIANT(path.append('d').is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append('e').is_err());
    CRUCIBLE_FATAL_INVARIANT(path.c_text().view() == core::TextView{"abcd"});
}

// The hex append writes a fixed count of lower-case digits, with the zeros
// that lead, so a hash splits into the two parts of an object path.  A count
// that does not fit gives enametoolong, and the path keeps its characters.
void test_appends_hex_digits() {
    std::uint64_t volatile hash = 0x0a1b2c3d4e5f6071ULL;
    os::PathText<25> path;
    CRUCIBLE_FATAL_INVARIANT(path.append(core::CText{"objects/"}).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append_hex<2>(hash >> 56U).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append('/').is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append_hex<14>(hash).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.c_text().view() == core::TextView{"objects/0a/1b2c3d4e5f6071"});
    bool const is_too_long = path.append_hex<16>(hash).match(
        [](core::Unit) { return false; }, [](os::Errno error) { return error == os::Errno::enametoolong; });
    CRUCIBLE_FATAL_INVARIANT(is_too_long);
    CRUCIBLE_FATAL_INVARIANT(path.c_text().view() == core::TextView{"objects/0a/1b2c3d4e5f6071"});
}

// The verdict of the start-up check for each kind of release text.
void test_judges_each_release_text() {
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("2.6.0") == os::KernelVerdict::too_old);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("999.0") == os::KernelVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("5.5.19") == os::KernelVerdict::too_old);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("5.6.0") == os::KernelVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("7.1.4-202.fc44.x86_64") == os::KernelVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("6.1.") == os::KernelVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("") == os::KernelVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("6") == os::KernelVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("6.x") == os::KernelVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("x.1") == os::KernelVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("70000.1") == os::KernelVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("6.1.70000") == os::KernelVerdict::unreadable);
}

// The floor is 5.6 on the two architectures: the release of openat2, which
// each open beneath a directory issues, and the newest call that is no
// feature call.  The rows of the flags that a door needs in each call count
// too, so a new such row above 5.6 fails this test.
void test_derives_the_floor() {
    os::KernelVersion const floor = os::minimum_kernel();
    CRUCIBLE_FATAL_INVARIANT(std::is_eq(floor <=> os::KernelVersion{5, 6, 0}));
}

// The count of the rows of the flags that break a rule of the flags of
// foundation/os/KernelFloor.h: a row with no word, a fallback row with no
// fallback text, a row of the need each_call with a fallback text, a row of
// a word that came before 2.6.0, or a row that a release far in the future
// does not admit.
consteval std::size_t count_rows_that_break_a_rule() {
    std::size_t broken = 0;
    ::foundation::reflect::for_each_enumerator_value<os::KernelFlag>([&broken](os::KernelFlag flag) {
        os::FlagFloor const row = os::flag_floor(flag);
        bool const has_fallback_text = row.fallback[0] != '\0';
        bool const is_fallback_row = row.need == os::FlagNeed::fallback;
        bool const is_broken = row.word[0] == '\0' || has_fallback_text != is_fallback_row
                            || !(os::KernelVersion{2, 6, 0} < row.release)
                            || os::judge_flag(flag, os::KernelVersion{999, 0, 0}) != os::FlagVerdict::admitted;
        broken += is_broken ? 1 : 0;
    });
    return broken;
}

// Each row obeys the rules of the flags.
void test_each_flag_row_obeys_the_rules() {
    static_assert(count_rows_that_break_a_rule() == 0, "a row of flag_floor breaks a rule of THE FLAGS");
    CRUCIBLE_FATAL_INVARIANT(count_rows_that_break_a_rule() == 0);
}

// The verdict of each row above the floor on a release that lacks its word
// and on the release that added it.  A release that lacks the word gives the
// fallback of the row, so the process runs there.
void test_judges_each_flag_above_the_floor() {
    using os::FlagVerdict;
    using os::KernelFlag;
    using os::KernelVersion;
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_populate_read, KernelVersion{5, 13, 19})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_populate_read, KernelVersion{5, 14, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_populate_write, KernelVersion{5, 13, 19})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_populate_write, KernelVersion{5, 14, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::ring_coop_taskrun, KernelVersion{5, 18, 19})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::ring_coop_taskrun, KernelVersion{5, 19, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::ring_single_issuer, KernelVersion{5, 19, 17})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::ring_single_issuer, KernelVersion{6, 0, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_collapse, KernelVersion{6, 0, 19})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_collapse, KernelVersion{6, 1, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_guard_install, KernelVersion{6, 12, 60})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_guard_install, KernelVersion{6, 13, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::ring_defer_taskrun, KernelVersion{6, 0, 19})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::ring_defer_taskrun, KernelVersion{6, 1, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::tcp_rto_min_us, KernelVersion{6, 14, 11})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::tcp_rto_min_us, KernelVersion{6, 15, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_ranges, KernelVersion{6, 14, 11})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::advise_ranges, KernelVersion{6, 15, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::thp_refusal_flags, KernelVersion{6, 17, 13})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::thp_refusal_flags, KernelVersion{6, 18, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::memory_file_no_exec, KernelVersion{6, 2, 16})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::memory_file_no_exec, KernelVersion{6, 3, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::open_regular_only, KernelVersion{7, 1, 9})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::open_regular_only, KernelVersion{7, 2, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::bpf_traced_functions, KernelVersion{7, 2, 9})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::bpf_traced_functions, KernelVersion{7, 2, 10})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::close_descriptor_range, KernelVersion{5, 8, 18})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::close_descriptor_range, KernelVersion{5, 9, 0})
                             == FlagVerdict::admitted);
    // Linux 6.4 to 6.9 retry the first anonymous fault of a fresh mapping
    // under the mmap lock, so the lock of one mapping counts from 6.10.
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::per_vma_anonymous_fault, KernelVersion{6, 4, 0})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::per_vma_anonymous_fault, KernelVersion{6, 9, 12})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::per_vma_anonymous_fault, KernelVersion{6, 10, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::pagemap_scan, KernelVersion{6, 6, 30})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::pagemap_scan, KernelVersion{6, 7, 0}) == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::auxiliary_vector_call, KernelVersion{6, 4, 6})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::auxiliary_vector_call, KernelVersion{6, 4, 7})
                             == FlagVerdict::admitted);
    // The release of the BPF atomics is 5.12 on x86-64 and 5.18 on aarch64.
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::bpf_atomics, KernelVersion{5, 11, 22})
                             == FlagVerdict::fallback);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::bpf_atomics, KernelVersion{5, 18, 0}) == FlagVerdict::admitted);
}

// A release that lacks a word that a door needs in each call refuses the
// row.  The floor counts such a row, so the start-up check refuses the
// release too.
void test_refuses_a_flag_of_each_call() {
    using os::FlagVerdict;
    using os::KernelFlag;
    using os::KernelVersion;
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::resolve_beneath, KernelVersion{5, 5, 19})
                             == FlagVerdict::refused);
    CRUCIBLE_FATAL_INVARIANT(os::judge_release("5.5.19") == os::KernelVerdict::too_old);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::resolve_beneath, KernelVersion{5, 6, 0})
                             == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::open_path, KernelVersion{2, 6, 38}) == FlagVerdict::refused);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::open_path, KernelVersion{2, 6, 39}) == FlagVerdict::admitted);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::status_attribute_verity, KernelVersion{5, 4, 99})
                             == FlagVerdict::refused);
    CRUCIBLE_FATAL_INVARIANT(os::judge_flag(KernelFlag::status_attribute_verity, KernelVersion{5, 5, 0})
                             == FlagVerdict::admitted);
}

// The count of the rows of the need fallback that the release running lacks,
// by judge_flag: the oracle of the text of the report.
[[nodiscard]] std::size_t count_fallback_rows(os::KernelVersion running) noexcept {
    std::size_t count = 0;
    ::foundation::reflect::for_each_enumerator_value<os::KernelFlag>([&](os::KernelFlag flag) noexcept {
        if (os::judge_flag(flag, running) == os::FlagVerdict::fallback) ++count;
    });
    return count;
}

// The count of the lines of a text.  Complexity: linear in its size.
[[nodiscard]] std::size_t count_lines(core::TextView text) noexcept {
    std::size_t count = 0;
    for (char const character : text) {
        if (character == '\n') ++count;
    }
    return count;
}

// The text of the report of the init door holds one line for each row of the need
// fallback that a release lacks, and nothing for a release that has each
// word.  The release of the floor lacks each row above it.  The release just
// before TCP_RTO_MIN_US lacks that word, the refusal flags of THP,
// PIDFD_SELF_THREAD, OPENAT2_REGULAR and BPF_TRACE_FENTRY_MULTI.
void test_reports_each_fallback_row_of_a_release() {
    core::FixedText<os::kernel_fallback_text_capacity> text{};
    os::KernelVersion const floor{5, 6, 0};
    core::TextView const at_floor =
        os::format_kernel_fallbacks(floor, text).expect("the rows of the floor fit the text of the report");
    CRUCIBLE_FATAL_INVARIANT(count_lines(at_floor) == count_fallback_rows(floor));
    CRUCIBLE_FATAL_INVARIANT(count_lines(at_floor) >= 7);
    CRUCIBLE_FATAL_INVARIANT(core::starts_with(at_floor, "foundation: the kernel release 5.6.0 lacks "));
    CRUCIBLE_FATAL_INVARIANT(core::find(at_floor, "MADV_POPULATE_WRITE, which 5.14.0 added. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(at_floor, "MADV_COLLAPSE, which 6.1.0 added. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(at_floor, "close_range, which 5.9.0 added. ").is_some());

    os::KernelVersion const before_rto{6, 14, 11};
    core::TextView const at_rto = os::format_kernel_fallbacks(before_rto, text).expect("five rows fit the text");
    CRUCIBLE_FATAL_INVARIANT(count_lines(at_rto) == 5 && count_fallback_rows(before_rto) == 5);
    CRUCIBLE_FATAL_INVARIANT(core::find(at_rto, "OPENAT2_REGULAR, which 7.2.0 added. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(at_rto, "BPF_TRACE_FENTRY_MULTI, which 7.2.10 added. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(at_rto, "PIDFD_SELF_THREAD, which 6.15.0 added. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(at_rto, "TCP_RTO_MIN_US, which 6.15.0 added. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(at_rto, "The option door gives enoprotoopt.").is_some());

    core::TextView const at_future = os::format_kernel_fallbacks(os::KernelVersion{999, 0, 0}, text).expect("empty");
    CRUCIBLE_FATAL_INVARIANT(at_future.size() == 0);
}

// The start-up check keeps the release of the running kernel, and the floor
// admits that release, so the report of the init door judges the release of
// this host.  The text of that release holds one line for each row it lacks.
void test_keeps_the_running_release() {
    os::KernelVersion const running = os::running_kernel();
    CRUCIBLE_FATAL_INVARIANT(!(running < os::minimum_kernel()));
    core::FixedText<os::kernel_fallback_text_capacity> text{};
    core::TextView const report = os::format_kernel_fallbacks(running, text).expect("the rows of this host fit");
    CRUCIBLE_FATAL_INVARIANT(count_lines(report) == count_fallback_rows(running));
}

// The report names each function that the vDSO does not give, with a different
// text for each reason, and it keeps the text before the line.  The whole report
// of a release that lacks no word holds one line for each miss of this process,
// so it is empty on a host whose vDSO gives each function.
void test_reports_each_miss_of_the_vdso() {
    using os::VdsoCall;
    using os::VdsoMiss;
    core::FixedText<os::kernel_fallback_text_capacity> text{};
    CRUCIBLE_FATAL_INVARIANT(os::append_vdso_miss(VdsoCall::clock_gettime, VdsoMiss::no_tables, text).is_ok());
    CRUCIBLE_FATAL_INVARIANT(text.view()
                             == core::TextView{"foundation: the vDSO gives no clock_gettime: the image lacks a symbol "
                                               "table that the base can read, or a table is damaged. Each read of a "
                                               "clock makes a system call.\n"});
    CRUCIBLE_FATAL_INVARIANT(os::append_vdso_miss(VdsoCall::getcpu, VdsoMiss::no_image, text).is_ok());
    CRUCIBLE_FATAL_INVARIANT(count_lines(text.view()) == 2);
    CRUCIBLE_FATAL_INVARIANT(core::find(text.view(), "gives no getcpu: the process has no vDSO image").is_some());
    CRUCIBLE_FATAL_INVARIANT(core::find(text.view(), "Each read of the current CPU makes a system call.").is_some());
    CRUCIBLE_FATAL_INVARIANT(os::append_vdso_miss(VdsoCall::clock_gettime, VdsoMiss::no_version, text).is_ok());
    CRUCIBLE_FATAL_INVARIANT(core::find(text.view(), "only under a different version. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(os::append_vdso_miss(VdsoCall::clock_gettime, VdsoMiss::no_symbol, text).is_ok());
    CRUCIBLE_FATAL_INVARIANT(core::find(text.view(), "the image names no such function. ").is_some());
    CRUCIBLE_FATAL_INVARIANT(count_lines(text.view()) == 4);

    std::size_t const clock_misses = os::read_vdso_miss(VdsoCall::clock_gettime).is_some() ? 1 : 0;
    std::size_t const cpu_misses = os::read_vdso_miss(VdsoCall::getcpu).is_some() ? 1 : 0;
    core::TextView const whole = os::format_start_report(os::KernelVersion{999, 0, 0}, text).expect("two lines fit");
    CRUCIBLE_FATAL_INVARIANT(count_lines(whole) == clock_misses + cpu_misses);
}

// A line that does not fit leaves the text as it was.
void test_keeps_a_text_with_no_room() {
    core::FixedText<os::kernel_fallback_text_capacity> text{};
    while (text.size() + 100 < os::kernel_fallback_text_capacity) {
        CRUCIBLE_FATAL_INVARIANT(text.append("0123456789").is_ok());
    }
    std::size_t const before = text.size();
    CRUCIBLE_FATAL_INVARIANT(os::append_vdso_miss(os::VdsoCall::clock_gettime, os::VdsoMiss::no_symbol, text).is_err());
    CRUCIBLE_FATAL_INVARIANT(text.size() == before);
}

// A proof of a flag comes from the mint only where the release admits the
// row of the flag.  The release of a test is a fake floor: a release that
// lacks the row gives no proof, and the door that takes the proof is then
// out of reach.  The running release of each host of the tree admits the
// floor of each call, so it gives the proof of resolve_beneath.
void test_mints_a_proof_only_for_an_admitted_flag() {
    using os::KernelFlag;
    using os::KernelVersion;
    CRUCIBLE_FATAL_INVARIANT(os::mint_flag_admitted<KernelFlag::pagemap_scan>(KernelVersion{6, 6, 30}).is_none());
    CRUCIBLE_FATAL_INVARIANT(os::mint_flag_admitted<KernelFlag::pagemap_scan>(KernelVersion{6, 7, 0}).is_some());
    CRUCIBLE_FATAL_INVARIANT(os::mint_flag_admitted<KernelFlag::resolve_beneath>(KernelVersion{5, 5, 19}).is_none());
    CRUCIBLE_FATAL_INVARIANT(os::mint_flag_admitted<KernelFlag::resolve_beneath>(os::running_kernel()).is_some());
}

// The verdict of the start-up check of the null page for each kind of text of
// the setting vm.mmap_min_addr.  The setting of this host passed the check
// before main, so its text reads as guarded.
void test_judges_each_lowest_map_address() {
    using os::NullPageVerdict;
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("65536\n") == NullPageVerdict::guarded);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("4096\n") == NullPageVerdict::guarded);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("4096") == NullPageVerdict::guarded);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("4095\n") == NullPageVerdict::too_low);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("0\n") == NullPageVerdict::too_low);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("") == NullPageVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("\n") == NullPageVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("65536\n\n") == NullPageVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address(" 65536\n") == NullPageVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("-1\n") == NullPageVerdict::unreadable);
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address("18446744073709551616\n") == NullPageVerdict::unreadable);
    core::FixedText<32> setting{};
    CRUCIBLE_FATAL_INVARIANT(os::read_file(kTest.io, kTest.block, "/proc/sys/vm/mmap_min_addr", setting).is_ok());
    CRUCIBLE_FATAL_INVARIANT(os::judge_lowest_map_address(setting.view()) == NullPageVerdict::guarded);
}

}  // namespace

int main() {
    test_reads_a_whole_file();
    test_stops_at_a_full_buffer();
    test_gives_the_error_of_the_open();
    test_gives_the_error_of_the_read();
    test_closes_each_descriptor();
    test_keeps_the_auxiliary_vector();
    test_builds_a_path();
    test_refuses_an_append_that_does_not_fit();
    test_appends_hex_digits();
    test_judges_each_release_text();
    test_derives_the_floor();
    test_each_flag_row_obeys_the_rules();
    test_judges_each_flag_above_the_floor();
    test_refuses_a_flag_of_each_call();
    test_reports_each_fallback_row_of_a_release();
    test_keeps_the_running_release();
    test_reports_each_miss_of_the_vdso();
    test_keeps_a_text_with_no_room();
    test_mints_a_proof_only_for_an_admitted_flag();
    test_judges_each_lowest_map_address();
    return 0;
}
