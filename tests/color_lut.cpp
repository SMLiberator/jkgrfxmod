#define STB_IMAGE_IMPLEMENTATION
#include "renderer/color_lut_runtime.hpp"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "common/stb_image_write.h"
#include <cassert>
#include <iostream>

int main()
{
    // 2^3 PNG, B slices left-to-right, G high at top, R fastest.
    // The red=1 samples deliberately contain 12345 in blue to prove
    // that the 16-bit decoder does not truncate to eight bits.
    std::vector<uint8_t> data={
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,4,0,0,0,2,16,2,0,0,0,160,90,54,119,0,0,0,31,73,68,65,84,120,156,99,96,96,248,255,31,132,255,255,55,176,132,208,48,54,24,128,36,33,28,144,48,136,13,0,90,210,21,145,176,153,89,51,0,0,0,0,73,69,78,68,174,66,96,130
    };
    jkgm::color_lut_data lut;
    assert(jkgm::decode_color_lut(data,lut) && lut.size==2 && lut.rgba.size()==32);
    for(int b=0;b<2;++b)for(int g=0;g<2;++g)for(int r=0;r<2;++r) {
        size_t const i=(b*4+g*2+r)*4;
        assert(lut.rgba[i]==r*65535);
        assert(lut.rgba[i+1]==g*65535);
        assert(lut.rgba[i+2]==(r?12345:b*65535));
        assert(lut.rgba[i+3]==65535);
    }
    data.clear();
    auto writer=[](void* ctx,void* src,int count) {
        auto& v=*static_cast<std::vector<uint8_t>*>(ctx);
        auto* p=static_cast<uint8_t*>(src);
        v.insert(v.end(),p,p+count);
    };
    uint8_t rgb[24]{};
    for(int g=0;g<2;++g)for(int b=0;b<2;++b)for(int r=0;r<2;++r) {
        int const i=((1-g)*4+b*2+r)*3;
        rgb[i]=uint8_t(27+r*100);rgb[i+1]=uint8_t(g*255);rgb[i+2]=uint8_t(b*255);
    }
    assert(stbi_write_png_to_func(writer,&data,4,2,3,rgb,12));
    assert(jkgm::decode_color_lut(data,lut));
    assert(lut.rgba[0]==27*257 && lut.rgba[4]==127*257);
    data.clear();
    assert(stbi_write_png_to_func(writer,&data,2,2,3,rgb,6));
    assert(!jkgm::decode_color_lut(data,lut) && lut.size==0);
    data[0]=0;
    assert(!jkgm::decode_color_lut(data,lut));
    using namespace jkgm;
    assert(normalize_color_lut_name("Night")=="night.lut");
    assert(normalize_color_lut_name("NIGHT.LUT")=="night.lut");
    for(auto const* bad:{"","../night","a/b","a\\b","night.png",".lut","a b","C:night"})
        assert(normalize_color_lut_name(bad).empty());
    color_lut_controls controls;
    assert(controls.request(1,{color_lut_command_kind::select,"night",1,2}));
    assert(controls.request(1,{color_lut_command_kind::strength,"",.5f,1}));
    auto deferred=controls.consume(1,false);
    assert(deferred.commands.empty());
    auto commands=controls.consume(1);
    assert(commands.generation==deferred.generation&&commands.commands.size()==2);
    assert(commands.commands[0].name=="night.lut"&&commands.commands[1].value==.5f);
    assert(controls.request(1,{color_lut_command_kind::clear,"",1,0}));
    auto changed=controls.consume(2);
    assert(changed.generation!=commands.generation&&changed.commands.empty());
    assert(controls.request(3,{color_lut_command_kind::reset,"",1,0}));
    assert(controls.consume(3).commands.size()==1);
    controls.release_world(3);
    assert(controls.consume(3).generation!=changed.generation);
    assert(!controls.request(3,{color_lut_command_kind::select,"../bad",1,0}));
    assert(!controls.request(3,{color_lut_command_kind::clear,"",1,-1}));
    assert(color_lut_fade(10,2,9)==0&&color_lut_fade(10,2,11)==.5f&&color_lut_fade(10,2,12)==1);
    color_lut_data constant;constant.size=2;constant.rgba.resize(32);
    for(size_t i=0;i<constant.rgba.size();i+=4){constant.rgba[i]=65535;constant.rgba[i+3]=65535;}
    auto blended=blend_color_luts(nullptr,&constant,.5f);
    auto c=sample_color_lut(&blended,{.2f,.6f,.8f});
    assert(std::abs(c[0]-.6f)<.00003f&&std::abs(c[1]-.3f)<.00003f&&std::abs(c[2]-.4f)<.00003f);
    assert(sample_color_lut(nullptr,{.2f,.6f,.8f})==(lut_rgb{.2f,.6f,.8f}));
    assert(fast_color_lut_size(32,1)==32&&fast_color_lut_size(32,2)==64);
    assert(fast_color_lut_size(128,2)==128&&fast_color_lut_size(48,2)==64);
    color_lut_data neutral;neutral.size=32;neutral.rgba.resize(32U*32U*32U*4U);
    for(int b=0;b<32;++b)for(int g=0;g<32;++g)for(int r=0;r<32;++r){
        size_t i=(size_t(b)*32*32+g*32+r)*4;
        neutral.rgba[i]=uint16_t(std::lround(r/31.f*65535));
        neutral.rgba[i+1]=uint16_t(std::lround(g/31.f*65535));
        neutral.rgba[i+2]=uint16_t(std::lround(b/31.f*65535));
        neutral.rgba[i+3]=65535;
    }
    auto fast=prepare_fast_color_lut(neutral,32);
    auto finer=prepare_fast_color_lut(neutral,64);
    float max_error=0,finer_error=0;
    for(int i=0;i<=1024;++i){
        float x=i/1024.f;
        auto v=sample_color_lut(&fast,{std::sqrt(x),std::sqrt(x),std::sqrt(x)});
        auto w=sample_color_lut(&finer,{std::sqrt(x),std::sqrt(x),std::sqrt(x)});
        max_error=(std::max)(max_error,std::abs(v[0]-x));
        finer_error=(std::max)(finer_error,std::abs(w[0]-x));
    }
    assert(max_error<.0004f&&finer_error<.00012f&&finer_error<max_error);
    auto fast_constant=prepare_fast_color_lut(constant,8);
    auto v=sample_color_lut(&fast_constant,{.2f,.4f,.6f});
    assert(std::abs(v[0]-1)<.00001f&&v[1]==0&&v[2]==0);
    assert(fast_color_lut_size(32,3)==32&&fast_color_lut_size(32,4)==32&&fast_color_lut_size(32,5)==64);
    assert(fast_color_lut_size(128,5)==128);
    auto semi=prepare_fast_color_lut(neutral,32,3);
    auto direct=prepare_fast_color_lut(neutral,32,4);
    auto direct_fine=prepare_fast_color_lut(neutral,64,5);
    for(size_t i=0;i<semi.rgba.size();i+=4)for(int k=0;k<3;++k)
        assert(semi.rgba[i+k]==uint16_t(std::lround(lut_decode_srgb(float(neutral.rgba[i+k])/65535.f)*65535.f)));
    for(int i=0;i<=1024;++i){
        float x=i/1024.f,s=lut_encode_srgb(x);
        auto a=sample_color_lut(&semi,{s,s,s});
        auto b=sample_color_lut(&direct,{x,x,x});
        auto c=sample_color_lut(&direct_fine,{x,x,x});
        assert(std::abs(a[0]-x)<.001f&&std::abs(b[0]-x)<.0001f&&std::abs(c[0]-x)<.0001f);
    }
    // A deliberately non-neutral table exercises channel order and both
    // input mappings at their exact lattice points.
    auto nonneutral=neutral;
    for(size_t i=0;i<nonneutral.rgba.size();i+=4){nonneutral.rgba[i]=neutral.rgba[i+1];nonneutral.rgba[i+1]=65535-neutral.rgba[i+2];nonneutral.rgba[i+2]=neutral.rgba[i];}
    for(int mode:{3,4,5}){
        auto prepared=prepare_fast_color_lut(nonneutral,8,mode);
        auto source=&nonneutral;
        for(int b=0;b<8;++b)for(int g=0;g<8;++g)for(int r=0;r<8;++r){
            lut_rgb p{r/7.f,g/7.f,b/7.f},q=p;
            if(mode!=3)for(auto& v:q)v=lut_encode_srgb(v);
            auto expected=sample_color_lut(source,q);
            auto actual=sample_color_lut(&prepared,p);
            for(int k=0;k<3;++k)assert(std::abs(actual[k]-lut_decode_srgb(expected[k]))<.00003f);
        }
    }
    std::cout<<"Fast neutral LUT max linear error: "<<max_error<<", finer: "<<finer_error<<"\n";
    std::cout<<"Color LUT decoding, controls, and transition blending OK\n";
}
