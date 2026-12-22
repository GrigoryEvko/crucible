// A RangeSnapshot does not copy: a second owner would rewind the range behind
// the first one.

#include <fixy/os/RangeSnapshot.h>

namespace {

[[maybe_unused]] void attempt(fixy::snapshot::RangeSnapshot const& first) {
    [[maybe_unused]] fixy::snapshot::RangeSnapshot second = first;
}

}  // namespace

int main() { return 0; }
