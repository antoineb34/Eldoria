#include "world/procedural/Contour.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <map>

#include "graphics/region/terrain/TerrainShape.h"
#include "world/WorldSession.h"
#include "world/procedural/LayoutGeometry.h"
#include "world/procedural/ProceduralTerrain.h"

namespace eld::forge {
namespace {

using Position = world::TerrainLayerPosition;
using Point = LayoutPoint;
using Local = world::TileLocalPosition;
using Turn = world::QuarterTurn;
namespace terrain = graphics::terrain;

struct Mask {
    std::uint64_t area = 0;
    std::uint32_t edges = 0;
};

// Stagger samples very slightly away from exact diagonals. The edge samples
// on adjacent cells see the same world points even across a region boundary.
Mask sampleMask(auto inside, double inset) {
    Mask mask;
    for (int y=0; y<8; ++y) {
        for (int x=0; x<8; ++x)
            if (inside((x+.53)/8, (y+.49)/8)) mask.area |= std::uint64_t{1} << (8*y+x);
        const double t = (y+.5)/8;
        if (inside(inset,t)) mask.edges |= 1u << y;
        if (inside(1-inset,t)) mask.edges |= 1u << (8+y);
        if (inside(t,inset)) mask.edges |= 1u << (16+y);
        if (inside(t,1-inset)) mask.edges |= 1u << (24+y);
    }
    return mask;
}

struct Pattern {
    Mask mask;
    std::uint8_t shape;
    Turn turn;
};

const auto& patterns() {
    // Use the actual terrain builder tables. Graphics indexes the 12 native
    // overlay shapes at 1..12, reserving zero for bare underlay.
    static const auto result = [] {
        std::vector<Pattern> shapes;
        for (int i=0; i<12; ++i) {
            const auto& points = terrain::pointPattern(i+1);
            const auto& faces = terrain::elementPattern(i+1);
            for (int turn=0; turn<(i ? 4 : 1); ++turn) {
                const auto local = [&](int v) {
                    const int type = points[terrain::rotateTriangleIndex(v,turn)];
                    return terrain::point(terrain::rotatePointType(type,turn)).local;
                };
                const auto covered = [&](double x, double y) {
                    const auto side = [&](Local a, Local b) {
                        return (b.x-a.x)*(y-a.y) - (b.y-a.y)*(x-a.x);
                    };
                    for (std::size_t k=0; k<faces.size(); k+=4) {
                        if (!faces[k]) continue;
                        const auto a=local(faces[k+1]), b=local(faces[k+2]), c=local(faces[k+3]);
                        const auto ab=side(a,b), bc=side(b,c), ca=side(c,a);
                        if ((ab>=0 && bc>=0 && ca>=0) || (ab<=0 && bc<=0 && ca<=0)) return true;
                    }
                    return false;
                };
                shapes.push_back({sampleMask(covered,.001),std::uint8_t(i),Turn(turn)});
            }
        }
        return shapes;
    }();
    return result;
}

struct Station { Point center; double ticks, radius; };

Station mix(const Station& a, const Station& b, double t) {
    return {{std::lerp(a.center.x,b.center.x,t),std::lerp(a.center.y,b.center.y,t)},
        std::lerp(a.ticks,b.ticks,t), std::lerp(a.radius,b.radius,t)};
}

std::vector<Station> stations(const GradeCorridor& item) {
    const auto& fit = *item.contour;
    if (!fit.widths.empty() && fit.widths.size()!=item.line.size())
        throw ForgeError(ErrorKind::Recipe,"Supply one half width per contour point");
    std::vector<Station> points;
    std::vector<Point> centers;
    for (const auto& p : item.line) {
        const double width = fit.widths.empty() ? item.halfWidth : fit.widths[points.size()];
        if (!(width>=.5 && width<=32) || p.heightTicks<fit.depthTicks || p.heightTicks>1020)
            throw ForgeError(ErrorKind::Recipe,"Contour half widths must be 0.5..32 and heights depth_ticks..1020");
        points.push_back({p.center,double(p.heightTicks-fit.depthTicks),width});
        centers.push_back(p.center);
    }
    validateLayoutLine(centers,1);
    // Two rounds of Chaikin corner cutting preserve endpoints, avoid overshoot
    // and interpolate the width and bank elevation with the same weights.
    if (fit.smooth && points.size()>2) {
        for (int pass=0; pass<2; ++pass) {
            std::vector<Station> cut{points.front()};
            for (std::size_t i=1; i<points.size(); ++i) {
                cut.push_back(mix(points[i-1],points[i],.25));
                cut.push_back(mix(points[i-1],points[i],.75));
            }
            cut.push_back(points.back());
            points = std::move(cut);
        }
    }
    return points;
}

// Signed distance to the union of circles swept between two control points.
// The nearest point of a taper can be off the perpendicular projection.
struct Segment {
    Station a, b;
    double length, dx, dy, bias;

