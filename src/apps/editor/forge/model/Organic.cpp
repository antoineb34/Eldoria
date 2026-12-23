#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <random>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;
using math::Vec3;
constexpr auto tau = 2 * std::numbers::pi_v<float>;
using Ring = std::vector<std::size_t>;

[[noreturn]] void invalid(const std::string& message) {
    throw ForgeError(ErrorKind::Operation, "Organic mesh: " + message);
}

bool within(Vec3 p, float lo, float hi) {
    return p.x >= lo && p.x <= hi && p.y >= lo && p.y <= hi && p.z >= lo && p.z <= hi;
}

Vec3 tint(Vec3 rgb, float value) {
    return {std::min(1.f, rgb.x * value), std::min(1.f, rgb.y * value), std::min(1.f, rgb.z * value)};
}

// All components share just one palette and mesh. Separate closed shells keep
// connected selections useful for moving a branch, crown or stone after creation.
class Builder {
public:
    Builder(graphics::ModelDocument& document, const AddOrganic& options)
        : document_(document), options_(options), random_(options.seed),
          mesh_{.id=document.allocateId(), .name=options.name} {}

    void build() {
        switch (options_.kind) {
        case OrganicKind::Tree: tree(); break;
        case OrganicKind::Rock: rocks(); break;
        case OrganicKind::Crown: {
            const auto s = size({92,62,92});
            mass({0,0,0}, s, options_.color.value_or(Vec3{.35f,.49f,.20f}), true);
            break;
        }
        case OrganicKind::Sweep:
            if (options_.size || options_.sections.size() < 2 || options_.sections.size() > 64)
                invalid("use 2..64 sweep sections instead of size");
            sweep(options_.sections, options_.color.value_or(Vec3{.53f,.34f,.21f}), options_.sides);
            break;
        default: invalid("unknown shape");
        }
        connectFaces(document_, mesh_);
        document_.nodes.push_back({.id=document_.allocateId(), .name=mesh_.name, .mesh=mesh_.id});
        document_.meshes.push_back(std::move(mesh_));
    }

private:
    Vec3 size(Vec3 fallback) const {
        const auto dimensions = options_.size.value_or(fallback);
        if (!within(dimensions, 32, 2048)) invalid("use XYZ sizes between 32 and 2048");
        return dimensions;
    }

    // Consume a specified number of MT bits per call. Unlike uniform_real_distribution,
    // this gives reproducible samples across standard library implementations.
    float jitter(float amount) {
        return (static_cast<float>(random_() >> 8) / 8388608.f - 1.f) * options_.variation * amount;
    }

    std::size_t point(Vec3 p) {
        p = p + options_.base;
        p = {std::round(p.x), std::round(p.y) - options_.sink, std::round(p.z)};
        mesh_.vertices.push_back({document_.allocateId(), p});
        return mesh_.vertices.size() - 1;
    }

    Id palette(Vec3 rgb) {
        auto [entry, fresh] = colors_.try_emplace(std::array{rgb.x, rgb.y, rgb.z}, 0);
        if (fresh) {
            entry->second = document_.allocateId();
            document_.materials.push_back({.id=entry->second,
                .name=options_.name + " shade " + std::to_string(entry->second), .color=rgb});
        }
        return entry->second;
    }

    void triangle(std::size_t a, std::size_t b, std::size_t c, Id color) {
        const auto origin = mesh_.vertices[a].position;
        const auto cross = (mesh_.vertices[b].position - origin).cross(mesh_.vertices[c].position - origin);
        if (cross.dot(cross) == 0)
            invalid("triangle collapsed on the native grid. Widen the sections, space them out or reduce sides.");
        Face face{.id=document_.allocateId(), .material=color, .shading=Shading::Flat};
        for (auto index : {a,b,c}) face.corners.push_back({document_.allocateId(),mesh_.vertices[index].id,0});
        mesh_.faces.push_back(std::move(face));
    }

    // Clockwise exterior faces in the mesh editor's Y-up coordinates. One
    // vertex per ring sample is reused across both material and facet boundaries.
    void join(const Ring& lower, const Ring& upper, Id color) {
        for (std::size_t i=0; i<lower.size(); ++i) {
            const auto j = (i+1) % lower.size();
            triangle(lower[i], lower[j], upper[i], color);
            triangle(lower[j], upper[j], upper[i], color);
        }
    }

