#pragma once

// Classified values on a session channel.
//
// A value that goes onto a channel leaves the endpoint that holds it.
// For a classified value that is a declassification, and a
// declassification needs a named policy.  For a value whose comparison
// must take constant time, the channel must carry it in a form that
// offers no comparison except the constant-time one.  This header gives
// the two carriers, and the payload walk of
// fixy/session/Classification.h refuses each value that travels without
// its carrier:
//
//   DeclassifyOnSend<T, Policy>   a fixy::Secret<T> that leaves
//                                 classification under Policy, at the
//                                 transport, and nowhere else
//   CTPayload<T>                  a value marked constant_time_value,
//                                 with no == and no element access
//
// A type is marked on its own declaration, with an annotation:
//
//   struct [[=fixy::session::constant_time_value{}]] AuthTag {
//       std::byte bytes[16];
//   };
//
// The mark is on the declaration, so it cannot arrive after the first
// check, and it cannot be separated from the type.  A trait
// specialization or a roster entry could do both.
//
// The policy must be an admitted policy that releases the payload, as
// Secret::declassify requires for the payload.  A policy that only derives
// from the policy base is not admitted, and the LengthOnly policy releases
// a length and not the payload.

#include <foundation/core/ConstantTime.h>
#include <fixy/Secret.h>
#include <fixy/session/Registry.h>
#include <foundation/Linear.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Region.h>
#include <foundation/core/Zeroize.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::session {

// The annotation that marks a constant-time value.
struct constant_time_value {};

namespace detail {
[[nodiscard]] consteval bool carries_constant_time_mark(std::meta::info type) {
    const std::meta::info bare = std::meta::dealias(type);
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return false;
    return !std::meta::annotations_of_with_type(bare, ^^constant_time_value).empty();
}
}  // namespace detail

// True when T is a class whose declaration carries the mark.
template <class T>
concept ConstantTimeValue = detail::carries_constant_time_mark(^^T);

// A classified value that leaves classification at the transport.  The
// policy is part of the type, so a search for the carrier finds every
// point where a value leaves classification on a channel, and the policy
// says why.  The framework never calls declassify_for_wire.  The
// transport calls it, at one named site.
template <class T, PayloadDeclassification Policy>
class [[nodiscard]] DeclassifyOnSend {
public:
    using value_type = T;
    using policy_type = Policy;

    constexpr explicit DeclassifyOnSend(Secret<T> secret) noexcept(std::is_nothrow_move_constructible_v<Secret<T>>)
        : secret_{std::move(secret)} {}

    DeclassifyOnSend(const DeclassifyOnSend&) =
        delete("DeclassifyOnSend holds a classified value. A copy is a second copy of the secret");
    DeclassifyOnSend& operator=(const DeclassifyOnSend&) =
        delete("DeclassifyOnSend holds a classified value. A copy is a second copy of the secret");
    constexpr DeclassifyOnSend(DeclassifyOnSend&&) noexcept(std::is_nothrow_move_constructible_v<Secret<T>>) = default;
    constexpr DeclassifyOnSend&
    operator=(DeclassifyOnSend&&) noexcept(std::is_nothrow_move_assignable_v<Secret<T>>) = default;
    ~DeclassifyOnSend() = default;

    [[nodiscard]] constexpr T declassify_for_wire() && noexcept(std::is_nothrow_move_constructible_v<T>) {
        return std::move(secret_).template declassify<Policy>();
    }

private:
    Secret<T> secret_;
};

template <class T>
    requires(ConstantTimeValue<T> && std::is_trivially_copyable_v<T>)
class CTPayload;

template <class T>
[[nodiscard]] bool eq(const CTPayload<T>& lhs, const CTPayload<T>& rhs) noexcept;

// A constant-time value on a channel.  There is no == and no element
// access: an element read invites a branch on the content, which the
// carrier exists to prevent.  The only comparison is eq below, whose
// time depends only on the size of T, and the bytes of the value are
// private to it.  A constant-time value is a key or a tag, so the carrier
// zeroizes it as Secret does: a move zeroizes the source, and the end
// zeroizes the value.  A self-move keeps the value.
template <class T>
    requires(ConstantTimeValue<T> && std::is_trivially_copyable_v<T>)
class [[nodiscard]] CTPayload {
public:
    using value_type = T;

    // The value is built in its place in the carrier, from the prvalue of a
    // call with no argument that does not throw, as the door of a call of
    // Secret builds its payload.  So no parameter holds a copy of the value
    // that nothing clears.
    template <class Make>
        requires ::foundation::linear::LentNothrowCall<Make&&>
              && std::same_as<::foundation::linear::lent_result_t<Make&&>, T>
              && ::foundation::linear::HoldsNoLinearValue<Make>
    constexpr explicit CTPayload(Make&& make) noexcept
        : value_(::foundation::linear::call_lent(static_cast<Make&&>(make))) {}

