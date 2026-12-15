#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Artifact::Atmosphere {

// Fixed 60 Hz simulation. Gas cells use cell units per tick. Each material
// cell owns four grain sites. Particles carry their color seed as they move.
class SandSmoke2D {
public:
    enum class Seed : unsigned char { Air, Sand, Smoke, Wall };
private:
    struct Gas { float u{},v{},smoke{},dust{}; };
    struct Grain { unsigned char tone{},fall{}; };
    struct State {
        long long tick{};
        std::vector<Gas> gas;
        std::vector<Grain> grains;
        bool airborne{};
    };
    int w_{},h_{},stride_{},gw_{};
    State state_;
    std::vector<State> history_;
    std::size_t limit_{};
    std::vector<Seed> seed_;
    std::vector<Gas> tmp_;
    std::vector<float> curl_, light_;
    std::vector<unsigned char> solid_;
    void puff(int sx,int sy,int fall) {
        const float impact=std::min(1.f,fall/32.f);
        for (int sign:{-1,1}) {
            if (seed_[cell(sx/2+sign,sy/2)]==Seed::Wall) continue;
            const int x=std::clamp(sx/2+sign*2,0,w_-1);
            for (int y=sy/2;y>=std::max(0,sy/2-5);--y) {
                if (seed_[cell(x,y)]==Seed::Wall) break;
                if (!openSite(2*x,2*y)) continue;
                auto& air=state_.gas[cell(x,y)];
                air.dust=std::min(1.4f,air.dust+.27f*impact);
                air.v-=.13f*impact;
                air.u+=sign*.14f*impact;
                state_.airborne=true;
                break;
            }
        }
    }
    bool hasSand_{}, hasSource_{};
    static unsigned hash(unsigned a) {
        a=(a^(a>>16))*0x7feb352du;
        a=(a^(a>>15))*0x846ca68bu;
        return a^(a>>16);
    }
    int cell(int x,int y) const { return (y+1)*stride_+x+1; }
    bool openSite(int x,int y) const {
        return x>=0 && x<gw_ && y>=0 && y<2*h_ &&
               seed_[cell(x/2,y/2)]!=Seed::Wall && !state_.grains[y*gw_+x].tone;
    }
    void sand(unsigned tick) {
        // A bottom-up pass lets a vacancy propagate through a falling column.
        // Destinations are always in a row already visited.
        auto& grains=state_.grains;
        for (int y=2*h_-1;y>=0;--y) {
            const bool reverse=hash(unsigned(y)+tick*3559u)&1u;
            for (int col=0;col<gw_;++col) {
                const int x=reverse?gw_-1-col:col;
                auto& g=grains[y*gw_+x];
                if (!g.tone) continue;
                int nx=x;
                if (!openSite(x,y+1)) {
                    if (g.fall>=7) puff(x,y,g.fall);
                    g.fall=0;
                    // Break synchronized diagonal avalanches on long slopes.
                    if ((hash(unsigned(x+gw_*y)^tick*21401u)&3u)==0u) continue;
                    const int dir=hash(tick*3571u+unsigned(y*gw_+x))&1u?1:-1;
                    const auto slide=[&](int dx) {
                        return openSite(x+dx,y+1) && seed_[cell((x+dx)/2,y/2)]!=Seed::Wall;
                    };
                    if (slide(dir)) nx+=dir;
                    else if (slide(-dir)) nx-=dir;
                    else continue;
                } else {
                    if (g.fall<255) ++g.fall;
                    if (g.fall>4 && (hash(tick*173u+unsigned(x+gw_*y))&31u)==0u) {
                        const int dx=(g.tone&1)?1:-1;
                        if (openSite(x+dx,y) && openSite(x+dx,y+1)) nx+=dx;
                    }
                }
                grains[(y+1)*gw_+nx]=g;
                g={};
            }
        }
    }

