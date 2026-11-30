// A callable of transform that captures an object of the caller by
// reference can write the payload into it, and the value then leaves
// classification with no declassify<Policy>().  Such a callable binds to the
// deleted form, whose reason names the fix.

#include <fixy/Secret.h>

int main() {
    auto key = fixy::mint_secret<int>(42);
    int leaked = 0;
    [[maybe_unused]] auto derived = std::move(key).transform([&leaked](int const& value) noexcept {
        leaked = value;
        return 0;
    });
    return leaked;
}
