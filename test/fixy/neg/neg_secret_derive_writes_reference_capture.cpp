// A callable of derive() that writes an object of the caller through a
// capture by reference.
//
// derive() reads the payload in its place and gives the result of the
// callable to a new Secret.  A callable that writes an object outside it
// could put the payload there, and the value would leave classification with
// no declassify<Policy>().  The refused twin of derive refuses the callable
// with its reason.

#include <fixy/Secret.h>

int main() {
    int sink = 0;
    auto const key = ::fixy::mint_secret<int>(1);
    [[maybe_unused]] auto derived = key.derive([&sink](int const& value) noexcept {
        sink = value;
        return value + 1;
    });
    return sink;
}
