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
    Sim scene, plume;
    scene.reset(64,h,[](int x,int y){
        return x>=22 && x<42 && y<32?M::Sand:M::Air;
    },0,0,48,28,78);
    plume.reset(64,h,[](int x,int y){
        return x>=28 && x<=36 && y>=83 && y<86 ? M::Smoke:M::Air;
    });
    const auto count=scene.grainCount();
    std::vector<float> image(w*h*scale*scale*4);
    std::vector<unsigned char> rgb(w*h*scale*scale*3);
    for(int frame=0;frame<210;++frame){
        scene.seek(frame);
        assert(scene.grainCount()==count);
        plume.seek(frame);
        auto wall=[](int,int,float*){assert(false);};
        const int half=w*h*scale*scale/2;
        scene.render(scale,image.data(),wall);
        plume.render(scale,image.data()+4*half,wall);
        for(int i=0;i<w*h*scale*scale;++i){
            const int j=(i%(w*scale)>=256?half:0)+(i/(w*scale))*256+i%256;
            const float a=image[4*j+3];
            for(int c=0;c<3;++c){
                const float v=a*image[4*j+2-c]+(1-a)*(.041f+.039f*c);
                assert(v>=0 && v<=1);
                rgb[3*i+c]=std::lround(255*v);
            }
        }
        if(fwrite(rgb.data(),1,rgb.size(),stdout)!=rgb.size())return 1;
    }
}
