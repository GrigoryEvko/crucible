// Negative-compile test. This file must fail to compile.
//
// reset() clears the text of the object, and the older view still counts its
// characters.  The clear stands in the member function, so the caller sees only a call
// of the object.
//
// Expected diagnostic: the read uses a borrow of the object after the call of reset().

#include <fixy/Core.h>

namespace {

class Label final {
public:
    [[nodiscard]] ::fixy::TextView text() const& noexcept { return text_.view(); }
    void text() const&& = delete("the characters end with the label");
    void reset() noexcept { text_.clear(); }

private:
    ::fixy::FixedText<16> text_{};
};

[[maybe_unused]] std::size_t read_after_the_reset(Label& label) noexcept {
    ::fixy::TextView const text = label.text();
    label.reset();
    return text.size();
}

}  // namespace

int main() { return 0; }
