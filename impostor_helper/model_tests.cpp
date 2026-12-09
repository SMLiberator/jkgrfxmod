#include "model.hpp"
#include "atlas_layout.hpp"
#include "impostor_preview.hpp"
#include "helper_config.hpp"
#include "billboard_bounds.hpp"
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
    // A thin planar asset must retain capture texel scale while cropping.
    AtlasOptions opt;opt.axis=5;opt.fixed=128;opt.padding=2;opt.upper=true;
    auto packed=makeLayout(m,opt);
    require(packed.side==128 && packed.views.size()==25);
    require(packed.allocatedPixels<packed.baselinePixels);
    require(packed.allocatedPixels>=packed.occupiedPixels);
    bool thin=false;
    for(size_t i=0;i<packed.views.size();++i){
        auto const &v=packed.views[i];
        require(v.page>=0&&v.page<packed.pages);
        require(contains({0,0,packed.pageSide,packed.pageSide},v.packed));
        require(contains({0,0,packed.side,packed.side},v.crop));
        require(v.packed.w==v.crop.w&&v.packed.h==v.crop.h);
        thin|=std::min(v.crop.w,v.crop.h)<=5;
        // Actual geometry must fit within the cropped original pixel grid.
        for(auto const &t:m.triangles)for(auto const &p:t.vertices){
            auto q=sub(p.position,packed.center);
            float x=(.5f+dot(q,v.right)/packed.span)*packed.side;
            float y=(.5f+dot(q,v.up)/packed.span)*packed.side;
            require(x>=v.crop.x-.001f&&x<=v.crop.x+v.crop.w+.001f);
            require(y>=v.crop.y-.001f&&y<=v.crop.y+v.crop.h+.001f);
        }
        for(size_t j=0;j<i;++j)if(packed.views[j].page==v.page)
            require(!overlaps(packed.views[j].packed,v.packed));
    }
    require(thin);
    auto again=makeLayout(m,opt);
    require(again.pages==packed.pages&&again.pageSide==packed.pageSide);
    for(size_t i=0;i<packed.views.size();++i){
        auto a=packed.views[i].packed,b=again.views[i].packed;
        require(a.x==b.x&&a.y==b.y&&a.w==b.w&&a.h==b.h&&packed.views[i].page==again.views[i].page);
    }
    opt.vertices=false;auto bounds=makeLayout(m,opt);
    require(bounds.occupiedPixels>=packed.occupiedPixels);
    opt.adaptive=false;auto square=makeLayout(m,opt);
    require(square.pages==25&&square.allocatedPixels==square.baselinePixels);
    require(square.span==packed.span);
    for(auto const &v:square.views)require(v.crop.w==128&&v.crop.h==128);
    opt.adaptive=true;opt.upper=false;opt.axis=4;auto full=makeLayout(m,opt);
    require(full.views.size()==16&&full.allocatedPixels<=full.baselinePixels);
    require(makeLayout(Model{},opt).views.empty());
    require(captureResolution(0.1f,256,256)==32);
    require(captureResolution(5.0f,256,128)==128);
    // The helper's cropped layout and the imported production math must
    // agree on logical views, basis, resolution and capture span.
    opt.axis=6;opt.upper=true;opt.vertices=true;opt.fixed=128;
    auto layout=makeLayout(m,opt);
    require(layout.axis==6&&layout.upper);
    for(unsigned n=0;n<layout.views.size();++n){
        auto capture=jkgm::make_impostor_capture_view(m.lo,m.hi,n,layout.axis,layout.side,layout.upper);
        require(capture.valid&&std::abs(capture.span-layout.span)<1e-5f);
        for(int k=0;k<3;++k){
            require(std::abs(capture.matrix[3*k]-layout.views[n].right[k])<1e-5f);
            require(std::abs(capture.matrix[3*k+2]-layout.views[n].up[k])<1e-5f);
            require(std::abs(capture.matrix[3*k+1]+layout.views[n].direction[k])<1e-5f);
        }
    }
    jkgm::gpu_3do_matrix34 mv{{1,0,0,0,1,0,0,0,1,0,3,0}};
    Vec3 lo{-1,-.5f,-.25f},hi{1,.5f,.25f};
    auto b=jkgm::make_impostor_billboard(mv,lo,hi,6,128,true,nullptr,true,true,true,false,true,.08f);
    require(b.valid);
    float sum=0;
    for(int k=0;k<3;++k){
        require(b.blend.layers[k]<layout.views.size());sum+=b.blend.weights[k];
    }
    require(std::abs(sum-1.0f)<1e-5f);
    // Manual lock preserves the logical ID and a single unit weight.
    auto locked=jkgm::make_impostor_billboard(mv,lo,hi,6,128,true,nullptr,true,true,true,false,true,.08f,.1f,.1f,.1f,int(b.layer));
    require(locked.valid&&locked.blend.layers[0]==b.layer);
    require(std::abs(locked.blend.weights[0]-1.0f)<1e-5f&&locked.blend.weights[1]==0.0f&&locked.blend.weights[2]==0.0f);
    auto defaults=jkgm::make_impostor_billboard(mv,lo,hi,6,128,true,nullptr,true,true,true,false,true,.08f,.1f,.1f,.1f,-1);
    require(defaults.valid&&defaults.blend.layers==b.blend.layers&&defaults.blend.weights==b.blend.weights);
    auto biased=b;jkgm::impostor_bias_raster_depth(biased,mv,lo,hi,-.8f);
    require(biased.center[1]<b.center[1]&&biased.valid);
    require(biased.uv_bounds==b.uv_bounds&&biased.uv_transforms==b.uv_transforms);
    // Reported 5x5 frontal crease: legacy diagonal connects two
    // horizontal oblique captures; the crease joins frontal and elevated.
    auto legacy=jkgm::impostor_interpolated_views({0,.75f,.25f},5,true,0,false);
    auto corrected=jkgm::impostor_interpolated_views({0,.75f,.25f},5,true,0,true);
    auto weightOf=[](jkgm::impostor_view_blend const &b,unsigned layer){
        float w=0;for(int k=0;k<3;++k)if(b.layers[k]==layer)w+=b.weights[k];return w;
    };
    require(std::abs(weightOf(legacy,3)-.5f)<1e-5f);
    require(std::abs(weightOf(legacy,9)-.5f)<1e-5f);
    require(std::abs(weightOf(corrected,4)-.5f)<1e-5f);
    require(std::abs(weightOf(corrected,8)-.5f)<1e-5f);
    // For odd upper grids the two creases meet at an actual vertex.
    // In L1 coordinates the mapping is affine inside each resulting
    // triangle; the interpolated direction must equal the query.
    for(unsigned axis=3;axis<=15;axis+=2){
        for(int y=0;y<=32;++y)for(int x=0;x<=32;++x){
            float u=x/16.0f-1,v=y/16.0f-1;
            Vec3 expected{.5f*(u+v),.5f*(u-v),1-std::max(std::abs(u),std::abs(v))};
            auto blend=jkgm::impostor_interpolated_views(expected,axis,true,0,true);
            Vec3 result{};float total=0;
            for(int k=0;k<3;++k){
                require(blend.layers[k]<axis*axis&&blend.weights[k]>=-1e-6f);
                auto d=jkgm::impostor_view_direction(blend.layers[k],axis,true);
                float l1=std::abs(d[0])+std::abs(d[1])+std::abs(d[2]);
                result=add(result,mul(d,blend.weights[k]/l1));total+=blend.weights[k];
            }
            require(std::abs(total-1)<1e-5f);
            for(int k=0;k<3;++k)require(std::abs(expected[k]-result[k])<1e-5f);
        }
    }
    HelperConfig preset;
    preset.atlas.axis=5;preset.atlas.fixed=128;preset.atlas.padding=3;
    preset.atlas.adaptive=false;preset.reconstruction.fade=.7f;
    preset.reconstruction.alpha=.02f;preset.reconstruction.recover=true;
    preset.reconstruction.foldAware=false;preset.reconstruction.tolerance=3.05f;
    preset.reconstruction.holeMode=4;preset.reconstruction.iterations=3;
    preset.camera.target={.1f,.2f,-.3f};preset.camera.pitch=.45f;
    preset.camera.autoRotate=true;preset.lockedView=8;
    preset.pixelPreview=true;preset.targetPixels=32;preset.textures=false;
    auto exported=exportConfig(preset);
    auto loaded=importConfig(ConfigJson::parse(exported.dump()));
    require(exportConfig(loaded)==exported);
    auto game=exportConfig(preset,true);
    require(!game.contains("impostor_helper")&&game.at("impostor_alpha_threshold")==.05f);
    require(game.at("impostor_atlas_views")==5&&game.at("impostor_parallax_hole_filling")==4);
    auto partial=importConfig(ConfigJson{{"impostor_depth_bias",-.5f},{"impostor_debug_mode",true},{"unrelated",42}},preset);
    require(partial.reconstruction.bias==-.5f&&partial.reconstruction.debugMode==1);
    require(partial.reconstruction.tolerance==preset.reconstruction.tolerance&&partial.lockedView==8);
    auto rounded=importConfig(ConfigJson{{"impostor_max_resolution",200},{"impostor_atlas_views",2}},preset);
    require(rounded.atlas.maximum==128&&rounded.lockedView==-1);
    for(auto bad : {ConfigJson{{"impostor_atlas_views",999}},ConfigJson{{"impostor_atlas_views",3.5}},
                    ConfigJson{{"impostor_depth_parallax","true"}},ConfigJson{{"impostor_helper",ConfigJson{{"version",2}}}},
                    ConfigJson{{"unrelated",0}}}){
        bool failed=false;try{importConfig(bad,preset);}catch(std::exception const &){failed=true;}require(failed);
    }
    // Asymmetric perspective bounds: the wide edge is far from the eye,
    // so applying the nearest depth scale to all vertices wastes area.
    jkgm::impostor_billboard rect{};
    rect.valid=true;rect.center={0,4,0};rect.right={2,0,0};rect.up={0,0,2};
    rect.uv_bounds={-1,-1,2,2};
    jkgm::gpu_3do_matrix34 identity{{1,0,0,0,1,0,0,0,1,0,0,0}};
    std::vector<Vec3> points{{-1,5,-.5f},{1,5,-.5f},{-.1f,3,.3f},{.1f,3,.3f}};
    require(projectedBillboardBounds(rect,identity,points,false,0));
    require(std::abs(rect.uv_bounds[0]-.1f)<1e-5f&&std::abs(rect.uv_bounds[2]-.9f)<1e-5f);
    require(std::abs(rect.uv_bounds[1]-.3f)<1e-5f&&std::abs(rect.uv_bounds[3]-.7f)<1e-5f);
    auto tight=rect.uv_bounds;
    require(projectedBillboardBounds(rect,identity,points,false,.025f));
    require(std::abs(rect.uv_bounds[0]-(tight[0]-.025f))<1e-5f);
    require(projectedBillboardBounds(rect,identity,points,true,0));
    require(std::abs(rect.uv_bounds[0])<1e-5f&&std::abs(rect.uv_bounds[2]-1)<1e-5f);
    auto safe=rect.uv_bounds;points.push_back({0,0,0});
    require(!projectedBillboardBounds(rect,identity,points,false,0)&&rect.uv_bounds==safe);
    require(boxCorners({-1,-2,-3},{1,2,3}).size()==8);
    preset.reconstruction.boundsMode=2;preset.reconstruction.boundsPadding=3.5f;
    auto boundsPreset=importConfig(exportConfig(preset));
    require(boundsPreset.reconstruction.boundsMode==2&&boundsPreset.reconstruction.boundsPadding==3.5f);
    std::cout<<"3DO importer, atlas packing, reconstruction math and configuration tests passed\n";
}
