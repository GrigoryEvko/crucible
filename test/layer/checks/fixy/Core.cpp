// The compile-time checks of fixy/Core.h.

#include <fixy/Core.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::detail::core_checks {

// Each fixy name is the foundation entity, not a second type.
static_assert(std::is_same_v<::fixy::Option<int>, ::foundation::core::Option<int>>);
static_assert(std::is_same_v<::fixy::NoValue, ::foundation::core::NoValue>);
static_assert(std::is_same_v<::fixy::niche_key<int>, ::foundation::core::niche_key<int>>);
static_assert(std::is_same_v<decltype(::fixy::none), decltype(::foundation::core::none)>);
static_assert(::fixy::Option<int>{::fixy::none}.is_none());
static_assert(std::is_same_v<decltype(::fixy::some(7)), ::foundation::core::Option<int>>);
static_assert(::fixy::some(7).is_some());
static_assert(std::is_same_v<::fixy::OneOf<int, long>, ::foundation::core::OneOf<int, long>>);
static_assert(::fixy::OneOf<int, long>{7L}.is<long>());
static_assert(std::is_same_v<::fixy::Record<int, long>, ::foundation::core::Record<int, long>>);
static_assert(std::is_same_v<::fixy::Pack<int, long>, ::foundation::reflect::Pack<int, long>>);
static_assert(::fixy::pack_size_v<::fixy::Pack<int, long>> == 2);
static_assert(std::is_same_v<::fixy::pack_at_t<1, ::fixy::Pack<int, long>>, long>);
static_assert(::fixy::pack_contains_v<long, ::fixy::Pack<int, long>>);
static_assert(::fixy::pack_index_of_v<long, ::fixy::Pack<int, long>> == 1);
static_assert(std::is_same_v<::fixy::pack_concat_t<::fixy::Pack<int>, ::fixy::Pack<long>>, ::fixy::Pack<int, long>>);
static_assert(std::is_same_v<::fixy::pack_apply_t<::fixy::Record, ::fixy::Pack<int, long>>, ::fixy::Record<int, long>>);
static_assert(::fixy::pack_unique_v<::fixy::Pack<int, long>>);
static_assert(std::is_same_v<::fixy::Box<int>, ::foundation::core::Box<int>>);
// A state with the marker and the two functions of the owner core.
struct CoreCheckOwnerState {
    using owner_state_mark = ::fixy::OwnerStateMark;

    [[nodiscard]] static constexpr CoreCheckOwnerState emptied(CoreCheckOwnerState const& /*state*/) noexcept {
        return CoreCheckOwnerState{};
    }
    static constexpr void release(CoreCheckOwnerState const& /*state*/) noexcept {}
};
static_assert(::fixy::OwnerState<CoreCheckOwnerState>);
static_assert(std::is_same_v<::fixy::OwnerCore<CoreCheckOwnerState, ::fixy::Box<int>>,
                             ::foundation::core::OwnerCore<CoreCheckOwnerState, ::foundation::core::Box<int>>>);
struct CoreCheckBrand {};
// An object for the unevaluated operands below, with no definition.
extern int core_number;
static_assert(std::is_same_v<::fixy::Ref<int, CoreCheckBrand>, ::foundation::core::Ref<int, CoreCheckBrand>>);
static_assert(std::is_same_v<::fixy::Address, ::foundation::core::Address>);
static_assert(std::is_same_v<decltype(::fixy::address_of(::fixy::to(core_number))), ::fixy::Address>);
static_assert(std::is_same_v<::fixy::AddressKey, ::foundation::core::AddressKey>);
static_assert(::fixy::AddressKeyTarget<int>);
static_assert(std::is_same_v<decltype(::fixy::mint_address_key(std::declval<int const*>())), ::fixy::AddressKey>);
static_assert(std::is_same_v<decltype(::fixy::same_object(::fixy::to(core_number), ::fixy::to(core_number))), bool>);
static_assert(std::is_same_v<::fixy::DataAddress<std::byte>, ::foundation::core::DataAddress<std::byte>>);
static_assert(std::is_same_v<::fixy::RunAddress, ::foundation::core::RunAddress>);
static_assert(::fixy::DeviceIdentity<std::byte>);
static_assert(std::is_same_v<decltype(::fixy::mint_foreign_run_address(static_cast<void*>(nullptr))),
                             ::fixy::Option<::fixy::RunAddress>>);
