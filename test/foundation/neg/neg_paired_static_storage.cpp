// Negative-compile test. This file must fail to compile.
//
// A body with no capture reaches each object of static storage, and no gate of a
// door reads that name.  So a pair in static storage could change while a door of it
// runs.  The dependent of this pair holds no borrow, so only its owner refuses it.
//
// Expected diagnostic: an object of static storage reaches an owner of the base.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

namespace {

using Rows = ::foundation::core::HeapArray<int>;

constinit ::foundation::core::Paired<Rows, ::foundation::core::Option<std::size_t>> kept_pair{};

}  // namespace

int main() { return kept_pair.storage().size() == 0 ? 0 : 1; }
