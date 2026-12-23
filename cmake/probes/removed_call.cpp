// A capability probe of cmake/PatchedGccProbe.cmake.  Do not build it.
//
// GCC up to 16.2 removes the call of an arm that __builtin_constant_p did not
// select yet.  The inliner knows the count below and makes the call of
// sum_by_call unreachable code.  A later pass does not see the count, because it
// comes through two copies of a struct, and it selects the arm of that call.
// The program then runs into no code.  utils/toolchain/gcc/patches/0019-*.patch
// has the fix.
//
// The compile is at -O2.  A compiler with the fix keeps the call, so it gives
// the error of the attribute and refuses this file.  A compiler without the
// fix has no call left and accepts the file.
using size_type = __SIZE_TYPE__;

struct Wanted {
    size_type key;
    size_type count;
};

struct Rows {
    size_type first;
    size_type count;
};

[[gnu::error("the inliner keeps the call")]] size_type sum_by_call(size_type key, size_type count) noexcept;
[[gnu::noipa]] Rows read_rows() noexcept;

[[gnu::always_inline]] inline size_type sum_of(size_type key, size_type count) noexcept {
    if (__builtin_constant_p(count) && count <= 32) return key + count;
    return sum_by_call(key, count);
}

[[gnu::always_inline]] inline bool is_wanted(size_type row, Wanted wanted) noexcept {
    return wanted.count <= row && sum_of(row, wanted.count) == wanted.key;
}

static inline size_type find_row(Rows rows, Wanted wanted) noexcept {
    size_type row = rows.first;
    size_type place = 0;
    while (place != rows.count) {
        size_type steps = 0;
        while (steps < row && steps * steps != row)
            ++steps;
        if (is_wanted(row, wanted) && row > wanted.count && steps != 0) return place;
        row += steps == row ? 7 : 5;
        ++place;
    }
    return rows.count + 1;
}

inline Rows const& start_rows() noexcept {
    static Rows const rows = read_rows();
    return rows;
}

static inline size_type find_wanted(Wanted wanted) noexcept {
    Rows const& rows = start_rows();
    return find_row(rows, wanted);
}

size_type find_the_row() noexcept { return find_wanted(Wanted{.key = 59, .count = 25}); }