    // One-cell halo. Clamp backtraces to less than a cell, rejecting samples
    // across a solid corner. Renormalize the remaining bilinear weights.
    Gas trace(int i,float u,float v) const {
        if (u==0.f && v==0.f) return state_.gas[i];
        const int dx=u>0?-1:1, dy=v>0?-stride_:stride_;
        const float a=solid_[i+dx]?0.f:std::min(.94f,std::abs(u));
        const float b=solid_[i+dy]?0.f:std::min(.94f,std::abs(v));
        const float wa=(1-a)*(1-b), wb=a*(1-b), wc=(1-a)*b;
        const float wd=solid_[i+dx+dy]?0.f:a*b;
        const float scale=1.f/(wa+wb+wc+wd);
        const auto& g=state_.gas;
        auto sample=[&](float Gas::*f) {
            return (wa*(g[i].*f)+wb*(g[i+dx].*f)+wc*(g[i+dy].*f)+
                    wd*(g[i+dx+dy].*f))*scale;
        };
        return {sample(&Gas::u),sample(&Gas::v),sample(&Gas::smoke),sample(&Gas::dust)};
    }
    void updateGas() {
        auto& gas=state_.gas;
        const int s=stride_;
        if (hasSand_) {
            for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
                const int i=cell(x,y), j=2*y*gw_+2*x;
                const auto& p=state_.grains;
                solid_[i]=seed_[i]==Seed::Wall ||
                    (p[j].tone && p[j+1].tone && p[j+gw_].tone && p[j+gw_+1].tone);
                if (solid_[i]) gas[i]={};
            }
        }
        const float phase=float(state_.tick%36000)*.091f;
        const float drift=.035f*std::sin(phase)+.023f*std::sin(phase*1.71f);
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            const int i=cell(x,y);
            if (solid_[i]) { tmp_[i]={}; continue; }
            const auto& p=gas[i];
            const float u=.5f*(p.u+gas[i-1].u),v=.5f*(p.v+gas[i-s].v);
            auto a=trace(i,u,v);
            a.smoke*=.994f;
            a.dust*=.964f;
            if (y<6) {
                const float exit=1.f-.11f*(6-y);
                a.dust*=exit;
                a.smoke*=exit;
            }
            if (seed_[i]==Seed::Smoke) {
                a.smoke=std::min(2.f,a.smoke+.20f);
                a.u+=drift+.025f*(float(hash(i+unsigned(state_.tick))&255)/128.f-1.f);
                a.v-=.065f;
            }
            a.u*=.996f;
            a.v=.996f*a.v-.030f*a.smoke-.012f*a.dust;
            tmp_[i]=a;
        }
        gas.swap(tmp_);
        // Limited MacCormack correction for smoke. The reverse trace reads
        // only the predictor, so defer writes until the entire pass is done.
        if (hasSource_) {
            for (int y=6;y<h_;++y) for (int x=0;x<w_;++x) {
                const int i=cell(x,y);
                if (solid_[i] || seed_[i]==Seed::Smoke || gas[i].smoke<.0001f) {
                    curl_[i]=gas[i].smoke;
                    continue;
                }
                const float u=.5f*(tmp_[i].u+tmp_[i-1].u);
                const float v=.5f*(tmp_[i].v+tmp_[i-s].v);
                const auto back=trace(i,-u,-v);
                const int dx=u>0?-1:1,dy=v>0?-s:s;
                const float hi=std::max({tmp_[i].smoke,tmp_[i+dx].smoke,
                    tmp_[i+dy].smoke,tmp_[i+dx+dy].smoke});
                curl_[i]=std::clamp(gas[i].smoke+.44f*(tmp_[i].smoke*.994f-back.smoke),
                                     0.f,hi*.994f);
            }
            for (int y=6;y<h_;++y) for (int x=0;x<w_;++x)
                gas[cell(x,y)].smoke=curl_[cell(x,y)];
        }
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            const int i=cell(x,y);
            curl_[i]=solid_[i]?0.f:.5f*(gas[i+1].v-gas[i-1].v-gas[i+s].u+gas[i-s].u);
        }
        // Vorticity confinement followed by a staggered-grid projection.
        // u and v are the right and bottom face velocities respectively.
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            const int i=cell(x,y);
            if (solid_[i]) continue;
            auto& p=gas[i];
            const float gx=std::abs(curl_[i+1])-std::abs(curl_[i-1]);
            const float gy=std::abs(curl_[i+s])-std::abs(curl_[i-s]);
            const float k=.32f*curl_[i]/std::sqrt(gx*gx+gy*gy+.00001f);
            p.u=solid_[i+1]?0.f:std::clamp(p.u+gy*k,-.94f,.94f);
            p.v=solid_[i+s]?0.f:std::clamp(p.v-gx*k,-.94f,.94f);
        }
        for (int pass=0;pass<16;++pass) {
            float peak=0;
            for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
                const int i=cell(x,y);
                if (solid_[i]) continue;
                const float l=!solid_[i-1], r=!solid_[i+1], t=!solid_[i-s], b=!solid_[i+s];
                const float degree=l+r+t+b;
                if (degree==0) continue;
                const float d=gas[i].u-gas[i-1].u+gas[i].v-gas[i-s].v;
                peak=std::max(peak,std::abs(d));
                const float q=1.58f*d/degree;
                gas[i-1].u+=l*q; gas[i].u-=r*q;
                gas[i-s].v+=t*q; gas[i].v-=b*q;
            }
            if (peak<.001f) break;
        }
    }
