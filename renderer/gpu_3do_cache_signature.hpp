#pragma once
// Exact byte signature for GPU 3DO source-state validation. Hash only fields
// whose values contribute to cached geometry. Runtime verifies native memory
// ranges before calling add_bytes; this helper itself does not touch JK memory.
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace jkgm {
    // Exact bounded key; hashes alone never establish equivalence.
    struct gpu_3do_content_key {
        std::vector<uint8_t> bytes;
        size_t limit=1024U*1024U;
        bool valid=true;
        void add_bytes(void const *data,size_t count) {
            if(!valid)return;
            if(count>limit-bytes.size() || (count && !data)) {
                valid=false;bytes.clear();return;
            }
            if(!count)return;
            auto const *p=static_cast<uint8_t const *>(data);
            bytes.insert(bytes.end(),p,p+count);
        }
        template<class T> void add(T const &v) {
            static_assert(std::is_trivially_copyable<T>::value,"deterministic scalar key");
            add_bytes(&v,sizeof(v));
        }
    };
    struct gpu_3do_byte_signature {
        uint64_t value=14695981039346656037ULL;
        void add_bytes(void const *data,size_t count) {
            auto const *bytes=static_cast<uint8_t const *>(data);
            for(size_t i=0;i<count;i++) {
                value^=bytes[i];
                value*=1099511628211ULL;
            }
        }
        template<typename T> void add(T const &v) {
            static_assert(std::is_trivially_copyable<T>::value,
                          "GPU 3DO signature must hash deterministic scalar state");
            add_bytes(&v,sizeof(v));
        }
    };
}
