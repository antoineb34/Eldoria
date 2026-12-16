#include "TriangulateFace.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace eld::graphics {
namespace {

using Point = std::array<double, 2>;
using Position = std::array<double, 3>;

constexpr double Epsilon = 1e-10;

double side(const Point& a, const Point& b, const Point& p) {
    return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
}

bool onSegment(const Point& a, const Point& b, const Point& p, double distance) {
    return std::abs(distance) <= Epsilon &&
        p[0] >= std::min(a[0], b[0]) - Epsilon && p[0] <= std::max(a[0], b[0]) + Epsilon &&
        p[1] >= std::min(a[1], b[1]) - Epsilon && p[1] <= std::max(a[1], b[1]) + Epsilon;
}

bool straddles(double a, double b) {
    return (a > Epsilon && b < -Epsilon) || (a < -Epsilon && b > Epsilon);
}

bool intersect(const Point& a, const Point& b, const Point& c, const Point& d) {
    const double abc = side(a, b, c), abd = side(a, b, d), cda = side(c, d, a), cdb = side(c, d, b);
    return (straddles(abc, abd) && straddles(cda, cdb)) ||
        onSegment(a, b, c, abc) || onSegment(a, b, d, abd) ||
        onSegment(c, d, a, cda) || onSegment(c, d, b, cdb);
}

}

std::vector<std::array<std::size_t, 3>> triangulateFace(const model_document::Mesh& mesh,
                                                        const model_document::Face& face) {
    const auto size = face.corners.size();
    if (size < 3 || size > 4096) {
        throw std::invalid_argument("Triangulation requires 3 to 4096 corners");
    }
    const auto origin = mesh.vertices.at(face.corners.front().vertex).position;
    std::vector<Position> positions;
    positions.reserve(size);
    double extent = 0;
    for (const auto& corner : face.corners) {
        const auto p = mesh.vertices.at(corner.vertex).position;
        const auto& position = positions.emplace_back(Position{double(p.x) - origin.x,
                                                               double(p.y) - origin.y,
                                                               double(p.z) - origin.z});
        for (const auto coordinate : position) {
            if (!std::isfinite(coordinate)) {
                throw std::invalid_argument("Face contains a nonfinite position");
            }
            extent = std::max(extent, std::abs(coordinate));
        }
    }
    if (extent == 0) {
        throw std::invalid_argument("Face collapses to a single position");
    }

    for (auto& point : positions) {
        for (auto& coordinate : point) {
            coordinate /= extent;
        }
    }
    Position normal{};
    for (std::size_t i = 0; i < size; ++i) {
        const auto& a = positions[i];
        const auto& b = positions[(i + 1) % size];
        normal[0] += a[1] * b[2] - a[2] * b[1];
        normal[1] += a[2] * b[0] - a[0] * b[2];
        normal[2] += a[0] * b[1] - a[1] * b[0];
    }
    const auto axis = static_cast<std::size_t>(std::ranges::max_element(normal, {}, [](double n) { return std::abs(n); }) - normal.begin());
    const double scale = std::abs(normal[axis]);
    if (scale <= Epsilon) {
        throw std::invalid_argument("Face has no stable polygon normal");
    }
    std::vector<Point> points;
    points.reserve(size);
    for (const auto& point : positions) {
        const double distance = point[0] * normal[0] + point[1] * normal[1] + point[2] * normal[2];
        if (std::abs(distance) > scale * 1e-5) {
            throw std::invalid_argument("Triangulation requires a planar polygon");
        }
        points.push_back({point[(axis + 1) % 3], point[(axis + 2) % 3]});
    }
    const double winding = normal[axis] > 0 ? 1 : -1;
    for (std::size_t i = 0; i < size; ++i) {
        const auto next = (i + 1) % size;
        if (std::hypot(points[i][0] - points[next][0], points[i][1] - points[next][1]) <= Epsilon) {
            throw std::invalid_argument("Polygon has a zero-length edge");
        }
        for (std::size_t j = i + 2; j < size; ++j) {
            const auto other = (j + 1) % size;
            if (other != i && intersect(points[i], points[next], points[j], points[other])) {
                throw std::invalid_argument("Polygon boundary intersects itself");
            }
        }
    }

    std::vector<std::size_t> remaining(size);
    std::iota(remaining.begin(), remaining.end(), 0);
    std::vector<std::array<std::size_t, 3>> triangles;
    triangles.reserve(size - 2);
    while (remaining.size() > 3) {
        bool clipped = false;
        for (std::size_t i = 0; i < remaining.size(); ++i) {
            const auto a = remaining[(i + remaining.size() - 1) % remaining.size()];
            const auto b = remaining[i];
            const auto c = remaining[(i + 1) % remaining.size()];
            if (side(points[a], points[b], points[c]) * winding <= Epsilon) {
                continue;
            }
            const bool containsCorner = std::ranges::any_of(remaining, [&](std::size_t p) {
                return p != a && p != b && p != c &&
                    side(points[a], points[b], points[p]) * winding >= -Epsilon &&
                    side(points[b], points[c], points[p]) * winding >= -Epsilon &&
                    side(points[c], points[a], points[p]) * winding >= -Epsilon;
            });
            if (!containsCorner) {
                triangles.push_back({a, b, c});
                remaining.erase(remaining.begin() + i);
                clipped = true;
                break;
            }
        }
        if (!clipped) {
            throw std::invalid_argument("Polygon has no nondegenerate triangulation");
        }
    }
    if (side(points[remaining[0]], points[remaining[1]], points[remaining[2]]) * winding <= Epsilon) {
        throw std::invalid_argument("Polygon triangulation would produce a collapsed triangle");
    }
    triangles.push_back({remaining[0], remaining[1], remaining[2]});
    return triangles;
}

}
