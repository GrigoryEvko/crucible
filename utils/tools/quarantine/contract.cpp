// The contract rule of the tree.
//
// A P2900 contract specifier (`pre` or `post` on a function declaration) is
// not permitted, and CRUCIBLE_PRE and CRUCIBLE_POST of foundation/contracts/
// replace it.  GCC 16 does not keep the specifier of a template in a header
// unit or a precompiled header, and a constant evaluation can ignore the
// specifier (misc/GUIDE.md section XII).  The rule applies to each file under the
// source root, of each class.  Each specifier that no region opts out is an
// error, in each mode.
//
// Hooks
//     PLUGIN_FINISH_DECL     each declaration outside a template, also a
//                            local one.
//     PLUGIN_FINISH_PARSE_FUNCTION
//                            each function definition, also a template, a
//                            lambda and a member of a local class.
//     the end of the parse   the walk of the declarations (DeclarationWalk of
//                            declaration.cpp) reads each namespace for this
//                            rule too, also a library namespace that a file
//                            under the root opens again, and it gives each
//                            function of a file under the root to
//                            check_contracts.  It finds a template and a
//                            member of a class template that has no
//                            definition.
//
// The rule cannot see a specifier in a preprocessor arm that the unit does not
// compile, or on a member function of a local class in a template when the
// class declares the function and does not define it.  The rule contract-form
// (utils/assay/guard/engines/tsast/contract_form.py) reads the parse tree of
// each tracked file, and it finds these specifiers too.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// One contract specifier.  The spelling location decides whether the rule
// applies, and one finding stays for each spelling: a template and its
// instantiations share the specifier, and so do the uses of one macro.
void record_contract(bool is_precondition, location_t location) {
    if (location == UNKNOWN_LOCATION || location <= BUILTINS_LOCATION || in_library_file_at(location)) {
        return;
    }
    location_t spelled = linemap_resolve_location(line_table, location, LRK_SPELLING_LOCATION, nullptr);
    expanded_location where = expand_location(spelled);
    if (where.file == nullptr) {
        return;
    }
    const FileEntry& entry = classify_file(where.file);
    if (entry.file_class == FileClass::outside) {
        return;
    }
    std::string key = std::string(kind_name(Kind::contract_specifier)) + ' ' + entry.relative + ':'
                    + std::to_string(where.line) + ':' + std::to_string(where.column);
    if (!state.finding_keys.insert(key).second) {
        return;
    }
    Finding finding;
    finding.kind = Kind::contract_specifier;
    finding.file = &entry;
    finding.line = where.line;
    finding.column = where.column;
    finding.spelling = location;
    finding.entity = is_precondition ? "pre" : "post";
    state.findings.push_back(std::move(finding));
}

}  // namespace

// Each contract specifier of a function.  The front end keeps the specifiers
// of a declaration in a table of its own, and each node of the list holds one
// PRECONDITION_STMT or POSTCONDITION_STMT.
void check_contracts(tree decl) {
    if (decl != NULL_TREE && TREE_CODE(decl) == TEMPLATE_DECL) {
        decl = DECL_TEMPLATE_RESULT(decl);
    }
    if (decl == NULL_TREE || TREE_CODE(decl) != FUNCTION_DECL) {
        return;
    }
    for (tree specifier = get_fn_contract_specifiers(decl); specifier != NULL_TREE; specifier = TREE_CHAIN(specifier)) {
        if (TREE_CODE(specifier) != TREE_LIST || TREE_VALUE(specifier) == NULL_TREE
            || TREE_CODE(TREE_VALUE(specifier)) != TREE_LIST) {
            continue;
        }
        tree statement = CONTRACT_STATEMENT(specifier);
        if (statement == NULL_TREE || !CONTRACT_CONDITION_P(statement)) {
            continue;
        }
        location_t location = EXPR_LOCATION(statement);
        record_contract(PRECONDITION_P(statement),
                        location != UNKNOWN_LOCATION ? location : DECL_SOURCE_LOCATION(decl));
    }
}

namespace {

void on_finish_decl(void* gcc_data, void*) { check_contracts(static_cast<tree>(gcc_data)); }

void on_finish_parse_function(void* gcc_data, void*) { check_contracts(static_cast<tree>(gcc_data)); }

}  // namespace

// The diagnostic of one contract specifier that no region opts out.
void report_contract(const Finding& finding) {
    bool is_precondition = finding.entity == "pre";
    error_at(finding.spelling, "the %qs contract specifier is not permitted in this tree: write %<%s%> of %<%s%> %s",
             finding.entity.c_str(), is_precondition ? "CRUCIBLE_PRE(condition)" : "CRUCIBLE_POST(result, condition)",
             is_precondition ? "foundation/contracts/Pre.h" : "foundation/contracts/Post.h",
             is_precondition ? "as the first statement of the function body" : "before each return statement");
    inform(finding.spelling,
           "GCC 16 does not keep the contract specifier of a template in a header unit or in a precompiled "
           "header, and a constant evaluation can ignore the specifier (misc/GUIDE.md section XII)");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

// Registers the hooks of the contract rule.
void register_contract_rule(const char* plugin_name) {
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_decl, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_PARSE_FUNCTION, on_finish_parse_function, nullptr);
}

}  // namespace crucible_plugin
