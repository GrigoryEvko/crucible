// The text of the fallback rows of the kernel floor
// (foundation/os/KernelFallbacks.h), and the report of the text one time in
// the process (report_kernel_fallbacks_once of foundation/os/KernelFloor.h).
// The rows come from flag_floor of foundation/os/KernelFloor.h, and the report
// writes through the sink write of the Report family.  The misses of the vDSO
// come from the cells of foundation/os/Vdso.h, which this file reads inline.  So
// a target that compiles this file without src/foundation/os/Vdso.cpp links, and
// it reports no miss.

#include <foundation/os/KernelFallbacks.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Format.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The state of the report of the fallback rows in the process.
enum class FallbackReport : std::uint8_t {
    pending,
    written,
};

// The one cell of the report in the process (CRUCIBLE_PROCESS_WIDE of
// foundation/Platform.h).  Each program and each shared library that links
// this file holds a copy, and the dynamic linker binds each copy to one
// object, also across RTLD_LOCAL.  So the first call of
// report_kernel_fallbacks_once in any of them writes the report, and each
// later call writes nothing.
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<FallbackReport> kernel_fallback_report_{FallbackReport::pending};

}  // namespace detail

namespace {

// The capacity of one line: the release, the word, the release of the row and
// the fallback text of the longest row.
constexpr std::size_t kLineCapacity = 512;

// The longest text of a row that the report reads, without its zero.  The
// longest fallback text of flag_floor holds about 160 characters.
constexpr std::size_t kRowTextBound = kLineCapacity;

// The text of a string literal of a row, up to its zero or kRowTextBound
// characters.  The bound also keeps the optimizer from making the walk a call
// of strlen of the C library, which the base does not import.  Complexity:
// linear in the length of the text.
[[nodiscard]] core::TextView text_of_row(char const* literal) noexcept {
    std::size_t size = 0;
    while (size < kRowTextBound && literal[size] != '\0') {
        ++size;
    }
    return core::mint_foreign_text(literal, core::ElementCount{size}).characters();
}

// The reason MISS as the end of a sentence.
[[nodiscard]] constexpr core::TextView text_of_miss(VdsoMiss miss) noexcept {
    switch (miss) {
        case VdsoMiss::no_image:
            return "the process has no vDSO image that the base can read";
        case VdsoMiss::no_tables:
            return "the image lacks a symbol table that the base can read, or a table is damaged";
        case VdsoMiss::no_version:
            return "the image gives the function only under a different version";
        case VdsoMiss::no_symbol:
            return "the image names no such function";
        default:
            ::foundation::core::unreachable();
    }
}

// What the door does without FUNCTION.
[[nodiscard]] constexpr core::TextView text_of_cost(VdsoCall function) noexcept {
    switch (function) {
        case VdsoCall::clock_gettime:
            return "Each read of a clock makes a system call.";
        case VdsoCall::getcpu:
            return "Each read of the current CPU makes a system call.";
        default:
            ::foundation::core::unreachable();
    }
}

}  // namespace

core::Result<core::TextView, core::Full<char>>
format_kernel_fallbacks(KernelVersion running, core::FixedText<kernel_fallback_text_capacity>& out) noexcept {
    out.clear();
    bool is_full = false;
    ::foundation::reflect::for_each_enumerator_value<KernelFlag>([&](KernelFlag flag) noexcept {
        if (is_full || judge_flag(flag, running) != FlagVerdict::fallback) {
            return;
        }
        FlagFloor const row = flag_floor(flag);
        core::FixedText<kLineCapacity> line{};
        bool const is_line_whole =
            core::format(line, "foundation: the kernel release {}.{}.{} lacks {}, which {}.{}.{} added. {}\n",
                         running.major, running.minor, running.patch, text_of_row(row.word), row.release.major,
                         row.release.minor, row.release.patch, text_of_row(row.fallback))
                .is_ok();
        is_full = !is_line_whole || out.append(line.view()).is_err();
    });
    if (is_full) {
        return core::err(core::Full<char>{});
    }
    return out.view();
}

core::Result<core::Unit, core::Full<char>>
append_vdso_miss(VdsoCall function, VdsoMiss miss, core::FixedText<kernel_fallback_text_capacity>& out) noexcept {
    core::FixedText<kLineCapacity> line{};
    CRUCIBLE_TRY(whole, core::format(line, "foundation: the vDSO gives no {}: {}. {}\n", core::enum_name_text(function),
                                     text_of_miss(miss), text_of_cost(function)));
    return out.append(whole);
}

core::Result<core::TextView, core::Full<char>>
format_start_report(KernelVersion running, core::FixedText<kernel_fallback_text_capacity>& out) noexcept {
    bool is_full = format_kernel_fallbacks(running, out).is_err();
    ::foundation::reflect::for_each_enumerator_value<VdsoCall>([&](VdsoCall function) noexcept {
        read_vdso_miss(function).match(
            [&](VdsoMiss miss) noexcept { is_full = is_full || append_vdso_miss(function, miss, out).is_err(); },
            [] noexcept {});
    });
    if (is_full) {
        return core::err(core::Full<char>{});
    }
    return out.view();
}

void report_kernel_fallbacks_once(KernelVersion running) noexcept {
    // The first exchange in the process finds the report pending.  Each later
    // call, in this library or in another, finds it written.
    if (detail::kernel_fallback_report_.exchange_acq_rel(detail::FallbackReport::written)
        == detail::FallbackReport::written) {
        return;
    }
    core::FixedText<kernel_fallback_text_capacity> text{};
    // A text that does not fit keeps its first lines, and the report writes
    // them.
    static_cast<void>(format_start_report(running, text));
    if (text.size() == 0) {
        return;
    }
    core::report(core::Sink::Err, "{}", text.view());
}

}  // namespace foundation::os
