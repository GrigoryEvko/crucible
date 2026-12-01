// The op of a pointwise walk is a linear value.  The walk calls the op for
// each index and ends it, and a call is no consume, so the linear value would
// end with no consume.  The walk refuses such an op with the reason of
// LinearBody of foundation/core/DoorGates.h.

#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Pointwise.h>

#include <cstddef>
#include <utility>

namespace {

struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearCopy final {
    constexpr LinearCopy() noexcept = default;
    constexpr LinearCopy(LinearCopy&&) noexcept = default;
    constexpr LinearCopy& operator=(LinearCopy&& other) noexcept {
        static_cast<void>(other);
        return *this;
    }
    LinearCopy(LinearCopy const&) = delete("a linear op of the fixture does not copy");
    LinearCopy& operator=(LinearCopy const&) = delete("a linear op of the fixture does not copy");
    ~LinearCopy() = default;

    constexpr float operator()(float value) const noexcept { return value; }
};

}  // namespace

int main() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<float, 4>);
    ::foundation::core::FixedArray<float, 4> const source{1.0f, 2.0f, 3.0f, 4.0f};
    ::foundation::core::FixedArray<std::size_t, 1> const sizes{4};
    ::foundation::core::FixedArray<std::size_t, 1> const strides{1};
    auto const input =
        ::foundation::core::mint_strided_view(source.view(), sizes.view(), strides.view(), 0).expect("it fits");
    // The body states its result type, so the door reads no body to deduce
    // it, and the one refusal is the refusal of the walk.
    bool const is_written = values.with_mut([&](auto run) noexcept -> bool {
        auto out = ::foundation::core::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                       .expect("a dense row");
        return ::foundation::core::write_pointwise(out, LinearCopy{}, input).is_ok();
    });
    return is_written ? 0 : 1;
}
