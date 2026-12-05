#include <foundation/diag/Runtime.h>
#include <foundation/diag/JsonEmitter.h>

#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/os/Abort.h>

#include <cstddef>
#include <cstdint>

namespace foundation::diag {

void default_violation_sink(Category cat, ViolationContextText const& fn, ViolationDetailText const& detail) noexcept {
    emit_legacy_text_violation(core::Sink::Err, cat, fn, detail);
}

// One sink for the process.  A program installs its sink one time, and a
// violation in any shared library that links this file reaches it.  The
// object is inline, so that it has the vague linkage that the marker needs.
// No header declares it, so only this file names it.  It is a cell of the
// Atomic family (foundation/core/Atomic.h), so a model check of the family
// reaches it.
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<violation_sink_t> violation_sink_slot{&default_violation_sink};

violation_sink_t set_violation_sink(violation_sink_t sink) noexcept {
    return violation_sink_slot.exchange_acq_rel(sink);
}

violation_sink_t current_violation_sink() noexcept { return violation_sink_slot.load_acquire(); }

void report_violation(Category cat, ViolationContextText const& fn, ViolationDetailText const& detail) noexcept {
    const auto sink = violation_sink_slot.load_acquire();
    if (sink) [[likely]] {
        sink(cat, fn, detail);
    }
}

void report_violation_and_abort(Category cat, ViolationContextText const& fn,
                                ViolationDetailText const& detail) noexcept {
    report_violation(cat, fn, detail);
    os::abort_process();
}

namespace {

// The most characters of the field fn of report_violation_at.  A longer text
// loses its end.
constexpr std::size_t location_capacity = 2048;

// The text "<file>:<line>:<column>@<function>" of one violation.  The object
// is on the stack of report_violation_at, so it uses no thread-local storage
// and no heap.  The sink runs inside that call, so the view of the text is
// valid while the sink reads it.  The text is built with no stdio and no
// locale.
class LocationText {
public:
    explicit LocationText(std::source_location const& loc) noexcept {
        append(loc.file_name());
        append(':');
        append_decimal(loc.line());
        append(':');
        append_decimal(loc.column());
        append('@');
        append(loc.function_name());
    }

    LocationText(LocationText const&) = delete("the view of the text points into this object");
    LocationText& operator=(LocationText const&) = delete("the view of the text points into this object");

    // The characters of the text.  The view borrows this object, which the
    // copy is refused for, and the caller keeps the object while a sink runs.
    [[nodiscard]] core::TextView view() const noexcept { return text_.view(); }

private:
    void append(char byte) noexcept {
        if (text_.size() < location_capacity) {
            text_.append(byte).expect("the text has room for one more character");
        }
    }

    // A null name writes nothing.
    void append(char const* text) noexcept {
        if (text == nullptr) return;
        for (; *text != '\0' && text_.size() < location_capacity; ++text)
            append(*text);
    }

    // A std::uint_least32_t has at most 10 decimal digits on each target of
    // the tree.
    void append_decimal(std::uint_least32_t value) noexcept {
        char digits[10] = {};
        std::size_t count = 0;
        do {
            digits[count] = static_cast<char>('0' + value % 10U);
            ++count;
            value /= 10U;
            // The second test states the bound of count to the compiler.
        } while (value != 0U && count < sizeof digits);
        while (count > 0) {
            --count;
            append(digits[count]);
        }
    }

    core::FixedText<location_capacity> text_{};
};

}  // namespace

void report_violation_at(Category cat, core::TextView detail, std::source_location loc) noexcept {
    LocationText const location{loc};
    report_violation(cat, ViolationContextText{location.view()}, ViolationDetailText{detail});
}

void report_violation_at_and_abort(Category cat, core::TextView detail, std::source_location loc) noexcept {
    report_violation_at(cat, detail, loc);
    os::abort_process();
}

}  // namespace foundation::diag
