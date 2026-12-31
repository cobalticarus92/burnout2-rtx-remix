#include "paradise_car.h"
#include "paradise_drive.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace b2 {
namespace {
constexpr float gravity=9.81f,to_mph=2.2369363f,to_rpm=9.549296f,degree=std::numbers::pi_v<float>/180;
constexpr float idle=104.72f,wheel_weight=30; // rad/s; kg m2, Paradise's for every car.
float bend(float a,float b,float c,float t) {return std::lerp(std::lerp(a,b,t),std::lerp(b,c,t),t);}
float grip(float peak_at,float floor_at,float peak,float floor,float slip) {
    const float size=std::abs(slip);
    const float value=size<=peak_at?(peak_at>0?peak*size/peak_at:peak):size<=floor_at?std::lerp(peak,floor,(size-peak_at)/(floor_at-peak_at)):floor;
    return slip<0?-value:value;
}
float unit_range(float value) {return std::clamp(value,0.f,1.f);}
// A share lost each 1/60 s, for a step of any length.
float lost(float share,float dt) {return 1-std::pow(1-std::clamp(share,0.f,.99f),dt*60);}
float inertia(const DriveTuning& t) {return t.mass/12*4*(t.half_width*t.half_width+t.half_length*t.half_length);}
float ratio(const DriveTuning& t,int gear,float stretch) {
    const std::array ratios{-t.reverse_gear,t.gear_1,t.gear_2,t.gear_3,t.gear_4,t.gear_5};
    return ratios[unsigned(gear)]*t.differential/stretch;
}
float shift(const DriveTuning& t,int gear) {
    const std::array shifts{6000.f,t.shift_1,t.shift_2,t.shift_3,t.shift_4,t.shift_4};return shifts[unsigned(gear)];
}
bool catching_at_low_speed(ParadiseCar::Motion m,float stick,float gas) {
    return m.ahead<20 && gas>.2f && ((m.spin>.5f && stick>=-.1f) || (m.spin<-.5f && stick<=.1f));
}
float slip_angle(ParadiseCar::Motion m) { // Between the nose and the travel, never negative.
    const float speed=std::hypot(m.side,m.ahead);
    return speed>1e-4f?std::acos(std::clamp(m.ahead/speed,-1.f,1.f)):0;
}
}
void ParadiseCar::leave_drift() {drift=0;scale=drift_time=counter=gripped=0;flicked=false;}
void ParadiseCar::land(const DriveTuning& t,Motion m,float stretch) {
    const float road=m.ahead/t.wheel_radius;
    wheel={road,road,road,road};drive={};sliding={};
    if(rolling) return;
    rolling=true;clutch=1;gear=m.ahead<0?0:1;
    while(gear && gear<5 && road*ratio(t,gear,stretch)*to_rpm>shift(t,gear)) ++gear;
    rpm=std::clamp(std::abs(road*ratio(t,gear,stretch))*to_rpm,idle*to_rpm,t.max_rpm);flywheel=rpm/to_rpm;
}
float ParadiseCar::engine(const DriveTuning& t,const Input& in,float ahead,float gas) {
    const std::array scales{t.reverse_torque,t.torque_1,t.torque_2,t.torque_3,t.torque_4,t.torque_5};
    if(in.reverse) gear=0;
    else if(gear==0) gear=1;
    // A quadratic curve through the low-end torque and zero, bulging to the peak.
    float torque=bend(t.engine_torque*t.engine_low_end,t.engine_torque*2-t.engine_low_end*.5f,0,rpm/(2*t.engine_falloff_rpm))*scales[unsigned(gear)]*gas;
    const float road=std::abs(std::min(wheel[2],wheel[3])*ratio(t,gear,in.stretch));
    if(road<idle && gear==1 && gas<.1f) clutch=0;
    if(gas<=0 && in.brake>.95f && gear) clutch=0;
    if(clutch==0 && gear>1 && road<2*idle) gear=1;
    float burn=0;bool may_shift=true;
    if(ahead<8 && gear && (std::abs(in.steer)>.2f || in.brake>.1f || ahead<0)) {
        gear=1;may_shift=false;
        if(ahead>0) burn=1-ahead/8;
        else {burn=.9f;torque*=2;}
    }
    flywheel+=(road-flywheel)*(1-burn)*t.engine_hold*clutch;
    flywheel+=torque/t.flywheel_weight*in.dt;
    flywheel-=std::min(flywheel,t.flywheel_friction*in.dt);
    flywheel=std::clamp(flywheel,idle,t.max_rpm/to_rpm);
    rpm=flywheel*to_rpm;
    if(clutch==0) {if(rpm>shift(t,gear)*.25f) clutch=1;}
    else if(gear>=1 && gear<5 && may_shift && rpm>shift(t,gear)) ++gear;
    else if(gear>1) {
        const float now=ratio(t,gear,in.stretch),lower=ratio(t,gear-1,in.stretch);
        if(rpm<shift(t,gear)*now/lower-50*lower*in.stretch/t.differential) --gear;
    }
    // The stretch keeps the push at the wheels while the gears reach further.
    return torque*clutch*ratio(t,gear,in.stretch)*in.stretch;
}
void ParadiseCar::turn_wheels(const DriveTuning& t,const Input& in,Motion m,float stick,float gas) {
    // Rolling backwards on the handbrake gives full lock, for a J-turn.
    const float speed=hand && m.ahead*to_mph<-5?0:std::abs(m.ahead*to_mph)*(gas*.1f+.9f),angle_now=slip_angle(m)/degree;
    const float into_slide=std::min(angle_now*std::abs(steer)*1.5f,t.steer_max_deg);
    if(sliding[2] && sliding[3] && into_slide>most_steer && m.side*stick<0) most_steer=std::min(most_steer+.5f,into_slide);
    else if(most_steer>t.steer_max_deg) most_steer-=.5f;
    else if(speed<30) most_steer=t.steer_max_deg;
    else {
        const float top=t.max_mph*in.stretch,low=std::pow(1/(top+1),.1f),now=std::pow(1/((speed-30)*(top/(top-30))+1),.1f);
        most_steer=std::lerp(t.steer_min_deg,t.steer_max_deg,unit_range((now-low)/(1-low)));
    }
    float step=in.dt/std::max(t.steer_seconds,.01f)*(drift?quick_steer:std::max(t.steer_snap,.1f))*std::exp((most_steer-std::abs(angle)/degree)/most_steer)*most_steer;
    step=std::clamp(step,-t.steer_min_deg,t.steer_min_deg)/most_steer;
    if(!drift && (steer>0?steer>stick:stick>steer)) step*=t.steer_return;
    steer=std::clamp(steer+std::clamp(stick-steer,-step,step),-1.f,1.f);
    angle=-steer*1.5f*most_steer*degree;
}
// Everything that happens because of a drift, or because there is none.
void ParadiseCar::slide(const DriveTuning& t,const Input& in,Motion& m,Motion& push,float stick,float gas) {
    const float dt=in.dt,speed=std::hypot(m.side,m.ahead),mph=m.ahead*to_mph,held=std::abs(steer),before=std::abs(scale);
    // Paradise keeps the handbrake and the drift apart: no drift starts until two
    // seconds after it is let go.
    if(!drift && mph>t.drift_min_mph && !in.hit && !in.reverse && speed>1 && !hand) {
        // OURS: let go of the handbrake after a short pull, still steering and on
        // the gas, and the turn becomes a drift. A long pull is left to spin round.
        const bool flick=t.handbrake_drift>0 && hand_off<.6f && hand_time<.6f && held>.25f && in.gas>.3f;
        const bool all=sliding[0] && sliding[1] && sliding[2] && sliding[3];
        const float along=m.ahead/speed;
        const bool ready=hand_off>2,asked=flick || (ready && in.brake>.1f && held>.1f),fell=ready && all && along>.76f && along<.985f && std::abs(m.spin)<2;
        if(asked) {steer=stick;angle=-steer*most_steer*1.5f*degree;}
        if(asked || fell) {
            drift=stick>0?1:-1;held_speed=speed;scale=drift_time=let_off=counter=gripped=0;
            quick_steer=t.drift_quick_steer;flicked=flick;
        }
    }
    if(drift) {
        gripped=sliding[0] || sliding[1] || sliding[2] || sliding[3]?0:gripped+dt;
        const float across=speed>0?m.side/speed:0;
        const bool straight=drift_time>.5f && across*drift<=.01f && stick*drift<=.005f;
        if((drift_time>1 && gripped>.0625f) || in.hit || speed*to_mph<t.drift_min_mph || mph<10 || straight || (hand?hand_time>.15f:hand_off<.5f && !flicked)) leave_drift();
    }
    if(!drift) {
        // OURS: a J-turn. Backing up, the nose swings the way the front wheels drag it.
        if(hand && in.reverse && std::abs(stick)>.3f && speed>3) {
            const float way=std::abs(m.spin)>.3f?std::copysign(1.f,m.spin):std::copysign(1.f,stick);
            if(std::abs(m.spin)<3.5f) push.spin+=way*t.reverse_spin*std::abs(stick);
        }
        const float low=t.low_speed_mph,top=t.max_mph*in.stretch;
        if(hand) m.spin*=1-lost(.04f,dt); // Paradise car data.
        else if(mph>low) m.spin*=1-lost(t.spin_damping*std::min((mph-low)/(top-low),1.f),dt);
        return;
    }
    drift_time+=dt;
    m.spin*=1-lost(t.drift_spin_damping,dt);
    m.side*=1-lost(t.drift_side_damping,dt);

    // Holding the gas keeps the speed the drift began with.
    if(!hand && speed<=held_speed && gas>=.3f && speed>1) {
        const float missing=(held_speed-speed)/dt;
        push.side+=m.side/speed*missing;push.ahead+=(m.ahead/speed-.1f)*missing;
    } else held_speed=speed;

    // How deep the drift is, 0 to 1 either way.
    const float slip=slip_angle(m)/degree;float torque=0;
    const auto ease=[&](float share) {
        if(slip>t.drift_loose_deg) scale-=std::copysign(std::min(t.drift_loose_decay*share*dt,std::abs(scale)),scale);
        torque-=drift*t.drift_brake_torque*in.brake;
    };
    if(mph<=t.drift_min_mph) ease(1);
    else {
        if(held>.1f) {
            if(scale*stick<0) {
                const float part=std::min(slip/90,1.f);
                scale+=dt*(steer*t.drift_counter*(t.drift_counter_base+part*part)*steer*steer+steer*in.brake*t.drift_build_brake);
            } else {
                const float grow=std::max(t.drift_snap,.1f)*steer*(t.drift_build_steer+gas*t.drift_build_gas+in.brake*t.drift_build_brake)*dt,way=grow<0?-1.f:1.f;
                scale=way*std::max(0.f,std::min(std::abs(grow)+scale*way,held));
            }
        } else ease(1);
        ease(std::min(1-gas,1-in.brake));
    }
    // The turning force that swings the tail.
    let_off=std::max(let_off,1-gas);
    const float deep=std::abs(scale);
    if(deep>1e-6f) {
        if(slip<t.drift_max_deg) {
            float turn=bend(t.drift_torque_low,t.drift_torque_mid,t.drift_torque_high,deep);
            if(held<.1f) {
                if(scale>0) turn=-turn;
                if(before<t.drift_torque_fade) turn*=std::sqrt(before/t.drift_torque_fade);
            } else {
                turn*=-steer*held;
                if(scale*steer<0) turn*=t.drift_counter_torque;
            }
            torque+=turn;
        }
        torque+=t.drift_let_off_torque*gas*let_off*-steer*(1-gas);
    }
    // OURS: the tail comes out sooner; past 18 degrees the drift is Paradise's again.
    if(held>.1f && stick*drift>0) torque*=1+std::max(t.drift_snap-1,0.f)*1.5f*unit_range(1-slip/18);
    push.spin+=torque/inertia(t);
    // OURS: Paradise lets a long drift go round; this holds it at a big angle.
    if(!hand && m.side*drift>0 && m.spin*drift<0) push.spin+=drift*std::max(slip-t.drift_hold_deg,0.f)*degree*45;
    // OURS: straighten up and the nose comes round to where the car is going,
    // instead of sliding on for two seconds.
    if(t.drift_recover>0 && !hand && drift_time>.4f && in.steer*drift<.1f && mph>10) { // The gas counts as steering in, above.
        const float way=std::atan2(m.side,m.ahead);
        m.spin+=(way*t.drift_recover-m.spin)*lost(in.steer*drift<-.1f?.2f:.12f,dt);scale*=1-lost(.08f,dt);
        if(slip<3) leave_drift();
    }

    // The push towards the outside that the rear tyres then lean on.
    const float fade=unit_range((slip-t.drift_peak_deg)/std::max(t.drift_cut_deg-t.drift_peak_deg,1.f));
    float pace=1;
    if(t.drift_full_mph>t.drift_min_mph) pace=unit_range((mph-t.drift_min_mph)/(t.drift_full_mph-t.drift_min_mph));
    if(stick*m.spin>0) counter=std::max(counter,t.drift_power_slide*std::abs(scale)*unit_range(std::abs(m.spin)*.5f));
    counter=std::max(0.f,counter-2*dt);
    const float strength=std::min(before,t.drift_scale_cut)/t.drift_scale_cut*(1-fade)*pace;
    push.side+=drift*std::min(strength*(1+counter),5.f)*t.drift_side_push;
}
float ParadiseCar::brake_strength(const DriveTuning& t,const Input& in,float mph) {
    if(in.reverse?mph>0:mph<0) return 0;
    if(in.brake<=.1f) {brakes=0;return 0;}
    brakes=in.brake>brakes?std::min(1.f,brakes+in.dt*in.brake/std::max(t.brake_seconds,.01f)):in.brake;
    return bend(t.brake_start,t.brake_middle,t.brake_full,brakes);
}
void ParadiseCar::tyres(const DriveTuning& t,Motion& m,unsigned first,float pressed,float direction,const std::array<bool,4>& locked,const std::array<float,4>& load,float dt) {
    const bool front=first==0;
    const float c=std::cos(direction),s=std::sin(direction);
    const float at_ahead=front?t.wheel_front:-t.wheel_rear,half=front?t.track_front:t.track_rear;
    Motion change;
    for(unsigned i=first;i<first+2;++i) {
        const float at_side=i%2?half:-half;
        // The road's speed under this tyre, along and across where it points.
        const float side=m.side+m.spin*at_ahead,ahead=m.ahead-m.spin*at_side;
        const float along=ahead*c+side*s,across=side*c-ahead*s;
        const float surface=wheel[i]*t.wheel_radius,slip=(surface-along)/std::max(std::abs(along),1.f);
        const float weight=std::max(load[i]*gravity,0.f);
        const float long_grip=front?grip(t.front_pull_peak_at,t.front_pull_floor_at,t.front_pull_peak,t.front_pull_floor,slip)
                                   :grip(t.rear_pull_peak_at,t.rear_pull_floor_at,t.rear_pull_peak,t.rear_pull_floor,slip);
        const float side_grip=front?grip(drift?t.front_drift_peak_at:t.front_side_peak_at,t.front_side_floor_at,t.front_side_peak,t.front_side_floor,-across)
                                   :grip(drift?t.rear_drift_peak_at:t.rear_side_peak_at,t.rear_side_floor_at,t.rear_side_peak,t.rear_side_floor,-across);
        float pull=long_grip*weight*std::abs(along-surface),hold=side_grip*weight*std::abs(across);
        const float limit=front?t.front_most_force:t.rear_most_force,sticky=front?t.front_grip:t.rear_grip,loose=front?t.front_slide_grip:t.rear_slide_grip;
        const float allowed=std::min((sliding[i]?loose:sticky)*(weight+pressed),limit)*this->surface[i];
        sliding[i]=pull*pull+hold*hold>allowed*allowed;
        if(sliding[i]) {
            const float biased=hold*(1-(front?t.front_pull_bias:t.rear_pull_bias)),size=std::hypot(pull,biased),kept=std::min(loose*(weight+pressed),limit)*this->surface[i];
            pull*=kept/size;hold=biased*kept/size;
        }
        // The road turns the wheel back towards rolling, never past it.
        if(!locked[i]) {
            const float rolling_speed=along/t.wheel_radius,next=wheel[i]-pull*t.wheel_radius/wheel_weight*dt;
            wheel[i]=(wheel[i]>=rolling_speed)!=(next>=rolling_speed)?rolling_speed:next;
        }
        const float force_side=pull*s+hold*c,force_ahead=pull*c-hold*s;
        change.side+=force_side;change.ahead+=force_ahead;change.spin+=at_ahead*force_side-at_side*force_ahead;
    }
    m.side+=change.side/t.mass*dt;m.ahead+=change.ahead/t.mass*dt;m.spin+=change.spin/inertia(t)*dt;
}
void ParadiseCar::step(const DriveTuning& t,const Input& given,Motion& m,const Vector& side,const Vector& up,const Vector& ahead,float climb) {
    Input in=given;surface=in.surface;
    // The handbrake holds on for a moment after it is let go, unless the car drifts.
    if(in.handbrake) {if(!hand) {hand=true;hand_time=0;}}
    else if(hand && (drift || hand_time>.275f || std::hypot(m.side,m.ahead)<.5f)) {hand=false;hand_off=0;}
    if(hand) {hand_time+=in.dt;in.boost=false;in.brake=drift?0:1-std::min(std::abs(in.steer),1.f);}
    else hand_off+=in.dt;
    const float dt=in.dt,top=t.max_mph*in.stretch,boost_top=t.boost_max_mph*in.stretch;
    if(!rolling) {land(t,m,in.stretch);last={side[0]*m.side+ahead[0]*m.ahead+up[0]*climb,side[1]*m.side+ahead[1]*m.ahead+up[1]*climb,side[2]*m.side+ahead[2]*m.ahead+up[2]*climb};}
    // In a drift the gas alone holds it, and the stick works around that.
    float stick=in.steer;
    if(drift) {
        const float with=std::max(stick*drift,0.f),against=std::min(stick*drift,0.f),hold=t.drift_gas_hold*in.gas;
        stick=drift*((1-hold*in.gas)*with+(t.drift_counter_reach+hold)*against+hold);
    }
    const float mph=m.ahead*to_mph,speed=std::hypot(m.side,m.ahead);
    const float pressed=.5f*6.1f*1.225f*speed*speed*t.downforce_lift;
    press=speed>1?std::min(pressed*20*(std::abs(ahead[1])+std::abs(m.side)/speed),t.slide_press*t.mass*gravity):0;

    // Boost.
    float gas=in.gas;
    if(in.boost && !in.reverse && mph>=5) {
        gas=1;
        if(mph<boost_top) {
            if(boosting==0 && since_kick>2 && mph<=t.boost_kick_mph) {
                const float slow=1-mph/t.boost_kick_mph;
                kick=std::clamp(t.boost_kick_max*slow*slow,t.boost_kick_min,t.boost_kick_max);
            }
            if(kick>boosting) {m.ahead+=t.boost_kick_accel*dt;since_kick=0;}
            else {m.ahead+=t.boost_accel*dt;since_kick+=dt;kick=0;}
        }
        boosting+=dt;
    } else {boosting=kick=0;since_kick+=dt;}

    // Engine, onto the wheels.
    float power=engine(t,in,m.ahead,gas);
    if(catching_at_low_speed(m,stick,gas)) power*=1-t.low_speed_gas_cut*.01f*std::clamp(std::abs(m.spin)*.5f,.25f,1.f);
    if(mph>(boosting>0?boost_top:top) || mph<-40) power=0;
    const std::array<float,4> share{t.power_front,t.power_front,t.power_rear,t.power_rear};
    for(unsigned i=0;i<4;++i) drive[i]=power*share[i];

    turn_wheels(t,in,m,stick,gas);
    Motion push;slide(t,in,m,push,stick,gas); // m/s2 and rad/s2.

    // Weight moves between the wheels.
    const float frames=dt*60;
    std::array<float,4> load{};
    {
        const Vector now{side[0]*m.side+ahead[0]*m.ahead+up[0]*climb,side[1]*m.side+ahead[1]*m.ahead+up[1]*climb,side[2]*m.side+ahead[2]*m.ahead+up[2]*climb};
        float sideways=0,forwards=0;
        for(unsigned i=0;i<3;++i) {const float gained=(now[i]-last[i])/dt;sideways+=side[i]*gained;forwards+=ahead[i]*gained;}
        last=now;
        const float base=t.wheel_front+t.wheel_rear,height=t.wheel_radius;
        const std::array factor{t.weight_side,t.weight_ahead},over{t.track_rear*2,base},accel{sideways,forwards},decay{t.weight_side_decay,t.weight_ahead_decay};
        for(unsigned i=0;i<2;++i) transfer[i]=std::clamp(transfer[i]*std::pow(decay[i],frames)+height/over[i]*t.mass*accel[i]*factor[i],-factor[i]*t.mass,factor[i]*t.mass);
        for(unsigned i=0;i<4;++i) {
            const float axle=(i<2?t.wheel_rear:t.wheel_front)/base*.5f;
            load[i]=t.mass*axle+((i%2?-transfer[0]:transfer[0])+(i<2?-transfer[1]:transfer[1]))/gravity;
        }
    }

    // Wheels: drive, then brakes, then the road.
    const float now_mph=mph;
    for(unsigned i=0;i<4;++i) wheel[i]+=drive[i]*dt/wheel_weight;
    const float strength=brake_strength(t,in,now_mph);
    if(!drift) push.ahead-=strength*std::lerp(t.brake_straight,t.brake_turning,std::min(std::abs(stick),1.f))*(now_mph>0?1:now_mph<0?-1:0)*std::min(std::abs(m.ahead),1.f);
    float front=strength,rear=in.gas>0 || in.brake<.9f?std::clamp((now_mph-60)/10,0.f,.75f)*strength:strength;
    if(t.power_rear<.1f) std::swap(front,rear);
    if(wheel[1]>wheel[3] || wheel[0]>wheel[2]) rear=0;
    const float fastest=t.max_rpm/to_rpm/ratio(t,gear,in.stretch);
    std::array<bool,4> locked{};
    for(unsigned i=0;i<4;++i) {
        const float amount=i<2?front:rear,most=i<2 && t.power_front<=0?10000.f:fastest,spin=wheel[i];
        const float slow=amount>0?1000*amount:in.gas<.1f?500.f:0.f;
        const bool turning=std::abs(spin)*wheel_weight>amount*100;
        float next=turning?std::copysign(std::max(0.f,std::abs(spin)-slow*dt/wheel_weight),spin):0;
        if(!in.reverse && now_mph>=0) next=std::max(next,0.f);
        wheel[i]=most>=0?std::min(next,most):std::max(next,most);
        locked[i]=!turning && std::abs(spin)>1e-6f;
    }
    // It locks the rear wheels; at walking pace, the driven ones.
    if(hand) {
        const unsigned first=std::abs(m.ahead)>=5 && !in.reverse?2:t.power_rear>0 && !in.reverse?2:0;
        for(unsigned i=first;i<first+2;++i) {wheel[i]=0;locked[i]=true;}
    }
    const float middle=(wheel[2]+wheel[3])*.5f,band=std::abs(middle)*.1f;
    for(unsigned i=2;i<4;++i) wheel[i]=std::clamp(wheel[i],middle-band,middle+band);

    m.side+=push.side*dt;m.ahead+=push.ahead*dt;m.spin+=push.spin*dt;
    float hold=.5f*6.1f*1.225f*(m.side*m.side+m.ahead*m.ahead)*t.downforce_lift;
    if(catching_at_low_speed(m,stick,gas)) hold*=std::min(std::abs(m.spin),3.f)*t.low_speed_grip+1;
    tyres(t,m,2,hold,0,locked,load,dt);
    tyres(t,m,0,hold,angle,locked,load,dt);
    const float drag=(boosting>0?t.drag*.75f:t.drag)/(in.stretch*in.stretch)*std::hypot(m.side,m.ahead)/t.mass*dt;
    m.side-=m.side*std::min(drag,1.f);m.ahead-=m.ahead*std::min(drag,1.f);
}
float ParadiseCar::drawn_angle(Motion m) const {
    if(!drift) return angle;
    return std::clamp(std::lerp(angle,std::copysign(slip_angle(m),m.side),std::min(std::abs(scale),1.f)),-.8f,.8f);
}
}
