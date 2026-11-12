#include "script_data.hpp"
#include "data_model.hpp"
#include "lauxlib.h"
#include "lua.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>

namespace nf::script_data
{
namespace
{
constexpr size_t byte_limit = 1048576;
struct Header
{
    uint64_t bytes;
};
void require(bool condition, const char *message)
{
    if (!condition)
        throw std::invalid_argument(message);
}
struct Budget
{
    size_t nodes = 0, bytes = 0;
    void node(unsigned depth)
    {
        require(++nodes <= 65536 && depth <= 48, "data table structure limit");
    }
    void text(size_t count)
    {
        require(count <= byte_limit - bytes, "data table byte limit");
        bytes += count;
    }
};
std::string string(lua_State *L, int index, Budget &budget)
{
    require(lua_type(L, index) == LUA_TSTRING, "data field requires text");
    size_t size = 0;
    const char *data = lua_tolstring(L, index, &size);
    budget.text(size);
    require(valid_utf8({data, size}), "data field requires UTF-8");
    return {data, size};
}
void field(lua_State *L, int index, const char *key)
{
    index = lua_absindex(L, index);
    lua_pushstring(L, key);
    lua_rawget(L, index);
}
void keys(lua_State *L, int index, Budget &budget, unsigned depth,
          std::initializer_list<std::string_view> allowed)
{
    index = lua_absindex(L, index);
    lua_pushnil(L);
    while (lua_next(L, index))
    {
        budget.node(depth);
        auto key = string(L, -2, budget);
        require(std::find(allowed.begin(), allowed.end(), key) != allowed.end(),
                "unknown data descriptor field");
        lua_pop(L, 1);
    }
}
double number(lua_State *L, int index)
{
    require(lua_type(L, index) == LUA_TNUMBER, "data component requires a number");
    if (lua_isinteger(L, index))
    {
        int64_t integer = lua_tointeger(L, index);
        uint64_t magnitude = integer < 0 ? uint64_t(-(integer + 1)) + 1 : uint64_t(integer);
        auto bits = std::bit_width(magnitude);
        require(bits <= 53 || !(magnitude & ((uint64_t(1) << (bits - 53)) - 1)),
                "integer loses floating-point precision");
    }
    double value = lua_tonumber(L, index);
    require(std::isfinite(value), "data component must be finite");
    return value;
}
Json integer(lua_State *L, int index, std::string_view kind, Budget &budget)
{
    if (lua_type(L, index) == LUA_TSTRING)
        return Json(string(L, index, budget));
    char buffer[32];
    std::to_chars_result encoded;
    if (kind != "i64")
    {
        if (auto wrapped = static_cast<uint64_t *>(luaL_testudata(L, index, "nf.uint64")))
            encoded = std::to_chars(buffer, buffer + sizeof(buffer), *wrapped);
        else
        {
            require(lua_isinteger(L, index) && lua_tointeger(L, index) >= 0,
                    "data unsigned integer requires exact decimal or uint64");
            encoded = std::to_chars(buffer, buffer + sizeof(buffer),
                                    static_cast<uint64_t>(lua_tointeger(L, index)));
        }
    }
    else
    {
        require(lua_isinteger(L, index), "data signed integer requires exact decimal or integer");
        encoded = std::to_chars(buffer, buffer + sizeof(buffer),
                                static_cast<int64_t>(lua_tointeger(L, index)));
    }
    budget.text(static_cast<size_t>(encoded.ptr - buffer));
    return Json(std::string(buffer, encoded.ptr));
}
Json descriptor(lua_State *, int, Budget &, unsigned, bool);
Json sequence(lua_State *L, int index, Budget &budget, unsigned depth, bool typed)
{
    require(lua_type(L, index) == LUA_TTABLE, "data sequence requires a dense table");
    index = lua_absindex(L, index);
    size_t size = lua_rawlen(L, index), count = 0;
    require(size <= (typed ? 4096 : 4), "data sequence length limit");
    lua_pushnil(L);
    while (lua_next(L, index))
    {
        budget.node(depth);
        require(lua_isinteger(L, -2) && lua_tointeger(L, -2) >= 1 &&
                    static_cast<uint64_t>(lua_tointeger(L, -2)) <= size,
                "data sequence has a non-sequential key");
        ++count;
        lua_pop(L, 1);
    }
    require(count == size, "data sequence has a hole");
    Json::Array out;
    out.reserve(size);
    for (size_t i = 1; i <= size; ++i)
    {
        lua_rawgeti(L, index, static_cast<lua_Integer>(i));
        if (typed)
            out.push_back(descriptor(L, -1, budget, depth + 1, true));
        else
        {
            budget.node(depth + 1);
            out.emplace_back(number(L, -1));
        }
        lua_pop(L, 1);
    }
    return Json(std::move(out));
}
Json descriptor(lua_State *L, int index, Budget &budget, unsigned depth, bool with_value)
{
    budget.node(depth);
    require(lua_checkstack(L, 12), "data conversion stack limit");
    if (with_value && luaL_testudata(L, index, "nf.data"))
    {
        auto bytes = view(L, index);
        budget.text(static_cast<size_t>(bytes.size));
        return parse_json_exact_limited({bytes.data, static_cast<size_t>(bytes.size)}, byte_limit,
                                        65536);
    }
    require(lua_type(L, index) == LUA_TTABLE, "data descriptor requires a table");
    index = lua_absindex(L, index);
    field(L, index, "type");
    auto kind = string(L, -1, budget);
    lua_pop(L, 1);
    if (with_value)
        keys(L, index, budget, depth, {"type", "element", "enum_type", "value"});
    else
        keys(L, index, budget, depth, {"type", "element", "enum_type"});
    Json::Object out{{"type", Json(kind)}};
    for (auto name : {"element", "enum_type"})
    {
        field(L, index, name);
        if (!lua_isnil(L, -1))
            out.emplace(name, std::string_view(name) == "element"
                                  ? descriptor(L, -1, budget, depth + 1, false)
                                  : Json(string(L, -1, budget)));
        lua_pop(L, 1);
    }
    if (with_value)
    {
        field(L, index, "value");
        Json value;
        if (kind == "array")
            value = sequence(L, -1, budget, depth + 1, true);
        else if (kind == "vector2" || kind == "vector3" || kind == "vector4" ||
                 kind == "quaternion" || kind == "color")
            value = sequence(L, -1, budget, depth + 1, false);
        else if (kind == "i64" || kind == "u64" || kind == "id")
            value = integer(L, -1, kind, budget);
        else if (kind == "f64")
            value = Json(number(L, -1));
        else if (kind == "bool")
        {
            require(lua_type(L, -1) == LUA_TBOOLEAN, "data value requires a boolean");
            value = Json(lua_toboolean(L, -1) != 0);
        }
        else
            value = Json(string(L, -1, budget));
        out.emplace("value", std::move(value));
        lua_pop(L, 1);
    }
    return Json(std::move(out));
}
void table(lua_State *L, const Json &value, unsigned depth = 0)
{
    require(depth <= 48 && lua_checkstack(L, 8), "data conversion stack limit");
    if (auto object = std::get_if<Json::Object>(&value.value))
    {
        lua_createtable(L, 0, static_cast<int>(object->size()));
        for (const auto &[key, item] : *object)
        {
            lua_pushlstring(L, key.data(), key.size());
            table(L, item, depth + 1);
            lua_rawset(L, -3);
        }
    }
    else if (auto array = std::get_if<Json::Array>(&value.value))
    {
        lua_createtable(L, static_cast<int>(array->size()), 0);
        for (size_t i = 0; i < array->size(); ++i)
        {
            table(L, (*array)[i], depth + 1);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    }
    else if (auto text = std::get_if<std::string>(&value.value))
        lua_pushlstring(L, text->data(), text->size());
    else if (auto boolean = std::get_if<bool>(&value.value))
        lua_pushboolean(L, *boolean);
    else
        lua_pushnumber(L, value.number());
}
} // namespace
void install(lua_State *L)
{
    luaL_newmetatable(L, "nf.data");
    lua_pushliteral(L, "typed data value");
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
}
nf_str view(lua_State *L, int index)
{
    auto header = static_cast<Header *>(luaL_checkudata(L, index, "nf.data"));
    require(lua_rawlen(L, index) >= sizeof(Header) && header->bytes <= byte_limit &&
                header->bytes == lua_rawlen(L, index) - sizeof(Header),
            "invalid data value storage");
    return {reinterpret_cast<const char *>(header + 1), header->bytes};
}
void push(lua_State *L, nf_str bytes)
{
    require(bytes.size <= byte_limit && (bytes.data || !bytes.size), "data value byte limit");
    auto header = static_cast<Header *>(
        lua_newuserdatauv(L, sizeof(Header) + static_cast<size_t>(bytes.size), 0));
    header->bytes = bytes.size;
    if (bytes.size)
        std::memcpy(header + 1, bytes.data, static_cast<size_t>(bytes.size));
    luaL_setmetatable(L, "nf.data");
}
int create(lua_State *L)
{
    Budget budget;
    Json input;
    if (lua_type(L, 1) == LUA_TSTRING)
    {
        auto source = string(L, 1, budget);
        input = parse_json_exact_limited(source, byte_limit, 65536);
    }
    else
        input = descriptor(L, 1, budget, 0, true);
    auto value = data::Value::parse(input);
    push(L, {value.encoded().data(), value.encoded().size()});
    return 1;
}
int unpack(lua_State *L)
{
    auto bytes = view(L, 1);
    auto value = data::Value::parse(
        parse_json_exact_limited({bytes.data, static_cast<size_t>(bytes.size)}, byte_limit, 65536));
    table(L, value.json());
    return 1;
}
int json(lua_State *L)
{
    auto bytes = view(L, 1);
    lua_pushlstring(L, bytes.data, static_cast<size_t>(bytes.size));
    return 1;
}
} // namespace nf::script_data