    // A call that holds a linear value by value would end that value in
    // this constructor with no consume.  The deleted twin gives the reason
    // (LinearBody of foundation/core/DoorGates.h).  The parse kit reads no
    // macro in the reason of a deleted constructor, so the reason is the
    // text of CRUCIBLE_LINEAR_BODY_REFUSAL.  The twin tests no lent call, as
    // the twin of call_lent does.  The constructor takes no tag, so the twin
    // keeps the shape of a call with no argument (OnceClosure of
    // foundation/Linear.h), and no other construction binds to it.
    template <class Make>
        requires ::foundation::linear::OnceClosure<std::remove_cvref_t<Make>> && ::foundation::core::LinearBody<Make>
    explicit CTPayload(Make&& make) =
        delete("the body holds a linear value by value, and the door calls it with no consume: keep the linear value "
               "a local of the caller, and let the body capture it by const reference or take it as a parameter.  A "
               "capture by a reference that is not const holds the value too, because the body can consume it "
               "through the capture: consume it in the caller after the door, by the result of the body");

    // A value by copy leaves a copy of a key or a tag in a parameter that
    // nothing clears.  The deleted form gives the reason.
    CTPayload(T const&) = delete(
        "build the value of a CTPayload in its place from a call, as CTPayload<T>{[]() noexcept { return "
        "value; }}: a value by copy leaves a copy of a key or a tag that nothing clears");

    CTPayload(const CTPayload&) = delete("CTPayload holds a constant-time value. A copy is a second copy of it");
    CTPayload&
    operator=(const CTPayload&) = delete("CTPayload holds a constant-time value. A copy is a second copy of it");
    constexpr CTPayload(CTPayload&& other) noexcept : value_{other.value_} {
        ::foundation::core::zeroize_bytes(other.value_);
    }
    constexpr CTPayload& operator=(CTPayload&& other) noexcept
        requires std::is_copy_assignable_v<T>
    {
        if (this != &other) {
            value_ = other.value_;
            ::foundation::core::zeroize_bytes(other.value_);
        }
        return *this;
    }
    constexpr ~CTPayload() { ::foundation::core::zeroize_bytes(value_); }

    bool operator==(const CTPayload&) const =
        delete("a CTPayload compares only through fixy::session::eq, whose time does not depend on the content");

    // The value leaves the carrier under an admitted policy that releases
    // the payload, at a named site.
    template <PayloadDeclassification Policy>
    [[nodiscard]] constexpr T declassify_ct() && noexcept {
        return value_;
    }

private:
    // The object representation, for the constant-time comparison of eq.
    // It is private, so no caller copies the bytes of the value past its
    // zeroize, and no comparison that exits early reads them.  Each byte of
    // T is a value byte (ByteImageable), so no padding byte reaches the
    // comparison.  The View borrows the carrier.
    [[nodiscard]] ::foundation::core::View<std::byte const, sizeof(T)> bytes() const& noexcept {
        return ::foundation::core::bytes(value_);
    }

    template <class U>
    friend bool eq(const CTPayload<U>& lhs, const CTPayload<U>& rhs) noexcept;

    T value_;
};

// Equality whose time depends only on the size of T.
template <class T>
[[nodiscard]] bool eq(const CTPayload<T>& lhs, const CTPayload<T>& rhs) noexcept {
    return ::foundation::core::ct::eq(lhs.bytes(), rhs.bytes());
}

// The payload rules of the two carriers (fixy/session/Registry.h).  The
// payload walk of fixy/session/Classification.h reads the value of a
// DeclassifyOnSend for its tokens, and not the Secret that it holds.  The
// value of a CTPayload is the one place where a constant-time value can
// travel.  The row of each carrier is the row of its value.
namespace combinators::classified {

inline constexpr ::fixy::session::transition::payload_rule declassify_on_send{
    .shape = ^^DeclassifyOnSend,
    .role = ::fixy::session::transition::payload_role::declassified,
    .value_argument = 0,
    .row_arguments = std::uint64_t{1}};

inline constexpr ::fixy::session::transition::payload_rule constant_time_payload{
    .shape = ^^CTPayload,
    .role = ::fixy::session::transition::payload_role::constant_time,
    .value_argument = 0,
    .row_arguments = std::uint64_t{1}};

inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 2};

}  // namespace combinators::classified

}  // namespace fixy::session
