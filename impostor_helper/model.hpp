#pragma once
// Standalone Jedi Knight/MotS text 3DO reader. Keep coordinates in JK R/F/U
// space and texel UVs intact for the later shared atlas capture path.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <istream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>
#include <cctype>
namespace impostor_helper {
using Vec3=std::array<float,3>;
using Vec2=std::array<float,2>;
inline Vec3 add(Vec3 a,Vec3 b){for(int i=0;i<3;++i)a[i]+=b[i];return a;}
inline Vec3 sub(Vec3 a,Vec3 b){for(int i=0;i<3;++i)a[i]-=b[i];return a;}
inline Vec3 mul(Vec3 a,float s){for(float &v:a)v*=s;return a;}
inline float dot(Vec3 a,Vec3 b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline Vec3 cross(Vec3 a,Vec3 b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
inline Vec3 unit(Vec3 a){float d=std::sqrt(dot(a,a));return d>0?mul(a,1/d):Vec3{0,0,1};}
struct Pose {
    Vec3 r{1,0,0},f{0,1,0},u{0,0,1},t{};
    Vec3 direction(Vec3 v)const{return add(add(mul(r,v[0]),mul(f,v[1])),mul(u,v[2]));}
    Vec3 point(Vec3 v)const{return add(direction(v),t);}
};
inline Pose combine(Pose a,Pose b){return {a.direction(b.r),a.direction(b.f),a.direction(b.u),a.point(b.t)};}
inline Pose rotation(Vec3 a){
    // JK pitch about X, yaw about Z, roll about Y: Rz(yaw)*Rx(pitch)*Ry(roll).
    constexpr float rad=0.017453292519943295f;
    float p=a[0]*rad,y=a[1]*rad,r=a[2]*rad;
    Pose x{{1,0,0},{0,std::cos(p),std::sin(p)},{0,-std::sin(p),std::cos(p)},{}};
    Pose z{{std::cos(y),std::sin(y),0},{-std::sin(y),std::cos(y),0},{0,0,1},{}};
    Pose q{{std::cos(r),0,-std::sin(r)},{0,1,0},{std::sin(r),0,std::cos(r)},{}};
    return combine(combine(z,x),q);
}
struct Corner {int vertex=0,uv=-1;};
struct Face {int material=-1,geometry=4,lighting=3;unsigned flags=0;float extra=0;std::vector<Corner> corners;};
struct Mesh {std::string name;int geometry=4;std::vector<Vec3> vertices,normals;std::vector<Vec2> uvs;std::vector<Face> faces;};
struct Node {int mesh=-1,parent=-1;Vec3 position{},angles{},pivot{};std::string name;};
struct Vertex {Vec3 position,normal;Vec2 uv;};
struct Triangle {std::array<Vertex,3> vertices;int material=-1;unsigned flags=0;int geometry=4,lighting=3;float extra=0;};
struct Model {std::vector<std::string> materials;std::vector<Mesh> meshes;std::vector<Node> nodes;std::vector<Triangle> triangles;Vec3 lo{},hi{};};
inline std::string upper(std::string s){for(char &c:s)c=char(std::toupper(static_cast<unsigned char>(c)));return s;}
inline int count(int n){if(n<0||n>1000000)throw std::runtime_error("Invalid 3DO section count");return n;}
inline int rowIndex(std::istream &s,int expected){
    int i;char colon;if(!(s>>i>>colon)||colon!=':'||i!=expected)throw std::runtime_error("Invalid 3DO row index");return i;
}
inline Vec3 vec3(std::istream &s){Vec3 v{};if(!(s>>v[0]>>v[1]>>v[2])||!std::isfinite(v[0])||!std::isfinite(v[1])||!std::isfinite(v[2]))throw std::runtime_error("Invalid 3DO vector");return v;}
inline Model load(std::istream &input){
    std::vector<std::string> lines;
    std::string line;
    size_t bytes=0;
    while(std::getline(input,line)){
        bytes+=line.size()+1;if(bytes>64u*1024u*1024u)throw std::runtime_error("3DO exceeds 64 MiB limit");
        auto hash=line.find('#');if(hash!=std::string::npos)line.resize(hash);
        auto first=line.find_first_not_of(" \t\r");if(first!=std::string::npos)lines.push_back(line.substr(first));
    }
    Model out;int geoset=-1;Mesh *mesh=nullptr;bool version=false;
    size_t at=0;
    auto next=[&](){if(at>=lines.size())throw std::runtime_error("Truncated 3DO section");std::istringstream s(lines[at++]);s.imbue(std::locale::classic());return s;};
    auto number=[](std::istream &s){int n;if(!(s>>n))throw std::runtime_error("Missing 3DO count");return count(n);};
    while(at<lines.size()){
        auto s=next();std::string tag;s>>tag;tag=upper(tag);
        if(tag=="3DO"){std::string v;s>>v;version=v=="2.0"||v=="2.1"||v=="2.2";}
        else if(tag=="MATERIALS"){
            int n=number(s);for(int i=0;i<n;++i){auto r=next();rowIndex(r,i);std::string name;if(!(r>>name))throw std::runtime_error("Missing MAT name");out.materials.push_back(name);}
        }else if(tag=="GEOSET"){if(!(s>>geoset))throw std::runtime_error("Missing GeoSet index");mesh=nullptr;}
        else if(tag=="MESHES"&&geoset==0){out.meshes.reserve(number(s));}
        else if(tag=="MESH"&&geoset==0){int i=number(s);if(i!=int(out.meshes.size()))throw std::runtime_error("Unexpected mesh index");out.meshes.emplace_back();mesh=&out.meshes.back();}
        else if(tag=="HIERARCHY"){
            std::string nodes;s>>nodes;if(upper(nodes)!="NODES")continue;
            int n=number(s);if(n>4096)throw std::runtime_error("Too many hierarchy nodes");
            for(int i=0;i<n;++i){auto r=next();rowIndex(r,i);Node node;std::string flags,type;int child,sibling,children;
                if(!(r>>flags>>type>>node.mesh>>node.parent>>child>>sibling>>children))throw std::runtime_error("Invalid hierarchy node");
                node.position=vec3(r);node.angles=vec3(r);node.pivot=vec3(r);r>>node.name;out.nodes.push_back(node);
            }mesh=nullptr;
        }else if(mesh&&geoset==0){
            if(tag=="NAME")s>>mesh->name;
            else if(tag=="GEOMETRYMODE")s>>mesh->geometry;
            else if(tag=="VERTICES"){
                int n=number(s);for(int i=0;i<n;++i){auto r=next();rowIndex(r,i);mesh->vertices.push_back(vec3(r));}
            }else if(tag=="TEXTURE"){
                std::string kind;s>>kind;if(upper(kind)!="VERTICES")continue;
                int n=number(s);for(int i=0;i<n;++i){auto r=next();rowIndex(r,i);Vec2 uv{};if(!(r>>uv[0]>>uv[1])||!std::isfinite(uv[0])||!std::isfinite(uv[1]))throw std::runtime_error("Invalid texture vertex");mesh->uvs.push_back(uv);}
            }else if(tag=="VERTEX"){
                std::string kind;s>>kind;if(upper(kind)!="NORMALS")continue;
                for(int i=0;i<int(mesh->vertices.size());++i){auto r=next();rowIndex(r,i);mesh->normals.push_back(vec3(r));}
            }else if(tag=="FACES"){
                int n=number(s);for(int i=0;i<n;++i){
                    auto r=next();rowIndex(r,i);Face f;int tex,nc;std::string flags;
                    if(!(r>>f.material>>flags>>f.geometry>>f.lighting>>tex>>f.extra>>nc)||nc<1||nc>256)throw std::runtime_error("Invalid 3DO face");
                    f.flags=static_cast<unsigned>(std::stoul(flags,nullptr,16));
                    for(int j=0;j<nc;++j){
                        Corner c;if(!(r>>c.vertex))throw std::runtime_error("Invalid face corner");
                        r>>std::ws;if(r.peek()==','){r.get();if(!(r>>c.uv))throw std::runtime_error("Invalid face UV");}
                        if(c.vertex<0||c.vertex>=int(mesh->vertices.size())||c.uv < -1||(!mesh->uvs.empty()&&c.uv>=int(mesh->uvs.size())))throw std::runtime_error("Face index out of range");
                        if(mesh->uvs.empty())c.uv=-1;
                        f.corners.push_back(c);
                    }mesh->faces.push_back(std::move(f));
                }
            }
        }
    }
    if(!version||out.meshes.empty())throw std::runtime_error("No supported 3DO GeoSet 0");
    auto append=[&](Mesh const &m,Pose p){
        if(m.geometry<3)return;
        for(auto const &f:m.faces){
            if(f.geometry<3||f.corners.size()<3)continue;
            // Native 3DO faces are normally convex. Preserve authored winding.
            for(size_t j=1;j+1<f.corners.size();++j){
                Triangle tri;tri.material=f.material;tri.flags=f.flags;tri.geometry=f.geometry;tri.lighting=f.lighting;tri.extra=f.extra;
                std::array<Corner,3> c{f.corners[0],f.corners[j],f.corners[j+1]};
                Vec3 normal=unit(cross(sub(m.vertices[c[1].vertex],m.vertices[c[0].vertex]),sub(m.vertices[c[2].vertex],m.vertices[c[0].vertex])));
                for(int k=0;k<3;++k){auto v=c[k];tri.vertices[k]={p.point(m.vertices[v.vertex]),unit(p.direction(v.vertex<int(m.normals.size())?m.normals[v.vertex]:normal)),v.uv>=0?m.uvs[v.uv]:Vec2{}};}
                if(out.triangles.size()>=2000000)throw std::runtime_error("Too many preview triangles");
                out.triangles.push_back(tri);
            }
        }
    };
    if(out.nodes.empty()){for(auto const &m:out.meshes)append(m,{});}
    else{
        std::vector<Pose> poses(out.nodes.size());std::vector<unsigned char> state(out.nodes.size());
        std::function<void(int)> visit=[&](int i){
            if(state[i]==2)return;if(state[i]==1)throw std::runtime_error("Cyclic 3DO hierarchy");state[i]=1;
            auto const &n=out.nodes[i];Pose p=rotation(n.angles);p.t=add(n.position,p.direction(n.pivot));
            if(n.parent>=0){if(n.parent>=int(out.nodes.size()))throw std::runtime_error("Invalid parent index");visit(n.parent);p.t=sub(p.t,out.nodes[n.parent].pivot);p=combine(poses[n.parent],p);}
            else if(n.parent!=-1)throw std::runtime_error("Invalid root index");
            poses[i]=p;state[i]=2;
            if(n.mesh>=0){if(n.mesh>=int(out.meshes.size()))throw std::runtime_error("Invalid mesh reference");append(out.meshes[n.mesh],p);}
            else if(n.mesh!=-1)throw std::runtime_error("Invalid mesh reference");
        };
        for(int i=0;i<int(out.nodes.size());++i)visit(i);
    }
    if(out.triangles.empty())throw std::runtime_error("No filled faces to preview");
    out.lo=out.hi=out.triangles.front().vertices.front().position;
    for(auto const &t:out.triangles)for(auto const &v:t.vertices)for(int k=0;k<3;++k){
        if(!std::isfinite(v.position[k]))throw std::runtime_error("Nonfinite transformed vertex");
        out.lo[k]=std::min(out.lo[k],v.position[k]);out.hi[k]=std::max(out.hi[k],v.position[k]);
    }
    return out;
}
}
