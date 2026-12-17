#include "hud_dirty_regions.hpp"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>
#include <random>

using jkgm::find_hud_dirty_regions;

static void verify_reconstruction(int width,int height,std::vector<std::uint16_t> const &before,
                                  std::vector<std::uint16_t> const &after,bool force_full=false)
{
    auto changes=find_hud_dirty_regions(after.data(),before.data(),width,height,force_full);
    auto reconstructed=before;
    for(auto const &r:changes.rects) {
        assert(0<=r.left && r.left<r.right && r.right<=width);
        assert(0<=r.top && r.top<r.bottom && r.bottom<=height);
        for(int y=r.top;y<r.bottom;++y)
            for(int x=r.left;x<r.right;++x)
                reconstructed[std::size_t(y)*width+x]=after[std::size_t(y)*width+x];
    }
    assert(reconstructed==after);
}

static void verify_sparse_frames(int w,int h,std::uint32_t seed)
{
    std::mt19937 rng(seed);
    std::vector<std::uint16_t> source(std::size_t(w)*h,0xf81f),mirror=source;
    std::vector<std::uint8_t> current,previous;
    std::uint16_t key=0xf81f;
    for(int frame=0;frame<80;++frame) {
        bool const key_changed=frame==40;
        if(key_changed)key=0x07e0;
        // Newly initialized or fully overwritten source, direct arbitrary
        // writes, repeated content, empty and disappearing rows.
        if(frame==0 || frame==25 || frame==55)
            std::fill(source.begin(),source.end(),0x1234);
        else if(frame%6==1 || frame%6==2)
            source[std::size_t(h-1)*w+w-1]=0x1234;
        else if(frame%6==3)
            for(int i=0;i<17;++i)
                source[rng()%source.size()]=static_cast<std::uint16_t>(rng());
        else if(frame%6==4)
            std::fill_n(source.data()+std::size_t(h/2)*w,w,0x5678);
        bool const force_full=frame==0 || key_changed;
        auto const active=jkgm::find_hud_active_rows(source.data(),w,h,key,current);
        std::size_t expected_active=0;
        for(int y=0;y<h;++y) {
            auto start=source.begin()+std::size_t(y)*w;
            bool const expected=std::any_of(start,start+w,[&](std::uint16_t p){return p!=key;});
            assert(bool(current[y])==expected);
            expected_active+=expected?1:0;
        }
        assert(active==expected_active);
        auto baseline=find_hud_dirty_regions(source.data(),mirror.data(),w,h,force_full);
        // Test false->true mode transitions with a missing previous mask too.
        bool const sparse=frame%10!=7;
        auto optimized=find_hud_dirty_regions(source.data(),mirror.data(),w,h,force_full,
            sparse?current.data():nullptr,
            sparse && previous.size()==std::size_t(h)?previous.data():nullptr);
        assert(baseline.full_upload==optimized.full_upload);
        assert(baseline.rects.size()==optimized.rects.size());
        assert(baseline.changed_pixels==optimized.changed_pixels);
        assert(baseline.upload_pixels==optimized.upload_pixels);
        for(std::size_t i=0;i<baseline.rects.size();++i) {
            auto const &a=baseline.rects[i],&b=optimized.rects[i];
            assert(a.left==b.left && a.right==b.right && a.top==b.top && a.bottom==b.bottom);
            for(int y=b.top;y<b.bottom;++y)
                std::copy_n(source.data()+std::size_t(y)*w+b.left,b.right-b.left,
                            mirror.data()+std::size_t(y)*w+b.left);
        }
        assert(mirror==source);
        if(sparse) {
            jkgm::clear_hud_active_rows(source.data(),w,h,key,current);
            previous.swap(current);
        }
        else {
            std::fill(source.begin(),source.end(),key);
            previous.clear();
        }
        assert(std::all_of(source.begin(),source.end(),[&](std::uint16_t p){return p==key;}));
    }
}

int main()
{
    // Including both sides of SIMD boundaries, unaligned strides, tails,
    // one row and heights spanning the existing dirty-rectangle bands.
    for(int width:{1,7,8,9,31,32,33,63,64,65,129,1920}) {
        verify_sparse_frames(width,1,42);
        verify_sparse_frames(width,81,3107);
    }
    constexpr int w=129,h=81;
    std::vector<std::uint16_t> before(w*h,0xf81f),after=before;
    auto unchanged=find_hud_dirty_regions(after.data(),before.data(),w,h,false);
    assert(unchanged.rects.empty() && unchanged.upload_pixels==0 && !unchanged.full_upload);
    after[10*w+15]=0xff;
    auto one=find_hud_dirty_regions(after.data(),before.data(),w,h,false);
    assert(one.rects.size()==1 && !one.full_upload && one.changed_pixels==1);
    assert(one.rects[0].left==15 && one.rects[0].right==16);
    verify_reconstruction(w,h,before,after);
    after[80*w+128]=0xfe;
    verify_reconstruction(w,h,before,after);
    auto first=find_hud_dirty_regions(after.data(),before.data(),w,h,true);
    assert(first.full_upload && first.rects.size()==1 && first.upload_pixels==w*h);
    verify_reconstruction(w,h,before,after,true);
    std::fill(after.begin(),after.end(),0x1234);
    auto all=find_hud_dirty_regions(after.data(),before.data(),w,h,false);
    assert(all.full_upload);
    verify_reconstruction(w,h,before,after);
    // Transparent pixels must be cleared when content disappears.
    before=after;
    after[1*w+5]=0xf81f;
    verify_reconstruction(w,h,before,after);
    // Unaligned dimensions, multiple isolated bands and non-adjacent rows.
    for(int x=0;x<w;++x)after[47*w+x]=0x001f;
    verify_reconstruction(w,h,before,after);
    // Odd sizes and fresh initialization, including a null previous buffer.
    auto initial=find_hud_dirty_regions(after.data(),nullptr,w,h,false);
    assert(initial.full_upload && initial.upload_pixels==w*h);
    assert(find_hud_dirty_regions(nullptr,nullptr,w,h,false).rects.empty());
}
