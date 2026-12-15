#include "../../src/Layer/Fluid/BreakableGrid.hpp"
#include <cassert>
#include <cstdio>
#include <cmath>

using Grid=Artifact::Atmosphere::BreakableGrid;
constexpr int pitch=82, rows=52;
constexpr int at(int x,int y) { return x+pitch*y; }
static auto run(int friction,int bounce) {
    Grid grid;
    Grid::Frame f;
    grid.reset(f,pitch,rows*pitch,[](int i){return i==at(40,6);});
    grid.setContact(friction,bounce);
    grid.impact(f,at(40,6),80,65);
    float rebound=0, slide=0;
    bool hit=false;
    for (int k=0;k<100;++k) {
        grid.step(f,65,[](int){return false;},[](int,int){});
        const auto& p=f.pieces[1];
        if (!hit && p.y>48.f && p.vy<=.001f) {
            hit=true;
            slide=std::abs(p.vx);
        }
        if (hit) rebound=std::max(rebound,50.f-p.y);
        assert(std::count(f.owner.begin(),f.owner.end(),1)==1);
    }
    assert(hit);
    std::printf("friction %d bounce %d: slide %.4f rise %.2f\n",friction,bounce,slide,rebound);
    struct Result {float slide,rise;};
    return Result{slide,rebound};
}
int main(){
    auto smooth=run(0,0), rough=run(90,0), elastic=run(0,85);
    assert(rough.slide<smooth.slide);
    assert(elastic.rise>smooth.rise+3.f);
    Grid grid;
    Grid::Frame f;
    grid.reset(f,pitch,pitch*rows,[](int i){
        return i>=at(32,5) && i<=at(45,5);
    });
    for(int x=32;x<=45;++x) grid.impact(f,at(x,5),80,65);
    float angle=0;
    for(int tick=0;tick<160;++tick) {
        grid.step(f,65,[](int i){return i%pitch==24;},[](int,int){});
        int count=0;
        for(int i=0;i<pitch*rows;++i) if(f.at(i)){
            assert(i%pitch!=24 && i%pitch>0 && i%pitch<pitch-1 && i/pitch>0 && i/pitch<rows-1);
            ++count;
        }
        assert(count==14);
        for(const auto& p:f.pieces){
            assert(std::isfinite(p.omega+p.angle+p.x+p.y));
            angle=std::max(angle,std::abs(p.angle));
        }
    }
    assert(angle>.3f);
}
