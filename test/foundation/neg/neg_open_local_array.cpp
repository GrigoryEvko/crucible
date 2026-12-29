// A loop writes a part of an array of scalars, and a read can find a cell that the
// loop did not write.

namespace {

int read_last(int count) {
    int cells[4];
    for (int position = 0; position < count; ++position)
        cells[position] = position;
    return cells[3];
}

}  // namespace

int main(int count, char**) { return read_last(count + 3) == 3 ? 0 : 1; }
