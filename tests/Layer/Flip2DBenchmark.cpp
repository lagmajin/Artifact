// g++ -O3 -std=c++20 -Isrc/Layer/Fluid tests/Layer/Flip2DBenchmark.cpp -o flip-bench
// Change the include directory to measure another checkout with the same scenes.
#include <LiquidSurface.hpp>
#include <chrono>
#include <cstdio>

using namespace Artifact::Liquid;

int main() {
    using Clock=std::chrono::steady_clock;
    constexpr const char* names[]={"dam","pool","drop"};
    for (int scene=0;scene<3;++scene) {
        Flip2D solver;
        solver.reset(128,80,[=](int x,int y){
            if (scene==0) return (x<36 && y>=31) || y>=72;
            if (scene==1) return y>=52;
            return (x-64)*(x-64)+(y-18)*(y-18)<14*14;
        },[=](int x,int y){return scene==0 && x>=65 && x<72 && y>=62;});
        LiquidSurface surface;
        std::vector<float> out(512*320*4);
        double sim=0, render=0;
        for (int tick=0;tick<240;++tick) {
            const auto start=Clock::now();
            solver.step(1.f/120);
            const auto mid=Clock::now();
            if (tick%4==0)
                surface.render(solver,4,out.data(),[](int,int,float* p){std::fill_n(p,4,1.f);});
            const auto end=Clock::now();
            sim+=std::chrono::duration<double,std::milli>(mid-start).count();
            render+=std::chrono::duration<double,std::milli>(end-mid).count();
        }
        std::printf("%s  %.3f ms/tick  %.3f ms/render  %.3f ms/frame at 30 fps\n",
                    names[scene],sim/240,render/60,(sim+render)/60);
    }
}
