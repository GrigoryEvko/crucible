// A FixedText holds its characters and its length in its own bytes, so a
// TextView of it names the storage of that object.  A move of the text into a
// second local copies the characters, and the TextView still names the
// moved-from source with the old length.  The kind stale-borrow of the rule
// view-escape refuses a read of the TextView after the move.

#include <foundation/core/Text.h>

#include <utility>

namespace fc = ::foundation::core;

int main() {
    fc::FixedText<16> source{};
    static_cast<void>(source.append(fc::TextView{"ab"}));
    fc::TextView const kept = source.view();
    fc::FixedText<16> moved{std::move(source)};
    static_cast<void>(moved.append(fc::TextView{"cd"}));
    return static_cast<int>(kept.size() + moved.view().size());
}
