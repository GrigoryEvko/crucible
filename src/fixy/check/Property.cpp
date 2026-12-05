// The cold parts of the property tests of the Check family
// (fixy/check/Property.h): the read of the flags of the plan, the key of a
// name, and the report of a failure.

#include <fixy/check/Property.h>

#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/SipHash.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

namespace fixy::check::detail {

namespace {

namespace core = ::foundation::core;

// The cause of a refused argument of a property test.
enum class FlagError : std::uint8_t {
    unknown,
    second_seed,
    second_scale,
    no_integer,
    zero_scale
};

// Writes the refused argument and its cause, and ends the process.
[[noreturn, gnu::cold]] void refuse_flag_(core::TextView flag, FlagError error) noexcept {
    switch (error) {
        case FlagError::unknown:
            core::report(core::Sink::Err,
                         "property: the argument \"{}\" is no flag of the plan.  A property test takes only "
                         "--seed=N and --scale=N.\n",
                         flag);
            break;
        case FlagError::second_seed:
            core::report(core::Sink::Err, "property: the argument \"{}\" is a second --seed=.  Give it one time.\n",
                         flag);
            break;
        case FlagError::second_scale:
            core::report(core::Sink::Err, "property: the argument \"{}\" is a second --scale=.  Give it one time.\n",
                         flag);
            break;
        case FlagError::no_integer:
            core::report(core::Sink::Err,
                         "property: the value of the argument \"{}\" is no decimal or 0x hexadecimal integer of 64 "
                         "bits.\n",
                         flag);
            break;
        case FlagError::zero_scale:
            core::report(core::Sink::Err,
                         "property: the argument \"{}\" gives the scale 0.  The scale is at least 1.\n", flag);
            break;
        default:
            core::unreachable();
    }
    core::fatal("property: an argument of the test is no flag of the plan");
}

// The word after the prefix of a flag of SIZE characters, or the end of the
// process.
[[nodiscard]] std::uint64_t value_of_flag_(core::TextView flag, std::size_t prefix_size) noexcept {
    core::TextView const value =
        flag.window(prefix_size, flag.size() - prefix_size).expect("a flag starts with its prefix");
    return core::parse<std::uint64_t>(value).match(
        [](std::uint64_t const parsed) noexcept { return parsed; },
        [flag](core::ParseError) noexcept -> std::uint64_t { refuse_flag_(flag, FlagError::no_integer); });
}

// The fixed public key of the names: the ASCII text "fixy check names".
// SipHash-2-4 under a known key is a fixed function of the name, which is
// all that the key of a property needs.
inline constexpr core::SipKeyBytes kNameKey{
    std::byte{0x66}, std::byte{0x69}, std::byte{0x78}, std::byte{0x79}, std::byte{0x20}, std::byte{0x63},
    std::byte{0x68}, std::byte{0x65}, std::byte{0x63}, std::byte{0x6B}, std::byte{0x20}, std::byte{0x6E},
    std::byte{0x61}, std::byte{0x6D}, std::byte{0x65}, std::byte{0x73},
};

// The text between two values of the report.
enum class Gap : std::uint8_t {
    none,
    space,
    comma
};

void write_gap_(Gap gap) noexcept {
    if (gap == Gap::space) {
        core::report(core::Sink::Err, " ");
    } else if (gap == Gap::comma) {
        core::report(core::Sink::Err, ", ");
    }
}

// Writes one value of a kind that holds a number or a name.
void write_value_(DrawnValue const& value) noexcept {
    switch (value.kind) {
        case ShownKind::signed_integer:
            core::report(core::Sink::Err, "{}", static_cast<std::int64_t>(value.bits));
            break;
        case ShownKind::binary32:
            core::report(core::Sink::Err, "{}",
                         __builtin_bit_cast(float, core::wrapping_narrow<std::uint32_t>(value.bits)));
            break;
        case ShownKind::binary64:
            core::report(core::Sink::Err, "{}", __builtin_bit_cast(double, value.bits));
            break;
        case ShownKind::boolean:
            core::report(core::Sink::Err, "{}", value.bits != 0);
            break;
        case ShownKind::enumerator:
            core::report(core::Sink::Err, "{}", value.name);
            break;
        case ShownKind::unsigned_integer:
        case ShownKind::list_open:
        case ShownKind::list_close:
        case ShownKind::alternative:
            core::report(core::Sink::Err, "{}", value.bits);
            break;
        default:
            core::unreachable();
    }
}

}  // namespace

auto parse_property_flags_(core::View<core::TextView const> flags) noexcept -> PropertyPlan {
    constexpr core::TextView kSeed{"--seed="};
    constexpr core::TextView kScale{"--scale="};
    PropertyPlan plan{};
    bool has_seed = false;
    bool has_scale = false;
    for (core::TextView const flag : flags) {
        if (core::starts_with(flag, kSeed)) {
            if (has_seed) refuse_flag_(flag, FlagError::second_seed);
            plan.seed_ = value_of_flag_(flag, kSeed.size());
            has_seed = true;
        } else if (core::starts_with(flag, kScale)) {
            if (has_scale) refuse_flag_(flag, FlagError::second_scale);
            plan.scale_ = value_of_flag_(flag, kScale.size());
            if (plan.scale_ == 0) refuse_flag_(flag, FlagError::zero_scale);
            has_scale = true;
        } else {
            refuse_flag_(flag, FlagError::unknown);
        }
    }
    if (has_seed || has_scale) {
        core::report(core::Sink::Err, "property: the plan --seed=0x{} --scale={}\n", core::Hex<16>{plan.seed_},
                     plan.scale_);
    }
    return plan;
}

std::uint64_t key_of_name_(core::TextView name) noexcept {
    core::SipTag const tag = core::sip_hash(kNameKey, name);
    std::uint64_t word = 0;
    std::uint32_t shift = 0;
    for (std::byte const byte : tag) {
        word |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(byte)) << shift;
        shift += 8;
    }
    return word;
}

void report_property_failure_(core::TextView name, std::uint64_t run, PropertyPlan const& plan,
                              ShownValues const& shown, core::Site site) noexcept {
    core::report(core::Sink::Err, "property: \"{}\" fails on the run {}.  Run it again with --seed=0x{} --scale={}.\n",
                 name, run, core::Hex<16>{plan.seed()}, plan.scale());
    core::report(core::Sink::Err, "property: the shrunk input:");
    Gap gap = Gap::space;
    std::uint64_t depth = 0;
    for (DrawnValue const& value : shown.values) {
        if (value.kind == ShownKind::list_close) {
            core::report(core::Sink::Err, "]");
            depth = depth == 0 ? 0 : depth - 1;
            gap = depth > 0 ? Gap::comma : Gap::space;
            continue;
        }
        write_gap_(gap);
        if (value.kind == ShownKind::list_open) {
            core::report(core::Sink::Err, "[");
            ++depth;
            gap = Gap::none;
            continue;
        }
        if (value.kind == ShownKind::alternative) {
            core::report(core::Sink::Err, "<{}>", value.bits);
            gap = Gap::space;
            continue;
        }
        write_value_(value);
        gap = depth > 0 ? Gap::comma : Gap::space;
    }
    if (shown.more != 0) {
        core::report(core::Sink::Err, " and {} more values", shown.more);
    }
    core::report(core::Sink::Err, "\n");
    core::detail::report_fatal_("property: the body does not hold", core::detail::site_file_(site),
                                core::detail::site_line_(site), core::detail::site_function_(site));
}

}  // namespace fixy::check::detail
