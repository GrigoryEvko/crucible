// A class with no constructor leaves its field with no value.  The object of main
// has an initializer, and a different object of the class can have none, so the
// rule open-field refuses the field and not the object.

namespace {

struct Limit {
    int count;
};

}  // namespace

int main() {
    Limit const limit{4};
    return limit.count == 4 ? 0 : 1;
}
