#pragma once
#include "Flip2D.hpp"

namespace Artifact::Liquid {

// Compact particle splats reconstruct a continuous surface at display resolution.
// Output follows the layer's straight BGRA float convention.
class LiquidSurface {
    std::vector<float> field_;
    std::vector<float> depth_, spray_;
    static float smooth(float lo,float hi,float v) {
        const float t=std::clamp((v-lo)/(hi-lo),0.f,1.f);
        return t*t*(3-2*t);
    }
public:
    template<class Wall>
    void render(const Flip2D& sim, int scale, float* dst, Wall wall) {
        const int w=sim.width()*scale, h=sim.height()*scale;
        const int stride=w+2;
        field_.assign(std::size_t(stride)*(h+2),0.f);
        depth_.assign(w,0.f);
        spray_.assign(field_.size(),0.f);
        const float radius=1.02f*scale, inv=1.f/(radius*radius);
        for (const auto& p : sim.particles()) {
            const float speed2=(p.u*p.u+p.v*p.v)/(float(sim.height())*sim.height());
            const float aeration=smooth(.42f,2.80f,speed2);
            const float cx=p.x*scale-.5f, cy=p.y*scale-.5f;
            const int x0=std::max(0,int(cx-radius)), x1=std::min(w-1,int(cx+radius));
            const int y0=std::max(0,int(cy-radius)), y1=std::min(h-1,int(cy+radius));
            for (int y=y0;y<=y1;++y) {
                const float dy=y-cy;
                for (int x=x0;x<=x1;++x) {
                    const float dx=x-cx;
                    const float k=std::max(0.f,1.f-(dx*dx+dy*dy)*inv);
                    const int j=(y+1)*stride+x+1;
                    field_[j]+=k*k*k;
                    spray_[j]+=aeration*k*k*k;
                }
            }
        }
        for (int y=0;y<h;++y) {
            for (int x=0;x<w;++x) {
                const float f=field_[(y+1)*stride+x+1];
                if (f<=.20f || sim.isSolid(x/scale,y/scale)) depth_[x]=0;
                else depth_[x]+=smooth(.20f,.84f,f)/scale;
            }
            for (int x=0;x<w;++x) {
                const int i=(y+1)*stride+x+1;
                float* out=dst+4*(y*w+x);
                if (sim.isSolid(x/scale,y/scale)) {
                    wall(x/scale,y/scale,out);
                    continue;
                }
                const float f=field_[i];
                const float coverage=smooth(.20f,.84f,f);
                if (coverage==0) {
                    std::fill_n(out,4,0.f);
                    continue;
                }
                const float depth=.4f*depth_[x]+.2f*(depth_[std::max(0,x-1)]+
                    depth_[std::min(w-1,x+1)])+.1f*(depth_[std::max(0,x-3)]+depth_[std::min(w-1,x+3)]);
                const float trans=1.f/(1.f+.054f*depth);
                const float gx=field_[i+1]-field_[i-1];
                const float gy=field_[i+stride]-field_[i-stride];
                const float strength=1.f-smooth(.80f,2.32f,f);
                const float invLen=1.f/std::sqrt(.02f+gx*gx+gy*gy);
                const float light=std::max(0.f,(.38f*gx+.92f*gy)*invLen);
                const float edge=strength*(.16f+.84f*light);
                const float glint=.52f*edge*edge;
                out[0]=std::min(1.f,.38f+.45f*trans+.24f*edge);
                out[1]=std::min(1.f,.14f+.50f*trans+.38f*edge);
                out[2]=std::min(1.f,.018f+.038f*trans+.32f*edge+glint);
                // A velocity-weighted tint for sparse spray, not a separate foam solver.
                const float foam=.84f*strength*std::min(1.f,spray_[i]/f);
                out[0]+=foam*(1.f-out[0]);
                out[1]+=foam*(.98f-out[1]);
                out[2]+=foam*(.84f-out[2]);
                out[3]=coverage*std::min(.98f,.57f+.32f*(1-trans)+.40f*edge+.32f*foam);
            }
        }
    }
};
} // namespace Artifact::Liquid
