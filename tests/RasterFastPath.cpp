#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/render/Canvas.hpp"
#include <cassert>
#include <iostream>
using namespace jsonui;
int main() {
    image texture{3, 2, {255,0,0,255, 0,255,0,128, 1,2,3,0,
                         0,0,255,255, 4,5,6,1, 40,80,120,255}};
    for (const auto source : {rect{0,0,3,2}, rect{3,0,-3,2}, rect{0,2,3,-2}}) {
        for (float scale : {1.f, 1.5f, 2.f}) {
            image actual{20,20,std::vector<std::uint8_t>(20*20*4, 64)};
            image expected = actual;
            raster::canvas c{actual, scale, {0,0,20,20}};
            const rect dest{2,3,11,7};
            const raster::irect clip{4,5,18,16};
            c.textured(dest, source, texture, clip, {1,1,1,1}, false, false);
            const auto box = c.snap(dest);
            const auto area = raster::intersect(box, clip);
            for (int y = area.y0; y < area.y1; ++y) {
                const float v = source.y + (static_cast<float>(y-box.y0)+.5f)/(box.y1-box.y0)*source.height;
                for (int x = area.x0; x < area.x1; ++x) {
                    const float u = source.x + (static_cast<float>(x-box.x0)+.5f)/(box.x1-box.x0)*source.width;
                    const auto* src = texture.pixel(std::clamp(static_cast<int>(std::floor(u)),0,2), std::clamp(static_cast<int>(std::floor(v)),0,1));
                    auto* dst = expected.rgba.data() + (y*20+x)*4;
                    raster::blend(dst,src[0]/255.f,src[1]/255.f,src[2]/255.f,src[3]/255.f);
                }
            }
            assert(actual.rgba == expected.rgba);
        }
    }
    std::cout << "9 point-sampled raster comparisons passed (opaque, transparent, alpha, flipped, clipped, scaled)\n";
}
