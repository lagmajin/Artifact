#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace Artifact::Liquid {

// Cell units, seconds, positive y down. Face samples are stored at the
// left and upper edges of each cell, with an extra row and column.
class Flip2D {
public:
    struct Particle { float x, y, u, v; };
private:
    struct Face { float speed{}, weight{}, before{}; };
    struct Node { Face u, v; float density{}; bool fluid{}; };
    int w_{}, h_{}, stride_{};
    std::vector<Node> nodes_;
    std::vector<unsigned char> solid_;
    std::vector<Particle> particles_;
    std::vector<int> active_;
    int index(int x, int y) const { return x + y * stride_; }
    bool blocked(int x, int y) const {
        return x < 0 || y < 0 || x >= w_ || y >= h_ || solid_[index(x,y)];
    }
    template<class F>
    void stencil(float x, float y, F op) {
        x = std::clamp(x, 0.f, float(w_) - 0.001f);
        y = std::clamp(y, 0.f, float(h_) - 0.001f);
        const int ix = int(x), iy = int(y), i = index(ix,iy);
        const float a = x - ix, b = y - iy;
        op(nodes_[i], (1-a)*(1-b));
        op(nodes_[i+1], a*(1-b));
        op(nodes_[i+stride_], (1-a)*b);
        op(nodes_[i+stride_+1], a*b);
    }
    void scatter() {
        std::fill(nodes_.begin(), nodes_.end(), Node{});
        active_.clear();
        for (const auto& p : particles_) {
            const int i = index(int(p.x), int(p.y));
            if (!nodes_[i].fluid) {
                nodes_[i].fluid = true;
                active_.push_back(i);
            }
            stencil(p.x,p.y-.5f,[&](Node& n,float a){
                n.u.speed += a*p.u; n.u.weight += a;
            });
            stencil(p.x-.5f,p.y,[&](Node& n,float a){
                n.v.speed += a*p.v; n.v.weight += a;
            });
            stencil(p.x-.5f,p.y-.5f,[](Node& n,float a){ n.density += a; });
        }
        for (auto& n : nodes_) {
            for (auto* f : {&n.u,&n.v}) {
                if (f->weight > 0) f->speed /= f->weight;
                f->before = f->speed;
            }
        }
    }
    struct Cell { int i; float l,r,t,b,scale,expansion; };
    std::vector<Cell> cells_;
    // Store one scalar correction per cell instead of writing four face
    // velocities on every SOR sweep. The zero halo represents exterior air.
    struct Equation { int center; float rhs, coefficient; };
    std::vector<Equation> equations_;
    std::vector<float> pressure_;
    int sweeps_{};
    struct Block {
        float rhs{}, diagonal{}, left{}, right{}, up{}, down{};
        unsigned mask{};
    };
    std::vector<Block> blocks_;
    std::vector<float> correction_;
    std::vector<int> blockIds_;
    std::vector<int> activeBlocks_;

