// A probe of the compiler for test/shape/check_constant_question.py, which
// compiles it, reads the summary of the inliner and runs it.  Do not build it.
// It includes no header of the project, so its answer is a fact of the compiler.
//
// GCC 16 without the patch 0019 of utils/toolchain/gcc/patches gives a wrong answer
// for a plain __builtin_constant_p(count) at -O2 and -O3 when four things come
// together:
//   - The count is a constant inside an object that goes by value through two
//     functions.
//   - A static object with a guard stands between the constant and its reads.
//   - The arm for a count that is not known holds a call.
//   - The question stands beside a second condition on the count.
// The inliner knows the count and turns the call into unreachable code.  A later
// pass does not see the count, answers 0, and runs into that code.
//
// find_wanted walks some rows and gives the place of the row that the question
// finds.  The answer is kPlace for each form of the question.  The program
// exits with the sum of the bits of the forms that give a wrong answer.
// is_known_count_ of foundation/core/MemoryCalls.h asks through the byte swap.

#include <cstddef>
#include <cstdint>

namespace {

// The form of the question.
enum class Question : std::uint8_t {
    plain,
    through_byte_swap
};

struct Wanted {
    std::uint64_t key = 0;
    std::size_t count = 0;
};

struct Rows {
    std::uint64_t first = 0;
    std::size_t count = 0;
};

template <Question Form>
[[nodiscard, gnu::always_inline]] inline bool is_known(std::size_t count) noexcept {
    if constexpr (Form == Question::plain) {
        return __builtin_constant_p(count);
    } else {
        return __builtin_constant_p(__builtin_bswap64(count));
    }
}

[[nodiscard, gnu::noipa]] std::uint64_t sum_by_call(std::uint64_t key, std::size_t count) noexcept {
    return key + count;
}

// The sum of key and count.  Each arm is right for each count.
template <Question Form>
[[nodiscard, gnu::always_inline]] inline std::uint64_t sum_of(std::uint64_t key, std::size_t count) noexcept {
    if (is_known<Form>(count) && count <= 32) return key + count;
    return sum_by_call(key, count);
}

template <Question Form>
[[nodiscard, gnu::always_inline]] inline bool is_wanted(std::uint64_t row, Wanted wanted) noexcept {
    return wanted.count <= row && sum_of<Form>(row, wanted.count) == wanted.key;
}

// The place of the wanted row, or a place past the last row.
template <Question Form>
[[nodiscard]] inline std::size_t find_row(Rows rows, Wanted wanted) noexcept {
    std::uint64_t row = rows.first;
    std::size_t place = 0;
    while (place != rows.count) {
        std::uint64_t steps = 0;
        while (steps < row && steps * steps != row)
            ++steps;
        if (is_wanted<Form>(row, wanted) && row > wanted.count && steps != 0) return place;
        row += steps == row ? 7 : 5;
        ++place;
    }
    return rows.count + 1;
}

[[nodiscard, gnu::noipa]] Rows read_rows() noexcept { return Rows{.first = 20, .count = 10}; }

template <Question Form>
[[nodiscard]] inline Rows const& start_rows() noexcept {
    static Rows const rows = read_rows();
    return rows;
}

template <Question Form>
[[nodiscard]] inline std::size_t find_wanted(Wanted wanted) noexcept {
    Rows const& rows = start_rows<Form>();
    return find_row<Form>(rows, wanted);
}

// The rows are 20, 27, 34 and so on, and the wanted row is 34.
constexpr std::size_t kPlace = 2;
constexpr std::size_t kCount = 25;
constexpr std::uint64_t kKey = 34 + kCount;

}  // namespace

int main() {
    int wrong_forms = 0;
    if (find_wanted<Question::plain>(Wanted{.key = kKey, .count = kCount}) != kPlace) wrong_forms += 1;
    if (find_wanted<Question::through_byte_swap>(Wanted{.key = kKey, .count = kCount}) != kPlace) wrong_forms += 2;
    return wrong_forms;
}
