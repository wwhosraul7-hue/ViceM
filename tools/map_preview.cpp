// Offline VI:MP RMP validator and top-down placement preview.
// Reads a locally authored .rmp map, never an archive, model, manifest or game installation.
#include "../client/mapper.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

struct Bounds {
    double low[3] = {}, high[3] = {};
    bool any = false;
    void add(const float pos[3]) {
        for (size_t i = 0; i < 3; ++i) {
            const auto v = static_cast<double>(pos[i]);
            low[i] = any ? std::min(low[i], v) : v;
            high[i] = any ? std::max(high[i], v) : v;
        }
        any = true;
    }
};

Bounds boundsOf(const mapper::Map& map) {
    Bounds b;
    for (const auto& p : map.items) b.add(p.pos);
    for (const auto& h : map.hides) b.add(h.pos);
    return b;
}

void triplet(std::ostream& out, const double abc[3]) {
    out << '[' << abc[0] << ',' << abc[1] << ',' << abc[2] << ']';
}

void jsonString(std::ostream& out, std::string_view s) {
    out << '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c <= 0x1f) {
            constexpr char hex[] = "0123456789abcdef";
            out << "\\u00" << hex[c >> 4] << hex[c & 15];
        } else out << c;
    }
    out << '"';
}

void jsonReport(std::ostream& out, const mapper::Map& map, const mapper::RmpDiagnostics& diag, const Bounds& b) {
    out << "{\"schema\":1,\"format\":\"rmp\",\"format_version\":" << diag.version
        << ",\"valid\":" << (map.error.empty() ? "true" : "false")
        << ",\"props\":" << map.items.size() << ",\"hides\":" << map.hides.size()
        << ",\"ignored_vehicles\":" << map.vehicles << ",\"bounds_m\":";
    if (!b.any) out << "null";
    else {
        out << "{\"min\":";
        triplet(out, b.low);
        out << ",\"max\":";
        triplet(out, b.high);
        out << '}';
    }
    out << ",\"issue_count\":" << diag.issueCount << ",\"error\":";
    if (map.error.empty()) out << "null"; else jsonString(out, map.error);
    out << ",\"issues\":[";
    bool first = true;
    for (const auto& issue : diag.issues) {
        if (!first) out << ',';
        first = false;
        out << "{\"line\":" << issue.line << ",\"code\":";
        jsonString(out, issue.code);
        out << '}';
    }
    out << "]}\n";
}

