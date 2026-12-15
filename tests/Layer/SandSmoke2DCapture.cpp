#include "../../src/Layer/Fluid/SandSmoke2D.hpp"
#include <cstdio>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <cassert>
using Sim=Artifact::Atmosphere::SandSmoke2D;
using M=Sim::Seed;
int main(){
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    constexpr int w=128,h=80,scale=4;
    Sim sand,smoke;
    sand.reset(w,h,[](int x,int y){
        if ((y>=24 && y<26 && (x<56 || x>=72)) ||
            (y>=47 && y<49 && x>=53 && x<75)) return M::Wall;
        if (x>=33 && x<95 && y>=4 && y<23) return M::Sand;
        return M::Air;
    });
    smoke.reset(w,h,[](int x,int y){
        if (x>=59 && x<=68 && y>=73 && y<76) return M::Smoke;
        if (x>=57 && x<71 && y>=39 && y<=41) return M::Wall;
        return M::Air;
    });
    std::vector<float> image(w*h*scale*scale*4);
    std::vector<unsigned char> rgb(w*h*scale*scale*3);
    for(int frame=0;frame<240;++frame) {
        for(auto* scene:{&sand,&smoke}) {
            scene->seek(frame*2);
            assert(sand.grainCount()==4712);
            scene->render(scale,image.data(),[](int,int,float* p){
                p[0]=.46f;p[1]=.38f;p[2]=.31f;p[3]=1;
            });
            for(int i=0;i<w*h*scale*scale;++i){
                float a=image[i*4+3];
                for(int c=0;c<3;++c){
                    const float v=a*image[4*i+2-c]+(1-a)*(.041f+.039f*c);
                    assert(v>=0 && v<=1);
                    rgb[3*i+c]=std::lround(255*v);
                }
            }
            if(fwrite(rgb.data(),1,rgb.size(),stdout)!=rgb.size()) return 1;
        }
    }
}
