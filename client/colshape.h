#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace colshape {

enum Kind : uint8_t { Circle = 1, Cuboid, Cylinder, Polygon, Rectangle, Sphere };

constexpr int kTypes = 14;

struct Place {
    int entity = 0;
    int type = 0;
    double pos[3] = {};
};

struct Crossing {
    bool enter = false;
    int entity = 0, shape = 0;
};

struct Shape {
    int id = 0;
    std::string resource;
    uint8_t kind = 0;
    std::vector<double> data;
    double low[3] = {}, high[3] = {}, sin = 0, cos = 1;
    uint16_t unseen = 0;

    bool contains(const double (&p)[3]) const {
        for (int i = 0; i < 3; ++i)
            if (!(low[i] <= p[i] && p[i] <= high[i])) return false;
        const auto square = [&](size_t i) { return (p[i] - data[i]) * (p[i] - data[i]); };
        switch (kind) {
        case Circle: return square(0) + square(1) <= data[2] * data[2];
        case Cylinder: return square(0) + square(1) <= data[3] * data[3];
        case Sphere: return square(0) + square(1) + square(2) <= data[3] * data[3];
        case Rectangle: {
            const double x = p[0] - data[0], y = p[1] - data[1];
            return std::fabs(x * cos + y * sin) <= data[3] / 2 && std::fabs(y * cos - x * sin) <= data[4] / 2;
        }
        case Polygon: {
            bool inside = false;
            for (size_t i = 2, j = data.size() - 2; i < data.size(); j = i, i += 2) {
                const double ax = data[i], ay = data[i + 1], bx = data[j], by = data[j + 1];
                if ((ay > p[1]) != (by > p[1]) && p[0] < (bx - ax) * (p[1] - ay) / (by - ay) + ax) inside = !inside;
            }
            return inside;
        }
        default: return true;
        }
    }
};

inline bool measure(Shape& s) {
    constexpr double kEndless = std::numeric_limits<double>::infinity();
    const std::vector<double>& d = s.data;
    for (double v : d)
        if (!(std::fabs(v) <= FLT_MAX)) return false;
    double middle[3] = {}, half[3] = {kEndless, kEndless, kEndless};
    const auto set = [&](double x, double y, double z, double w, double l, double h) {
        middle[0] = x, middle[1] = y, middle[2] = z, half[0] = w, half[1] = l, half[2] = h;
    };
    if (s.kind == Circle && d.size() == 3) {
        set(d[0], d[1], 0, d[2], d[2], kEndless);
    } else if (s.kind == Cuboid && d.size() == 6) {
        set(d[0], d[1], d[2], d[3] / 2, d[4] / 2, d[5] / 2);
    } else if (s.kind == Cylinder && d.size() == 5) {
        set(d[0], d[1], d[2], d[3], d[3], d[4] / 2);
    } else if (s.kind == Sphere && d.size() == 4) {
        set(d[0], d[1], d[2], d[3], d[3], d[3]);
    } else if (s.kind == Rectangle && d.size() == 6 && d[3] > 0 && d[4] > 0) {
        s.sin = std::sin(d[5]);
        s.cos = std::cos(d[5]);
        const double sn = std::fabs(s.sin) / 2, cs = std::fabs(s.cos) / 2;
        set(d[0], d[1], 0, d[3] * cs + d[4] * sn, d[3] * sn + d[4] * cs, kEndless);
    } else if (s.kind == Polygon && d.size() >= 8 && d.size() % 2 == 0 && d[0] <= d[1]) {
        s.low[0] = s.low[1] = kEndless;
        s.high[0] = s.high[1] = -kEndless;
        s.low[2] = d[0];
        s.high[2] = d[1];
        for (size_t i = 2; i < d.size(); ++i) {
            s.low[i % 2] = std::fmin(s.low[i % 2], d[i]);
            s.high[i % 2] = std::fmax(s.high[i % 2], d[i]);
        }
        return true;
    } else {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!(half[i] > 0)) return false;
        s.low[i] = middle[i] - half[i];
        s.high[i] = middle[i] + half[i];
    }
    return true;
}

