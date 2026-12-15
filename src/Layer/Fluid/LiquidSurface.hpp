#pragma once
#include "Flip2D.hpp"

namespace Artifact::Liquid {

// Compact particle splats reconstruct a continuous surface at display resolution.
// Output follows the layer's straight BGRA float convention.
class LiquidSurface {
    std::vector<float> field_;
    std::vector<float> depth_, spray_;
    struct Light { float left, center, right; };
    std::vector<Light> incoming_, outgoing_;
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
        incoming_.assign(w+2,Light{});
        outgoing_.assign(w+2,Light{});
        spray_.assign(field_.size(),0.f);
        const float radius=1.02f*scale, inv=1.f/(radius*radius);
        int firstRow=h, lastRow=-1;
        for (const auto& p : sim.particles()) {
            const float speed2=(p.u*p.u+p.v*p.v)/(float(sim.height())*sim.height());
            const float aeration=smooth(.42f,2.80f,speed2);
            const float cx=p.x*scale-.5f, cy=p.y*scale-.5f;
            const int x0=std::max(0,int(cx-radius)), x1=std::min(w-1,int(cx+radius));
            const int y0=std::max(0,int(cy-radius)), y1=std::min(h-1,int(cy+radius));
            firstRow=std::min(firstRow,y0);
            lastRow=std::max(lastRow,y1);
            // Avoid touching the spray plane for slow bulk particles.
            const auto splat=[&]<bool spray>() {
                for (int y=y0;y<=y1;++y) {
                    const float dy=y-cy;
                    const float row=1.f-dy*dy*inv;
                    const int offset=(y+1)*stride+1;
                    for (int x=x0;x<=x1;++x) {
                        const float dx=x-cx;
                        const float k=std::max(0.f,row-dx*dx*inv);
                        const float weight=k*k*k;
                        field_[offset+x]+=weight;
                        if constexpr (spray) spray_[offset+x]+=aeration*weight;
                    }
                }
            };
            if (aeration>0) splat.template operator()<true>();
            else splat.template operator()<false>();
        }
        for (int y=0;y<h;++y) {
            const int cy=y/scale;
            if (y<firstRow || y>lastRow) {
                float* row=dst+4*y*w;
                std::fill_n(row,4*w,0.f);
                for (int cx=0;cx<sim.width();++cx) {
                    if (sim.isSolid(cx,cy))
                        for (int x=cx*scale;x<(cx+1)*scale;++x)
                            wall(cx,cy,row+4*x);
                }
                continue;
            }
            int start=w, end=0;
            for (int cx=0;cx<sim.width();++cx) {
                const bool solid=sim.isSolid(cx,cy);
                for (int x=cx*scale;x<(cx+1)*scale;++x) {
                    const float f=field_[(y+1)*stride+x+1];
                    const float coverage=solid ? 0.f : smooth(.20f,.84f,f);
                    float* out=dst+4*(y*w+x);
                    if (coverage>0) {
                        start=std::min(start,x);
                        end=x+1;
                        depth_[x]+=coverage/scale;
                        out[3]=coverage;
                    } else {
                        depth_[x]=0;
                        if (solid) wall(cx,cy,out);
                        else std::fill_n(out,4,0.f);
                    }
                }
            }
            incoming_[0]=incoming_[1];
            incoming_[w+1]=incoming_[w];
            std::fill_n(outgoing_.data()+1,start,Light{});
            std::fill(outgoing_.begin()+end+1,outgoing_.end(),Light{});
            for (int x=start;x<end;++x) {
                auto& beam=outgoing_[x+1];
                if (depth_[x]==0.f) { beam={}; continue; }
                const int i=(y+1)*stride+x+1;
                float* out=dst+4*(y*w+x);
                const float f=field_[i], coverage=out[3];
                const float depth=.4f*depth_[x]+.2f*(depth_[std::max(0,x-1)]+
                    depth_[std::min(w-1,x+1)])+.1f*(depth_[std::max(0,x-3)]+depth_[std::min(w-1,x+3)]);
                // Approximate exponential attenuation by repeated squaring.
                // Red is attenuated more rapidly than green and blue.
                const float a=1.f/(1.f+.012f*depth);
                const float a2=a*a, a4=a2*a2;
                // Approximate refraction with three angular bins. Inject once
                // on entry and advance a row at a time with linear interpolation.
                // Overlapping directions produce brighter regions in the water.
                if (depth_[x]<=coverage/scale) {
                    const float slope=std::clamp((field_[i+1]-field_[i-1])*.74f+.26f,-1.f,1.f);
                    beam={std::max(0.f,-slope),1.f-std::abs(slope),std::max(0.f,slope)};
                } else {
                    const auto& prev=incoming_[x+1];
                    beam.left=.55f*prev.left+.45f*incoming_[x+2].left;
                    beam.right=.55f*prev.right+.45f*incoming_[x].right;
                    beam.center=.78f*prev.center+.22f*incoming_[x].center;
                }
                const float focus=(beam.left+beam.center+beam.right-1.f)*a2;
                const float blue=std::clamp(.20f+.46f*a2+.19f*a4+.29f*focus,0.f,1.f);
                const float green=std::clamp(.074f+.55f*a4+.17f*a4*a4+.32f*focus,0.f,1.f);
                const float red=std::clamp(.012f+.062f*a4*a4+.095f*focus,0.f,1.f);
                float alpha=.87f-.38f*a4;
                if (f>=2.55f && depth>3.f) {
                    out[0]=blue; out[1]=green; out[2]=red; out[3]=alpha;
                    continue;
                }
                const float gx=field_[i+1]-field_[i-1];
                const float gy=field_[i+stride]-field_[i-stride];
                const float invLen=1.f/std::sqrt(.04f+gx*gx+gy*gy);
                const float nx=gx*invLen, ny=gy*invLen;
                const float rim=1.f-smooth(.72f,2.55f,f);
                const float sky=std::max(0.f,.35f*nx+.93f*ny);
                const float underside=std::max(0.f,-ny);
                // Narrow sky reflection and a darker band just under the surface.
                const float sky2=sky*sky;
                const float shine=rim*(.10f+.70f*sky2*sky2+.30f*underside);
                const float film=1.f-smooth(.25f,2.8f,depth);
                const float shade=1.f-.40f*film*(1.f-rim);
                const float foam=rim*std::min(1.f,spray_[i]/f);
                const float reflection=std::min(1.f,shine+foam*.78f);
                out[0]=blue*shade+(1.f-blue*shade)*reflection;
                out[1]=green*shade+(.99f-green*shade)*reflection;
                out[2]=red*shade+(.94f-red*shade)*reflection;
                out[3]=coverage*std::min(.99f,alpha+.54f*reflection+.17f*film);
            }
            incoming_.swap(outgoing_);
        }
    }
};
} // namespace Artifact::Liquid
