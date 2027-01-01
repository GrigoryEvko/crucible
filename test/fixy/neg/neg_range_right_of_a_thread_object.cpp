// mint_range_right refuses an object of thread storage.  The object ends with its
// thread, and a later rewind would write what lies there then.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct alignas(65536) Pages final {
    ::fixy::FixedArray<std::byte, 65536> bytes{};
};
constinit thread_local Pages pages_of_thread{};

int main() {
    constexpr ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::foundation::linear::drop(::fixy::snapshot::mint_range_right<^^pages_of_thread>(ctx));
    return 0;
}
