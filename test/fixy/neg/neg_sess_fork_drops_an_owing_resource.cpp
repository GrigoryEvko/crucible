// Negative-compile test.  This file must fail to compile.
//
// Each side of a forked channel runs on a thread that drops its Resource at End.  This Resource owes
// a consume, as a socket does, so the caller could never close it.
//
// Expected diagnostic: the deleted mint of a fork over a Resource that owes a consume.

#include <fixy/Ctx.h>
#include <fixy/session/Mint.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] Socketlike final {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int descriptor = 0;
    explicit Socketlike(int opened) noexcept : descriptor{opened} {}
    Socketlike(Socketlike&& other) noexcept : descriptor{other.descriptor} {}
    Socketlike(Socketlike const&) = delete("a descriptor has one owner");
    Socketlike& operator=(Socketlike const&) = delete("a descriptor has one owner");
    Socketlike& operator=(Socketlike&&) = delete("a descriptor has one owner for its life");
    ~Socketlike() = default;
    [[nodiscard]] int close() && noexcept { return descriptor; }
    friend void cancel_session(Socketlike&) noexcept {}
};
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
}  // namespace

int main() {
    namespace s = ::fixy::session;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    auto const body = [](auto head, auto const& /*view*/, auto const& /*own_ctx*/) noexcept { return head; };
    static_cast<void>(s::mint_forked_channel<s::End, Left, Right>(
        ctx, ::foundation::permissions::mint_permission_root<Whole>(), Socketlike{3}, Socketlike{4}, body, body));
    return 0;
}
