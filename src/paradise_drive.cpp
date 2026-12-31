#include "paradise_drive.h"
#include "cpu.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <fstream>
#include <numbers>
#include <sstream>

// Joins the Paradise car (paradise_car.cpp) to Burnout 2's. The original tyre
// model (62360) still runs, because sounds, smoke, wheel spin and the gearbox
// hang off it; only the force and torque it adds are replaced. Roads, walls,
// springs and crashes stay the original's.
namespace b2 {
namespace {
constexpr float mph=.44704f,degrees=std::numbers::pi_v<float>/180;
using Vector=std::array<float,3>;
Vector operator+(Vector a,Vector b) {return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
Vector operator-(Vector a,Vector b) {return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
Vector operator*(Vector a,float s) {return {a[0]*s,a[1]*s,a[2]*s};}
float real(const Memory& memory,std::uint32_t at) {return std::bit_cast<float>(memory.load<std::uint32_t>(at));}
void real_to(Memory& memory,std::uint32_t at,float value) {memory.store<std::uint32_t>(at,std::bit_cast<std::uint32_t>(value));}
float dot(Vector a,Vector b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
Vector cross(Vector a,Vector b) {return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
float length(Vector a) {return std::sqrt(dot(a,a));}
Vector load(const Memory& memory,std::uint32_t at) {return {real(memory,at),real(memory,at+4),real(memory,at+8)};}
void store(Memory& memory,std::uint32_t at,Vector v) {for(unsigned i=0;i<3;++i) real_to(memory,at+i*4,v[i]);}
float approach(float value,float target,float step) {return value+std::clamp(target-value,-step,step);}
bool finite(Vector v) {return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);}
bool demo(const Memory& memory) {return memory.load<std::uint32_t>(0x2FFD74)!=0;}
// 2FE370 and 2FE374 are the two player slots; CC4 is 1 for a human.
int human(const Memory& memory,std::uint32_t racer) {
    if(!racer || memory.load<std::uint32_t>(racer+0xCC4)!=1) return -1;
    if(racer==memory.load<std::uint32_t>(0x2FE370)) return 0;
    return racer==memory.load<std::uint32_t>(0x2FE374)?1:-1;
}
// After the finish the title's computer driver takes the player's car (7F4E0).
bool finished(const Memory& memory,std::uint32_t racer) {return memory.load<std::uint32_t>(racer+0x38)!=0;}
ParadiseDrive::Player& player(ParadiseDrive& drive,int index,std::uint32_t racer) {
    auto& result=drive.players[unsigned(index)];
    if(result.racer!=racer) {result={};result.racer=racer;}
    return result;
}
#include "paradise_cars.inc"
// Heavy cars take more: Paradise's weight of each car against 1500 kg (OURS).
float rage_hurt(const DriveTuning& t,const Memory& memory,std::uint32_t racer) {
    const auto car=memory.load<std::uint32_t>(racer+4);const float mass=car<car_numbers.size()?car_numbers[car][0]:0;
    if(!(mass>0)) return 1;
    return std::lerp(1.f,std::clamp(1500/mass,.7f,1.35f),std::clamp(t.rage_weight,0.f,1.f));
}
// The numbers for this car: a Paradise car like it, except for what the player
// has changed in the tuning file.
const DriveTuning& numbers(const ParadiseDrive& drive,ParadiseDrive::Player& p,const Memory& memory) {
    if(drive.tuning.own_car_numbers<=0) return drive.tuning;
    const auto kind=memory.load<std::uint32_t>(p.racer+4);
    if(p.kind!=kind || p.generation!=drive.generation) {
        p.kind=kind;p.generation=drive.generation;p.own=drive.tuning;const DriveTuning defaults;
        if(kind<car_numbers.size()) for(unsigned i=0;i<std::size(car_fields);++i) {
            const auto field=car_fields[i];
            if(p.own.*field==defaults.*field) p.own.*field=car_numbers[kind][i];
        }
        // Its Paradise car's front tyres let go in a hard turn, and more so on the gas.
        if(kind==3 && drive.tuning.roadster_turn_in>0) {
            if(drive.tuning.front_side_floor==defaults.front_side_floor) p.own.front_side_floor=1.4f;
            if(drive.tuning.weight_ahead==defaults.weight_ahead) p.own.weight_ahead=.2f;
        }
    }
    return p.own;
}
// Burnout 2's car hangs on four real springs (65970): body+B8C stiffness, +B90
// damping, +B94 length. Paradise gives how far they sink under the car's weight.
// The length is moved so that the car stands as high as before.
void set_springs(ParadiseDrive& drive,int index,Memory& memory,std::uint32_t body,const DriveTuning& t,float share) {
    auto& s=drive.springs[unsigned(index)];const Vector now=load(memory,body+0xB8C);
    const bool ours=s.body==body && now==s.written;
    if(share<=0) {if(ours) store(memory,body+0xB8C,s.kept);s={};return;}
    if(!ours) s={body,now,now};
    const float gravity=std::abs(real(memory,0x4F08F4)),quarter=real(memory,body+0x130)*.25f,g=gravity>1 && gravity<40?gravity:9.81f;
    if(!(s.kept[0]>1000 && s.kept[0]<1e6f && s.kept[1]>=0 && s.kept[2]>.02f && s.kept[2]<2 && quarter>50)) {s={};return;}
    share=std::min(share,1.f);
    const float stiff=std::lerp(s.kept[0],std::min(quarter*9.81f/std::max(t.body_spring,.03f),s.kept[0]),share);
    // Paradise's own damping only works with the rest of its weight model; on these
    // springs it left the car bobbing. So: a share of what stops them dead.
    const float damp=std::max(std::lerp(s.kept[1],t.body_damping*quarter,share),2*std::clamp(t.spring_settle,.1f,1.2f)*std::sqrt(stiff*quarter));
    const Vector wanted{stiff,damp,s.kept[2]+quarter*g*(1/stiff-1/s.kept[0])};
    if(!finite(wanted)) return;
    s.written=wanted;store(memory,body+0xB8C,wanted);
}
// An anti-roll bar on each axle: a wheel pushed up further than its partner twists
// the bar, which lifts that side of the car and presses down the other.
void anti_roll(const DriveTuning& t,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    const auto matrix=memory.load<std::uint32_t>(body+0x10);const auto ahead=load(memory,matrix+0x20);
    const float mass=real(memory,body+0x130),inverse=dot(Vector{dot(load(memory,body+0x180),ahead),dot(load(memory,body+0x190),ahead),dot(load(memory,body+0x1A0),ahead)},ahead);
    const float own=p.own_spring>1000 && p.own_spring<1e6f?p.own_spring:60000;
    float total=0;
    for(unsigned axle=0;axle<2;++axle) {
        // +8B4 is how high the wheel sits in the car, +8AC whether it is on the ground.
        std::array<float,2> high{},out{};bool down=t.anti_roll>0 && mass>0 && inverse>1e-7f && std::isfinite(inverse);
        for(unsigned i=0;i<2;++i) {
            const auto at=(axle*2+i)*0x84,wheel=memory.load<std::uint32_t>(body+0xBB8+(axle*2+i)*4);
            down=down && wheel && memory.load<std::uint32_t>(body+0x8AC+at) && memory.load<std::uint32_t>(body+0x8BC+at)!=2;
            if(down) {high[i]=real(memory,body+0x8B4+at);out[i]=real(memory,wheel+0x30);}
        }
        const float half=std::abs(out[0]-out[1])*.5f,twist=out[0]>out[1]?high[0]-high[1]:high[1]-high[0];
        if(!down || !(half>.3f && half<1.5f) || !(std::abs(twist)<1)) {p.twisted[axle]=false;continue;}
        const float rate=p.twisted[axle]?std::clamp((twist-p.twist[axle])/dt,-4.f,4.f):0;
        p.twist[axle]=twist;p.twisted[axle]=true;
        // Two springs resist a roll with spring * half * twist, so this adds as much again.
        const float bar=own*half*t.anti_roll,quiet=t.anti_roll_settle*std::sqrt(bar*2*half/(inverse*2));
        // Never more than would lift the inner wheels.
        total+=std::clamp(bar*twist+quiet*rate,-mass*2.5f*half,mass*2.5f*half);
    }
    if(total!=0 && std::isfinite(total)) store(memory,body+0xC0,load(memory,body+0xC0)+ahead*total);
}
constexpr float quick_stick=2;
// The original moves the stick at most body+D58 per step (60BC3) before anything
// steers by it. Paradise eases it in by its own rule, so ours has to see it raw.
void free_stick(ParadiseDrive& drive,int index,Memory& memory,std::uint32_t body,bool free) {
    auto& kept=drive.sticks[unsigned(index)];
    const float now=real(memory,body+0xD58);
    if(free) {
        if(now!=quick_stick) {kept={body,now};real_to(memory,body+0xD58,quick_stick);}
    } else if(kept.body==body) {
        if(now==quick_stick) real_to(memory,body+0xD58,kept.step);
        kept={};
    }
}
void leave_drift(ParadiseDrive::Player& p) {p.car.leave_drift();p.drifting=false;}
// Racer+608 is the boost bar. While boosting (+C) new boost goes to the next bar
// (+4), exactly as the original's own rewards do (79690).
float give_boost(Memory& memory,std::uint32_t racer,float amount) { // Returns what did not fit.
    const auto bar=racer+0x608,into=memory.load<std::uint32_t>(bar+0xC)?bar+4:bar;
    const float now=real(memory,into)+amount;
    real_to(memory,into,std::clamp(now,0.f,100.f));return std::max(now-100,0.f);
}
void earn(ParadiseDrive::Player& p,Memory& memory,float amount) {
    p.spare=std::min(p.spare+give_boost(memory,p.racer,amount),float(p.spare_bars)*100);
}
void say(ParadiseDrive& drive,const ParadiseDrive::Player& p,std::string text) {if(drive.messages.size()<8) drive.messages.push_back({std::move(text),unsigned(&p-drive.players.data())});}
void award(ParadiseDrive& drive,ParadiseDrive::Player& p,Memory& memory,ParadiseDrive::Rival& rival) {
    const auto& t=drive.tuning;
    p.chain=p.since_takedown<=t.chain_window?p.chain+1:1;p.since_takedown=0;
    if(t.grow_boost>0 && p.spare_bars<3) {++p.spare_bars;drive.bar_text="Boost Bar x"+std::to_string(p.spare_bars+1)+"!";drive.bar_player=unsigned(&p-drive.players.data());}
    drive.bar_wait=0;
    earn(p,memory,t.takedown_boost);
    if(drive.raging(memory) && !drive.event.over) drive.count_takedown(memory);
    if(t.grow_boost>0) p.spare=float(p.spare_bars)*100;
    if(t.rush_seconds>0) p.rush=std::min(t.rush_seconds+.5f*float(p.chain-1),std::max(t.rush_seconds,5.f));
    p.kick=.4f;
    if(const auto body=memory.load<std::uint32_t>(p.racer+8)) drive.effect(3,p.racer,load(memory,memory.load<std::uint32_t>(body+0x10)+0x30),40);
    constexpr const char* counts[]={"Double Takedown!","Triple Takedown!","Quadruple Takedown!","Quintuple Takedown!"};
    const bool revenge=rival.revenge;
    std::string text=rival.revenge?"Revenge Takedown!":rival.how?rival.how:"Takedown!";
    if(p.chain>5) text="Takedown Spree x"+std::to_string(p.chain)+"!";
    else if(p.chain>1) text=counts[p.chain-2];
    say(drive,p,std::move(text));rival.revenge=false;rival.how=nullptr;
    // The burst of flame Burnout 2 made for its burning words, higher with each one in a chain.
    using enum ParadiseDrive::Sample;
    drive.cue(ignite,.45f,std::min(1+.08f*float(p.chain-1),1.4f));
    if(p.chain>1) drive.cue(perfect_lap,.35f,std::min(1+.06f*float(p.chain-2),1.3f),.3f);
    if(t.safe_seconds>0) p.safe=t.safe_seconds+(drive.takedown_camera?t.takedown_camera_seconds:0);
    drive.hiding=true;drive.hidden_for=0;
    if(drive.takedown_camera && !drive.takedown.victim) {drive.takedown={rival.racer,0,0,1,true};drive.takedown.revenge=revenge;drive.takedown.chain=p.chain;}
}
void turn_body(Memory&,std::uint32_t,Vector,float);
void shaken(ParadiseDrive&,ParadiseDrive::Player&,float,float);
bool slow_motion(const Memory&);
void takedown_clock(ParadiseDrive& drive,ParadiseDrive::Player& p,Memory& memory,float dt) {
    // The time for a chain waits while you are looking at a wreck.
    const bool own=&p==drive.players.data(),watching=own && drive.takedown.victim;
    if(!watching) p.since_takedown+=dt;
    p.slammed+=dt;p.prey=0;p.quiet=std::max(0.f,p.quiet-dt);
    if(p.safe>0) {
        p.safe=std::max(0.f,p.safe-dt);
        // The title's own protection, as after a crash: it counts this down itself.
        if(const auto body=memory.load<std::uint32_t>(p.racer+8);body && real(memory,body+0xE58)<p.safe) real_to(memory,body+0xE58,p.safe);
    }
    for(auto& rival:p.rivals) if(rival.racer) {
        rival.slam+=dt;rival.contact+=dt;rival.rubbed+=dt;rival.wall+=dt;rival.last_slam+=dt;rival.knock_age+=dt;
        rival.near_age+=dt;rival.crashed+=dt;rival.wobble+=dt;rival.traffic+=dt;rival.grudge=std::max(0.f,rival.grudge-dt);
        rival.weak=std::max(0.f,rival.weak-dt);rival.next_attack-=rival.grudge>0?dt*2:dt;
        if(rival.last_slam>10) rival.slams=0;
        if(rival.clear>=0 && (rival.clear-=dt)<0) {rival.clear=-1;rival.slam=1000;award(drive,p,memory,rival);}
        rival.puff-=dt;
        const auto b=memory.load<std::uint32_t>(rival.racer+8);const auto m=b?memory.load<std::uint32_t>(b+0x10):0;if(!m) continue;
        const auto at=load(memory,m+0x30);const bool crashed=memory.load<std::uint32_t>(rival.racer+0xCD0)!=0;
        if(rival.struck && crashed) {
            // Yours, and the title has just begun its crash: this is the moment to show.
            rival.struck=false;rival.trail=1.6f;const auto& t=drive.tuning;const float mass=real(memory,b+0x130);
            const auto now=load(memory,b+0x60),nose=load(memory,m+0x20);const auto me=memory.load<std::uint32_t>(p.racer+8);
            const auto gap=at-load(memory,memory.load<std::uint32_t>(me+0x10)+0x30);
            const float rise=std::max(t.wreck_launch-now[1],0.f),way=dot(gap,load(memory,m))<0?1.f:-1.f;
            if(mass>0 && std::isfinite(rise)) store(memory,b+0x80,load(memory,b+0x80)+Vector{0,mass*std::min(rise,t.wreck_launch),0});
            const float roll=t.wreck_roll-dot(load(memory,b+0xD0),nose)*way;
            if(std::isfinite(roll) && roll>0) turn_body(memory,b,nose,way*std::min(roll,t.wreck_roll));
            drive.effect(3,p.racer,at,60);
            // Heard for takedowns only: the deepest crash played low, metal tearing, and a slow rush of
            // air that swells into the words.
            using enum ParadiseDrive::Sample;
            std::erase_if(drive.cues,[](const auto& cue) {return cue.sample==timer_end;});
            drive.cue(deep_impact,.55f,.6f);drive.cue(tearing,.2f,.85f,.05f);drive.cue(swoosh,.15f,.6f); // Together just under full scale.
            if(own && t.wreck_fire>0 && finite(at) && drive.bursts.size()<12) drive.bursts.push_back({at+Vector{0,.5f,0},0,(p.chain && p.since_takedown<=t.chain_window?3.2f:2.4f)*std::min(t.wreck_fire,3.f)});
            if(length(gap)<12) shaken(drive,p,.75f,dot(gap,load(memory,memory.load<std::uint32_t>(me+0x10)))>0?1.f:-1.f);
            // Time slows on the hit itself, not half a second after it.
            const auto second=memory.load<std::uint32_t>(0x2FE374);
            if(own && rival.clear>=0 && drive.takedown_camera && !watching && (!second || human(memory,second)<0) && !slow_motion(memory) && !memory.load<std::uint32_t>(0x598194)) {
                memory.store<std::uint32_t>(0x598194,1);drive.slowed=true;
            }
        }
        if(!crashed) rival.trail=0;
        const bool prey=!crashed && rival.weak>.3f && drive.tuning.finish_cue>0;
        if(prey && length(at-load(memory,memory.load<std::uint32_t>(memory.load<std::uint32_t>(p.racer+8)+0x10)+0x30))<35) p.prey=std::max(p.prey,rival.weak);
        // Two quick rising beeps as it becomes ready, just after the hit that did it.
        if(!prey) rival.called=false;
        else if(p.prey>0 && !rival.called) {
            rival.called=true;
            if(p.quiet<=0) {p.quiet=1.5f;drive.cue(ParadiseDrive::Sample::timer_end,.7f,1,.15f);drive.cue(ParadiseDrive::Sample::timer_end,.7f,1.35f,.27f);}
        }
        rival.trail=std::max(0.f,rival.trail-dt);
        if((prey || rival.trail>0) && rival.puff<=0) {
            rival.puff=prey?.12f:.07f;
            drive.effect(0xB,rival.racer,at+load(memory,m+0x20)*(prey?1.5f:0.f)+load(memory,m+0x10)*.5f,.8f,load(memory,b+0x60)*.6f+Vector{0,2,0});
        }
    }
    // Slowed for a takedown that then did not come.
    if(own && drive.slowed && !drive.takedown.victim && std::ranges::none_of(p.rivals,[](const auto& rival) {return rival.clear>=0;})) drive.end_takedown(memory);
    // Burnout 3's longer bar: the spare part tops the bar up as it burns.
    if(p.spare>0 && drive.tuning.grow_boost>0 && memory.load<std::uint32_t>(p.racer+0x614)) {
        const float now=real(memory,p.racer+0x608),more=std::clamp(100-now,0.f,p.spare);
        if(std::isfinite(more)) {p.spare-=more;real_to(memory,p.racer+0x608,now+more);}
    }
}
// Back in your own car after a takedown: a shove, and boost that does not run down, so
// that the next rival is in reach.
void takedown_rush(ParadiseDrive& drive,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    if(p.rush<=0 && p.kick<=0) return;
    if(&p==drive.players.data() && drive.takedown.victim) return; // Still looking at the wreck, or flying back from it.
    const auto& t=drive.tuning;const auto nose=load(memory,memory.load<std::uint32_t>(body+0x10)+0x20);
    const float mass=real(memory,body+0x130),speed=dot(load(memory,body+0x60),nose),top=real(memory,body+0xDA4)*.44704f*1.1f;
    const bool boosting=memory.load<std::uint32_t>(p.racer+0x614)!=0,pushes=!memory.load<std::uint32_t>(body+0xBD4) && speed>10 && speed<top && mass>0 && real(memory,body+0xDC0)<.2f;
    float add=0;
    if(p.kick>=.4f && pushes) drive.cue(ParadiseDrive::Sample::swoosh,.35f,1.15f);
    if(p.kick>0) {if(pushes) add+=t.rush_kick/.4f*std::min(dt,p.kick);p.kick-=dt;}
    if(p.rush>0) {
        p.rush-=dt;if(boosting) {real_to(memory,p.racer+0x608,100);if(pushes) add+=t.rush_push*dt;}
    }
    if(add>0) store(memory,body+0x80,load(memory,body+0x80)+nose*(mass*add));
}
void wreck(ParadiseDrive& drive,ParadiseDrive::Rival& rival,const char* how) {
    rival.slam=0;rival.hold=rival.weak=rival.grind=rival.attack=rival.spin=0;rival.slams=0;rival.how=how;rival.grudge=25;
    if(drive.wrecks.size()<8 && std::ranges::find(drive.wrecks,rival.racer)==drive.wrecks.end()) drive.wrecks.push_back(rival.racer);
}
void shaken(ParadiseDrive& drive,ParadiseDrive::Player& p,float strength,float towards_side) {
    p.hit=0;p.hit_size=std::clamp(strength,.3f,1.f);
    p.rock_speed[0]+=towards_side*p.hit_size*.9f*drive.tuning.hit_jolt;p.rock_speed[1]-=p.hit_size*.35f*drive.tuning.hit_jolt;
}
// A wall touched this step (+834 with its direction at +838), as opposed to ground.
bool wall_touched(const Memory& memory,std::uint32_t body,Vector& normal) {
    if(!memory.load<std::uint32_t>(body+0x834)) return false;
    normal=load(memory,body+0x838);const float size=length(normal);
    if(!finite(normal) || size<1e-4f) return false;
    normal=normal*(1/size);return std::abs(normal[1])<.5f;
}
// The title crashes a car whose speed into a wall passes this (61A77), nearly
// head-on. Burnout 3 keeps that test and shrinks both numbers for a slammed car.
constexpr float wall_speed=27.5f,wall_facing=.707f;
bool wall_wrecks(Vector normal,Vector before,Vector nose,float share) {
    return std::abs(dot(before,normal))>wall_speed*share && std::abs(dot(nose,normal))>wall_facing*share;
}
Vector unit_flat(Vector v) {v[1]=0;const float size=length(v);return size>1e-4f?v*(1/size):Vector{0,0,1};}
void turn_body(Memory& memory,std::uint32_t b,Vector axis,float add) { // rad/s about a unit axis.
    const Vector about{dot(load(memory,b+0x180),axis),dot(load(memory,b+0x190),axis),dot(load(memory,b+0x1A0),axis)};
    const float inverse=dot(about,axis);
    if(inverse>0) store(memory,b+0xE0,load(memory,b+0xE0)+axis*(add/inverse));
}
// Burnout 3's contact rules, worked out from where the cars are each step. The
// title's own contact report comes after it has bounced the cars apart, too late
// to tell who hit whom, so speeds are the ones remembered from the step before.
void road_rage(ParadiseDrive& drive,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    const auto& t=drive.tuning;const bool rage=drive.raging(memory);
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto side=load(memory,matrix),ahead=load(memory,matrix+0x20),velocity=load(memory,body+0x60);
    const float speed=length(velocity),stick=std::clamp(real(memory,body+0xDC4),-1.f,1.f);
    if(!finite(side) || !finite(ahead) || !finite(velocity)) return;
    // Which way you have been steering. A positive stick turns towards -side.
    auto& steer=p.slam_steer;const float into=-stick;
    if(into*steer<-.3f) steer=std::clamp(steer*-.2f,-.2f,.2f);
    if(std::abs(into)>=.1f) steer=std::clamp(steer+into*dt,-10.f,10.f);else steer*=std::pow(.95f,dt*60);
    const float mine=real(memory,body+0x130);
    // The knock from your own hit: what no tyre could do to the car in one step is mostly given back.
    const auto own_up=load(memory,matrix+0x10);const float turn_now=dot(load(memory,body+0xD0),own_up);
    if(p.strike>0) {
        p.strike-=dt;const float keep=std::clamp(t.strike_steady,0.f,1.f);
        const auto beyond=[&](float change,float most) {return std::abs(change)>most?(change-std::copysign(most,change))*keep:0.f;};
        const float aside=beyond(dot(velocity-p.expected_speed,side),30*dt),swing=beyond(turn_now-p.strike_turn,8*dt);
        if(mine>0 && std::isfinite(aside) && std::abs(aside)<30) store(memory,body+0x80,load(memory,body+0x80)-side*(aside*mine));
        if(std::isfinite(swing) && swing!=0 && std::abs(swing)<20) {turn_body(memory,body,own_up,-swing);p.strike_turn=turn_now-swing;} else p.strike_turn=turn_now;
    } else p.strike_turn=turn_now;
    // Your own hit. What a rival did to you before it no longer counts.
    const auto attacked=[&] {p.strike=.5f;p.slammed=1000;p.slammed_by=0;p.slam_time=p.shunt_time=0;};
    std::uint32_t tailed=0,hunter=0;float tail_gap=t.tailgate_range,hunt=1000;
    Vector normal{};
    if(p.slammed<1 && p.safe<=0 && wall_touched(memory,body,normal) && wall_wrecks(normal,p.expected_speed,ahead,t.player_weak) &&
       drive.wrecks.size()<8 && std::ranges::find(drive.wrecks,p.racer)==drive.wrecks.end()) drive.wrecks.push_back(p.racer);
    const auto extent=[&](std::uint32_t b,unsigned axis) {return std::clamp(std::abs(real(memory,b+0x244+axis*4)-real(memory,b+0x254+axis*4))*.5f,axis?1.5f:.6f,axis?4.f:1.6f);};
    // Four computer cars, 3090 apart; +4 is -1 in an empty place.
    for(std::uint32_t racer=0x464220;racer<0x470460;racer+=0x3090) {
        const auto b=memory.load<std::uint32_t>(racer+8);
        if(memory.load<std::uint32_t>(racer+4)==UINT32_MAX || !b || memory.load<std::uint32_t>(racer+0xCD0)) continue;
        const auto m=memory.load<std::uint32_t>(b+0x10);if(!m) continue;
        const auto gap=load(memory,m+0x30)-load(memory,matrix+0x30),now=load(memory,b+0x60);
        if(!finite(gap) || !finite(now)) continue;
        auto& rival=p.rival(racer);
        const auto before=rival.known?rival.last:now;rival.last=now;rival.known=true;
        if(length(gap)>t.takedown_range) continue;
        const auto its_side=load(memory,m),its_ahead=load(memory,m+0x20);
        const float mass=real(memory,b+0x130);if(!(mass>0)) continue;
        const float w=extent(body,0),l=extent(body,2),iw=extent(b,0),il=extent(b,2);
        const float same=dot(ahead,its_ahead),cross_way=std::abs(dot(ahead,its_side)),along_gap=dot(gap,ahead);
        // How far apart the two boxes are along each car's own directions.
        const std::array apart{std::abs(dot(gap,side))-w-iw*std::abs(same)-il*std::abs(dot(side,its_ahead)),
            std::abs(along_gap)-l-il*std::abs(same)-iw*cross_way,
            std::abs(dot(gap,its_side))-iw-w*std::abs(same)-l*std::abs(dot(ahead,its_side)),
            std::abs(dot(gap,its_ahead))-il-l*std::abs(same)-w*std::abs(dot(side,its_ahead))};
        const float space=*std::ranges::max_element(apart);
        const bool touching=space<t.slam_touch && std::abs(gap[1])<1.2f;
        const float left_right=dot(gap,side)<0?-1.f:1.f;
        const auto difference=p.expected_speed-before;
        const bool fresh=rival.contact>.3f,air=memory.load<std::uint32_t>(b+0xBD4)!=0;
        const bool boosting=memory.load<std::uint32_t>(p.racer+0x614)!=0;
        const char* finish=nullptr;
        const float its_speed=length(now);
        // Its steering, added up as yours is. A swerve at you counts five times.
        const float its_stick=std::clamp(real(memory,b+0xDC4),-1.f,1.f),its_into=std::isfinite(its_stick)?-its_stick:0;
        if(std::abs(its_into)>=.1f) rival.steer=std::clamp(rival.steer+its_into*dt,-10.f,10.f);else rival.steer*=std::pow(.95f,dt*60);
        if(rival.attack>0) rival.steer=std::clamp(rival.steer-left_right*5*dt,-10.f,10.f);
        // Close at speed without touching.
        if(space<3 && same>.8f && speed>60*mph && its_speed>50*mph) {rival.near_time+=dt;rival.near_age=0;}
        else if(rival.near_age>1.5f) rival.near_time=0;
        // Burnout 3's tailgating: straight behind a fast car.
        if(along_gap>0 && its_speed>60*mph && apart[1]>1.5f-t.slam_touch && apart[1]<tail_gap && same>.9f && along_gap>length(gap)*std::cos(12*degrees)) {tail_gap=apart[1];tailed=racer;}
        // One rival at a time wants to stay with you, one with a grudge first.
        const float wants=std::abs(along_gap)-(rival.grudge>0?25:0);
        if(same>.9f && rival.last_slam>3 && rival.weak<=0 && std::abs(along_gap)<3+37*(rival.grudge>0?.9f:.45f) && wants<hunt) {hunt=wants;hunter=racer;}
        // Paradise's landing on top of a car: you in the air, it on the ground, over its middle.
        if(memory.load<std::uint32_t>(body+0xBD4) && !air && gap[1]<-.55f && gap[1]>-1.9f && difference[1]<-1 &&
           std::abs(dot(gap,its_side))<iw*1.3f && std::abs(dot(gap,its_ahead))<il*1.1f) finish="Vertical Takedown!";
        const auto side_wall=wall_touched(memory,b,normal);if(side_wall) rival.wall=0;
        if(touching) {
            if(rival.rubbed>t.takedown_window) rival.rub=0;
            rival.contact=rival.rubbed=0;rival.rub+=dt;
            if(same>.75f && speed>4) earn(p,memory,t.rub_boost*dt);
            const auto spot=(load(memory,m+0x30)+load(memory,matrix+0x30))*.5f;
            const float across=dot(difference,side)*left_right,along=dot(difference,ahead);
            // The remembered speeds are from before the hit.
            const float was=length(p.expected_speed),its_was=length(before);
            if(cross_way>.82f && along_gap>0 && std::abs(dot(p.expected_speed,its_side))>t.tbone_mph*mph && std::abs(dot(gap,its_ahead))<(t.paradise_contact>0?std::max(il-1,.8f):il)) finish="T-Bone Takedown!";
            // Paradise: something fast into something nearly standing.
            else if(was>60*mph && its_was<20*mph && was-its_was>40*mph && along_gap>0) finish="Parked Car Takedown!";
            else if(t.paradise_contact>0) {
                if(same>=.75f && rival.last_slam>.3f && was+its_was>=50*mph) {
                    // Your nose in its back, corners too: always your hit, whoever was steering.
                    const bool rear=dot(gap,its_ahead)>l*.8f && along>.8f*mph,ends=rear || (same>.95f && apart[1]>apart[0]);
                    const float since=rival.last_slam;
                    const float closing=ends?std::copysign(along,along*along_gap):across;
                    const float to_it=steer*left_right,to_you=-rival.steer*left_right;
                    // Heavier cars throw lighter ones further, within a tenth.
                    const auto weight=[&](bool yours) {return std::clamp(yours?mine/mass:mass/mine,.9f,1.1f);};
                    if(ends && closing>.8f*mph) {
                        const bool yours=along_gap>0,shunt=closing>(yours?std::max(t.rear_hit_mph,.8f):12.f)*mph;
                        rival.last_slam=rival.attack=0;steer=rival.steer=0;
                        shaken(drive,p,shunt?.5f+closing*.05f:.3f,left_right);
                        if(shunt) {
                            // Two seconds of being pushed along, twice as hard with boost.
                            const float push=std::clamp(closing*weight(yours)*(yours && boosting?2.f:1.f),.5f,5.f);
                            const auto way=unit_flat(gap*(yours?1.f:-1.f));
                            if(yours) {
                                attacked();
                                rival.slam=0;if(since>1) ++rival.slams;
                                rival.how=nullptr;rival.grudge=std::max(rival.grudge,10.f);
                                // It loses control: the tail is pushed the way you hit it, and the nose comes round.
                                rival.weak=std::max(rival.weak,t.slam_weak_seconds+1);
                                if(since>1 || rival.spin<=0) {rival.spin=t.rear_spin_seconds;rival.spin_way=dot(gap,its_side)<=0?1.f:-1.f;}
                                rival.spin_size=std::clamp(.6f+closing/(30*mph),.6f,1.f)*(boosting?1.2f:1.f);
                                if(t.slams_to_wreck>0 && float(rival.slams)>=t.slams_to_wreck) finish="Takedown!";
                                rival.hold=rival.length=2;rival.ahead=true;rival.way=way;
                                rival.most=std::min(dot(now,way)+push,80.f);rival.wobble=0;rival.wobble_way=-left_right*.6f;
                                earn(p,memory,t.slam_boost);give_boost(memory,racer,-t.slam_boost);
                            } else {
                                p.slammed=0;p.slammed_by=racer;p.shunt_time=2;p.shunt_way=way;p.shunt_speed=std::min(dot(velocity,way)+push,80.f);
                                give_boost(memory,p.racer,-t.slam_boost);give_boost(memory,racer,t.slam_boost);
                            }
                            drive.effect(3,p.racer,spot,8+closing);
                        }
                    } else if(!ends && (closing>.8f*mph || (t.lean_steer>0 && to_it>t.lean_steer && rival.last_slam>1)) && !(rival.grind>0 && std::max(to_it,to_you)<.5f)) {
                        // The one steering harder into the other is the attacker.
                        // Both following a bend steer alike, which is nobody's attack: theirs is a swerve,
                        // or steering into you that yours does not match. In Road Rage they steer to stay
                        // beside you all the time, so there only a swerve is.
                        const bool yours=!(to_you>to_it && (rival.attack>0 || (!rage && to_you+std::min(to_it,0.f)>.3f)));const float effort=yours?to_it:to_you;
                        const bool slam=effort>(yours?.1f:.3f) && (!yours || rival.last_slam>.5f);
                        const float ease=1-std::pow(1-std::min(effort,1.2f),4.f);
                        rival.last_slam=rival.attack=0;steer=rival.steer=0;
                        if(!slam) shaken(drive,p,.3f,left_right);
                        else if(yours) {
                            shaken(drive,p,.5f+ease*.4f,left_right);attacked();
                            rival.slam=0;++rival.slams;rival.how=nullptr;rival.grudge=std::max(rival.grudge,10.f);
                            rival.hold=rival.length=ease*weight(true)*t.slam_seconds;rival.weak=std::max(rival.weak,t.slam_weak_seconds+rival.length);
                            rival.ahead=false;rival.way=side*left_right;rival.most=t.slam_push_mph*mph*(.4f+.6f*ease)*(boosting?1.3f:1.f);
                            rival.wobble=0;rival.wobble_way=left_right;
                            earn(p,memory,t.slam_boost);give_boost(memory,racer,-t.slam_boost);
                            if(t.slams_to_wreck>0 && float(rival.slams)>=t.slams_to_wreck) finish="Takedown!";
                            if(t.hard_slam_mph>0 && boosting && ease>.6f && closing>=t.hard_slam_mph*mph) finish="Takedown!";
                            drive.effect(3,p.racer,spot,10+std::max(closing,0.f)*2);
                        } else {
                            shaken(drive,p,.5f+ease*.5f,-left_right);
                            p.slammed=0;p.slammed_by=racer;p.slam_time=p.slam_total=ease*weight(false)*.25f;p.slam_way=left_right;
                            if(mine>0) store(memory,body+0x80,load(memory,body+0x80)+side*(-left_right*mine*t.rival_push*(.5f+.5f*ease)));
                            give_boost(memory,p.racer,-t.slam_boost);give_boost(memory,racer,t.slam_boost);
                            // Steering back into it hits it in return.
                            if(to_it>.1f) {
                                rival.slam=0;rival.hold=rival.length=std::clamp(to_it*.5f,.1f,1.f)*.75f;rival.weak=std::max(rival.weak,2.f);
                                rival.ahead=false;rival.way=side*left_right;rival.most=t.slam_push_mph*mph*.5f;
                            }
                            drive.effect(3,p.racer,spot,10+closing*2);
                        }
                    }
                }
            }
            // Burnout 3 counts one hit per pair of cars each second.
            else if(same>.75f && rival.last_slam>1) {
                const bool ends=apart[1]>apart[0];
                const float closing=(ends?std::copysign(along,along*along_gap):across)/mph;
                const float angle=std::acos(std::clamp(same,-1.f,1.f))/degrees/std::max(t.slam_max_deg,1.f);
                const float least=ends?t.shunt_mph:std::lerp(t.slam_max_mph,t.slam_min_mph,std::min(angle,1.f));
                // OURS: a hit somebody steered into needs far less speed, so that leaning on a rival counts.
                const bool steered=!ends && (steer*left_right>.1f || rival.attack>0);
                if(closing>least || (steered && closing>t.slam_min_mph*(fresh?.4f:1.f))) {
                    const float strength=std::clamp((closing-(ends?t.shunt_mph:t.slam_min_mph))/std::max(ends?t.shunt_range_mph:t.slam_range_mph,1.f)+(steered?.2f:0.f),0.f,1.f);
                    // Whose hit it is. From behind, the faster car's. Alongside, whoever
                    // was steering in; otherwise the car touched further back on its own body.
                    const bool yours=ends?along_gap>0:steer*left_right>.05f || (rival.attack<=0 && along_gap<0);
                    const bool paint=strength<t.paint_share;const float part=paint?.6f:1.f;
                    rival.last_slam=0;rival.attack=0;
                    shaken(drive,p,paint?.35f:.45f+strength*.55f,yours?left_right:-left_right);
                    if(yours) {
                        // Hit again within three seconds, or slow: Burnout 3's super slam.
                        const bool super=rival.slam<3 || length(now)<70*mph;
                        rival.slam=0;++rival.slams;rival.how=nullptr;
                        const float power=(.65f+.35f*strength)*part*(boosting?1.3f:1.f)*(super?1.15f:1.f);
                        rival.length=rival.hold=t.steer_away_seconds*part;rival.weak=std::max(rival.weak,t.weak_seconds*part);
                        rival.ahead=ends;rival.way=ends?ahead:side*left_right;
                        rival.most=ends?dot(now,ahead)+std::clamp(along*(boosting?2.f:1.f),.5f,6.f):t.slam_push_mph*mph*power;
                        if(!paint) {earn(p,memory,t.slam_boost);give_boost(memory,racer,-t.slam_boost);rival.wobble=0;rival.wobble_way=left_right;drive.effect(3,p.racer,spot,8+closing);}
                        if(t.slams_to_wreck>0 && float(rival.slams)>=t.slams_to_wreck) finish="Takedown!";
                    } else {
                        p.slammed=0;p.slammed_by=racer;
                        const auto way=ends?ahead:side*-left_right;
                        if(mine>0) store(memory,body+0x80,load(memory,body+0x80)+way*(mine*t.rival_push*part*(.5f+.5f*strength)));
                        if(!paint) {give_boost(memory,p.racer,-t.slam_boost);give_boost(memory,racer,t.slam_boost);}
                    }
                }
            }
        }
        // Ground along a wall between you and it.
        if(!finish && rival.contact<.15f && rival.wall<.15f && same>.75f && speed>t.grind_mph*mph && length(now)>t.grind_mph*mph) {
            rival.slam=0;rival.grind+=dt;if(rival.grind>=t.grind_seconds) finish="Grinding Takedown!";
        } else if(rival.contact>.5f) rival.grind=0;
        // Out of control: a wall it would normally shrug off wrecks it...
        if(!finish && rival.weak>0 && side_wall && wall_wrecks(normal,before,its_ahead,t.weak_share)) finish="Wall Takedown!";
        // ...or jolts it. Traffic is title_traffic_scrape's business; signs and cones count for nothing.
        const auto change=now-before;const Vector flat{change[0],0,change[2]};
        if(!finish && rival.weak>0 && rival.contact>dt*2.5f && length(flat)>std::max(40*dt,.5f)) {
            if(rival.knock_age>.1f) rival.knock={};
            rival.knock=rival.knock+flat;rival.knock_age=0;
            if(length(rival.knock)>t.weak_traffic_mph*mph && rival.wall<.15f) finish="Wall Takedown!";
        }
        if(finish) {
            wreck(drive,rival,finish); // takedown_clock throws it as its crash starts.
            continue;
        }
        // Burnout 3's speed matching: it speeds up or slows down to stay beside you.
        if(!rage && racer==p.hunter && t.rival_match>0 && !air && rival.weak<=0 && rival.last_slam>3 && same>.9f && speed>60*mph && its_speed>50*mph &&
           !(apart[0]<.2f && std::abs(along_gap)<il*2+4)) {
            const float want=std::clamp(-along_gap*.4f,-5.f,5.f),add=std::clamp(want-dot(now-velocity,ahead),-t.rival_match*dt,t.rival_match*dt);
            store(memory,b+0x80,load(memory,b+0x80)+its_ahead*(mass*add));
        }
        // Its own slam: a swerve at you when it has been alongside for a while.
        if(rival.attack>0) {
            rival.attack-=dt;
            const auto way=side*-left_right;const float coming=dot(now-velocity,way);
            if(rival.contact<dt*1.5f || std::abs(along_gap)>5 || air) rival.attack=0;
            else store(memory,b+0x80,load(memory,b+0x80)+way*(mass*std::clamp(3.4f-coming,0.f,20*dt)));
        } else if(t.rival_attack_seconds>0 && rival.next_attack<0 && (!rage || rival.leads || t.rage_stick<=0) && same>.92f && std::abs(along_gap)<3.5f && apart[0]>.3f && apart[0]<(rival.grudge>0?4.5f:3.f) &&
                  std::abs(gap[1])<1 && speed>50*mph && length(now)>50*mph && rival.last_slam>2 && rival.weak<=0 && !air && p.slammed>4) {
            rival.attack=1.3f;rival.next_attack=t.rival_attack_seconds*(.7f+.6f*std::fmod(std::abs(gap[0]+gap[2])*7.3f,1.f));
        }
        // Hit from behind: the tail swings out and it slides away from you.
        if(rival.spin>0) {
            rival.spin-=dt;
            if(!air && t.rear_spin_deg>0 && its_speed>8) {
                const auto up=load(memory,m+0x10);const auto going=unit_flat(now);
                const float turning=dot(load(memory,b+0xD0),up)*rival.spin_way,want=t.rear_spin_deg*rival.spin_size*degrees-turning;
                if(dot(its_ahead,going)>.4f) {if(want>0) turn_body(memory,b,up,rival.spin_way*std::min(want,9*dt));}
                else rival.spin=0; // Far enough round.
                store(memory,b+0x80,load(memory,b+0x80)+its_side*(-rival.spin_way*mass*rival.spin_size*6*dt));
            }
        }
        // Out of control: thrown away from you, or shoved forwards.
        if(rival.hold>0) {
            rival.hold-=dt;
            const float now_going=dot(now,rival.way)-(rival.ahead?0:dot(velocity,rival.way));
            const float missing=rival.most-now_going;
            if(rival.ahead && t.paradise_contact>0 && missing>10) rival.hold=0; // Something else stopped it.
            const float add=std::clamp(missing,0.f,(rival.ahead?(t.paradise_contact>0?60.f:15.f):35.f)*dt);
            if(add>0 && !air) {
                store(memory,b+0x80,load(memory,b+0x80)+rival.way*(mass*add));
                rival.last=now+rival.way*add;
            }
            if(!rival.ahead && rival.hold>rival.length*.4f) {
                const auto up=load(memory,m+0x10);
                const float turning=dot(load(memory,b+0xD0),up);
                // Turning positive about up swings the nose towards +side.
                const float away=dot(rival.way,its_side)<0?-1.f:1.f,want=t.slam_turn_deg*degrees-turning*away;
                if(want>0) turn_body(memory,b,up,away*std::min(want,4*dt));
            }
        }
    }
    p.expected_speed=velocity;p.hunter=hunter;
    if(tailed && speed>60*mph) {p.tail_time+=dt;p.tail_grace=.3f;}
    else if((p.tail_grace-=dt)<0) p.tail_time=0;
    if(tailed && p.tail_time>.5f) earn(p,memory,t.tailgate_boost*dt);
    // Shunted by a rival: pushed along until the car has the speed.
    if(p.shunt_time>0) {
        p.shunt_time-=dt;const float missing=p.shunt_speed-dot(velocity,p.shunt_way);
        if(missing<=0 || missing>10 || memory.load<std::uint32_t>(body+0xBD4)) p.shunt_time=0;
        else if(mine>0) store(memory,body+0x80,load(memory,body+0x80)+p.shunt_way*(mine*std::min(missing,60*dt)));
    }
}
// Traffic you have knocked aside: thrown ahead of you as it becomes a wreck, while
// you keep your speed. The title clears such wrecks only after your next crash and
// has room for 32, so those far away are taken off the road.
void traffic_clock(ParadiseDrive& drive,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    const auto& t=drive.tuning;p.since_check+=dt;p.check_touch+=dt;
    if(p.since_check>120) {p.checks.clear();return;}
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto side=load(memory,matrix),ahead=load(memory,matrix+0x20),here=load(memory,matrix+0x30),velocity=load(memory,body+0x60);
    const float fast=length(p.check_speed),mass=real(memory,body+0x130);
    if(p.check_touch<.12f && fast>10 && mass>0 && finite(velocity)) {
        const auto way=p.check_speed*(1/fast);const float loss=fast*(1-std::clamp(t.check_slow,0.f,1.f))-dot(velocity,way);
        if(loss>0 && loss<60) store(memory,body+0x80,load(memory,body+0x80)+way*(mass*loss));
        if(p.check_fresh && finite(p.check_turn)) store(memory,body+0xE0,p.check_turn);
    }
    // Whatever else happens in that moment, a check does not lift the car.
    if(p.check_touch<.3f && fast>10 && mass>0 && finite(velocity)) if(const float rise=velocity[1]-p.check_speed[1]-2.5f;rise>0 && rise<60) store(memory,body+0x80,load(memory,body+0x80)-Vector{0,rise*mass,0});
    p.check_fresh=false;
    for(const auto traffic:p.checks) {
        const auto wreck=memory.load<std::uint32_t>(traffic+0x1A0);
        if(!wreck || memory.load<std::uint32_t>(wreck+0xD30)!=traffic) continue;
        const float weight=real(memory,wreck+0x130);const auto gap=load(memory,traffic+0x30)-here;
        if(!(weight>0) || !finite(gap)) continue;
        const float across=dot(gap,side),hand=std::abs(across)<.1f?(traffic&0x400?1.f:-1.f):across<0?-1.f:1.f;
        auto going=unit_flat(p.check_speed)*(fast*t.check_launch)+side*(hand*5);going[1]=2;
        store(memory,wreck+0x80,going*weight);
        turn_body(memory,wreck,{0,1,0},hand*2);turn_body(memory,wreck,ahead,-hand*1.5f);
    }
    p.checks.clear();
    const auto mine=memory.load<std::uint32_t>(body+0x1D4),count=std::min(memory.load<std::uint32_t>(0x2FE370+0x128),32U);
    for(std::uint32_t i=0;i<count && drive.cleared.size()<2;++i) {
        const auto wreck=memory.load<std::uint32_t>(0x2FE370+0xA8+i*4);
        if(!wreck || !memory.load<std::uint32_t>(wreck+0xE00) || memory.load<std::uint32_t>(wreck+0x1D4)!=mine || memory.load<std::uint32_t>(wreck+0x224)!=1) continue;
        const auto place=memory.load<std::uint32_t>(wreck+0x10);if(!place) continue;
        const auto gap=load(memory,place+0x30)-here;const float far=length(gap);
        if((far>150 || (far>60 && dot(gap,ahead)<0)) && std::ranges::find(drive.cleared,wreck)==drive.cleared.end()) drive.cleared.push_back(wreck);
    }
}
// Paradise turns your wheels while a rival's slam lasts, and keeps your foot down.
void slam_kick(ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    if(!(p.slam_time>0) || !(p.slam_total>0)) return;
    const float r=std::clamp(p.slam_time/p.slam_total,0.f,1.f),kick=4*p.slam_way*2*(r-r*r);p.slam_time-=dt;
    const float gas=std::clamp(real(memory,body+0xDBC),0.f,1.f),stick=std::clamp(real(memory,body+0xDC4),-1.f,1.f);
    real_to(memory,body+0xDC4,std::clamp(stick+kick*(.9f+.1f*gas),-.95f,.95f));
    real_to(memory,body+0xDBC,std::max(gas,.9f));real_to(memory,body+0xDC0,0);
}
// Along a wall Paradise keeps nearly all of the speed and lets the nose come round.
void wall_glide(const DriveTuning& t,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    Vector normal{};if(t.wall_soft<=0 || !wall_touched(memory,body,normal)) return;
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto side=load(memory,matrix),up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20),velocity=load(memory,body+0x60),was=p.begin_speed;
    const float mass=real(memory,body+0x130);
    if(!finite(was) || !finite(velocity) || !(mass>0) || length(was)<8) return;
    if(dot(was,normal)>0) normal=normal*-1;
    const float facing=dot(ahead,normal);if(facing<-.6f || dot(was,ahead)<5) return; // Head-on stays a hit.
    auto along=was-normal*dot(was,normal),left=velocity-normal*dot(velocity,normal);along[1]=left[1]=0;
    const float loss=length(along)-length(left);
    if(loss>0 && loss<20 && length(along)>1) store(memory,body+0x80,load(memory,body+0x80)+along*(mass*loss*std::min(t.wall_soft,1.f)/length(along)));
    float turning=dot(load(memory,body+0xD0),up);
    // Paradise lets only a quarter of the kick through, so a scrape does not spin the car.
    if(const float kick=turning-p.expected_turn;t.wall_spin>0 && p.settled && std::abs(kick)>.3f && std::abs(kick)<20) {
        const float back=-kick*std::min(t.wall_spin,1.f);turn_body(memory,body,up,back);turning+=back;
    }
    if(facing<0) {
        const float hand=dot(normal,side)<0?-1.f:1.f,add=-facing*3-turning*hand;
        if(add>0) turn_body(memory,body,up,hand*std::min(add,6*dt));
    }
}
}
ParadiseDrive::Rival& ParadiseDrive::Player::rival(std::uint32_t wanted) {
    auto* oldest=&rivals[0];
    for(auto& entry:rivals) {
        if(entry.racer==wanted) return entry;
        if(!entry.racer) {entry={};entry.racer=wanted;return entry;}
        if(entry.contact>oldest->contact) oldest=&entry;
    }
    *oldest={};oldest->racer=wanted;return *oldest;
}
std::optional<std::string> ParadiseDrive::take_message() {
    if(notes.empty()) return {};
    auto text=std::move(notes.front());notes.erase(notes.begin());return text;
}
void ParadiseDrive::choose(const std::filesystem::path& path) {
    if(path==tuning_path) return;
    tuning_path=path;tuning_loaded=false;tuning={};tuning_error.clear();
    players={};views={};wrecks.clear();++generation;
    // Paradise's recorded camera shake, if it has been read from the user's copy.
    shake.clear();
    std::ifstream in(path.parent_path()/"paradise-camera-shake.txt");std::array<float,3> key{};
    while(shake.size()<1000 && in>>key[0]>>key[1]>>key[2]) {
        if(!finite(key) || length(key)>.2f) {shake.clear();break;}
        shake.push_back(key);
    }
    // Without it, a slow sway of the same size.
    if(shake.size()<2) {
        shake.clear();
        for(unsigned i=0;i<120;++i) {
            const float t=float(i)/120*2*std::numbers::pi_v<float>;
            shake.push_back({.0025f*std::sin(t)+.0018f*std::sin(3*t),.004f*std::sin(t+2)+.002f*std::sin(2*t),.0015f*std::sin(2*t+1)+.0012f*std::sin(5*t)});
        }
    }
}
void ParadiseDrive::refresh_tuning() {
    if(tuning_path.empty()) return;
    std::error_code error;const DriveTuning defaults;
    if(!std::filesystem::exists(tuning_path,error)) {
        std::ofstream out(tuning_path);
        out<<"# Paradise-style handling and takedowns. Save this file while driving and the\n"
             "# changes apply within a second. Delete it to get the defaults back.\n"
             "# \"Paradise car data\" is one real Burnout Paradise car (PUSMC01, 1589 kg, believed to be\n"
             "# the Hunter Cavalry you start with), read from the game's files. \"Paradise default\" comes from its code. \"OURS\" is our choice.\n";
#define X(name,value,help) if(*help) out<<"\n# "<<help<<'\n'; \
        out<<#name<<'='<<defaults.name<<'\n';
        B2_DRIVE_VALUES(X)
#undef X
    }
    const auto time=std::filesystem::last_write_time(tuning_path,error);
    if(error || (tuning_loaded && time==tuning_time)) return;
    tuning_time=time;tuning_loaded=true;
    DriveTuning loaded=defaults;std::ifstream in(tuning_path);std::string line;tuning_error.clear();
    while(std::getline(in,line)) {
        if(line.ends_with('\r')) line.pop_back();
        const auto split=line.find('=');
        if(line.empty() || line[0]=='#' || split==std::string::npos || split>64) continue;
        const auto key=line.substr(0,split);float value=0;
        const auto* end=line.data()+line.size();
        const auto parsed=std::from_chars(line.data()+split+1,end,value);
        if(parsed.ec!=std::errc{} || parsed.ptr!=end || !std::isfinite(value) || value<0 || value>1e6f) {tuning_error=key;continue;}
#define X(name,number,help) if(key==#name) loaded.name=value;
        B2_DRIVE_VALUES(X)
#undef X
    }
    tuning=loaded;++generation;
}
void ParadiseDrive::effect(std::uint32_t kind,std::uint32_t racer,std::array<float,3> place,float strength,std::array<float,3> way) {
    if((kind==3?tuning.hit_sounds:tuning.exhaust)>0 && effects.size()<12 && finite(place) && finite(way) && std::isfinite(strength)) effects.push_back({kind,racer,place,way,strength});
}
void ParadiseDrive::cue(Sample sample,float volume,float pitch,float wait) {
    volume*=std::min(tuning.takedown_sounds,1.5f);
    if(volume>0 && cues.size()<12) cues.push_back({sample,std::min(volume,1.f),pitch,wait});
}
std::vector<ParadiseDrive::Cue> ParadiseDrive::due_cues(float seconds) {
    std::vector<Cue> due;
    for(auto& cue:cues) if((cue.wait-=seconds)<=0) due.push_back(cue);
    std::erase_if(cues,[](const auto& cue) {return cue.wait<=0;});
    return due;
}
// Paradise's chase camera (its rules, our code) and Burnout 3's look at a wreck.
// Only the drawn picture changes; the original camera keeps running underneath.
namespace {
constexpr float pi=std::numbers::pi_v<float>;
float wrap(float angle) {return std::remainder(angle,2*pi);}
float half_tangent(float fov) {return std::tan(std::clamp(fov,5.f,150.f)*degrees*.5f);}
Vector unit(Vector v) {const float size=length(v);return size>1e-6f?v*(1/size):Vector{0,0,1};}
Vector rotate(Vector v,Vector axis,float angle) {
    const float c=std::cos(angle),s=std::sin(angle);
    return v*c+cross(axis,v)*s+axis*(dot(axis,v)*(1-c));
}
Vector heading(float yaw,float pitch) {return {std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)};}
Vector turn_towards(Vector from,Vector to,float most) {
    const float angle=std::acos(std::clamp(dot(from,to),-1.f,1.f));
    if(angle<=most || angle<1e-5f) return to;
    auto axis=cross(from,to);const float size=length(axis);
    return rotate(from,size>1e-5f?axis*(1/size):Vector{0,1,0},most);
}
// The title's own two speeds (D72C0, D7300) and its switch request (598194).
bool slow_motion(const Memory& memory) {return memory.load<std::uint32_t>(0x598190)!=0;}
void normal_speed(Memory& memory) {
    const bool pal=memory.load<std::uint32_t>(0x352720)!=0;
    memory.store<std::uint32_t>(0x598190,0);memory.store<std::uint32_t>(0x598194,0);
    memory.store<std::uint32_t>(0x598184,pal?0x14:0x10);
    memory.store<std::uint32_t>(0x598188,pal?0x3CA3D70A:0x3C888889);
}
Vector centre(const Memory& memory,std::uint32_t racer) {
    const auto body=memory.load<std::uint32_t>(racer+8);
    return load(memory,memory.load<std::uint32_t>(body+0x10)+0x30)+load(memory,body+0xA0);
}
// Paradise's camera hangs on the middle of the car, .40 m above and .08 m ahead
// of the middle of its wheels. Finds the same place on a Burnout 2 car.
bool wheel_middle(const Memory& memory,std::uint32_t body,Vector& middle) {
    std::array<Vector,4> at;
    for(unsigned i=0;i<4;++i) {
        const auto address=memory.load<std::uint32_t>(body+0xBB8+i*4);
        if(!address || memory.load<std::uint32_t>(body+0x8BC+i*0x84)==2) return false;
        at[i]=load(memory,address+0x30);if(!finite(at[i])) return false;
    }
    const float base=(at[0][2]+at[1][2]-at[2][2]-at[3][2])*.5f,front=std::abs(at[0][0]-at[1][0]),rear=std::abs(at[2][0]-at[3][0]);
    middle=(at[0]+at[1]+at[2]+at[3])*.25f+Vector{0,.40f,.08f};
    return base>1.8f && base<4.5f && front>.8f && front<3 && rear>.8f && rear<3 && length(middle)<2;
}
struct Frame {Vector side,up,ahead;};
// Turns a camera about its own axes the way Paradise does: about the view, then
// tipping down, then to the side.
Frame turned(Frame f,Vector angles) {
    const auto pair=[](Vector& a,Vector& b,float angle) {
        const float c=std::cos(angle),s=std::sin(angle);const auto before=a;a=a*c+b*s;b=b*c-before*s;
    };
    pair(f.ahead,f.side,angles[1]);pair(f.up,f.ahead,angles[0]);pair(f.side,f.up,angles[2]);
    return f;
}
}
// How much of the way from one point to another is free of walls, 0 to 1. Reads the
// title's own collision tree the way its own search does (90420): boxes split along
// an axis down to short lists of triangles. Ground and ceilings do not count.
static float first_hit(const Memory& memory,std::uint32_t body,Vector from,Vector to,bool floor) {
    const auto world=memory.load<std::uint32_t>(body+0x1E0);if(world>7) return 1;
    const auto track=0x4B95B0+world*0x318,count=memory.load<std::uint32_t>(track+4),base=memory.load<std::uint32_t>(track+0x10),here=memory.load<std::uint32_t>(body+0x1C8);
    if(!count || count>64 || !base || here>=count) return 1;
    const auto way=to-from;Vector low,high;float best=1;
    for(unsigned i=0;i<3;++i) {low[i]=std::min(from[i],to[i])-.1f;high[i]=std::max(from[i],to[i])+.1f;}
    for(unsigned part=0;part<3 && part<count;++part) {
        const auto section=base+(here+count+part-1)%count*0x3C000;
        if(memory.load<std::uint32_t>(section+0xB4)!=2) continue;
        const auto corners=memory.load<std::uint32_t>(section+0x84),faces=memory.load<std::uint32_t>(section+0x94),tree=memory.load<std::uint32_t>(section+0xB0);
        if(!corners || !faces || !tree) continue;
        const auto nodes=memory.load<std::uint32_t>(tree+4);if(!nodes) continue;
        std::array<std::array<std::uint32_t,2>,64> waiting{};unsigned depth=1,visits=0;waiting[0]={0xFF,0};
        while(depth && ++visits<4000) {
            const auto [kind,index]=waiting[--depth];
            if(kind==0xFF) {
                const auto node=nodes+index*16;const auto axis=memory.load<std::uint16_t>(node)/4U;if(axis>2) break;
                if(high[axis]>=real(memory,node+0xC) && depth<63) waiting[depth++]={memory.load<std::uint8_t>(node+3),memory.load<std::uint16_t>(node+6)};
                if(low[axis]<real(memory,node+8) && depth<63) waiting[depth++]={memory.load<std::uint8_t>(node+2),memory.load<std::uint16_t>(node+4)};
                continue;
            }
            for(std::uint32_t i=0;i<kind;++i) {
                const auto face=faces+(index+i)*16;std::array<Vector,3> v;
                for(unsigned n=0;n<3;++n) v[n]=load(memory,corners+memory.load<std::uint32_t>(face+n*4)*16);
                const auto one=v[1]-v[0],two=v[2]-v[0],flat=cross(one,two);const float size=length(flat);
                if(!(size>1e-6f) || (std::abs(flat[1])>.7f*size)!=floor) continue;
                const auto across=cross(way,two);const float side=dot(one,across);if(std::abs(side)<1e-7f) continue;
                const auto off=from-v[0];const float a=dot(off,across)/side;if(a<0 || a>1) continue;
                const auto turned=cross(off,one);const float b=dot(way,turned)/side;if(b<0 || a+b>1) continue;
                const float at=dot(two,turned)/side;if(at>0 && at<best) best=at;
            }
        }
    }
    return best;
}
float open_way(const Memory& memory,std::uint32_t body,Vector from,Vector to) {return first_hit(memory,body,from,to,false);}
// Keeps a camera out of the road.
void above_ground(const Memory& memory,std::uint32_t body,Vector& eye,float least) {
    const float drop=first_hit(memory,body,eye+Vector{0,2.5f,0},eye-Vector{0,1.5f,0},true);
    if(drop<1) eye[1]=std::max(eye[1],eye[1]+2.5f-4*drop+least);
}
// Paradise films from the roadside: a still place some way ahead of the wreck. It has
// a map of the verges; ours is found by looking for ground with a clear view.
bool roadside(const Memory& memory,std::uint32_t body,Vector at,Vector velocity,float lead,float most,float hand,Vector& spot) {
    velocity[1]=0;const float fast=length(velocity);const auto way=fast>2?velocity*(1/fast):Vector{0,0,1};
    const auto ahead=way*std::min(fast*lead,most*.8f);const Vector right{way[2],0,-way[0]};float best=0;
    for(const float further:{3.f,8.f}) for(const float side:{hand,-hand}) for(const float out:{9.f,6.f,12.f}) {
        auto place=at+ahead+way*further+right*(side*out);
        if(length(place-at)>most) continue;
        const float drop=first_hit(memory,body,place+Vector{0,4,0},place-Vector{0,8,0},true);if(drop>=1) continue;
        place[1]+=5-12*drop; // A metre above the ground.
        if(std::abs(place[1]-at[1])>4) continue;
        const auto chest=Vector{0,.6f,0};
        if(open_way(memory,body,at+chest,place)<1 || open_way(memory,body,at+ahead+chest,place)<1) continue;
        const float score=20-std::abs(out-9)-(side==hand?0.f:4.f)-(further>3?1.f:0.f);
        if(score>best) {best=score;spot=place;}
    }
    return best>0;
}
void aim(ParadiseDrive::Shot& shot,Vector eye,Vector at,float half) {
    shot.eye=eye;shot.ahead=unit(at-eye);shot.up=unit(Vector{0,1,0}-shot.ahead*shot.ahead[1]);shot.width=half*4/3;
    shot.valid=finite(shot.eye) && finite(shot.ahead) && finite(shot.up);
}
// A still camera that turns after the wreck and zooms in when it is far.
void film(ParadiseDrive::Shot& shot,Vector spot,Vector& seen,Vector at,float size,float dt) {
    seen=seen+(at-seen)*(1-std::exp(-dt/.07f));
    const float far=std::max(length(seen-spot),.5f);aim(shot,spot,seen,half_tangent(60)*std::clamp(size/far,.35f,1.f));
}
// Pulls a camera in front of a wall at once and lets it back out slowly.
void keep_clear(const ParadiseDrive& drive,ParadiseDrive::View& view,const Memory& memory,std::uint32_t body,Vector from,Vector& eye,float dt) {
    if(drive.tuning.camera_walls<=0 || !finite(from) || !finite(eye)) {view.room=1;return;}
    const float far=length(eye-from);if(far<.5f) return;
    const float open=open_way(memory,body,from,eye),wanted=open<1?std::max(open-.35f/far,.25f):1.f;
    view.room=std::min(wanted,view.room+dt*1.5f);eye=from+(eye-from)*view.room;
}
float noise(float at) { // Smooth, between -1 and 1.
    const auto value=[](float cell) {const float x=std::sin(cell*127.1f+11.7f)*43758.547f;return (x-std::floor(x))*2-1;};
    const float cell=std::floor(at),part=at-cell,ease=part*part*(3-2*part);
    return std::lerp(value(cell),value(cell+1),ease);
}
void end_crash_slow(Memory& memory,ParadiseDrive::View& view) {
    if(view.crash_slow<=0) return;
    view.crash_slow=0;if(slow_motion(memory)) normal_speed(memory);else memory.store<std::uint32_t>(0x598194,0);
}
// Paradise's other crash shots, over the one that hangs behind. The main one is close
// by and picks its side; the rest are a roadside view, and travelling ahead of or
// beside a wreck that rolls. At most two cuts in a crash. While you steer the wreck
// the view stays behind it, because the stick is measured from there.
void crash_take(Memory& memory,ParadiseDrive& drive,ParadiseDrive::View& view,std::uint32_t racer,std::uint32_t model,std::uint32_t body,Vector at,float dt) {
    const auto& t=drive.tuning;auto& shot=view.shot;if(!shot.valid) return;
    const float seconds=slow_motion(memory)?dt*4:dt,fast=length(view.velocity);
    const auto roof=unit(load(memory,model+0xD00+0x10));
    const bool first=view.crash_time<=0;
    if(first) {
        ++drive.crash_count;view.roof=roof;
        const auto second=memory.load<std::uint32_t>(0x2FE374);const bool alone=!second || human(memory,second)<0;
        if(view.crash_speed>t.crash_slow_mph*mph && t.crash_slow_every>=1 && alone && drive.crash_shots) view.slow_wanted=drive.big_crashes++%unsigned(t.crash_slow_every)==0;
    }
    view.crash_time+=seconds;view.take_time+=seconds;
    const float rolled=std::acos(std::clamp(dot(roof,view.roof),-1.f,1.f))/dt;view.roof=roof;
    if(std::isfinite(rolled)) view.tumble+=(rolled-view.tumble)*(1-std::pow(.9f,dt*60)); // Paradise's smoothing.
    bool steered=false;for(const auto& p:drive.players) if(p.racer==racer) steered=p.touched>.4f || p.impact_time; // The gas is often still down as you crash.
    if(view.slow_wanted && view.crash_time>.05f) {
        view.slow_wanted=false;
        if(!steered && !slow_motion(memory) && !memory.load<std::uint32_t>(0x598194)) {memory.store<std::uint32_t>(0x598194,1);view.crash_slow=std::max(t.crash_slow_seconds,.05f);}
    } else if(view.crash_slow>0 && (view.crash_slow-seconds<=0 || !drive.crash_shots)) end_crash_slow(memory,view);
    else if(view.crash_slow>0) view.crash_slow-=seconds;
    if(!drive.crash_shots) {if(view.take) shot.cut=true;view.take=0;return;}

    const auto going=fast>2?unit_flat(view.velocity):unit_flat(view.crash_way*-1);const Vector right{going[2],0,-going[0]},chest{0,.5f,0};
    const auto open=[&](Vector way,float far) {return t.camera_walls>0?open_way(memory,body,at+chest,at+way*far+Vector{0,.8f,0}):1.f;};
    const auto begin=[&](unsigned take) {
        if(take!=view.take) shot.cut=true;
        view.take=take;view.take_time=view.hidden=view.calm=0;view.take_room=1;view.seen=at;
    };
    const float hand=drive.random()<0?-1.f:1.f;
    const auto close=[&] {
        // Three quarters on, from the side with room; round towards the back if a wall is there.
        float best=0;Vector chosen{};
        for(const float angle:{50.f,90.f,130.f}) for(const float side:{hand,-hand}) {
            const auto way=going*std::cos(angle*degrees)+right*(side*std::sin(angle*degrees));const float room=open(way,5.5f);
            if(room>best+.05f) {best=room;chosen=way;}
        }
        if(best<.75f) return false;
        begin(1);view.take_way=chosen;return true;
    };
    const auto verge=[&] {
        if(!roadside(memory,body,at,view.velocity,.75f,40,hand,view.spot)) return false;
        begin(4);return true;
    };
    if(steered) {if(view.take) begin(0);return;}
    if(first) {
        // The close one leads, as in Paradise; the others take their turn.
        const auto turn=(drive.crash_count-1)%4;
        if(roof[1]>.574f && turn!=3) {if(turn!=1 || !verge()) close();} // Upright: within 55 degrees.
    } else {
        const bool rolling=view.tumble>t.crash_tumble_turn && fast>14;view.calm=rolling?0:view.calm+seconds;
        if(rolling && view.take!=2 && view.take!=3 && view.cuts<2 && view.take_time>.8f && view.crash_time<4) {
            const bool ahead_clear=open(going,9)>=1;const float side=open(right*hand,9)>=open(right*-hand,9)?hand:-hand;
            if(ahead_clear && drive.crash_count%2) {++view.cuts;begin(2);view.take_way=going;}
            else if(open(right*side,9)>.6f) {++view.cuts;begin(3);view.take_way=right*side;}
            else if(ahead_clear) {++view.cuts;begin(2);view.take_way=going;}
        } else if((view.take==2 || view.take==3) && view.calm>.5f && view.take_time>t.crash_shot_seconds && view.cuts<2 && view.crash_time<4) {++view.cuts;if(!close()) begin(0);}
    }
    if(!view.take) return;
    if(view.take==4) {
        view.hidden=open_way(memory,body,at+chest,view.spot)<1?view.hidden+seconds:0;
        if(length(at-view.spot)>60 || view.hidden>.4f) {begin(0);return;}
        film(shot,view.spot,view.seen,at,8,dt);return;
    }
    // Moving with the wreck, softened so it does not jump about with every knock.
    view.seen=view.seen+(at-view.seen)*(1-std::exp(-dt/.05f));
    const float pace=std::min(fast/40,1.f),far=view.take==1?5.f-.8f*std::min(view.take_time/3,1.f):std::lerp(3.5f,9.f,pace);
    auto eye=view.seen+view.take_way*far+Vector{0,view.take==1?.9f:std::lerp(.5f,1.f,pace),0};
    above_ground(memory,body,eye,.4f);
    std::swap(view.room,view.take_room);keep_clear(drive,view,memory,body,at+chest,eye,dt);std::swap(view.room,view.take_room);
    if(const auto off=eye-at;length(off)<2.8f) eye[1]=at[1]+std::sqrt(std::max(2.8f*2.8f-off[0]*off[0]-off[2]*off[2],0.f));
    aim(shot,eye,view.seen+Vector{0,.2f,0},half_tangent(60));
}
// Paradise's crash view: hangs behind the way the car was going, close when it is
// slow and further off when fast, and hardly turns while the wreck tumbles.
const ParadiseDrive::Shot* crash_view(Memory& memory,ParadiseDrive& drive,ParadiseDrive::View& view,std::uint32_t racer,float dt,bool had) {
    const auto& t=drive.tuning;auto& shot=view.shot;
    const auto model=memory.load<std::uint32_t>(racer+0xCEC),body=memory.load<std::uint32_t>(racer+8);
    if(!model || !body) return nullptr;
    const auto at=load(memory,model+0xD00+0x30),raw=load(memory,body+0x60);
    if(!finite(at) || !finite(raw)) return nullptr;
    const float frames=dt*60;
    if(!view.crashed || length(at-view.place)>length(raw)*dt*3+5) {
        end_crash_slow(memory,view);view.crashed=true;view.take=view.cuts=0;view.crash_time=view.take_time=view.tumble=0;view.slow_wanted=false;view.crash_speed=length(raw);view.crash_blend=.0001f;view.place=at;view.velocity=raw;view.impact=.7f;
        auto way=length(raw)>1?unit(raw*-1):unit(load(memory,memory.load<std::uint32_t>(body+0x10)+0x20)*-1);
        way[1]=std::abs(way[1])+.1f;view.crash_way=unit(way);
        view.crash_far=std::lerp(t.crash_distance_slow,t.crash_distance_fast,std::min(length(raw)/25,1.f));had=false;
    }
    // How the wreck really moves: the body's own speed stops counting in a crash.
    const auto moved=(at-view.place)*(1/dt);view.place=at;
    if(length(moved-view.velocity)>2.3f) view.impact=std::max(view.impact,.3f);
    view.velocity=view.velocity+(moved-view.velocity)*std::min(.3f*frames,1.f);
    const float fast=length(view.velocity),plane=std::hypot(view.velocity[0],view.velocity[2]);
    view.crash_blend+=(.95f-view.crash_blend)*(1-std::pow(.99f,dt));view.crash_blend=std::clamp(view.crash_blend,.0001f,.01f);
    if(plane>2) {
        const float fall=std::sqrt(std::clamp(view.velocity[1]*view.velocity[1],.1f*plane,.6f*plane))*.6f;
        const auto wanted=unit(Vector{-view.velocity[0],fall,-view.velocity[2]});
        view.crash_way=unit(view.crash_way+(wanted-view.crash_way)*(1-std::pow(1-view.crash_blend,frames)));
    }
    const float back=drive.event.racer==racer && drive.event.burning>0?4.f:0.f; // Room for the blast.
    view.crash_far+=(std::lerp(t.crash_distance_slow,t.crash_distance_fast,std::min(fast/25,1.f))+back-view.crash_far)*(1-std::pow(.9f,frames));
    shot.eye=at+view.crash_way*view.crash_far;
    Frame frame{{},{},unit(at-shot.eye)};
    frame.side=unit(cross(Vector{0,1,0},frame.ahead));frame.up=cross(frame.ahead,frame.side);
    shot.eye[1]+=t.crash_height;keep_clear(drive,view,memory,body,at+Vector{0,.4f,0},shot.eye,dt);
    view.impact*=std::pow(.94f,frames);view.shaking+=dt;
    const float shake=view.impact*3*degrees*t.camera_shake*std::sqrt(drive.steady);
    frame=turned(frame,{noise(view.shaking*12+50)*shake,noise(view.shaking*9+100)*shake,noise(view.shaking*7)*shake});
    shot.ahead=unit(frame.ahead);shot.up=unit(frame.up);shot.width=half_tangent(t.crash_fov)*1.2f;
    shot.valid=finite(shot.eye) && finite(shot.ahead) && finite(shot.up);
    shot.cut=!had;crash_take(memory,drive,view,racer,model,body,at,dt);return shot.valid?&shot:nullptr;
}
// The title stops reading the pedals in a crash, so read the pad where it does (5DD12).
std::uint32_t pad_data(const Memory& memory,std::uint32_t body,std::uint32_t& set) {
    const auto owner=memory.load<std::uint32_t>(body+0x1030),holder=owner?memory.load<std::uint32_t>(owner+0x4560):0,pad=holder?memory.load<std::uint32_t>(holder):0;
    set=pad?memory.load<std::uint32_t>(pad):0;
    return pad && memory.load<std::uint32_t>(pad+8) && !memory.load<std::uint32_t>(pad+0x20)?memory.load<std::uint32_t>(pad+4):0;
}
// The title puts a wreck that has come to rest to sleep (body +868) and from then on
// throws away every push it is given; only a new collision wakes it. A race car is
// even put back to sleep on every step it does less than half a metre per second
// (5F731). So this wakes the wreck and gives it its new speed outright.
void launch(Memory& memory,std::uint32_t body,Vector add,float spin,Vector axis) {
    if(!finite(add)) return;
    memory.store<std::uint32_t>(body+0x868,0);
    const auto now=load(memory,body+0x60)+add;if(!finite(now)) return;
    store(memory,body+0x60,now);memory.store(body+0x134,std::bit_cast<std::uint32_t>(length(now)));
    if(spin!=0) turn_body(memory,body,axis,spin);
}
// Up on the stick is away from whichever camera is showing the wreck, the title's or ours.
Vector stick_ahead(const Memory& memory,const ParadiseDrive::View& view,std::uint32_t matrix) {
    const auto holder=memory.load<std::uint32_t>(0x443EB0),camera=holder?memory.load<std::uint32_t>(holder):0,frame=camera?memory.load<std::uint32_t>(camera+4):0;
    if(frame) if(auto ahead=load(memory,frame+0x30);finite(ahead)) {ahead[1]=0;if(length(ahead)>.1f) return unit_flat(ahead);}
    return unit_flat(view.crashed?view.crash_way*-1:load(memory,matrix+0x20));
}
// Burnout 3's aftertouch: in a crash the stick pushes the wreck about, and holding
// boost slows time meanwhile. That boost was needed to steer at all is Burnout 3's
// rule, dropped here. The push is Paradise's, measured from the camera.
void aftertouch(Memory& memory,ParadiseDrive& drive,std::uint32_t racer,std::uint32_t body,float dt) {
    const auto& t=drive.tuning;const int index=human(memory,racer);if(index<0) return;
    auto& p=player(drive,index,racer);auto& view=drive.views[unsigned(index)];
    std::uint32_t set=0;const auto data=pad_data(memory,body,set);
    const float pressed=data && set<4?real(memory,data+(memory.load<std::uint32_t>(0x3516F4+set*12)?0xA8:0x84)):0;
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    // After a Crashbreaker it comes by itself, as in Burnout 3: the blast slows time and
    // the stick steers the burning wreck.
    const bool flying=index==0 && drive.event.racer==racer && drive.event.flight>0;
    if(flying) drive.event.flight-=dt;
    const bool on=(drive.takedowns || drive.special(memory)) && t.aftertouch>0 && data && set<4 && (flying || real(memory,body+0x868)<1);
    const bool slow=on && (flying || pressed>.3f);
    const auto second=memory.load<std::uint32_t>(0x2FE374);const bool alone=!second || human(memory,second)<0;
    if(flying && view.crash_slow>0 && !p.impact_time) {view.crash_slow=0;p.impact_time=true;} // Slow already: that goes on.
    if(slow && t.impact_time>0 && alone && !p.impact_time && !slow_motion(memory) && !memory.load<std::uint32_t>(0x598194)) {memory.store<std::uint32_t>(0x598194,1);p.impact_time=true;}
    if(!slow && p.impact_time) {p.impact_time=false;if(slow_motion(memory)) normal_speed(memory);else memory.store<std::uint32_t>(0x598194,0);}
    const auto velocity=load(memory,body+0x60),at=load(memory,matrix+0x30);const float mass=real(memory,body+0x130);
    if(!finite(velocity) || !finite(at) || !(mass>0)) return;
    if(on) {
        const float x=std::clamp(real(memory,data+0xB4),-1.f,1.f),y=std::clamp(real(memory,data+0xB8),-1.f,1.f);
        const auto forward=stick_ahead(memory,view,matrix);
        const auto right=cross(forward,Vector{0,1,0});
        if(std::isfinite(x) && std::isfinite(y) && std::hypot(x,y)>.15f) {
            p.touched+=dt;
            // Newtons for the 1589 kg car, so scaled to this one. In the air it is what
            // picks the landing place, so it pushes harder there (OURS).
            const bool air=flying || open_way(memory,body,at+Vector{0,.2f,0},at-Vector{0,1.6f,0})>=1;
            const float size=mass/1589*t.aftertouch*(air?std::max(t.breaker_steer_push,0.f):1);
            auto force=(right*(x*12000)+forward*(y*(y>=0?8000.f:air?12000.f:20000.f)))*(1.5f*size);
            const float with=length(velocity)>.1f?dot(unit(force),unit(velocity)):0;
            if(with>0 && !air) force=force*(1-with);
            else if(with>0 && !flying) force=force*(1-with*std::min(length(velocity)/60,1.f)); // OURS: so that away still means something in the air.
            store(memory,body+0x80,load(memory,body+0x80)+force*dt);
            // And a tip about an arm of four metres.
            const auto lever=cross(right*(x<0?-4.f:4.f),Vector{0,1400*std::abs(x)*size*dt,0})+cross(forward*(y<0?-4.f:4.f),Vector{0,1400*std::abs(y)*size*dt,0});
            store(memory,body+0x90,load(memory,body+0x90)+lever);
        }
    }
    if(p.touched<.25f || !drive.takedowns) return;
    // Steered into a rival: an aftertouch takedown.
    for(std::uint32_t it=0x464220;it<0x470460;it+=0x3090) {
        const auto b=memory.load<std::uint32_t>(it+8);
        if(memory.load<std::uint32_t>(it+4)==UINT32_MAX || !b || memory.load<std::uint32_t>(it+0xCD0) || real(memory,b+0xE58)>0) continue;
        const auto m=memory.load<std::uint32_t>(b+0x10);if(!m) continue;
        const auto gap=at-load(memory,m+0x30);
        if(!finite(gap) || std::abs(dot(gap,load(memory,m)))>2.3f || std::abs(dot(gap,load(memory,m+0x20)))>3.8f || std::abs(gap[1])>1.6f) continue;
        if(length(load(memory,b+0x60)-velocity)<3) continue;
        auto& rival=p.rival(it);rival.clear=-1;rival.revenge=false;
        wreck(drive,rival,"Aftertouch Takedown!");p.chain=0;award(drive,p,memory,rival);
        rival.slam=1000;drive.takedown={}; // The camera stays with your own wreck.
    }
}
float ParadiseDrive::random() {
    seed=seed*1664525u+1013904223u;return float(seed>>8)*(2.f/16777216.f)-1;
}
const ParadiseDrive::Shot* ParadiseDrive::shot(std::uint32_t racer) const {
    for(const auto& view:views) if(racer && view.racer==racer && view.shot.valid) return &view.shot;
    return nullptr;
}
void ParadiseDrive::end_takedown(Memory& memory) {
    takedown={};
    if(slowed) {if(slow_motion(memory)) normal_speed(memory);else memory.store<std::uint32_t>(0x598194,0);}
    slowed=false;
}
void ParadiseDrive::watch(Memory& memory,std::uint64_t step) {
    for(auto& p:players) if(p.racer && memory.load<std::uint32_t>(p.racer+0xCD0)) {p.stunt_time=0;p.stunt_wait=-1;} // A crash is no landing.
    // The computer driver copies the whole car, so it must not find our springs, our
    // quick steering or a half-finished drift on it: it lost control and crashed over
    // and over while the finish cameras watched.
    for(unsigned i=0;i<players.size();++i) {
        const auto racer=memory.load<std::uint32_t>(0x2FE370+i*4);
        if(human(memory,racer)!=int(i) || !finished(memory,racer)) continue;
        const auto body=memory.load<std::uint32_t>(racer+8);if(!body) continue;
        free_stick(*this,int(i),memory,body,false);set_springs(*this,int(i),memory,body,tuning,0);
        auto& p=players[i];if(p.racer!=racer) continue;
        const auto slide=memory.load<std::uint32_t>(body+0xFBC);
        if(p.drifting && (slide==1 || slide==2)) memory.store<std::uint32_t>(body+0xFBC,0);
        p.car={};p.drifting=p.settled=p.looks=p.donut=false;p.spinning=p.launch=0;
    }
    if(views[0].step+2<step) for(auto& p:players) if(p.impact_time) {p.impact_time=false;if(slow_motion(memory)) normal_speed(memory);}
    for(auto& view:views) if(view.step+2<step) end_crash_slow(memory,view);
    if(!slowed && !takedown.victim) return;
    if(!takedown_camera || !takedowns || views[0].step+2<step) end_takedown(memory);
}
const ParadiseDrive::Shot* ParadiseDrive::step_camera(Memory& memory,std::uint32_t wrapper,std::uint32_t racer,std::uint64_t step) {
    const int index=human(memory,racer);
    if(index<0) return nullptr;
    const bool still=!camera && !takedown_camera && !special(memory); // The title keeps its own cameras; a crash can still be steered.
    if(demo(memory) || (still && !takedowns)) {views[unsigned(index)].shot.valid=false;return nullptr;} // Nothing of the race is left in a replay.
    auto& view=views[unsigned(index)];
    if(view.racer!=racer) {view={};view.racer=racer;}
    if(view.step==step) return view.shot.valid?&view.shot:nullptr;
    view.step=step;
    const bool had=view.shot.valid;view.shot.valid=view.shot.cut=false;
    const auto body=memory.load<std::uint32_t>(racer+8);
    const auto mode=memory.load<std::uint32_t>(wrapper+0x170+memory.load<std::uint32_t>(wrapper+0x228)*0xBC);
    const float dt=real(memory,0x598188);
    if(!(dt>0) || dt>.1f) {view.ready=false;end_takedown(memory);return nullptr;}
    if(memory.load<std::uint32_t>(racer+0xCD0)) {
        view.ready=false;end_takedown(memory);
        aftertouch(memory,*this,racer,body,dt);
        if(index==0 && event.totalled && raging(memory)) {end_crash_slow(memory,view);return totalled_view(memory,racer,view,body,dt,had);}
        // Mode A is the title's view of a crash in a race; its others are staged.
        // A Crash junction keeps the title's own.
        const auto kind=memory.load<std::uint32_t>(0x34AB58);
        if(!camera || tuning.crash_camera<=0 || mode!=0xA || kind==7 || kind==0xE) {end_crash_slow(memory,view);view.crashed=false;return nullptr;}
        return crash_view(memory,*this,view,racer,dt,had);
    }
    if(auto& p=players[unsigned(index)];p.impact_time) {p.impact_time=false;if(slow_motion(memory)) normal_speed(memory);}
    end_crash_slow(memory,view);view.crashed=false;
    if(still) {view.ready=false;end_takedown(memory);return nullptr;}

    // Burnout 3: orbit the wreck in slow motion. One player only, since the
    // slow motion is shared.
    if(index==0 && takedown.victim) {
        const auto second=memory.load<std::uint32_t>(0x2FE374);
        const bool alone=!second || human(memory,second)<0;
        const auto model=memory.load<std::uint32_t>(takedown.victim+0xCEC);
        const auto at=model?load(memory,model+0xD00+0x30):Vector{};
        const auto away=at-centre(memory,racer);
        const bool usable=takedown_camera && takedowns && alone && model && finite(at) && length(away)<400 && memory.load<std::uint32_t>(takedown.victim+0xCD0);
        if(!usable || (takedown_orbit && takedown.time>=tuning.takedown_camera_seconds)) end_takedown(memory);
        else if(!takedown_orbit) {if(const auto* cut=takedown_view(memory,wrapper,racer,view,body,mode,dt,had)) return cut;}
        else {
            auto& cut=view.shot;const auto wreck_body=memory.load<std::uint32_t>(takedown.victim+8);
            const auto seat=[&](float angle) {return at+Vector{std::sin(angle),0,std::cos(angle)}*tuning.takedown_camera_distance+Vector{0,tuning.takedown_camera_height,0};};
            const auto open=[&](float angle) {return tuning.camera_walls>0?open_way(memory,wreck_body,at+Vector{0,.4f,0},seat(angle)):1.f;};
            if(takedown.wanted) {
                takedown.wanted=false;cut.cut=true;
                // Like Burnout 3, start 35 degrees off straight behind. It picks
                // the side from the road; we take the way round with the most room,
                // because against a wall the other one ends inside the car.
                const auto ahead=load(memory,memory.load<std::uint32_t>(body+0x10)+0x20);
                const float behind=std::atan2(ahead[0],ahead[2])+pi,first=random()<0?-1.f:1.f,sweep=tuning.takedown_camera_turn*tuning.takedown_camera_seconds*degrees;
                float best=-1;view.room=1;takedown.pace=1;
                for(const float start:{-35.f,20.f,70.f,-90.f}) for(const float turn:{first,-first}) {
                    if(best>.97f) break;
                    const float from=behind+turn*start*degrees;float room=1;
                    for(unsigned i=0;i<5;++i) room=std::min(room,open(from+turn*sweep*float(i)/4));
                    if(room>best+.03f) {best=room;takedown.turn=turn;takedown.angle=from;}
                }
                if(!slow_motion(memory) && !memory.load<std::uint32_t>(0x598194)) {memory.store<std::uint32_t>(0x598194,1);slowed=true;}
            }
            const float seconds=slow_motion(memory)?dt*4:dt;
            takedown.time+=seconds;
            // The wreck moves: stop short of a wall, and back away from one that comes too close.
            const float want=open(takedown.angle)<.85f?-1.f:open(takedown.angle+takedown.turn*20*degrees)<.85f?0.f:1.f;
            takedown.pace+=std::clamp(want-takedown.pace,-6*seconds,6*seconds);
            takedown.angle+=takedown.turn*takedown.pace*tuning.takedown_camera_turn*degrees*seconds;
            cut.eye=seat(takedown.angle);
            keep_clear(*this,view,memory,wreck_body,at+Vector{0,.4f,0},cut.eye,dt);
            // Never inside the car: with no room beside it, look from above.
            if(const auto off=cut.eye-at;length(off)<3.6f) cut.eye[1]=at[1]+std::sqrt(std::max(3.6f*3.6f-off[0]*off[0]-off[2]*off[2],0.f));
            cut.ahead=unit(at-cut.eye);cut.up=unit(Vector{0,1,0}-cut.ahead*cut.ahead[1]);
            cut.width=half_tangent(tuning.takedown_camera_fov)*4/3;cut.valid=true;
            view.in_takedown=true;view.ready=false;return &cut;
        }
    }
    return gameplay_view(memory,wrapper,racer,view,body,mode,dt,had,false);
}
// Paradise's takedown view. No cut: the camera flies from where it is to the wreck,
// on your side of it, and back. Every so often, and in a chain, it cuts to a roadside
// or travelling shot on the way; a revenge takedown closes in on the wreck in three steps.
const ParadiseDrive::Shot* ParadiseDrive::takedown_view(Memory& memory,std::uint32_t wrapper,std::uint32_t racer,View& view,std::uint32_t body,std::uint32_t mode,float dt,bool had) {
    auto& k=takedown;const auto& t=tuning;
    const auto model=memory.load<std::uint32_t>(k.victim+0xCEC),wreck=memory.load<std::uint32_t>(k.victim+8);
    if(!model || !wreck) {end_takedown(memory);return nullptr;}
    const auto at=load(memory,model+0xD00+0x30),me=centre(memory,racer);const Vector chest{0,.4f,0};
    const float seconds=slow_motion(memory)?dt*4:dt,fly=std::max(t.takedown_fly_seconds,.05f);
    if(k.wanted) {
        k.wanted=false;++takedown_count;k.place=k.seen=at;k.speed=-1;
        const auto every=unsigned(std::max(t.takedown_cut_every,0.f));
        k.kind=k.revenge && t.takedown_revenge>0?2:every && (k.chain>1 || takedown_count%every==0)?1:0;
        // From the wreck towards you, or the nearest direction with room.
        const auto to=unit_flat(me-at);const float turn=std::atan2(to[0],to[2]);float best=-1;
        for(const float off:{0.f,35.f,-35.f,70.f,-70.f,110.f,-110.f,180.f}) {
            const Vector way{std::sin(turn+off*degrees),0,std::cos(turn+off*degrees)};
            const float room=t.camera_walls>0?open_way(memory,wreck,at+chest,at+way*t.takedown_far+Vector{0,1.5f,0}):1.f;
            if(room>best+.1f) {best=room;k.way=way;}
            if(best>.95f) break;
        }
        if(!slow_motion(memory) && !memory.load<std::uint32_t>(0x598194)) {memory.store<std::uint32_t>(0x598194,1);slowed=true;}
    }
    k.time+=seconds;
    // The protection starts to run out only once you can see again.
    for(auto& p:players) if(p.racer==racer && t.safe_seconds>0) p.safe=std::max(p.safe,t.safe_seconds);
    const float moved=length(at-k.place)/dt;k.place=at;
    if(std::isfinite(moved)) {if(k.speed<0) k.speed=k.time>seconds?std::min(moved,60.f):-1;else k.speed+=(std::min(moved,60.f)-k.speed)*(1-std::pow(.9f,seconds*60));}
    k.still=k.speed>=0 && k.speed<1.5f?k.still+seconds:0;
    k.seen=k.seen+(at-k.seen)*(1-std::exp(-dt/.05f));
    const auto away=[&] {k.leaving=true;k.left=0;if(slowed && slow_motion(memory)) normal_speed(memory);slowed=false;};
    // Your own view goes on underneath, so there is always somewhere to fly back to.
    const auto* under=gameplay_view(memory,wrapper,racer,view,body,mode,dt,had,true);
    const bool home=under!=nullptr;const Shot base=view.shot;auto& shot=view.shot;
    const float half=half_tangent(60);
    const auto finish=[&](bool cut) {end_takedown(memory);if(!home || !camera) {shot.valid=false;return static_cast<const Shot*>(nullptr);}shot=base;shot.cut=cut || base.cut;return static_cast<const Shot*>(&shot);};
    const auto seat=[&](float far,float high) {
        auto eye=k.seen+k.way*far+Vector{0,high,0};above_ground(memory,wreck,eye,.4f);
        std::swap(view.room,k.room);keep_clear(*this,view,memory,wreck,at+chest,eye,dt);std::swap(view.room,k.room);
        if(const auto off=eye-at;length(off)<2.8f) eye[1]=at[1]+std::sqrt(std::max(2.8f*2.8f-off[0]*off[0]-off[2]*off[2],0.f));
        return eye;
    };
    const float pace=std::clamp(k.speed/40,0.f,1.f);
    Shot there;aim(there,seat(std::lerp(t.takedown_near,t.takedown_far,pace),std::lerp(1.f,1.5f,pace)),k.seen,half);
    if(!there.valid) return finish(true);
    // Part way between two views: round by the shorter way, and over your own car.
    const auto between=[&](const Shot& from,const Shot& to,float part) {
        const float yaw=std::atan2(from.ahead[0],from.ahead[2]),pitch=std::asin(std::clamp(from.ahead[1],-1.f,1.f));
        const float turn=wrap(std::atan2(to.ahead[0],to.ahead[2])-yaw),tip=std::asin(std::clamp(to.ahead[1],-1.f,1.f))-pitch;
        shot.eye=from.eye+(to.eye-from.eye)*part;
        const auto off=shot.eye-me;const float flat=off[0]*off[0]+off[2]*off[2],over=std::sqrt(std::max(3.2f*3.2f-flat,0.f));
        if(over>0 && off[1]<over) shot.eye[1]+=(over-off[1])*std::sin(part*pi);
        const auto ahead=heading(yaw+turn*part,pitch+tip*part);
        shot.ahead=unit(ahead);const auto level=unit(Vector{0,1,0}-shot.ahead*shot.ahead[1]);
        shot.up=unit(from.up*(1-part)+level*part);shot.up=unit(shot.up-shot.ahead*dot(shot.up,shot.ahead));
        shot.width=std::lerp(from.width,to.width,part);
        shot.valid=finite(shot.eye) && finite(shot.ahead) && finite(shot.up);
    };
    // OURS: a soft start and stop. Paradise starts at full tilt and hides that in blur.
    const auto ease=[](float part) {part=std::clamp(part,0.f,1.f);return part*part*(3-2*part);};
    if(k.leaving) {
        k.left+=seconds;if(k.left>=fly || !home) return finish(false);
        between(there,base,ease(k.left/fly));shot.cut=false;return shot.valid?&shot:finish(true);
    }
    if(!home || k.time>=fly) {shot=there;shot.cut=!had || (!home && k.time<=seconds);}
    else {between(base,there,ease(k.time/fly));shot.cut=base.cut || !had;}
    if(k.kind==2) {
        // First a look back from your own car, then off to the wreck.
        if(k.time<1) {
            const auto line=unit_flat(at-me);Shot back;aim(back,me-line*1.5f+Vector{0,1.35f,0},k.seen,half_tangent(85));
            if(home && k.time<.2f) between(base,back,k.time/.2f);
            else if(k.time<.5f) shot=back;
            else between(back,there,ease((k.time-.5f)/.5f));
            shot.cut=!had;return shot.valid?&shot:finish(true);
        }
        const unsigned part=k.time<1.6f?1:k.time<2.2f?2:3;
        if(k.time>=2.8f) return finish(true);
        const float since=k.time-(part==1?1.f:part==2?1.6f:2.2f);
        constexpr float far[]={8,8,5.5f,3.6f},high[]={1.5f,1.5f,1.1f,.8f};
        aim(shot,seat(far[part]-since*.5f,high[part]),k.seen,half);shot.cut=part!=k.part;k.part=part;
        view.in_takedown=true;return shot.valid?&shot:finish(true);
    }
    if(k.kind==1 && k.time>=1) {
        if(!k.part) {
            const float hand=random()<0?-1.f:1.f;Vector going=load(memory,wreck+0x60);
            if(!finite(going) || length(going)<2) going=k.way*k.speed;
            const auto way=unit_flat(going);const Vector right{way[2],0,-way[0]};
            const float side=open_way(memory,wreck,at+chest,at+right*(hand*7)+Vector{0,1,0})>=open_way(memory,wreck,at+chest,at+right*(-hand*7)+Vector{0,1,0})?hand:-hand;
            // The travelling shot needs a wreck that still moves; the other a place to stand.
            if(k.speed<14 || takedown_count%2) k.part=roadside(memory,wreck,at,way*k.speed,.5f,40,hand,k.spot)?1:0;
            if(!k.part && k.speed>=6) {k.part=2;k.way=right*side;k.room=1;}
            if(!k.part) k.kind=0;
            shot.cut=k.part!=0;
        }
        if(k.kind==1) {
            const bool started=k.time-1<=seconds;
            if(k.time>=1+t.takedown_cut_seconds) return finish(true);
            if(k.part==1) {
                k.hidden=open_way(memory,wreck,at+chest,k.spot)<1?k.hidden+seconds:0;
                if(k.hidden>.4f || length(at-k.spot)>60) return finish(true);
                if(started) k.seen=at;
                const bool cut=shot.cut;aim(shot,k.spot,k.seen,half*std::clamp(4/std::max(length(k.seen-k.spot),.5f),.35f,1.f));shot.cut=cut && started;
            } else {const bool cut=shot.cut;aim(shot,seat(std::lerp(3.5f,9.f,pace),std::lerp(.5f,1.f,pace)),k.seen,half);shot.cut=cut && started;}
            view.in_takedown=true;return shot.valid?&shot:finish(true);
        }
    }
    if(k.time>=t.takedown_leave_seconds || (k.time>1 && k.still>.2f)) away(); // A wreck lying still is over sooner.
    return shot.valid?&shot:finish(true);
}
const ParadiseDrive::Shot* ParadiseDrive::gameplay_view(Memory& memory,std::uint32_t wrapper,std::uint32_t racer,View& view,std::uint32_t body,std::uint32_t mode,float dt,bool had,bool forced) {
    const int index=human(memory,racer);if(index<0) return nullptr;
    // Mode 1 is the chase view, 0 the bumper. Look back and the staged views stay.
    // Mode 2 is looking back: Paradise swings the same camera round to the front.
    const bool back=mode==2 && tuning.look_back>0;
    if((!camera && !forced) || (mode>1 && !back)) {view.ready=view.in_takedown=false;return nullptr;}
    const bool turned_round=back!=view.back;view.back=back;
    const bool bumper=mode==0;if(bumper!=view.bumper) {view.ready=false;view.bumper=bumper;}

    // Knocks stay a little stronger than the constant shake of speed.
    const auto& t=tuning;const float frames=dt*60,knocks=t.camera_shake*std::sqrt(steady);
    const auto blend=[frames](float& value,float target,float share) {value+=(target-value)*(1-std::pow(1-std::clamp(share,0.f,1.f),frames));};
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto nose=unit(load(memory,matrix+0x20)),velocity=load(memory,body+0x60);
    Vector middle{};
    if(wheel_middle(memory,body,middle)) {
        // Eased, so the springs do not shake the camera.
        if(view.measured) for(unsigned i=0;i<3;++i) blend(view.middle[i],middle[i],.03f);
        else {view.middle=middle;view.measured=true;}
    }
    const auto at=view.measured?load(memory,matrix+0x30)+load(memory,matrix)*view.middle[0]+load(memory,matrix+0x10)*view.middle[1]+load(memory,matrix+0x20)*view.middle[2]:centre(memory,racer);
    if(!finite(nose) || !finite(velocity) || !finite(at)) {view.ready=false;return nullptr;}
    const float speed=length(velocity),forward=dot(velocity,nose);
    const float sideways=speed>5?length(velocity-nose*forward)/speed:0;
    const bool drifting=handling?std::abs(players[unsigned(index)].car.scale)>=.1f:sideways>.17f && forward>15;
    const float top=std::max(real(memory,body+0xDA4),40.f)*mph,ratio=std::clamp(speed/top,0.f,1.f);
    const bool snap=!view.ready || memory.load<std::uint32_t>(wrapper+0x3A4)!=0 || length(at-view.place)>speed*dt*3+5;

    // Look where the car travels; in a drift, turn back to where it points.
    auto wanted=nose;
    if(forward>1) wanted=unit(nose+(velocity*(1/speed)-nose)*std::clamp((speed-1)*.1f,0.f,1.f)*(1-view.drift));
    if(snap) {
        const auto step_now=view.step;const auto kept=view.middle;const bool measured=view.measured;
        view={};view.racer=racer;view.step=step_now;view.middle=kept;view.measured=measured;view.ready=true;view.bumper=bumper;
        view.back=back;view.follow=wanted;view.velocity=velocity;view.yaw_spring=t.camera_yaw_spring*t.camera_snap;
        view.fov=t.camera_fov;
    }
    view.place=at;
    const float excess=std::max(speed-3,0.f),angle=std::acos(std::clamp(dot(view.follow,wanted),-1.f,1.f));
    view.follow=unit(turn_towards(view.follow,wanted,std::clamp(angle*std::clamp(excess*excess*.6f*dt,0.f,1.f),.01f*frames,.05f*frames)));
    blend(view.drift,drifting?1.f:0.f,drifting?.1f:.05f);

    // Jumps: the camera hangs back, stops turning and tips slowly to one side.
    const bool airborne=memory.load<std::uint32_t>(body+0xBD4)!=0;
    view.air_time=airborne?view.air_time+dt:view.air_time;
    const bool jumping=airborne && view.air_time>.15f;
    if(jumping) {
        if(!view.air) {view.air=true;view.roll_speed=(random()<0?-5:5)*degrees;}
        view.roll+=view.roll_speed*dt;
        if(view.roll>15*degrees) blend(view.roll_speed,0,.02f);
        blend(view.hang,.2f,.001f);blend(view.pitch_spring,.2f,.1f);blend(view.yaw_spring,.01f,.1f);
    } else {
        if(view.air && !airborne) {view.impact=std::max(view.impact,std::min(view.air_time,2.f)*3);view.air=false;}
        blend(view.roll,0,.25f);blend(view.hang,0,.1f);blend(view.pitch_spring,t.camera_pitch_spring,.1f);
        blend(view.yaw_spring,std::lerp(t.camera_yaw_spring*t.camera_snap,t.camera_drift_spring,view.drift),.1f);
    }
    if(!airborne) view.air_time=0;

    // The lagging angles. The swing point turns at once, the camera follows.
    const float limit=pi/8;
    const float yaw=std::atan2(view.follow[0],view.follow[2]);
    const float pitch=std::clamp(std::asin(std::clamp(view.follow[1],-1.f,1.f)),-limit,limit);
    if(snap) {view.yaw=yaw;view.pitch=pitch;}
    const float slack=(1-std::clamp(view.pitch_spring,0.f,1.f))*std::min(speed/mph*.02f,1.f);
    view.yaw=wrap(view.yaw+wrap(yaw-view.yaw)*std::clamp(view.yaw_spring*frames,0.f,1.f));
    view.pitch+=(pitch-view.pitch)*(1-std::pow(std::max(slack,0.f),frames));

    // Speed widens the view and boost widens it more, while the camera moves in.
    const bool boosting=memory.load<std::uint32_t>(racer+0x614)!=0 && speed>100*mph;
    view.boost=std::clamp(view.boost+(boosting?dt*.5f:-dt),0.f,1.f);
    const float boost=.5f-.5f*std::cos(view.boost*pi);
    if(!airborne) view.fov=t.camera_fov+(t.camera_fov_speed+t.camera_fov_boost*ratio*boost-t.camera_fov)*ratio;

    // How hard the car was just hit, as an impulse (N s), and how long it flew.
    auto jolt=velocity-view.velocity;view.velocity=velocity;
    if(handling && players[unsigned(index)].settled) jolt=players[unsigned(index)].knock;
    const float knock=length(jolt);
    if(knock>1.f*std::max(frames,1.f)) {
        const float hit=std::sqrt(knock*t.mass*knock*t.mass)*.0001f*std::min(speed/mph*.025f,1.f);
        view.impact=std::max(view.impact,std::min(hit,.8f));
    }

    auto& shot=view.shot;
    // Being hit, and hitting: a shiver that fades over a second.
    const auto& p=players[unsigned(index)];
    Vector shiver{};
    if(p.racer==racer && p.hit<1) {
        const float size=t.hit_shake*p.hit_size*(1-p.hit)*knocks;
        shiver={noise(p.hit*12+50)*size*.04f,noise(p.hit*6+100)*size*.03f,noise(p.hit*15.5f)*size*.04f};
    }
    if(bumper) {
        // Paradise's movement at Burnout 2's own place for it (530ED8 up and 530CC0
        // ahead, by car, from the car's centre), which is clear of the bodywork.
        const auto kind=memory.load<std::uint32_t>(racer+4);
        float high=kind<256?real(memory,0x530ED8+kind*4):0,far=kind<256?real(memory,0x530CC0+kind*4)-1:0;
        if(!(high>-.5f && high<1.5f)) high=.275f;
        if(!(far>.5f && far<4)) far=2;
        const auto up=unit(load(memory,matrix+0x10));
        const float yaw_now=std::atan2(nose[0],nose[2]),pitch_now=std::asin(std::clamp(nose[1],-1.f,1.f));
        const auto level=unit(cross(Vector{0,1,0},nose));
        const float lean_now=std::atan2(dot(up,level),dot(up,cross(nose,level)));
        if(snap) {view.yaw=yaw_now;view.pitch=pitch_now;view.lean=lean_now;}
        const auto follow=[&](float& value,float target,float spring) {value=wrap(value+wrap(target-value)*(1-std::pow(1-std::clamp(spring,0.f,1.f),frames)));};
        follow(view.yaw,yaw_now,t.bumper_yaw_spring);follow(view.pitch,pitch_now,t.bumper_pitch_spring);follow(view.lean,lean_now,t.bumper_roll_spring);
        const auto look=heading(view.yaw,view.pitch);
        Frame frame{{},cross(look,unit(cross(Vector{0,1,0},look))),look};frame.side=cross(frame.up,frame.ahead);
        shot.eye=centre(memory,racer)+up*high+nose*far;
        blend(view.impact,0,.06f);
        for(unsigned i=0;i<2;++i) {
            view.wobble_speed[i]+=(-view.wobble[i]-view.wobble_speed[i]+random()*3)*std::min(frames,1.f);
            view.wobble[i]+=view.wobble_speed[i]*dt*8;
        }
        // Paradise tips this view half as far again as the body itself.
        const float jar=std::min(view.impact,.7f)*3*degrees*knocks;
        frame=turned(frame,shiver+Vector{view.wobble[0]*jar+(p.racer==racer?p.rock[1]*1.5f:0),view.wobble[1]*jar,-view.lean+(p.racer==racer?p.rock[0]*1.5f:0)});
        shot.ahead=unit(frame.ahead);shot.up=unit(frame.up);
        shot.width=half_tangent(t.bumper_fov+(t.bumper_fov_boost-t.bumper_fov)*boost*ratio)*1.2f;
        shot.valid=finite(shot.eye) && finite(shot.ahead) && finite(shot.up) && std::isfinite(shot.width);
        shot.cut=snap || view.in_takedown || !had;view.in_takedown=false;
        if(!shot.valid) {view.ready=false;return nullptr;}
        return &shot;
    }
    const float down=t.camera_down_deg*degrees;
    const auto pivot=at-velocity*view.hang+heading(yaw,pitch)*(back?-t.camera_ahead:t.camera_ahead);
    Frame frame{{},heading(view.yaw,view.pitch+pi/2),heading(view.yaw,view.pitch)};
    if(back) frame.ahead=frame.ahead*-1;
    shot.eye=pivot+frame.up*t.camera_height-frame.ahead*t.camera_distance;
    frame.side=cross(frame.up,frame.ahead);frame=turned(frame,{down,0,0});
    const float zoom=half_tangent(view.fov);
    shot.eye=shot.eye+frame.ahead*(2.3f*(1-1/zoom));

    // Paradise's rumble: a recorded hand-held shake, 30 keys a second, that grows
    // with speed and with boost, plus a fine rattle. None of it in the air.
    view.shaking+=dt*30;
    if(shake.size()>1) {
        const float strength=(1-std::min(view.air_time,1.f))*(ratio+boost)*ratio*9*t.camera_shake*steady;
        const float noise=random();
        view.bump+=std::clamp(noise*noise*noise-view.bump,-.07f,.07f)*std::min(frames,1.f);
        view.shaking=std::fmod(view.shaking,float(shake.size()));
        const auto key=std::min(std::size_t(view.shaking),shake.size()-1);
        const auto sway=shake[key]+(shake[(key+1)%shake.size()]-shake[key])*(view.shaking-float(key));
        // Half-angle numbers, given for something 10 m away.
        auto angles=sway*(2*strength/10);angles[0]+=view.bump*.01f/10*strength;
        shot.eye=shot.eye-frame.up*(std::tan(angles[0])*10);
        frame=turned(frame,angles);
    }
    frame=turned(frame,{0,0,view.roll*std::sqrt(steady)});

    // The wobble after a landing or a hit.
    blend(view.impact,0,.06f);
    for(unsigned i=0;i<2;++i) {
        view.wobble_speed[i]+=(-view.wobble[i]-view.wobble_speed[i]+random()*3)*std::min(frames,1.f);
        view.wobble[i]+=view.wobble_speed[i]*dt*8;
    }
    const float wobble=view.impact*2*degrees*knocks;
    frame=turned(frame,shiver+Vector{view.wobble[0]*wobble,view.wobble[1]*wobble,0});
    shot.ahead=unit(frame.ahead);shot.up=unit(frame.up);
    if(snap || turned_round || view.in_takedown) view.room=1;
    keep_clear(*this,view,memory,body,at+Vector{0,.3f,0},shot.eye,dt);
    shot.width=zoom*1.2f;
    shot.valid=finite(shot.eye) && finite(shot.ahead) && finite(shot.up) && std::isfinite(shot.width);
    shot.cut=snap || turned_round || view.in_takedown || !had;view.in_takedown=false;
    if(!shot.valid) {view.ready=false;return nullptr;}
    return &shot;
}
std::optional<ParadiseDrive::Look> ParadiseDrive::look(std::uint32_t racer,std::uint64_t step,float fraction,bool paused) const {
    if(!racer) return {};
    // Burnout 3 rocks a slammed car's body. How far and how fast are OURS.
    if(takedowns) for(const auto& p:players) if(p.racer && p.racer!=racer) for(const auto& rival:p.rivals) if(rival.racer==racer && rival.wobble<.8f)
        return Look{rival.wobble_way*(1-rival.wobble/.8f)*5*degrees*std::sin(rival.wobble*15),0,0,false};
    if(!handling) return {};
    for(const auto& p:players) if(p.racer==racer && p.looks) {
        if(!paused && step>p.look_step+4) return {}; // A replay or demo is moving the car.
        // While paused the steps go on without the car, so it holds still.
        const float at=step==p.look_step?std::clamp(fraction,0.f,1.f):1.f;
        Look result{std::lerp(p.rock_before[0],p.rock[0],at),std::lerp(p.rock_before[1],p.rock[1],at),std::lerp(p.wheel_before,p.wheel,at),true};
        if(std::isfinite(result.roll) && std::isfinite(result.pitch) && std::isfinite(result.wheel)) return result;
    }
    return {};
}
// Paradise lets the tyres push the body below its centre, against springs that
// carry its weight. Roll is about the nose, pitch about the car's side.
void rock_body(const DriveTuning& t,ParadiseDrive::Player& p,float dt) {
    constexpr float gravity=9.81f;
    const float spring=std::max(t.body_spring,.01f),stiffness=std::min(gravity/spring,900.f);
    const std::array reach{std::max(t.track_rear,.2f),std::max(t.wheel_front,.2f)},arm{t.body_roll_arm,-t.body_dive_arm};
    p.rock_before=p.rock;p.wheel_before=p.wheel;
    const float quiet=std::exp(-std::max(t.body_damping,2*std::clamp(t.spring_settle,.1f,1.2f)*std::sqrt(stiffness))*dt);
    for(unsigned i=0;i<2;++i) {
        const float most=t.body_travel/reach[i];
        // What the car's own springs already do is not drawn twice.
        const float rest=std::clamp(p.load[i]*arm[i]*spring*t.body_swing*(1-std::clamp(t.real_springs,0.f,1.f))*(i==0?1/(1+std::max(t.anti_roll,0.f)):1.f)/(gravity*reach[i]*reach[i]),-most,most);
        p.rock_speed[i]=(p.rock_speed[i]+(rest-p.rock[i])*stiffness*dt)*quiet;
        p.rock[i]=std::clamp(p.rock[i]+p.rock_speed[i]*dt,-most*1.3f,most*1.3f);
    }
    p.load={};
}
// Paradise's stunts in the air, paid once the car is safely down: clean landings,
// flat spins and barrel rolls. When each counts is Paradise's, the boost is OURS.
void stunts(ParadiseDrive& drive,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    const auto& t=drive.tuning;const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20),spin=load(memory,body+0xD0);
    const auto clear=[&] {p.stunt_time=p.stunt_turn=p.stunt_roll=0;p.stunt_wait=-1;};
    if(!memory.load<std::uint32_t>(0x2FFDAC) || memory.load<std::uint32_t>(body+0xFE4) || !finite(up) || !finite(ahead) || !finite(spin)) {clear();return;}
    if(memory.load<std::uint32_t>(body+0xBD4)) {
        if(p.stunt_time<=0) {clear();p.stunt_nose=unit_flat(ahead);}
        p.stunt_wait=-1;p.stunt_time+=dt;p.stunt_turn+=spin[1]*dt;p.stunt_roll+=dot(spin,ahead)*dt;return;
    }
    if(p.stunt_time<=0) return;
    if(p.stunt_wait<0) p.stunt_wait=0;
    if((p.stunt_wait+=dt)<.2f) return;
    const float rolled=std::abs(p.stunt_roll)/degrees,turned=std::abs(p.stunt_turn)/degrees;
    const int rolls=rolled>=200?std::max(1,int((rolled+60)/360)):0,spins=int(turned/180);
    const bool clean=p.stunt_time>.75f && dot(unit_flat(ahead),p.stunt_nose)>std::cos(10*degrees);
    float paid=0;std::string text;
    if(up[1]>.7f) {
        if(rolls && t.stunt_roll>0) {paid=t.stunt_roll*rolls;text=rolls>1?"Barrel Roll x"+std::to_string(rolls)+"!":"Barrel Roll!";}
        else if(spins && t.stunt_spin>0) {paid=t.stunt_spin*spins;text="Flat Spin "+std::to_string(spins*180)+"!";}
        else if(clean && t.stunt_landing>0) {paid=t.stunt_landing;text="Clean Landing!";}
    }
    clear();if(paid<=0) return;
    earn(p,memory,paid);if(!drive.hiding) say(drive,p,std::move(text));
}
// Just before the original tyre model runs for a human car that is not crashed.
void title_drive_begin(Cpu& cpu,Memory& memory,std::uint32_t racer) {
    auto& drive=*cpu.drive;
    const int index=human(memory,racer);if(index<0) return;
    const auto body=memory.load<std::uint32_t>(racer+8);
    free_stick(drive,index,memory,body,drive.handling && !demo(memory));
    if(demo(memory) || !drive.handling) set_springs(drive,index,memory,body,drive.tuning,0);
    if((!drive.handling && !drive.takedowns) || demo(memory)) return;
    auto& p=player(drive,index,racer);const auto& t=numbers(drive,p,memory);
    if(drive.handling) set_springs(drive,index,memory,body,t,t.real_springs);
    p.hit+=std::clamp(real(memory,0x598188),0.f,.1f);
    if(const float dt=real(memory,0x598188);drive.handling && dt>0 && dt<.1f) {
        const auto& s=drive.springs[unsigned(index)];
        p.own_spring=s.body==body?s.kept[0]:real(memory,body+0xB8C);
        anti_roll(t,p,memory,body,dt);
    }
    p.force=load(memory,body+0xB0);p.torque=load(memory,body+0xC0);
    if(drive.handling) {
        const float dt=real(memory,0x598188);
        if(dt>0 && dt<.1f) {rock_body(t,p,dt);wall_glide(t,p,memory,body,dt);}
        // Until the drive below says otherwise, the original steers the wheels.
        p.looks=false;p.look_step=cpu.game_timing?cpu.game_timing->step:0;
    }
    if(drive.takedowns) {
        const float dt=real(memory,0x598188);
        if(dt>0 && dt<.1f) {
            takedown_clock(drive,p,memory,dt);
            // Everyone starts a race with the one bar.
            if(!memory.load<std::uint32_t>(0x2FFDAC)) {p.spare_bars=0;p.spare=0;}
            if(memory.load<std::uint32_t>(0x2FFDAC)) {road_rage(drive,p,memory,body,dt);traffic_clock(drive,p,memory,body,dt);slam_kick(p,memory,body,dt);takedown_rush(drive,p,memory,body,dt);}
        }
    }
    if(const float dt=real(memory,0x598188);drive.handling && dt>0 && dt<.1f) stunts(drive,p,memory,body,dt);
    p.begin_speed=load(memory,body+0x60);
}
// The gear buttons (bits 1 and 2 of +DB8) do nothing in an automatic, so both are
// the handbrake. Boost (bit 4) wins, since a keyboard may have it on the same key.
bool handbrake(const Memory& memory,std::uint32_t body,const DriveTuning& t) {
    return t.handbrake>0 && !memory.load<std::uint32_t>(body+0xF9C) && (memory.load<std::uint32_t>(body+0xDB8)&3) && !(memory.load<std::uint32_t>(body+0xDB8)&4);
}
// Paradise's jumps. How much the car leans as it leaves the ground decides whether
// it levels itself or rolls on; a quarter turn is a barrel roll, which steering
// against it catches once the roof is up again.
void fly(const DriveTuning& t,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt,bool first) {
    if(t.air_level<=0) return;
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto side=load(memory,matrix),up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20),velocity=load(memory,body+0x60),spin=load(memory,body+0xD0);
    const float mass=real(memory,body+0x130),stick=std::clamp(real(memory,body+0xDC4),-1.f,1.f),bank=std::abs(side[1]),speed=length(velocity),frames=dt*60;
    if(!finite(side) || !finite(up) || !finite(ahead) || !finite(velocity) || !finite(spin) || !(mass>0)) return;
    if(first) {p.roll_free=bank<=.125f?.3f*bank/.125f:std::min(1.f,.3f+.7f*(bank-.125f)/.125f);p.barrel=false;}
    if(bank>.3f) p.barrel=true;
    // Positive about the nose lifts +side, positive about the side drops the nose.
    const float roll=dot(spin,ahead),pitch=dot(spin,side),most=std::max(t.roll_limit,.1f)*2*pi;
    const bool levels=bank<.25f && p.roll_free<.3f && up[1]>0;
    float keep_roll=1-std::min(std::lerp(.05f,.01f,p.roll_free)*frames,1.f),keep_pitch=1;
    if(std::abs(roll)>most) keep_roll*=most/std::abs(roll);
    if(p.barrel && up[1]>.7f && stick*roll<0) keep_roll*=1-std::min(std::abs(stick)*.14f*frames,1.f);
    Vector add{};
    if(velocity[1]>0) {
        const float over=speed>1?dot(velocity,up)/speed:0; // The nose follows the flight path.
        add=add+side*((-over-pitch*10)*mass*dt);
        if(levels) add=add+ahead*((-side[1]-roll*10)*mass*dt);
    } else {
        keep_pitch=1-std::min(dt/.1f,1.f);
        if(levels) keep_roll*=keep_pitch;
    }
    auto momentum=load(memory,body+0xE0);
    momentum=momentum+ahead*(dot(momentum,ahead)*(keep_roll-1))+side*(dot(momentum,side)*(keep_pitch-1))+add;
    if(finite(momentum)) store(memory,body+0xE0,momentum);
    if(t.air_steer>0 && std::isfinite(stick)) turn_body(memory,body,up,-stick*t.air_steer*dt);
}
// The first moments on the ground after a long jump: no rebound, no tumbling.
void settle(const DriveTuning& t,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt) {
    if(p.landed>=t.landing_settle_seconds) return;
    const float part=1-p.landed/std::max(t.landing_settle_seconds,.01f),frames=dt*60;p.landed+=dt;
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    const auto side=load(memory,matrix),up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20);
    const float mass=real(memory,body+0x130),rising=dot(load(memory,body+0x60),up);
    // Paradise car data: at most .6 of the pitch, all of the roll and .1 of the bounce each 1/60 s.
    auto momentum=load(memory,body+0xE0);
    momentum=momentum+side*(dot(momentum,side)*(std::pow(1-std::min(part,.6f),frames)-1))+ahead*(dot(momentum,ahead)*(std::pow(1-std::min(part,.99f),frames)-1));
    if(finite(momentum)) store(memory,body+0xE0,momentum);
    if(rising>0 && mass>0) store(memory,body+0x80,load(memory,body+0x80)-up*(rising*mass*(1-std::pow(1-std::min(part,.1f),frames))));
}
// Both pedals down at a standstill: the rear wheels spin, steering swings the tail
// round the nose, and letting go of the brake shoves the car off. Also smoke from the title's own exhausts.
void burnout(ParadiseDrive& drive,const DriveTuning& t,ParadiseDrive::Player& p,Memory& memory,std::uint32_t body,float dt,float speed) {
    const bool racing=memory.load<std::uint32_t>(0x2FFDAC) && !memory.load<std::uint32_t>(body+0xFE4);
    const float gas=real(memory,body+0xDC8),brake=real(memory,body+0xDC0);
    const auto matrix=memory.load<std::uint32_t>(body+0x10);
    p.puff-=dt;
    if(racing && t.burnout_push>0 && gas>.97f && brake>.97f && speed<(p.spinning>0?6.f:.5f)) {
        p.spinning+=dt;p.launch=0;
        const float mass=real(memory,body+0x130),turning=std::min(p.spinning*160,110.f);
        const auto side=load(memory,matrix),up=load(memory,matrix+0x10);
        const float stick=std::clamp(real(memory,body+0xDC4),-1.f,1.f),now=dot(load(memory,body+0xD0),up);
        // The front wheels stay put, so the middle of the car moves sideways.
        const float want=t.donut_turn>0 && p.spinning>.3f && std::abs(stick)>.2f?-stick*t.donut_turn:0;
        if(want!=0 || p.donut) {turn_body(memory,body,up,std::clamp(want-now,-20*dt,20*dt));p.donut=want!=0 || std::abs(now)>.3f;}
        store(memory,body+0xB0,load(memory,body+0xB0)+(side*(p.donut?-now*t.wheel_front:0)-load(memory,body+0x60))*(mass*8));
        for(unsigned i=2;i<4;++i) real_to(memory,body+0x8A4+i*0x84,turning);
    } else if(p.spinning>0) {
        p.launch=racing && gas>.5f && brake<.2f && p.spinning>.3f?std::min(p.spinning,.8f):0;p.spinning=0;p.donut=false;
    }
    if(p.launch>0 && gas>.5f && brake<.2f) {
        p.launch-=dt;store(memory,body+0xB0,load(memory,body+0xB0)+load(memory,matrix+0x20)*(real(memory,body+0x130)*t.burnout_push));
    } else p.launch=0;
    const auto model=memory.load<std::uint32_t>(p.racer+0xCEC);
    if(t.exhaust<=0 || !model || p.puff>0 || !(p.spinning>0 || (racing && gas>.8f && speed<14))) return;
    p.puff=.05f;
    const int count=std::int8_t(memory.load<std::uint8_t>(model+0xCB4)),begin=std::int8_t(memory.load<std::uint8_t>(model+0xCB5));
    if(count<1 || count>4 || begin<0 || begin>32) return;
    const auto side=load(memory,matrix),up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20),at=load(memory,matrix+0x30);
    for(int i=0;i<count;++i) {
        const auto pipe=load(memory,model+0xA0+std::uint32_t(begin+i)*0x30);
        if(finite(pipe) && length(pipe)<5) drive.effect(0xB,p.racer,at+side*pipe[0]+up*pipe[1]+ahead*pipe[2],0,load(memory,body+0x60)-ahead*2);
    }
}
// Just after it: put back the forces from before and add ours.
void title_drive_end(Cpu& cpu,Memory& memory,std::uint32_t racer) {
    auto& drive=*cpu.drive;if(!drive.handling) return;
    const int index=human(memory,racer);if(index<0 || demo(memory)) return;
    auto& p=player(drive,index,racer);const auto& t=numbers(drive,p,memory);
    const auto body=memory.load<std::uint32_t>(racer+8),matrix=memory.load<std::uint32_t>(body+0x10);
    const float dt=real(memory,0x598188);if(!(dt>0) || dt>.1f) return;
    // Rows of the car's matrix. A positive stick turns towards -side.
    const auto side=load(memory,matrix),up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20);
    const auto velocity=load(memory,body+0x60),spin=load(memory,body+0xD0);
    // +180 is the world inverse inertia, which turns momentum (+E0) into spin.
    const Vector about{dot(load(memory,body+0x180),up),dot(load(memory,body+0x190),up),dot(load(memory,body+0x1A0),up)};
    const float mass=real(memory,body+0x130),yaw_inverse=dot(about,up);
    if(!finite(velocity) || !finite(spin) || !(mass>0) || !(yaw_inverse>0)) return;
    const float speed=length(velocity);

    // What something else did to the car since our last step.
    p.knock={};
    if(p.settled) {
        p.knock=velocity-p.expected;p.knock=p.knock-up*dot(p.knock,up);
        if(length(p.knock)>speed+100) p.knock={};
    }
    const bool settled=p.settled;p.settled=false;
    const float top=std::max(real(memory,body+0xDA4),40.f)*mph;
    const float stretch=t.match_top_speed>0?top/(std::max(t.boost_max_mph,40.f)*mph):1;

    // In the air Paradise calms the tumble once on take-off and once on landing,
    // and pulls the car down harder than gravity.
    const bool air=memory.load<std::uint32_t>(body+0xBD4)!=0;
    if(air!=p.air) {
        auto momentum=load(memory,body+0xE0);
        momentum=momentum+side*(dot(momentum,side)*((air?t.air_damping:t.landing_damping)-1));
        if(air) momentum=momentum+ahead*(dot(momentum,ahead)*(t.air_damping-1));
        store(memory,body+0xE0,momentum);
        if(!air && p.air_time>.5f) p.landed=0;
        if(air) p.air_time=0;
        p.air=air;
        p.car.rolling=false;
    }
    if(air) {
        fly(t,p,memory,body,dt,p.air_time<=0);
        p.air_time+=dt;if(p.air_time>1) leave_drift(p);
        const float planar=std::hypot(velocity[0],velocity[2]);
        // Paradise divides metres a second by its top speed in mph, so the pull only
        // starts to grow near top speed. Counts the gravity the original adds (4F08F4).
        const float pull=9.81f+t.air_pull*std::max(.3f,planar/(t.max_mph*stretch))/.3f-std::abs(real(memory,0x4F08F4));
        if(pull>0 && std::isfinite(pull)) {auto force=load(memory,body+0xB0);force[1]-=mass*std::min(pull,60.f);store(memory,body+0xB0,force);}
        return;
    }
    p.air_time=0;settle(t,p,memory,body,dt);burnout(drive,t,p,memory,body,dt,speed);
    // The start line, the starting boost, neutral and walking pace stay original.
    const bool racing=memory.load<std::uint32_t>(0x2FFDAC) && !memory.load<std::uint32_t>(body+0xFE4);
    const int gear=int(memory.load<std::uint32_t>(body+0xFAC));
    const auto slide=memory.load<std::uint32_t>(body+0xFBC);
    if(!racing || !gear || memory.load<std::uint32_t>(body+0xE50) || slide==3 || speed<2.5f || p.spinning>0) {
        p.car={};p.drifting=false;return;
    }
    // 60820 has already swapped the pedals for reverse.
    ParadiseCar::Input in;in.dt=dt;in.stretch=stretch;in.reverse=gear<0;
    in.gas=std::clamp(real(memory,body+0xDBC),0.f,1.f);in.brake=std::clamp(real(memory,body+0xDC0),0.f,1.f);
    in.steer=std::clamp(real(memory,body+0xDC4),-1.f,1.f);
    in.boost=memory.load<std::uint32_t>(racer+0x614)!=0 && !in.reverse;
    in.hit=settled && length(p.knock)>1;in.handbrake=handbrake(memory,body,t);
    // From 6 up a wheel stands on something loose (65C6F). Our odd wheels are on +side.
    for(unsigned i=0;i<4;++i) {
        const auto wheel=memory.load<std::uint32_t>(body+0xBB8+i*4),ground=memory.load<std::uint32_t>(body+0x88C+i*0x84)&0xFFFF;
        if(!wheel || ground<6 || !memory.load<std::uint32_t>(body+0x8AC+i*0x84)) continue;
        const auto place=(i<2?0U:2U)+(real(memory,wheel+0x30)>0?1U:0U);
        in.surface[place]=std::clamp(1-(1-t.loose_grip)*(i<2?t.surface_front:t.surface_rear),.1f,1.f);
    }
    ParadiseCar::Motion m{dot(velocity,side),dot(velocity,ahead),dot(spin,up)};const auto before=m;
    p.car.step(t,in,m,side,up,ahead,dot(velocity,up));
    p.drifting=p.car.drift!=0;

    // Hand the change of speed over as a force and a turning force.
    const float turn=std::clamp((m.spin-before.spin)/dt,-150.f,150.f);
    p.load={std::clamp((m.side-before.side)/dt,-60.f,60.f),std::clamp((m.ahead-before.ahead)/dt,-60.f,60.f)};
    auto force=(side*p.load[0]+ahead*p.load[1])*mass,torque=up*(turn/yaw_inverse);
    // On the real springs the tyres push where Paradise has them push.
    const float share=std::clamp(t.real_springs,0.f,1.f);
    torque=torque+cross(up*-std::lerp(t.body_lean,t.body_roll_arm,share),side*(p.load[0]*mass))+cross(up*-std::lerp(t.body_lean,t.body_dive_arm,share),ahead*(p.load[1]*mass));
    p.expected=velocity+force*(dt/mass);
    force[1]-=p.car.press*mass/t.mass;
    if(!finite(force) || !finite(torque)) {p.car={};p.drifting=false;return;}
    p.settled=true;p.expected_turn=m.spin;
    // Our angles turn the nose towards +side; the drawn wheels count the other way.
    p.wheel=approach(p.wheel,-p.car.drawn_angle(m)*t.wheel_show,10*dt);p.looks=true;
    store(memory,body+0xB0,p.force+force);store(memory,body+0xC0,p.torque+torque);
    // Slide state 2 is the positive stick, 1 the negative; smoke and tyre
    // noise follow it. The original's own slides are switched off.
    if(p.drifting) {
        memory.store<std::uint32_t>(body+0xFBC,p.car.drift>0?2:1);real_to(memory,body+0xE34,p.car.drift_time);
    } else if(slide==1 || slide==2) memory.store<std::uint32_t>(body+0xFBC,0);
}
// Two racers have just touched (6AE0C). Returns a racer to crash now, or 0.
std::uint32_t title_car_contact(Cpu& cpu,Memory& memory,std::uint32_t first,std::uint32_t second,float impulse) {
    auto& drive=*cpu.drive;if(!drive.takedowns || demo(memory)) return 0;
    // Nobody is driving a car that has finished, so the original's rules hold.
    for(const auto racer:{first,second}) if(human(memory,racer)>=0 && finished(memory,racer)) return 0;
    if(memory.load<std::uint32_t>(first+0xCD0) || memory.load<std::uint32_t>(second+0xCD0)) return 0;
    const auto& t=drive.tuning;
    const bool people=human(memory,first)>=0 || human(memory,second)>=0;
    if(t.paradise_contact>0 && !people) {
        // A rival you have just shoved into another. Paradise: closing speed times six
        // against the crash speed (85 mph), doubled for the one shoved, three quarters
        // for the one it hits.
        const auto slot=memory.load<std::uint32_t>(0x2FE370);if(human(memory,slot)<0 || memory.load<std::uint32_t>(slot+0xCD0)) return 0;
        auto& p=player(drive,0,slot);
        for(const auto shoved:{first,second}) {
            const auto other=shoved==first?second:first;const auto& s=p.rival(shoved);
            if(s.slam>std::max(s.length,.25f)+.25f) continue;
            const auto a=memory.load<std::uint32_t>(shoved+8),b=memory.load<std::uint32_t>(other+8);
            const float closing=length(load(memory,a+0x60)-load(memory,b+0x60))*6,limit=85*mph;
            if(closing>limit*.75f) wreck(drive,p.rival(other),nullptr);
            if(closing>limit*2) wreck(drive,p.rival(shoved),nullptr);
            break;
        }
        return 0;
    }
    if(t.paradise_contact>0 && (human(memory,first)<0)!=(human(memory,second)<0)) {
        // Head to head: whoever carries less weight times speed loses.
        const bool mine_first=human(memory,first)>=0;const auto you=mine_first?first:second,it=mine_first?second:first;
        const auto a=memory.load<std::uint32_t>(you+8),b=memory.load<std::uint32_t>(it+8);
        const auto nose=[&](std::uint32_t body) {return load(memory,memory.load<std::uint32_t>(body+0x10)+0x20);};
        auto& p=player(drive,human(memory,you),you);auto& rival=p.rival(it);
        const float yours=length(p.expected_speed),its=length(rival.known?rival.last:load(memory,b+0x60));
        if(dot(nose(a),nose(b))<-.707f && std::max(yours,its)>40*mph && dot(p.expected_speed,nose(a))>0) {
            const float push=yours*real(memory,a+0x130),back=its*real(memory,b+0x130);
            if(push>back*1.01f) {
                wreck(drive,rival,"Head-On Takedown!");
                real_to(memory,a+0x850,24000);real_to(memory,b+0x850,24000);return 0;
            }
            if(p.safe>0) {real_to(memory,a+0x850,24000);real_to(memory,b+0x850,24000);return 0;}
            if(back>push*1.01f) {
                p.slammed=0;p.slammed_by=it;
                real_to(memory,a+0x850,24000);real_to(memory,b+0x850,24000);return you;
            }
            return 0; // As strong as each other: both crash, by the original's own rule.
        }
    }
    if(!(impulse>25000)) return 0;
    // At 25000 the original crashes both cars. Between you and a rival going
    // the same way that is a slam, which road_rage judges; head-ons stay.
    if((human(memory,first)<0)==(human(memory,second)<0)) return 0;
    const auto a=memory.load<std::uint32_t>(first+8),b=memory.load<std::uint32_t>(second+8);
    if(dot(load(memory,memory.load<std::uint32_t>(a+0x10)+0x20),load(memory,memory.load<std::uint32_t>(b+0x10)+0x20))>.75f) {
        real_to(memory,a+0x850,24000);real_to(memory,b+0x850,24000);
    }
    return 0;
}
// The original is about to test whether this wall wrecks a car (61A77). True: it
// does not. Paradise asks for a harder hit than Burnout 2, but lets it come from
// further off dead ahead the faster you go; three times less just after a slam.
bool title_wall_spares(Cpu& cpu,Memory& memory,std::uint32_t body) {
    const auto& drive=*cpu.drive;if(demo(memory)) return false;
    if(drive.takedowns) for(const auto& p:drive.players) if(p.racer && p.safe>0 && p.racer==memory.load<std::uint32_t>(body+0xFC0) && !finished(memory,p.racer)) return true;
    if(!drive.handling || drive.tuning.wall_crash_mph<=0) return false;
    const auto racer=memory.load<std::uint32_t>(body+0xFC0);const int index=human(memory,racer);if(index<0 || finished(memory,racer)) return false;
    const auto& p=drive.players[unsigned(index)];if(p.racer!=racer) return false;
    const auto normal=load(memory,body+0x1E8),ahead=load(memory,memory.load<std::uint32_t>(body+0x10)+0x20);
    const float size=length(normal);
    if(!finite(normal) || !finite(ahead) || size<.5f || !finite(p.begin_speed)) return false;
    const float closing=std::abs(dot(p.begin_speed,normal))/size,facing=std::abs(dot(ahead,normal))/size,pace=std::clamp(dot(p.begin_speed,ahead)/mph/200,0.f,1.f);
    return !(facing>std::lerp(.70f,.53f,pace) && closing*(p.slammed<2?3.f:1.f)>=drive.tuning.wall_crash_mph*mph);
}
// A racer is about to crash into a traffic car (69CB5). True: it does not, and the
// traffic car is wrecked all the same. Burnout Revenge's traffic check: a car or van
// going your way, from 75 mph, while boosting on a bar of x2 or longer. What counts as a car or van is OURS.
bool title_traffic_check(Cpu& cpu,Memory& memory,std::uint32_t racer,std::uint32_t traffic) {
    auto& drive=*cpu.drive;if(!drive.takedowns || demo(memory)) return false;
    const int index=human(memory,racer);
    if(index<0) {
        for(unsigned i=0;i<2;++i) if(const auto slot=memory.load<std::uint32_t>(0x2FE370+i*4);human(memory,slot)==int(i)) player(drive,int(i),slot).rival(racer).traffic=0;
        return false;
    }
    const auto& t=drive.tuning;const auto body=memory.load<std::uint32_t>(racer+8),shape=memory.load<std::uint32_t>(traffic+0x1A4);
    auto& p=player(drive,index,racer);const bool safe=p.safe>0;
    if(!(drive.traffic_checks || safe) || finished(memory,racer) || !memory.load<std::uint32_t>(0x2FFDAC) || memory.load<std::uint32_t>(0x34AB58)==0xF || !body || !shape) return false;
    if(const auto mode=memory.load<std::uint32_t>(0x34AB58);mode==7 || mode==0xE) return false; // Crash is about crashing.
    const auto matrix=memory.load<std::uint32_t>(body+0x10);if(!matrix) return false;
    const auto velocity=load(memory,body+0x60),ahead=load(memory,matrix+0x20),its=load(memory,traffic+0x20);
    if(!finite(velocity) || !finite(its) || memory.load<std::uint32_t>(0x2FE370+0x128)>=24) return false;
    const auto thrown=[&] {
        p.since_check=p.check_touch=0;p.check_fresh=true;p.check_speed=velocity;p.check_turn=load(memory,body+0xE0);
        if(p.checks.size()<8) p.checks.push_back(traffic);
        // The list of what this crash wrecked (racer+C+3F0) has 32 places and is only
        // emptied by a crash.
        memory.store<std::uint32_t>(racer+0xC+0x3F0,0);
    };
    // Something to earn: a longer bar, and boost burning at that moment. Where bars do
    // not grow, boosting alone is enough.
    const bool earned=(t.check_boosting<=0 || memory.load<std::uint32_t>(racer+0x614)) && (t.grow_boost<=0 || float(p.spare_bars+1)>=std::min(t.check_bars,4.f));
    const bool allowed=drive.traffic_checks && earned && dot(velocity,ahead)>=t.check_mph*mph && dot(ahead,its)>=.342f;
    if(!allowed) {if(safe) thrown();return safe;}
    if(memory.load<std::uint32_t>(traffic+0x198) || memory.load<std::uint32_t>(traffic+0x19C) || memory.load<std::uint32_t>(traffic+0x190)>=0x15) {if(safe) thrown();return safe;}
    const float tall=std::abs(real(memory,shape+0x544)-real(memory,shape+0x554)),length_=std::abs(real(memory,shape+0x548)-real(memory,shape+0x558));
    if(!(tall<2.6f) || !(length_<6.3f)) {if(safe) thrown();return safe;}
    p.check_chain=p.since_check<5?p.check_chain+1:1;thrown();
    earn(p,memory,t.check_boost);shaken(drive,p,.35f,0);
    drive.effect(3,racer,(load(memory,traffic+0x30)+load(memory,matrix+0x30))*.5f,20);
    if(!drive.hiding && !drive.takedown.victim) say(drive,p,p.check_chain>1?"Traffic Check x"+std::to_string(p.check_chain)+"!":"Traffic Check!");
    return true;
}
// A person touches a traffic car (69C64). The title would now slow the car, spin it or
// lift it, and only then ask whether it crashes; a checked car must do none of that.
bool title_traffic_touch(Cpu& cpu,Memory& memory,std::uint32_t racer,std::uint32_t traffic) {
    return human(memory,racer)>=0 && title_traffic_check(cpu,memory,racer,traffic);
}
// A person touches wrecked traffic (6A21D). True: the two are not pushed apart. That
// push has no idea of up, so a wreck under the nose threw the car into the air. The
// wreck is shoved out of the way instead and the car feels nothing.
bool title_traffic_through(Cpu& cpu,Memory& memory,std::uint32_t racer,std::uint32_t wreck) {
    auto& drive=*cpu.drive;const int index=human(memory,racer);
    if(index<0 || !drive.takedowns || demo(memory) || !memory.load<std::uint32_t>(0x2FFDAC) || memory.load<std::uint32_t>(racer+0xCD0) || finished(memory,racer)) return false;
    if(const auto kind=memory.load<std::uint32_t>(wreck+0x224);kind!=1 && kind!=2) return false;
    const auto body=memory.load<std::uint32_t>(racer+8);if(!body) return false;
    const auto& p=player(drive,index,racer);
    if(!(p.safe>0 || (drive.traffic_checks && p.since_check<10 && memory.load<std::uint32_t>(wreck+0x1D4)==memory.load<std::uint32_t>(body+0x1D4)))) return false;
    const auto matrix=memory.load<std::uint32_t>(body+0x10),place=memory.load<std::uint32_t>(wreck+0x10);const float weight=real(memory,wreck+0x130);
    if(!matrix || !place || !(weight>0)) return true;
    const auto side=load(memory,matrix),up=load(memory,matrix+0x10),ahead=load(memory,matrix+0x20),velocity=load(memory,body+0x60),gap=load(memory,place+0x30)-load(memory,matrix+0x30);
    auto going=load(memory,wreck+0x80)*(1/weight);
    if(!finite(gap) || !finite(going) || !finite(velocity) || std::abs(dot(gap,ahead))>4.8f || std::abs(dot(gap,side))>2 || std::abs(dot(gap,up))>2) return true;
    const float fast=length(velocity);if(fast<2) return true;
    const auto way=velocity*(1/fast);const float across=dot(gap,side),hand=std::abs(across)<.1f?(wreck&0x400?1.f:-1.f):across<0?-1.f:1.f;
    const float ahead_of=fast*std::max(drive.tuning.check_launch,1.f)-dot(going,way),aside=4-dot(going,side)*hand;
    if(ahead_of>0) going=going+way*ahead_of;
    if(aside>0) going=going+side*(hand*aside);
    store(memory,wreck+0x80,going*weight);return true;
}
// A racer only scrapes a traffic car (69C9F). True: it crashes after all, being a
// rival that you have just slammed into it.
bool title_traffic_scrape(Cpu& cpu,Memory& memory,std::uint32_t racer) {
    auto& drive=*cpu.drive;if(!drive.takedowns || demo(memory) || human(memory,racer)>=0) return false;
    const auto body=memory.load<std::uint32_t>(racer+8);if(!body || real(memory,body+0xE58)>0) return false;
    for(unsigned i=0;i<2;++i) if(const auto slot=memory.load<std::uint32_t>(0x2FE370+i*4);human(memory,slot)==int(i) && !finished(memory,slot)) {
        if(auto& rival=player(drive,int(i),slot).rival(racer);rival.weak>0 && rival.slam<=drive.tuning.takedown_window+rival.length) {rival.slam=std::min(rival.slam,1.f);return true;}
    }
    return false;
}
// A racer is about to crash into wrecked traffic (6A2D1). True: it does not, being
// one you knocked aside yourself. A rival that meets one is your takedown.
bool title_traffic_wreck(Cpu& cpu,Memory& memory,std::uint32_t racer,std::uint32_t wreck) {
    auto& drive=*cpu.drive;if(!drive.takedowns || demo(memory) || !memory.load<std::uint32_t>(0x2FFDAC)) return false;
    if(const auto kind=memory.load<std::uint32_t>(wreck+0x224);kind!=1 && kind!=2) return false; // Not a prop.
    const auto owner=memory.load<std::uint32_t>(wreck+0x1D4);
    for(unsigned i=0;i<2;++i) if(const auto slot=memory.load<std::uint32_t>(0x2FE370+i*4);human(memory,slot)==int(i)) {
        auto& p=player(drive,int(i),slot);const auto body=memory.load<std::uint32_t>(slot+8);
        const bool yours=drive.traffic_checks && body && p.since_check<10 && memory.load<std::uint32_t>(body+0x1D4)==owner;
        if(slot==racer) {
            if(!(yours || p.safe>0) || finished(memory,racer)) continue;
            if(p.check_touch>.12f) {p.check_touch=0;p.check_speed=p.expected_speed;p.check_fresh=false;}
            return true;
        }
        if(human(memory,racer)>=0) continue;
        auto& rival=p.rival(racer);rival.traffic=0;
        if(yours && !memory.load<std::uint32_t>(slot+0xCD0)) {rival.slam=0;rival.how="Traffic Check Takedown!";}
    }
    return false;
}
// A racer starts to crash (86370), whatever the reason.
void title_racer_crash(Cpu& cpu,Memory& memory,std::uint32_t racer) {
    auto& drive=*cpu.drive;if(!drive.takedowns || demo(memory) || memory.load<std::uint32_t>(racer+0xCD0)) return;
    // The original decides its own crash speed next, so hand it back normal.
    if(racer==memory.load<std::uint32_t>(0x2FE370)) drive.end_takedown(memory);
    for(unsigned i=0;i<drive.players.size();++i) {
        const auto slot=memory.load<std::uint32_t>(0x2FE370+i*4);
        if(!slot || human(memory,slot)<0) continue;
        auto& p=player(drive,int(i),slot);
        const auto& t=drive.tuning;
        if(slot==racer) {
            // Crashing loses what you had coming. A rival that slammed you just before took you down.
            const bool taken=p.slammed<=t.takedown_window;
            for(auto& rival:p.rivals) {
                const bool revenge=rival.revenge || (taken && rival.racer && rival.racer==p.slammed_by);const auto who=rival.racer;
                rival={};rival.racer=who;rival.revenge=revenge;
            }
            if(taken) say(drive,p,"Taken Down!");
            if(i==0 && drive.raging(memory) && !drive.event.over) drive.event.damage+=(taken?t.rage_taken_damage:t.rage_crash_damage)*rage_hurt(t,memory,racer);
            drive.hiding=false;
            p.rush=p.kick=p.prey=0;p.quiet=0;if(i==0) drive.cues.clear();p.touched=0;p.tail_time=p.slam_time=p.shunt_time=p.spinning=p.launch=0;p.donut=false;p.hunter=0;
            if(p.spare_bars) --p.spare_bars;
            if(drive.bar_player==i) drive.bar_text.clear();
            p.spare=std::min(p.spare,float(p.spare_bars)*100);
            p.since_check=p.check_touch=1000;p.checks.clear();p.safe=0;
            p.slammed=1000;p.car={};p.drifting=p.settled=p.ready=false;p.chain=0;continue;
        }
        const auto far=[&] {
            const auto a=memory.load<std::uint32_t>(slot+8),b=memory.load<std::uint32_t>(racer+8);
            return !a || !b || !(length(load(memory,memory.load<std::uint32_t>(a+0x10)+0x30)-load(memory,memory.load<std::uint32_t>(b+0x10)+0x30))<=t.takedown_range);
        };
        if(memory.load<std::uint32_t>(slot+0xCD0)) continue; // Aftertouch pays out on the spot.
        auto& fallen=p.rival(racer);
        if(fallen.slam>t.takedown_window && fallen.clear<0) {
            // Into another car that you had just wrecked: yours as well.
            const auto place=[&](std::uint32_t who) {return centre(memory,who);};
            for(const auto& other:p.rivals) if(other.racer && other.racer!=racer && other.crashed<.5f && other.slam<2 && length(place(other.racer)-place(racer))<8) {fallen.slam=0;fallen.how=nullptr;}
            // Crowded into a mistake.
            if(t.psyche_out>0 && fallen.slam>t.takedown_window && fallen.near_time>1 && fallen.near_age<1.5f && fallen.contact>2) {fallen.slam=0;fallen.how="Psyche-Out Takedown!";}
        }
        if((fallen.slam<=t.takedown_window || fallen.contact<=t.touch_seconds) && !fallen.how && fallen.traffic<.2f) fallen.how="Traffic Takedown!";
        fallen.crashed=0;fallen.near_time=0;
        // Yours if you hit it last, or rubbed it long enough, shortly before.
        for(auto& rival:p.rivals) if(rival.racer==racer && rival.clear<0 && !memory.load<std::uint32_t>(slot+0xCD0) &&
            (rival.slam<=t.takedown_window || rival.contact<=t.touch_seconds || (rival.rub>=t.rub_seconds && rival.rubbed<=t.takedown_window)) && !far()) {rival.clear=t.clear_wait;rival.struck=true;}
    }
}
bool ParadiseDrive::announcing(const Memory& memory) {
    const auto text=memory.load<std::uint32_t>(text_widget+0xC);
    return text && memory.load<std::uint32_t>(text+0x24)==text_letters;
}
// Out quickly as a takedown is announced, back once the words and the look at the
// wreck are over. Split screen shares one display, so there it stays.
void ParadiseDrive::fade_display(const Memory& memory,float seconds) {
    if(hiding) {
        hidden_for+=seconds;const auto second=memory.load<std::uint32_t>(0x2FE374);
        if(!takedowns || tuning.takedown_hide_hud<=0 || (second && human(memory,second)>=0) || hidden_for>6 ||
           (hidden_for>1.5f && !takedown.victim && !announcing(memory))) hiding=false;
    }
    display=std::clamp(display+(hiding?-seconds/.15f:seconds/.25f),0.f,1.f);
    if(!shout.text.empty() && ((shout.age+=seconds)>=shout_seconds || !breaking(memory))) shout={};
    if(!bar_text.empty()) {
        bar_wait+=seconds;
        if(!takedowns) bar_text.clear();
        else if(!hiding && display>=1 && (bar_wait>6 || (bar_wait>1.5f && !takedown.victim && !announcing(memory)))) {
            if(messages.size()<8) messages.push_back({bar_text,bar_player});
            bar_text.clear();
        }
    } else if(!later.empty()) {
        bar_wait+=seconds;
        if(!hiding && display>=1 && (bar_wait>6 || (bar_wait>1.5f && !takedown.victim && !announcing(memory)))) {
            if(later.front().text.ends_with("Target Reached!")) cue(Sample::medal,.8f);
            if(messages.size()<8) messages.push_back(std::move(later.front()));
            later.erase(later.begin());bar_wait=0;
        }
    }
}
unsigned ParadiseDrive::bar_pieces(std::uint32_t racer,std::array<float,3>& full) const {
    if(!takedowns || tuning.grow_boost<=0 || !racer) return 0;
    for(const auto& p:players) if(p.racer==racer) {
        for(unsigned i=0;i<3;++i) full[i]=std::clamp(p.spare/100-float(i),0.f,1.f);
        return std::min(p.spare_bars,3U);
    }
    return 0;
}
// Paradise's rules for the boost flames: they light at once, and once boost ends
// nothing new comes out while what is there dies away over .75 s.
void ParadiseDrive::burn(const Memory& memory,float seconds) {
    for(auto& burst:bursts) burst.age+=slow_motion(memory)?seconds*.25f:seconds;
    std::erase_if(bursts,[](const Burst& burst) {return burst.age>1.2f;});
    const auto second=memory.load<std::uint32_t>(0x2FE374);
    const bool shown=flames && !demo(memory) && (!second || human(memory,second)<0);
    for(unsigned i=0;i<fires.size();++i) {
        auto& fire=fires[i];const auto racer=memory.load<std::uint32_t>(0x2FE370+i*4);
        if(fire.racer!=racer) {fire={};fire.racer=racer;}
        const auto body=racer?memory.load<std::uint32_t>(racer+8):0;const auto matrix=body?memory.load<std::uint32_t>(body+0x10):0;
        if(!shown || !matrix || memory.load<std::uint32_t>(racer+0xCD0)) {fire.lit=false;fire.fade=fire.strength=0;continue;}
        const bool lit=memory.load<std::uint32_t>(racer+0x614)!=0;
        // Paradise changes its flame as the last of the boost goes. The two marks here, 14 and 4 percent, are OURS.
        const float bar=real(memory,racer+0x608);fire.low=std::isfinite(bar)?1-std::clamp((bar-4)/10,0.f,1.f):0;
        if(lit && !fire.lit) fire.age=0;
        // Lifting off at speed sets off two pops.
        const float gas=real(memory,body+0xDBC);
        if(tuning.exhaust>0 && !lit && fire.gas>.7f && gas<.2f && length(load(memory,body+0x60))>20) fire.pop=.2f;
        fire.gas=gas;fire.pop=lit?0:std::max(0.f,fire.pop-seconds);
        const bool popping=fire.pop>.13f || (fire.pop>0 && fire.pop<.07f);
        fire.lit=lit;fire.age+=seconds;fire.clock=std::fmod(fire.clock+seconds,1000.f);
        fire.fade=lit?1:std::max(0.f,fire.fade-seconds/std::max(tuning.flame_fade,.05f));
        // A burst as it lights, then steady.
        if(lit) fire.strength=std::min(fire.age*12,1.f)*(1+.7f*std::max(0.f,1-fire.age*2));
        else if(popping && fire.fade<=.3f) {fire.strength=.4f;fire.fade=.3f;}
        if(fire.fade<=0) {fire.strength=0;continue;}
        // The pipes: out of the back of the car's box, near the height of its wheels.
        std::array<Vector,2> wheel{};bool usable=true;
        for(unsigned n=0;n<2;++n) {
            const auto address=memory.load<std::uint32_t>(body+0xBB8+(n+2)*4);
            if(address) wheel[n]=load(memory,address+0x30);
            usable=usable && address && finite(wheel[n]) && length(wheel[n])<4;
        }
        const float back=std::min(real(memory,body+0x24C),real(memory,body+0x25C)),axle=(wheel[0][2]+wheel[1][2])*.5f;
        fire.place=load(memory,matrix+0x30);fire.side=load(memory,matrix);fire.up=load(memory,matrix+0x10);fire.ahead=load(memory,matrix+0x20);
        if(!usable || !std::isfinite(back) || !finite(fire.place) || !finite(fire.side) || !finite(fire.up) || !finite(fire.ahead)) {fire.fade=0;continue;}
        const Vector guess{std::abs(wheel[0][0]-wheel[1][0])*.5f*tuning.pipe_apart,(wheel[0][1]+wheel[1][1])*.5f+tuning.pipe_height,std::clamp(back,axle-1.4f,axle-.5f)};
        // The title knows where each car's pipes are (86951): use those if they make sense.
        fire.count=0;
        if(const auto model=memory.load<std::uint32_t>(racer+0xCEC)) {
            const int count=std::int8_t(memory.load<std::uint8_t>(model+0xCB4)),begin=std::int8_t(memory.load<std::uint8_t>(model+0xCB5));
            if(count>0 && count<=4 && begin>=0 && begin<=32) for(int n=0;n<count;++n) {
                const auto pipe=load(memory,model+0xA0+std::uint32_t(begin+n)*0x30);
                if(finite(pipe) && std::abs(pipe[0])<1.6f && std::abs(pipe[1])<1.6f && pipe[2]<0 && pipe[2]>-4) fire.pipes[fire.count++]=pipe;
            }
        }
        if(!fire.count) {fire.pipes[0]=guess;fire.pipes[1]=guess;fire.pipes[0][0]*=-1;fire.count=2;}
    }
}
std::vector<flame::Card> ParadiseDrive::fire_cards(const std::array<float,3>& eye) const {
    std::vector<flame::Card> out;
    for(unsigned i=0;i<fires.size();++i) {
        const auto& fire=fires[i];if(!fire.racer || fire.fade<=0 || fire.strength<=0) continue;
        for(unsigned n=0;n<fire.count;++n) {
            flame::Pipe pipe;const auto& at=fire.pipes[n];
            pipe.place=fire.place+fire.side*at[0]+fire.up*at[1]+fire.ahead*at[2];pipe.back=fire.ahead*-1;pipe.up=fire.up;pipe.eye=eye;
            pipe.color=flame_tint;pipe.clock=fire.clock;pipe.age=fire.age;pipe.fade=fire.fade;pipe.strength=fire.strength;pipe.low=fire.low;
            pipe.length=tuning.flame_length;pipe.width=tuning.flame_width;pipe.lit=fire.lit;pipe.seed=i*4+n+1;flame::burn(out,pipe);
        }
    }
    for(const auto& burst:bursts) flame::blast(out,burst.place,eye,burst.size,burst.age,burst.trail);
    std::erase_if(out,[](const flame::Card& card) {float all=card.alpha;for(const auto& c:card.corner) all+=c[0]+c[1]+c[2];return !std::isfinite(all);});
    return out;
}
std::vector<std::array<float,10>> ParadiseDrive::card_triangles(const Lens& lens,const std::vector<flame::Card>& cards) {
    std::vector<std::array<float,10>> out;
    if(!(lens.far_plane>lens.near_plane) || !(lens.near_plane>0) || !(lens.wide>0) || !(lens.tall>0)) return out;
    const float scale=lens.far_plane/(lens.far_plane-lens.near_plane);
    for(const auto& card:cards) {
        std::array<std::array<float,10>,4> corner;bool near=false;
        for(unsigned i=0;i<4;++i) {
            const auto d=card.corner[i]-lens.eye;const float z=dot(d,lens.ahead);near|=z<lens.near_plane+.05f;
            corner[i]={dot(d,lens.right)/lens.wide,dot(d,lens.up)/lens.tall,(z-lens.near_plane)*scale,z,card.tint[0],card.tint[1],card.tint[2],card.alpha,card.uv[i][0],card.uv[i][1]};
        }
        if(!near) for(const unsigned i:{0U,1U,2U,0U,2U,3U}) out.push_back(corner[i]);
    }
    return out;
}
#include "paradise_modes.inc"
#include "paradise_replay.inc"
}
