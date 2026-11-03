#include "developer_model.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace nf::developer
{
namespace
{
[[noreturn]] void fail(const char *message) { throw std::invalid_argument(message); }
Json text(std::string value) { return Json(std::move(value)); }
bool null(const Json &j) { return std::holds_alternative<std::nullptr_t>(j.value); }
void fields(const Json &j, std::initializer_list<std::string_view> allowed)
{
    for (auto &[name, value] : j.object())
    {
        (void)value;
        if (std::find(allowed.begin(), allowed.end(), name) == allowed.end())
            fail("unknown field");
    }
}
std::string label(const Json &j, size_t maximum = 128)
{
    auto value = j.string();
    if (value.empty() || value.size() > maximum || !valid_utf8(value) ||
        std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        fail("invalid label");
    return value;
}
std::string id(const Json &j)
{
    auto value = label(j, 96);
    bool first = true, qualified = false;
    for (char c : value)
    {
        if (c == '.')
        {
            if (first)
                fail("invalid qualified id");
            qualified = true;
            first = true;
        }
        else
        {
            if (!((c >= 'a' && c <= 'z') || (!first && ((c >= '0' && c <= '9') || c == '_'))))
                fail("invalid qualified id");
            first = false;
        }
    }
    if (first || !qualified)
        fail("invalid qualified id");
    return value;
}
double number(const Json &j, bool integer)
{
    auto value = j.number();
    if (!std::isfinite(value))
        fail("nonfinite number");
    if (integer)
    {
        if (std::abs(value) > 9007199254740991.0 || std::floor(value) != value)
            fail("integer outside exact range");
        auto token = j.number_token();
        if (!token.empty())
        {
            int64_t exact = 0;
            auto result = std::from_chars(token.data(), token.data() + token.size(), exact);
            if (result.ec != std::errc{} || result.ptr != token.data() + token.size() ||
                static_cast<double>(exact) != value)
                fail("integer requires an exact decimal integer token");
        }
    }
    return value;
}
void validate_value(const Json &schema, const Json &value)
{
    auto type = schema.at("type").string();
    if (type == "boolean")
    {
        (void)value.boolean();
        return;
    }
    if (type == "integer" || type == "number")
    {
        auto n = number(value, type == "integer");
        if (n < schema.at("min").number() || n > schema.at("max").number())
            fail("setting outside bounds");
        return;
    }
    auto &s = value.string();
    if (!valid_utf8(s) || s.find('\0') != s.npos)
        fail("invalid setting text");
    if (type == "string")
    {
        if (s.size() > static_cast<size_t>(schema.at("max_bytes").number()))
            fail("setting text exceeds limit");
        return;
    }
    for (auto &choice : schema.at("choices").array())
        if (choice.string() == s)
            return;
    fail("unknown enum choice");
}
bool key_code(std::string_view code)
{
    if (code.size() == 4 && code.substr(0, 3) == "Key" && code[3] >= 'A' && code[3] <= 'Z')
        return true;
    if (code.size() == 6 && code.substr(0, 5) == "Digit" && code[5] >= '0' && code[5] <= '9')
        return true;
    if (code.size() >= 2 && code[0] == 'F')
    {
        int n = 0;
        auto r = std::from_chars(code.data() + 1, code.data() + code.size(), n);
        if (r.ec == std::errc{} && r.ptr == code.data() + code.size() && n >= 1 && n <= 24 &&
            code == "F" + std::to_string(n))
            return true;
    }
    for (auto known :
         {"Backslash", "Backquote",  "Space",  "Tab",    "Enter",       "Escape",       "Insert",
          "Delete",    "Home",       "End",    "PageUp", "PageDown",    "ArrowUp",      "ArrowDown",
          "ArrowLeft", "ArrowRight", "Minus",  "Equal",  "BracketLeft", "BracketRight", "Semicolon",
          "Quote",     "Comma",      "Period", "Slash"})
        if (code == known)
            return true;
    return false;
}
bool flag(const Json &j, std::string_view key, bool fallback = false)
{
    auto p = j.find(key);
    return p ? p->boolean() : fallback;
}
Json binding(const Json &j) { return null(j) ? Json(nullptr) : text(canonical_chord(j.string())); }
void format(const Json &j)
{
    if (number(j.at("format"), true) != 1)
        fail("unsupported format");
}
} // namespace
std::string canonical_chord(std::string_view source)
{
    if (source.empty() || source.size() > 64)
        fail("invalid chord");
    std::set<std::string> modifiers;
    size_t offset = 0;
    for (auto plus = source.find('+', offset); plus != source.npos; plus = source.find('+', offset))
    {
        auto part = std::string(source.substr(offset, plus - offset));
        if ((part != "Ctrl" && part != "Alt" && part != "Shift") || !modifiers.insert(part).second)
            fail("invalid modifier");
        offset = plus + 1;
    }
    auto code = source.substr(offset);
    if (!key_code(code))
        fail("unsupported physical key code");
    std::string out;
    for (auto name : {"Ctrl", "Alt", "Shift"})
        if (modifiers.contains(name))
            out += std::string(name) + "+";
    return out + std::string(code);
}
Console::Console(const Json &project)
{
    fields(project, {"format", "title", "settings", "actions"});
    format(project);
    title_ = project.find("title") ? label(project.at("title")) : "NEONFORGE Core";
    if (auto list = project.find("settings"))
    {
        if (list->array().size() > 256)
            fail("setting count limit");
        for (auto schema : list->array())
        {
            auto name = id(schema.at("id"));
            (void)label(schema.at("label"));
            auto type = schema.at("type").string();
            if (type == "boolean")
                fields(schema, {"id", "label", "type", "default"});
            else if (type == "integer" || type == "number")
            {
                fields(schema, {"id", "label", "type", "default", "min", "max"});
                if (number(schema.at("min"), type == "integer") >
                    number(schema.at("max"), type == "integer"))
                    fail("invalid numeric bounds");
            }
            else if (type == "string")
            {
                fields(schema, {"id", "label", "type", "default", "max_bytes"});
                auto n = number(schema.at("max_bytes"), true);
                if (n < 1 || n > 4096)
                    fail("invalid string limit");
            }
            else if (type == "enum")
            {
                fields(schema, {"id", "label", "type", "default", "choices"});
                auto &choices = schema.at("choices").array();
                if (choices.empty() || choices.size() > 64)
                    fail("invalid choice count");
                std::set<std::string> unique;
                for (auto &choice : choices)
                    if (!unique.insert(label(choice)).second)
                        fail("duplicate enum choice");
            }
            else
                fail("unsupported setting type");
            validate_value(schema, schema.at("default"));
            if (!settings_.emplace(name, schema).second)
                fail("duplicate setting id");
            values_.emplace(name, schema.at("default"));
        }
    }
    if (auto list = project.find("actions"))
    {
        if (list->array().size() > 128)
            fail("action count limit");
        for (auto schema : list->array())
        {
            fields(schema, {"id", "label", "binding", "scope"});
            auto name = id(schema.at("id"));
            (void)label(schema.at("label"));
            auto scope = schema.at("scope").string();
            if (scope != "global" && scope != "gameplay" && scope != "menu")
                fail("invalid action scope");
            if (name == "core.menu" && (scope != "global" || null(schema.at("binding"))))
                fail("invalid menu action");
            auto chord = binding(schema.at("binding"));
            std::get<Json::Object>(schema.value)["binding"] = chord;
            if (!actions_.emplace(name, schema).second)
                fail("duplicate action id");
            bindings_.emplace(name, std::move(chord));
        }
    }
    if (!actions_.contains("core.menu"))
    {
        actions_.emplace(
            "core.menu",
            parse_json_exact(
                R"({"id":"core.menu","label":"Toggle menu","scope":"global","binding":"Backslash"})"));
        bindings_.emplace("core.menu", text("Backslash"));
    }
    if (actions_.size() > 128)
        fail("action count limit");
    validate_bindings(bindings_);
}
void Console::check() const
{
    if (thread_ != std::this_thread::get_id())
        fail("console belongs to its creating thread");
}
void Console::validate_bindings(const Json::Object &candidate) const
{
    if (null(candidate.at("core.menu")))
        fail("menu cannot be unbound");
    for (auto a = candidate.begin(); a != candidate.end(); ++a)
    {
        if (null(a->second))
            continue;
        for (auto b = std::next(a); b != candidate.end(); ++b)
        {
            if (null(b->second) || a->second.string() != b->second.string())
                continue;
            auto sa = actions_.at(a->first).at("scope").string(),
                 sb = actions_.at(b->first).at("scope").string();
            if (sa == "global" || sb == "global" || sa == sb)
                fail("binding conflict");
        }
    }
}
Json Console::snapshot() const
{
    return Json(Json::Object{
        {"format", Json(1.0)}, {"values", Json(values_)}, {"bindings", Json(bindings_)}});
}
Json Console::describe() const
{
    check();
    Json::Array settings, actions;
    for (auto &[name, entry] : settings_)
    {
        auto copy = entry;
        std::get<Json::Object>(copy.value)["value"] = values_.at(name);
        settings.push_back(std::move(copy));
    }
    for (auto &[name, entry] : actions_)
    {
        auto copy = entry;
        std::get<Json::Object>(copy.value)["binding"] = bindings_.at(name);
        actions.push_back(std::move(copy));
    }
    return Json(Json::Object{{"format", Json(1.0)},
                             {"title", text(title_)},
                             {"settings", Json(settings)},
                             {"actions", Json(actions)},
                             {"menu_open", Json(menu_)},
                             {"focused", Json(focused_)},
                             {"game_tested", Json(false)}});
}
Json Console::execute(const Json &c)
{
    check();
    auto op = c.at("op").string();
    if (op == "snapshot" || op == "list" || op == "help")
    {
        fields(c, {"op"});
        if (op == "snapshot")
            return snapshot();
        if (op == "list")
            return describe();
        return parse_json_exact(
            R"(["list","get","set","reset","bind","snapshot","restore","key","focus","menu","help"])");
    }
    if (op == "get" || op == "set" || op == "reset")
    {
        if (op == "set")
            fields(c, {"op", "id", "value"});
        else
            fields(c, {"op", "id"});
        auto name = id(c.at("id"));
        auto &schema = settings_.at(name);
        if (op != "get")
        {
            auto value = op == "set" ? c.at("value") : schema.at("default");
            validate_value(schema, value);
            std::swap(values_.at(name), value);
        }
        return values_.at(name);
    }
    if (op == "bind")
    {
        fields(c, {"op", "id", "chord"});
        auto name = id(c.at("id"));
        (void)actions_.at(name);
        auto candidate = bindings_;
        candidate.at(name) = binding(c.at("chord"));
        validate_bindings(candidate);
        bindings_.swap(candidate);
        held_.clear();
        return snapshot();
    }
    if (op == "restore")
    {
        fields(c, {"op", "snapshot"});
        auto &s = c.at("snapshot");
        fields(s, {"format", "values", "bindings"});
        format(s);
        Json::Object values, bindings;
        for (auto &[name, schema] : settings_)
            values.emplace(name, schema.at("default"));
        for (auto &[name, schema] : actions_)
            bindings.emplace(name, schema.at("binding"));
        for (auto &[name, value] : s.at("values").object())
        {
            validate_value(settings_.at(name), value);
            values.at(name) = value;
        }
        for (auto &[name, value] : s.at("bindings").object())
            bindings.at(name) = binding(value);
        validate_bindings(bindings);
        values_.swap(values);
        bindings_.swap(bindings);
        held_.clear();
        return snapshot();
    }
    if (op == "focus")
    {
        fields(c, {"op", "focused"});
        focused_ = c.at("focused").boolean();
        held_.clear();
        return Json(focused_);
    }
    if (op == "menu")
    {
        fields(c, {"op", "visible"});
        menu_ = c.at("visible").boolean();
        return Json(menu_);
    }
    if (op == "key")
    {
        fields(c, {"op", "code", "pressed", "modifiers", "repeat", "text_entry"});
        auto code = c.at("code").string();
        if (!key_code(code))
            fail("unsupported physical key code");
        bool pressed = c.at("pressed").boolean(), repeated = flag(c, "repeat"),
             editing = flag(c, "text_entry");
        std::string chord;
        if (auto modifiers = c.find("modifiers"))
        {
            if (modifiers->array().size() > 3)
                fail("modifier count limit");
            for (auto &m : modifiers->array())
                chord += m.string() + "+";
        }
        chord = canonical_chord(chord + code);
        Json::Array fired;
        if (!pressed)
            held_.erase(code);
        else if (focused_ && held_.insert(code).second && !repeated && !editing)
        {
            auto scope = menu_ ? "menu" : "gameplay";
            for (auto &[name, value] : bindings_)
            {
                auto action_scope = actions_.at(name).at("scope").string();
                if (!null(value) && value.string() == chord &&
                    (action_scope == "global" || action_scope == scope))
                {
                    fired.push_back(text(name));
                    if (name == "core.menu")
                        menu_ = !menu_;
                }
            }
        }
        return Json(Json::Object{{"actions", Json(fired)}, {"menu_open", Json(menu_)}});
    }
    fail("unknown console command");
}
} // namespace nf::developer
