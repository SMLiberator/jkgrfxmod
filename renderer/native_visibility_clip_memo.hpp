#pragma once
// Exact, root-local memo for the native perspective position-only portal clip.
// No approximate containment, portal state or DFS decisions are cached.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace jkgm::native_visibility_clip_memo {
constexpr size_t max_input=8, max_output=12;
struct key {
    uintptr_t indices=0;
    uint32_t count=0, control=0;
    std::array<uint32_t,9> planes{};
    std::array<uint32_t,max_input*3> vertices{};
};
inline bool equal(key const &a,key const &b) {
    return a.indices==b.indices && a.count==b.count &&
        a.control==b.control && a.planes==b.planes &&
        a.count<=max_input &&
        std::memcmp(a.vertices.data(),b.vertices.data(),a.count*12U)==0;
}
struct result {
    uint32_t count=0,status=0;
    std::array<uint32_t,max_output*3> vertices{};
};
inline bool equal(result const &a,result const &b) {
    return a.count==b.count && a.status==b.status && a.count<=max_output &&
        std::memcmp(a.vertices.data(),b.vertices.data(),a.count*12U)==0;
}
class cache {
    struct entry { uint32_t epoch=0; key input{}; result output{}; };
    static constexpr size_t capacity=32768;
    std::vector<entry> entries;
    uint32_t epoch=0;
    size_t index(key const &k) const {
        uint32_t h=uint32_t(k.indices>>2U)*0x9e3779b1U;
        for(auto v:k.planes) { h^=v; h*=0x85ebca6bU; h^=h>>13U; }
        h^=h>>16U;
        return h&(capacity-1U);
    }
public:
    bool reset() {
        if(entries.empty()) {
            try { entries.resize(capacity); } catch(...) { return false; }
        }
        if(++epoch==0U) { for(auto &e:entries)e.epoch=0; epoch=1; }
        return true;
    }
    result const *find(key const &k) const {
        if(entries.empty() || !epoch || !k.count || k.count>max_input)return nullptr;
        auto const &e=entries[index(k)];
        return e.epoch==epoch && equal(e.input,k)?&e.output:nullptr;
    }
    void store(key const &k,result const &r) {
        if(entries.empty() || !epoch || !k.count || k.count>max_input ||
            r.count>max_output)return;
        auto &e=entries[index(k)]; e.input=k; e.output=r; e.epoch=epoch;
    }
};
} // namespace jkgm::native_visibility_clip_memo
