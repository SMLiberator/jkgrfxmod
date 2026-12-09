#include "albedo_layers.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using editor_source::Document;
void expect(bool good,const char *msg) {
    if(!good)throw std::runtime_error(msg);
}
void shouldReject(Document data,const char *description) {
    bool rejected=false;
    try { editor_albedo::read(data); }
    catch(const std::runtime_error &) {rejected=true;}
    expect(rejected,description);
}
int main() {
    try {
        const auto defaults=editor_albedo::read(Document::object());
        expect(defaults.primaryMapping==0&&defaults.secondaryMapping==0&&
               defaults.blend==0&&!defaults.secondaryEnabled,
               "Empty metadata must keep legacy UV and no secondary image.");
        expect(defaults.primaryScale[0]==1&&defaults.secondaryScale[1]==1&&
               defaults.secondaryFactor[3]==1,
               "Layer defaults must match the experimental renderer.");
        Document material={
            {"albedo_mapping","world_planar"},
            {"albedo_scale",4.0},{"albedo_offset",{0.1,-0.2}},
            {"albedo_map2","clouds.png"},
            {"albedo_mapping2","local_planar"},
            {"albedo_scale2",{0.05,0.15}},
            {"albedo_offset2",{1.0,-3.0}},
            {"albedo_scroll2",{0.005,0.002}},
            {"albedo_factor2",{2.0,1.0,0.5,0.35}},
            {"albedo_blend2","mix"}};
        const auto layered=editor_albedo::read(material);
        expect(layered.primaryMapping==1&&layered.secondaryMapping==2,
               "Independent mapping modes failed.");
        expect(layered.primaryScale[0]==4&&layered.primaryScale[1]==4&&
               layered.secondaryScale[1]==0.15f,
               "Scalar or UV-pair scale failed.");
        expect(layered.secondaryEnabled&&layered.blend==3&&
               layered.secondaryFactor[0]==2&&
               layered.secondaryFactor[3]>0.34f&&
               layered.secondaryScroll[0]>0.004f,
               "Second-layer metadata was not read correctly.");
        expect(material["albedo_scale"]==4.0,
               "Reading layers must preserve scalar metadata.");
        for(const char *option:{"multiply","detail","add","mix"}) {
            Document m={{"albedo_blend2",option}};
            editor_albedo::read(m);
        }
        shouldReject({{"albedo_mapping","triplanar"}},
                     "Unsupported mapping must be rejected.");
        shouldReject({{"albedo_mapping2","screen"}},
                     "Unsupported second mapping must be rejected.");
        shouldReject({{"albedo_blend2","overlay"}},
                     "Unsupported blend mode must be rejected.");
        shouldReject({{"albedo_map2",""}},
                     "Empty second map must be rejected.");
        shouldReject({{"albedo_scale",{1}}},
                     "Scale arrays must contain two numbers.");
        shouldReject({{"albedo_offset",2}},
                     "Offset cannot be a scalar.");
        shouldReject({{"albedo_factor2",{1,1,1,1.1}}},
                     "Second alpha factor cannot exceed one.");
        shouldReject({{"albedo_factor2",{-1,1,1,1}}},
                     "Negative second RGB factor must be rejected.");
        shouldReject({{"albedo_scroll2",{"bad",0}}},
                     "Scroll components must be finite numbers.");
        std::cout<<"Albedo layer tests passed\n";
        return 0;
    } catch(const std::exception &e) {
        std::cerr<<"Albedo layer tests failed: "<<e.what()<<"\n";
        return 1;
    }
}
