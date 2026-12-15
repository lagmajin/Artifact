// Emit vertically stacked RGB24 frames to stdout. See Flip2D.md.
#include "../../src/Layer/Fluid/LiquidSurface.hpp"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <cstdio>
#include <cassert>
using namespace Artifact::Liquid;

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    constexpr int w=128,h=80,s=4;
    Playback a,b;
    a.reset(w,h,[](int x,int y){return (x<36 && y>=31) || y>=72;},
        [](int x,int y){return x>=65 && x<72 && y>=62;});
    b.reset(w,h,[](int x,int y){return (x-64)*(x-64)+(y-18)*(y-18)<14*14 || y>=58;},
        [](int,int){return false;});
    LiquidSurface surface;
    std::vector<float> rgba(w*h*s*s*4);
    std::vector<unsigned char> rgb(w*h*s*s*3);
    const auto na=a.solver().particles().size(),nb=b.solver().particles().size();
    fprintf(stderr,"particles: %zu %zu\n",na,nb);
    for (int frame=0;frame<240;frame++) {
        for (auto* scene:{&a,&b}) {
            scene->seek(frame*3);
            const auto& sim=scene->solver();
            assert(sim.particles().size()==(scene==&a?na:nb));
            for (auto p:sim.particles())
                assert(std::isfinite(p.x+p.y+p.u+p.v) && !sim.isSolid(int(p.x),int(p.y)));
            surface.render(sim,s,rgba.data(),[](int,int,float* out){
                out[0]=out[1]=out[2]=.5f; out[3]=1;
            });
            for (int j=0;j<w*h*s*s;j++){
                float alpha=rgba[4*j+3];
                for(int c=0;c<3;c++) {
                    float v=alpha*rgba[4*j+2-c]+(1-alpha)*(.04f+.039f*c);
                    assert(v>=0 && v<=1);
                    rgb[3*j+c]=std::lround(255*v);
                }
            }
            if (fwrite(rgb.data(),1,rgb.size(),stdout)!=rgb.size()) return 1;
        }
    }
}