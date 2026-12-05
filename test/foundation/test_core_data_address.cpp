// Tests of foundation/core/DataAddress.h: the two mints of a RunAddress, the
// pair DataAddress<Device>, is_aligned, ==, foreign_pointer, and the Options
// of the two types.  The model of the mints and of == runs as a property of
// fixy/check/Property.h, which shrinks a failure to small offsets.

#include <foundation/core/DataAddress.h>

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

#include "property_main.h"

#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::DataAddress;
using ::foundation::core::FixedArray;
using ::foundation::core::foreign_pointer;
using ::foundation::core::mint_foreign_run_address;
using ::foundation::core::mint_run_address;
using ::foundation::core::none;
using ::foundation::core::Option;
using ::foundation::core::RunAddress;
using ::foundation::core::View;

// A device of two bytes: a kind and an index, as a front end gives them.
struct TestDevice {
    unsigned char kind = 0;
    signed char index = -1;

    [[nodiscard]] friend constexpr bool operator==(TestDevice const&, TestDevice const&) noexcept = default;
};

constexpr TestDevice kHost{};
constexpr TestDevice kAccelerator{.kind = 1, .index = 0};

// A device that is an enumeration.
enum class TestKind : unsigned char {
    host = 0,
    accelerator = 1,
};

using HostData = DataAddress<TestDevice>;

// Runs body on the run of a line of 64 bytes at an alignment of 64, and gives
// the result of body.
template <class Body>
auto with_line(Body body) noexcept {
    alignas(64) auto line = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<unsigned char, 64>);
    return line.with_mut(body);
}

// The address of the byte at an offset, for each offset up to the count.
// An offset equal to the count gives the address one past the last byte.
void test_mint_from_bytes() {
    with_line([](auto run) noexcept {
        Option<RunAddress> const first = mint_run_address(run, 0);
        Option<RunAddress> const middle = mint_run_address(run, 9);
        Option<RunAddress> const end = mint_run_address(run, 64);
        CRUCIBLE_FATAL_INVARIANT(first.is_some() && middle.is_some() && end.is_some());
        auto const whole = take_window(std::move(run), 0, 64).expect("the line holds 64 bytes");
        CRUCIBLE_FATAL_INVARIANT(first == mint_run_address(whole, 0));
        CRUCIBLE_FATAL_INVARIANT(!(first == middle) && !(middle == end));
    });
}

// An empty run has no byte, so it gives no address.  An offset past the
// count gives no address either, and so does a null foreign pointer.
void test_mint_refuses() {
    View<unsigned char> const empty{};
    CRUCIBLE_FATAL_INVARIANT(mint_run_address(empty, 0).is_none());
    CRUCIBLE_FATAL_INVARIANT(with_line([](auto run) noexcept { return mint_run_address(run, 65).is_none(); }));
    CRUCIBLE_FATAL_INVARIANT(mint_foreign_run_address(static_cast<unsigned char*>(nullptr)).is_none());
}

// A DataAddress pairs an address with its device.  Two data addresses are
// equal only when the address and the device agree.
void test_device_is_part_of_the_value() {
    with_line([](auto run) noexcept {
        RunAddress const address = mint_run_address(run, 4).expect("the line holds 64 bytes");
        HostData const on_host{address, kHost};
        HostData const on_accelerator{address, kAccelerator};
        CRUCIBLE_FATAL_INVARIANT(!(on_host == on_accelerator));
        CRUCIBLE_FATAL_INVARIANT((on_host == HostData{address, kHost}));
        CRUCIBLE_FATAL_INVARIANT(on_accelerator.device() == kAccelerator && on_accelerator.address() == address);

        DataAddress<TestKind> const by_kind{address, TestKind::accelerator};
        CRUCIBLE_FATAL_INVARIANT(by_kind.device() == TestKind::accelerator && by_kind.address() == address);

        Option<HostData> const held = Option<HostData>::some(on_host);
        Option<HostData> const empty{none};
        CRUCIBLE_FATAL_INVARIANT(held.is_some() && empty.is_none() && !(held == empty));
    });
}

// The foreign mint and the mint from bytes give the same address for the
// same byte, and foreign_pointer gives the pointer back.  A write through
// that pointer reaches the byte of the run.
void test_foreign_round_trip() {
    with_line([](auto run) noexcept {
        auto writer = run.get_mut(7).expect("the line holds 64 bytes");
        unsigned char& seventh = *writer;
        Option<RunAddress> const foreign = mint_foreign_run_address(&seventh);
        CRUCIBLE_FATAL_INVARIANT(foreign == mint_run_address(run, 7));
        for (RunAddress const address : foreign) {
            CRUCIBLE_FATAL_INVARIANT(foreign_pointer(address) == &seventh);
            *static_cast<unsigned char*>(foreign_pointer(address)) = 0x5A;
        }
        CRUCIBLE_FATAL_INVARIANT(seventh == 0x5A);
    });
}

