// A callable of transform that captures this can write the payload into a
// member of the object, and the value then leaves classification with no
// declassify<Policy>().  The capture of this is a pointer to an object that
// is not const, so the callable binds to the deleted form.

#include <fixy/Secret.h>

namespace {

struct Session {
    int last_key = 0;

    [[nodiscard]] int rotate(fixy::Secret<int>&& key) noexcept {
        [[maybe_unused]] auto derived = std::move(key).transform([this](int const& value) noexcept {
            last_key = value;
            return 0;
        });
        return last_key;
    }
};

}  // namespace

int main() {
    Session session{};
    return session.rotate(fixy::mint_secret<int>(42));
}