    void cap(const Ring& ring, Vec3 center, Id color, bool top) {
        const auto tip = point(center);
        for (std::size_t i=0; i<ring.size(); ++i) {
            const auto j = (i+1) % ring.size();
            triangle(tip, ring[top ? i : j], ring[top ? j : i], color);
        }
    }

    void sweep(const std::vector<SweepSection>& spine, Vec3 rgb, unsigned sides) {
        std::vector<Vec3> direction;
        for (std::size_t i=0; i<spine.size(); ++i) {
            const auto& s = spine[i];
            if (!within(s.center,-4096,4096) || !(s.radiusU >= 2 && s.radiusU <= 1024 &&
                    s.radiusV >= 2 && s.radiusV <= 1024))
                invalid("use finite section centres within +/-4096 and radii 2..1024");
            if (i) {
                const auto delta = s.center - spine[i-1].center;
                if (delta.length() < 2) invalid("adjacent sweep sections must be at least two units apart");
                direction.push_back(delta.normalized());
            }
        }
        Ring previous;
        Vec3 u;
        const float phase = jitter(.6f);
        for (std::size_t k=0; k<spine.size(); ++k) {
            const auto& s = spine[k];
            const auto tangent = (direction[k ? k-1 : 0] + direction[std::min(k,direction.size()-1)]).normalized();
            if (!k) u = std::abs(tangent.x) < .85f ? Vec3{1,0,0} : Vec3{0,0,1};
            // Carry the last radial axis into the next section plane to
            // avoid sudden quarter-turns when the spine crosses vertical.
            u = u - tangent*tangent.dot(u);
            if (tangent.length() < .99f || u.length() < .05f)
                invalid("section reverses direction. Insert a bend with more intermediate sections.");
            u = u.normalized();
            const auto v = u.cross(tangent);
            Ring ring;
            for (unsigned i=0; i<sides; ++i) {
                const auto angle = phase + tau*i/sides;
                const auto radius = 1.f + jitter(.11f);
                ring.push_back(point(s.center + u*(s.radiusU*radius*std::cos(angle))
                                               + v*(s.radiusV*radius*std::sin(angle))));
            }
            if (k) join(previous,ring,palette(tint(rgb,k==1 ? .87f : 1.f)));
            else cap(ring,s.center,palette(tint(rgb,.75f)),false);
            previous = std::move(ring);
        }
        cap(previous,spine.back().center,palette(tint(rgb,1.14f)),true);
    }

    // A grounded split rock and a hanging leaf canopy share a section
    // builder. The canopy has scalloped lower tips and an uneven skirt.
    void mass(Vec3 foot, Vec3 dimensions, Vec3 rgb, bool leaves) {
        const auto n = options_.sides;
        const auto phase = jitter(2.9f);
        const auto leanX = jitter(.13f), leanZ = jitter(.13f);
        const auto at = [&](float x, float y, float z) {
            return foot + Vec3{dimensions.x*(x + y*leanX), dimensions.y*y, dimensions.z*(z + y*leanZ)};
        };
        Ring lower, waist, upper;
        for (unsigned i=0; i<n; ++i) {
            const auto a = phase + tau*(i + jitter(.14f))/n;
            const auto x = std::cos(a)*.5f, z = std::sin(a)*.5f;
            const float skirt = leaves ? (i%2 ? .72f : 1.04f) : .88f;
            const auto r = 1.f + jitter(.14f);
            const auto bottom = leaves ? (i%2 ? .21f : .035f) + jitter(.035f) : 0.f;
            lower.push_back(point(at(x*r*skirt,bottom,z*r*skirt)));
            waist.push_back(point(at(x*r,.43f + jitter(.08f),z*r)));
            const auto tip = (leaves ? .51f : .68f) + jitter(.15f);
            upper.push_back(point(at(x*tip,.84f + jitter(.075f),z*tip)));
        }
        cap(lower,at(0,leaves ? .17f : 0.f,0),palette(tint(rgb,.60f)),false);
        join(lower,waist,palette(tint(rgb,.82f)));
        join(waist,upper,palette(rgb));
        cap(upper,at(0,1,0),palette(tint(rgb,1.16f)),true);
    }

