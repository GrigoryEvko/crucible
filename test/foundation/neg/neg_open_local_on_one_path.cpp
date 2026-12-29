// A local gets a value on one path, and a read follows both paths.  GCC joins the
// two paths into the one value that a path writes, so -Wuninitialized says nothing.

namespace {

int read_limit(bool is_set) {
    int limit;
    if (is_set) limit = 4;
    return limit;
}

}  // namespace

int main(int count, char**) { return read_limit(count > 0) == 4 ? 0 : 1; }
