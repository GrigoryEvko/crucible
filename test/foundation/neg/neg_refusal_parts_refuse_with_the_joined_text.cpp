// A refusal of parts prints one text: each literal and the display string of
// each entity, in the order of the call.  The compiler gives the name of the
// culprit as a note.

#include <foundation/reflect/RefusalParts.h>

namespace refusal_parts_fixture {

struct Culprit {};
template <class Item>
struct Holder {};

consteval int refuse(std::meta::info culprit, ::foundation::reflect::RefusalPart reason) {
    ::foundation::reflect::refuse_with_parts({"the door refuses ", ^^int, "", " beside ", culprit, reason}, culprit);
}

constexpr int kValue = refuse(^^Holder<Culprit>, ", for its reason.");

}  // namespace refusal_parts_fixture

int main() { return refusal_parts_fixture::kValue; }
