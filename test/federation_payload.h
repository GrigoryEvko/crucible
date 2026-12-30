#pragma once

// The payload of a decoded federation entry (crucible/cipher/FederationProtocol.h), for a
// test that wrote the entry and compares its bytes.

#include <crucible/cipher/FederationProtocol.h>
#include <fixy/Core.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>

#include <cstddef>

namespace crucible::test {

// The validator that admits each payload.  The test compares the bytes itself.
struct EachFederationPayload final {
    using earned_tag = ::fixy::tags::source::Sanitized;

    [[nodiscard]] static constexpr ::fixy::View<std::byte const> check(::fixy::View<std::byte const> payload) noexcept {
        return payload;
    }
};

// The payload of view, which borrows the buffer of the entry.
[[nodiscard]] inline ::fixy::View<std::byte const>
payload_of(cipher::federation::FederationEntryView const& view) noexcept {
    return ::fixy::validate<EachFederationPayload>(view.unproven_payload()).value();
}

}  // namespace crucible::test
