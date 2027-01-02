// Negative compile test.  This file must fail to compile.
//
// A static object of a function is one object for each thread that calls it, as
// an object at namespace scope is.  This one holds a class with a member that is
// a context of a named thread with a gate.  The walk reaches the source through
// the member, the held source and the source of the thread.

#include <foundation/effects/Ctx.h>

namespace {

namespace fe = ::foundation::effects;

struct DriverThread {};
using LoadCtx = fe::Ctx<fe::Bg, fe::Row<fe::Effect::Bg, fe::Effect::Alloc, fe::Effect::IO, fe::Effect::Block,
                                        fe::Effect::Nondet, fe::Effect::Div>>;
using HeldCtx = fe::held_context_t<fe::child_context_t<LoadCtx, DriverThread>, ::foundation::GateLevel{1}>;

struct Driver final {
    HeldCtx ctx;
    int rounds = 0;
};

[[nodiscard]] int count_rounds() noexcept {
    static constexpr Driver driver{
        .ctx = fe::mint_held_context<::foundation::GateLevel{1}>(
            fe::testing::on_thread<DriverThread>(LoadCtx{fe::testing::bg()})),
        .rounds = 2,
    };
    return driver.rounds;
}

}  // namespace

int main() { return count_rounds(); }