static_assert(::fixy::mint_run_address(::fixy::View<unsigned char>{}, 0).is_none());
static_assert(std::is_same_v<::fixy::Atomic<int>, ::foundation::core::Atomic<int>>);
static_assert(std::is_same_v<::fixy::CacheLine<int>, ::foundation::core::CacheLine<int>>);
static_assert(std::is_same_v<::fixy::CasRefusal<int>, ::foundation::core::CasRefusal<int>>);
static_assert(std::is_same_v<::fixy::Result<::fixy::Unit, ::fixy::LengthMismatch>,
                             ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::LengthMismatch>>);
static_assert(std::is_same_v<decltype(::fixy::err(::fixy::LengthMismatch{})), ::fixy::Err<::fixy::LengthMismatch>>);
// fixy::Walk and fixy::ElementCount are the walk and the count of the Region
// family.  Each zip gives a fresh brand, so the check counts the pairs of
// one call.
static_assert(std::is_same_v<::fixy::ElementCount, ::foundation::core::ElementCount>);
[[nodiscard]] consteval std::size_t fixy_zip_pairs() noexcept {
    ::foundation::core::FixedArray<int, 3> const left{1, 2, 3};
    ::foundation::core::FixedArray<int, 3> const right{4, 5, 6};
    return left.view().walk().zip(right.view().walk()).limit(::fixy::ElementCount{2}).size();
}
static_assert(fixy_zip_pairs() == 2);
// fixy::ByteCount is the count of bytes of the base: a Quantity of bytes in
// std::size_t, with no conversion from a number.
static_assert(std::is_same_v<::fixy::ByteCount, ::foundation::core::ByteCount>);
static_assert(std::is_same_v<::fixy::ByteCount, ::fixy::Quantity<::fixy::unit::Byte, std::size_t>>);
static_assert(!std::is_convertible_v<std::size_t, ::fixy::ByteCount>);
static_assert(std::is_same_v<::fixy::Tally, ::foundation::core::Tally>);
static_assert(::fixy::AtomicValue<int> && ::fixy::AtomicCount<int> && ::fixy::AtomicBits<unsigned>);
static_assert(!::fixy::AtomicValue<float> && !::fixy::AtomicCount<bool> && !::fixy::AtomicBits<int>);
static_assert(std::is_same_v<::fixy::atomic_word_key<int>, ::foundation::core::atomic_word_key<int>>);
static_assert(!::fixy::AtomicWordProtocol<int> && !::foundation::core::AtomicWordProtocol<int>);
struct CoreCheckRole {};
static_assert(std::is_same_v<::fixy::BoxWord<int, CoreCheckRole>, ::foundation::core::BoxWord<int, CoreCheckRole>>);
static_assert(std::is_same_v<::fixy::box_word_key<CoreCheckRole>, ::foundation::core::box_word_key<CoreCheckRole>>);
// A fresh brand stays in the scope that made it, so the alias of the writer
// is in the body of a function.
[[nodiscard]] consteval bool sole_writer_names_are_one_entity() noexcept {
    using CoreCheckWriter = decltype(::fixy::mint_sole_writer<CoreCheckRole>());
    static_assert(
        std::is_same_v<CoreCheckWriter, ::foundation::core::SoleWriter<CoreCheckRole, CoreCheckWriter::brand_type>>);
    static_assert(std::is_same_v<::fixy::SoleWriter<CoreCheckRole, CoreCheckWriter::brand_type>, CoreCheckWriter>);
    static_assert(
        std::is_same_v<::fixy::Atomic<int, CoreCheckWriter>, ::foundation::core::Atomic<int, CoreCheckWriter>>);
    return true;
}
static_assert(sole_writer_names_are_one_entity());
static_assert(std::is_same_v<::fixy::View<int, 4>, ::foundation::core::View<int, 4>>);
// The brand of a chunk range of the check.
struct CoreCheckChunksBrand final {};
static_assert(std::is_same_v<::fixy::ViewMutChunks<int, CoreCheckChunksBrand>,
                             ::foundation::core::ViewMutChunks<int, CoreCheckChunksBrand>>);
