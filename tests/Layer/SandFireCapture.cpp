#include "../../src/Layer/Fluid/SandSmoke2D.hpp"
#include <cassert>
#include <cstdio>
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
    constexpr int w=128,h=80,scale=4;
    Sim dry,damp,flame;
    auto heap=[](int x,int y){
        if(y>=22 && y<25 && (x<53 || x>=75))return M::Wall;
        return x>=49 && x<79 && y>=2 && y<21 ? M::Sand : M::Air;
    };
    dry.reset(w,h,heap);
    damp.reset(w,h,heap,80);
    flame.reset(w,h,[](int x,int y){
        if(y==76 && x>=37 && x<=90)return M::Wall;
        if(y>=73 && y<76 && ((x>=47&&x<=57)||(x>=60&&x<=66)||(x>=70&&x<=77)))
            return M::Fire;
        return M::Air;
    });
    std::vector<float> image(w*h*scale*scale*4);
    std::vector<unsigned char> rgb(w*h*scale*scale*3);
    for(int frame=0;frame<210;++frame) {
        for(auto* scene:{&dry,&damp,&flame}) {
            scene->seek(frame*2);
            if(scene!=&flame)assert(scene->grainCount()==2280);
            scene->render(scale,image.data(),[](int,int,float* p){
                p[0]=.40f;p[1]=.32f;p[2]=.25f;p[3]=1;
            });
            for(int i=0;i<w*h*scale*scale;++i){
                float a=image[i*4+3];
                for(int c=0;c<3;++c){
                    const float v=a*image[4*i+2-c]+(1-a)*(.035f+.027f*c);
                    assert(v>=0 && v<=1);
                    rgb[3*i+c]=std::lround(255*v);
                }
            }
            if(fwrite(rgb.data(),1,rgb.size(),stdout)!=rgb.size())return 1;
        }
    }
}
