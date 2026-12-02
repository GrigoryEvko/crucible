// The kind moved-use of the rule view-escape reads each call that takes an
// object by a reference that writes it.  This unit gives one object to 2560
// calls of distinct template instances in one body, as the registration block
// of the vessel gives its library to the kernel of each operator.  The unit
// compiles with the plugin in each build, and the program does each call.  The
// test plugin_moved_use_growth parses the same shape at two sizes, and it
// fails when the walk of the kind grows faster than the calls.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// A registry whose move is no copy, so each call that takes it by a reference
// is an event of the walk of the kind moved-use.
struct Registry {
    int count = 0;

    Registry() noexcept = default;
    Registry(Registry&& other) noexcept : count{other.count} { other.count = 0; }
    Registry& operator=(Registry&& other) noexcept {
        count = other.count;
        other.count = 0;
        return *this;
    }
    Registry(Registry const&) = delete("the registry of the test has one identity");
    Registry& operator=(Registry const&) = delete("the registry of the test has one identity");
    ~Registry() = default;
};

// One registration: each index makes a distinct function.
template <int Index>
[[gnu::noinline]] void register_one(Registry& registry) noexcept {
    registry.count += Index >= 0 ? 1 : 0;
}

#define USE_CALL(base) register_one<(base)>(registry);
#define USE_CALLS_4(base) USE_CALL(base) USE_CALL((base) + 1) USE_CALL((base) + 2) USE_CALL((base) + 3)
#define USE_CALLS_16(base) USE_CALLS_4(base) USE_CALLS_4((base) + 4) USE_CALLS_4((base) + 8) USE_CALLS_4((base) + 12)
#define USE_CALLS_64(base) \
    USE_CALLS_16(base) USE_CALLS_16((base) + 16) USE_CALLS_16((base) + 32) USE_CALLS_16((base) + 48)
#define USE_CALLS_256(base) \
    USE_CALLS_64(base) USE_CALLS_64((base) + 64) USE_CALLS_64((base) + 128) USE_CALLS_64((base) + 192)

// The 2560 registrations, in one body.
void register_each(Registry& registry) noexcept {
    USE_CALLS_256(0)
    USE_CALLS_256(256)
    USE_CALLS_256(512)
    USE_CALLS_256(768)
    USE_CALLS_256(1024)
    USE_CALLS_256(1280)
    USE_CALLS_256(1536)
    USE_CALLS_256(1792)
    USE_CALLS_256(2048)
    USE_CALLS_256(2304)
}

#undef USE_CALLS_256
#undef USE_CALLS_64
#undef USE_CALLS_16
#undef USE_CALLS_4
#undef USE_CALL

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    Registry registry{};
    register_each(registry);
    CRUCIBLE_TEST_ASSERT(test, registry.count == 2560 && "each registration ran one time");
    ::fixy::check::pass(test, "test_moved_use_many_calls: 2560 registrations through one reference\n");
    return 0;
}
