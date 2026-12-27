// The take of a run-time id of the process (take_identity_word of
// foundation/core/Atomic.h).  The header is below the thread slots, so the
// take from the domain of foundation/IdBatch.h is out of line here.

#include <foundation/IdBatch.h>

#include <foundation/core/Atomic.h>

#include <cstdint>

namespace foundation::core::detail {

std::uint64_t take_identity_word() noexcept {
    return ::foundation::detail::identity_ids.take_from(::foundation::detail::identity_range);
}

}  // namespace foundation::core::detail
