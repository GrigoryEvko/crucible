// The compile-time checks of fixy/os/Stdio.h.

#include <fixy/os/Stdio.h>

#include <foundation/core/LendTable.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>

#include <cstddef>

namespace fixy::os::detail::stdio_invariants {

using Reader = LineReader<8>;
using OtherReader = LineReader<16>;

// The gate of a reach (ReachesNoLineReader): a body that names its reader by a
// reference, by a reference to const, or through a member of a class reaches
// it.  A body that reaches a reader of another capacity, or
// nothing, does not.
struct ByReference final {
    Reader& reader;
};
struct ByConstReference final {
    Reader const& reader;
};
struct ThroughAMember final {
    ByConstReference note;
};
struct ToAnotherReader final {
    OtherReader& reader;
};
struct ToNothing final {
    std::size_t count = 0;
};
static_assert(!ReachesNoLineReader<ByReference, 8> && !ReachesNoLineReader<ByConstReference, 8>
              && !ReachesNoLineReader<ThroughAMember, 8>);
static_assert(ReachesNoLineReader<ToAnotherReader, 8> && ReachesNoLineReader<ToNothing, 8>);
static_assert(!ReachesNoLineReader<ToAnotherReader, 16>);

// The door: a body that holds a reference to its reader does not bind, and a
// body that holds a reference to a reader of another capacity binds.
template <class Body>
concept FitsTheDoor = requires(Reader& reader, Body body) {
    reader.with_next_line_from_(
        [](::foundation::core::View<char>) noexcept {
            return ::foundation::core::Result<std::size_t, ::foundation::os::Errno>{std::size_t{0}};
        },
        static_cast<Body&&>(body));
};
struct ReachingBody final {
    Reader& reader;
    [[nodiscard]] std::size_t operator()(::foundation::core::TextView line) const noexcept { return line.size(); }
};
struct OtherReaderBody final {
    OtherReader& reader;
    [[nodiscard]] std::size_t operator()(::foundation::core::TextView line) const noexcept { return line.size(); }
};
static_assert(!FitsTheDoor<ReachingBody> && FitsTheDoor<OtherReaderBody>);
static_assert(FitsTheDoor<decltype([](::foundation::core::TextView line) noexcept { return line.size(); })>);

// The row of LineReader in the lend table of the base (the words of
// foundation/core/LendTable.h, and the table in its check file).
//   gives out                      nothing: with_next_line and
//                                  with_next_line_from_ lend the line to a body
//   doors that end, move or free   none (no move, no assignment)
//   mark                           loan_key_mark, no storage mark
//   step                           capture_gate
//   rule                           agrees
// The gate of each door refuses a body and a step that reach the reader, and
// the kind loan-key-static of the plugin holds the static route.
static_assert(!::foundation::core::GivesBorrowOut<Reader>);
static_assert(::foundation::core::states_mark<Reader, ^^::foundation::core::loan_key_mark>);
static_assert(::foundation::core::holds_row<Reader>(::foundation::core::LendClass::lends_in_body,
                                                    ::foundation::core::StorageMark::bare,
                                                    ::foundation::core::LendStep::capture_gate,
                                                    ::foundation::core::LendRule::agrees));
static_assert(!::foundation::core::holds_row<Reader>(::foundation::core::LendClass::lends_in_body,
                                                     ::foundation::core::StorageMark::bare,
                                                     ::foundation::core::LendStep::storage_stays,
                                                     ::foundation::core::LendRule::agrees));

}  // namespace fixy::os::detail::stdio_invariants
