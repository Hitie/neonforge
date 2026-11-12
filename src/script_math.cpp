#include "script_math.hpp"
#include "lauxlib.h"
#include "lua.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace nf::script_math
{
namespace
{
constexpr uint32_t first = NF_VALUE_VECTOR2, last = NF_VALUE_COLOR;
static_assert(sizeof(nf_value) == 24 && sizeof(float) == 4 &&
              std::numeric_limits<float>::is_iec559);
void require(bool condition, const char *message)
{
    if (!condition)
        throw std::invalid_argument(message);
}
const nf_value &value(lua_State *L, int index)
{
    auto pointer = static_cast<const nf_value *>(luaL_checkudata(L, index, "nf.math"));
    require(lua_rawlen(L, index) == sizeof(nf_value) && pointer->struct_size == sizeof(nf_value) &&
                pointer->kind >= first && pointer->kind <= last,
            "invalid inline math storage");
    return *pointer;
}
unsigned count(uint32_t kind) { return kind == first ? 2 : kind == first + 1 ? 3 : 4; }
std::string_view name(uint32_t kind)
{
    constexpr std::string_view names[] = {"vector2", "vector3", "vector4", "quaternion", "color"};
    return names[kind - first];
}
void floats(const nf_value &v, float *out)
{
    if (v.kind == NF_VALUE_VECTOR2)
    {
        out[0] = v.as.vector2.x;
        out[1] = v.as.vector2.y;
    }
    else if (v.kind == NF_VALUE_VECTOR3)
    {
        out[0] = v.as.vector3.x;
        out[1] = v.as.vector3.y;
        out[2] = v.as.vector3.z;
    }
    else
    {
        const auto &value = v.kind == NF_VALUE_VECTOR4 ? v.as.vector4 : v.as.quaternion;
        out[0] = value.x;
        out[1] = value.y;
        out[2] = value.z;
        out[3] = value.w;
    }
}
void component(lua_State *L, const nf_value &v, unsigned index)
{
    if (v.kind == last)
    {
        const uint8_t channels[4] = {v.as.color.r, v.as.color.g, v.as.color.b, v.as.color.a};
        lua_pushinteger(L, channels[index]);
    }
    else
    {
        float values[4]{};
        floats(v, values);
        lua_pushnumber(L, values[index]);
    }
}
int create(lua_State *L, uint32_t kind)
{
    auto size = count(kind);
    require(lua_gettop(L) == static_cast<int>(size), "inline math constructor argument count");
    nf_value out{};
    out.struct_size = sizeof(out);
    out.kind = kind;
    float values[4]{};
    uint8_t channels[4]{};
    for (unsigned i = 0; i < size; ++i)
    {
        require(lua_type(L, static_cast<int>(i + 1)) == LUA_TNUMBER,
                "inline math component requires a number");
        double number = lua_tonumber(L, static_cast<int>(i + 1));
        require(std::isfinite(number), "inline math component must be finite");
        if (kind == last)
        {
            require(number >= 0 && number <= 255 && std::trunc(number) == number,
                    "color channel must be an integer 0..255");
            channels[i] = static_cast<uint8_t>(number);
        }
        else
        {
            require(number >= -std::numeric_limits<float>::max() &&
                        number <= std::numeric_limits<float>::max(),
                    "inline math component exceeds float32 range");
            values[i] = lua_isinteger(L, static_cast<int>(i + 1))
                            ? static_cast<float>(lua_tointeger(L, static_cast<int>(i + 1)))
                            : static_cast<float>(number);
        }
    }
    if (kind == last)
        out.as.color = {channels[0], channels[1], channels[2], channels[3]};
    else if (kind == NF_VALUE_VECTOR2)
        out.as.vector2 = {values[0], values[1]};
    else if (kind == NF_VALUE_VECTOR3)
        out.as.vector3 = {values[0], values[1], values[2]};
    else if (kind == NF_VALUE_VECTOR4)
        out.as.vector4 = {values[0], values[1], values[2], values[3]};
    else
        out.as.quaternion = {values[0], values[1], values[2], values[3]};
    push(L, out);
    return 1;
}
int index(lua_State *L)
{
    const auto &v = value(L, 1);
    require(lua_type(L, 2) == LUA_TSTRING, "inline math property requires text");
    size_t length = 0;
    const char *text = lua_tolstring(L, 2, &length);
    std::string_view key(text, length);
    if (key == "kind")
    {
        auto type = name(v.kind);
        lua_pushlstring(L, type.data(), type.size());
        return 1;
    }
    auto position =
        (v.kind == last ? std::string_view("rgba") : std::string_view("xyzw")).find(key);
    require(key.size() == 1 && position < count(v.kind), "unknown inline math component");
    component(L, v, static_cast<unsigned>(position));
    return 1;
}
int equal(lua_State *L)
{
    auto a = static_cast<const nf_value *>(luaL_testudata(L, 1, "nf.math"));
    auto b = static_cast<const nf_value *>(luaL_testudata(L, 2, "nf.math"));
    bool same = a && b && a->kind == b->kind;
    if (same)
    {
        if (a->kind == last)
            same = std::memcmp(&a->as, &b->as, 4) == 0;
        else
        {
            float first_values[4]{}, second_values[4]{};
            floats(*a, first_values);
            floats(*b, second_values);
            for (unsigned i = 0; i < count(a->kind); ++i)
                same &= first_values[i] == second_values[i];
        }
    }
    lua_pushboolean(L, same);
    return 1;
}
template <int (*Function)(lua_State *)> int guarded(lua_State *L)
{
    try
    {
        return Function(L);
    }
    catch (const std::exception &error)
    {
        return luaL_error(L, "%s", error.what());
    }
}
} // namespace
void install(lua_State *L)
{
    luaL_newmetatable(L, "nf.math");
    lua_pushliteral(L, "inline math value");
    lua_setfield(L, -2, "__metatable");
    lua_pushcfunction(L, guarded<index>);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, guarded<equal>);
    lua_setfield(L, -2, "__eq");
    lua_pop(L, 1);
}
void push(lua_State *L, const nf_value &v)
{
    require(v.struct_size == sizeof(v) && v.kind >= first && v.kind <= last,
            "invalid inline math value");
    auto out = static_cast<nf_value *>(lua_newuserdatauv(L, sizeof(nf_value), 0));
    *out = v;
    luaL_setmetatable(L, "nf.math");
}
nf_value read(lua_State *L, int index, uint32_t kind)
{
    const auto &v = value(L, index);
    require(v.kind == kind, "inline math kind mismatch");
    return v;
}
int vector2(lua_State *L) { return create(L, first); }
int vector3(lua_State *L) { return create(L, first + 1); }
int vector4(lua_State *L) { return create(L, first + 2); }
int quaternion(lua_State *L) { return create(L, first + 3); }
int color(lua_State *L) { return create(L, last); }
int components(lua_State *L)
{
    const auto &v = value(L, 1);
    auto size = count(v.kind);
    require(lua_checkstack(L, static_cast<int>(size)), "inline math stack limit");
    for (unsigned i = 0; i < size; ++i)
        component(L, v, i);
    return static_cast<int>(size);
}
} // namespace nf::script_math
