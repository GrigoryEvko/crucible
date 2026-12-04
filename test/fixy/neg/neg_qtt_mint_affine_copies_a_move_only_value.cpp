// An Affine owns its value.  A value that cannot copy, given as an lvalue
// with no std::move, would need a copy of one resource, so the clause of
// mint_affine refuses it at the call.

#include <fixy/Qtt.h>

namespace {

class SoleHandle {
public:
    constexpr SoleHandle() noexcept = default;
    SoleHandle(SoleHandle const&) = delete("a handle has one owner");
    SoleHandle& operator=(SoleHandle const&) = delete("a handle has one owner");
    constexpr SoleHandle(SoleHandle&&) noexcept = default;
    constexpr SoleHandle& operator=(SoleHandle&&) noexcept = default;
    constexpr ~SoleHandle() = default;
};

}  // namespace

int main() {
    SoleHandle handle{};
    static_cast<void>(fixy::mint_affine<SoleHandle>(handle));
    return 0;
}
