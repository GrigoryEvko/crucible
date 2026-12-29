// Negative-compile test.  This file must fail to compile.
//
// Under check::Cancel the destructor of a dropped session cancels it and drops the Resource.  This
// Resource owes a consume, as a socket does, so no destructor can end it.
//
// Expected diagnostic: the assertion of the policy.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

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
}  // namespace

int main() {
    namespace s = ::fixy::session;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto session = s::mint_session<s::Send<int, s::End>, s::check::Cancel>(ctx, Socketlike{3});
    return std::move(session).detach_with_resource(s::detach_reason::TestInstrumentation{}).close();
}
