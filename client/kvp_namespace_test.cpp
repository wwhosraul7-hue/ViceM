// Portable on-disk regression for the path used by the real client KVP reader and writer.
#include "kvp_namespace.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace {
struct TempDir {
    fs::path path = fs::temp_directory_path() /
        ("vimp-kvp-namespace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDir() {
        if (!fs::create_directory(path)) throw std::runtime_error("could not create scratch directory");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void check(bool condition, const char* why) {
    if (!condition) throw std::runtime_error(why);
}

void write(const fs::path& path, const char* data) {
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    check(static_cast<bool>(out), "fixture write failed");
}

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
}  // namespace

int main() {
    try {
        const TempDir d;
        const auto a = kvp_namespace::file(d.path, " alpha.example:7788 ", "garage");
        const auto b = kvp_namespace::file(d.path, "beta.example:7788", "garage");
        const auto port = kvp_namespace::file(d.path, "alpha.example:7789", "garage");
        const auto otherResource = kvp_namespace::file(d.path, "alpha.example:7788", "inventory");
        const auto legacy = d.path / "vimp-kvp-garage.txt";
        check(!a.empty() && !b.empty() && !port.empty() && !otherResource.empty(), "valid scopes need a file");
        check(a == kvp_namespace::file(d.path, "ALPHA.EXAMPLE:7788", "garage"), "host case or surrounding whitespace changed the scope");
        check(a.parent_path() == d.path && b.parent_path() == d.path, "scope escaped the client data folder");
        check(a != b && a != port && a != otherResource && a != legacy, "different scopes must not share a file");
        check(kvp_namespace::file(d.path, "", "garage").empty(), "missing server must not fall back to legacy storage");
        check(kvp_namespace::file(d.path, "alpha.example:7788", "").empty(), "missing resource must not have a file");

        write(legacy, "previous preference");
        check(!fs::exists(a) && !fs::exists(b), "legacy storage without a known owner must not populate either scope");
        write(a, "red");
        check(!fs::exists(b), "a server with the same resource name saw another server's save");
        write(b, "blue");
        check(read(kvp_namespace::file(d.path, "alpha.example:7788", "garage")) == "red", "returning to the original server must retain its save");
        check(read(b) == "blue" && read(legacy) == "previous preference", "writes must not touch another scope or the legacy file");
        std::puts("kvp_namespace_test: all checks passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "kvp_namespace_test: %s\n", e.what());
        return 1;
    }
}
