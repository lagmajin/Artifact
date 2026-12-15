#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace Artifact::Atmosphere {
// Cell-centred Neumann Poisson solve. Input arrays include one zero halo.
class SmokePressure {
    using Field=std::vector<float>;
    Field rhs_, correction_, diagonal_;
public:
    static bool eligible(int w,int h,const std::vector<unsigned char>& solid) {
        if (w<64 || h<64 || (w&1) || (h&1)) return false;
        for(int y=1;y<=h;++y) {
            const auto row=solid.begin()+y*(w+2)+1;
            if(std::find(row,row+w,1)!=row+w) return false;
        }
        return true;
    }
    void solve(int w,int h,const Field& b,const Field& factor,Field& p,bool twoGrid) {
        const int s=w+2;
        p.assign(b.size(),0.f);
        auto smooth=[&](int passes) {
            for(int pass=0;pass<passes;++pass) {
                float peak=0;
                for(int y=1;y<=h;++y) for(int x=1;x<=w;++x) {
                    const int i=y*s+x;
                    const float sum=b[i]+p[i-1]+p[i+1]+p[i-s]+p[i+s];
                    const float next=twoGrid?sum*(factor[i]*(1.f/1.58f)):sum*factor[i]-.58f*p[i];
                    peak=std::max(peak,std::abs(next-p[i]));
                    p[i]=next;
                }
                if(peak<.000395f) return true;
            }
            return false;
        };
        if(!twoGrid) { smooth(16); return; }
        if(smooth(4)) return;
        const int W=w/2,H=h/2,S=W+2;
        rhs_.resize(S*(H+2));
        correction_.assign(rhs_.size(),0.f);
        diagonal_.resize(rhs_.size());
        auto residual=[&](int i) {
            return b[i]+p[i-1]+p[i+1]+p[i-s]+p[i+s]-(1.58f/factor[i])*p[i];
        };
        for(int y=1;y<=H;++y) for(int x=1;x<=W;++x) {
            const int j=y*S+x,i=(2*y-1)*s+2*x-1;
            // Four times the block mean accounts for doubled spacing.
            rhs_[j]=residual(i)+residual(i+1)+residual(i+s)+residual(i+s+1);
            diagonal_[j]=1.55f/(4-(x==1)-(x==W)-(y==1)-(y==H));
        }
        auto& c=correction_;
        for(int pass=0;pass<12;++pass)
            for(int y=1;y<=H;++y) for(int x=1;x<=W;++x) {
                const int j=y*S+x;
                c[j]=(rhs_[j]+c[j-1]+c[j+1]+c[j-S]+c[j+S])*diagonal_[j]-.55f*c[j];
            }
        // Replicate boundary values for bilinear prolongation.
        for(int y=1;y<=H;++y) {
            c[y*S]=c[y*S+1]; c[y*S+W+1]=c[y*S+W];
        }
        std::copy_n(c.data()+S,S,c.data());
        std::copy_n(c.data()+H*S,S,c.data()+(H+1)*S);
        for(int y=1;y<=h;++y) for(int x=1;x<=w;++x) {
            const int j=((y+1)/2)*S+(x+1)/2, dx=(x&1)?-1:1,dy=(y&1)?-S:S;
            p[y*s+x]+=(9*c[j]+3*(c[j+dx]+c[j+dy])+c[j+dx+dy])*.0625f;
        }
        smooth(5);
    }
};
}
