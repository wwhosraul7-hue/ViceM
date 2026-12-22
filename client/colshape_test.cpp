#include "colshape.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

using namespace colshape;

namespace {

int g_failed = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what.c_str());
    ++g_failed;
}

std::vector<double> numbers(const std::string& text, std::string* word) {
    std::vector<double> out;
    std::istringstream in(text);
    for (std::string w; in >> w;) {
        char* end = nullptr;
        const double v = std::strtod(w.c_str(), &end);
        if (*end) *word = w;
        else out.push_back(v);
    }
    return out;
}

int agreedPoints(const char* path) {
    std::ifstream in(path);
    int n = 0;
    for (std::string line; std::getline(in, line); ++n) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t colon = line.find(" : ");
        if (colon == std::string::npos) {
            check(false, line);
            continue;
        }
        std::string name, want;
        const std::vector<double> data = numbers(line.substr(0, colon), &name), point = numbers(line.substr(colon + 3), &want);
        const char* kinds[] = {"", "circle", "cuboid", "cylinder", "polygon", "rectangle", "sphere"};
        uint8_t kind = 0;
        for (uint8_t i = 1; i <= Sphere; ++i)
            if (name == kinds[i]) kind = i;
        Set set;
        const int id = set.create("a", kind, data);
        if (want == "bad") {
            check(id == -1, line);
            continue;
        }
        check(id == 1 && point.size() == 3, line);
        if (id != 1 || point.size() != 3) continue;
        const double p[3] = {point[0], point[1], point[2]};
        check(set.find(id)->contains(p) == (want == "in"), line);
    }
    return n;
}

std::string told(Set& set, std::vector<Place> places) {
    std::string s;
    for (const Crossing& c : set.step(std::move(places)))
        s += (c.enter ? "+" : "-") + std::to_string(c.entity) + "@" + std::to_string(c.shape) + " ";
    return s;
}

void expect(const std::string& got, const std::string& want) { check(got == want, "got \"" + got + "\", wanted \"" + want + "\""); }

void crossings() {
    Set set;
    const Place me{1, 11, {1, 0, 0}}, car{2, 0, {900, 0, 0}}, npc{3, 6, {30, 0, 0}};
    expect(told(set, {me, car}), "");
    const int small = set.create("a", Sphere, {0, 0, 0, 5}), big = set.create("b", Circle, {0, 0, 50});
    expect(told(set, {npc, car, me, me}), "+1@1 +1@2 +3@2 ");
    expect(told(set, {me, car, npc}), "");
    expect(told(set, {{1, 11, {20, 0, 0}}, {2, 0, {2, 0, 0}}}), "-1@1 +2@1 +2@2 -3@2 ");
    set.detect(big, 0, false);
    set.detect(big, 14, false);
    set.detect(99, 0, false);
    check(!set.detects(big, 0) && set.detects(big, 11) && !set.detects(big, 14) && !set.detects(big, -1) && !set.detects(99, 0), "types");
    expect(told(set, {{2, 0, {2, 0, 0}}}), "-1@2 -2@2 ");
    set.erase(small);
    check(!set.find(small) && set.find(big), "erase");
    expect(told(set, {{2, 0, {2, 0, 0}}}), "");
    check(set.create("a", Sphere, {0, 0, 0, 5}) == 3, "a number is never given twice");
    set.resourceStopped("b");
    check(!set.find(big) && !set.empty(), "resourceStopped");
    expect(told(set, {me}), "+1@3 ");
    expect(told(set, {}), "-1@3 ");
}

}  // namespace

int main(int argc, char** argv) {
    const int n = agreedPoints(argc > 1 ? argv[1] : "testdata/colshapes.txt");
    check(n > 50, "the list of points was not read");
    crossings();
    std::printf(g_failed ? "colshape test failed: %d\n" : "colshape test passed (%d points)\n", g_failed ? g_failed : n);
    return g_failed ? 1 : 0;
}
