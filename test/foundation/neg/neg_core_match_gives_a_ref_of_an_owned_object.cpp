// An arm of the rvalue match gives a Ref of the type of the object that a Box
// in the payload owns.  The Box ends in the match and frees its object, so a
// Ref of that object would dangle.  The walk reads a Box by its type argument,
// so the object of the Box is a part of the payload, and the match refuses each
// Ref of its type (BorrowsNoPart of foundation/core/Choice.h).  The arms give a
// Ref of an inline variable, so the refusal is the refusal of the match alone.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace owned_object {

struct Length {
    double meters = 0.0;
};

inline Length fallback_length{};

using Owned = ::foundation::core::Box<Length>;

[[nodiscard]] inline auto lend_fallback() noexcept {
    return ::foundation::core::erase_brand(::foundation::core::to(static_cast<Length const&>(fallback_length)));
}

}  // namespace owned_object

int main() {
    ::foundation::core::Option<owned_object::Owned> held{::foundation::core::none};
    auto const kept = std::move(held).match([](owned_object::Owned) noexcept { return owned_object::lend_fallback(); },
                                            []() noexcept { return owned_object::lend_fallback(); });
    return kept->meters > 0.0 ? 1 : 0;
}
