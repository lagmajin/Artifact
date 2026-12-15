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
    Sim a,b;
    auto material=[](int x,int y){
        if ((y>=32 && y<36 && x>=23 && x<105) ||
            (y>=59 && y<62 && x>=12 && x<116)) return M::Wood;
        if ((y>=32 && y<36 && (x<23 || x>=105)) ||
            (y>=59 && y<62 && (x<12 || x>=116))) return M::Wall;
        if ((x-64)*(x-64)+(y-14)*(y-14)<13*13) return M::Sand;
        return M::Air;
    };
    a.reset(w,h,material,0,0);
    b.reset(w,h,material,0,65);
    const auto count=b.grainCount();
    std::vector<float> image(w*h*scale*scale*4);
    std::vector<unsigned char> rgb(w*h*scale*scale*3);
    for(int frame=0;frame<210;++frame) {
        for(auto* scene:{&a,&b}) {
            scene->seek(frame);
            assert(scene->grainCount()==count);
            scene->render(scale,image.data(),[&](int x,int y,float* p){
                const bool wood=material(x,y)==M::Wood;
                p[0]=wood?.16f:.46f;p[1]=.38f;p[2]=wood?.66f:.31f;p[3]=1;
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
        if (frame%30==0) std::fprintf(stderr,"%d %zu %zu\n",frame,count,b.brokenCount());
    }
}
