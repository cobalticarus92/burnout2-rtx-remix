#include "lights.h"
#include "cpu.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace b2 {
namespace {
std::uint64_t mix(std::uint64_t hash,std::uint64_t value) {
    hash^=value*0x9E3779B97F4A7C15ULL;hash=std::rotl(hash,29)*0xBF58476D1CE4E5B9ULL;return hash^(hash>>32);
}
// Nothing here may disturb the game, so addresses that lead nowhere read as zero.
template<class T> T read(const Memory& memory,std::uint32_t address) {
    T value{};if(const auto* bytes=memory.try_access(address,sizeof(T))) std::memcpy(&value,bytes,sizeof(T));
    return value;
}
using Float3=std::array<float,3>;
bool finite(const Float3& v) {return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && std::abs(v[0])<1e6f && std::abs(v[1])<1e6f && std::abs(v[2])<1e6f;}
float color(Float3& c) {
    const auto peak=std::max({c[0],c[1],c[2]});if(!(peak>0) || !std::isfinite(peak)) return 0;
    for(auto& v:c) v=std::max(v/peak,0.f);
    return peak;
}
// The clock and the waveforms of A1070.
float turn(const Memory& memory,float rate,float phase) {
    double time=double(read<std::int32_t>(memory,0x2FFD98))*read<float>(memory,0x598188);
    if(!read<std::uint32_t>(memory,0x598190)) time*=read<float>(memory,0x294BC4);
    const auto turns=time*rate+phase;const auto part=float(turns-std::floor(turns));return std::isfinite(part)?part:0;
}
float blink(const Memory& memory,std::uint32_t type,float rate,float phase) {
    if(!type) return 1;
    const auto part=turn(memory,rate,phase);
    switch(type) {
    case 1:return part<.5f?1.f:0.f;
    case 2:return 1-part;
    case 3:return std::abs(1-2*part);
    default:return (int(part*16)&13)==1?1.f:0.f;
    }
}
struct Group {std::uint16_t points;std::uint8_t bit;LightKind kind;std::uint32_t look;};
// Pairs of bytes in a car's model: how many light points there are, and the first of them.
constexpr std::array racer_groups{
    Group{0xCA0,0x10,LightKind::headlight,0x2C2094},Group{0xCA2,0x10,LightKind::tail,0x2C20D0},Group{0xCA4,8,LightKind::brake,0x2C210C},
    Group{0xCAA,0x20,LightKind::indicator,0x2C2184},Group{0xCAC,0x40,LightKind::indicator,0x2C2184},Group{0xCA8,0x80,LightKind::reverse,0x2C2148},
    Group{0xCB0,0,LightKind::beacon,0x2C21FC},Group{0xCAE,0,LightKind::beacon,0x2C2238},Group{0xCB2,0,LightKind::beacon,0x2C2274}};
constexpr std::array traffic_groups{
    Group{0xBC0,0,LightKind::headlight,0x2C2094},Group{0xBC2,0,LightKind::tail,0x2C2364},Group{0xBC4,2,LightKind::brake,0x2C23A0},
    Group{0xBC8,4,LightKind::indicator,0x2C23DC},Group{0xBCA,8,LightKind::indicator,0x2C23DC}};
}
void title_vehicle_lights(Cpu& cpu,Memory& memory,std::uint32_t vehicle,std::uint32_t matrix,bool traffic) {
    if(!cpu.scene_lights || !cpu.scene_lights->enabled || cpu.scene_lights->vehicles.size()>4096) return;
    // Three axes and the position, each in a row of four.
    std::array<Float3,4> frame;
    for(unsigned i=0;i<4;++i) {frame[i]=read<Float3>(memory,matrix+i*16);if(!finite(frame[i])) return;}
    const auto model=read<std::uint32_t>(memory,vehicle+(traffic?0x1A4:0xCEC));if(!model) return;
    const auto bits=traffic?read<std::uint8_t>(memory,vehicle+0x10F):read<std::uint8_t>(memory,vehicle+0xD08);
    const bool dark=read<std::uint32_t>(memory,0x4B9BEC)!=0,wrecked=traffic && read<std::uint32_t>(memory,vehicle+0x1E8);
    const auto groups=traffic?std::span<const Group>(traffic_groups):std::span<const Group>(racer_groups);
    for(const auto& group:groups) {
        const auto count=read<std::uint8_t>(memory,model+group.points),first=read<std::uint8_t>(memory,model+group.points+1);
        if(!count || count>16 || first>64) continue;
        SceneLight light;light.kind=group.kind;
        light.lit=!wrecked && (group.bit?(bits&group.bit)!=0:traffic?dark:true);
        light.color=read<Float3>(memory,group.look+0x10);if(!color(light.color)) continue;
        light.level=blink(memory,read<std::uint32_t>(memory,group.look+0x28),read<float>(memory,group.look+0x2C),read<float>(memory,group.look+0x30));
        // Clusters of bulbs become one light on each side of the car.
        struct Side {Float3 position{},direction{};unsigned count=0;std::vector<Float3> bulbs;};std::array<Side,3> sides;
        for(unsigned i=0;i<count;++i) {
            const auto point=model+(traffic?0x5C0:0xA0)+(first+i)*0x30;
            const auto position=read<Float3>(memory,point),direction=read<Float3>(memory,point+0x10);
            if(!finite(position) || !finite(direction)) continue;
            auto& side=sides[position[0]<-.1f?0:position[0]>.1f?1:2];++side.count;
            for(unsigned a=0;a<3;++a) {side.position[a]+=position[a];side.direction[a]+=direction[a];}
            auto& bulb=side.bulbs.emplace_back(frame[3]);
            for(unsigned a=0;a<3;++a) for(unsigned axis=0;axis<3;++axis) bulb[a]+=frame[axis][a]*position[axis];
        }
        for(unsigned s=0;s<sides.size();++s) {
            const auto& side=sides[s];if(!side.count) continue;
            light.position=frame[3];light.direction={};light.bulbs=side.bulbs;
            for(unsigned a=0;a<3;++a) for(unsigned axis=0;axis<3;++axis) {
                light.position[a]+=frame[axis][a]*side.position[axis]/float(side.count);light.direction[a]+=frame[axis][a]*side.direction[axis];
            }
            const auto length=std::sqrt(light.direction[0]*light.direction[0]+light.direction[1]*light.direction[1]+light.direction[2]*light.direction[2]);
            // Lamps that point sideways or nowhere follow the car itself.
            // The glow of a beacon swells and fades as its mirror turns past: here the beam itself turns.
            if(group.kind==LightKind::beacon) {
                light.direction={};light.level_changes=true;
                if(read<std::uint32_t>(memory,group.look+0x28)==3) {
                    const auto angle=float(6.283185307)*(turn(memory,read<float>(memory,group.look+0x2C),read<float>(memory,group.look+0x30))+(s==1?.5f:0.f));
                    for(unsigned a=0;a<3;++a) light.direction[a]=frame[0][a]*std::cos(angle)+frame[2][a]*std::sin(angle);
                    light.level=1;
                }
            }
            else {
                const bool ahead=group.kind==LightKind::headlight;const auto along=side.direction[2];
                if(!(length>1e-3f) || (ahead && std::abs(along)<.5f*length)) {
                    const auto sign=side.position[2]<0?-1.f:1.f;for(unsigned a=0;a<3;++a) light.direction[a]=frame[2][a]*sign;
                } else for(auto& v:light.direction) v/=length;
            }
            light.id=mix(mix(mix(traffic?0x7AFF1C:0xACE5,vehicle),group.points),s);
            cpu.scene_lights->vehicles.push_back(light);
        }
    }
}
bool title_all_around(const Cpu& cpu) {
    const auto* lights=cpu.scene_lights;return lights && lights->enabled && lights->all_around && !lights->reflecting;
}
bool title_full_traffic(const Cpu& cpu) {
    const auto* lights=cpu.scene_lights;return lights && lights->enabled && !lights->reflecting;
}
void title_reflecting(Cpu& cpu,bool active) {if(cpu.scene_lights) cpu.scene_lights->reflecting=active;}
void fixed_lights(const Memory& memory,std::vector<SceneLight>& output) {
    const bool lit=read<std::uint32_t>(memory,0x4B9BE8)!=0;
    for(const unsigned kind:{0U,3U}) { // Plain glows and flares; the others repeat them on a wet road.
        const auto pool=0x3DB18C+kind*0xA448; // Of the first player: split screen is not path traced.
        const auto records=read<std::uint32_t>(memory,pool+4),capacity=read<std::uint32_t>(memory,pool+0x14),count=read<std::uint32_t>(memory,pool+0x18);
        // The table is a ring: +1C is where the next block of the track goes, not how many there are.
        if(!records || count>capacity || count>4096) continue;
        for(unsigned i=0;i<count;++i) {
            const auto record=records+i*0x30;SceneLight light;light.lit=lit;light.overhead=kind==3;
            light.position=read<Float3>(memory,record);light.color=read<Float3>(memory,record+0x20);light.size=read<float>(memory,record+0x10);
            if(!(read<float>(memory,record+0xC)>0)) continue; // Never filled.
            if(!finite(light.position) || !std::isfinite(light.size) || light.size<=0 || light.size>100) continue;
            const auto strength=color(light.color);if(!strength) continue;
            light.level=std::min(strength/128,2.f)*blink(memory,read<std::uint32_t>(memory,record+0x2C),read<float>(memory,record+0x18),read<float>(memory,record+0x1C));
            light.level_changes=read<std::uint32_t>(memory,record+0x2C)!=0;
            light.id=0x1A3B;for(const auto v:light.position) light.id=mix(light.id,std::uint64_t(std::llround(double(v)*4)));
            output.push_back(light);
        }
    }
}
}
