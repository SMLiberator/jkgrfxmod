#define STB_IMAGE_IMPLEMENTATION
#include "png_write.hpp"
#include "history.hpp"
#include <iostream>
#define CHECK(x) do{if(!(x)){std::cerr<<"Failed: "<<#x<<" at "<<__LINE__<<"\n";return 1;}}while(false)
int main(){
    using namespace grading;
    for(int bits:{8,16}){
        auto lut=identity(5);lut.rgba[0]=12345;
        jkgm::color_lut_data decoded;
        CHECK(jkgm::decode_color_lut(png(lut,bits),decoded));
        CHECK(decoded.size==5);
        CHECK(decoded.rgba[0]==(bits==16?12345:((12345+128)/257)*257));
        for(size_t i=1;i<lut.rgba.size();++i)CHECK(decoded.rgba[i]==(bits==16?lut.rgba[i]:((uint32_t(lut.rgba[i])+128)/257)*257));
    }
    auto base=identity(32);
    auto c=sample(base,{.17f,.51f,.91f});
    CHECK(std::abs(c[0]-.17f)<.00003f&&std::abs(c[1]-.51f)<.00003f&&std::abs(c[2]-.91f)<.00003f);
    Document a,b;a.base=base;b.base=base;
    a.adjustments.saturation=0;a.dirty=true;
    b.adjustments.brightness=.1f;b.dirty=true;
    auto gray=sample(a.baked(),{1,0,0});
    CHECK(std::abs(gray[0]-gray[1])<.00003f&&std::abs(gray[1]-gray[2])<.00003f);
    a.revert();CHECK(!a.dirty&&b.dirty&&b.adjustments.brightness==.1f);
    auto saved=b.baked();b.accept(saved);CHECK(!b.dirty&&b.adjustments.brightness==0);
    CHECK(b.base.rgba==saved.rgba);
    auto big=identity(32);jkgm::color_lut_data d;
    CHECK(jkgm::decode_color_lut(png(big,16),d)&&d.rgba==big.rgba);
    History history;
    Document x,y;x.base=base;y.base=base;
    auto initial=x.state();x.adjustments.brightness=.1f;x.dirty=true;
    history.push({Action::Kind::edit,1,initial,x.state()});
    auto intermediate=x.state();x.adjustments.brightness=.2f;
    history.push({Action::Kind::edit,1,intermediate,x.state()},true);
    CHECK(history.canUndo()&&!history.canRedo());
    auto action=history.undoAction();x.restore(action.before);history.didUndo();
    CHECK(!history.canUndo()&&history.canRedo()&&!x.dirty&&x.adjustments.brightness==0);
    x.restore(history.redoAction().after);history.didRedo();
    CHECK(x.dirty&&x.adjustments.brightness==.2f);
    auto yBefore=y.state();y.adjustments.tint=.3f;y.dirty=true;
    history.push({Action::Kind::edit,2,yBefore,y.state()});
    history.push({Action::Kind::deletion,1,{},{}});
    CHECK(history.undoAction().kind==Action::Kind::deletion);
    history.didUndo();CHECK(history.canRedo());
    history.forget(1);CHECK(!history.canRedo()&&history.undoAction().id==2);
    history.didUndo();history.push({Action::Kind::edit,3,{},{}});
    CHECK(!history.canRedo()&&history.undoAction().id==3);
    std::cout<<"LUT layout, precision, interpolation and edit state OK\n";
}
