#pragma once
#include "BreakableGrid.hpp"
#include "SmokePressure.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Artifact::Atmosphere {

// Fixed 60 Hz simulation. Gas cells use cell units per tick. Each material
// cell owns four grain sites. Particles carry their color seed as they move.
class SandSmoke2D {
public:
    enum class Seed : unsigned char { Air, Sand, Smoke, Wall, Fire, Wood };
private:
    struct Gas { float u{},v{},smoke{},dust{},heat{}; };
    struct Grain { unsigned char tone{},fall{}; };
    struct Centre { float x,y,light,weight; };
    std::vector<Centre> centres_;
    struct Span { int first,last; };
    std::vector<Span> spans_;
    std::vector<float> transmission_;

    // One Jacobi contact pass in grain units. Reconstruct from the current
    // state only, so arbitrary timeline seeks need no render history.
    void prepareCentres() {
        const auto& grains=state_.grains;
        centres_.resize(grains.size());
        spans_.assign(2*h_,{gw_,0});
        transmission_.assign(gw_+1,1.f);
        auto jitter=[](unsigned tone) {
            const unsigned h=hash(tone);
            return Centre{.0016f*(int(h&255)-127),.0016f*(int((h>>8)&255)-127),1.f,0.f};
        };
        // Right-to-left traversal reads the previous row in place.
        // Empty sites reset the path, leaving detached grains illuminated.
        for(int y=0;y<2*h_;++y) for(int x=gw_-1;x>=0;--x) {
            const int i=y*gw_+x;
            float& path=transmission_[x+1];
            if (!grains[i].tone) { path=1.f; continue; }
            const float incident=.61f*path+.39f*transmission_[x];
            path=.90f*incident;
            // Additive squared-radius weight for the local power diagram.
            const unsigned mineral=hash(0xa341316cu^grains[i].tone);
            const float weight=.00114f*(int(mineral&255u)-128);
            const auto c=jitter(grains[i].tone);
            float ax=0,ay=0,shade=0;
            for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
                if (!(dx||dy)) continue;
                const int xx=x+dx, yy=y+dy;
                if (xx<0 || xx>=gw_ || yy<0 || yy>=2*h_) continue;
                const auto t=grains[yy*gw_+xx].tone;
                if (!t) continue;
                const auto q=jitter(t);
                const float u=dx+q.x-c.x,v=dy+q.y-c.y;
                const float r2=u*u+v*v;
                if (r2>=2.25f) continue;
                const float r=std::sqrt(r2);
                const float push=.37f*std::max(0.f,.98f-r)/r;
                ax-=u*push; ay-=v*push;
                shade+=(1.5f-r)*(.055f-.023f*u-.032f*v);
            }
            centres_[i]={std::clamp(c.x+ax,-.24f,.24f),std::clamp(c.y+ay,-.24f,.24f),
                         std::clamp(1.07f-shade,.70f,1.07f)*(.84f+.24f*incident),weight};
            for(int j=std::max(0,y-1);j<=std::min(2*h_-1,y+1);++j) {
                spans_[j].first=std::min(spans_[j].first,x-1);
                spans_[j].last=std::max(spans_[j].last,x+1);
            }
        }
    }
    struct State {
        BreakableGrid::Frame rubble;
        long long tick{};
        std::vector<Gas> gas;
        std::vector<Grain> grains;
        bool airborne{},settled{};
        std::vector<unsigned char> awake;
    };
    int w_{},h_{},stride_{},gw_{};
    State state_;
    BreakableGrid fracture_;
    int strength_{};
    int friction_=48, bounce_=28;
    bool wallAt(int i) const {
        return seed_[i]==Seed::Wall || state_.rubble.at(i)!=0;
    }
    void advanceRubble() {
        auto blocked=[&](int i) {
            if (seed_[i]==Seed::Wall) return true; // includes the halo
            const int j=2*(i/stride_-1)*gw_+2*(i%stride_-1);
            const auto& g=state_.grains;
            return g[j].tone || g[j+1].tone || g[j+gw_].tone || g[j+gw_+1].tone;
        };
        auto dust=[&](int i,int power) {
            const int x=i%stride_-1, y=i/stride_-1;
            for(int dx:{-1,0,1}) {
                for(int dy=1;dy<=6 && dy<=y;++dy) {
                    const int j=cell(x+dx,y-dy);
                    if (seed_[j]==Seed::Wall) break;
                    if (state_.rubble.at(j) || !openSite(2*(x+dx),2*(y-dy))) continue;
                    auto& a=state_.gas[j];
                    a.dust=std::min(1.4f,a.dust+.016f*power);
                    a.u+=.12f*dx;
                    a.v-=.008f*power;
                    state_.airborne=true;
                    break;
                }
            }
        };
        if (fracture_.step(state_.rubble,strength_,blocked,dust)) {
            state_.settled=false;
            std::fill(state_.awake.begin(),state_.awake.end(),1);
        }
    }
    std::vector<State> history_;
    std::size_t limit_{};
    std::vector<Seed> seed_;
    std::vector<Gas> tmp_;
    std::vector<float> curl_, light_, fillLight_;
    std::vector<unsigned char> solid_;
    std::vector<float> pressure_, factor_, divergence_;
    SmokePressure projection_;
    int sandFriction_{};
    std::vector<float> scatter_;
    float moisture_{};
    bool fire_{};
    std::vector<float> glow_, horizontal_;
    void puff(int sx,int sy,int fall) {
        const float impact=std::min(1.f,fall/32.f)*(1.f-moisture_)*(1.f-moisture_);
        if (impact==0.f) return;
        for (int sign:{-1,1}) {
            if (wallAt(cell(sx/2+sign,sy/2))) continue;
            const int x=std::clamp(sx/2+sign*2,0,w_-1);
            for (int y=sy/2;y>=std::max(0,sy/2-5);--y) {
                if (wallAt(cell(x,y))) break;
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
               !wallAt(cell(x/2,y/2)) && !state_.grains[y*gw_+x].tone;
    }
    void sand(unsigned tick) {
        // A bottom-up pass lets a vacancy propagate through a falling column.
        // Destinations are always in a row already visited.
        auto& grains=state_.grains;
        bool mobile=false;
        for (int y=2*h_-1;y>=0;--y) {
            if (!state_.awake[y]) continue;
            state_.awake[y]=0;
            bool changed=false;
            const bool reverse=hash(unsigned(y)+tick*3559u)&1u;
            for (int col=0;col<gw_;++col) {
                const int x=reverse?gw_-1-col:col;
                auto& g=grains[y*gw_+x];
                if (!g.tone) continue;
                int nx=x;
                if (!openSite(x,y+1)) {
                    if (g.fall>=7) {
                        if (strength_) fracture_.impact(state_.rubble,cell(x/2,(y+1)/2),g.fall,strength_);
                        puff(x,y,g.fall);
                    }
                    g.fall=0;
                    // Capillary cohesion is approximated by a local yield
                    // threshold. A damp ledge needs more clearance to fail.
                    // Discrete repose threshold. Grain identity dithers between
                    // adjacent slope steps without adding frame noise.
                    const unsigned mineral=hash(g.tone);
                    const int dry=1+((state_.rubble.owner.empty()?165:200)*sandFriction_/100+int(mineral%100))/100;
                    const int clearance=std::max(dry,1+int(moisture_*(2.f+g.tone/128.f)));
                    const auto slide=[&](int dx) {
                        if (!openSite(x+dx,y+1) ||
                            wallAt(cell((x+dx)/2,y/2))) return false;
                        for (int k=2;k<=clearance;++k)
                            if (!openSite(x+dx,y+k)) return false;
                        return true;
                    };
                    const int dir=hash(tick*3571u+unsigned(y*gw_+x))&1u?1:-1;
                    if (slide(dir)) nx+=dir;
                    else if (slide(-dir)) nx-=dir;
                    else continue;
                    state_.awake[y]=1;
                    mobile=true;
                    if ((hash(unsigned(x+gw_*y)^tick*21401u)&255u)<64u+unsigned(136*moisture_))
                        continue;
                    // A free surface grain can roll one extra site across
                    // an unobstructed ledge. No same-row destination writes.
                    const int dx=nx-x;
                    if (state_.rubble.owner.empty() && y+1<2*h_ && grains[(y+1)*gw_+x].tone && moisture_<.25f
                        && (mineral>>16)%100u < unsigned(72*(100-sandFriction_)/100)
                        && openSite(nx,y) && openSite(nx+dx,y) && openSite(nx+dx,y+1))
                        nx+=dx;
                } else {
                    if (g.fall<255) ++g.fall;
                    if (moisture_<.5f && g.fall>4 && (hash(tick*173u+unsigned(x+gw_*y))&31u)==0u) {
                        const int dx=(g.tone&1)?1:-1;
                        if (openSite(x+dx,y) && openSite(x+dx,y+1)) nx+=dx;
                    }
                }
                mobile=true;
                changed=true;
                grains[(y+1)*gw_+nx]=g;
                g={};
            }
            // A vacated row can release even damp grains four rows up.
            // Wake them before the bottom-up sweep reaches them.
            if (changed)
                std::fill(state_.awake.begin()+std::max(0,y-4),state_.awake.begin()+y+2,1);
        }
        // Static grains do not respond to gas. Editing the seed resets this flag.
        state_.settled=!mobile;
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
        return {sample(&Gas::u),sample(&Gas::v),sample(&Gas::smoke),sample(&Gas::dust),sample(&Gas::heat)};
    }
    void updateGas() {
        auto& gas=state_.gas;
        const int s=stride_;
        if (hasSand_) {
            for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
                const int i=cell(x,y), j=2*y*gw_+2*x;
                const auto& p=state_.grains;
                solid_[i]=wallAt(i) ||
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
            if (fire_) {
                // Stylized temperature field, transported by the same velocity
                // as smoke. Local cooling releases soot and reduces buoyancy.
                const float cooling=.026f*a.heat;
                a.heat-=cooling;
                a.smoke=std::min(2.f,a.smoke+.52f*cooling);
                if (seed_[i]==Seed::Fire) {
                    const float flicker=float(hash(unsigned(x/3)+unsigned(state_.tick/4)*109u)&255u)/255.f;
                    a.heat=std::min(1.8f,a.heat+.34f+.36f*flicker);
                    a.u+=drift+.10f*(flicker-.5f);
                    a.v-=.105f;
                }
                a.v-=.078f*a.heat;
            }
            if (y<6) {
                const float exit=1.f-.11f*(6-y);
                a.dust*=exit;
                a.heat*=exit;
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
                if (solid_[i] || seed_[i]==Seed::Smoke || seed_[i]==Seed::Fire || gas[i].smoke<.0001f) {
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
            // Confine visible wisps more strongly than dense cores.
            const float edge=std::min(1.f, std::abs(gas[i+1].smoke-gas[i-1].smoke)
                                      +std::abs(gas[i+s].smoke-gas[i-s].smoke));
            const float k=(.32f+.19f*edge)*curl_[i]/std::sqrt(gx*gx+gy*gy+.00001f);
            p.u=solid_[i+1]?0.f:std::clamp(p.u+gy*k,-.94f,.94f);
            p.v=solid_[i+s]?0.f:std::clamp(p.v-gx*k,-.94f,.94f);
        }
        // Compute the divergence and the reciprocal diagonal once. Each
        // relaxation touches scalar pressure only, preserving the original
        // face-update order in exact arithmetic. Solid cells have zero pressure.

        factor_.resize(gas.size());
        divergence_.resize(gas.size());
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            const int i=cell(x,y);
            const int degree=4-solid_[i-1]-solid_[i+1]-solid_[i-s]-solid_[i+s];
            factor_[i]=solid_[i] || degree==0 ? 0.f : 1.58f/degree;
            divergence_[i]=gas[i].u-gas[i-1].u+gas[i].v-gas[i-s].v;
        }
        projection_.solve(w_,h_,divergence_,factor_,pressure_,
                          SmokePressure::eligible(w_,h_,solid_));
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            const int i=cell(x,y);
            if (solid_[i]) continue;
            if (!solid_[i+1]) gas[i].u+=pressure_[i+1]-pressure_[i];
            if (!solid_[i+s]) gas[i].v+=pressure_[i+s]-pressure_[i];
        }
    }
public:
    template<class F> void reset(int width,int height,F material,int moisturePercent=0,int fractureStrength=0,
                                 int friction=48,int bounce=28,int sandFriction=0) {
        sandFriction_=std::clamp(sandFriction,0,100);
        friction_=std::clamp(friction,0,100);
        bounce_=std::clamp(bounce,0,100);
        fracture_.setContact(friction_,bounce_);
        strength_=std::clamp(fractureStrength,0,1000);
        moisture_=std::clamp(moisturePercent,0,100)*.01f;
        w_=std::max(1,width);h_=std::max(1,height);stride_=w_+2;gw_=2*w_;
        const auto n=std::size_t(stride_)*(h_+2);
        state_={};
        state_.gas.resize(n);
        tmp_.assign(n,{});
        curl_.assign(n,0.f);
        solid_.assign(n,1);
        seed_.assign(n,Seed::Wall);
        hasSand_=hasSource_=fire_=false;
        for(int y=0;y<h_;++y) for(int x=0;x<w_;++x) {
            const int i=cell(x,y);
            seed_[i]=material(x,y);
            if (seed_[i]==Seed::Wood && !strength_) seed_[i]=Seed::Wall;
            solid_[i]=seed_[i]==Seed::Wall || seed_[i]==Seed::Wood;
            fire_|=seed_[i]==Seed::Fire;
            hasSource_|=seed_[i]==Seed::Smoke || seed_[i]==Seed::Fire;
            hasSand_|=seed_[i]==Seed::Sand;
        }
        if (hasSand_) {
            state_.awake.assign(2*h_,1);
            state_.grains.resize(std::size_t(gw_)*2*h_);
            for(int y=0;y<2*h_;++y) for(int x=0;x<gw_;++x)
                if (seed_[cell(x/2,y/2)]==Seed::Sand)
                    state_.grains[y*gw_+x].tone=static_cast<unsigned char>(1+hash(y*gw_+x)%255);
        }
        fracture_.reset(state_.rubble,stride_,int(n),[&](int i){return seed_[i]==Seed::Wood;});
        const auto bytes=state_.awake.size()+n*sizeof(Gas)+state_.grains.size()*sizeof(Grain)+state_.rubble.bytes();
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
    int moisturePercent() const { return int(moisture_*100.f+.5f); }
    int friction() const { return friction_; }
    int sandFriction() const { return sandFriction_; }
    int bounce() const { return bounce_; }
    int fractureStrength() const { return strength_; }
    int pieceAt(int x,int y) const { return state_.rubble.at(cell(x,y)); }
    std::size_t brokenCount() const { return state_.rubble.brokenCount(); }
    bool settled() const { return state_.settled && !state_.rubble.active; }
    float heatAt(int x,int y) const { return state_.gas[cell(x,y)].heat; }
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
            if (hasSand_ && !state_.settled) sand(unsigned(state_.tick));
            if (hasSand_ && !state_.rubble.owner.empty()) {
                if (!state_.settled && !state_.rubble.active && brokenCount())
                    state_.rubble.active=true;
                advanceRubble();
            }
            if (hasSource_ || state_.airborne) {
                updateGas();
                if (!hasSource_ && state_.settled && state_.tick%16==0 &&
                    std::none_of(state_.gas.begin(),state_.gas.end(),
                                 [](const Gas& g){return g.dust>=.00039f;})) {
                    state_.airborne=false;
                    std::fill(state_.gas.begin(),state_.gas.end(),Gas{});
                }
            }
            if (settled() && !hasSource_ && !state_.airborne) {
                state_.tick=target;
                break;
            }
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
            light_[i]=wallAt(i)?.38f:incident/(1.f+optical);
        }
        // Fill light from upper right. A single rolling row suffices
        // because each sample only reads its own and the next column.
        if (hasSource_ || state_.airborne) {
            fillLight_.assign(s,1.f);
            for(int y=0;y<h_;++y) for(int x=0;x<w_;++x) {
                const int i=cell(x,y);
                float& fill=fillLight_[x+1];
                fill=wallAt(i)?.26f:(.46f*fill+.54f*fillLight_[x+2])/
                    (1.f+.18f*gas[i].smoke+.25f*gas[i].dust);
                light_[i]=.74f*light_[i]+.26f*fill;
            }
        }
        // Two local scattering events. Blocked and empty cells carry
        // no scattered energy. Alpha and the simulated density stay intact.
        if (hasSource_ || state_.airborne) {
            scatter_.assign(gas.size(),0.f);
            for(int y=0;y<h_;++y) for(int x=0;x<w_;++x) {
                const int i=cell(x,y);
                if (!wallAt(i)) scatter_[i]=light_[i]*std::min(1.f,gas[i].smoke+.7f*gas[i].dust);
            }
            for(int y=0;y<h_;++y) for(int x=0;x<w_;++x) {
                const int i=cell(x,y);
                if (wallAt(i)) continue;
                const float incoming=.25f*(scatter_[i-1]+scatter_[i+1]+scatter_[i-s]+scatter_[i+s]);
                const float albedo=std::min(1.f,gas[i].smoke+.7f*gas[i].dust);
                light_[i]+=.72f*(1.f-light_[i])*albedo*incoming;
            }
        }
        // Two separable bidirectional exponential filters spread emitted
        // light in linear time. Reset each ray when it meets an obstacle.
        if (fire_) {
            horizontal_.assign(gas.size(),0.f);
            glow_.assign(gas.size(),0.f);
            for (int dir:{-1,1}) {
                for (int y=0;y<h_;++y) {
                    float ray=0;
                    for (int j=0;j<w_;++j) {
                        const int i=cell(dir>0?j:w_-1-j,y);
                        const float e=std::max(0.f,gas[i].heat-.32f);
                        ray=wallAt(i)?0.f:.90f*ray+.10f*e;
                        horizontal_[i]+=.5f*ray;
                    }
                }
            }
            for (int dir:{-1,1}) {
                for (int x=0;x<w_;++x) {
                    float ray=0;
                    for (int j=0;j<h_;++j) {
                        const int i=cell(x,dir>0?j:h_-1-j);
                        ray=wallAt(i)?0.f:.92f*ray+.08f*horizontal_[i];
                        glow_[i]+=.5f*ray;
                    }
                }
            }
        }
        const bool detailed=hasSand_ && scale>=4;
        if (detailed) prepareCentres();
        const int width=w_*scale;
        const float inv=1.f/scale;
        for(int y=0;y<h_*scale;++y) for(int x=0;x<width;++x) {
            const int cx=x/scale,cy=y/scale;
            float* out=dst+4*(y*width+x);
            if (seed_[cell(cx,cy)]==Seed::Wall) { wall(cx,cy,out); continue; }
            const int id=pieceAt(cx,cy);
            if (id) {
                const bool loose=state_.rubble.cracked(id);
                const bool rim=pieceAt(cx,cy-1)!=id && y%scale==0;
                const int slice=(x%scale)+(y%scale)/2;
                const bool seam=pieceAt(cx-1,cy)!=id && slice==1;
                const float tone=loose?.64f+.003f*(hash(id)&127u):1.f;
                const float bevel=loose && seam?.43f:(rim && loose?1.32f:1.f);
                const float grain=.90f+.10f*float(hash(unsigned(y)%unsigned(scale))&255u)/255.f;
                const float k=tone*grain*bevel;
                out[0]=.17f*k; out[1]=.40f*k; out[2]=.69f*k; out[3]=1.f;
                continue;
            }
            float sandRGB[3]{}, coverage=0.f;
            if (hasSand_) {
                const int sx=2*x/scale,sy=2*y/scale;
                const int site=sy*gw_+sx;
                const auto grain=state_.grains[site];
                if (grain.tone || (detailed && sx>=spans_[sy].first && sx<=spans_[sy].last)) {
                    const float u=(2*x+1-sx*scale)*inv-.5f;
                    const float v=(2*y+1-sy*scale)*inv-.5f;
                    float best=0.f, nx=0.f,ny=0.f,contact=1.f;
                    unsigned tone=grain.tone;
                    int gx=sx,gy=sy;
                    coverage=1.f;
                    if (detailed) {
                        best=10.f;
                        const int dx=u<0?-1:1,dy=v<0?-1:1;
                        auto sampleGrain=[&](int i,int j) {
                            if (i<0 || i>=gw_ || j<0 || j>=2*h_) return;
                            const int k=j*gw_+i;
                            if (!state_.grains[k].tone) return;
                            const auto c=centres_[k];
                            const float a=u-(i-sx)-c.x,b=v-(j-sy)-c.y;
                            const float d=a*a+b*b-c.weight;
                            if (d<best) {
                                best=d; nx=a; ny=b; contact=c.light;
                                tone=state_.grains[k].tone; gx=i; gy=j;
                            }
                        };
                        sampleGrain(sx,sy);
                        sampleGrain(sx+dx,sy);
                        sampleGrain(sx,sy+dy);
                        if (sx+dx>=0 && sx+dx<gw_ && sy+dy>=0 && sy+dy<2*h_ &&
                            !wallAt(cell((sx+dx)/2,sy/2)) && !wallAt(cell(sx/2,(sy+dy)/2)))
                            sampleGrain(sx+dx,sy+dy);
                        if (!grain.tone || openSite(sx+dx,sy) || openSite(sx,sy+dy))
                            coverage=std::clamp(.5f+(.315f-best)*.45f*scale,0.f,1.f);
                    }
                    const bool top=openSite(gx,gy-1),side=openSite(gx-1,gy);
                    const bool shadow=!openSite(gx-1,gy-1);
                    const float relief=std::clamp(1.05f-.25f*nx-.39f*ny-.65f*best,.50f,1.25f);
                    const float exposure=contact*(.69f+.31f*light_[cell(gx/2,gy/2)]);
                    const float value=(.64f+.32f*(tone/255.f)+.16f*top+.08f*side-.08f*shadow)
                                      *relief*exposure*(1.f-.31f*moisture_);
                    // A grain-local, pixel-filtered highlight avoids frame noise.
                    float sparkle=0.f;
                    if (detailed) {
                        const unsigned mineral=hash(tone^0xc8013ea4u);
                        if ((mineral&15u)<2u) {
                            const float a=nx+.30f-.0016f*((mineral>>8)&255u);
                            const float b=ny+.32f-.0015f*((mineral>>16)&255u);
                            const float width2=.015f+inv*inv;
                            const float lobe=.015f/(width2+a*a+b*b);
                            sparkle=.86f*lobe*lobe*exposure;
                        }
                    } else if (tone>=246) sparkle=.23f*exposure;
                    const float tint=.32f+.16f*float(hash(tone)>>24)/255.f;
                    sandRGB[0]=std::min(1.f,tint*value+sparkle);
                    sandRGB[1]=std::min(1.f,.74f*value+sparkle);
                    sandRGB[2]=std::min(1.f,.99f*value+sparkle);
                    if (coverage==1.f) {
                        std::copy_n(sandRGB,3,out);
                        out[3]=1.f;
                        continue;
                    }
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
            const float heat=fire_?sample(&Gas::heat):0.f;
            const float hot=std::clamp((heat-.24f)*1.18f,0.f,1.f);
            const float density=smoke+2.5f*dust+hot;
            if (density<.001f) {
                if (coverage>0) std::copy_n(sandRGB,3,out);
                else std::fill_n(out,3,0.f);
                out[3]=coverage;
                continue;
            }
            const float amber=2.5f*dust/density;
            const float lit=mix(light_[i],light_[i+1],light_[i+s],light_[i+s+1]);
            const float energy=.16f+.83f*lit;
            out[0]=energy*(1.f-.54f*amber);
            out[1]=energy*(.92f-.17f*amber);
            out[2]=energy*(.80f+.20f*amber);
            out[3]=1.f-1.f/(1.f+2.6f*density);
            if (fire_) {
                const float glow=mix(glow_[i],glow_[i+1],glow_[i+s],glow_[i+s+1]);
                const float warm=std::min(1.f,glow*3.6f);
                const float flame=std::min(1.f,hot*2.9f);
                const float core=std::clamp((heat-1.07f)*1.6f,0.f,1.f);
                out[2]=std::min(1.f,out[2]+warm+flame);
                out[1]=(1-flame)*out[1]+flame*(.06f+.84f*hot);
                out[0]=(1-flame)*out[0]+flame*(.015f+.58f*core*core);
                out[1]=std::min(1.f,out[1]+.20f*warm);
                out[3]=std::max(out[3],std::min(1.f,hot*1.9f));
            }
            if (coverage>0) {
                const float back=(1.f-coverage)*out[3];
                out[3]=coverage+back;
                for(int k=0;k<3;++k)
                    out[k]=(coverage*sandRGB[k]+back*out[k])/out[3];
            }
        }
    }
};
} // namespace Artifact::Atmosphere
