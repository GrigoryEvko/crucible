// The compile-time checks of foundation/EndProof.h.

#include <foundation/EndProof.h>

#include <type_traits>
#include <utility>

namespace foundation::detail::end_proof_checks {

class Right final {
public:
    [[nodiscard]] static constexpr EndProof<Right> end() noexcept { return {}; }
};
class OtherRight;
using Proof = EndProof<Right>;

// A proof takes no byte and no register, and its move and its end run no code.
static_assert(std::is_empty_v<Proof>);
static_assert(std::is_trivially_move_constructible_v<Proof> && std::is_trivially_destructible_v<Proof>);
// Only the class of the right makes one: not a caller, not a copy and not the bytes of an object.
static_assert(!std::is_default_constructible_v<Proof> && !std::is_aggregate_v<Proof>);
static_assert(!std::is_copy_constructible_v<Proof> && !std::is_copy_assignable_v<Proof>
              && !std::is_move_assignable_v<Proof>);
static_assert(!std::is_trivially_copyable_v<Proof>, "std::bit_cast must not make a proof");
// The proof of a different class is a different type, and none converts to it.
static_assert(!std::is_same_v<Proof, EndProof<OtherRight>> && !std::is_constructible_v<Proof, EndProof<OtherRight>>);

constexpr bool gives_its_proof_on() {
    Proof first = Right::end();
    [[maybe_unused]] Proof const second = std::move(first);
    return true;
}
static_assert(gives_its_proof_on());

}  // namespace foundation::detail::end_proof_checks
