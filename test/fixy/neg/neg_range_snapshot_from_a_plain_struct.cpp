// mint_range_snapshot refuses a value that is no context, so no caller takes a
// snapshot with a token of its own.

#include <fixy/os/RangeSnapshot.h>

#include <utility>

namespace {

struct Token {};

[[maybe_unused]] void attempt(Token const& token, fixy::snapshot::RangeRight right) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_range_snapshot(token, std::move(right));
}

}  // namespace

int main() { return 0; }
