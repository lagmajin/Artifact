#include "../../src/Layer/Fluid/SandSmoke2D.hpp"
#include <chrono>
#include <cstdio>
#include <cassert>
using Sim=Artifact::Atmosphere::SandSmoke2D;
using M=Sim::Seed;
int main(){
    Sim s;
    for(int trial=0;trial<7;trial++){
        s.reset(512,384,[](int x,int y){
            return (y>340 || (y<16 && x>235 && x<272))?M::Sand:M::Air;
        });
        const auto count=s.grainCount();
        auto start=std::chrono::steady_clock::now();
        s.seek(400);
        auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        assert(s.grainCount()==count);
        std::printf("%.3f ms, %zu grains\n",ms,s.grainCount());
    }
}