public:
    template<class F> void reset(int width,int height,F material) {
        w_=std::max(1,width);h_=std::max(1,height);stride_=w_+2;gw_=2*w_;
        const auto n=std::size_t(stride_)*(h_+2);
        state_={};
        state_.gas.resize(n);
        tmp_.assign(n,{});
        curl_.assign(n,0.f);
        solid_.assign(n,1);
        seed_.assign(n,Seed::Wall);
        hasSand_=hasSource_=false;
        for(int y=0;y<h_;++y) for(int x=0;x<w_;++x) {
            const int i=cell(x,y);
            seed_[i]=material(x,y);
            solid_[i]=seed_[i]==Seed::Wall;
            hasSource_|=seed_[i]==Seed::Smoke;
            hasSand_|=seed_[i]==Seed::Sand;
        }
        if (hasSand_) {
            state_.grains.resize(std::size_t(gw_)*2*h_);
            for(int y=0;y<2*h_;++y) for(int x=0;x<gw_;++x)
                if (seed_[cell(x/2,y/2)]==Seed::Sand)
                    state_.grains[y*gw_+x].tone=static_cast<unsigned char>(1+hash(y*gw_+x)%255);
        }
        const auto bytes=n*sizeof(Gas)+state_.grains.size()*sizeof(Grain);
        limit_=std::clamp<std::size_t>((24u*1024u*1024u)/bytes,1,9);
        history_.clear();
        history_.push_back(state_);
    }
    int width() const { return w_; }
    int height() const { return h_; }
    std::size_t grainCount() const {
        return std::count_if(state_.grains.begin(),state_.grains.end(),
                             [](Grain g){return g.tone!=0;});
    }
    float smokeAt(int x,int y) const { return state_.gas[cell(x,y)].smoke; }
    float dustAt(int x,int y) const { return state_.gas[cell(x,y)].dust; }
    void seek(long long target) {
        if (history_.empty() || (!hasSand_ && !hasSource_)) return;
        target=std::max(0LL,target);
        if (target==state_.tick) return;
        const State* best=&history_.front();
        for (const auto& frame:history_)
            if (frame.tick<=target && frame.tick>best->tick) best=&frame;
        if (target<state_.tick || best->tick>state_.tick) state_=*best;
        while (state_.tick<target) {
            if (hasSand_) sand(unsigned(state_.tick));
            if (hasSource_ || state_.airborne) updateGas();
            ++state_.tick;
            if (limit_>1 && state_.tick%60==0 && state_.tick>history_.back().tick) {
                if (history_.size()==limit_) history_.erase(history_.begin()+1);
                history_.push_back(state_);
            }
        }
    }

    // March a directional light from the upper left. Reuse transmittance
    // from the previous row, rather than tracing a ray from each output pixel.
    template<class Wall>
    void render(int scale,float* dst,Wall wall) {
        const auto& gas=state_.gas;
        const int s=stride_;
        light_.assign(gas.size(),1.f);
        for(int y=0;y<h_;++y) for(int x=0;x<w_;++x) {
            const int i=cell(x,y);
            const float optical=.075f*gas[i].smoke+.14f*gas[i].dust;
            const float incident=.64f*light_[i-s]+.36f*light_[i-s-1];
            light_[i]=seed_[i]==Seed::Wall?.38f:incident/(1.f+optical);
        }
        const int width=w_*scale;
        const float inv=1.f/scale;
        for(int y=0;y<h_*scale;++y) for(int x=0;x<width;++x) {
            const int cx=x/scale,cy=y/scale;
            float* out=dst+4*(y*width+x);
            if (seed_[cell(cx,cy)]==Seed::Wall) { wall(cx,cy,out); continue; }
            if (hasSand_) {
                const int sx=2*x/scale,sy=2*y/scale;
                const auto grain=state_.grains[sy*gw_+sx];
                if (grain.tone) {
                    const bool top=openSite(sx,sy-1);
                    const bool side=openSite(sx-1,sy);
                    const bool shadow=!openSite(sx-1,sy-1);
                    const float value=.63f+.29f*(grain.tone/255.f)+.17f*top+.09f*side-.09f*shadow;
                    const float spec=grain.tone>=249?.16f:0.f;
                    out[0]=.32f*value+spec;
                    out[1]=std::min(1.f,.72f*value+spec);
                    out[2]=std::min(1.f,.99f*value+spec);
                    out[3]=1.f;
                    continue;
                }
            }
            const float fx=(x+.5f)*inv-.5f,fy=(y+.5f)*inv-.5f;
            const int ix=int(std::floor(fx)),iy=int(std::floor(fy));
            const float a=fx-ix,b=fy-iy;
            const int i=cell(ix,iy);
            const auto mix=[&](float l,float r,float d,float e){
                return (1-b)*(l+a*(r-l))+b*(d+a*(e-d));
            };
            const auto sample=[&](float Gas::*f){
                return mix(gas[i].*f,gas[i+1].*f,gas[i+s].*f,gas[i+s+1].*f);
            };
            const float smoke=sample(&Gas::smoke), dust=sample(&Gas::dust);
            const float density=smoke+2.5f*dust;
            if (density<.001f) { std::fill_n(out,4,0.f); continue; }
            const float amber=2.5f*dust/density;
            const float lit=mix(light_[i],light_[i+1],light_[i+s],light_[i+s+1]);
            const float energy=.22f+.76f*lit;
            out[0]=energy*(1.f-.54f*amber);
            out[1]=energy*(.92f-.17f*amber);
            out[2]=energy*(.80f+.20f*amber);
            out[3]=1.f-1.f/(1.f+2.6f*density);
        }
    }
};
} // namespace Artifact::Atmosphere

