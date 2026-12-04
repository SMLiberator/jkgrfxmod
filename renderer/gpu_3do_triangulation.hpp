#pragma once
// Triangulate arbitrary simple 3DO face outlines without assuming convexity.
// Keep validated polygons with reliable triangulations. The GPU mesh snapshot
// omits self-intersecting faces individually, without guessing triangles or
// unnecessarily falling back for the whole 3DO.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <vector>

namespace jkgm {
    // A self-intersecting polygon cannot be triangulated unambiguously.
    // It may be omitted after all native memory and corner indices have
    // already passed validation; other errors remain mesh-level failures.
    inline bool gpu_3do_skip_untriangulable_face(char const *reason)
    {
        return reason && std::strcmp(reason,"self_intersecting_outline")==0;
    }

    struct gpu_3do_xy {
        double x=0.0, y=0.0;
    };

    inline double gpu_3do_cross(gpu_3do_xy a,gpu_3do_xy b,gpu_3do_xy c)
    {
        return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
    }

    inline bool gpu_3do_segments_intersect(
        gpu_3do_xy a,gpu_3do_xy b,gpu_3do_xy c,gpu_3do_xy d,
        double length_epsilon,double area_epsilon)
    {
        if(std::max(a.x,b.x)+length_epsilon<std::min(c.x,d.x) ||
           std::max(c.x,d.x)+length_epsilon<std::min(a.x,b.x) ||
           std::max(a.y,b.y)+length_epsilon<std::min(c.y,d.y) ||
           std::max(c.y,d.y)+length_epsilon<std::min(a.y,b.y))
            return false;
        double const ab_c=gpu_3do_cross(a,b,c);
        double const ab_d=gpu_3do_cross(a,b,d);
        double const cd_a=gpu_3do_cross(c,d,a);
        double const cd_b=gpu_3do_cross(c,d,b);
        return ((ab_c<=area_epsilon && ab_d>=-area_epsilon) ||
                (ab_c>=-area_epsilon && ab_d<=area_epsilon)) &&
               ((cd_a<=area_epsilon && cd_b>=-area_epsilon) ||
                (cd_a>=-area_epsilon && cd_b<=area_epsilon));
    }

    // A fully collapsed/zero-width face has no filled-area contribution.
    // Detect it independently of the stored face normal and the polygon's
    // signed area: a bow-tie can have zero *signed* area but still has
    // noncollinear points and must NOT be silently discarded.
    inline bool gpu_3do_zero_area_face(
        std::vector<std::array<float,3>> const &points)
    {
        if(points.empty())return false;
        for(auto const &p:points)
            for(float v:p)if(!std::isfinite(v))return false;
        auto const &origin=points.front();
        double largest=0.0;
        size_t farthest=0;
        for(size_t i=1;i<points.size();++i) {
            double distance2=0;
            for(int k=0;k<3;++k) {
                double const delta=double(points[i][k])-origin[k];
                distance2+=delta*delta;
            }
            if(distance2>largest) {
                largest=distance2;
                farthest=i;
            }
        }
        if(largest==0.0)return true;
        std::array<double,3> direction{};
        for(int k=0;k<3;++k)
            direction[k]=double(points[farthest][k])-origin[k];
        double max_cross2=0.0;
        for(auto const &point:points) {
            double v[3]{};
            for(int k=0;k<3;++k)v[k]=double(point[k])-origin[k];
            double const x=direction[1]*v[2]-direction[2]*v[1];
            double const y=direction[2]*v[0]-direction[0]*v[2];
            double const z=direction[0]*v[1]-direction[1]*v[0];
            max_cross2=std::max(max_cross2,x*x+y*y+z*z);
        }
        // Conservative, scale-independent test. The ordinary triangulator
        // retains every face with appreciable nonzero surface area.
        return max_cross2<=largest*largest*1e-20;
    }