static_assert(std::is_same_v<::fixy::RunSet<std::uint16_t, ::fixy::RunOf<int, 0>>,
                             ::foundation::core::RunSet<std::uint16_t, ::foundation::core::RunOf<int, 0>>>);
// The brand of an arena of the check.
struct CoreCheckArena final {};
static_assert(
    std::is_same_v<::fixy::ArenaRunSet<std::uint16_t, CoreCheckArena, ::fixy::RunOf<int, 0>>,
                   ::foundation::core::ArenaRunSet<std::uint16_t, CoreCheckArena, ::foundation::core::RunOf<int, 0>>>);
static_assert(::fixy::ForeignElement<float> && !::fixy::ForeignElement<bool>);
static_assert(
    std::is_same_v<decltype(::fixy::mint_foreign_view(static_cast<float const*>(nullptr), ::fixy::ElementCount{0})),
                   ::fixy::View<float const>>);
static_assert(
    std::is_same_v<decltype(::fixy::mint_foreign_text(static_cast<char const*>(nullptr), ::fixy::ElementCount{0})),
                   ::fixy::ForeignText>);
static_assert(std::is_same_v<::fixy::ForeignText, ::foundation::core::ForeignText>);
static_assert(
    std::is_same_v<decltype(::fixy::mint_foreign_c_text(static_cast<char const*>(nullptr), ::fixy::ElementCount{0})),
                   ::fixy::ForeignCText>);
static_assert(std::is_same_v<::fixy::ForeignCText, ::foundation::core::ForeignCText>
              && std::is_same_v<::fixy::ForeignCTextRefusal, ::foundation::core::ForeignCTextRefusal>);
static_assert(std::is_same_v<::fixy::GrowText, ::foundation::core::GrowText>);
static_assert(std::is_same_v<decltype(::fixy::mint_grow_text(std::size_t{4})), ::fixy::GrowText>);
static_assert(std::is_same_v<::fixy::HeapText, ::foundation::core::HeapText>);
static_assert(std::is_same_v<decltype(::fixy::freeze(::fixy::mint_grow_text(std::size_t{4}))), ::fixy::HeapText>);
static_assert(std::is_same_v<decltype(::fixy::mint_c_text(::fixy::TextView{})), ::fixy::Option<::fixy::CText>>);
static_assert(::fixy::mint_c_text(::fixy::TextView{}).is_none());
static_assert(::fixy::dynamic_extent == ::foundation::core::dynamic_extent);
static_assert(std::is_same_v<::fixy::Site, ::foundation::core::Site>);
static_assert(std::is_same_v<::fixy::Fmt<>, ::foundation::core::Fmt<>>);
static_assert(noexcept(::fixy::fatal("a text of a report")) && noexcept(::fixy::unreachable()));
static_assert(std::is_same_v<::fixy::ParseError, ::foundation::core::ParseError>);
static_assert(::fixy::parse<int>("-12").is_ok() && ::fixy::parse<unsigned>("-12").is_err());
static_assert(::fixy::ParseError{::fixy::ParseErrorKind::overflow, 3}.position == 3);
// The Scalar family.
static_assert(::fixy::Integer<int> && !::fixy::Integer<bool> && ::fixy::Float<double> && ::fixy::Arithmetic<float>);
static_assert(::fixy::SignedInteger<long> && ::fixy::UnsignedInteger<unsigned char>);
static_assert(::fixy::FitsEachValue<std::uint8_t, int> && !::fixy::FitsEachValue<int, std::uint8_t>);
static_assert(::fixy::max_of<int> == 2147483647 && ::fixy::epsilon_of<double> > 0.0);
static_assert(::fixy::bits_of<std::uint16_t> == 16 && ::fixy::value_bits_of<std::int16_t> == 15);
static_assert(::fixy::min_of<std::int8_t> == -128 && ::fixy::gcd(12, 18) == 6u);
static_assert(std::is_same_v<::fixy::WideProduct<unsigned>, ::foundation::core::WideProduct<unsigned>>);
static_assert(::fixy::widening_mul(std::uint8_t{16}, std::uint8_t{16}).high == 1);
static_assert(::fixy::checked_add(2, 3).is_some() && ::fixy::checked_sub(0u, 1u).is_none());
static_assert(::fixy::checked_mul(1 << 16, 1 << 16).is_none() && ::fixy::checked_div(7, 0).is_none());
static_assert(::fixy::checked_rem(7, 3).is_some() && ::fixy::checked_neg(::fixy::min_of<int>).is_none());
static_assert(::fixy::checked_abs(::fixy::min_of<int>).is_none() && ::fixy::checked_shl(1, 32).is_none());
static_assert(::fixy::checked_shr(8, 3).is_some()
              && ::fixy::wrapping_add(::fixy::max_of<int>, 1) == ::fixy::min_of<int>);
