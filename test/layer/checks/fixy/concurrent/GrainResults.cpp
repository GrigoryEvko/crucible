// The compile-time checks of fixy/concurrent/GrainResults.h.

#include <fixy/concurrent/GrainResults.h>
#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::grain_results_checks {

namespace core = ::foundation::core;

enum class Small : std::uint8_t {
    low = 0,
    high = 0xFF
};
enum class Wide : std::uint32_t {
    low = 0,
    high = 0xFFFFFFFF
};
struct Padded final {
    std::uint8_t kind = 0;
    std::uint16_t place = 0;
};
struct EightBytes final {
    std::uint64_t place = 0;
};

// An error has no padding bit and 1, 2 or 4 bytes.
static_assert(GrainErrorValue<Small> && GrainErrorValue<Wide>);
static_assert(!GrainErrorValue<Padded> && !GrainErrorValue<EightBytes>);

// A failure gives its grain and its error back, also at the two ends of both halves of the
// word.
template <class Error>
[[nodiscard]] consteval bool keeps_both_parts() {
    for (std::size_t const grain : core::FixedArray<std::size_t, 3>{0, 1, kMostFailingGrains - 1})
        for (Error const error : core::FixedArray<Error, 2>{Error::low, Error::high}) {
            GrainFailure<Error> const failure{core::GrainId{grain}, error};
            if (failure.grain() != core::GrainId{grain} || failure.error() != error) return false;
        }
    return true;
}
static_assert(keeps_both_parts<Small>() && keeps_both_parts<Wide>());
static_assert(sizeof(GrainFailure<Wide>) == 8 && std::is_trivially_copyable_v<GrainFailure<Wide>>);

// The result of a loop names the error of the body only when the body can fail.
static_assert(std::is_same_v<loop_result_t<core::Unit, void>, core::Result<core::Unit, Cancelled>>);
static_assert(std::is_same_v<loop_result_t<int, int>, core::Result<int, Cancelled>>);
static_assert(std::is_same_v<loop_result_t<int, core::Result<int, Small>>, core::Result<int, GrainStop<Small>>>);

// The word of the lowest failure names the type of its error.  A body that cannot fail has
// no such type, so its loop cannot hold the word.
template <class Given>
concept NamesAnError = requires { typename LowestFailure<grain_error_t<Given>>; };
static_assert(NamesAnError<core::Result<core::Unit, Small>>);
static_assert(!NamesAnError<void> && !NamesAnError<int> && !NamesAnError<core::Unit>);
static_assert(GrainGiven<void> && GrainGiven<int> && GrainGiven<core::Result<int, Small>>);
static_assert(!GrainGiven<core::Result<int, EightBytes>>);

}  // namespace fixy::concurrent::grain_results_checks