    // Reconstruct a missing normal only when oriented polygon area is nonzero.
    inline bool gpu_3do_resolve_face_normal(
        std::vector<std::array<float,3>> const &points,
        std::array<float,3> &normal)
    {
        double normal2=0.0;
        for(float v:normal) {
            if(!std::isfinite(v))return false;
            normal2+=double(v)*v;
        }
        if(normal2>=1e-20)return true;
        if(points.size()<3)return false;
        std::array<double,3> n{};
        std::array<double,3> low{{points[0][0],points[0][1],points[0][2]}};
        auto high=low;
        for(size_t i=0;i<points.size();++i) {
            auto const &a=points[i],&b=points[(i+1)%points.size()];
            for(int k=0;k<3;++k) {
                if(!std::isfinite(a[k]))return false;
                low[k]=std::min(low[k],double(a[k]));
                high[k]=std::max(high[k],double(a[k]));
            }
            n[0]+=(double(a[1])-b[1])*(double(a[2])+b[2]);
            n[1]+=(double(a[2])-b[2])*(double(a[0])+b[0]);
            n[2]+=(double(a[0])-b[0])*(double(a[1])+b[1]);
        }
        double const span=std::max({
            high[0]-low[0],high[1]-low[1],high[2]-low[2]});
        double const len=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if(span<=1e-10||len<=span*span*1e-10)return false;
        for(int k=0;k<3;++k)normal[k]=float(n[k]/len);
        return true;
    }