    Segment(Station from, Station to) : a(from), b(to) {
        dx = b.center.x-a.center.x;
        dy = b.center.y-a.center.y;
        length = std::hypot(dx,dy);
        const double dr = b.radius-a.radius;
        if (std::abs(dr)>=length) {
            if (dr>0) a=b;
            length=dx=dy=bias=0;
        } else {
            dx/=length;
            dy/=length;
            bias=dr/std::sqrt(length*length-dr*dr);
        }
    }

    double distance(double x, double y, double* ticks = nullptr) const {
        x-=a.center.x;
        y-=a.center.y;
        const double along=x*dx+y*dy;
        const double across=x*dy-y*dx;
        const double s=std::clamp(along+bias*std::abs(across),0.,length);
        const double t=length>0 ? s/length : 0;
        if (ticks) *ticks=std::lerp(a.ticks,b.ticks,t);
        x-=s*dx;
        y-=s*dy;
        return std::sqrt(x*x+y*y)-std::lerp(a.radius,b.radius,t);
    }
};

// Only segments within half a tile diagonal of the boundary can affect
// coverage in a partially painted cell. Distant interior tiles fit directly.
const Pattern* fitCell(Position at, const std::vector<const Segment*>& nearby, double centerDistance) {
    const auto& candidates=patterns();
    if (centerDistance<-.708) return &candidates.front();
    if (centerDistance>.708) return nullptr;
    const auto target = sampleMask([&](double x, double y) {
        return std::ranges::any_of(nearby,[&](auto segment){ return segment->distance(at.x+x,at.y+y)<=0; });
    },0);
    if (!target.area) return nullptr;
    const auto cost = [&](Mask mask) {
        return std::popcount(mask.area^target.area)+std::popcount(mask.edges^target.edges);
    };
    // Empty and full are allowed only on the corresponding side of the
    // intended bank, avoiding holes in a narrow continuous walking lane.
    const Pattern* choice=nullptr;
    int best = centerDistance>0 ? cost({}) : std::numeric_limits<int>::max();
    for (const auto& candidate : candidates) {
        if (candidate.shape==0 && centerDistance>0) continue;
        const int error=cost(candidate.mask);
        if (error<best) {
            choice=&candidate;
            best=error;
        }
    }
    return choice;
}

}

ContourPlan planContour(const GradeCorridor& item, const ContourSampler& source) {
    if (!item.contour || !item.overlay || *item.overlay>=255 || (item.underlay && *item.underlay>=174) ||
        item.solid || !(item.shoulder>=0 && item.shoulder<=32))
        throw ForgeError(ErrorKind::Recipe,"A fitted corridor needs a native overlay ID, shoulder 0..32 and contour.collision");
    const auto& fit=*item.contour;
    if (fit.depthTicks<0 || fit.depthTicks>255 || (fit.depthTicks && (!fit.grade || fit.kind!=ContourKind::River)))
        throw ForgeError(ErrorKind::Recipe,"Use depth_ticks 0..255 with a graded river only");
    const auto& area=item.area;
    const auto count=layoutAreaSize(area);
    const auto controls=stations(item);
    std::vector<Segment> segments;
    if (controls.size()==1) segments.emplace_back(controls[0],controls[0]);
    for (std::size_t i=1; i<controls.size(); ++i) segments.emplace_back(controls[i-1],controls[i]);
    std::vector<ContourSource> initial;
    initial.reserve(count);
    for (int j=0; j<area.height; ++j)
        for (int i=0; i<area.width; ++i)
            initial.push_back(source({area.x+i,area.y+j,area.plane}));

    ContourPlan plan;
    plan.stroke.sourcePlane=area.plane;
    std::vector<const Segment*> nearby;
    nearby.reserve(segments.size());
    for (int j=0; j<area.height; ++j) {
        for (int i=0; i<area.width; ++i) {
            const auto index=j*area.width+i;
            const auto old=initial[index];
            const Position at{area.x+i,area.y+j,area.plane};
            nearby.clear();
            double edge=std::numeric_limits<double>::infinity(), center=edge, level=0;
            for (const auto& segment : segments) {
                const auto d=segment.distance(at.x+.5,at.y+.5);
                center=std::min(center,d);
                if (d<=.708) nearby.push_back(&segment);
                if (fit.grade && d<=item.shoulder+.708) {
                    double h;
                    const double corner=segment.distance(at.x,at.y,&h);
                    if (corner<edge) { edge=corner; level=h; }
                }
            }
            // A shared corner belongs to up to four tiles inside the edit area.
            const bool locked=fit.preserveOverlay && (old.overlay ||
                (i && initial[index-1].overlay) || (j && initial[index-area.width].overlay) ||
                (i && j && initial[index-area.width-1].overlay));
            if (!locked && edge<=item.shoulder) {
                const auto strength=edge<=0 ? 1. : smoothWeight(1-edge/item.shoulder);
                const auto ticks=int(std::lround(std::lerp(double(old.ticks),level,strength)));
                if (ticks!=old.ticks) plan.stroke.heights.push_back({at,ticks});
            }
            const auto* match=fitCell(at,nearby,center);
            if (!match) continue;
            const bool skip=fit.preserveOverlay && old.overlay;
            std::optional<bool> solid;
            if (!skip) {
                switch (fit.collision) {
                case ContourCollision::Keep: break;
                case ContourCollision::Center: if (center<=0) solid=true; break;
                case ContourCollision::All: solid=true; break;
                case ContourCollision::Clear: solid=false; break;
                }
                TerrainPaint paint;
                if (item.underlay) paint.underlay=std::uint8_t(*item.underlay+1);
                paint.overlay=std::uint8_t(*item.overlay+1);
                paint.shape=match->shape;
                paint.turn=match->turn;
                plan.stroke.surfaces.push_back({at,paint,solid});
                if (match->shape) ++plan.partial;
                if (old.overlay) ++plan.overwritten;
                if (solid) *solid ? ++plan.setSolid : ++plan.clearSolid;
            } else ++plan.preserved;
            plan.tiles.push_back({at,match->mask.area,match->shape,match->turn,old.overlay,skip,solid});
        }
    }
    return plan;
}

ContourPlan planContour(const GradeCorridor& item, const WorldSession& session) {
    using Region = assets::region::Region;
    std::map<assets::region::RegionId,std::shared_ptr<const Region>> regions;
    return planContour(item,[&](Position p) {
        const auto id=*world::World::regionId({p.x/64,p.y/64});
        auto& region=regions[id];
        if (!region) {
            if (std::ranges::find(session.target().regions,id)==session.target().regions.end())
                throw ForgeError(ErrorKind::Target,"Declare the contour region "+std::to_string(id));
            region=session.terrainSnapshot(id);
            if (!region) throw ForgeError(ErrorKind::Target,"Missing contour region "+std::to_string(id));
        }
        const auto& tile=region->tile(p.sourcePlane,{p.x%64,p.y%64});
        return ContourSource{-tile.height/8,tile.overlay};
    });
}

}
