// mint_process_range_right refuses a value that is no context, so no caller gets a
// right with a token of its own.

#include <fixy/os/RangeSnapshot.h>

namespace {

struct Token final {};

[[maybe_unused]] void attempt(Token const& token, fixy::snapshot::PageRange range) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_process_range_right(token, range);
}

}  // namespace

int main() { return 0; }
