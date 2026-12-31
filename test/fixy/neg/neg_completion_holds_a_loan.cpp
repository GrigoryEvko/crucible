// Negative-compile test.  This file must fail to compile.
//
// The held object does not copy, but it holds a View of the array of the caller.  The caller keeps the
// array, so it could write or end it while the request runs (the held object of
// fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of hold for an object that holds a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

struct Loan final {
    ::fixy::View<std::uint32_t const> words{};

    explicit Loan(::fixy::View<std::uint32_t const> lent) noexcept : words{lent} {}
    Loan(Loan const&) = delete("one loan");
    Loan& operator=(Loan const&) = delete("one loan");
    Loan(Loan&&) noexcept = default;
    Loan& operator=(Loan&&) = delete("one loan");
    ~Loan() = default;
};

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        ::fixy::FixedArray<std::uint32_t, 4> const words{};
        auto [completion, filler] = std::move(source).hold(Loan{words.view()});
        static_cast<void>(std::move(filler).fill(ctx, 1U));
        static_cast<void>(std::move(completion).wait(ctx));
    }));
    return 0;
}
