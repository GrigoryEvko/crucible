#pragma once

// SipHash-2-4 as a message authentication code over a classified key.
// foundation/core/SipHash.h holds the hash over a raw key, the types of its
// key and its tag, and their byte order.
//
// The key is a classified value.  It stays in a fixy::Secret, and each
// operation takes the key and gives it back beside its result.  The key is
// read only inside derive(), by reference to const, for the duration of one
// hash, and the hash is the derived Secret.
//
// A tag leaves classification through HashForCompare: a tag is a hash of
// the message under the key, and it does not release the key.  verify()
// compares the tag it computes with ct::eq, which reads every byte of
// the two tags.  A refusal then takes the same time wherever the first
// wrong byte is.

#include <foundation/core/ConstantTime.h>
#include <fixy/Secret.h>
#include <fixy/Tags.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/SipHash.h>

#include <cstddef>
#include <utility>

namespace fixy::siphash {

// Computes the tag of the message and gives the key back beside it.
[[nodiscard]] constexpr ::foundation::core::Record<Secret<::foundation::core::SipKeyBytes>, ::foundation::core::SipTag>
sign(Secret<::foundation::core::SipKeyBytes>&& key, ::foundation::core::View<std::byte const> message) noexcept {
    Secret<::foundation::core::SipTag> tag = key.derive([message](::foundation::core::SipKeyBytes const& raw) noexcept {
        return ::foundation::core::sip_hash(raw, message);
    });
    return {std::move(key), std::move(tag).declassify<tags::secret_policy::HashForCompare>()};
}

// Gives the key back beside the answer to one question: does the tag
// authenticate the message under this key?
[[nodiscard]] constexpr ::foundation::core::Record<Secret<::foundation::core::SipKeyBytes>, bool>
verify(Secret<::foundation::core::SipKeyBytes>&& key, ::foundation::core::View<std::byte const> message,
       ::foundation::core::SipTag const& tag) noexcept {
    Secret<bool> matches = key.derive([message, &tag](::foundation::core::SipKeyBytes const& raw) noexcept {
        ::foundation::core::SipTag const computed = ::foundation::core::sip_hash(raw, message);
        return ::foundation::core::ct::eq(computed.view(), tag.view());
    });
    return {std::move(key), std::move(matches).declassify<tags::secret_policy::HashForCompare>()};
}

}  // namespace fixy::siphash
