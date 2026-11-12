#pragma once
#include <neonforge/api.h>
struct lua_State;
namespace nf::script_data
{
void install(lua_State *);
void push(lua_State *, nf_str);
nf_str view(lua_State *, int);
int create(lua_State *);
int unpack(lua_State *);
int json(lua_State *);
} // namespace nf::script_data