static_assert(::fixy::wrapping_sub(0u, 1u) == ::fixy::max_of<unsigned> && ::fixy::wrapping_mul(1u << 31, 2u) == 0u);
static_assert(::fixy::wrapping_neg(1u) == ::fixy::max_of<unsigned> && ::fixy::wrapping_shl(1u, 33) == 2u);
static_assert(::fixy::wrapping_shr(8u, 35) == 1u
              && ::fixy::saturating_add(::fixy::max_of<int>, 1) == ::fixy::max_of<int>);
static_assert(::fixy::saturating_sub(0u, 1u) == 0u && ::fixy::saturating_mul(1 << 16, 1 << 16) == ::fixy::max_of<int>);
static_assert(::fixy::saturating_div(::fixy::min_of<int>, -1) == ::fixy::max_of<int>);
static_assert(::fixy::min(2, 3) == 2 && ::fixy::max(2, 3) == 3 && ::fixy::clamp(9, ::fixy::bounds<0, 5>()) == 5);
static_assert(std::is_same_v<::fixy::Bounds<int>, ::foundation::core::Bounds<int>>);
static_assert(std::is_lt(::fixy::compare(-1, 1u)) && ::fixy::fits<std::uint8_t>(255)
              && !::fixy::fits<std::uint8_t>(256));
static_assert(::fixy::unsigned_abs(-3) == 3u && ::fixy::abs_diff(2, 7) == 5u);
static_assert(::fixy::narrow<std::uint8_t>(300).is_none() && ::fixy::wrapping_narrow<std::uint8_t>(300) == 44);
static_assert(::fixy::saturating_narrow<std::uint8_t>(300) == 255 && ::fixy::widen<long>(3) == 3);
static_assert(::fixy::widen<float>(::fixy::f16::from_bits(0x3C00)) > 0.5F && ::fixy::StorageFloat<::fixy::bf16>);
static_assert(::fixy::round_saturating<::fixy::fp8_e4m3>(1000.0F).raw() == 0x7E
              && ::fixy::round_nonsaturating<::fixy::fp8_e5m2>(1.0F).raw() == 0x3C);
static_assert(::fixy::div_ceil(7, 2) == 4 && ::fixy::ilog2(8u).is_some() && ::fixy::align_up(5u, 4u).is_some());
static_assert(::fixy::popcount(0xF0u) == 4 && ::fixy::countl_zero(std::uint8_t{1}) == 7 && ::fixy::bit_width(5u) == 3);
static_assert(::fixy::countr_zero(8u) == 3 && ::fixy::countl_one(0xF0000000u) == 4 && ::fixy::countr_one(7u) == 3);
static_assert(::fixy::has_single_bit(64u) && ::fixy::bit_floor(100u) == 64u && ::fixy::bit_ceil(100u).is_some());
static_assert(::fixy::rotl(std::uint8_t{0x81}, 1) == 3 && ::fixy::rotr(std::uint8_t{0x81}, 1) == 0xC0);
static_assert(::fixy::low_mask<std::uint16_t>(4) == 15 && ::fixy::byteswap(std::uint16_t{0x1234}) == 0x3412);
static_assert(::fixy::fp::is_nan(::fixy::quiet_nan_of<double>) && !::fixy::fp::is_inf(1.0f));
static_assert(::fixy::fp::is_finite(0.0));
static_assert(::fixy::fp::is_normal(1.0) && ::fixy::fp::sign_bit(-0.0) && ::fixy::fp::abs(-2.0) > 1.0);
static_assert(::fixy::fp::copy_sign(2.0f, -1.0f) < 0.0f && ::fixy::fp::sqrt(4.0) > 1.0);
static_assert(::fixy::fp::fma(2.0, 3.0, 1.0) > 6.0 && ::fixy::fp::total_key(0.0) == 0x8000000000000000u);
static_assert(std::is_same_v<decltype(::fixy::swap), decltype(::foundation::core::swap)>);
static_assert(::fixy::Exchangeable<int> && !::fixy::Exchangeable<int const>);
static_assert(std::is_same_v<decltype(::fixy::exchange(std::declval<int&>(), 1)), int>);
static_assert(::fixy::bit_cast<std::uint32_t>(1.0f) == 0x3F800000u
              && ::fixy::BitValid<float> && !::fixy::BitValid<bool>);
