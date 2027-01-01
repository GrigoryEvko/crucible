// mint_range_right refuses a const object, because a rewind writes the bytes of
// its range.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct alignas(65536) Pages final {
    ::fixy::FixedArray<std::byte, 65536> bytes{};
};
constinit Pages const pages{};

int main() {
    constexpr ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::foundation::linear::drop(::fixy::snapshot::mint_range_right<^^pages>(ctx));
    return 0;
}
