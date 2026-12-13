#include "renderbuffer.hpp"
#include "glad/gl.h"
#include <unordered_map>

namespace {
    std::unordered_map<GLuint,uint64_t> renderbuffer_storage_bytes;
    void record_storage(jkgm::gl::renderbuffer_format fmt,int w,int h,unsigned samples) {
        GLint id=0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&id);
        if(!id)return;
        renderbuffer_storage_bytes[GLuint(id)]=w>0 && h>0?
            uint64_t(w)*h*samples*(fmt==jkgm::gl::renderbuffer_format::depth?4U:1U):0;
    }
}
uint64_t jkgm::gl::renderbuffer_payload_bytes() {
    uint64_t total=0;
    for(auto const &entry:renderbuffer_storage_bytes)total+=entry.second;
    return total;
}


GLuint jkgm::gl::renderbuffer_traits::create()
{
    GLuint rv = 0;
    glGenRenderbuffers(1, &rv);
    return rv;
}

void jkgm::gl::renderbuffer_traits::destroy(GLuint id)
{
    renderbuffer_storage_bytes.erase(id);
    glDeleteRenderbuffers(1, &id);
}

void jkgm::gl::bind_renderbuffer(renderbuffer_view buf)
{
    glBindRenderbuffer(GL_RENDERBUFFER, *buf);
}

void jkgm::gl::renderbuffer_storage(renderbuffer_format fmt, size<2, int> dimensions)
{
    glRenderbufferStorage(
        GL_RENDERBUFFER, static_cast<GLenum>(fmt), get<x>(dimensions), get<y>(dimensions));
    record_storage(fmt,get<x>(dimensions),get<y>(dimensions),1U);
}

void jkgm::gl::renderbuffer_storage_multisample(size_type num_samples,
                                               renderbuffer_format fmt,
                                               size<2, int> dimensions)
{
    glRenderbufferStorageMultisample(GL_RENDERBUFFER,
                                     num_samples,
                                     static_cast<GLenum>(fmt),
                                     get<x>(dimensions),
                                     get<y>(dimensions));
    record_storage(fmt,get<x>(dimensions),get<y>(dimensions),unsigned(num_samples));
}

namespace jkgm::gl {
    static_assert(renderbuffer_format::depth == renderbuffer_format(GL_DEPTH_COMPONENT));
    static_assert(renderbuffer_format::stencil == renderbuffer_format(GL_STENCIL_INDEX));
}
