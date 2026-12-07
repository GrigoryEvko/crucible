// The family specialization home: each specialization of a template of the
// tree stands in the home of its template.  C++ has no orphan rule, so each
// unit can specialize each template that it can name.  A specialization of a
// trait in a different file changes what each gate that reads the trait
// admits.  The rule specialization-home closes that route for each template
// of the tree.  A type extends the base with the members of its own
// definition, such as the niche protocol of foundation/core/Choice.h and the
// word protocol of foundation/core/Atomic.h, and with an overload beside its
// own definition, so no template of the tree is open to a different file.
//
// Templates
//     Each class template, variable template and function template whose
//     home stands in a file of the source root or of the build directory.  A
//     template of a header outside the root, such as std::tuple_size, is no
//     template of the rule, and neither is a template of a host file or of a
//     kernel file.  A template that a home row of the rule table governs is a
//     template of the rule home (home.cpp, the rows), and the rule home gives
//     this rule each other template (home.cpp, the templates with no row).
//     An explicit specialization of a function template can give the function
//     a different body, such as one with no bounds check, and it is a friend
//     of each class that befriends the template.  So a function template
//     stays in its home as a class template does, also when a home row
//     governs it, and also with a marker or a brand that the file of the
//     specialization defines.
//
// Home
//     The home of a template is the file that defines it, or the file of its
//     first declaration when the unit does not define it.  The check file of a
//     header, test/layer/checks/LAYER/PATH.cpp, stands where
//     include/LAYER/PATH.h stands (home.cpp, the place).
//
// Sites
//     The family home reads the sites of a template (home.cpp, the sites):
//     each explicit and each partial specialization on its lists, each
//     explicit specialization of a member of an implicit instantiation, and
//     each explicit specialization of a function template.  The place of a
//     site is the expansion point of its location.
//
// Forward declaration
//     A unit can declare a template before the header that declares it.  The
//     plugin gets no event for the declaration in the header.  GCC moves the
//     place of a class template to its definition, so a forward declaration
//     moves the home of a class template only when no unit defines it.  Then
//     each specialization in the header stands outside that home, so the unit
//     still gives the kind specialization.  Only a class template whose
//     header holds no specialization and no definition escapes, and a gate
//     cannot read such a template, because each use of it is incomplete.
//     GCC keeps the place of the first declaration of a variable template,
//     also after its definition, so a forward declaration moves its home.
//     Such a declaration needs extern, and GCC keeps that flag on the
//     pattern.  So a variable template with extern and an initializer gives
//     the kind forward-declaration at the place that GCC keeps.  A template
//     of the namespace foundation or fixy that a file outside the base
//     declares first is a finding of the rule base-namespace too
//     (namespace.cpp).
//
// Kinds
//     specialization     a site outside the home of a template.  Its entity
//                        is the template
//     forward-declaration
//                        a variable template that a unit declares with
//                        extern before its definition, at that declaration
//
// Errors
//     Each finding of the two kinds is a compile error in each build and each
//     mode (is_each_mode_kind of plugin.h), so a forged specialization does
//     not compile, and the rule has no ledger.  The
//     message of an error does not start with "quarantine: ", as the error of
//     the contract rule does not.  The driver of the negative fixtures then
//     keeps it, and a regex of a fixture can read it.  A test of this refusal
//     is a fixture that must not compile.  The rule quarantine counts an
//     opted-out finding with the reason of its region.
//
// Activation
//     The argument specialization-home=on turns on the rule (plugin.cpp), and
//     Quarantine.cmake gives it to each compile of the tree.  A compile of a
//     plant of a different rule has no such argument, so its report holds no
//     line of the rule, and the family home reads no template with no row.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The facts of the home of one template (see the home above): whether the rule reads the
// template, whether it is a function template, the path that a site
// compares, and the qualified name of the template.
struct TemplateHome {
    bool is_tree = false;
    bool is_function = false;
    std::string path;
    std::string entity;
};

// The facts of a template that the error of a site gives (see the errors above).
struct SiteHome {
    std::string path;
    bool is_function = false;
};

bool is_active = false;

// The facts of each most general template, cleared at each garbage collection
// (on_collection), because a tree keys the map.
std::unordered_map<tree, TemplateHome> homes_by_template;

// The home of the template of each site that gives a finding, for the error
// of the site (see the errors above).  The key is the place and the entity of
// the finding, as the key of a finding is, so two templates of one name in
// two files keep two homes.  No tree keys the map, so it stays for the unit.
std::unordered_map<std::string, SiteHome> site_homes;

