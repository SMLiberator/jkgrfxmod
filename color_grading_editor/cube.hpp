#pragma once
#include "grading.hpp"
#include <sstream>
#include <iomanip>
#include <locale>
#include <string>

namespace grading {
struct CubeImport {
    jkgm::color_lut_data lut;
    bool clipped=false;
    bool remappedDomain=false;
};
inline CubeImport importCube(std::string const& content){
    // Standard RGB triplets with R varying fastest, then G, then B.
    // Parse a single 3D table only. Never misinterpret a 1D shaper.
    std::istringstream in(content);
    in.imbue(std::locale::classic());
    std::string line;
    int n=0;
    RGB lo{0,0,0},hi{1,1,1};
    bool minSeen=false,maxSeen=false,rangeSeen=false;
    std::vector<RGB> rows;
    size_t count=0;
    auto fail=[&](char const* reason){
        throw std::runtime_error("CUBE line "+std::to_string(count)+": "+reason);
    };
    auto end=[](std::istringstream& row){row>>std::ws;return row.eof();};
    auto finite=[](RGB const& v){return std::all_of(v.begin(),v.end(),[](float f){return std::isfinite(f);});};
    while(std::getline(in,line)){
        ++count;
        if(count==1&&line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
        bool quoted=false;
        for(size_t i=0;i<line.size();++i){
            if(line[i]=='"')quoted=!quoted;
            if(!quoted&&line[i]=='#'){line.resize(i);break;}
        }
        std::istringstream row(line);row.imbue(std::locale::classic());
        std::string token;if(!(row>>token))continue;
        if(token=="TITLE"){if(!rows.empty())fail("TITLE after table data.");continue;}
        if(token=="LUT_1D_SIZE"||token=="LUT_1D_INPUT_RANGE")fail("1D/shaper LUTs are not supported.");
        if(token=="LUT_3D_SIZE"){
            if(n||!rows.empty()||!(row>>n)||!end(row)||n<2||n>128)fail("Expected one 3D LUT size from 2 to 128.");
            rows.reserve(size_t(n)*n*n);continue;
        }
        if(token=="DOMAIN_MIN"||token=="DOMAIN_MAX"){
            bool isMin=token=="DOMAIN_MIN";auto& seen=isMin?minSeen:maxSeen;auto& v=isMin?lo:hi;
            if(seen||rangeSeen||!rows.empty()||!(row>>v[0]>>v[1]>>v[2])||!end(row)||!finite(v))fail("Invalid or duplicate input domain.");
            seen=true;continue;
        }
        if(token=="LUT_3D_INPUT_RANGE"){
            float l,h;
            if(rangeSeen||minSeen||maxSeen||!rows.empty()||!(row>>l>>h)||!end(row)||!std::isfinite(l)||!std::isfinite(h))fail("Invalid or duplicate input range.");
            lo.fill(l);hi.fill(h);rangeSeen=true;continue;
        }
        if(!n)fail("Missing LUT_3D_SIZE or unsupported directive.");
        std::istringstream values(line);values.imbue(std::locale::classic());
        RGB v;
        if(!(values>>v[0]>>v[1]>>v[2])||!end(values)||!finite(v))fail("Expected three finite RGB values.");
        if(rows.size()>=size_t(n)*n*n)fail("Too many RGB samples.");
        rows.push_back(v);
    }
    if(n<2||rows.size()!=size_t(n)*n*n)fail("Incorrect 3D sample count.");
    for(int k=0;k<3;++k)if(!(hi[k]>lo[k])||!std::isfinite(hi[k]-lo[k]))fail("Input domain must have a finite positive span.");
    CubeImport out;
    out.remappedDomain=lo!=RGB{0,0,0}||hi!=RGB{1,1,1};
    out.lut=identity(n);
    auto sampleFloat=[&](RGB input){
        int a[3],b[3];float t[3];
        for(int k=0;k<3;++k){
            double p=std::clamp((double(input[k])-lo[k])/(double(hi[k])-lo[k]),0.,1.)*(n-1);
            a[k]=int(p);b[k]=std::min(a[k]+1,n-1);t[k]=float(p-a[k]);
        }
        // Accumulate in double, so even large finite source values cannot
        // overflow before the final bounded conversion.
        std::array<double,3> v{};
        for(int z=0;z<2;++z)for(int y=0;y<2;++y)for(int x=0;x<2;++x){
            double w=double(x?t[0]:1-t[0])*(y?t[1]:1-t[1])*(z?t[2]:1-t[2]);
            auto const& c=rows[(size_t(z?b[2]:a[2])*n+(y?b[1]:a[1]))*n+(x?b[0]:a[0])];
            for(int k=0;k<3;++k)v[k]+=w*c[k];
        }
        return v;
    };
    // Remap the declared source domain to our fixed [0,1] sRGB input grid.
    // Interpolate floats before quantization/clipping.
    for(int b=0;b<n;++b)for(int g=0;g<n;++g)for(int r=0;r<n;++r){
        size_t i=(size_t(b)*n*n+g*n+r);
        std::array<double,3> v;
        if(out.remappedDomain)v=sampleFloat({float(r)/(n-1),float(g)/(n-1),float(b)/(n-1)});
        else v={rows[i][0],rows[i][1],rows[i][2]};
        for(int k=0;k<3;++k){
            if(v[k]<0||v[k]>1)out.clipped=true;
            out.lut.rgba[i*4+k]=quant(float(std::clamp(v[k],0.,1.)));
        }
    }
    return out;
}
inline std::string exportCube(jkgm::color_lut_data const& lut){
    if(lut.size<2||lut.size>128||lut.rgba.size()!=size_t(lut.size)*lut.size*lut.size*4)
        throw std::runtime_error("Invalid LUT volume.");
    std::ostringstream out;out.imbue(std::locale::classic());
    out<<"# JKGM Color Grading Editor - display-referred sRGB\n"
       <<"LUT_3D_SIZE "<<lut.size<<"\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n"
       <<std::fixed<<std::setprecision(9);
    for(size_t i=0;i<lut.rgba.size();i+=4)
        out<<double(lut.rgba[i])/65535.0<<' '<<double(lut.rgba[i+1])/65535.0<<' '<<double(lut.rgba[i+2])/65535.0<<'\n';
    return out.str();
}
}
