// A static object of a function starts at the first call of the function.  The local class
// below names the object, and its type leaves the function through the result.  So main
// reads the object before any call builds it.  The door of the objects of the process
// refuses each object of a function.

#include <foundation/core/Ref.h>

namespace {

struct Limits final {
    int first = 0;
};

int count_of_calls = 0;

auto give_reader() noexcept {
    static Limits limits{++count_of_calls};
    struct Reader final {
        static int read() noexcept { return foundation::core::ref_of_static<^^limits>()->first; }
    };
    return Reader{};
}

}  // namespace

int main() { return decltype(give_reader())::read(); }
