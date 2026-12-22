// mint_range_snapshot refuses a value that is no context, so no caller takes a
// snapshot with a token of its own.

#include <fixy/os/RangeSnapshot.h>

namespace {

struct Token {};

[[maybe_unused]] void attempt(Token const& token, fixy::snapshot::PageRange range) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_range_snapshot(token, range);
}

}  // namespace

int main() { return 0; }
