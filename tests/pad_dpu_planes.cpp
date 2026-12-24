// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "PadDpuPlanes.h"
#include <cassert>
#include <cstdio>
#include <climits>
#include <initializer_list>

using namespace pad_dpu;
int main() {
    {
        bool a[4]={true,true,false,false}, b[4]={true,true,false,false};
        Geometry ga[4]={{0,0,1024,724,64,90,2872,2030},{0,0,128,128,1490,1050,128,128}};
        Geometry gb[4]={ga[0],ga[1]};
        unsigned sa[4]={4096,512},sb[4]={4096,512};
        Video va[4]{},vb[4]{};
        Ubwc ua[4]={{true,12288,4096,64,3026944}},ub[4]={ua[0]};
        FetchLayout old{a,sa,ga,ua,va},next{b,sb,gb,ub,vb};
        assert(old.matches(next));
        gb[1].dx++;
        assert(!old.matches(next));
        gb[1]=ga[1];
        gb[0].sx=1;
        assert(!old.matches(next));
        gb[0]=ga[0];
        sb[0]+=256;
        assert(!old.matches(next));
        sb[0]=sa[0];
        ub[0].flagPitch+=64;
        assert(!old.matches(next));
        ub[0]=ua[0];
        ub[0].pixelOffset+=4096;
        assert(old.matches(next));
        ub[0]={};
        assert(!old.matches(next));
        ua[0]={};
        vb[0]={0,2073600,1920,1920,3110400,709,false,false};
        assert(!old.matches(next));
        va[0]=vb[0];
        vb[0].uvBase+=4096;
        assert(old.matches(next));
        vb[0].full=true;
        assert(!old.matches(next));
        vb[0]=va[0];vb[0].matrix=601;
        assert(!old.matches(next));
        vb[0]=va[0];vb[0].ten=true;
        assert(!old.matches(next));
        vb[0]=va[0];b[1]=false;
        assert(!old.matches(next));
    }
    bool enabled[4] = {true,true,true,true};
    Geometry g[4]{};
    Video video[4]{};
    Route r{};
    for (unsigned i=0; i<4; ++i) g[i] = {0,0,750,2120,i*750,0,750,2120};
    assert(route(enabled,g,video,r) && r.activeMask == 15 && !r.usesDma);
    for (unsigned i=0; i<4; ++i) assert(r.pipe[i].vig == int(i));
    g[0] = {0,0,3000,2120,0,0,3000,2120};
    assert(route(enabled,g,video,r) && r.usesDma);
    for (unsigned i=1; i<4; ++i) assert(r.pipe[i].dma == int(i));
    g[2].dx = 1499;
    assert(!route(enabled,g,video,r));
    g[2].dx = 1500;
    g[2].sw = 400;
    assert(route(enabled,g,video,r) && r.pipe[2].vig==2 && r.pipe[2].dma==0 && r.pipe[2].vigStage==6);
    g[0].sw = 2000;
    assert(!route(enabled,g,video,r));
    g[0].sw = 3000;
    enabled[2] = enabled[3] = false;
    g[1] = {0,0,128,128,1490,1056,128,128};
    assert(route(enabled,g,video,r) && r.pipe[1].dma == 1 && r.pipe[2].dma==1 && r.pipe[3].dma==-1);
    g[1].sx = UINT_MAX; assert(!route(enabled,g,video,r));
    g[1].sx = 0; g[1].sw = 513; assert(!route(enabled,g,video,r));
    g[1].sw = 128;
    for (unsigned f : {0x34323076u,0x34323066u,0x78343230u,0x78663230u}) {
        uint64_t b = f>>24 == 'x' ? 2 : 1;
        g[0] = {0,0,1920,1080,0,0,3000,2120};
        const uint64_t y=1920*1080*b, n=y+y/2;
        Plane planes[2] = {{0,1920*b,1920,1080,b,y},{y,1920*b,960,540,b*2,y/2}};
        for (unsigned mat : {601u,709u,2020u}) {
            assert(validateVideo(f,g[0],planes,n,mat,video[0]));
            assert(video[0].ten == (b==2));
            assert(video[0].full == (f==0x34323066u || f==0x78663230u));
            assert(route(enabled,g,video,r));
            enabled[0]=false; enabled[2]=true;
            g[2]=g[0]; video[2]=video[0];
            assert(route(enabled,g,video,r) && r.activeMask==6 && r.usesDma);
            for(unsigned i=0;i<4;++i) {
                assert(r.pipe[i].vig==2 && r.pipe[i].vigStage==5);
                assert(r.pipe[i].dma==((i==1||i==2) ? 1 : -1));
            }
            enabled[0]=true;
            assert(!route(enabled,g,video,r));
            enabled[2]=false; video[2]={};
            const auto *m = csc(video[0]);
            assert(m[0]==m[3] && m[0]==m[6] && m[1]==0 && m[8]==0);
            assert(!validateVideo(f,g[0],planes,n-1,mat,video[0]));
            planes[1].offset -= 64;
            assert(!validateVideo(f,g[0],planes,n,mat,video[0]));
            planes[1].offset = y;
            g[0].sx = 1;
            assert(!validateVideo(f,g[0],planes,n,mat,video[0]));
            g[0].sx = 0;
            g[0].sy = UINT_MAX-1;
            assert(!validateVideo(f,g[0],planes,n,mat,video[0]));
            g[0].sy = 0;
        }
    }
    {
        // Crops and descriptions as movies in a page have them.
        const uint32_t f=0x34323076u;
        const auto fit=[&](Geometry g,Plane a,Plane b,uint64_t n,bool good,Geometry want) {
            Plane p[2]={a,b}; Video v{};
            assert(!validateVideo(f,g,p,n,709,v));
            fitVideo(f,g,p,n);
            assert(validateVideo(f,g,p,n,709,v)==good);
            if(good) { assert(g==want); assert(uint64_t(g.sx)+g.sw<=p[0].width && uint64_t(g.sy)+g.sh<=p[0].height); }
        };
        const Plane y{0,1920,1920,1080,1,1920*1080}, c{1920*1080,1920,960,540,2,1920*540};
        const uint64_t n=1920*1080*3/2;
        fit({3,5,801,451,0,0,801,451},y,c,n,true,{2,4,802,452,0,0,801,451});
        fit({0,0,1919,1079,0,0,1919,1079},y,c,n,true,{0,0,1920,1080,0,0,1919,1079});
        fit({1918,1078,1,1,0,0,2,2},y,c,n,true,{1918,1078,2,2,0,0,2,2});
        fit({0,0,1920,1080,0,0,1920,1080},{0,1920,1920,1080,0,0},{1920*1080,1920,960,540,0,0},n,true,{0,0,1920,1080,0,0,1920,1080});
        // 853x479: the odd last column and line have no chroma pair when the producer rounded down.
        const Plane oy{0,896,853,479,1,896*480}, oc{896*480,896,426,239,2,896*240};
        fit({0,0,853,479,0,0,853,479},oy,oc,896*720,true,{0,0,852,478,0,0,853,479});
        // The surface Safari showed on the tablet on 2026-12-24, whole, scrolled and cut at the side.
        const Plane sy{59712,832,640,360,1,419392}, sc{449600,832,320,180,2,209728};
        fit({0,0,640,360,112,606,1724,970},sy,sc,638976,true,{0,0,640,360,112,606,1724,970});
        fit({0,202,640,158,112,270,1724,424},sy,sc,638976,true,{0,202,640,158,112,270,1724,424});
        fit({76,0,564,360,0,606,1520,970},sy,sc,638976,true,{76,0,564,360,0,606,1520,970});
        fit({0,0,640,360,0,0,640,360},sy,sc,449600+179*832+639,false,{});   // the last chroma line is cut
        fit({0,0,640,360,0,0,640,360},sy,{59712+359*832+576,832,320,180,2,209728},638976,false,{});   // chroma inside the last luma line
        // Still refused: outside the planes, and memory that is not there.
        fit({0,0,1930,1080,0,0,1930,1080},y,c,n,false,{});
        fit({0,2000,100,100,0,0,100,100},y,c,n,false,{});
        fit({UINT_MAX-1,0,4,4,0,0,4,4},y,c,n,false,{});
        fit({0,0,1920,1080,0,0,1920,1080},{0,1920,1920,1080,0,0},{1920*1080,1920,960,540,0,0},n-64,false,{});
    }
    puts("OPD2404 slice routing and NV12/P010 bounds OK");
}