// The key of site_homes for a site at FILE, LINE and COLUMN of ENTITY.
std::string site_key(const FileEntry* file, int line, int column, const std::string& entity) {
    return file->relative + ':' + std::to_string(line) + ':' + std::to_string(column) + ' ' + entity;
}

// True when general is a variable template that a declaration with extern
// introduced before its definition (see the forward declaration above).
bool is_forward_declared_variable(tree general) {
    tree result = DECL_TEMPLATE_RESULT(general);
    return result != NULL_TREE && VAR_P(result) && DECL_LANG_SPECIFIC(result) != nullptr && DECL_THIS_EXTERN(result)
        && DECL_INITIAL(result) != NULL_TREE;
}

// The facts of the home of general, a most general template, made and kept on
// the first request.  The first request also gives the finding
// forward-declaration, at the home.  Complexity: O(depth of the scopes) on
// the first request.
const TemplateHome& home_of(tree general) {
    auto found = homes_by_template.find(general);
    if (found != homes_by_template.end()) {
        return found->second;
    }
    TemplateHome home;
    location_t defining = defining_location(general);
    const FileEntry* file = file_at(defining);
    if (file != nullptr && file->file_class != FileClass::exempt) {
        tree result = DECL_TEMPLATE_RESULT(general);
        home.is_tree = true;
        home.path = read_as(file->relative);
        home.entity = qualified_name(general);
        home.is_function = result != NULL_TREE && TREE_CODE(result) == FUNCTION_DECL;
        Place place = site_place(defining);
        if (place.file != nullptr && is_forward_declared_variable(general)) {
            add_finding(Kind::specialization_forward_declaration, nullptr, place, home.entity);
        }
    }
    return homes_by_template.emplace(general, std::move(home)).first->second;
}

tree general_of(tree template_decl) {
    tree general = most_general_template(template_decl);
    return general != NULL_TREE ? general : template_decl;
}

void on_collection(void*, void*) { homes_by_template.clear(); }

}  // namespace

bool is_specialization_home_active() { return is_active; }

bool reads_template_sites(tree template_decl) {
    if (!is_active || template_decl == NULL_TREE || TREE_CODE(template_decl) != TEMPLATE_DECL) {
        return false;
    }
    return home_of(general_of(template_decl)).is_tree;
}

void note_template_site(tree template_decl, location_t location) {
    if (!is_active) {
        return;
    }
    const TemplateHome& home = home_of(general_of(template_decl));
    if (!home.is_tree) {
        return;
    }
    Place place = site_place(location);
    if (place.file == nullptr) {
        return;
    }
    std::string path = read_as(place.file->relative);
    if (path == home.path) {
        return;
    }
    site_homes.emplace(site_key(place.file, place.line, place.column, home.entity),
                       SiteHome{home.path, home.is_function});
    add_finding(Kind::specialization_outside_home, nullptr, place, home.entity);
}

void report_specialization(const Finding& finding) {
    const char* entity = finding.entity.c_str();
    auto found = finding.file != nullptr
                   ? site_homes.find(site_key(finding.file, finding.line, finding.column, finding.entity))
                   : site_homes.end();
    const char* home = found != site_homes.end() ? found->second.path.c_str() : "";
    bool is_function = found != site_homes.end() && found->second.is_function;
    switch (finding.kind) {
        case Kind::specialization_outside_home: {
            error_at(finding.spelling, "this file specializes the template %qs outside its home %qs", entity, home);
            if (is_function) {
                inform(finding.spelling,
                       "an explicit specialization gives the function a different body, and it is a friend of "
                       "each class that befriends the template, also for a marker or a brand of this file");
                inform(finding.spelling,
                       "move the specialization into %qs.  A type of a different file extends the function through "
                       "an overload beside its definition",
                       home);
                break;
            }
            inform(finding.spelling,
                   "C++ has no orphan rule, so a specialization in a different file changes what each gate that "
                   "reads the template admits");
            inform(finding.spelling,
                   "move the specialization into %qs.  A type of a different file states its own facts with the "
                   "members of its definition, such as the niche protocol of foundation/core/Choice.h",
                   home);
            break;
        }
        case Kind::specialization_forward_declaration:
            error_at(finding.spelling,
                     "this file declares the variable template %qs with %<extern%> before its definition, so the home "
                     "of the template moves here",
                     entity);
            inform(finding.spelling, "include the header that defines the template, and remove the declaration");
            break;
        default:
            return;
    }
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

void register_specialization_home(const char* plugin_name) {
    is_active = true;
    register_callback(plugin_name, PLUGIN_GGC_START, on_collection, nullptr);
}

}  // namespace crucible_plugin
