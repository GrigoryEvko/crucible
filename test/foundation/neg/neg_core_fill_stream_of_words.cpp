// A program fills a run of words with stores past the caches.  A store fact names
// the stores of a fill of bytes.  A fill of a wider element is a loop of its
// element, so the fact would have no effect, and it does not compile.

#include <foundation/core/Region.h>

#include <cstdint>

inline void fill_words(::foundation::core::View<std::uint32_t> run) noexcept {
    ::foundation::core::fill(run, std::uint32_t{7}, ::foundation::core::past_caches);
}

int main() {}
