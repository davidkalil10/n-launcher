// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
namespace nx2link {
// Never expose pixels or advance the ring until the display releases the image.
// In particular, a timeout must leave the same image pending on the next call.
template<class Frame, class Wait>
uint32_t acquire_cpu_frame(Frame& fb, void*& image, Wait wait) {
    image=nullptr;
    if(!fb.has_init || !fb.buf || !fb.win || !fb.num_fbs) return 0x1759u;
    const auto slot=(fb.win->cur_slot+1)%static_cast<int32_t>(fb.num_fbs);
    const uint32_t rc=wait(static_cast<uint32_t>(slot));
    if(rc) return rc;
    fb.win->cur_slot=slot;image=static_cast<uint8_t*>(fb.buf)+static_cast<size_t>(slot)*fb.fb_size;
    return 0;
}
// Writes RGBA8 rows into a display image. Four pixels are 16 bytes together in it, at offset(x,y), which is a part for the
// column plus a part for the row: asking for each once, instead of for every four pixels, is what makes a 4K frame cheap.
template<class Offset>
void copy_frame(void* image, const uint32_t* pixels, uint32_t width, uint32_t height, Offset offset) {
    std::vector<uint32_t> columns;
    for(uint32_t x=0;x<width;x+=4)columns.push_back(offset(x,0u));
    const uint32_t whole=width/4;
    for(uint32_t y=0;y<height;++y){
        auto* out=static_cast<uint8_t*>(image)+offset(0u,y);
        const uint32_t* in=pixels+static_cast<size_t>(y)*width;
        for(uint32_t i=0;i<whole;++i)std::memcpy(out+columns[i],in+i*4,16);
        if(width%4)std::memcpy(out+columns[whole],in+whole*4,(width%4)*4);
    }
}
}
