#define STB_IMAGE_IMPLEMENTATION
#include "png_write.hpp"
#include "history.hpp"
#include "project.hpp"
#include "cube.hpp"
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
    Document a,b;a.setBase(base);b.setBase(base);
    a.adjustments.saturation=0;a.dirty=true;
    b.adjustments.brightness=.1f;b.dirty=true;
    auto gray=sample(a.baked(),{1,0,0});
    CHECK(std::abs(gray[0]-gray[1])<.00003f&&std::abs(gray[1]-gray[2])<.00003f);
    a.revert();CHECK(!a.dirty&&b.dirty&&b.adjustments.brightness==.1f);
    auto saved=b.baked();b.accept(saved);CHECK(!b.dirty&&b.adjustments.brightness==.1f);
    CHECK(b.base().rgba==base.rgba&&b.savedLut->rgba==saved.rgba);
    b.adjustments.brightness=.2f;b.dirty=true;b.revert();
    CHECK(!b.dirty&&b.adjustments.brightness==.1f&&b.baked().rgba==saved.rgba);
    auto big=identity(32);jkgm::color_lut_data d;
    CHECK(jkgm::decode_color_lut(png(big,16),d)&&d.rgba==big.rgba);
    Curve points{{0,0},{.25f,.1f},{.65f,.9f},{1,1}};
    CHECK(std::abs(curve(points,.25f)-.1f)<.00001f);
    CHECK(std::abs(curve(points,.65f)-.9f)<.00001f);
    CHECK(std::abs(curve(points,.125f)-curve(points,.125f,false))>.001f);
    float prev=0;
    for(int i=0;i<=1000;++i){float v=curve(points,i/1000.f);CHECK(v>=prev-.00001f&&v>=0&&v<=1);prev=v;}
    Curve hump{{0,0},{.5f,.7f},{1,.2f}};
    for(int i=0;i<=1000;++i){float v=curve(hump,i/1000.f);CHECK(v>=0&&v<=.70001f);}
    CHECK(std::abs(curve(Curve{{0,0},{1,1}},.42f)-.42f)<.00001f);
    Curve inset{{.2f,.1f},{.8f,.9f}};
    for(bool smooth:{false,true}){
        CHECK(curve(inset,0,smooth)==.1f&&curve(inset,1,smooth)==.9f);
        CHECK(std::abs(curve(inset,.5f,smooth)-.5f)<.00001f);
    }
    Document project;auto projectBase=identity(5);projectBase.rgba[0]=12345;project.setBase(projectBase);
    project.resolution=8;project.bits=8;project.adjustments.tint=.25f;
    project.adjustments.curves[0]=inset;project.adjustments.smoothCurves[0]=false;
    // Old projects remain readable with neutral new settings.
    auto oldBaked=project.baked();
    auto oldJson=projectJson(project,oldBaked);
    oldJson["version"]=1;oldJson["adjustments"].erase("intensity");oldJson["adjustments"].erase("wheels");
    auto oldProject=loadProject(oldJson,oldBaked,8);
    CHECK(oldProject.adjustments.intensity==1&&oldProject.adjustments.wheels[0].strength==0);
    CHECK(oldProject.baked().rgba==oldBaked.rgba);
    project.adjustments.intensity=.65f;
    project.adjustments.wheels[0]={.6f,.4f,-.05f};
    project.adjustments.wheels[1]={.2f,.1f,.02f};
    auto bakedProject=project.baked();
    auto json=projectJson(project,bakedProject);
    auto restored=loadProject(Json::parse(json.dump()),bakedProject,8);
    CHECK(restored.base().rgba==project.base().rgba&&restored.bits==8&&restored.resolution==8);
    CHECK(restored.adjustments.tint==.25f&&restored.adjustments.curves[0]==inset&&!restored.adjustments.smoothCurves[0]);
    CHECK(!restored.dirty&&restored.savedLut->rgba==bakedProject.rgba&&restored.baked().rgba==bakedProject.rgba);
    CHECK(restored.adjustments.intensity==.65f&&restored.adjustments.wheels[0].hue==.6f&&restored.adjustments.wheels[0].strength==.4f&&restored.adjustments.wheels[0].luminance==-.05f);
    // Bake preserves the exact quantized output, saved reference and undoable base.
    auto beforeBake=restored.state();
    restored.flatten();auto afterBake=restored.state();
    CHECK(restored.dirty&&neutralGrade(restored.adjustments)&&restored.baked().rgba==bakedProject.rgba);
    CHECK(restored.savedLut->rgba==bakedProject.rgba&&beforeBake.base!=afterBake.base);
    History bakeHistory;bakeHistory.push({Action::Kind::edit,11,beforeBake,afterBake});
    restored.restore(bakeHistory.undoAction().before);bakeHistory.didUndo();
    CHECK(restored.state().base==beforeBake.base&&!restored.dirty&&restored.adjustments.intensity==.65f);
    restored.restore(bakeHistory.redoAction().after);bakeHistory.didRedo();
    CHECK(restored.state().base==afterBake.base&&restored.dirty&&neutralGrade(restored.adjustments));
    restored.revert();
    CHECK(restored.state().base==beforeBake.base&&!restored.dirty&&restored.adjustments.intensity==.65f);
    Document zero=project;zero.adjustments.intensity=0;
    CHECK(zero.baked().rgba==bake(identity(8),Adjustments{},8,8).rgba);
    zero.flatten();CHECK(zero.adjustments.intensity==1&&zero.baked().rgba==bake(identity(8),Adjustments{},8,8).rgba);
    Document half;half.setBase(identity(5));half.resolution=5;half.adjustments.brightness=.2f;
    auto full=half.baked();half.adjustments.intensity=.5f;auto blended=half.baked();
    auto neutral=identity(5);
    for(size_t i=0;i<full.rgba.size();++i)CHECK(std::abs(int(blended.rgba[i])-(int(full.rgba[i])+int(neutral.rgba[i]))/2)<=1);
    Adjustments tone;tone.wheels[0]={0,1,0};
    auto dark=adjust(RGB{.2f,.2f,.2f},tone),light=adjust(RGB{.8f,.8f,.8f},tone);
    CHECK(dark[0]>dark[1]&&light[0]>light[1]&&dark[0]-dark[1]>light[0]-light[1]);
    CHECK(std::abs(luma(dark)-.2f)<.0001f);
    tone={};tone.wheels[1].luminance=.1f;
    auto mid=adjust(RGB{.5f,.5f,.5f},tone);CHECK(std::abs(mid[0]-.6f)<.0001f&&std::abs(mid[1]-.6f)<.0001f);
    tone={};tone.wheels[2]={.6666667f,1,0};
    auto high=adjust(RGB{.7f,.7f,.7f},tone);CHECK(high[2]>high[0]);
    restored.adjustments.tint=.5f;restored.dirty=true;restored.revert();
    CHECK(restored.adjustments.tint==.25f&&!restored.dirty);
    auto stale=bakedProject;stale.rgba[0]^=1;
    bool rejected=false;try{loadProject(json,stale,8);}catch(std::exception const&){rejected=true;}
    CHECK(rejected);
    json["adjustments"]["curves"][0]=Curve{{.8f,0},{.2f,1}};
    rejected=false;try{loadProject(json,bakedProject,8);}catch(std::exception const&){rejected=true;}
    CHECK(rejected);
    History history;
    Document x,y;x.setBase(base);y.setBase(base);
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
    auto state=x.state();x.adjustments.smoothCurves[0]=false;x.restore(state);
    CHECK(x.adjustments.smoothCurves[0]);
    Document duplicate=x;duplicate.adjustments.brightness=.4f;duplicate.dirty=true;
    CHECK(x.adjustments.brightness!=duplicate.adjustments.brightness&&x.state().base==duplicate.state().base);
    duplicate.flatten();CHECK(x.state().base!=duplicate.state().base&&x.base().rgba==base.rgba);
    history.push({Action::Kind::rename,3,{},{},"old.lut","new.lut"});
    CHECK(history.undoAction().oldName=="old.lut");history.didUndo();
    CHECK(history.redoAction().newName=="new.lut");
    // CUBE interchange preserves channel order and all 16-bit samples.
    auto cubeBase=identity(5);cubeBase.rgba[0]=12345;cubeBase.rgba[7]=65535;
    auto cubeText=exportCube(cubeBase);
    auto cubeRoundtrip=importCube(cubeText);
    CHECK(cubeRoundtrip.lut.rgba==cubeBase.rgba&&!cubeRoundtrip.clipped&&!cubeRoundtrip.remappedDomain);
    auto channelOrder=importCube("# red fastest\nTITLE \"test # title\"\nLUT_3D_SIZE 2\n"
        "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n");
    CHECK(channelOrder.lut.rgba==identity(2).rgba);
    auto remapped=importCube("LUT_3D_SIZE 2\nDOMAIN_MIN -1 -1 -1\nDOMAIN_MAX 1 1 1\n"
        "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n");
    CHECK(remapped.remappedDomain&&!remapped.clipped&&remapped.lut.rgba[0]==32768&&remapped.lut.rgba[1]==32768&&remapped.lut.rgba[2]==32768);
    auto clipped=importCube("LUT_3D_SIZE 2\nLUT_3D_INPUT_RANGE 0 1\n"
        "-.1 0 0\n1.1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n");
    CHECK(clipped.clipped&&!clipped.remappedDomain&&clipped.lut.rgba[0]==0&&clipped.lut.rgba[4]==65535);
    for(auto const& bad:std::vector<std::string>{
        "LUT_1D_SIZE 2\n0 0 0\n1 1 1\n",
        "LUT_3D_SIZE 129\n","LUT_3D_SIZE 2\n0 0 0\n",
        cubeText+"0 0 0\n", "LUT_3D_SIZE 2\nNaN 0 0\n",
        "LUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MIN 1 1 1\n",
        "LUT_3D_SIZE 2\nLUT_1D_SIZE 2\n"}){
        rejected=false;try{importCube(bad);}catch(std::exception const&){rejected=true;}CHECK(rejected);
    }
    std::cout<<"LUT layout, precision, interpolation and edit state OK\n";
}
