// The family narrowing cast: the rule narrowing-cast.  A static_cast or a
// functional cast of a number into an integer type compiles with no
// diagnostic, also when the same conversion written implicit is an error of
// the warning set of the tree.  Such a cast is the nearest way past
// -Wconversion, and a value out of the range of the target changes in
// silence.  The doors of fixy/Core.h state the intent: narrow gives no value
// for a number that does not fit, wrapping_narrow keeps the low bits, and
// saturating_narrow clamps.  The rule counts each other such cast.
//
// Predicate
//     A cast counts when the conversion warnings of the tree refuse the same
//     conversion written implicit: -Wconversion, -Wsign-conversion,
//     -Wfloat-conversion and -Warith-conversion, which the dialect of the
//     tree gives each unit.  The rule asks the question of GCC itself:
//     unsafe_conversion_p of c-family, on the operand after fold_for_warn,
//     through the dispatch of conversion_warning of c-warn.cc, which is static
//     and so stands here again (is_unsafe).  The four options count as on in
//     each unit, so each preset gives the same lines.  So a constant that
//     fits, a mask with a constant that fits, a conditional whose arms fit and
//     a narrow value that a conversion widened give no line, as they give no
//     warning.  fold_for_warn evaluates constants and instantiates no
//     template, so no callback of the plugin nests in this one.
//
//     A constant counts by its value, as -Woverflow reads it: an integer
//     constant that the target does not hold, and a float constant that is
//     no whole number or whose truncated value is out of the range of the
//     target (is_out_of_range).  GCC gives the -Woverflow of a float constant
//     only with -fno-trapping-math, and the cast is undefined behavior, so
//     the rule reads the value itself.  The rule adds two bounds that the
//     warning does not read: a right shift of an unsigned value by a
//     constant, and a remainder of an unsigned value by a positive constant
//     (bound_fits).  A signed source of such a shape stays under the plain
//     question.
//
// Kinds
//     width-cut         an integer or an enumeration into an integer type
//                       with fewer bits
//     sign-change       a signed value into an unsigned type, or an unsigned
//                       value into a signed type of the same number of bits
//     float-to-integer  a float into an integer type.  The behavior is
//                       undefined when the truncated value is out of range
//     An enumeration source counts by the number of bits and the sign of its
//     type, because unsafe_conversion_p reads each enumeration as safe.  A
//     float into a narrower float and an integer into a float give no line:
//     IEEE 754 defines each of them, as foundation/core/Convert.h states.  A
//     bool target is a test and no narrowing, and an enumeration target is
//     the kind enum-cast of the rule quarantine.  The entity is the target
//     type and the source type.
//
// Explicit casts
//     The front end converts a value in many places with no warning check:
//     the index of a pointer sum to the type of sizetype (pointer_int_sum),
//     and the operands of a compare under the sentinel of -Wsign-conversion
//     (cp_build_binary_op).  So the rule reads only an explicit cast.  A
//     conversion that the front end makes for an operand has the place of
//     the operand (convert_to_integer_1), and an explicit cast has the place
//     of the cast: the keyword static_cast, or the name of the type of a
//     functional cast.  A conversion counts when its place is not the place
//     of its operand, and the source spells a cast at that place
//     (is_explicit, spells_cast_at).  A fold gives some conversions a place
//     of their own, such as the unsigned range test that replaces a chain of
//     compares, and that place spells an operator.  A cast of a pointer
//     difference keeps the place of the operator '-', so the source must
//     spell the cast right before the difference (spells_cast_before).  The
//     text tests read the line of the place in the file cache, and a line
//     that the cache cannot read counts as a cast.  The offset
//     of a pointer sum is the one place where the front end converts a
//     pointer difference to an unsigned type with no check, and a fold can
//     give that conversion the place of the sum.  So a conversion there to
//     sizetype or to a type that no typedef names gives no line (the
//     offsets).  A check of a sanitizer, in the form of a call of its runtime
//     or of a trap, holds a division, a remainder, a shift or a conversion of
//     a float in a COMPOUND_EXPR.  A cast of such a value pushes its
//     conversion into the COMPOUND_EXPR, with no place or with the place of
//     its operand, and gives its own place to the COMPOUND_EXPR.  The walk
//     takes that place for the conversion, and it reads the operand through
//     the COMPOUND_EXPR (the checks), so each form of the checks gives the
//     same lines at the same places.
//
// Folded casts
//     The front end folds a cast of an integer constant while it parses.  No
//     conversion stays, only the converted value in a location wrapper with
//     the place of the cast.  The walk reads the operand of such a cast from
//     the text (spelled_chain): an integer literal, through parentheses, a
//     minus sign and a chain of casts.  The literal takes its type by the
//     rules of C++.  The line counts when the value of the wrapper is not the
//     value of the literal.
//
//     The type of the wrapper, or a narrower standard type when a conversion
//     widened the result, must give the value of the wrapper from the
//     literal.  So a text that is not the operand gives no line.  The line
//     counts at the cast of the wrapper, or at the inner cast of a chain
//     that changed the value.  The text and the value do not depend on the
//     flags, so each build counts these lines, and each preset gives the
//     same lines.
//
//     The long-term form is a hook of the patched compiler that gives the
//     cast before its fold, as the fifth patch gives the initializer before
//     its fold.  That hook replaces the text read, and it closes the gaps of
//     a macro of a constant and of a character literal.
//
// Walks
//     PLUGIN_PRE_GENERICIZE gives the body of each function that is not a
//     template, and of each instance of a template, before cp_fold_function
//     folds it.  The front end folds the initializer of a variable while it
//     parses (store_init_value), and the fold removes the place of a cast and
//     moves the conversion onto the operands.  PLUGIN_FOLDED_INITIALIZER of
//     the fifth patch of GCC gives the initializer before the fold, and the
//     rule reads it there.  The fold makes conversions of its own, such as
//     the unsigned range test that replaces a chain of compares, so the walk
//     of the body reads no initializer of a variable that the event gave
//     (folded_variables).  An unevaluated operand computes no value, and nor
//     does a check that a sanitizer adds, such as the test of the count of a
//     shift, so the walk enters neither.  A cast that a macro of a library
//     spells, such as WIFSIGNALED, is a cast of the library, and it gives no
//     line.
//
// Places
//     The place of a line is the spelling place of its cast, the keyword
//     static_cast or the name of the type (place_of).  A conversion that a
//     check of a sanitizer holds has no place of its own, or the place of an
//     outer cast, and a cast of a pointer difference can have the place of
//     the difference.  For such a conversion the walk reads the place of the
//     cast in the text right before its operand (spelled_cast_place), and it
//     takes the place of the operand when the text spells no cast there.  So
//     each form of the checks gives one place for each cast, and a header
//     that units with different flags include gives one line for it.  A line
//     counts in a quarantined file in each unit, and in a base file only in
//     its sentinel unit (counts_in_unit), so each base line counts in one
//     unit.  The walk reads a body only when its function has such a place.
//     A cast of a base template whose type depends on a parameter gives a
//     line only for an instance that its sentinel unit makes.
//
// Doors
//     A function that carries the mark foundation::core::narrowing_door of
//     include/foundation/ByteSeal.h is a door, and a cast in its body gives
//     no line.  The rule reads the mark only on a function of a base file,
//     also on the template of an instance.  The mark names no function here.
//
// Limits
//     A cast of a constant whose value the text does not spell as an integer
//     literal, and that the front end folds while it parses, gives no line:
//     a template argument in an instance, a macro of a constant, and a
//     character literal.  A cast in a constant expression that the front end
//     folds with no event, such as a template argument or the condition of a
//     static_assert, gives no line.  A cast in a pattern of a template that
//     no unit instantiates gives no line, because no program runs it.
//
// Ledger
//     Each kind is a counted line (the counted lines of plugin.cpp): the
//     ledger utils/ledgers/narrowing-cast.txt counts the lines of each
//     directory and kind, a count can only fall, and no opt-out region covers
//     a line.  A new line in a file of the enforce mode error whose directory
//     and kind have no row stops the compile.

