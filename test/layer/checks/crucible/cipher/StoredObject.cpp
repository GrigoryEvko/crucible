// The compile-time checks of crucible/cipher/StoredObject.h.

#include <crucible/cipher/StoredObject.h>

#include <fixy/Core.h>
#include <fixy/Protocol.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

// Only the store makes an object, so no caller states that a store holds a hash.
static_assert(!std::is_default_constructible_v<StoredObject>);
static_assert(!std::is_constructible_v<StoredObject, ContentHash>);
static_assert(!std::is_constructible_v<StoredObject, ContentHash, StoreOpenId>);

// No bytes become an object, and the two words that it holds are such bytes.  decode and
// bit_cast of the base ask for DecodableFrom, decode of an image asks for Decodable, and
// std::bit_cast asks for a trivially copyable class.  The hash alone decodes from a word.
static_assert(sizeof(StoredObject) == sizeof(::fixy::FixedArray<std::uint64_t, 2>));
static_assert(!::fixy::DecodableFrom<StoredObject, ::fixy::FixedArray<std::uint64_t, 2>>);
static_assert(!::fixy::Decodable<StoredObject>);
static_assert(!std::is_trivially_copyable_v<StoredObject>);
static_assert(::fixy::DecodableFrom<ContentHash, std::uint64_t>);

}  // namespace crucible