    // Two-level Galerkin correction. P copies a block value to its fluid
    // children. P^T sums residuals. Internal faces cancel in P^T A P.
    void correctLowFrequencies(int pitch) {
        const int coarsePitch=(w_+1)/2+2;
        const auto size=std::size_t(coarsePitch)*((h_+1)/2+2);
        blocks_.assign(size,{});
        correction_.assign(size,0.f);
        blockIds_.resize(cells_.size());
        activeBlocks_.clear();
        for (std::size_t j=0;j<cells_.size();++j) {
            const auto& eq=equations_[j];
            const auto& c=cells_[j];
            const int x=c.i%stride_, y=c.i/stride_;
            const int id=1+x/2+(1+y/2)*coarsePitch;
            blockIds_[j]=id;
            auto& b=blocks_[id];
            b.mask|=1u<<((x&1)+2*(y&1));
            const float* p=pressure_.data()+eq.center;
            const float degree=c.l+c.r+c.t+c.b;
            b.rhs+=eq.rhs+p[-1]+p[1]+p[-pitch]+p[pitch]-degree*(*p);
            b.diagonal+=degree;
        }
        for (int i=coarsePitch;i<int(size)-coarsePitch;++i) {
            auto& b=blocks_[i];
            const unsigned m=b.mask;
            if (!m) continue;
            // Bits 0,1 are top left/right and 2,3 bottom left/right.
            // Count internal and crossing edges from occupancy alone.
            const auto pairs=[](unsigned bits) {
                return int((bits&1u)+((bits>>1)&1u)+((bits>>2)&1u)+((bits>>3)&1u));
            };
            b.diagonal-=2.f*(pairs(m&(m>>1)&5u)+pairs(m&(m>>2)));
            b.left=float(pairs(m&5u&(blocks_[i-1].mask>>1)));
            b.right=float(pairs(m&10u&(blocks_[i+1].mask<<1)));
            b.up=float(pairs(m&(blocks_[i-coarsePitch].mask>>2)));
            b.down=float(pairs(m&(blocks_[i+coarsePitch].mask<<2)));
            // Opposite corners alone are separate fluid components.
            if (b.diagonal<=0 || b.mask==6 || b.mask==9) continue;
            b.diagonal=1.72f/b.diagonal;
            activeBlocks_.push_back(i);
        }
        for (int k=0;k<16;++k) {
            for (int i:activeBlocks_) {
                const auto& b=blocks_[i];
                auto* q=correction_.data()+i;
                const float sum=b.left*q[-1]+b.right*q[1]+
                                b.up*q[-coarsePitch]+b.down*q[coarsePitch];
                *q=(b.rhs+sum)*b.diagonal-.72f*(*q);
            }
        }
        for (std::size_t j=0;j<cells_.size();++j)
            pressure_[equations_[j].center]+=correction_[blockIds_[j]];
    }
    void project(int iterations) {
        cells_.clear();
        for (int i : active_) {
            const int x = i % stride_, y = i / stride_;
            const float l = !blocked(x-1,y), r = !blocked(x+1,y);
            const float t = !blocked(x,y-1), b = !blocked(x,y+1);
            if (!l) nodes_[i].u.speed = 0;
            if (!r) nodes_[i+1].u.speed = 0;
            if (!t) nodes_[i].v.speed = 0;
            if (!b) nodes_[i+stride_].v.speed = 0;
            if (l+r+t+b > 0)
                cells_.push_back({i,l,r,t,b,1.65f/(l+r+t+b),
                    std::min(3.f, 1.4f*std::max(0.f,nodes_[i].density-4.f))});
        }
        const int pitch = w_+2;
        pressure_.assign(std::size_t(pitch)*(h_+2),0.f);
        equations_.clear();
        // Assemble only after all solid faces have been set to zero.
        for (const auto& c : cells_) {
            const int i=c.i;
            const float div=nodes_[i+1].u.speed-nodes_[i].u.speed+
                            nodes_[i+stride_].v.speed-nodes_[i].v.speed;
            equations_.push_back({i+i/stride_+pitch+1,c.expansion-div,c.scale});
        }
        sweeps_=0;
        const bool twoLevel=iterations>=28 && cells_.size()>=1024;
        const int limit=twoLevel ? iterations-16 : iterations;
        for (int k=0;k<limit;++k) {
            if (twoLevel && k==2) correctLowFrequencies(pitch);
            for (const auto& eq:equations_) {
                float* p=pressure_.data()+eq.center;
                const float sum=p[-1]+p[1]+p[-pitch]+p[pitch];
                *p=(eq.rhs+sum)*eq.coefficient-.65f*(*p);
            }
            ++sweeps_;
            // Bound the worst remaining divergence error, in cells/second.
            if ((k==7 || k==15) && k+1<limit) {
                bool converged=true;
                for (const auto& eq:equations_) {
                    const float* p=pressure_.data()+eq.center;
                    const float residual=eq.rhs+p[-1]+p[1]+p[-pitch]+p[pitch]
                                        -(*p)*(1.65f/eq.coefficient);
                    if (std::abs(residual)>.005f) { converged=false; break; }
                }
                if (converged) break;
            }
        }
        for (std::size_t j=0;j<cells_.size();++j) {
            const Cell& c=cells_[j];
            const float p=pressure_[equations_[j].center];
            nodes_[c.i].u.speed-=c.l*p;
            nodes_[c.i+1].u.speed+=c.r*p;
            nodes_[c.i].v.speed-=c.t*p;
            nodes_[c.i+stride_].v.speed+=c.b*p;
        }
    }
    float gather(float x,float y,Face Node::*member,float velocity,float flip) {
        float pic=0, change=0, total=0;
        stencil(x,y,[&](Node& n,float a){
            const auto& f = n.*member;
            if (f.weight <= 0) return;
            pic += a*f.speed;
            change += a*(f.speed-f.before);
            total += a;
        });
        return total > 0 ? ((1-flip)*pic + flip*change)/total + flip*velocity : velocity;
    }
    std::vector<int> first_, next_;
    void separate() {
        // A short-range symmetric correction prevents multiple particles from
        // collapsing onto one streamline. Build bins from pre-correction positions.
        // A half-cell bin exceeds the .465 interaction radius. A one-bin
        // halo keeps the 3x3 lookup in bounds without per-particle clamps.
        const int bins=2*w_+2;
        first_.assign(std::size_t(bins)*(2*h_+2), -1);
        next_.resize(particles_.size());
        for (int i=0; i<int(particles_.size()); ++i) {
            const auto& p=particles_[i];
            const int bin=1+int(2*p.x)+(1+int(2*p.y))*bins;
            next_[i]=first_[bin];
            first_[bin]=i;
        }
        constexpr float d=.465f;
        for (int i=0; i<int(particles_.size()); ++i) {
            auto& p=particles_[i];
            const int x=int(2*p.x), y=int(2*p.y);
            for (int by=y;by<=y+2;++by)
                for (int bx=x;bx<=x+2;++bx)
                    for (int j=first_[by*bins+bx];j>i;j=next_[j]) {
                        auto& q=particles_[j];
                        float dx=p.x-q.x, dy=p.y-q.y;
                        const float r2=dx*dx+dy*dy;
                        if (r2>=d*d || r2<1.e-12f) continue;
                        const float k=.42f*(d/std::sqrt(r2)-1.f);
                        dx*=k; dy*=k;
                        if (!blocked(int(std::floor(p.x+dx)),int(std::floor(p.y+dy)))) {
                            p.x+=dx; p.y+=dy;
                        }
                        if (!blocked(int(std::floor(q.x-dx)),int(std::floor(q.y-dy)))) {
                            q.x-=dx; q.y-=dy;
                        }
                    }
        }
    }
    void move(Particle& p,float dt) {
        // Bound travel per collision check, including at one-cell thin walls.
        const int steps = std::max(1,int(std::ceil(dt*std::max(std::abs(p.u),std::abs(p.v))*2)));
        const float d = dt/steps;
        for (int k=0;k<steps;++k) {
            const float x = p.x+d*p.u, y = p.y+d*p.v;
            if (blocked(int(std::floor(x)),int(p.y))) p.u=0;
            else p.x=x;
            if (blocked(int(p.x),int(std::floor(y)))) p.v=0;
            else p.y=y;
        }
    }
public:
    template<class Water, class Obstacle>
    void reset(int w,int h,Water water,Obstacle solid) {
        sweeps_=0;
        w_=std::max(1,w); h_=std::max(1,h); stride_=w_+1;
        nodes_.resize(std::size_t(stride_)*(h_+1));
        solid_.assign(nodes_.size(),0);
        particles_.clear();
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            solid_[index(x,y)]=solid(x,y);
            if (blocked(x,y) || !water(x,y)) continue;
            addWater(x,y);
        }
    }
    void addWater(int x,int y) {
        if (blocked(x,y)) return;
        for (float b : {.25f,.75f}) for (float a : {.25f,.75f})
            particles_.push_back({x+a,y+b,0,0});
    }
    friend class Playback;
    void step(float dt, int iterations=28, float flip=.95f) {
        sweeps_=0;
        if (particles_.empty() || !(dt>0) || !std::isfinite(dt)) return;
        flip=std::clamp(flip,0.f,1.f);
        const float gravity = 2.6f*h_;
        for (auto& p:particles_) p.v += gravity*dt;
        scatter();
        project(iterations);
        for (auto& p:particles_) {
            p.u=gather(p.x,p.y-.5f,&Node::u,p.u,flip);
            p.v=gather(p.x-.5f,p.y,&Node::v,p.v,flip);
            move(p,dt);
        }
        separate();
    }
    const auto& particles() const { return particles_; }
    int lastPressureSweeps() const { return sweeps_; }
    int width() const { return w_; }
    int height() const { return h_; }
    bool isSolid(int x,int y) const { return blocked(x,y); }
};

