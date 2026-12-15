#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>
#include <cmath>

namespace Artifact::Atmosphere {

// Integer shears rotate without merging cells. Geometry is
// immutable and shared across checkpoints; only occupancy and motion rewind.
class BreakableGrid {
    struct Motion {
        int damage{},age{},quiet{};
        float x{},y{},vx{},vy{},angle{},omega{};
        float inverseMass{}, inverseInertia{}, radius{};
    };
    // Exact quarter turns followed by three reversible integer shears.
    // Each shear translates an entire row or column by the same integer.
    struct Pose {
        int turns, ox, oy, tx, ty;
        float skew, sine;
        Pose(const Motion& p,float cx,float cy) {
            constexpr float halfPi=1.570796327f;
            const int quarter=int(std::round(p.angle/halfPi));
            const float a=p.angle-quarter*halfPi;
            turns=(quarter%4+4)%4;
            ox=int(std::round(cx)); oy=int(std::round(cy));
            skew=-std::tan(a*.5f);
            sine=std::sin(a);
            const float c=std::cos(p.angle),sn=std::sin(p.angle);
            tx=int(std::round(p.x+c*(ox-cx)-sn*(oy-cy)));
            ty=int(std::round(p.y+sn*(ox-cx)+c*(oy-cy)));
        }
        void map(int& x,int& y) const {
            x-=ox; y-=oy;
            if (turns&1) { const int a=x; x=-y; y=a; }
            if (turns&2) {x=-x; y=-y;}
            x+=int(std::round(skew*y));
            y+=int(std::round(sine*x));
            x+=int(std::round(skew*y));
            x+=tx; y+=ty;
        }
    };
    std::vector<std::vector<int>> shapes_;
    struct Center {float x,y;};
    std::vector<Center> centers_;
    std::vector<int> old_, next_;
    int stride_{}, height_{};
    float friction_{.48f}, restitution_{.28f};

