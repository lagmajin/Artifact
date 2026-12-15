#include "../../src/Layer/Fluid/SandSmoke2D.hpp"
#include <cstdio>
#include <cassert>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using Sim=Artifact::Atmosphere::SandSmoke2D;
using M=Sim::Seed;
int main(){
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    constexpr int w=128,h=96,scale=4;
    Sim scene;
    scene.reset(w,h,[](int x,int y){
        if ((x-38)*(x-38)+(y-19)*(y-19)<18*18) return M::Sand;
        if (x>=87 && x<=95 && y>=88 && y<91) return M::Smoke;
        if (x>=88 && x<103 && y==63) return M::Wall;
        return M::Air;
    });
    const auto count=scene.grainCount();
    std::vector<float> image(w*h*scale*scale*4);
    std::vector<unsigned char> rgb(w*h*scale*scale*3);
    for(int frame=0;frame<210;++frame){
        scene.seek(frame);
        assert(scene.grainCount()==count);
        scene.render(scale,image.data(),[](int,int,float* p){
            p[0]=.46f;p[1]=.38f;p[2]=.31f;p[3]=1;
        });
        for(int i=0;i<w*h*scale*scale;++i){
            const float a=image[4*i+3];
            for(int c=0;c<3;++c){
                const float v=a*image[4*i+2-c]+(1-a)*(.041f+.039f*c);
                assert(v>=0 && v<=1);
                rgb[3*i+c]=std::lround(255*v);
            }
        }
        if(fwrite(rgb.data(),1,rgb.size(),stdout)!=rgb.size())return 1;
    }
}