    void rocks() {
        const auto s = size({98,56,85});
        const auto color = options_.color.value_or(Vec3{.48f,.46f,.43f});
        mass({},s,color,false);
        const auto phase = jitter(2.8f);
        for (unsigned i=1; i<options_.count; ++i) {
            const auto a = phase + i*2.399963f + jitter(.29f);
            const auto scale = .52f + jitter(.10f);
            mass({.48f*s.x*std::cos(a),0,.48f*s.z*std::sin(a)}, s*scale,
                 tint(color,i%2 ? .91f : 1.06f),false);
        }
    }

    void tree() {
        const auto s = size({126,198,113});
        if (s.x < 64 || s.z < 64 || s.y < 96)
            invalid("tree dimensions must be at least [64,96,64] to keep forks and crowns distinct");
        const auto bark = options_.color.value_or(Vec3{.52f,.37f,.22f});
        const auto leaf = options_.leaves.value_or(Vec3{.37f,.53f,.24f});
        const auto radius = std::max(6.f,.075f*std::min(s.x,s.z));
        const auto lean = jitter(.125f);
        const Vec3 low{jitter(.06f)*s.x,.25f*s.y,jitter(.04f)*s.z};
        const Vec3 fork{s.x*lean,.50f*s.y,s.z*jitter(.08f)};
        const Vec3 leader{fork.x+low.x,.79f*s.y,fork.z+low.z};
        sweep({{{},radius*1.6f,radius*1.4f},{low,radius,radius},{fork,radius*.79f,radius*.82f},
               {leader,radius*.62f,radius*.62f}},bark,options_.sides);
        const auto phase = jitter(3.f);
        for (unsigned i=0; i<options_.count; ++i) {
            const auto a = phase + i*2.399963f + jitter(.27f);
            const auto height = static_cast<float>(i)/options_.count;
            const auto start = low + (fork-low)*(.39f + height*.69f);
            const Vec3 reach{std::cos(a)*s.x*(.31f + jitter(.055f)),0,
                             std::sin(a)*s.z*(.31f + jitter(.055f))};
            const auto elbow = start + reach*.53f + Vec3{0,s.y*.12f,0};
            auto tip = start + reach;
            tip.y = s.y*(.56f + height*.18f + jitter(.05f));
            const auto arm = std::max(3.f,radius*.54f);
            sweep({{start,arm*1.2f,arm*1.2f},{elbow,arm,arm},{tip,arm*.87f,arm*.87f}},bark,5);
            const Vec3 spread{s.x*(.48f + jitter(.09f)), s.y*(.31f + jitter(.055f)), s.z*(.51f + jitter(.08f))};
            mass(tip-Vec3{0,.33f*spread.y,0}, spread, tint(leaf,i%2 ? .90f : 1.f),true);
        }
        mass(leader-Vec3{0,.10f*s.y,0}, {s.x*.60f,s.y*.31f,s.z*.60f},tint(leaf,1.07f),true);
    }

    graphics::ModelDocument& document_;
    const AddOrganic& options_;
    std::mt19937 random_;
    Mesh mesh_;
    std::map<std::array<float,3>, Id> colors_;
};
}

void apply(ModelDraft& draft, const AddOrganic& command) {
    if (command.name.empty() || std::ranges::any_of(draft.document.meshes,
        [&](const auto& item){ return item.name == command.name; }))
        invalid("a unique mesh name is required");
    if (command.seed > 2147483647u || command.sides < 5 || command.sides > 12 || command.count < 1 ||
        command.count > 9 || command.sink > 256 || !(command.variation >= 0 && command.variation <= 1) ||
        !within(command.base,-4096,4096))
        invalid("use seed 0..2147483647, 5..12 sides, 1..9 parts, sink 0..256, variation 0..1 and base within +/-4096");
    if ((command.kind != OrganicKind::Sweep && !command.sections.empty()) ||
        (command.kind != OrganicKind::Tree && command.leaves))
        invalid("only sweeps use sections and only trees have a separate leaves color");
    if ((command.color && !within(*command.color,0,1)) || (command.leaves && !within(*command.leaves,0,1)))
        invalid("color and leaves require RGB channels in [0,1]");
    Builder(draft.document,command).build();
}
}