    // Solve one planar contact, including angular velocity at the contact.
    // A null second body is a wall or an attached fragment.
    void contact(Motion& a, Motion* b, float x,float y,float nx,float ny) const {
        const float ax=x-a.x, ay=y-a.y, bx=b?x-b->x:0, by=b?y-b->y:0;
        auto solve=[&](float ux,float uy,float limit) {
            const float ra=ax*uy-ay*ux, rb=bx*uy-by*ux;
            const float va=a.vx*ux+a.vy*uy+a.omega*ra;
            const float vb=b?b->vx*ux+b->vy*uy+b->omega*rb:0;
            const float inv=a.inverseMass+ra*ra*a.inverseInertia+
                (b?b->inverseMass+rb*rb*b->inverseInertia:0);
            const float speed=va-vb;
            const float impulse=limit<0 ?
                std::max(0.f,-speed*(1.f+(speed<-.28f?restitution_:0.f))/inv) :
                std::clamp(-speed/inv,-limit,limit);
            a.vx+=ux*impulse*a.inverseMass; a.vy+=uy*impulse*a.inverseMass;
            a.omega+=ra*impulse*a.inverseInertia;
            if (b && impulse!=0) {
                b->vx-=ux*impulse*b->inverseMass; b->vy-=uy*impulse*b->inverseMass;
                b->omega-=rb*impulse*b->inverseInertia;
                b->quiet=0;
            }
            return impulse;
        };
        const float normal=solve(nx,ny,-1.f);
        solve(-ny,nx,friction_*normal);
    }
    static unsigned mix(unsigned n) {
        n=(n^(n>>16))*0x7feb352du;
        n=(n^(n>>15))*0x846ca68bu;
        return n^(n>>16);
    }
public:
    struct Frame {
        std::vector<int> owner;
        std::vector<Motion> pieces;
        bool active{};
        std::size_t released{};
        std::size_t bytes() const {
            return owner.size()*sizeof(int)+pieces.size()*sizeof(Motion);
        }
        int at(int i) const { return owner.empty()?0:owner[i]; }
        bool cracked(int id) const { return id>0 && pieces[id].age!=0; }
        std::size_t brokenCount() const {
            return released;
        }
    };
    void setContact(int friction,int bounce) {
        friction_=std::clamp(friction,0,100)*.01f;
        restitution_=std::clamp(bounce,0,100)*.01f;
    }
    template<class IsWood>
    void reset(Frame& f,int stride,int size,IsWood wood) {
        stride_=stride; height_=size/stride;
        shapes_.clear();
        f={};
        std::vector<int> queue;
        // Multi-source flood fill measures distance along the painted shape.
        // A disconnected island without a random site gets its own seed.
        auto seed=[&](int i) {
            if (f.owner.empty()) {
                f.owner.assign(size,0);
                shapes_.emplace_back();
                f.pieces.emplace_back();
            }
            f.owner[i]=int(shapes_.size());
            shapes_.emplace_back();
            f.pieces.emplace_back();
            queue.push_back(i);
        };
        for(int i=0;i<size;++i)
            if (wood(i) && mix(unsigned(i))%9==0) seed(i);
        auto fill=[&](){
            for(std::size_t k=0;k<queue.size();++k) {
                const int i=queue[k],id=f.owner[i];
                shapes_[id].push_back(i);
                for(int j:{i-1,i+1,i-stride,i+stride}) {
                    if (wood(j) && !f.owner[j]) {
                        f.owner[j]=id;
                        queue.push_back(j);
                    }
                }
            }
            queue.clear();
        };
        fill();
        for(int i=0;i<size;++i) if (wood(i) && !f.at(i)) {seed(i); fill();}
        centers_.resize(shapes_.size());
        for (int id=1;id<int(shapes_.size());++id) {
            auto& p=f.pieces[id];
            p.inverseMass=1.f/float(shapes_[id].size());
            for (int i:shapes_[id]) { p.x+=i%stride; p.y+=i/stride; }
            p.x*=p.inverseMass; p.y*=p.inverseMass;
            centers_[id]={p.x,p.y};
            float inertia=0;
            for (int i:shapes_[id]) {
                const float dx=i%stride-p.x, dy=i/stride-p.y;
                const float r2=dx*dx+dy*dy;
                inertia+=r2+1.f/6.f;
                p.radius=std::max(p.radius,std::sqrt(r2));
            }
            p.inverseInertia=1.f/inertia;
        }
    }
    void impact(Frame& f,int i,int amount,int strength) const {
        const int id=f.at(i);
        if (!id || f.cracked(id)) return;
        auto& p=f.pieces[id];
        p.damage+=amount;
        if (p.damage<strength) return;
        ++f.released;
        p.age=1;
        const float kick=std::clamp(amount*.017f,.25f,.90f);
        p.vy=kick;
        p.omega=std::clamp((i%stride_-p.x)*kick*.55f*p.inverseInertia/p.inverseMass,
                           -.20f,.20f);
        p.vx=(mix(unsigned(id))&1u)?.13f:-.13f;
        f.active=true;
    }
    template<class Blocked,class Dust>
    bool step(Frame& f,int strength,Blocked blocked,Dust dust) {
        if (!f.active) return false;
        f.active=false;
        bool moved=false;
        // Propagate stress before translation. Newly cracked neighbors cannot
        // propagate again in the same tick.
        for (int id=1;id<int(shapes_.size());++id) {
            if (f.pieces[id].age!=3) continue;
            for (int i:shapes_[id]) {
                for (int j:{i-1,i+1,i-stride_,i+stride_})
                    impact(f,j,30,strength);
            }
        }
        for (int id=1;id<int(shapes_.size());++id) {
            auto& p=f.pieces[id];
            if (!p.age) continue;
            const auto& shape=shapes_[id];
            if (p.age<5) {
                if (p.age==1) dust(shape.front(),12);
                ++p.age;
                f.active=true;
                continue;
            }
            const auto center=centers_[id];
            p.vy=std::min(1.65f,p.vy+.095f);
            p.vx=std::clamp(p.vx*.997f,-1.6f,1.6f);
            p.omega=std::clamp(p.omega*.992f,-.25f,.25f);
            const float travel=std::max(std::abs(p.vx),std::abs(p.vy))+p.radius*std::abs(p.omega);
            const int steps=std::clamp(int(std::ceil(2.f*travel)),1,16);
            const float dt=1.f/steps;
            bool changed=false, supported=false, emitted=false;
            old_.resize(shape.size());
            next_.resize(shape.size());
            for (int sub=0;sub<steps;++sub) {
                // Split the axes so a blocked rotation still permits sliding.
                for (int axis=0;axis<3;++axis) {
                    Motion q=p;
                    if (axis==0) q.y+=dt*p.vy;
                    if (axis==1) q.x+=dt*p.vx;
                    if (axis==2) q.angle=std::remainder(p.angle+dt*p.omega,6.283185307f);
                    const Pose from(p,center.x,center.y),to(q,center.x,center.y);
                    bool clear=true,different=false;
                    int contacts=0;
                    for (std::size_t k=0;k<shape.size();++k) {
                        int x=shape[k]%stride_,y=shape[k]/stride_,u=x,v=y;
                        from.map(x,y); to.map(u,v);
                        old_[k]=x+stride_*y;
                        next_[k]=u+stride_*v;
                        if (x==u && y==v) continue;
                        different=true;
                        const int dx=u-x,dy=v-y;
                        const int count=std::max(std::abs(dx),std::abs(dy));
                        for (int j=1;j<=count;++j) {
                            const int sx=x+int(std::round(float(dx*j)/count));
                            const int sy=y+int(std::round(float(dy*j)/count));
                            const bool outside=sx<1 || sy<1 || sx>=stride_-1 || sy>=height_-1;
                            const int i=outside?0:sx+stride_*sy;
                            const int other=outside?0:f.owner[i];
                            if (!outside && (other==id || (!other && !blocked(i)))) continue;
                            clear=false;
                            if (axis==0 && dy>0) supported=true;
                            if (contacts++>=4) break;
                            const float speed=std::max(0.f,p.vy);
                            if (other && dy>0 && speed>.45f && !f.cracked(other))
                                impact(f,i,int(speed*90.f),strength);
                            Motion* second=other && f.pieces[other].age>=5?&f.pieces[other]:nullptr;
                            const float len=std::sqrt(float(dx*dx+dy*dy));
                            // Contact arms use the continuous pose. Rounding the
                            // contact position injects torque even on a single cell.
                            const float cx=shape[k]%stride_-center.x;
                            const float cy=shape[k]/stride_-center.y;
                            const float cs=std::cos(p.angle),sn=std::sin(p.angle);
                            const float hitX=p.x+cs*cx-sn*cy+.5f*dx/len;
                            const float hitY=p.y+sn*cx+cs*cy+.5f*dy/len;
                            contact(p,second,hitX,hitY,-dx/len,-dy/len);
                            if (!emitted && axis==0 && speed>.60f) {
                                dust(old_[k],int(std::min(60.f,speed*32.f)));
                                emitted=true;
                            }
                            break;
                        }
                    }
                    if (clear) {
                        p=q;
                        if (!different) continue;
                        for (int i:old_) f.owner[i]=0;
                        for (int i:next_) f.owner[i]=id;
                        changed=moved=true;
                    } else if (axis==2) {
                        p.omega*=.45f;
                    }
                }
            }
            if (supported && !changed) {
                p.vx*=1.f-.3f*friction_;
                p.omega*=.78f;
                if (++p.quiet>=10) p.vx=p.vy=p.omega=0;
            } else p.quiet=0;
            if (p.quiet<10) f.active=true;
        }
        if (moved) f.active=true;
        return moved;
    }
};
} // namespace Artifact::Atmosphere
