// A callee takes a writer and a reader of two objects, and it reads a View of the
// second one after it gives the first one new storage.
//
// Violation: the caller gives both objects from one Ref parameter, so the callee reads
// the storage that it ended.
//
// Expected diagnostic: the borrow check names the borrow in the argument and the call.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
using Items = ::foundation::core::HeapArray<int>;
struct ItemsBrand final {};
using ItemsRef = ::foundation::core::Ref<Items, ItemsBrand>;

std::size_t write_then_read(ItemsRef writer, Items const& reader) noexcept {
    ::foundation::core::View<int const> const kept = reader.view();
    *writer = Items{};
    return kept.size();
}

[[maybe_unused]] std::size_t give_one_object_twice(ItemsRef items) noexcept { return write_then_read(items, *items); }
}  // namespace

int main() { return 0; }
