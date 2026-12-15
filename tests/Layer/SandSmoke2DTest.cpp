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
    for (auto m:{M::Air,M::Sand,M::Smoke,M::Wall}) {
        a.reset(1,1,[=](int,int){return m;});
        a.seek(90);
        assert(image(a,4)==image(a,4));
    }
}
