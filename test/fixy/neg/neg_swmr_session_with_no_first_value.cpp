// Negative compile test.  This file must fail to compile.
//
// A session with no first value gives zero bytes to a reader that comes before the first
// publish.  Limits{} has three retries, so that reader would get a value that no code
// wrote.  The session of such a payload takes its first value (SwmrSession of
// fixy/channels/SwmrSession.h).

#include <fixy/channels/SwmrSession.h>
#include <foundation/effects/Row.h>

#include <cstdint>

namespace swmr_no_first_value_fixture {
struct Limits {
    std::uint64_t retries = 3;
};
struct WriterTag {
    using permission_row = ::foundation::effects::Row<>;
};
struct ReaderTag {
    using permission_row = ::foundation::effects::Row<>;
};
inline auto reader_root() noexcept { return ::foundation::permissions::mint_permission_root<ReaderTag>(); }
inline auto writer_root() noexcept { return ::foundation::permissions::mint_permission_root<WriterTag>(); }
using Swmr = ::fixy::channels::swmr_session::SwmrSession<Limits, WriterTag, ReaderTag,
                                                         ::foundation::brand::brand_of_t<decltype(reader_root())>,
                                                         ::foundation::brand::brand_of_t<decltype(writer_root())>>;
}  // namespace swmr_no_first_value_fixture

int main() {
    swmr_no_first_value_fixture::Swmr const session{swmr_no_first_value_fixture::reader_root()};
    return 0;
}
