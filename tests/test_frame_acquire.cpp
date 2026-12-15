// SPDX-License-Identifier: MIT
#include "nx2link/frame_acquire.hpp"
#include <cassert>
#include <iostream>
struct Window{int32_t cur_slot=-1;};
struct Frame{bool has_init=true;void* buf;Window* win;uint32_t num_fbs=2;uint64_t fb_size=4;};
// The display image's layout, as libounce's cpuwinPixelOffset has it: blocks of 16 GOBs, 64 bytes by 8 rows each.
uint32_t layout(uint32_t width,uint32_t x,uint32_t y){
    const uint32_t xb=x*4,row=((width*4+63)&~63u)/64,block=y/128*row+xb/64,gx=xb%64,gy=y%8;
    return block*8192+y%128/8*512+gx/32*256+gy/4*128+gx%32/16*64+gy%4*16+gx%16;
}
int main(){
    char images[8];Window window;Frame fb{true,images,&window};void* pixels=images;int calls=0;
    const auto timeout=[&](uint32_t slot){++calls;assert(slot==0);return 0xea01u;};
    for(int i=0;i<3;i++){assert(nx2link::acquire_cpu_frame(fb,pixels,timeout)==0xea01u);assert(window.cur_slot==-1&&pixels==nullptr);}
    assert(calls==3);
    assert(nx2link::acquire_cpu_frame(fb,pixels,[](uint32_t slot){assert(slot==0);return 0u;})==0);
    assert(window.cur_slot==0&&pixels==images);
    assert(nx2link::acquire_cpu_frame(fb,pixels,[](uint32_t slot){assert(slot==1);return 0x1234u;})==0x1234u);
    assert(window.cur_slot==0&&pixels==nullptr);
    assert(nx2link::acquire_cpu_frame(fb,pixels,[](uint32_t slot){assert(slot==1);return 0u;})==0);
    assert(window.cur_slot==1&&pixels==images+4);
    assert(nx2link::acquire_cpu_frame(fb,pixels,[](uint32_t slot){assert(slot==0);return 0u;})==0);
    fb.num_fbs=0;calls=0;
    assert(nx2link::acquire_cpu_frame(fb,pixels,[&](uint32_t){++calls;return 0u;})==0x1759u);
    assert(calls==0&&pixels==nullptr);
    const uint32_t sizes[][2]={{1280,720},{1920,1080},{2560,1440},{3840,2160},{1366,768}};
    for(const auto& size:sizes){
        const uint32_t w=size[0],h=size[1];
        std::vector<uint32_t> source(size_t(w)*h),image(size_t((w*4+63)&~63u)*((h+127)&~127u)/4);
        for(size_t i=0;i<source.size();++i)source[i]=uint32_t(i+1);
        nx2link::copy_frame(image.data(),source.data(),w,h,[&](uint32_t x,uint32_t y){return layout(w,x,y);});
        for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)assert(image[layout(w,x,y)/4]==source[size_t(y)*w+x]);
    }
    std::cout<<"PASS: timeout retains pending slot, successful retry, fatal error propagation, ring wrap, invalid framebuffer and every pixel of 720p to 4K frames\n";
}
