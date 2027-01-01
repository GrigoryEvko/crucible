// mint_range_right refuses a local object.  The object ends with its block, and a
// later rewind would write what lies there then.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct alignas(65536) Pages final {
    ::fixy::FixedArray<std::byte, 65536> bytes{};
};

int main() {
    constexpr ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    Pages pages{};
    ::foundation::linear::drop(::fixy::snapshot::mint_range_right<^^pages>(ctx));
    return 0;
}