void svgPreview(std::ostream& out, const mapper::Map& map, const Bounds& b) {
    out << R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="900" height="650" viewBox="0 0 900 650" role="img" aria-label="VI:MP authored placements">
  <title>VI:MP local map preview</title>
  <defs><pattern id="grid" width="34" height="34" patternUnits="userSpaceOnUse"><path d="M34 0H0V34" fill="none" stroke="#2f2842" stroke-width="1"/></pattern></defs>
  <rect width="900" height="650" fill="#151222" rx="20"/>
  <rect x="26" y="105" width="848" height="500" rx="10" fill="#1c192d" stroke="#3d3557"/>
  <rect x="26" y="105" width="848" height="500" rx="10" fill="url(#grid)"/>
  <path d="M27 8H515L510 13H27Z" fill="#f94689"/><path d="M516 8H711L706 13H511Z" fill="#ff9a4a"/><path d="M712 8H873V13H707Z" fill="#35d0c8"/>
  <g fill="#fcf1de" font-family="system-ui,sans-serif">
    <text x="36" y="54" font-size="28" font-weight="700">VI:MP / Map preview</text>
    <text x="36" y="78" font-size="13" fill="#bab0cd">Local RMP placement plan · not a game render</text>
)svg";
    out << "    <text x=\"862\" y=\"78\" font-size=\"13\" text-anchor=\"end\">"
        << map.items.size() << " props · " << map.hides.size() << " hides · "
        << map.vehicles << " vehicles ignored</text>\n";
    out << R"svg(    <text x="44" y="630" font-size="12" fill="#35d0c8">● Prop</text><text x="112" y="630" font-size="12" fill="#f7a54d">○ Hide</text>
    <text x="860" y="630" font-size="12" text-anchor="end" fill="#bab0cd">+X right · +Y up</text>
  </g>
)svg";
    if (!b.any) {
        out << "  <text x=\"450\" y=\"355\" text-anchor=\"middle\" fill=\"#bab0cd\" font-family=\"system-ui,sans-serif\">No prop or hide placements</text>\n</svg>\n";
        return;
    }
    // Identical scales in X/Y; degenerate one-point maps stay centered. Bounds include hides.
    const double spanX = std::max(1.0, b.high[0] - b.low[0]);
    const double spanY = std::max(1.0, b.high[1] - b.low[1]);
    const double metersToPixels = std::min(758.0 / spanX, 416.0 / spanY);
    const auto x = [&](float mx) { return 450.0 + (mx - (b.high[0] + b.low[0]) / 2.0) * metersToPixels; };
    const auto y = [&](float my) { return 355.0 - (my - (b.high[1] + b.low[1]) / 2.0) * metersToPixels; };
    out << std::fixed << std::setprecision(2);
    for (const auto& h : map.hides)
        out << "  <circle class=\"hide\" cx=\"" << x(h.pos[0]) << "\" cy=\"" << y(h.pos[1])
            << "\" r=\"5\" fill=\"none\" stroke=\"#f7a54d\" stroke-width=\"1.5\"/>\n";
    for (const auto& p : map.items)
        out << "  <circle class=\"prop\" cx=\"" << x(p.pos[0]) << "\" cy=\"" << y(p.pos[1])
            << "\" r=\"3.5\" fill=\"#35d0c8\" stroke=\"#122227\" stroke-width=\"0.8\"/>\n";
    out << "  <text x=\"450\" y=\"630\" font-family=\"system-ui,sans-serif\" font-size=\"12\" fill=\"#bab0cd\" text-anchor=\"middle\">Z range "
        << b.low[2] << " to " << b.high[2] << " m</text>\n</svg>\n";
}

bool isRmp(const std::filesystem::path& path) {
    auto ext = path.extension().native();
    for (auto& c : ext) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    return ext == std::filesystem::path(".rmp").native();
}

int inspect(const std::filesystem::path& file, bool json) {
#ifdef _WIN32
    // The same JSON/SVG bytes as on Linux and Mac, even with stdout redirected to a file.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::cout.imbue(std::locale::classic());
    std::cout << std::setprecision(9);
    std::error_code error;
    if (!isRmp(file) || !std::filesystem::is_regular_file(file, error)) {
        std::cerr << "expected a regular .rmp placement file\n";
        return 2;
    }
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        std::cerr << "could not open the .rmp placement file\n";
        return 2;
    }
    // A bounded read also guards against the file growing after the initial path check.
    std::string text(mapper::kMaxFileBytes + 1, '\0');
    stream.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (stream.bad() || (!stream && !stream.eof())) {
        std::cerr << "could not read the .rmp placement file\n";
        return 2;
    }
    text.resize(static_cast<size_t>(stream.gcount()));
    mapper::RmpDiagnostics diag;
    const auto map = mapper::parseRmp(text, &diag);
    const auto b = boundsOf(map);
    if (json) {
        jsonReport(std::cout, map, diag, b);
        return map.error.empty() ? 0 : 1;
    }
    if (!map.error.empty()) {
        std::cerr << "map needs correction before preview; run --json for line diagnostics\n";
        return 1;
    }
    svgPreview(std::cout, map, b);
    return 0;
}

int usage() {
    std::cerr << "usage: vimp-map-preview (--json|--svg) authored-map.rmp\n";
    return 2;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return usage();
    const std::wstring_view mode = argv[1];
    if (mode != L"--json" && mode != L"--svg") return usage();
    return inspect(argv[2], mode == L"--json");
}
#else
int main(int argc, char** argv) {
    if (argc != 3) return usage();
    const std::string_view mode = argv[1];
    if (mode != "--json" && mode != "--svg") return usage();
    return inspect(argv[2], mode == "--json");
}
#endif
