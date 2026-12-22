// The text shared by scripts and the vehicle plate node. See proto::Plate.
#pragma once
#include <string>

namespace plate {
inline bool normalize(std::string& value) {
    if (value.empty() || value.size() > 8 || value.front() == ' ' || value.back() == ' ') return false;
    for (char& c : value) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c != ' ' && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return false;
    }
    return true;
}
}  // namespace plate
