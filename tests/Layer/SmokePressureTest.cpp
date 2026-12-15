#include "../../src/Layer/Fluid/SmokePressure.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
using Artifact::Atmosphere::SmokePressure;
int main(){
    constexpr int w=256,h=192,s=w+2,n=s*(h+2);
    std::vector<float> b(n),factor(n),p;
    std::vector<unsigned char> solid(n);
    assert(SmokePressure::eligible(w,h,solid));
    solid[s*10+11]=1;
    assert(!SmokePressure::eligible(w,h,solid));
    assert(!SmokePressure::eligible(w-1,h,solid));
    SmokePressure solver;
    for(int mode:{0,1,2}){
        for(int y=1;y<=h;++y) for(int x=1;x<=w;++x){
            const int i=y*s+x;
            factor[i]=1.58f/(4-(x==1)-(x==w)-(y==1)-(y==h));
            float flux=mode==0?std::sin(x*.034f)*std::cos(y*.046f):
                       mode==1?float(x==w/2 && y==h/2):std::sin(x*1.7f+y*2.8f);
            if(x<w){b[i]+=flux;b[i+1]-=flux;}
        }
        double baseline=0;
        for(bool mg:{false,true}){
            auto t=std::chrono::steady_clock::now();
            for(int k=0;k<30;++k) solver.solve(w,h,b,factor,p,mg);
            auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count()/30;
            double r=0,initial=0;
            for(int y=1;y<=h;++y) for(int x=1;x<=w;++x){
                const int i=y*s+x;
                double e=b[i]+p[i-1]+p[i+1]+p[i-s]+p[i+s]-(4-(x==1)-(x==w)-(y==1)-(y==h))*p[i];
                r+=e*e;initial+=b[i]*b[i];
            }
            assert(r<initial);
            if(mg) assert(r<baseline); else baseline=r;
            std::printf("%d %d %.4f ms relative residual %.7f\n",mode,mg,ms,std::sqrt(r/initial));
        }
        std::fill(b.begin(),b.end(),0.f);
    }
}