static_assert(::fixy::DecodableFrom<bool, std::uint8_t> && !::fixy::Enumerated<int>);
static_assert(!::fixy::OpenEnumeration<int> && !::fixy::ClosedEnumeration<int>);
enum class CoreSide : std::uint8_t {
    left,
    right
};
inline constexpr ::fixy::Enumerators<CoreSide, 1> kCoreLeft = ::fixy::enumerators<CoreSide::left>;
static_assert(::fixy::are_disjoint<kCoreLeft, ::fixy::enumerators<CoreSide::right>>());
static_assert(::fixy::match_enum(CoreSide::right, ::fixy::arm<kCoreLeft>([] noexcept { return 1; }),
                                 ::fixy::arm<CoreSide::right>([] noexcept { return 2; }))
              == 2);
struct CoreFields {
    std::uint32_t first = 3;
    std::uint32_t second = 4;
};
struct CoreFieldsAndTail : CoreFields {
    std::uint32_t tail = 5;
};
[[nodiscard]] consteval std::uint32_t core_field_sum() {
    std::uint32_t sum = 0;
    ::fixy::for_each_field(CoreFields{}, [&](std::uint32_t field) noexcept { sum += field; });
    return sum;
}
[[nodiscard]] consteval std::uint32_t core_base_sum() {
    std::uint32_t sum = 0;
    ::fixy::for_each_base(CoreFieldsAndTail{},
                          [&](CoreFields const& base) noexcept { sum += base.first * 10 + base.second; });
    return sum;
}
static_assert(core_field_sum() == 7 && core_base_sum() == 34);
struct CoreTag;
static_assert(sizeof(::fixy::Option<::fixy::Id<CoreTag, std::uint32_t>>) == 4);
static_assert(::fixy::Digest<CoreTag>{5}.raw() == 5u);
static_assert(std::is_same_v<::fixy::Philox4x32, ::foundation::core::Philox4x32>
              && ::fixy::Philox4x32::generate(0u, 0u) == ::fixy::Philox4x32::generate({0u, 0u, 0u, 0u}, {0u, 0u}));

// A sum of sealed values keeps the plain slot: its copy, move and end are
// those of its bytes, and the seal of the value seals the sum.  The ABI then
// gives a sum of at most 16 bytes back in registers.  A text view has two
// words, so a sum of one has 24 bytes and comes back through memory, with
// no call of a destructor.  The check of Option<Identity> is in the check
// file of Identity.h.
template <class Sum>
concept SealedSumOfBytes = ::foundation::core::detail::TrivialCopyShape<Sum> && std::is_nothrow_move_assignable_v<Sum>
                        && !std::is_trivially_copyable_v<Sum>;
static_assert(SealedSumOfBytes<::fixy::Result<::fixy::TextView, ::fixy::Full<char>>>);
static_assert(SealedSumOfBytes<::fixy::Option<::fixy::CText>>);
static_assert(SealedSumOfBytes<::fixy::Result<::fixy::Ref<int, CoreCheckBrand>, ::fixy::Full<int>>>
              && sizeof(::fixy::Result<::fixy::Ref<int, CoreCheckBrand>, ::fixy::Full<int>>) == 16);
static_assert(SealedSumOfBytes<::fixy::Option<::fixy::Address>> && sizeof(::fixy::Option<::fixy::Address>) == 16);

}  // namespace fixy::detail::core_checks
