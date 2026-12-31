#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <future>
#include <thread>
#include <vector>

// The boost, an ion pulse at each pipe, and the fire of a blast: animated pictures and the
// cards that show them. It works the way Burnout Paradise's effects do, a sheet of frames
// that fade into each other. The boost's look is after a picture of Burnout 3: a small
// white-hot spot, a coloured rim and a soft glow. All pictures and numbers here are OURS.
namespace b2::flame {
using V=std::array<float,3>;
inline V add(V a,V b,float k=1) {for(unsigned i=0;i<3;++i) a[i]+=b[i]*k;return a;}
inline float dot(V a,V b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline V cross(V a,V b) {return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
inline V times(V a,float k) {return {a[0]*k,a[1]*k,a[2]*k};}
inline V mixed(V a,V b,float k) {return add(times(a,1-k),b,k);}
inline float size(V a) {return std::sqrt(dot(a,a));}
inline float ease(float t) {t=std::clamp(t,0.f,1.f);return t*t*(3-2*t);}
inline float chance(std::uint32_t n) {n=(n^61)^(n>>16);n*=9;n^=n>>4;n*=0x27D4EB2D;n^=n>>15;return float(n&0xFFFFFF)/0xFFFFFF;}

inline constexpr unsigned sheet=1024,jets=8,glows=16,balls=32; // 8 jets of 128 x 256, 16 glows and 32 balls of fire of 128 x 128.
enum Kind {fireball,jet_,glow_};
// Alpha of the sheet, row by row. Every row of frames runs in a circle.
inline std::vector<std::uint8_t> picture() {
    const auto value=[](float x,float y,float z,int py,int pz,std::uint32_t salt) {
        const auto at=[&](int i,int j,int k) {return chance(std::uint32_t((i+64)*7919+((j%py+py)%py)*104729+((k%pz+pz)%pz)*1299709)+salt*15485863U);};
        const int i=int(std::floor(x)),j=int(std::floor(y)),k=int(std::floor(z));const float a=ease(x-i),b=ease(y-j),c=ease(z-k);
        const auto plane=[&](int n) {return std::lerp(std::lerp(at(i,j,n),at(i+1,j,n),a),std::lerp(at(i,j+1,n),at(i+1,j+1,n),a),b);};
        return std::lerp(plane(k),plane(k+1),c);
    };
    const auto rough=[&](float x,float y,float z,int py,int pz,std::uint32_t salt) {
        return value(x,y,z,py,pz,salt)*.55f+value(x*2,y*2,z*2,py*2,pz*2,salt+1)*.29f+value(x*4,y*4,z*4,py*4,pz*4,salt+2)*.16f;
    };
    std::vector<std::uint8_t> out(std::size_t(sheet)*sheet);
    for(unsigned y=0;y<sheet;++y) for(unsigned x=0;x<sheet;++x) {
        float shown;const float u=(x%128+.5f)/64-1;
        if(y<256) { // The pipe is at the top of its cell. Smooth, with waves running out of it.
            const float v=(y+.5f)/256,phase=float(x/128)/jets,wave=std::sin((v*3-phase)*6.2832f);
            const float half=.5f*std::pow(1-v,.7f)*(1+.1f*wave)*ease(v*14+.45f);
            shown=std::exp(-2.2f*(u/std::max(half,.02f))*(u/std::max(half,.02f)))*std::pow(1-v,1.1f)*(1+.16f*wave)*ease(v*30)*ease((1-std::abs(u))*5);
        } else if(y<512) { // A round glow that trembles a little.
            const float v=(y%128+.5f)/64-1,phase=float(x/128+(y-256)/128*8)/glows*6.2832f,r=std::hypot(u,v)*(1+.05f*std::sin(phase*3));
            shown=(.72f*std::exp(-9*r*r)+.42f*std::exp(-3.4f*r))*ease((1-r)*1.8f);
        } else { // A ball of fire.
            const unsigned n=x/128+(y-512)/128*8;const float phase=float(n)/balls,v=(y%128+.5f)/64-1,r=std::hypot(u,v);
            const float lump=rough(u*2.1f+5,v*2.1f+5,phase*6,64,6,90);
            shown=ease((1-r/.74f)*1.05f+(lump-.5f)*2.1f*std::min(r*1.6f+.25f,1.f))*ease((1-r)*5);
        }
        out[std::size_t(y)*sheet+x]=std::uint8_t(std::lround(std::clamp(shown,0.f,1.f)*255));
    }
    return out;
}
// Drawing it takes a quarter of a second, so it is begun when the program starts.
inline const std::vector<std::uint8_t>& ready_picture() {
    static const auto made=std::async(std::launch::async,picture).share();return made.get();
}
inline void prepare_picture() {std::thread([] {ready_picture();}).detach();}
struct Card {
    std::array<V,4> corner{};                   // Bottom left, top left, top right, bottom right,
    std::array<std::array<float,2>,4> uv{};      // with their places on the sheet.
    V tint{};float alpha=0;
};
// One frame fading into the next.
inline void frames(std::vector<Card>& out,std::array<V,4> corner,Kind kind,float time,V tint,float alpha) {
    if(alpha<.006f) return;
    const unsigned count=kind==jet_?jets:kind==glow_?glows:balls;time=std::fmod(time,float(count));if(time<0) time+=count;
    const unsigned first=unsigned(time)%count;const float next=time-std::floor(time);
    for(unsigned k=0;k<2;++k) {
        const unsigned n=(first+k)%count;const float part=alpha*(k?next:1-next);if(part<.004f) continue;
        const float left=float(n%8)/8,top=kind==jet_?0:(kind==glow_?.25f:.5f)+float(n/8)/8,high=kind==jet_?.25f:.125f,edge=.5f/sheet;
        Card card;card.corner=corner;card.tint=tint;card.alpha=std::min(part,1.f);
        card.uv={{{left+edge,top+high-edge},{left+edge,top+edge},{left+.125f-edge,top+edge},{left+.125f-edge,top+high-edge}}};out.push_back(card);
    }
}
struct Pipe {
    V place{},back{},up{},eye{};              // Its mouth, the way the flame goes, the car's up, and the camera.
    V color{1,.55f,.1f};
    float clock=0,age=1,fade=1,strength=1,low=0; // Seconds, seconds since lit, 1 lit to 0 gone, about 1, and 1 as the boost runs out.
    float length=.25f,width=.06f;bool lit=true;unsigned seed=0;
};
inline void burn(std::vector<Card>& out,const Pipe& p) {
    const auto look=add(p.eye,p.place,-1);const float reach=size(look);if(!(reach>.3f) || reach>150) return;
    const auto to=times(look,1/reach);
    // White-hot in the middle, then paler and full colour outwards.
    const float most=std::max({p.color[0],p.color[1],p.color[2],.05f});V full{},pale{},hot{};
    for(unsigned i=0;i<3;++i) {full[i]=p.color[i]/most;pale[i]=.45f+.55f*full[i];hot[i]=.88f+.12f*full[i];}
    // A steady quick pulse; the last of the boost stutters.
    const float beat=.5f+.5f*std::sin(p.clock*75+float(p.seed)*.6f),stutter=.5f+.5f*std::sin(p.clock*47+float(p.seed)*2)*std::sin(p.clock*29+float(p.seed));
    const float power=p.strength*(1-p.low*(.35f+.45f*stutter))*(.84f+.16f*beat),show=std::min(p.lit?1.f:p.fade*p.fade,1.f)*std::min(power,1.f);
    const float length=p.length*std::min(power,1.5f),width=p.width*(.8f+.2f*std::min(power,1.5f)),shift=float(p.seed)*5.3f;
    auto across=cross(p.back,to);const float side=size(across),flat=ease((side-.08f)/.35f);
    across=side>1e-3f?times(across,1/side):V{1,0,0};
    const auto jet=[&](float to_,float half,float time,V tint,float alpha) {
        const auto a=add(p.place,p.back,-.02f),b=add(p.place,p.back,to_);
        frames(out,{add(b,across,-half),add(a,across,-half),add(a,across,half),add(b,across,half)},jet_,time,tint,alpha*flat*show);
    };
    auto right=cross({0,1,0},to);const float level=size(right);right=level>1e-3f?times(right,1/level):V{1,0,0};const auto top=cross(to,right);
    const auto spot=[&](float along,float wide,float high,float time,V tint,float alpha) {
        // A little towards the eye, or the car cuts the glow off in a line.
        const auto at=add(add(p.place,p.back,along),to,high*.8f),x=times(right,wide),y=times(top,high);
        frames(out,{add(add(at,x,-1),y,-1),add(add(at,x,-1),y),add(add(at,x),y),add(add(at,x),y,-1)},glow_,time,tint,alpha*show);
    };
    spot(length*.2f,width*(3.6f+.5f*beat),width*(3.2f+.5f*beat),p.clock*20+shift,full,.62f);
    spot(length*.12f,width*4.6f,width*1.1f,p.clock*23+shift+3,pale,.4f); // A faint flare to the sides.
    jet(length*1.15f,width*2.2f,p.clock*60+shift,full,.8f);
    jet(length*.8f,width*1.4f,p.clock*60+shift,pale,.95f);
    // Pulses that leave the pipe one after another.
    for(unsigned i=0;i<2;++i) {
        const float way=p.clock*12+float(i)*.5f,part=way-std::floor(way),half=width*(1.5f-.8f*part);
        spot(length*(.1f+1.05f*part),half,half,p.clock*25+shift+float(i)*7,pale,.75f*(1-part)*std::min(part*6,1.f));
    }
    spot(.03f,width*2,width*1.8f,p.clock*31+shift+5,hot,.95f);
    spot(.025f,width*1.2f,width*1.1f,p.clock*37+shift+9,hot,.95f);
    // The kick as it lights.
    if(p.lit && p.age<.18f) {const float half=width*(3+16*p.age);spot(length*.2f,half,half,p.age*60,pale,.7f*(1-p.age/.18f));}
}
// A blast: fire that rolls outwards, darkens and rises, or a wreck's burning trail.
inline void blast(std::vector<Card>& out,V place,V eye,float size_,float age,bool trail) {
    const float life=age/1.1f;if(life>=1 || age<0) return;
    constexpr V hot{1,.88f,.5f},fire{1,.36f,.05f},ember{.5f,.07f,.02f},soot{.09f,.03f,.02f};
    const float swell=1-(1-life)*(1-life)*(1-life);
    for(unsigned i=0;i<(trail?6U:44U);++i) {
        const auto key=(i+1)*977+std::uint32_t(std::abs(place[0]*7+place[2]*13));
        const float turn=chance(key)*6.2832f,rise=chance(key+1),flat=std::sqrt(1-rise*rise*.8f),deep=std::sqrt(chance(key+2));
        const float half=size_*(.15f+.2f*swell)*(.7f+.6f*chance(key+3));
        // Rolls along the road, never into it, where a flat card would be cut off in a line.
        const auto at=add(place,{std::cos(turn)*flat*size_*swell*deep,std::max(size_*swell*(.05f+.85f*rise)*deep+life*life*2.5f,half*.62f-1),std::sin(turn)*flat*size_*swell*deep});
        const auto look=add(eye,at,-1);const float reach=size(look);if(!(reach>half*.6f)) continue;const auto to=times(look,1/reach);
        auto right=cross({0,1,0},to);const float level=size(right);if(!(level>1e-3f)) continue;right=times(right,1/level);const auto top=cross(to,right);
        const float spin=chance(key+4)*6.28f+(chance(key+5)-.5f)*2.4f*age;
        const auto x=times(add(times(right,std::cos(spin)),top,std::sin(spin)),half),y=times(add(times(top,std::cos(spin)),right,-std::sin(spin)),half);
        // The heart stays hot longest; the outside is ember and soot first.
        const float cool=std::clamp(life*1.5f+deep*.75f-.45f+(chance(key+7)-.5f)*.7f,0.f,1.5f);
        const auto tint=cool<.35f?mixed(hot,fire,cool/.35f):cool<.9f?mixed(fire,ember,(cool-.35f)/.55f):mixed(ember,soot,(cool-.9f)/.6f);
        frames(out,{add(add(at,x,-1),y,-1),add(add(at,x,-1),y),add(add(at,x),y),add(add(at,x),y,-1)},fireball,chance(key+6)*balls+age*26,tint,.85f*(1-life)*std::min(1.f,1.6f-life));
    }
}
}
