// SPDX-License-Identifier: MIT
#include "../third_party/lle/runtime/native/gx/raster_viewport.hpp"
#include <cstdio>
#include <cmath>

static_assert(gcnllr::normalized_viewport_depth(0.f) == 0.f);
static_assert(gcnllr::normalized_viewport_depth(16777215.f) == 1.f);
static_assert(gcnllr::normalized_viewport_depth(16777216.f) == 1.f);

int main() {
    float viewport[6]={296,-224,16777215,638,566,16777215};
    const unsigned tl=(342u<<12)|342u,br=(933u<<12)|791u;
    const auto upper=gcnllr::raster_origin(viewport,tl,br,171u|(171u<<10));
    const auto lower=gcnllr::raster_origin(viewport,tl,br,171u|(283u<<10));
    if (upper.x!=342 || upper.y!=342 || lower.x!=342 || lower.y!=566) return 1;
    float projection[4][4]={{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}};
    gcnllr::remap_raster_viewport(projection,viewport,lower,640,480);
    // Center of the source viewport is at the top of the lower EFB band;
    // its bottom edge is 224 pixels down. WebGPU's viewport remains legal.
    const float center_y=(1-projection[1][3])*240;
    const float bottom_y=(1-(-projection[1][1]+projection[1][3]))*240;
    if (std::abs(center_y)>0.001f || std::abs(bottom_y-224)>0.001f) return 2;
    if (viewport[3]-342-viewport[0]!=0 || viewport[4]-342+viewport[1]!=0) return 3;
    return 0;
}
