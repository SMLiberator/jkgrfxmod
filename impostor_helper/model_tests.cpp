#include "model.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace impostor_helper;
void require(bool b){if(!b)throw std::runtime_error("3DO regression failed");}
int main(){
    std::string src=R"(SECTION: HEADER
3DO 2.1
SECTION: MODELRESOURCE
MATERIALS 1
0: test.mat
SECTION: GEOMETRYDEF
GEOSETS 2
GEOSET 0
MESHES 1
MESH 0
NAME quad
GEOMETRYMODE 4
VERTICES 4
0: 0 0 0 0
1: 1 0 0 0
2: 1 1 0 0
3: 0 1 0 0
TEXTURE VERTICES 4
0: 0 0
1: 16 0
2: 16 16
3: 0 16
FACES 1
0: 0 0x0000 4 3 0 0 4 0,0 1,1 2,2 3,3
GEOSET 1
MESHES 0
SECTION: HIERARCHYDEF
HIERARCHY NODES 2
0: 0x0 0x1 -1 -1 1 -1 1 2 0 0 0 0 0 0 0 0 root
1: 0x0 0x1 0 0 -1 -1 0 0 3 0 0 90 0 0 0 0 quad
)";
    std::istringstream in(src);auto m=load(in);
    require(m.triangles.size()==2 && m.materials.size()==1 && m.meshes.size()==1);
    require(std::abs(m.lo[0]-1)<1e-5f && std::abs(m.hi[0]-2)<1e-5f);
    require(std::abs(m.lo[1]-3)<1e-5f && std::abs(m.hi[1]-4)<1e-5f);
    require(m.triangles[0].vertices[1].uv[0]==16);
    auto bad=src;auto pos=bad.find("3,3");bad.replace(pos,3,"9,3");
    try{std::istringstream b(bad);load(b);return 1;}catch(std::runtime_error const &){}
    std::cout<<"3DO importer tests passed\n";
}
