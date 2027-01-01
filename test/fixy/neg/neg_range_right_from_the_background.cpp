// mint_range_right refuses the context of a background thread, which does not own
// Test.  Only a test takes a snapshot, so only a test gets the right to one.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>

#include <cstddef>

struct alignas(65536) Pages final {
    ::fixy::FixedArray<std::byte, 65536> bytes{};
};
constinit Pages pages{};

namespace {

[[maybe_unused]] void attempt(fixy::BgLoadCtx const& ctx) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_range_right<^^pages>(ctx);
}

}  // namespace

int main() { return 0; }