    // Triangles contain indices into the ORIGINAL polygon's face corners,
    // keeping independent MAT UVs, vertex colors and smooth normals intact.
    // Nonplanar but otherwise simple faces remain supported. The caller may
    // use ordinary triangle culling, but must not reject those triangles
    // using only the original polygon's single face plane.
    inline bool gpu_3do_triangulate_face(
        std::vector<std::array<float,3>> const &points,
        std::array<float,3> const &face_normal,
        std::vector<std::array<uint32_t,3>> &triangles,
        bool &nonplanar,char const **failure_reason=nullptr,
        bool *trimmed_repeated_prefix=nullptr)
    {
        triangles.clear();
        nonplanar=false;
        if(failure_reason)*failure_reason=nullptr;
        if(trimmed_repeated_prefix)*trimmed_repeated_prefix=false;
        auto const fail=[&](char const *reason) {
            if(failure_reason)*failure_reason=reason;
            return false;
        };
        if(points.size()<3 || points.size()>128) return fail("invalid_corner_count");
        for(auto const &p:points)
            for(float x:p) if(!std::isfinite(x)) return fail("nonfinite_vertex");
        // A,B,C,D,A,B repeats a closing prefix, not a second outline.
        // Keep the FIRST corners (and their original MAT UV indices).
        for(size_t prefix=3;prefix<points.size();++prefix) {
            bool matches=true;
            for(size_t i=prefix;i<points.size();++i)
                if(points[i]!=points[i-prefix]) {
                    matches=false;
                    break;
                }
            if(matches) {
                std::vector<std::array<float,3>> const reduced(
                    points.begin(),points.begin()+prefix);
                bool const ok=gpu_3do_triangulate_face(
                    reduced,face_normal,triangles,nonplanar,
                    failure_reason,trimmed_repeated_prefix);
                if(ok&&trimmed_repeated_prefix)
                    *trimmed_repeated_prefix=true;
                return ok;
            }
        }
        std::array<float,3> normal=face_normal;
        if(!gpu_3do_resolve_face_normal(points,normal))
            return fail("zero_or_invalid_face_normal");

        std::array<double,3> newell{};
        std::array<double,3> lo{{points[0][0],points[0][1],points[0][2]}};
        auto hi=lo;
        for(size_t i=0;i<points.size();i++) {
            auto const &a=points[i],&b=points[(i+1)%points.size()];
            newell[0]+=(double(a[1])-b[1])*(double(a[2])+b[2]);
            newell[1]+=(double(a[2])-b[2])*(double(a[0])+b[0]);
            newell[2]+=(double(a[0])-b[0])*(double(a[1])+b[1]);
            for(int k=0;k<3;k++) {
                lo[k]=std::min(lo[k],double(a[k]));
                hi[k]=std::max(hi[k],double(a[k]));
            }
        }
        double const span=std::max({hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2]});
        if(span<=1e-10) return fail("collapsed_spatial_bounds");
        double const nl=std::sqrt(newell[0]*newell[0]+
                                  newell[1]*newell[1]+newell[2]*newell[2]);
        // A bow-tie may have exactly zero Newell area even though its
        // edges cross. Project using the authored face normal in that case
        // so we can identify a true crossing instead of treating it as an
        // undiagnosed degenerate polygon.
        bool const weak_newell=nl<=span*span*1e-10;
        std::array<double,3> const projection_normal=weak_newell
            ?std::array<double,3>{{normal[0],normal[1],normal[2]}}
            :newell;
        int const drop=std::abs(projection_normal[0])>
                       std::abs(projection_normal[1])
            ? (std::abs(projection_normal[0])>
               std::abs(projection_normal[2])?0:2)
            : (std::abs(projection_normal[1])>
               std::abs(projection_normal[2])?1:2);
        std::vector<gpu_3do_xy> projected;
        projected.reserve(points.size());
        for(auto const &p:points) {
            if(drop==0) projected.push_back({p[1],p[2]});
            else if(drop==1) projected.push_back({p[0],p[2]});
            else projected.push_back({p[0],p[1]});
            if(!weak_newell) {
                double const height=((double(p[0])-points[0][0])*newell[0]+
                                     (double(p[1])-points[0][1])*newell[1]+
                                     (double(p[2])-points[0][2])*newell[2])/nl;
                if(std::abs(height)>span*1e-4) nonplanar=true;
            }
        }
        double px_min=projected[0].x,px_max=px_min;
        double py_min=projected[0].y,py_max=py_min;
        for(auto const &p:projected) {
            px_min=std::min(px_min,p.x);px_max=std::max(px_max,p.x);
            py_min=std::min(py_min,p.y);py_max=std::max(py_max,p.y);
        }
        double const planar_span=std::max(px_max-px_min,py_max-py_min);
        double const eps=std::max(1e-24,planar_span*planar_span*1e-10);
        double const length_eps=std::max(1e-12,planar_span*1e-9);
        std::vector<uint32_t> contour;
        contour.reserve(points.size());
        for(uint32_t i=0;i<points.size();i++) {
            if(!contour.empty()) {
                auto a=projected[contour.back()],b=projected[i];
                if(std::abs(a.x-b.x)<=length_eps &&
                   std::abs(a.y-b.y)<=length_eps) continue;
            }
            contour.push_back(i);
        }
        if(contour.size()>2) {
            auto a=projected[contour.front()],b=projected[contour.back()];
            if(std::abs(a.x-b.x)<=length_eps &&
               std::abs(a.y-b.y)<=length_eps) contour.pop_back();
        }
        if(contour.size()<3) return fail("collapsed_contour");
        // Check edges before signed area: a self-crossing bow-tie cancels
        // its own area. When Newell is degenerate, accept only strict
        // interior crossings so collinear zero-width faces aren't mislabeled.
        for(size_t i=0;i<contour.size();i++) for(size_t j=i+1;j<contour.size();j++) {
            if(j==i+1 || (i==0 && j+1==contour.size())) continue;
            auto a=projected[contour[i]];
            auto b=projected[contour[(i+1)%contour.size()]];
            auto c=projected[contour[j]];
            auto d=projected[contour[(j+1)%contour.size()]];
            if(weak_newell) {
                double const ab_c=gpu_3do_cross(a,b,c);
                double const ab_d=gpu_3do_cross(a,b,d);
                double const cd_a=gpu_3do_cross(c,d,a);
                double const cd_b=gpu_3do_cross(c,d,b);
                bool const crosses_ab=
                    (ab_c>eps && ab_d< -eps) ||
                    (ab_c< -eps && ab_d>eps);
                bool const crosses_cd=
                    (cd_a>eps && cd_b< -eps) ||
                    (cd_a< -eps && cd_b>eps);
                if(crosses_ab && crosses_cd)
                    return fail("self_intersecting_outline");
            } else if(gpu_3do_segments_intersect(a,b,c,d,length_eps,eps)) {
                return fail("self_intersecting_outline");
            }
        }
        if(weak_newell)
            return fail("zero_newell_area_or_self_intersection");
        double signed_area2=0.0;
        for(size_t i=0;i<contour.size();i++) {
            auto a=projected[contour[i]];
            auto b=projected[contour[(i+1)%contour.size()]];
            signed_area2+=a.x*b.y-a.y*b.x;
        }
        if(std::abs(signed_area2)<=eps) return fail("zero_signed_area");
        double const sign=signed_area2>0.0?1.0:-1.0;

