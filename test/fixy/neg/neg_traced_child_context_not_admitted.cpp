// Negative compile test.  This file must fail to compile.
//
// spawn_traced_child mints the key of ptrace from its context, and ptrace
// lifts IO and Block.  A context that owns Test and nothing more fits the
// child door, but its row does not admit the row of ptrace, so the door
// refuses it.

#include <fixy/os/Process.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

namespace {

namespace eff = ::foundation::effects;
using TestOnlyCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test>>;

[[maybe_unused]] void attempt(TestOnlyCtx const& test) {
    auto started = ::fixy::process::spawn_traced_child(test, ::fixy::process::TracedMemory{}, []() noexcept {});
    static_cast<void>(started);
}

}  // namespace

int main() { return 0; }
