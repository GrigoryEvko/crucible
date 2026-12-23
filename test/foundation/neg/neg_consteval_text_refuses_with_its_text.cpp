// A refusal with a built text prints each character of the text, and the name
// of the culprit as a note.  The text holds a name of the program, so no
// literal can hold it.

#include <foundation/reflect/ConstevalText.h>

namespace {

struct Culprit {};

consteval int refuse(std::meta::info culprit) {
    ::foundation::reflect::ConstevalText text{"the door refuses "};
    text.append_identifier(culprit);
    text.append(", which has ");
    text.append_decimal(std::meta::size_of(culprit));
    text.append(" byte.");
    ::foundation::reflect::refuse_at_compile_time(text, culprit);
}

constexpr int kValue = refuse(^^Culprit);

}  // namespace

int main() { return kValue; }
