// The compile-time checks of crucible/cipher/StoreError.h.

#include <crucible/cipher/StoreError.h>

#include <cstdint>

namespace crucible {

namespace detail_store_error_checks {

// The reason of Reason with the value raw, or no value.
template <class Reason>
[[nodiscard]] consteval ::fixy::Option<Reason> reason_of(std::uint32_t raw) {
    return ::fixy::enum_from<Reason>(::fixy::narrow<std::uint8_t>(raw).expect("the walk stays in one byte"));
}

// Each reason of Reason has a text of text_of, and no two reasons share one text.  A
// reason with no arm in the switch reaches unreachable(), which is no constant
// expression, so the build stops.  Quadratic in the number of values of the underlying
// type.
template <class Reason, class TextOf>
[[nodiscard]] consteval bool each_reason_has_its_own_text(TextOf text_of) {
    for (std::uint32_t first = 0; first < 256; ++first) {
        for (Reason const reason : reason_of<Reason>(first)) {
            if (text_of(reason).size() == 0) return false;
            for (std::uint32_t second = first + 1; second < 256; ++second) {
                for (Reason const other : reason_of<Reason>(second)) {
                    if (text_of(other) == text_of(reason)) return false;
                }
            }
        }
    }
    return true;
}
static_assert(each_reason_has_its_own_text<StoreError>([](StoreError reason) { return store_error_text(reason); }));
static_assert(each_reason_has_its_own_text<StoreCommitError>([](StoreCommitError reason) {
    return store_commit_error_text(reason);
}));

}  // namespace detail_store_error_checks

}  // namespace crucible
