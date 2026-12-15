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
    for (auto m:{M::Air,M::Sand,M::Smoke,M::Wall,M::Fire}) {
        a.reset(1,1,[=](int,int){return m;});
        a.seek(90);
        assert(image(a,4)==image(a,4));
    }
}