class Set {
public:
    int create(const std::string& resource, uint8_t kind, std::vector<double> data) {
        Shape s;
        s.resource = resource;
        s.kind = kind;
        s.data = std::move(data);
        if (last_ == std::numeric_limits<int>::max() || !measure(s)) return -1;
        s.id = ++last_;
        shapes_.push_back(std::move(s));
        changed_ = true;
        return last_;
    }

    const Shape* find(int id) const {
        const auto it = std::lower_bound(shapes_.begin(), shapes_.end(), id, [](const Shape& s, int n) { return s.id < n; });
        return it != shapes_.end() && it->id == id ? &*it : nullptr;
    }

    bool empty() const { return shapes_.empty(); }

    void erase(int id) {
        dropWhere([&](const Shape& s) { return s.id == id; });
    }

    void resourceStopped(const std::string& resource) {
        dropWhere([&](const Shape& s) { return s.resource == resource; });
    }

    void detect(int id, int type, bool on) {
        Shape* s = const_cast<Shape*>(find(id));
        if (!s || type < 0 || type >= kTypes) return;
        const uint16_t bit = static_cast<uint16_t>(1u << type);
        const uint16_t unseen = static_cast<uint16_t>(on ? s->unseen & ~bit : s->unseen | bit);
        changed_ |= unseen != s->unseen;
        s->unseen = unseen;
    }

    bool detects(int id, int type) const {
        const Shape* s = find(id);
        return s && type >= 0 && type < kTypes && !(s->unseen & (1u << type));
    }

    std::vector<Crossing> step(std::vector<Place> places) {
        std::vector<Crossing> out;
        if (shapes_.empty()) {
            seen_.clear();
            return out;
        }
        std::stable_sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return a.entity < b.entity; });
        std::vector<Seen> now;
        now.reserve(places.size());
        size_t was = 0;
        for (const Place& p : places) {
            if (!now.empty() && now.back().place.entity == p.entity) continue;
            for (; was < seen_.size() && seen_[was].place.entity < p.entity; ++was) left(seen_[was], out);
            Seen s;
            if (was < seen_.size() && seen_[was].place.entity == p.entity) s = std::move(seen_[was++]);
            const bool still = !changed_ && s.place.entity == p.entity && s.place.type == p.type && std::equal(p.pos, p.pos + 3, s.place.pos);
            s.place = p;
            if (!still) {
                std::vector<int> inside;
                for (const Shape& shape : shapes_)
                    if (!(shape.unseen & (1u << p.type)) && shape.contains(p.pos)) inside.push_back(shape.id);
                for (int id : s.inside)
                    if (!std::binary_search(inside.begin(), inside.end(), id) && find(id)) out.push_back({false, p.entity, id});
                for (int id : inside)
                    if (!std::binary_search(s.inside.begin(), s.inside.end(), id)) out.push_back({true, p.entity, id});
                s.inside = std::move(inside);
            }
            now.push_back(std::move(s));
        }
        for (; was < seen_.size(); ++was) left(seen_[was], out);
        seen_ = std::move(now);
        changed_ = false;
        return out;
    }

private:
    struct Seen {
        Place place;
        std::vector<int> inside;
    };

    template <typename F>
    void dropWhere(F gone) {
        const size_t before = shapes_.size();
        shapes_.erase(std::remove_if(shapes_.begin(), shapes_.end(), gone), shapes_.end());
        changed_ |= shapes_.size() != before;
    }

    void left(const Seen& s, std::vector<Crossing>& out) const {
        for (int id : s.inside)
            if (find(id)) out.push_back({false, s.place.entity, id});
    }

    int last_ = 0;
    std::vector<Shape> shapes_;
    std::vector<Seen> seen_;
    bool changed_ = false;
};

}  // namespace colshape