        // Ear clipping handles concave polygons; the old triangle fan didn't.
        // Append only after the ENTIRE face has been triangulated successfully.
        std::vector<std::array<uint32_t,3>> result;
        result.reserve(contour.size()-2);
        auto emit=[&](uint32_t ia,uint32_t ib,uint32_t ic) {
            auto const &a=points[ia],&b=points[ib],&c=points[ic];
            double const ux=double(b[0])-a[0],uy=double(b[1])-a[1],
                         uz=double(b[2])-a[2];
            double const vx=double(c[0])-a[0],vy=double(c[1])-a[1],
                         vz=double(c[2])-a[2];
            double const facing=(uy*vz-uz*vy)*normal[0]+
                                (uz*vx-ux*vz)*normal[1]+
                                (ux*vy-uy*vx)*normal[2];
            if(facing<0.0) std::swap(ib,ic);
            result.push_back({ia,ib,ic});
        };
        // Preserve the original fan for strictly convex outlines. It
        // retains the legacy diagonal/UV interpolation on ordinary quads,
        // including warped quads, and avoids needless ear work.
        bool convex=true;
        for(size_t i=0;i<contour.size();i++) {
            auto a=projected[contour[(i+contour.size()-1)%contour.size()]];
            auto b=projected[contour[i]];
            auto c=projected[contour[(i+1)%contour.size()]];
            if(sign*gpu_3do_cross(a,b,c)<=eps) {
                convex=false;
                break;
            }
        }
        if(convex) {
            for(size_t i=1;i+1<contour.size();i++)
                emit(contour[0],contour[i],contour[i+1]);
            triangles=std::move(result);
            return true;
        }
        size_t iterations=0;
        while(contour.size()>3 && iterations++<points.size()*points.size()) {
            bool clipped=false;
            for(size_t i=0;i<contour.size();i++) {
                size_t const prev=(i+contour.size()-1)%contour.size();
                size_t const next=(i+1)%contour.size();
                uint32_t a=contour[prev],b=contour[i],c=contour[next];
                double const area=sign*gpu_3do_cross(
                    projected[a],projected[b],projected[c]);
                // Remove redundant straight-edge corners if necessary.
                if(std::abs(area)<=eps) {
                    contour.erase(contour.begin()+i);
                    clipped=true;
                    break;
                }
                if(area<eps) continue;
                bool contains=false;
                for(uint32_t v:contour) {
                    if(v==a || v==b || v==c) continue;
                    auto const p=projected[v];
                    if(sign*gpu_3do_cross(projected[a],projected[b],p)>=-eps &&
                       sign*gpu_3do_cross(projected[b],projected[c],p)>=-eps &&
                       sign*gpu_3do_cross(projected[c],projected[a],p)>=-eps) {
                        contains=true;
                        break;
                    }
                }
                if(contains) continue;
                emit(a,b,c);
                contour.erase(contour.begin()+i);
                clipped=true;
                break;
            }
            if(!clipped) return fail("ear_clipping_stalled");
        }
        if(contour.size()!=3 ||
           sign*gpu_3do_cross(projected[contour[0]],
                             projected[contour[1]],
                             projected[contour[2]])<=eps) return fail("collapsed_final_triangle");
        emit(contour[0],contour[1],contour[2]);
        triangles=std::move(result);
        return !triangles.empty() ||
            fail("no_emitted_triangles");
    }
}
