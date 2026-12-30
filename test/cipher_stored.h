#pragma once

// The result of a store of an object (crucible/cipher/StoredObject.h), for a test.

#include <crucible/Types.h>
#include <crucible/cipher/StoreError.h>
#include <crucible/cipher/StoredObject.h>

namespace crucible::test {

// The hash of the stored object, or the none hash when the store failed.
[[nodiscard]] inline ContentHash hash_of_stored(StoreResult const& stored) {
    return stored.match([](StoredObject const& object) noexcept { return object.hash(); },
                        [](StoreError const&) noexcept { return ContentHash{}; });
}

// True when the store failed with error.
[[nodiscard]] inline bool is_store_error(StoreResult const& stored, StoreError error) {
    return stored.is_err_and([error](StoreError const& given) noexcept { return given == error; });
}

}  // namespace crucible::test
