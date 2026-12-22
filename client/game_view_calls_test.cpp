// Run game_view_calls_test from the repository root. No game, browser or network required.
#include <cstdio>

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

int main() {
    lua_State* state = luaL_newstate();
    if (!state) return 1;
    luaL_openlibs(state);
    int result = luaL_dofile(state, "testdata/game-view/calls.lua");
    if (result != LUA_OK) {
        const char* message = lua_tostring(state, -1);
        std::fprintf(stderr, "game_view_calls_test: %s\n", message ? message : "Lua error");
    }
    lua_close(state);
    return result == LUA_OK ? 0 : 1;
}
