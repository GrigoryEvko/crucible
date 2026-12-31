// Negative-compile test.  This file must fail to compile.
//
// The body keeps the completion for later and forgets it there.  The buffer of the request would
// end with the Option while nobody took the end of the request (the rights of a request of
// fixy/concurrent/Completion.h).
//
// Expected diagnostic: the Option is a linear sum that ends with its payload.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

struct BufferTag final {
    using permission_row = ::foundation::effects::Row<>;
};

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        auto [completion, filler] =
            std::move(source).hold(::foundation::permissions::mint_permission_root<BufferTag>());
        auto forgotten = ::fixy::some(std::move(completion));
        static_cast<void>(std::move(filler).fill(ctx, 1U));
    }));
    return 0;
}
