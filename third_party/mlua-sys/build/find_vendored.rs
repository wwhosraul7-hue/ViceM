#![allow(dead_code)]

// VI:MP: the Lua this builds is CfxLua (third_party/cfxlua, the `luaglm-548` branch of
// citizenfx/lua that FiveM uses), with FiveM's options (code/vendor/lua.lua there, less the glm
// library binding and the serialization libraries). It is C++; cfxlua_c.cpp gives its API C linkage.
pub fn probe_lua() {
    let dir = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../cfxlua");
    println!("cargo:rerun-if-changed={}", dir.display());
    let mut b = cc::Build::new();
    b.cpp(true)
        .std("c++17")
        .warnings(false)
        .file(dir.join("cfxlua_c.cpp"))
        .include(&dir)
        .include(dir.join("libs/glm"))
        .flag_if_supported("/bigobj")
        .flag_if_supported("/EHsc");
    for d in [
        "MAKE_LIB",
        "NOMINMAX",
        "LUA_COMPAT_MATHLIB",
        "LUA_SANDBOX",
        "LUA_C99_MATHLIB",
        "GRIT_POWER_COMPOUND",
        "GRIT_POWER_INTABLE",
        "GRIT_POWER_TABINIT",
        "GRIT_POWER_SAFENAV",
        "GRIT_POWER_CCOMMENT",
        "GRIT_POWER_DEFER_OLD",
        "GRIT_POWER_JOAAT",
        "GRIT_POWER_EACH",
        "GRIT_POWER_WOW",
        "GRIT_POWER_CHRONO",
        "GRIT_COMPAT_IPAIRS",
        "GRIT_POWER_BLOB",
        "GLM_ENABLE_EXPERIMENTAL",
        "GLM_FORCE_INLINE",
        "GLM_FORCE_Z_UP",
        "GLM_FORCE_DEFAULT_ALIGNED_GENTYPES",
    ] {
        b.define(d, None);
    }
    // FiveM builds its Lua with GLM's SSE2 code, which only x86 has (emmintrin.h): a server built for arm64 (the
    // linux-arm64 archive) failed there. Elsewhere GLM's plain C++, without intrinsics.
    match std::env::var("CARGO_CFG_TARGET_ARCH").as_deref() {
        Ok("x86") | Ok("x86_64") => {
            b.define("GLM_FORCE_SSE2", None);
        }
        _ => {
            b.define("GLM_FORCE_PURE", None);
        }
    }
    if std::env::var("CARGO_CFG_TARGET_OS").unwrap() == "windows" {
        b.define("LUA_USE_LONGJMP", None);
    } else {
        b.define("LUA_USE_POSIX", None);
    }
    b.compile("cfxlua");
}