// Use integer ticks instead of accumulating frame durations. Cache particles
// only: scatter reconstructs the grid and the spatial bins on the next tick.
class Playback {
    struct Snapshot {
        long long tick;
        std::vector<Flip2D::Particle> particles;
    };
    Flip2D solver_;
    std::vector<Snapshot> history_;
    long long tick_{};
    std::size_t limit_{};
public:
    const Flip2D& solver() const { return solver_; }

    template<class Water, class Obstacle>
    void reset(int width, int height, Water water, Obstacle obstacle) {
        solver_.reset(width,height,water,obstacle);
        history_.clear();
        tick_=0;
        const auto bytes=std::max<std::size_t>(1,solver_.particles().size()*sizeof(Flip2D::Particle));
        limit_=std::clamp<std::size_t>((24u*1024u*1024u)/bytes,1,9);
        history_.push_back({0,solver_.particles()});
    }

    void seek(long long target) {
        if (history_.empty() || solver_.particles().empty()) return;
        target=std::max(0LL,target);
        if (target==tick_) return;
        const Snapshot* best=&history_.front();
        for (const auto& s:history_)
            if (s.tick<=target && s.tick>best->tick) best=&s;
        if (target<tick_ || best->tick>tick_) {
            solver_.particles_=best->particles;
            tick_=best->tick;
        }
        while (tick_<target) {
            solver_.step(1.f/120.f);
            ++tick_;
            if (tick_%60!=0 || limit_==1 || tick_<=history_.back().tick) continue;
            if (history_.size()==limit_) history_.erase(history_.begin()+1);
            history_.push_back({tick_,solver_.particles()});
        }
    }
};
} // namespace Artifact::Liquid