// The alignment of an address follows the alignment of its byte, alone and
// in a pair.
void test_alignment() {
    with_line([](auto run) noexcept {
        for (RunAddress const address : mint_run_address(run, 0)) {
            CRUCIBLE_FATAL_INVARIANT(is_aligned<1>(address) && is_aligned<8>(address) && is_aligned<64>(address));
            CRUCIBLE_FATAL_INVARIANT((is_aligned<64>(HostData{address, kHost})));
        }
        for (RunAddress const address : mint_run_address(run, 1)) {
            CRUCIBLE_FATAL_INVARIANT(is_aligned<1>(address) && !is_aligned<2>(address));
        }
        for (RunAddress const address : mint_run_address(run, 32)) {
            CRUCIBLE_FATAL_INVARIANT((is_aligned<32>(address) && !is_aligned<64>(HostData{address, kHost})));
        }
    });
}

// The property: for random offsets, a mint gives an address exactly when
// the offset is at most the count, and two pairs are equal exactly when
// their offsets and their devices are equal.  A run draws its offsets and
// devices before it opens the line.
void test_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(
        test, plan, "the mints and == of a DataAddress agree with the model", RunCount{1024}, [](Draw& draw) noexcept {
            std::size_t const first_offset = draw.integer<std::size_t>(0, 69);
            std::size_t const second_offset = draw.integer<std::size_t>(0, 69);
            TestDevice const first_device = draw.boolean() ? kAccelerator : kHost;
            TestDevice const second_device = draw.boolean() ? kAccelerator : kHost;
            return with_line([first_offset, second_offset, first_device, second_device](auto run) noexcept {
                Option<RunAddress> const first = mint_run_address(run, first_offset);
                Option<RunAddress> const second = mint_run_address(run, second_offset);
                bool is_agreed = first.is_some() == (first_offset <= 64) && second.is_some() == (second_offset <= 64);
                for (RunAddress const first_address : first) {
                    for (RunAddress const second_address : second) {
                        bool const is_same = first_offset == second_offset && first_device == second_device;
                        is_agreed = is_agreed
                                 && (HostData{first_address, first_device} == HostData{second_address, second_device})
                                        == is_same
                                 && (first_address == second_address) == (first_offset == second_offset);
                    }
                }
                return is_agreed;
            });
        });
}

// The owner of the keys of the test: the one class whose members re-mint an
// address from a key.
struct LineOwner {
    using Key = ::foundation::core::ForeignAddressKey<LineOwner>;

    [[nodiscard]] static Option<RunAddress> address_below(Key key, std::size_t bytes) noexcept {
        return Key::remint_(key, bytes);
    }

    [[nodiscard]] static constexpr Key key_of_word(std::uintptr_t word) noexcept { return Key::of_word_(word); }
};

// The owner makes the key of a word that is not zero, also in a constant
// evaluation, and two words give two keys.
static_assert(LineOwner::key_of_word(0x1000) == LineOwner::key_of_word(0x1000)
              && !(LineOwner::key_of_word(0x1000) == LineOwner::key_of_word(0x2000)));

// A key holds the address of a RunAddress.  Two keys are equal when they hold
// one address, and a key gives the AddressKey of its address.  The owner
// re-mints the address, and the address of each byte below it in the run,
// and a count of bytes at or past the address gives no address.  An Option of
// a key holds no key with the word zero.
void test_foreign_address_key() {
    with_line([](auto run) noexcept {
        RunAddress const base = mint_run_address(run, 0).expect("the line holds 64 bytes");
        RunAddress const middle = mint_run_address(run, 9).expect("the line holds 64 bytes");
        LineOwner::Key const key = ::foundation::core::mint_foreign_address_key<LineOwner>(middle);
        LineOwner::Key const copied = key;
        CRUCIBLE_FATAL_INVARIANT(key == copied);
        CRUCIBLE_FATAL_INVARIANT(!(key == ::foundation::core::mint_foreign_address_key<LineOwner>(base)));
        CRUCIBLE_FATAL_INVARIANT(key.address_key() == ::foundation::core::mint_address_key(foreign_pointer(middle)));
        CRUCIBLE_FATAL_INVARIANT(LineOwner::address_below(key, 0) == Option<RunAddress>::some(middle));
        CRUCIBLE_FATAL_INVARIANT(LineOwner::address_below(key, 9) == Option<RunAddress>::some(base));
        CRUCIBLE_FATAL_INVARIANT(LineOwner::address_below(key, ~std::size_t{0}).is_none());
        Option<LineOwner::Key> const held = Option<LineOwner::Key>::some(key);
        Option<LineOwner::Key> const empty{none};
        CRUCIBLE_FATAL_INVARIANT(held.is_some() && empty.is_none());
    });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_mint_from_bytes();
    test_mint_refuses();
    test_device_is_part_of_the_value();
    test_foreign_round_trip();
    test_alignment();
    test_agrees_with_plain_model(test, plan);
    test_foreign_address_key();
    return 0;
}
