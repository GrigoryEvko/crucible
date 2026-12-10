// A LibraryFunction has the one form Return(Arguments...) noexcept, because a
// call of a function of a library must not throw through the base.  The gate
// of find_function asks for that form (NoexceptFunction), so a signature with
// no noexcept gives the reason of the gate and not an incomplete type.

#include <fixy/os/Loader.h>

#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

namespace fe = ::foundation::effects;

namespace {

using IoBlockCtx = fe::ExecCtx<fe::Test, fe::Row<fe::Effect::Test, fe::Effect::IO, fe::Effect::Block>>;

struct FindsThrowingFunction final {
    IoBlockCtx context;

    template <class Brand>
    int operator()(::fixy::os::Library<Brand> const& library) const noexcept {
        ::fixy::os::LoaderDiagnostic diagnostic{};
        auto const found =
            ::fixy::os::find_function<int()>(context, library, "getpid", ::foundation::core::to(diagnostic));
        return found.is_ok() ? 1 : 0;
    }
};

[[maybe_unused]] int finds(IoBlockCtx const& ctx, ::fixy::os::LoaderDiagnostic& diagnostic) {
    return ::fixy::os::with_library(ctx, "libc.so.6", ::foundation::core::to(diagnostic), FindsThrowingFunction{ctx})
        .expect("the test loads the C library");
}

}  // namespace
