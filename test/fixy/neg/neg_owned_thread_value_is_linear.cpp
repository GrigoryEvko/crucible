// Negative compile test.  This file must fail to compile.
//
// An owner that ends with no join ends the value of the body, and nobody reads
// it.  A linear value must reach its consumer, so the mint refuses a body that
// gives one.
//
// Expected diagnostic: no candidate of mint_owned_thread, with a note that the
// value is not droppable.

#include <fixy/os/OwnedThread.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

namespace {

class[[= ::foundation::linear::linear{}]] Token final {
public:
    Token() noexcept {}
    Token(Token const&) = delete("a linear token has one owner");
    Token& operator=(Token const&) = delete("a linear token has one owner");
    Token(Token&&) noexcept = default;
    Token& operator=(Token&&) noexcept = default;
    ~Token() = default;

private:
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    [[maybe_unused]] auto started = ::fixy::thread::mint_owned_thread(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, []() noexcept { return Token{}; });
    return 0;
}
