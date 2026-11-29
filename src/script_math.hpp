#pragma once
#include <neonforge/typed.h>
struct lua_State;
namespace nf::script_math
{
void install(lua_State *);
void push(lua_State *, const nf_value &);
nf_value read(lua_State *, int, uint32_t);
int vector2(lua_State *);
int vector3(lua_State *);
int vector4(lua_State *);
int quaternion(lua_State *);
int color(lua_State *);
int components(lua_State *);
} // namespace nf::script_math
