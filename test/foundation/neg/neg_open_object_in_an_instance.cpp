// A function template makes an array of a record of C with no initializer.  The
// region covers the fields of the record by name, and no region covers the array.
// The rule open-field refuses the array in the instance, which knows the class.

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[record-of-c](open-field): the record stands for a class of a C header, which can hold no initializer")
struct RecordOfC {
    int size;
    int offset;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

template <class Record>
int read_second() {
    Record records[2];
    records[1].size = 4;
    return records[1].size;
}

}  // namespace

int main() { return read_second<RecordOfC>() == 4 ? 0 : 1; }