#include "plugin.h"

#include "fold-const.h"

namespace crucible_plugin {

namespace {

// The identifiers that the family compares, interned one time.
struct Names {
    tree core = NULL_TREE;
    tree narrowing_door = NULL_TREE;
};

Names names;

bool is_integer_type(tree type) {
    return type != NULL_TREE && (TREE_CODE(type) == INTEGER_TYPE || TREE_CODE(type) == BITINT_TYPE);
}

// ── The predicate ───────────────────────────────────────────────────────

// True when the warnings refuse the conversion of EXPR to TYPE (the
// predicate): the dispatch of conversion_warning of c-warn.cc with each of
// its four options on.  RESULT is the converted value of a constant, or null.
// Complexity: linear in the nodes of the arms of the conditionals and of the
// bit operations of EXPR.
bool is_unsafe(tree type, tree expr, tree result, int depth) {
    if (expr == NULL_TREE || depth >= kTypeDepth) {
        return true;
    }
    if (TREE_CODE(expr) == SAVE_EXPR) {
        expr = TREE_OPERAND(expr, 0);
    }
    tree expr_type = TREE_TYPE(expr);
    switch (TREE_CODE(expr)) {
        case EQ_EXPR:
        case NE_EXPR:
        case LE_EXPR:
        case GE_EXPR:
        case LT_EXPR:
        case GT_EXPR:
        case TRUTH_ANDIF_EXPR:
        case TRUTH_ORIF_EXPR:
        case TRUTH_AND_EXPR:
        case TRUTH_OR_EXPR:
        case TRUTH_XOR_EXPR:
        case TRUTH_NOT_EXPR:
            // A truth value is 0 or 1, and only a signed type of one bit
            // cannot hold 1.
            return TYPE_PRECISION(type) == 1 && !TYPE_UNSIGNED(type);
        case COND_EXPR: {
            tree when_true = TREE_OPERAND(expr, 1);
            return (when_true != NULL_TREE && is_unsafe(type, when_true, result, depth + 1))
                || is_unsafe(type, TREE_OPERAND(expr, 2), result, depth + 1);
        }
        case BIT_AND_EXPR:
            if (is_integer_type(expr_type) && is_integer_type(type)) {
                for (int index = 0; index < 2; ++index) {
                    tree operand = TREE_OPERAND(expr, index);
                    if (TREE_CODE(operand) != INTEGER_CST) {
                        continue;
                    }
                    if (int_fits_type_p(operand, c_common_signed_type(type))
                        && int_fits_type_p(operand, c_common_unsigned_type(type))) {
                        return false;
                    }
                    if (TYPE_UNSIGNED(TREE_TYPE(operand)) && int_fits_type_p(operand, type)) {
                        return false;
                    }
                }
            }
            [[fallthrough]];
        case BIT_IOR_EXPR:
        case BIT_XOR_EXPR:
            return is_unsafe(type, TREE_OPERAND(expr, 0), result, depth + 1)
                || is_unsafe(type, TREE_OPERAND(expr, 1), result, depth + 1);
        default:
            // With -Warith-conversion, an arithmetic operation counts by its
            // own type, also when each operand fits.
            return unsafe_conversion_p(type, expr, result, true) != SAFE_CONVERSION;
    }
}

// True when the float constant CONSTANT truncates to a value out of the range
// of the integer type TYPE, or is no number: the overflow test of
// fold_convert_const_int_from_real of fold-const.cc.  Under -ftrapping-math,
// which the tree keeps, the fold of such a conversion stops, so GCC gives
// the -Woverflow of a constant only with -fno-trapping-math.  The rule reads
// the value itself, because the cast is undefined behavior.
bool is_out_of_range(tree type, tree constant) {
    REAL_VALUE_TYPE truncated;
    real_trunc(&truncated, VOIDmode, TREE_REAL_CST_PTR(constant));
    if (real_isnan(&truncated) || real_isinf(&truncated)) {
        return true;
    }
    REAL_VALUE_TYPE const lowest = real_value_from_int_cst(NULL_TREE, TYPE_MIN_VALUE(type));
    REAL_VALUE_TYPE const highest = real_value_from_int_cst(NULL_TREE, TYPE_MAX_VALUE(type));
    return real_less(&truncated, &lowest) || real_less(&highest, &truncated);
}

// The answer of warnings_for_convert_and_check of c-warn.cc for the folded
// operand FOLDED: an integer constant that does not fit (-Woverflow), a float
// constant out of range (is_out_of_range), and else the dispatch, which
// counts a float constant that is not a whole number.  An operand that
// overflowed gives no warning there, so it gives no line.
bool is_unsafe_conversion(tree type, tree folded) {
    while (TREE_CODE(folded) == COMPOUND_EXPR) {
        folded = TREE_OPERAND(folded, 1);
    }
    folded = tree_strip_any_location_wrapper(folded);
    if (TREE_OVERFLOW_P(folded)) {
        return false;
    }
    if (TREE_CODE(folded) == INTEGER_CST && is_integer_type(TREE_TYPE(folded))) {
        return !int_fits_type_p(folded, type);
    }
    if (TREE_CODE(folded) == REAL_CST && is_out_of_range(type, folded)) {
        return true;
    }
    return is_unsafe(type, folded, NULL_TREE, 0);
}

// True when the conversion of an unsigned value of INNER_TYPE to OUTER_TYPE
// keeps each value: an unsigned type of the same or more bits, or a signed
// type of more bits, such as the integer promotion of an unsigned char.
bool keeps_unsigned_value(tree outer_type, tree inner_type) {
    if (!is_integer_type(outer_type) || !is_integer_type(inner_type) || !TYPE_UNSIGNED(inner_type)) {
        return false;
    }
    return TYPE_UNSIGNED(outer_type) ? TYPE_PRECISION(outer_type) >= TYPE_PRECISION(inner_type)
                                     : TYPE_PRECISION(outer_type) > TYPE_PRECISION(inner_type);
}

// NODE with each SAVE_EXPR replaced by its operand, in a copy of each node
// that holds one, and NODE itself when it holds none.  A check of a
// sanitizer saves an operand of a shift or a division in a SAVE_EXPR, and
// fold_for_warn does not fold through it, so a shift of constants such as
// (~Bits{0}) >> 1 stays no constant.  The copy gives the fold the operation
// that the source spells, as the build with no sanitizer has it.  The walk
// changes no tree of the unit.  Complexity: linear in the nodes of NODE.
tree without_saves(tree node, int depth) {
    if (node == NULL_TREE || depth >= kTypeDepth) {
        return node;
    }
    if (TREE_CODE(node) == SAVE_EXPR) {
        return without_saves(TREE_OPERAND(node, 0), depth + 1);
    }
    if (!EXPR_P(node)) {
        return node;
    }
    tree copy = node;
    int const count = TREE_OPERAND_LENGTH(node);
    for (int index = 0; index < count; ++index) {
        tree operand = TREE_OPERAND(node, index);
        tree bare = without_saves(operand, depth + 1);
        if (bare != operand) {
            if (copy == node) {
                copy = copy_node(node);
            }
            TREE_OPERAND(copy, index) = bare;
        }
    }
    return copy;
}

// OPERAND through each location wrapper and each conversion of an unsigned
// value that keeps each value (keeps_unsigned_value).  The fold moves the
// conversion of a promotion out of a shift, as (int)(value >> 8).
tree strip_widening(tree operand) {
    for (int depth = 0; operand != NULL_TREE && depth < kTypeDepth; ++depth) {
        operand = tree_strip_any_location_wrapper(operand);
        if (!CONVERT_EXPR_P(operand) || TREE_OPERAND(operand, 0) == NULL_TREE
            || !keeps_unsigned_value(TREE_TYPE(operand), TREE_TYPE(TREE_OPERAND(operand, 0)))) {
            return operand;
        }
        operand = TREE_OPERAND(operand, 0);
    }
    return operand;
}

// The bits of the value of OPERAND when the value is not negative: the bits
// of an unsigned type, or of an unsigned value that the integer promotion
// widened into a signed type.  0 when the value can be negative.
unsigned unsigned_bits(tree operand) {
    operand = tree_strip_any_location_wrapper(operand);
    tree type = operand != NULL_TREE ? TREE_TYPE(operand) : NULL_TREE;
    if (!is_integer_type(type)) {
        return 0;
    }
    if (TYPE_UNSIGNED(type)) {
        return TYPE_PRECISION(type);
    }
    tree inner = CONVERT_EXPR_P(operand) ? TREE_OPERAND(operand, 0) : NULL_TREE;
    tree inner_type = inner != NULL_TREE ? TREE_TYPE(inner) : NULL_TREE;
    return keeps_unsigned_value(type, inner_type) ? TYPE_PRECISION(inner_type) : 0;
}

// True when FOLDED has a bound that TYPE holds (the bounds of the
// predicate): a right shift of an unsigned value by a constant, whose value
// has the bits of the value less the count, or a remainder of an unsigned
// value by a positive constant, whose value is less than the constant.  An
// unsigned value that the integer promotion widened counts as unsigned,
// because its value is not negative.
bool bound_fits(tree type, tree folded) {
    tree bounded = strip_widening(folded);
    if (bounded == NULL_TREE || (TREE_CODE(bounded) != RSHIFT_EXPR && TREE_CODE(bounded) != TRUNC_MOD_EXPR)) {
        return false;
    }
    unsigned const value_bits = unsigned_bits(TREE_OPERAND(bounded, 0));
    tree constant = tree_strip_any_location_wrapper(TREE_OPERAND(bounded, 1));
    if (value_bits == 0 || TREE_CODE(constant) != INTEGER_CST || tree_int_cst_sgn(constant) <= 0
        || !tree_fits_uhwi_p(constant)) {
        return false;
    }
    if (TREE_CODE(bounded) == RSHIFT_EXPR) {
        unsigned const target_bits = TYPE_PRECISION(type) - (TYPE_UNSIGNED(type) ? 0U : 1U);
        unsigned HOST_WIDE_INT const count = tree_to_uhwi(constant);
        return count < value_bits && value_bits - count <= target_bits;
    }
    tree largest = fold_build2(MINUS_EXPR, TREE_TYPE(constant), constant, build_one_cst(TREE_TYPE(constant)));
    return TREE_CODE(largest) == INTEGER_CST && int_fits_type_p(largest, type);
}

// ── The casts ───────────────────────────────────────────────────────────

// True when OPERAND is a pointer difference: the division of a
// POINTER_DIFF_EXPR by the size of the element, through conversions.
bool is_pointer_difference(tree operand) {
    for (int depth = 0; operand != NULL_TREE && depth < kTypeDepth; ++depth) {
        operand = tree_strip_any_location_wrapper(operand);
        switch (TREE_CODE(operand)) {
            case NOP_EXPR:
            case CONVERT_EXPR:
            case EXACT_DIV_EXPR:
                operand = TREE_OPERAND(operand, 0);
                continue;
            case POINTER_DIFF_EXPR:
                return true;
            default:
                return false;
        }
    }
    return false;
}

// The text of the line of the spelling place of LOCATION, and the index of
// its column, or no line when the file cache cannot read it.
struct SpelledLine {
    std::string text;
    std::size_t index = 0;
    bool is_read = false;
};

SpelledLine spelled_line_at(location_t location) {
    location_t const caret =
        linemap_resolve_location(line_table, get_pure_location(line_table, location), LRK_SPELLING_LOCATION, nullptr);
    expanded_location const at = expand_location(caret);
    SpelledLine line;
    if (at.file == nullptr || at.line <= 0 || at.column <= 0) {
        return line;
    }
    diagnostics::char_span const span = global_dc->get_file_cache().get_source_line(at.file, at.line);
    if (!span) {
        return line;
    }
    line.text.assign(span.get_buffer(), span.length());
    line.index = static_cast<std::size_t>(at.column - 1);
    line.is_read = line.index < line.text.size();
    return line;
}

bool is_name_byte(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || byte == '_';
}

constexpr std::string_view kStaticCast = "static_cast";

// The index after the template arguments that start at INDEX of TEXT, or
// INDEX when no '<' is there.  An argument list with no closing '>' on the
// line ends at the end of the line.
std::size_t after_template_arguments(std::string const& text, std::size_t index) {
    if (index >= text.size() || text[index] != '<') {
        return index;
    }
    for (int depth = 0; index < text.size(); ++index) {
        depth += text[index] == '<' ? 1 : text[index] == '>' ? -1 : 0;
        if (depth == 0) {
            return index + 1;
        }
    }
    return index;
}

// True when the source spells a cast at the caret of LOCATION (the explicit
// casts): the keyword static_cast, or the name of a type, with its scopes and
// its template arguments, before '(' or '{', which is a functional cast.  A
// call has its caret at '(', and an operation at its operator, so neither
// reads as a cast.  A line that the file cache cannot read counts as a cast,
// so the check fails closed.  Complexity: linear in the length of the line.
bool spells_cast_at(location_t location) {
    SpelledLine const line = spelled_line_at(location);
    if (!line.is_read) {
        return true;
    }
    std::string const& text = line.text;
    std::size_t index = line.index;
    if (text.compare(index, kStaticCast.size(), kStaticCast) == 0) {
        return true;
    }
    if (!is_name_byte(text[index])) {
        return false;
    }
    while (index < text.size() && (is_name_byte(text[index]) || text[index] == ':')) {
        ++index;
    }
    index = after_template_arguments(text, index);
    while (index < text.size() && text[index] == ' ') {
        ++index;
    }
    return index < text.size() && (text[index] == '(' || text[index] == '{');
}

// The text of the operand of the cast that the source spells at the caret of
// LINE (the folded casts): the text between the '(' after the keyword
// static_cast and its template argument, or after the name of the type of a
// functional cast, and the matching ')'.  Empty when the caret spells no
// such cast, or when the operand ends on a later line.  Complexity: linear in
// the length of the line.
std::string_view cast_operand_at(SpelledLine const& line) {
    std::string const& text = line.text;
    std::size_t index = line.index;
    if (text.compare(index, kStaticCast.size(), kStaticCast) == 0) {
        index += kStaticCast.size();
        while (index < text.size() && text[index] == ' ') {
            ++index;
        }
        if (index >= text.size() || text[index] != '<') {
            return {};
        }
    } else {
        while (index < text.size() && (is_name_byte(text[index]) || text[index] == ':')) {
            ++index;
        }
    }
    index = after_template_arguments(text, index);
    while (index < text.size() && text[index] == ' ') {
        ++index;
    }
    if (index == line.index || index >= text.size() || text[index] != '(') {
        return {};
    }
    std::size_t const start = index + 1;
    for (int depth = 0; index < text.size(); ++index) {
        depth += text[index] == '(' ? 1 : text[index] == ')' ? -1 : 0;
        if (depth == 0) {
            return std::string_view(text).substr(start, index - start);
        }
    }
    return {};
}

// TEXT with no space at its start and its end, and with no parentheses
// around all of it.
std::string_view without_parentheses(std::string_view text) {
    for (int depth = 0; depth < kTypeDepth; ++depth) {
        while (!text.empty() && text.front() == ' ') {
            text.remove_prefix(1);
        }
        while (!text.empty() && text.back() == ' ') {
            text.remove_suffix(1);
        }
        if (text.size() < 2 || text.front() != '(' || text.back() != ')') {
            break;
        }
        text = text.substr(1, text.size() - 2);
    }
    return text;
}

// The value of the digit BYTE in base 16, or -1.
int digit_value(char byte) {
    if (byte >= '0' && byte <= '9') {
        return byte - '0';
    }
    if (byte >= 'a' && byte <= 'f') {
        return byte - 'a' + 10;
    }
    if (byte >= 'A' && byte <= 'F') {
        return byte - 'A' + 10;
    }
    return -1;
}

// An integer literal that the source spells, with a minus sign and
// parentheses (the folded casts): its magnitude, its sign, its base, and the
// rank and the sign of its suffix.  The rank is 0 with no suffix of length, 1
// for l or z, and 2 for ll.
struct SpelledLiteral {
    unsigned HOST_WIDE_INT magnitude = 0;
    int rank = 0;
    bool is_negative = false;
    bool is_unsigned = false;
    bool is_decimal = true;
    bool is_read = false;
};

// The integer literal that TEXT spells in full, or a literal that is not
// read: a decimal, octal, hexadecimal or binary literal with digit
// separators and a suffix of u, l, ll or z.  A float literal, a character
// literal, a name and an expression of more than one literal are not read.
// Complexity: linear in the length of TEXT.
SpelledLiteral spelled_literal(std::string_view text) {
    SpelledLiteral literal;
    text = without_parentheses(text);
    if (!text.empty() && text.front() == '-') {
        literal.is_negative = true;
        text = without_parentheses(text.substr(1));
    }
    if (text.empty() || text.front() < '0' || text.front() > '9') {
        return SpelledLiteral{};
    }
    unsigned base = 10;
    if (text.size() > 1 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        text.remove_prefix(2);
    } else if (text.size() > 1 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B')) {
        base = 2;
        text.remove_prefix(2);
    } else if (text[0] == '0') {
        base = 8;
    }
    literal.is_decimal = base == 10;
    std::size_t index = 0;
    for (; index < text.size(); ++index) {
        if (text[index] == '\'') {
            continue;
        }
        int const digit = digit_value(text[index]);
        if (digit < 0 || static_cast<unsigned>(digit) >= base) {
            break;
        }
        if (literal.magnitude > (HOST_WIDE_INT_M1U - static_cast<unsigned>(digit)) / base) {
            return SpelledLiteral{};
        }
        literal.magnitude = literal.magnitude * base + static_cast<unsigned>(digit);
        literal.is_read = true;
    }
    std::string suffix;
    for (char const byte : text.substr(index)) {
        suffix += byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte;
    }
    if (!suffix.empty() && (suffix.front() == 'u' || suffix.back() == 'u')) {
        literal.is_unsigned = true;
        suffix.erase(suffix.front() == 'u' ? 0 : suffix.size() - 1, 1);
    }
    if (suffix == "l" || suffix == "z") {
        literal.rank = 1;
    } else if (suffix == "ll") {
        literal.rank = 2;
    } else if (!suffix.empty()) {
        return SpelledLiteral{};
    }
    return literal;
}

// The chain of casts that the source spells at the caret of a line, down to
// an integer literal (the folded casts): the literal, and the index in the
// line of the innermost cast.
struct CastChain {
    SpelledLiteral literal;
    std::size_t inner = 0;
};

// The chain of casts at the caret of LINE: the operand of each cast, through
// parentheses, until an integer literal.  A chain with no literal at its end
// is not read.  Complexity: linear in the length of the line for each cast.
CastChain spelled_chain(SpelledLine line) {
    for (int depth = 0; depth < kTypeDepth; ++depth) {
        std::string_view const operand = cast_operand_at(line);
        if (operand.empty()) {
            return CastChain{};
        }
        CastChain chain{spelled_literal(operand), line.index};
        if (chain.literal.is_read) {
            return chain;
        }
        std::string_view const bare = without_parentheses(operand);
        if (bare.empty()) {
            return CastChain{};
        }
        line.index = static_cast<std::size_t>(bare.data() - line.text.data());
    }
    return CastChain{};
}

// The standard integer type of RANK (int, long or long long) with the sign
// IS_UNSIGNED.
tree standard_type(int rank, bool is_unsigned) {
    switch (rank) {
        case 0:
            return is_unsigned ? unsigned_type_node : integer_type_node;
        case 1:
            return is_unsigned ? long_unsigned_type_node : long_integer_type_node;
        default:
            return is_unsigned ? long_long_unsigned_type_node : long_long_integer_type_node;
    }
}

// The type of LITERAL by the rules of C++ for an integer literal: the first
// type of its list that holds MAGNITUDE.  A decimal literal with no u takes
// only a signed type.  Null when no type holds it.
tree literal_type(SpelledLiteral const& literal, tree magnitude) {
    for (int rank = literal.rank; rank < 3; ++rank) {
        if (!literal.is_unsigned && int_fits_type_p(magnitude, standard_type(rank, false))) {
            return standard_type(rank, false);
        }
        if ((literal.is_unsigned || !literal.is_decimal) && int_fits_type_p(magnitude, standard_type(rank, true))) {
            return standard_type(rank, true);
        }
    }
    return NULL_TREE;
}

// The type of a cast that turned CONSTANT into VALUE of the type WRAPPED
// (the folded casts): WRAPPED when it gives VALUE.  A conversion that keeps
// each value can widen the result of the cast, as the return of
// static_cast<std::uint8_t>(300) from a function of type int.  Then the type
// is the widest standard integer type narrower than WRAPPED that gives
// VALUE, the unsigned type first.  Null when no such type gives VALUE.
tree folded_cast_type(tree wrapped, tree constant, tree value) {
    if (tree_int_cst_equal(fold_convert(wrapped, constant), value)) {
        return wrapped;
    }
    tree const types[] = {long_unsigned_type_node, long_integer_type_node,   unsigned_type_node,
                          integer_type_node,       short_unsigned_type_node, short_integer_type_node,
                          unsigned_char_type_node, signed_char_type_node};
    for (tree const type : types) {
        if (TYPE_PRECISION(type) < TYPE_PRECISION(wrapped)
            && tree_int_cst_equal(fold_convert(wrapped, fold_convert(type, constant)), value)) {
            return type;
        }
    }
    return NULL_TREE;
}

// The index in LINE of the cast that the source spells right before the
// index of LINE: the keyword static_cast before the '(' after its closing
// '>', or the name of a type before '(', which is a functional cast.  npos
// when the source spells no cast there.  Complexity: linear in the length of
// the line.
std::size_t cast_start_before(SpelledLine const& line) {
    std::string const& text = line.text;
    std::size_t index = line.index;
    auto const skip_spaces_back = [&text, &index] {
        while (index > 0 && text[index - 1] == ' ') {
            --index;
        }
    };
    skip_spaces_back();
    if (index == 0 || (text[index - 1] != '(' && text[index - 1] != '{')) {
        return std::string::npos;
    }
    --index;
    skip_spaces_back();
    if (index > 0 && text[index - 1] == '>') {
        for (int depth = 0; index > 0; --index) {
            depth += text[index - 1] == '>' ? 1 : text[index - 1] == '<' ? -1 : 0;
            if (depth == 0) {
                --index;
                break;
            }
        }
        bool const is_static_cast = index >= kStaticCast.size()
                                 && text.compare(index - kStaticCast.size(), kStaticCast.size(), kStaticCast) == 0;
        return is_static_cast ? index - kStaticCast.size() : std::string::npos;
    }
    std::size_t const end = index;
    while (index > 0 && is_name_byte(text[index - 1])) {
        --index;
    }
    std::string_view const word(text.data() + index, end - index);
    bool const is_name =
        !word.empty() && word != "return" && word != "if" && word != "while" && word != "switch" && word != "for";
    return is_name ? index : std::string::npos;
}

// True when the source spells a cast right before the start of the operand
// at LOCATION (cast_start_before).  A cast of a pointer difference keeps the
// place of the difference, so the text before the difference tells the cast
// (is_pointer_difference).  A line that the file cache cannot read counts as
// a cast.
bool spells_cast_before(location_t location) {
    SpelledLine const line = spelled_line_at(get_start(location));
    return !line.is_read || cast_start_before(line) != std::string::npos;
}

// The place of the cast that the source spells right before the start of the
// operand at LOCATION: the place of the start of the operand with the column
// of the cast (cast_start_before), or an empty place.
Place spelled_cast_place(location_t location) {
    location_t const start = get_start(location);
    SpelledLine const line = spelled_line_at(start);
    std::size_t const column = line.is_read ? cast_start_before(line) : std::string::npos;
    Place place = column != std::string::npos ? place_of(start, Scope::quarantine) : Place{};
    if (place.file != nullptr) {
        place.column = static_cast<int>(column) + 1;
    }
    return place;
}

// The state of one walk: the conversions of the offset of each pointer sum
// (the offsets), the place of each conversion that a check of a sanitizer
// holds and the inner conversions of such a chain (the checks), and the
// folded initializers that the walk does not enter (folded_variables).
struct CastWalk {
    hash_set<tree> offsets;
    std::unordered_map<tree, location_t> places;
    hash_set<tree> inner;
    hash_set<tree> skipped;
};

// The variables whose initializer the front end folded, by DECL_UID, which
// no collection reuses (the walks).  The walk of the body reads no
// initializer of such a variable: not its DECL_EXPR, not an INIT_EXPR that
// stores a part of it, and not its DECL_INITIAL in the variables of its
// BIND_EXPR.  The event gave the tree before the fold, and the fold makes
// conversions of its own, such as the unsigned range test that replaces a
// chain of compares, and it drops the place of the operand of a cast.
std::unordered_set<unsigned> folded_variables;

// True when NODE is a call that a sanitizer adds: a call of an internal
// function, such as .UBSAN_BOUNDS, or of a builtin of a sanitizer, such as
// __builtin___ubsan_handle_shift_out_of_bounds_abort.
bool is_sanitizer_call(tree node) {
    if (TREE_CODE(node) != CALL_EXPR) {
        return false;
    }
    if (CALL_EXPR_FN(node) == NULL_TREE) {
        return true;
    }
    tree callee = get_callee_fndecl(node);
    if (callee == NULL_TREE || !fndecl_built_in_p(callee, BUILT_IN_NORMAL) || DECL_NAME(callee) == NULL_TREE) {
        return false;
    }
    std::string_view const name = IDENTIFIER_POINTER(DECL_NAME(callee));
    for (std::string_view const prefix : {"__builtin___ubsan_", "__builtin___asan_", "__builtin___tsan_"}) {
        if (name.substr(0, prefix.size()) == prefix) {
            return true;
        }
    }
    return false;
}

// True when NODE is a check that -fsanitize=undefined adds: a conditional of
// no value whose arm calls a builtin of the sanitizer.  Its condition can
// convert an operand, as the check of a shift converts the count to an
// unsigned type, and computes no value of the program.
bool is_sanitizer_check(tree node) {
    if (TREE_CODE(node) != COND_EXPR || !VOID_TYPE_P(TREE_TYPE(node))) {
        return false;
    }
    for (int index = 1; index < 3; ++index) {
        tree arm = TREE_OPERAND(node, index);
        for (int depth = 0; arm != NULL_TREE && depth < kTypeDepth; ++depth) {
            if (is_sanitizer_call(arm)) {
                return true;
            }
            if (TREE_CODE(arm) != COMPOUND_EXPR) {
                break;
            }
            arm = is_sanitizer_call(TREE_OPERAND(arm, 0)) ? TREE_OPERAND(arm, 0) : TREE_OPERAND(arm, 1);
        }
    }
    return false;
}

// The variable at the base of TARGET through members and elements, or null.
tree base_variable(tree target) {
    for (int depth = 0; target != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (VAR_P(target)) {
            return target;
        }
        if (TREE_CODE(target) != COMPONENT_REF && TREE_CODE(target) != ARRAY_REF) {
            return NULL_TREE;
        }
        target = TREE_OPERAND(target, 0);
    }
    return NULL_TREE;
}

// True when NODE gives the folded initializer of a variable of
// folded_variables: its DECL_EXPR, or an INIT_EXPR that stores a part of it.
bool is_folded_initializer(tree node) {
    tree variable = NULL_TREE;
    if (TREE_CODE(node) == DECL_EXPR) {
        variable = DECL_EXPR_DECL(node);
    } else if (TREE_CODE(node) == INIT_EXPR) {
        variable = base_variable(TREE_OPERAND(node, 0));
    }
    return variable != NULL_TREE && VAR_P(variable) && folded_variables.count(DECL_UID(variable)) != 0;
}

// The place of the conversion NODE: its own location, or the location of the
// check of a sanitizer that holds it (the checks), or UNKNOWN_LOCATION.
location_t place_of_conversion(tree node, const CastWalk& walk) {
    auto found = walk.places.find(node);
    if (found != walk.places.end()) {
        return found->second;
    }
    return EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : UNKNOWN_LOCATION;
}

// True when OPERAND is a pointer difference with a cast that the source
// spells right before it (spells_cast_before).  The cast keeps the place of
// the difference, and the fold of the offset of a pointer sum gives it the
// place of the sum, so only the text before the difference tells the cast.
bool is_spelled_difference(tree operand) {
    location_t const operand_location = EXPR_P(operand) ? EXPR_LOCATION(operand) : UNKNOWN_LOCATION;
    return operand_location != UNKNOWN_LOCATION && is_pointer_difference(operand)
        && spells_cast_before(operand_location);
}

// True when a conversion at LOCATION of an operand at OPERAND_PLACE is one
// that the source spells (the explicit casts): its place is not the place of
// its operand, and the source spells a cast there, or it converts a pointer
// difference with a cast before it (is_spelled_difference).
bool is_explicit(location_t location, location_t operand_place, tree operand) {
    if (location == UNKNOWN_LOCATION) {
        return false;
    }
    return (location != operand_place && spells_cast_at(location)) || is_spelled_difference(operand);
}

// True when NODE is a conversion between two number types.
bool is_number_conversion(tree node) {
    return CONVERT_EXPR_P(node) || TREE_CODE(node) == FIX_TRUNC_EXPR || TREE_CODE(node) == FLOAT_EXPR;
}

// True when the conversion NODE has no place of its own: no location, or the
// location of its operand, which the conversion takes when a cast pushes it
// into a COMPOUND_EXPR (convert_to_integer_1).
bool has_no_own_place(tree node) {
    if (!EXPR_HAS_LOCATION(node)) {
        return true;
    }
    tree operand = TREE_OPERAND(node, 0);
    return operand != NULL_TREE && EXPR_P(operand) && EXPR_HAS_LOCATION(operand)
        && EXPR_LOCATION(operand) == EXPR_LOCATION(node);
}

// Notes the place of the conversions that the COMPOUND_EXPR NODE of a check
// gives (the checks).  A check of a sanitizer puts a division, a remainder, a
// shift or a conversion of a float into COMPOUND_EXPR (CHECK, VALUE), in the
// form of a call of the runtime or of a trap.  A cast of such a value pushes
// its conversion into the COMPOUND_EXPR, where the conversion has no place or
// the place of its operand, and the cast gives its own place to the
// COMPOUND_EXPR.  Nested casts, such as
// static_cast<std::byte>(static_cast<std::uint8_t>(word >> shift)), push each
// conversion in, so each conversion with no place of its own on the chain of
// VALUE takes the place of the COMPOUND_EXPR, which is the place of the outer
// cast.  An inner conversion of the chain counts at the place of its own cast
// in the text (the places), so the walk notes it in inner.
void note_check(tree node, CastWalk& walk) {
    if (!EXPR_HAS_LOCATION(node)) {
        return;
    }
    tree value = TREE_OPERAND(node, 1);
    bool is_outer = true;
    for (int depth = 0; value != NULL_TREE && depth < kTypeDepth; ++depth) {
        // The COMPOUND_EXPR of a check of an operation, such as a division,
        // has the place of the operation, and the chain goes through it.
        if (TREE_CODE(value) == COMPOUND_EXPR) {
            value = TREE_OPERAND(value, 1);
            continue;
        }
        if (!is_number_conversion(value) || !has_no_own_place(value)) {
            return;
        }
        walk.places.emplace(value, EXPR_LOCATION(node));
        if (!is_outer) {
            walk.inner.add(value);
        }
        is_outer = false;
        value = TREE_OPERAND(value, 0);
    }
}

// The operand of a conversion through each COMPOUND_EXPR of a check, and
// its place: the location of the operand, or of the innermost COMPOUND_EXPR
// with a location on the way to it, which a cast gave its place (the checks).
struct Operand {
    tree value = NULL_TREE;
    location_t place = UNKNOWN_LOCATION;
};

Operand operand_of(tree node) {
    Operand operand{TREE_OPERAND(node, 0), UNKNOWN_LOCATION};
    for (int depth = 0; operand.value != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (EXPR_P(operand.value) && EXPR_HAS_LOCATION(operand.value)) {
            operand.place = EXPR_LOCATION(operand.value);
        }
        if (TREE_CODE(operand.value) != COMPOUND_EXPR) {
            break;
        }
        operand.value = TREE_OPERAND(operand.value, 1);
    }
    return operand;
}

// Puts each conversion of the offset of the pointer sum NODE into the
// offsets of WALK: the conversion of the index, through the product by the
// size of the element and a negation.
void note_offset(tree node, CastWalk& walk) {
    tree offset = TREE_OPERAND(node, 1);
    for (int depth = 0; offset != NULL_TREE && depth < kTypeDepth; ++depth) {
        offset = tree_strip_any_location_wrapper(offset);
        switch (TREE_CODE(offset)) {
            case NOP_EXPR:
            case CONVERT_EXPR:
                walk.offsets.add(offset);
                offset = TREE_OPERAND(offset, 0);
                continue;
            case MULT_EXPR:
            case NEGATE_EXPR:
                offset = TREE_OPERAND(offset, 0);
                continue;
            default:
                return;
        }
    }
}

// The kind of an unsafe cast of a value of SOURCE into the integer type
// TARGET.
Kind kind_of(tree target, tree source) {
    if (SCALAR_FLOAT_TYPE_P(source)) {
        return Kind::narrowing_float_to_integer;
    }
    return TYPE_PRECISION(target) < TYPE_PRECISION(source) ? Kind::narrowing_width_cut : Kind::narrowing_sign_change;
}

// True when a value of the enumeration SOURCE can change in TARGET: by the
// bits and the sign of the type of the enumeration (the kinds).  A constant
// counts by its value.
bool is_unsafe_enumeration(tree target, tree source, tree folded) {
    if (TREE_CODE(folded) == INTEGER_CST) {
        return !int_fits_type_p(folded, target);
    }
    unsigned const source_bits = TYPE_PRECISION(source);
    unsigned const target_bits = TYPE_PRECISION(target);
    if (target_bits < source_bits) {
        return true;
    }
    if (TYPE_UNSIGNED(target) && !TYPE_UNSIGNED(source)) {
        return true;
    }
    return target_bits == source_bits && TYPE_UNSIGNED(target) != TYPE_UNSIGNED(source);
}

// The text of the source of a cast: its type, an enumeration, or a pointer
// difference.
std::string source_text(tree source, bool is_difference) {
    std::string const text = type_text(TYPE_MAIN_VARIANT(source));
    if (is_difference) {
        return "a pointer difference of type " + text;
    }
    return TREE_CODE(source) == ENUMERAL_TYPE ? "the enumeration " + text : text;
}

// A conversion NODE of the walk (the casts).
void check_conversion(tree node, CastWalk& walk) {
    tree target = TREE_TYPE(node);
    Operand const operand_place = operand_of(node);
    tree const operand = operand_place.value;
    if (!is_integer_type(target) || operand == NULL_TREE || operand == error_mark_node) {
        return;
    }
    tree source = TREE_TYPE(operand);
    if (source == NULL_TREE
        || (!is_integer_type(source) && TREE_CODE(source) != ENUMERAL_TYPE && !SCALAR_FLOAT_TYPE_P(source))) {
        return;
    }
    // A cast that a macro of a library spells, such as WIFSIGNALED, is a cast
    // of the library.
    location_t const location = place_of_conversion(node, walk);
    if (location == UNKNOWN_LOCATION || in_library_file_at(location)) {
        return;
    }
    if (!is_explicit(location, operand_place.place, operand)) {
        return;
    }
    // The offset of a pointer sum converts its index to sizetype, or to the
    // type of the width of sizetype, and a fold can merge that conversion
    // with a cast of the index.  A cast that the source spells names its type
    // through a typedef, such as std::size_t, or it stands before a pointer
    // difference.
    if (walk.offsets.contains(node) && (target == sizetype || TYPE_MAIN_VARIANT(target) == target)
        && !is_spelled_difference(operand)) {
        return;
    }
    bool const is_difference = is_pointer_difference(operand);
    // fold_for_warn keeps the location wrapper of a constant, such as the
    // float literal of static_cast<int>(3.0e10), and the predicate reads the
    // constant in it.
    tree folded = fold_for_warn(without_saves(operand, 0));
    if (folded == NULL_TREE || folded == error_mark_node) {
        return;
    }
    folded = tree_strip_any_location_wrapper(folded);
    bool const is_unsafe_cast = TREE_CODE(source) == ENUMERAL_TYPE
                                  ? is_unsafe_enumeration(target, source, folded)
                                  : is_unsafe_conversion(target, folded) && !bound_fits(target, folded);
    if (!is_unsafe_cast) {
        return;
    }
    // The line counts at its cast (the places).  A conversion with no place of
    // its own takes the place of the cast from the text before its operand.
    bool const has_own_place = !walk.inner.contains(node) && location != operand_place.place;
    Place place = has_own_place ? place_of(location, Scope::quarantine) : Place{};
    if (place.file == nullptr && operand_place.place != UNKNOWN_LOCATION) {
        place = spelled_cast_place(operand_place.place);
    }
    if (place.file == nullptr) {
        place = place_of(operand_place.place != UNKNOWN_LOCATION ? operand_place.place : location, Scope::quarantine);
    }
    if (!counts_in_unit(place)) {
        return;
    }
    add_finding(kind_of(target, source), nullptr, place,
                type_text(TYPE_MAIN_VARIANT(target)) + " from " + source_text(source, is_difference));
}

// A location wrapper NODE of the walk (the folded casts).  The front end
// folds a cast of an integer constant while it parses, and it wraps the
// converted value in a location wrapper with the place of the cast.  When
// the source spells an integer literal as the operand of that cast, or of a
// chain of casts there, the walk reads the literal from the text, and the
// line counts when the chain changed its value.  The type of the wrapper
// must give the value from the literal, or a narrower type must (the type of
// the cast), so a text that is not the operand gives no line.  A line that
// the file cache cannot read gives no line here, because the value of the
// literal is in the text only.
void check_folded_cast(tree node) {
    tree const value = TREE_OPERAND(node, 0);
    tree const wrapped = TREE_TYPE(node);
    location_t const location = EXPR_LOCATION(node);
    if (TREE_CODE(value) != INTEGER_CST || !is_integer_type(wrapped) || location == UNKNOWN_LOCATION
        || in_library_file_at(location)) {
        return;
    }
    SpelledLine const line = spelled_line_at(location);
    CastChain const chain = line.is_read ? spelled_chain(line) : CastChain{};
    SpelledLiteral const& literal = chain.literal;
    if (!literal.is_read) {
        return;
    }
    tree const magnitude = build_int_cstu(long_long_unsigned_type_node, literal.magnitude);
    tree const source = literal_type(literal, magnitude);
    if (source == NULL_TREE) {
        return;
    }
    tree constant = fold_convert(source, magnitude);
    if (literal.is_negative) {
        constant = fold_build1(NEGATE_EXPR, source, constant);
    }
    if (TREE_CODE(constant) != INTEGER_CST || tree_int_cst_equal(constant, value)) {
        return;
    }
    tree const target = folded_cast_type(wrapped, constant, value);
    if (target == NULL_TREE) {
        return;
    }
    // The cast of the wrapper changed the value when its type gives it, and
    // else an inner cast of the chain did, which counts at the innermost cast.
    Place place = place_of(location, Scope::quarantine);
    if (target != wrapped && place.file != nullptr) {
        place.column = static_cast<int>(chain.inner) + 1;
    }
    if (!counts_in_unit(place)) {
        return;
    }
    add_finding(kind_of(target, source), nullptr, place,
                type_text(TYPE_MAIN_VARIANT(target)) + " from " + type_text(source));
}

// The callback of cp_walk_tree.  A node comes before its operands, so a
// pointer sum notes its offset before the walk reaches the conversions in it.
tree visit_cast(tree* node_pointer, int* walk_subtrees, void* data) {
    tree node = *node_pointer;
    auto& walk = *static_cast<CastWalk*>(data);
    if (node == NULL_TREE) {
        return NULL_TREE;
    }
    if (TYPE_P(node) || walk.skipped.contains(node)) {
        *walk_subtrees = 0;
        return NULL_TREE;
    }
    switch (TREE_CODE(node)) {
        case BIND_EXPR:
            // The walk reads the initializer of each variable of the block
            // here, before the DECL_EXPR of the variable.
            for (tree variable = BIND_EXPR_VARS(node); variable != NULL_TREE; variable = DECL_CHAIN(variable)) {
                if (VAR_P(variable) && DECL_INITIAL(variable) != NULL_TREE
                    && folded_variables.count(DECL_UID(variable)) != 0) {
                    walk.skipped.add(DECL_INITIAL(variable));
                }
            }
            break;
        case SIZEOF_EXPR:
        case ALIGNOF_EXPR:
        case NOEXCEPT_EXPR:
        case REQUIRES_EXPR:
        case STATIC_ASSERT:
            *walk_subtrees = 0;
            break;
        case POINTER_PLUS_EXPR:
            note_offset(node, walk);
            break;
        case COMPOUND_EXPR:
            note_check(node, walk);
            break;
        case CALL_EXPR:
            if (is_sanitizer_call(node)) {
                *walk_subtrees = 0;
            }
            break;
        case COND_EXPR:
            if (is_sanitizer_check(node)) {
                *walk_subtrees = 0;
            }
            break;
        case DECL_EXPR:
        case INIT_EXPR:
            if (is_folded_initializer(node)) {
                *walk_subtrees = 0;
            }
            break;
        case NOP_EXPR:
        case CONVERT_EXPR:
        case FIX_TRUNC_EXPR:
            check_conversion(node, walk);
            break;
        case NON_LVALUE_EXPR:
            if (location_wrapper_p(node)) {
                check_folded_cast(node);
            }
            break;
        default:
            break;
    }
    return NULL_TREE;
}

// True when a cast of the body of FUNCTION, or of an initializer at LOCATION
// with no function, can count in this unit (the places), and FUNCTION is no
// door (the doors).
bool is_read_here(tree function, location_t location) {
    Place place = place_of(function != NULL_TREE ? DECL_SOURCE_LOCATION(function) : location, Scope::quarantine);
    if (!counts_in_unit(place)) {
        return false;
    }
    if (function == NULL_TREE || !function_carries_base_annotation(function, names.narrowing_door, names.core)) {
        return true;
    }
    return place.file_class != FileClass::base;
}

// The walk of the casts of ROOT.  Complexity: linear in the nodes of ROOT,
// and the predicate for each conversion between two number types.
void walk_casts(tree root) {
    CastWalk walk;
    cp_walk_tree_without_duplicates(&root, visit_cast, &walk);
}

void on_pre_genericize(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    // A clone of a constructor or a destructor gets a second event on a copy
    // of a body that cp_genericize lowered.
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_SAVED_TREE(function) == NULL_TREE
        || DECL_CLONED_FUNCTION_P(function) || !is_read_here(function, UNKNOWN_LOCATION)) {
        return;
    }
    walk_casts(DECL_SAVED_TREE(function));
}

// PLUGIN_FOLDED_INITIALIZER (the walks).  The event comes while the front end
// parses or instantiates the function current_function_decl, or a variable of
// namespace scope.  A pattern of a template keeps its initializer, so the
// event of a template is no initializer that a program runs.
void on_folded_initializer(void* gcc_data, void*) {
    const auto* data = static_cast<const plugin_folded_initializer_data*>(gcc_data);
    if (data == nullptr || data->original == NULL_TREE || data->original == error_mark_node || processing_template_decl
        || !is_read_here(current_function_decl, data->location)) {
        return;
    }
    walk_casts(data->original);
    if (data->kind == PLUGIN_FOLDED_VARIABLE && data->object != NULL_TREE && VAR_P(data->object)) {
        folded_variables.insert(DECL_UID(data->object));
    }
}

}  // namespace

void register_narrowing_cast(const char* plugin_name) {
    names.core = get_identifier("core");
    names.narrowing_door = get_identifier("narrowing_door");
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize, nullptr);
    register_callback(plugin_name, PLUGIN_FOLDED_INITIALIZER, on_folded_initializer, nullptr);
}

}  // namespace crucible_plugin
