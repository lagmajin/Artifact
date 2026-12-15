#include "../../src/Layer/Fluid/SandSmoke2D.hpp"
#include <cassert>
#include <vector>

using Sim=Artifact::Atmosphere::SandSmoke2D;
using M=Sim::Seed;

int main() {
    constexpr int w=51,h=47;
    auto seed=[](int x,int y) {
        if (x==24) return M::Wall;
        if (x>=6 && x<18 && y>=3 && y<13) return M::Sand;
        if (x>33 && x<40 && y==41) return M::Smoke;
        return M::Air;
    };
    Sim a,b;
    a.reset(w,h,seed);
    b.reset(w,h,seed);
    bool dust=false, plume=false;
    for (int t=0;t<160;++t) {
        a.seek(t);
        assert(a.grainCount()==480);
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            const float s=a.smokeAt(x,y), d=a.dustAt(x,y);
            assert(s>=0 && s<=2 && d>=0 && d<=1.6f);
            if (x<=24) assert(s==0);
            if (x>=24) assert(d==0);
            dust|=d>.01f;
            plume|=s>.01f && y<30;
        }
    }
    assert(dust && plume);
    auto image=[](Sim& sim,int scale) {
        std::vector<float> data(sim.width()*sim.height()*scale*scale*4,-1);
        sim.render(scale,data.data(),[](int,int,float* p){std::fill_n(p,4,.5f);});
        for (float c:data) assert(c>=0 && c<=1);
        return data;
    };
    for (int t:{159,0,70,120,189,62,271}) {
        a.seek(t);
        b.reset(w,h,seed);
        b.seek(t);
        for (int scale:{2,4}) assert(image(a,scale)==image(b,scale));
    }
    // Landing next to a one-cell wall must not inject dust through it.
    a.reset(13,24,[](int x,int y){
        if (x==6) return M::Wall;
        return x==5 && y<4 ? M::Sand : M::Air;
    });
    for (int tick=0;tick<100;++tick) {
        a.seek(tick);
        for (int y=0;y<24;++y)
            for (int x=7;x<13;++x) assert(a.dustAt(x,y)==0.f);
    }
    auto column=[](int x,int y){return x>=20 && x<31 && y<22 ? M::Sand : M::Air;};
    a.reset(w,h,column,-1);
    b.reset(w,h,column,110);
    assert(a.moisturePercent()==0 && b.moisturePercent()==100);
    float dryDust=0;
    for(int tick=0;tick<=320;++tick) {
        a.seek(tick); b.seek(tick);
        assert(a.grainCount()==968 && b.grainCount()==968);
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            dryDust+=a.dustAt(x,y);
            assert(b.dustAt(x,y)==0.f);
        }
    }
    // Cohesive grains may take longer to release than dry grains.
    for (int tick=321;tick<=600 && !(a.settled() && b.settled());++tick) {
        a.seek(tick); b.seek(tick);
    }
    assert(dryDust>0 && a.settled() && b.settled());
    assert(a.grainCount()==968 && b.grainCount()==968);
    auto baseWidth=[&](Sim& sim) {
        const auto data=image(sim,2);
        int count=0;
        for(int x=0;x<2*w;++x)
            count+=data[4*((2*h-1)*2*w+x)+3]==1.f;
        return count;
    };
    assert(baseWidth(a)>baseWidth(b));
    // The screen demo exercises the grain edge alpha and dry runout.
    Sim demo;
    demo.reset(100,80,[](int x,int y){
        return x>=38 && x<62 && y>=2 && y<46 ? M::Sand:M::Air;
    });
    // A packed bed must retain full coverage and attenuate incident light.
    Sim bed;
    bed.reset(48,32,[](int,int){return M::Sand;});
    const auto packed=image(bed,8);
    image(bed,5);
    assert(image(bed,8)==packed);
    auto layer=[&](int y0) {
        double sum=0;
        for(int y=y0;y<y0+24;++y) for(int x=80;x<320;++x) {
            const int i=(y*384+x)*4;
            assert(packed[i+3]==1.f);
            sum+=packed[i+1];
        }
        return sum;
    };
    assert(layer(4)>1.07*layer(200));
    auto initial=image(demo,8);
    bool edge=false;
    for(std::size_t i=3;i<initial.size();i+=4)
        edge|=initial[i]>0.f && initial[i]<1.f;
    assert(edge);
    // A rounded edge extends beyond the seed rectangle, but never
    // paints over the solid cell immediately beside it.
    bool spill=false;
    for(int y=16;y<46*8;++y)
        spill|=initial[4*(800*y+38*8-1)+3]>0;
    assert(spill);
    Sim corner;
    corner.reset(3,3,[](int x,int y){
        return x==1 && y==1 ? M::Sand : (x==0 || y==0 ? M::Wall : M::Air);
    });
    for(int scale:{4,5,8,15}){
        const auto pixels=image(corner,scale);
        for(int y=0;y<3*scale;++y) for(int x=0;x<scale;++x)
            assert(pixels[4*(3*scale*y+x)+3]==.5f);
    }
    demo.seek(209);
    assert(demo.grainCount()==4224);
    const auto rendered=image(demo,8);
    demo.seek(0);
    assert(image(demo,8)==initial);
    demo.seek(209);
    assert(image(demo,8)==rendered);
    Sim rough;
    rough.reset(w,h,column,0,0,48,28,100);
    rough.seek(600);
    assert(rough.grainCount()==968 && rough.settled());
    assert(baseWidth(rough)<baseWidth(a));
    Sim plumeReplay;
    plumeReplay.reset(64,96,[](int x,int y){ return x==32 && y==83?M::Smoke:M::Air; });
    plumeReplay.seek(149);
    const auto expected=image(plumeReplay,2);
    plumeReplay.seek(17);
    plumeReplay.seek(149);
    assert(image(plumeReplay,2)==expected);
    auto burner=[](int x,int y) {
        if (x==28) return M::Wall;
        return x>=15 && x<21 && y==41 ? M::Fire : M::Air;
    };
    a.reset(w,h,burner);
    bool lifted=false;
    for (int tick=0;tick<180;++tick) {
        a.seek(tick);
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            const float heat=a.heatAt(x,y);
            assert(heat>=0 && heat<=1.801f);
            if (x>=28) assert(heat==0 && a.smokeAt(x,y)==0);
            if (y<33 && heat>.1f && a.smokeAt(x,y)>.01f) lifted=true;
        }
    }
    assert(lifted);
    for (int tick:{120,55,178,0,250}) {
        a.seek(tick);
        b.reset(w,h,burner);
        b.seek(tick);
        assert(image(a,2)==image(b,2));
    }
    // Cascading fracture. The lower board breaks before the first sand
    // grain could reach it (one half-cell of vertical motion per tick).
    auto boards=[](int x,int y) {
        if ((y>=32 && y<36 && x>=23 && x<105) ||
            (y>=59 && y<62 && x>=12 && x<116)) return M::Wood;
        if ((y>=32 && y<36) || (y>=59 && y<62)) return M::Wall;
        return (x-64)*(x-64)+(y-14)*(y-14)<169 ? M::Sand : M::Air;
    };
    a.reset(128,96,boards,0,65);
    b.reset(128,96,boards);
    bool cascade=false;
    for (int frame=0;frame<210;++frame) {
        a.seek(frame);
        int wood=0;
        for(int y=0;y<96;++y) for(int x=0;x<128;++x) {
            if (boards(x,y)==M::Wall) assert(!a.pieceAt(x,y));
            if (a.pieceAt(x,y)) {
                ++wood;
                if (frame<66 && y>=62) cascade=true;
            }
        }
        assert(wood==640 && a.grainCount()==2068);
    }
    assert(cascade && a.brokenCount()>0);
    b.seek(209);
    assert(b.brokenCount()==0 && b.grainCount()==2068);
    const auto finalImage=image(a,2);
    for(int frame:{80,0,43,209}) {
        a.seek(frame);
        b.reset(128,96,boards,0,65);
        b.seek(frame);
        assert(a.brokenCount()==b.brokenCount());
        assert(image(a,2)==image(b,2));
    }
    assert(image(a,2)==finalImage);
    for (auto m:{M::Air,M::Sand,M::Smoke,M::Wall,M::Fire}) {
        a.reset(1,1,[=](int,int){return m;});
        a.seek(90);
        assert(image(a,4)==image(a,4));
    }
}
