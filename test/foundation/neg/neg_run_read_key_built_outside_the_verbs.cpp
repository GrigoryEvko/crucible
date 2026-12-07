// A unit that is not the base RunReadVerbs builds the key of the read verbs,
// and reads the first slot of a list through its hidden friend read_first_.
// The constructor of the key is private, and the verbs are its one friend.

#include <foundation/core/List.h>

int main() {
    foundation::core::FixedList<int, 4> const list{};
    return read_first_(foundation::core::RunReadKey{}, list) == nullptr ? 0 : 1;
}
