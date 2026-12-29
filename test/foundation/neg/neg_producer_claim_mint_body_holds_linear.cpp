// The closure that mint_producer_context of a producer claim calls after a claim captures a
// linear end by move.  The claim calls the closure and ends it, and a call is no
// consume, so the end would end with the claim.  The linear twin of the door refuses it.
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_fixture {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};

// Only the brand builds its claim.
struct Owner {
    ::foundation::effects::host::ProducerClaim<Owner> claim{};
};
}  // namespace neg_fixture

int main() {
    neg_fixture::Owner owner{};
    neg_fixture::End end{7};
    static_cast<void>(
        owner.claim.mint_producer_context([held = std::move(end)]() noexcept { static_cast<void>(held.handle); }));
    return 0;
}
