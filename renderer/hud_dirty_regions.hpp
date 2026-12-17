#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define JKGM_HUD_SSE2 1
#endif

namespace jkgm {
    struct hud_dirty_rect {
        int left=0;
        int top=0;
        int right=0;
        int bottom=0;
    };

    struct hud_dirty_regions {
        std::vector<hud_dirty_rect> rects;
        std::uint64_t changed_pixels=0;
        std::uint64_t upload_pixels=0;
        bool full_upload=false;
    };

    // The DirectDraw Lock exposes raw memory, so no write notifications are
    // assumed. Test every row of the actual RGB565 source against the key.
    inline bool hud_row_has_content(std::uint16_t const *row,int width,std::uint16_t key)
    {
        int x=0;
#if defined(JKGM_HUD_SSE2)
        auto const k=_mm_set1_epi16(static_cast<short>(key));
        for(;x<=width-32;x+=32) {
            auto const a=_mm_cmpeq_epi16(_mm_loadu_si128(reinterpret_cast<__m128i const *>(row+x)),k);
            auto const b=_mm_cmpeq_epi16(_mm_loadu_si128(reinterpret_cast<__m128i const *>(row+x+8)),k);
            auto const c=_mm_cmpeq_epi16(_mm_loadu_si128(reinterpret_cast<__m128i const *>(row+x+16)),k);
            auto const d=_mm_cmpeq_epi16(_mm_loadu_si128(reinterpret_cast<__m128i const *>(row+x+24)),k);
            if(_mm_movemask_epi8(_mm_and_si128(_mm_and_si128(a,b),_mm_and_si128(c,d)))!=0xffff)
                return true;
        }
        for(;x<=width-8;x+=8) {
            auto const a=_mm_cmpeq_epi16(_mm_loadu_si128(reinterpret_cast<__m128i const *>(row+x)),k);
            if(_mm_movemask_epi8(a)!=0xffff)return true;
        }
#endif
        for(;x<width;++x)
            if(row[x]!=key)return true;
        return false;
    }

    // Masks describe the current source and the exact raw mirror respectively.
    // Keep their storage across frames; a non-zero entry means at least one
    // non-key pixel. Unaligned rows and scalar-width tails are supported.
    inline std::size_t find_hud_active_rows(std::uint16_t const *source,
        int width,int height,std::uint16_t key,std::vector<std::uint8_t> &rows)
    {
        rows.resize(std::size_t(height));
        std::size_t active=0;
        for(int y=0;y<height;++y) {
            rows[y]=hud_row_has_content(source+std::size_t(y)*width,width,key)?1:0;
            active+=rows[y];
        }
        return active;
    }

    inline void clear_hud_active_rows(std::uint16_t *source,int width,int height,
        std::uint16_t key,std::vector<std::uint8_t> const &rows)
    {
        for(int y=0;y<height;++y) {
            if(!rows[y])continue;
            auto *row=source+std::size_t(y)*width;
            std::fill_n(row,width,key);
        }
    }

    // Find changed RGB565 rows before conversion. Full-width memcmp quickly
    // rejects unchanged rows, while 32-row bands limit GL upload call count.
    // Unknown/direct Lock writes are covered: no dirty notifications needed.
    inline hud_dirty_regions find_hud_dirty_regions(
        std::uint16_t const *source,std::uint16_t const *previous,
        int width,int height,bool force_full,
        std::uint8_t const *source_rows=nullptr,std::uint8_t const *previous_rows=nullptr)
    {
        hud_dirty_regions out;
        if(!source || width<=0 || height<=0)return out;
        auto const total=std::uint64_t(width)*std::uint64_t(height);
        auto full=[&]() {
            out.rects.clear();
            out.rects.push_back({0,0,width,height});
            out.full_upload=true;
            out.upload_pixels=total;
        };
        if(force_full || !previous) {
            full();
            return out;
        }
        constexpr int rows_per_band=32;
        constexpr std::size_t max_regions=12;
        for(int start=0;start<height;start+=rows_per_band) {
            int const stop=std::min(height,start+rows_per_band);
            int left=width,right=0,top=height,bottom=0;
            for(int y=start;y<stop;++y) {
                // Both rows are known to consist entirely of the same key.
                // Still compare a previously active row if content vanished.
                if(source_rows && previous_rows && !source_rows[y] && !previous_rows[y])
                    continue;
                auto const offset=std::size_t(y)*std::size_t(width);
                auto const *a=source+offset;
                auto const *b=previous+offset;
                if(std::memcmp(a,b,std::size_t(width)*sizeof(std::uint16_t))==0)
                    continue;
                int first=0,last=width;
                while(first<width && a[first]==b[first])++first;
                while(last>first && a[last-1]==b[last-1])--last;
                for(int x=first;x<last;++x)
                    if(a[x]!=b[x])++out.changed_pixels;
                left=std::min(left,first);
                right=std::max(right,last);
                top=std::min(top,y);
                bottom=y+1;
            }
            if(right<=left)continue;
            // Adjacent bands with identical X coverage can share an upload.
            if(!out.rects.empty() && out.rects.back().bottom==top &&
               out.rects.back().left==left && out.rects.back().right==right) {
                out.rects.back().bottom=bottom;
            }
            else out.rects.push_back({left,top,right,bottom});
        }
        for(auto const &r:out.rects)
            out.upload_pixels+=std::uint64_t(r.right-r.left)*std::uint64_t(r.bottom-r.top);
        // Too many subuploads or excessive region padding: one full upload
        // beats dozens of driver calls at high resolutions.
        if(out.rects.size()>max_regions || out.upload_pixels*2U>=total)
            full();
        return out;
    }
}

#if defined(JKGM_HUD_SSE2)
#undef JKGM_HUD_SSE2
#endif
