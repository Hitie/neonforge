#include "developer_model.hpp"
#include "test.hpp"
#include <thread>
using namespace nf;
using namespace nf::developer;
Json project()
{
    return parse_json_exact(
        R"({"format":1,"title":"Original workbench","settings":[{"id":"example.enabled","label":"Enabled","type":"boolean","default":true},{"id":"example.count","label":"Count","type":"integer","default":8,"min":1,"max":16},{"id":"example.scale","label":"Scale","type":"number","default":1,"min":0.5,"max":2},{"id":"example.title","label":"Title","type":"string","default":"Hello","max_bytes":8},{"id":"example.mode","label":"Mode","type":"enum","default":"auto","choices":["auto","off"]}],"actions":[{"id":"example.play","label":"Play action","binding":"Shift+Ctrl+KeyK","scope":"gameplay"},{"id":"example.menu","label":"Menu action","binding":"Ctrl+Shift+KeyK","scope":"menu"}]})");
}
Json command(std::string_view text) { return parse_json_exact(text); }
Json call(Console &c, std::string_view text) { return c.execute(command(text)); }
Json &field(Json &j, std::string_view key)
{
    return std::get<Json::Object>(j.value).at(std::string(key));
}
TEST(developer_defaults_canonical_chords_and_bounded_schema)
{
    Console c(project());
    auto s = call(c, R"({"op":"snapshot"})");
    CHECK(s.at("bindings").at("core.menu").string() == "Backslash");
    CHECK(s.at("bindings").at("example.play").string() == "Ctrl+Shift+KeyK");
    CHECK(s.at("values").at("example.count").number() == 8);
    CHECK(c.describe().at("game_tested").boolean() == false);
    CHECK(canonical_chord("Alt+Ctrl+KeyA") == "Ctrl+Alt+KeyA");
    for (auto bad :
         {"Ctrl+Ctrl+KeyA", "KeyA+Ctrl", "\\", "Unknown", "Meta+KeyA", "ctrl+KeyA", "Ctrl+"})
        rejects([&] { canonical_chord(bad); });
}
TEST(developer_setting_changes_enforce_type_range_and_utf8_bytes)
{
    Console c(project());
    call(c, R"({"op":"set","id":"example.title","value":"世界"})");
    for (auto bad : {R"({"op":"set","id":"example.title","value":"世界世"})",
                     R"({"op":"set","id":"example.count","value":true})",
                     R"({"op":"set","id":"example.count","value":1.5})",
                     R"({"op":"set","id":"example.count","value":17})",
                     R"({"op":"set","id":"example.mode","value":"unknown"})",
                     R"({"op":"set","id":"missing","value":1})",
                     R"({"op":"set","id":"example.enabled","value":1})"})
        rejects([&] { call(c, bad); });
    CHECK(call(c, R"({"op":"get","id":"example.title"})").string() == "世界");
    call(c, R"({"op":"reset","id":"example.title"})");
    CHECK(call(c, R"({"op":"get","id":"example.title"})").string() == "Hello");
}
TEST(developer_binding_conflicts_and_mandatory_menu_preserve_state)
{
    Console c(project());
    auto before = to_json(call(c, R"({"op":"snapshot"})"));
    for (auto bad : {R"({"op":"bind","id":"example.play","chord":"Backslash"})",
                     R"({"op":"bind","id":"core.menu","chord":null})",
                     R"({"op":"bind","id":"missing","chord":"KeyA"})"})
        rejects([&] { call(c, bad); });
    CHECK(to_json(call(c, R"({"op":"snapshot"})")) == before);
    call(c, R"({"op":"bind","id":"example.play","chord":null})");
    CHECK(std::holds_alternative<std::nullptr_t>(
        call(c, R"({"op":"snapshot"})").at("bindings").at("example.play").value));
    call(c, R"({"op":"bind","id":"core.menu","chord":"F10"})");
    CHECK(
        call(c, R"({"op":"key","code":"Backslash","pressed":true})").at("actions").array().empty());
    CHECK(call(c, R"({"op":"key","code":"F10","pressed":true})").at("menu_open").boolean());
}
TEST(developer_input_edges_scopes_text_entry_and_focus)
{
    Console c(project());
    auto key = R"({"op":"key","code":"Backslash","pressed":true})";
    CHECK(call(c, key).at("menu_open").boolean());
    CHECK(call(c, key).at("actions").array().empty());
    call(c, R"({"op":"key","code":"Backslash","pressed":false})");
    CHECK(call(c, R"({"op":"key","code":"Backslash","pressed":true,"repeat":true})")
              .at("actions")
              .array()
              .empty());
    call(c, R"({"op":"focus","focused":false})");
    CHECK(call(c, key).at("actions").array().empty());
    call(c, R"({"op":"focus","focused":true})");
    CHECK(!call(c, key).at("menu_open").boolean());
    call(c, R"({"op":"focus","focused":false})");
    call(c, R"({"op":"focus","focused":true})");
    CHECK(call(c, R"({"op":"key","code":"Backslash","pressed":true,"text_entry":true})")
              .at("actions")
              .array()
              .empty());
    auto play =
        call(c, R"({"op":"key","code":"KeyK","pressed":true,"modifiers":["Shift","Ctrl"]})");
    CHECK(play.at("actions").array().at(0).string() == "example.play");
    call(c, R"({"op":"key","code":"KeyK","pressed":false})");
    call(c, R"({"op":"menu","visible":true})");
    CHECK(call(c, R"({"op":"key","code":"KeyK","pressed":true,"modifiers":["Ctrl","Shift"]})")
              .at("actions")
              .array()
              .at(0)
              .string() == "example.menu");
}
TEST(developer_atomic_restore_rejects_unknown_and_conflicting_values)
{
    Console c(project());
    auto original = call(c, R"({"op":"snapshot"})");
    auto snapshot = original;
    field(field(snapshot, "values"), "example.count") = Json(12.0);
    field(field(snapshot, "bindings"), "example.play") = Json(std::string("Backslash"));
    Json restore(Json::Object{{"op", Json(std::string("restore"))}, {"snapshot", snapshot}});
    rejects([&] { c.execute(restore); });
    CHECK(to_json(call(c, R"({"op":"snapshot"})")) == to_json(original));
    field(field(snapshot, "bindings"), "example.play") = Json(std::string("F8"));
    field(restore, "snapshot") = snapshot;
    c.execute(restore);
    CHECK(call(c, R"({"op":"get","id":"example.count"})").number() == 12);
    call(c, R"({"op":"restore","snapshot":{"format":1,"values":{},"bindings":{}}})");
    CHECK(to_json(call(c, R"({"op":"snapshot"})")) == to_json(original));
    rejects(
        [&]
        {
            call(
                c,
                R"({"op":"restore","snapshot":{"format":1,"values":{"unknown":3},"bindings":{}}})");
        });
}
TEST(developer_strict_fields_limits_and_creator_thread)
{
    Console c(project());
    for (auto bad : {R"({"op":"snapshot","typo":true})",
                     R"({"op":"key","code":"KeyA","pressed":true,"modifiers":["Ctrl","Ctrl"]})",
                     R"({"op":"key","code":"Ctrl","pressed":true})",
                     R"({"op":"focus","focused":1})", R"({"op":"eval","text":"anything"})"})
        rejects([&] { call(c, bad); });
    bool denied = false;
    std::thread t(
        [&]
        {
            try
            {
                c.describe();
            }
            catch (...)
            {
                denied = true;
            }
        });
    t.join();
    CHECK(denied);
    auto p = project();
    field(p, "format") = Json(true);
    rejects([&] { Console bad(p); });
    p = project();
    field(p, "title") = Json(std::string(129, 'x'));
    rejects([&] { Console bad(p); });
    p = project();
    auto &settings = std::get<Json::Array>(field(p, "settings").value);
    auto entry = settings[0];
    for (int i = 0; i < 256; ++i)
    {
        field(entry, "id") = Json("example.option" + std::to_string(i));
        settings.push_back(entry);
    }
    rejects([&] { Console bad(p); });
}
TEST(developer_schema_defaults_duplicates_bounds_and_reserved_action)
{
    for (
        auto bad :
        {R"({"format":1,"settings":[{"id":"a.x","label":"X","type":"integer","default":2,"min":3,"max":1}]})",
         R"({"format":1,"settings":[{"id":"a.x","label":"X","type":"enum","default":"a","choices":["a","a"]}]})",
         R"({"format":1,"actions":[{"id":"core.menu","label":"Menu","scope":"menu","binding":"F9"}]})",
         R"({"format":1,"actions":[{"id":"a.x","label":"X","scope":"global","binding":"Backslash"}]})",
         R"({"format":1,"settings":[{"id":"a.x","label":"X","type":"boolean","default":true,"max":2}]})"})
        rejects([&] { Console c(command(bad)); });
    Console c(command(R"({"format":1})"));
    CHECK(c.describe().at("actions").array().size() == 1);
}
int main() { return run_tests(); }
