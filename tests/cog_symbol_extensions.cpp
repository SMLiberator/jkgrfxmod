#include "renderer/cog_symbol_extensions.hpp"
#include <cassert>
using namespace jkgm::cog_symbol_extensions;
int main() {
    std::array<float,3> v{};
    const std::array<float,3> initial{0,0,1}, override_value{1,-2,0.5f}, zero{};
    assert(parse_initial_vector("(0/0/1)",v) && v==initial);
    assert(resolve_vector_value("(1/-2/0.5)",v) && v==override_value);
    assert(resolve_vector_value("(0/0/1)",v) && v==initial);
    for(auto p : {"(1/2)", "(1/2/3", "(1/2/3)garbage", "(nan/2/3)", "(1/inf/3)", ""}) {
        v=override_value;
        assert(!resolve_vector_value(p,v) && v==zero);
    }
    v=override_value;
    assert(!resolve_vector_value(nullptr,v) && v==zero);
    assert(resolve_vector_value(" ( 1 / -2 / 0.5 ) ",v) && v==override_value);
}
