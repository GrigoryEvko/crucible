// mint_range_right refuses a constexpr object.  The compiler puts the value into the
// code that reads it, so no rewind could change what the code sees.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct alignas(65536) Pages final {
    ::fixy::FixedArray<std::byte, 65536> bytes{};
};
constexpr Pages kPages{};

int main() {
    constexpr ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::foundation::linear::drop(::fixy::snapshot::mint_range_right<^^kPages>(ctx));
    return 0;
}
