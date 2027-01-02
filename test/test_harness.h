#pragma once

// The ops of a test: the sealed copies of an entry and of its records that a
// test built field by field, with the trust tag that record_op and
// dispatch_op take.  This header names no Vigil.  The helpers that drive a
// Vigil are in vigil_harness.h.

#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Tags.h>
#include <foundation/Platform.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace crucible::test {

// Certifies an Entry a test built field by field, so it can reach
// record_op and dispatch_op, which take the second trust tag.
//
// The entry passes the run-time door of the trust ladder, as an entry from
// outside the process does (validate_entry of crucible/ValidatedOp.h).  An
// entry that the ladder refuses is a broken fixture, and the process ends.
// So no test gives the Vigil an entry that no check admitted.
//
// A test that wants the adapter's checks exercised should call the
// adapter. This is for the tests that drive the Vigil directly.
[[nodiscard]] inline TraceRing::ValidatedEntry certify_synthetic_entry(TraceRing::SealedEntry const& entry
                                                                       CRUCIBLE_LIFETIMEBOUND) noexcept {
    return validate_entry(mint_ffi_entry(entry)).expect("the entry of a test passes the trust ladder");
}
TraceRing::ValidatedEntry certify_synthetic_entry(TraceRing::SealedEntry const&&) =
    delete("the tag names the sealed entry, and a temporary sealed entry ends before the tag");

// A sealed copy of an entry that a test built field by field
// (TraceRing::SealedEntry).  The result is built in the object that the
// call initializes, so a test names it: auto const sealed = seal_entry(entry).
[[nodiscard]] inline TraceRing::SealedEntry seal_entry(TraceRing::Entry const& entry) noexcept {
    return TraceRing::SealedEntry{::fixy::build_sealed, [&entry]() noexcept { return entry; }};
}

// The first count records of an array of a test: the records of one op.
template <auto N>
[[nodiscard]] ::fixy::View<const TensorMeta>
records_of(::fixy::FixedArray<TensorMeta, N> const& metas CRUCIBLE_LIFETIMEBOUND, uint32_t count) noexcept {
    return ::fixy::View<const TensorMeta>{metas.view()}.window(0, count).expect(
        "the count of the records fits the array of the test");
}
template <auto N>
::fixy::View<const TensorMeta> records_of(::fixy::FixedArray<TensorMeta, N> const&&, uint32_t) =
    delete("the result points into the array, and a temporary array ends before the result");

// A copy of the first count records of an array of a test, as the list that
// a test seals (SealedRecords of crucible/ValidatedOp.h).  The process ends
// when the count does not fit the list, as for each other broken fixture.  The
// list has room for Most records.  O(Most), because a list starts with a value
// in each place.
template <auto N, std::size_t Most = N>
[[nodiscard]] ::fixy::FixedList<TensorMeta, Most> record_list_of(::fixy::FixedArray<TensorMeta, N> const& metas,
                                                                 uint32_t count) noexcept {
    ::fixy::FixedList<TensorMeta, Most> list{};
    for (TensorMeta const& meta : records_of(metas, count))
        (void)list.append(meta).expect("the count of the records fits the list");
    return list;
}

// Certifies an Entry that a test built, and pairs it with its sealed
// records, so it can reach record_op and dispatch_op.  The process ends when
// the count of the records disagrees with the entry, as for each other
// broken fixture.  The op holds a Ref of the sealed entry and a View of the
// list, so it must not outlive either of them.
template <std::size_t N>
[[nodiscard]] ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const& entry CRUCIBLE_LIFETIMEBOUND,
                                               SealedRecords<N> const& records CRUCIBLE_LIFETIMEBOUND) noexcept {
    return mint_validated_op(certify_synthetic_entry(entry), records)
        .expect("the count of the records of a test agrees with its entry");
}
template <std::size_t N>
ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const&&, SealedRecords<N> const&) =
    delete("the op keeps a Ref of the sealed entry, and a temporary sealed entry ends before the op");
template <std::size_t N>
ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const&, SealedRecords<N> const&&) =
    delete("the op keeps a View of the sealed list, and a temporary list ends before the op");

// The same for an entry with no records.
[[nodiscard]] inline ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const& entry
                                                      CRUCIBLE_LIFETIMEBOUND) noexcept {
    return mint_validated_op(certify_synthetic_entry(entry))
        .expect("the entry of a test with no records counts no tensor");
}
ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const&&) =
    delete("the op keeps a Ref of the sealed entry, and a temporary sealed entry ends before the op");

// The room of the smallest list of an op, and the factor to the next larger one.  A list with room for 128 records takes
// about 20 KiB, a sanitizer tells each byte of it, and most ops have few records.
inline constexpr std::size_t kFewRecords = 8;
inline constexpr std::size_t kRoomStep = 4;

// Runs body with the op of a sealed entry and of the first count records of an array, in the smallest list from Room on
// that holds them.
template <std::size_t Room, auto N, class Body>
decltype(auto) with_records_in_room(TraceRing::SealedEntry const& sealed,
                                    ::fixy::FixedArray<TensorMeta, N> const& metas, uint32_t count, Body&& body) {
    if constexpr (Room < N) {
        if (count > Room)
            return with_records_in_room<Room * kRoomStep>(sealed, metas, count, static_cast<Body&&>(body));
    }
    constexpr std::size_t kRoom = ::fixy::min(Room, std::size_t{N});
    // The list is built in its place, because a copy of it costs as much as the list.
    SealedRecords<kRoom> const records{::fixy::build_sealed,
                                       [&metas, count]() noexcept { return record_list_of<N, kRoom>(metas, count); }};
    return static_cast<Body&&>(body)(certify_synthetic_op(sealed, records));
}

// Runs body with the op of an entry that a test built and of the first count
// records of an array of the test, and gives the result of body.  The entry
// and the records are sealed copies that live in the call, so a later write
// to the entry or to the array changes no op, and the result of body holds no
// borrow of the op.  Few records get a small list.  The cost is the one of the
// list and of body.
template <auto N, class Body>
    requires std::is_invocable_v<Body&&, ValidatedOp const&>
          && ::foundation::core::HoldsNoBorrow<std::invoke_result_t<Body&&, ValidatedOp const&>>
decltype(auto) with_synthetic_op(const TraceRing::Entry& entry, ::fixy::FixedArray<TensorMeta, N> const& metas,
                                 uint32_t count, Body&& body) {
    auto const sealed = seal_entry(entry);
    return with_records_in_room<kFewRecords>(sealed, metas, count, static_cast<Body&&>(body));
}

}  // namespace crucible::test
