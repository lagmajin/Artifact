#include "../../src/Layer/Fluid/LiquidSurface.hpp"
#include <cassert>
#include <cmath>
#include <vector>

using namespace Artifact::Liquid;

int main() {
    auto water=[](int x,int y){return x<10 && y>=4;};
    auto wall=[](int x,int){return x==23;};
    Playback playback;
    playback.reset(40,26,water,wall);
    const auto& sim=playback.solver();
    const auto n=sim.particles().size();
    assert(n==4*10*22);
    auto check=[&](){
        assert(sim.particles().size()==n);
        for (const auto& p:sim.particles()) {
            assert(std::isfinite(p.x+p.y+p.u+p.v));
            assert(p.x>=0 && p.x<23 && p.y>=0 && p.y<26);
        }
    };
    for (int tick=0;tick<=640;tick+=4) {
        playback.seek(tick);
        check();
    }
    const auto reference=sim.particles();
    for (int tick:{640,603,255,60,0,640}) {
        playback.seek(tick);
        check();
    }
    // Compare against a fresh simulation, not only a restored snapshot.
    Playback fresh;
    fresh.reset(40,26,water,wall);
    fresh.seek(640);
    for (std::size_t i=0;i<n;++i) {
        const auto& p=reference[i];
        for (const auto* q:{&sim.particles()[i], &fresh.solver().particles()[i]})
            assert(p.x==q->x && p.y==q->y && p.u==q->u && p.v==q->v);
    }
    LiquidSurface surface;
    for (int scale:{2,3,4}) {
        std::vector<float> image(40*26*scale*scale*4,-1.f);
        surface.render(sim,scale,image.data(),[](int,int,float* dst){
            std::fill_n(dst,4,1.f);
        });
        for (float v:image) assert(v>=0 && v<=1);
        assert(image[4*23*scale+3]==1.f);
        assert(image[4*35*scale+3]==0.f);
    }
    // An isolated free-falling cell has zero divergence and should exit early.
    Flip2D drop;
    drop.reset(9,12,[](int x,int y){return x==4 && y==6;},
               [](int x,int y){return x==1 && y==1;});
    drop.step(1.f/120);
    assert(drop.lastPressureSweeps()==8);
    drop.step(1.f/120,3);
    assert(drop.lastPressureSweeps()==3);
    std::vector<float> pixels(9*12*16*4,-1.f);
    surface.render(drop,4,pixels.data(),[](int,int,float* dst){
        std::fill_n(dst,4,.75f);
    });
    assert(pixels[4*(36*4+4)]==.75f);
    for (float v:pixels) assert(v>=0.f && v<=1.f);
    auto saved=pixels;
    surface.render(drop,4,pixels.data(),[](int,int,float* dst){
        std::fill_n(dst,4,.75f);
    });
    assert(pixels==saved);

    playback.reset(1,1,[](int,int){return false;},wall);
    playback.seek(100);
    assert(sim.particles().empty());
}
