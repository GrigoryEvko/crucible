// A body of the foreground record runs on a context whose row has no IO, and
// it asks the context for the tag IO to read a file of /proc.  Only a context
// whose row holds IO gives the tag, so the body reads no file.

#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/File.h>

namespace {

namespace fe = ::foundation::effects;

// The context of the foreground record: the foreground capability and an
// empty row.
using RecordCtx = fe::ExecCtx<fe::ctx_cap::Fg, fe::Row<>>;

// The tag Block comes from the context of the test, so the one refusal is the
// refusal of the tag IO.
[[nodiscard]] bool record_one_op(RecordCtx const& ctx) noexcept {
    ::foundation::core::FixedText<64> text{};
    return ::foundation::os::read_file(fe::extract_bare_from_ctx<fe::Effect::IO>(ctx), fe::testing::test().block,
                                       "/proc/self/status", text)
        .is_ok();
}

}  // namespace

int main() {
    RecordCtx const ctx{fe::testing::foreground()};
    return static_cast<int>(record_one_op(ctx));
}
