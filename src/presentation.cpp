#include "presentation.h"
#include "cpu.h"
#include "file.h"
#include "paradise_drive.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <ostream>

namespace b2 {
namespace {
// Draw-time histories (ghost, traffic, props, shadows, car preview) are sampled only when drawn, and catch-up
// updates skip their draw. Pair samples up to this many simulation steps apart, instead of drawing the newest
// pose alone, which would jump ahead on every frame that ran two updates.
constexpr std::uint64_t history_span_limit=4;
float history_fraction(std::uint32_t span,std::uint64_t remainder) {
    // Display time lies at (span-1)+remainder steps after the older sample.
    return float((double(span-1)+double(remainder)/733333333.0)/span);
}
// A presentation near the original 60/50 Hz cadence draws each original frame once. Its measured frame time
// jitters around one frame, so menu/HUD interpolation and the boost-blur decay treat anything within these
// bounds as exactly the original cadence instead of switching per frame.
constexpr double original_cadence=0.95,cadence_tolerance=0.02;
using Matrix=std::array<float,16>;
using Quaternion=std::array<float,4>;

bool rotation(const Matrix& matrix,Quaternion& q,std::array<float,3>& scale) {
    float r[3][3];
    for(unsigned i=0;i<3;++i) {
        float length=0;
        for(unsigned j=0;j<3;++j) length+=matrix[i*4+j]*matrix[i*4+j];
        if(!(length>1e-12f) || !std::isfinite(length)) return false;
        scale[i]=std::sqrt(length);
        for(unsigned j=0;j<3;++j) r[i][j]=matrix[i*4+j]/scale[i];
    }
    const float determinant=r[0][0]*(r[1][1]*r[2][2]-r[1][2]*r[2][1])-
        r[0][1]*(r[1][0]*r[2][2]-r[1][2]*r[2][0])+r[0][2]*(r[1][0]*r[2][1]-r[1][1]*r[2][0]);
    // A pose must be rigid (possibly scaled/reflected), not a projection or
    // shear matrix. Preserve unsupported transforms exactly.
    if(std::abs(std::abs(determinant)-1.f)>0.002f) return false;
    if(determinant<0) {scale[2]=-scale[2];for(auto& v:r[2]) v=-v;}
    const float trace=r[0][0]+r[1][1]+r[2][2];
    if(trace>0) {
        const float s=2*std::sqrt(1+trace);
        q={(r[2][1]-r[1][2])/s,(r[0][2]-r[2][0])/s,(r[1][0]-r[0][1])/s,s*0.25f};
    } else {
        unsigned i=0;if(r[1][1]>r[i][i]) i=1;if(r[2][2]>r[i][i]) i=2;
        const unsigned j=(i+1)%3,k=(i+2)%3;
        const float s=2*std::sqrt(1+r[i][i]-r[j][j]-r[k][k]);
        q[i]=s*0.25f;q[j]=(r[i][j]+r[j][i])/s;q[k]=(r[i][k]+r[k][i])/s;q[3]=(r[k][j]-r[j][k])/s;
    }
    return true;
}
bool interpolate(const Matrix& a,const Matrix& b,float fraction,Matrix& output) {
    if(a==b) return false;
    Quaternion p,q;std::array<float,3> sa,sb;
    if(!rotation(a,p,sa) || !rotation(b,q,sb) || (sa[2]<0)!=(sb[2]<0)) return false;
    float distance=0;
    for(unsigned i=12;i<15;++i) {const auto d=b[i]-a[i];distance+=d*d;}
    // Camera cuts and teleports must not sweep across the track.
    if(!std::isfinite(distance) || distance>100.f*100.f) return false;
    float dot=0;for(unsigned i=0;i<4;++i) dot+=p[i]*q[i];
    float norm=0;
    for(unsigned i=0;i<4;++i) {q[i]=p[i]*(1-fraction)+q[i]*(dot<0?-fraction:fraction);norm+=q[i]*q[i];}
    norm=1/std::sqrt(norm);for(auto& v:q) v*=norm;
    const auto [x,y,z,w]=q;
    const float r[3][3]={{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)},
        {2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)},
        {2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)}};
    output=b;
    for(unsigned i=0;i<3;++i) {
        const auto scale=sa[i]+(sb[i]-sa[i])*fraction;
        for(unsigned j=0;j<3;++j) output[i*4+j]=r[i][j]*scale;
        output[12+i]=a[12+i]+(b[12+i]-a[12+i])*fraction;
    }
    // RwMatrix flags occupy padding, not a fourth basis component. A changed
    // pose is no longer the cached identity, even if its endpoint was one.
    output[3]=std::bit_cast<float>(std::bit_cast<std::uint32_t>(b[3])&~0x20000U);
    return true;
}
void original(Cpu& cpu,Memory& memory,std::uint32_t entry,std::uint32_t argument=0,std::uint32_t second=0) {
    const auto saved=cpu;
    const auto stack=cpu.registers[esp]-0x1000;
    memory.store(stack,entry);memory.store(stack+4,argument);
    memory.store(stack+8,second);
    cpu.registers[esp]=stack;
    invoke_native(cpu,memory,entry);
    const auto quantum=cpu.quantum_remaining;
    cpu=saved;cpu.quantum_remaining=quantum;
}
// The same for a routine that takes an object and several arguments.
void original_call(Cpu& cpu,Memory& memory,std::uint32_t entry,std::uint32_t object,std::initializer_list<std::uint32_t> arguments) {
    const auto saved=cpu;const auto stack=cpu.registers[esp]-0x1000;
    memory.store(stack,entry);std::uint32_t at=stack;for(const auto argument:arguments) memory.store(at+=4,argument);
    cpu.registers[esp]=stack;cpu.registers[ecx]=object;
    invoke_native(cpu,memory,entry);
    const auto quantum=cpu.quantum_remaining;cpu=saved;cpu.quantum_remaining=quantum;
}
// The title's own sparks, smoke and crash sound at a place in the world (A7FF0).
void title_effect(Cpu& cpu,Memory& memory,const ParadiseDrive::Effect& effect) {
    const auto body=memory.load<std::uint32_t>(effect.racer+8);if(!body || !memory.load<std::uint32_t>(0x34AB5C)) return;
    const auto saved=cpu;const auto stack=cpu.registers[esp]-0x1000,place=stack+0x100,way=stack+0x110;
    for(unsigned i=0;i<3;++i) {
        memory.store(place+i*4,std::bit_cast<std::uint32_t>(effect.place[i]));memory.store(way+i*4,std::bit_cast<std::uint32_t>(effect.way[i]));
    }
    // Kind 3 is two cars meeting (6ADA3), kind B exhaust smoke (869CD).
    const std::array<std::uint32_t,8> words{0xA7FF0,effect.kind,place,effect.kind==3?0U:way,0,effect.racer,0,std::bit_cast<std::uint32_t>(effect.strength)};
    for(unsigned i=0;i<words.size();++i) memory.store(stack+i*4,words[i]);
    cpu.registers[esp]=stack;cpu.registers[ecx]=0x3D8650;
    invoke_native(cpu,memory,0xA7FF0);
    const auto quantum=cpu.quantum_remaining;cpu=saved;cpu.quantum_remaining=quantum;
}
// One of the samples a race has loaded, through the title's own player for its display
// sounds (CCED0: sample, loudness, pitch as a share of 22050 Hz), so its sound volume applies.
void title_sample(Cpu& cpu,Memory& memory,const ParadiseDrive::Cue& cue) {
    constexpr std::uint32_t sounds=0x443FA0;
    // +11C is 2 while a race's sounds run; the display's +B0 is set once its samples are found.
    if(memory.load<std::uint32_t>(sounds+0x11C)!=2) return;
    const auto display=memory.load<std::uint32_t>(sounds+0x148),crash=memory.load<std::uint32_t>(sounds+0x13C);
    if(!display || !crash || !memory.load<std::uint32_t>(display+0xB0)) return;
    const auto place=std::uint32_t(cue.sample);
    const auto sample=memory.load<std::uint32_t>((place&0x10000?crash:display)+(place&0xFFFF));if(!sample) return;
    original_call(cpu,memory,0xCCED0,display,{sample,std::bit_cast<std::uint32_t>(cue.volume),std::bit_cast<std::uint32_t>(cue.pitch),0});
}
// The sixty pictures of fire behind the title's burning letters are there (2A781 loads them).
bool burning_ready(const Memory& memory) {
    for(std::uint32_t i=0;i<60;++i) if(!memory.load<std::uint32_t>(0x4CB5D0+i*4)) return false;
    return true;
}
// The title's big race text, the one that says Burnout! and Final Lap: its font,
// place, burning letters and fade. False where this mode has not put it up.
bool title_message(Cpu& cpu,Memory& memory,unsigned player,std::string_view text) {
    constexpr std::uint32_t hud=0x3D8570,buffers[]={0x30F6D8,0x30F8F8};
    // 1AC60 and the other layouts set bit 6 or 7 as they place it for a player.
    if(player>1 || text.empty() || !memory.load<std::uint32_t>(hud) || !(memory.load<std::uint32_t>(hud+8)&(0x40U<<player))) return false;
    const auto widget=buffers[player];
    if(memory.load<std::uint32_t>(hud+0x28+player*4)!=widget || memory.load<std::uint32_t>(widget)!=0x2B0800) return false;
    // A new line of text needs a free place in the title's own pool.
    if(!memory.load<std::uint32_t>(widget+0xC)) {
        const auto list=memory.load<std::uint32_t>(memory.load<std::uint32_t>(hud)+0x3C);
        const auto pool=list?memory.load<std::uint32_t>(list+memory.load<std::uint32_t>(widget+8)*16+4):0;
        if(!pool || !memory.load<std::uint32_t>(pool+0x18)) return false;
    }
    // The letters are read every frame, so they need a place of their own. +44 is
    // where each widget spells its Burnout count; the other player's is free
    // unless there are two people.
    const auto other=memory.load<std::uint32_t>(0x2FE374);
    const bool two=other && memory.load<std::uint32_t>(other+0xCC4)==1;
    const auto letters=buffers[two?player:1-player]+0x44;
    text=text.substr(0,31);
    for(std::uint32_t i=0;i<32;++i) memory.store<std::uint8_t>(letters+i,i<text.size()?std::uint8_t(text[i]):std::uint8_t{});
    const auto kept=cpu.registers[ecx];cpu.registers[ecx]=widget;
    original(cpu,memory,0x23210,letters,std::bit_cast<std::uint32_t>(2.f));cpu.registers[ecx]=kept;
    // What 23580 then does for Burnout!: the burning letters, wiped in.
    const auto node=memory.load<std::uint32_t>(widget+0xC);if(!node) return false;
    memory.store<std::uint32_t>(node+0x48,0x22A60);
    for(std::uint32_t i=0;i<16;i+=4) memory.store(node+0x10+i,memory.load<std::uint32_t>(0x3141FC+i));
    memory.store<std::uint32_t>(node+0x34,0);memory.store(node+0x38,std::bit_cast<std::uint32_t>(1.f));
    return true;
}
}
// A person's car is about to take its step (7F4E0): in a race where everybody is gets kept,
// in the replay everybody is put back there, and whoever crashed here crashes.
void title_replay_step(Cpu& cpu,Memory& memory,std::uint32_t racer) {
    auto& drive=*cpu.drive;if(racer!=memory.load<std::uint32_t>(0x2FE370)) return;
    if(!memory.load<std::uint32_t>(0x2FFD74)) {drive.record(memory,memory.load<std::uint32_t>(0x2FFD6C));return;}
    if(!drive.replaying(memory)) return;
    drive.lead(memory);const auto crashed=drive.crash_now(memory);
    for(const auto who:crashed) original_call(cpu,memory,0x86370,who,{0});
    if(!crashed.empty()) drive.lead(memory); // With the time that crash really took.
}
void Presentation::reset() {
    for(auto& pose:poses_) pose.address=0;
    for(auto& frame:frames_) frame.address=0;
    for(auto& preview:previews_) preview.address=0;
    for(auto& camera:cameras_) camera={};
    for(auto& item:ui_) item.node=0;
    for(auto& source:shadow_sources_) source.record=0;
    applied_count_=0;drawing_=syncing_=clock_started_=false;
    blur_={};sparks_={};ghost_position_=0;shadow_count_=0;
}
void Presentation::forget(std::uint32_t address) {
    for(auto& pose:poses_) if(pose.address==address) {pose.identity=UINT32_MAX;pose.step=0;pose.applied=false;}
}
void Presentation::frame(Cpu& cpu,std::uint32_t address,bool destroy) {
    if(!address || syncing_) return;
    auto* timing=cpu.game_timing;
    if(!timing || !timing->started) return;
    if(destroy) {
        for(auto& frame:frames_) if(frame.address==address) frame={};
        forget(address+0x10);
        for(auto& camera:cameras_) if(camera.frame==address) camera={};
        return;
    }
    if(drawing_ || !timing->update || timing->loading) return;
    Frame* available=nullptr;
    for(auto& frame:frames_) {
        if(frame.address==address) {frame.touched=timing->step;return;}
        if(!available && (!frame.address || frame.touched+2<timing->step)) available=&frame;
    }
    if(!available) throw NativeBoundary(0xE90D0,"presentation frame capacity exceeded");
    *available={address,timing->step};
}
void Presentation::camera(Cpu& cpu,std::uint32_t wrapper,unsigned controller,Memory* memory,std::uint32_t racer) {
    const auto& timing=*cpu.game_timing;
    if(!wrapper || drawing_ || !timing.started || !timing.update || timing.loading) return;
    auto found=std::ranges::find(cameras_,wrapper,&Camera::wrapper);
    if(found==cameras_.end()) {
        found=std::ranges::find_if(cameras_,[&](const auto& value){return !value.wrapper || value.touched+2<timing.step;});
        if(found==cameras_.end()) throw NativeBoundary(cpu.eip,"presentation camera capacity exceeded");
        *found={};found->wrapper=wrapper;
    }
    found->cut|=found->controller!=controller;found->controller=controller;
    found->touched=timing.step;found->racer=racer;
    if(memory && racer && cpu.drive) {
        HostFloatingScope floating(cpu.floating);
        cpu.drive->mode_step(*memory,racer);
        // Traffic caught in a Crashbreaker: wrecked and scored as if your car had hit
        // it (69CED to 69D1F), as long as the title has bodies and places left.
        for(const auto& [by,traffic]:std::exchange(cpu.drive->caught,{})) {
            const auto body=memory->load<std::uint32_t>(by+8);
            if(!body || memory->load<std::uint32_t>(traffic+0x1A0) || memory->load<std::uint32_t>(0x2FE370+0x128)>=28 || memory->load<std::uint32_t>(by+0xC+0x3F0)>=30) continue;
            original_call(cpu,*memory,0x9E760,traffic,{memory->load<std::uint32_t>(body+0x1D4),memory->load<std::uint32_t>(body+0x1E0)});
            if(memory->load<std::uint32_t>(traffic+0x1A0)) original_call(cpu,*memory,0x8A4D0,by+0xC,{body,traffic,memory->load<std::uint32_t>(traffic+0x190)});
        }
        if(!cpu.drive->exploding.empty()) cpu.drive->blow(*memory);
        // Road Rage is over: the title's own finish.
        if(std::exchange(cpu.drive->finish_race,false) && !memory->load<std::uint32_t>(racer+0x38) && !memory->load<std::uint32_t>(racer+0x3C)) original_call(cpu,*memory,0x84250,racer,{});
        cpu.drive->step_camera(*memory,wrapper,racer,timing.step);
        // Takedowns: the title's own crash routine (86370), unless the car is
        // already crashed or still protected after its last one (+E58).
        auto wrecks=std::move(cpu.drive->wrecks);cpu.drive->wrecks.clear();
        for(const auto victim:wrecks) {
            const auto body=memory->load<std::uint32_t>(victim+8);
            if(!body || memory->load<std::uint32_t>(victim+0xCD0) || std::bit_cast<float>(memory->load<std::uint32_t>(body+0xE58))>0) continue;
            const auto kept=cpu.registers[ecx];cpu.registers[ecx]=victim;
            original(cpu,*memory,0x86370,1);cpu.registers[ecx]=kept;
        }
        // Traffic you knocked aside, once far away: what 81DF0 does for each wreck
        // when a crash ends.
        for(const auto wreck:std::exchange(cpu.drive->cleared,{})) {
            const auto traffic=memory->load<std::uint32_t>(wreck+0xD30);
            if(!traffic || !memory->load<std::uint32_t>(wreck+0xE00) || memory->load<std::uint32_t>(traffic+0x1A0)!=wreck ||
               memory->load<std::uint32_t>(traffic+0x198) || memory->load<std::uint32_t>(traffic+0x19C)) continue;
            const auto kept=cpu.registers[ecx];memory->store<std::uint32_t>(traffic+0x1A0,0);
            cpu.registers[ecx]=traffic;original(cpu,*memory,0x9E0E0);
            cpu.registers[ecx]=0x2FE370;original(cpu,*memory,0x81D40,wreck);cpu.registers[ecx]=kept;
        }
        for(const auto& effect:std::exchange(cpu.drive->effects,{})) title_effect(cpu,*memory,effect);
        // Once a step, whoever's camera it is.
        if(racer==memory->load<std::uint32_t>(0x2FE370)) for(const auto& cue:cpu.drive->due_cues(1/60.f)) title_sample(cpu,*memory,cue);
        for(auto& message:std::exchange(cpu.drive->messages,{}))
            if(!title_message(cpu,*memory,message.player,message.text)) {
                auto& drive=*cpu.drive;
                if(drive.breaking(*memory) && drive.storage && burning_ready(*memory)) drive.shout={std::move(message.text),0};
                else if(drive.notes.size()<8) drive.notes.push_back(std::move(message.text));
            }
    }
}
void Presentation::camera_cut(Cpu& cpu,std::uint32_t wrapper) {
    if(drawing_ || !cpu.game_timing->update) return;
    for(auto& camera:cameras_) if(camera.wrapper==wrapper) camera.cut=true;
}
std::optional<std::array<float,3>> Presentation::camera_lens(std::uint32_t address) const {
    for(const auto& camera:cameras_) if(camera.address==address && camera.rendered_valid) return camera.rendered;
    return std::nullopt;
}
void Presentation::cameras(Cpu& cpu,Memory& memory) {
    const auto& timing=*cpu.game_timing;
    for(auto& camera:cameras_) camera.rendered_valid=false;
    for(auto& camera:cameras_) if(camera.wrapper && camera.touched+1>=timing.step) {
        // Replay uses the controller at wrapper+98. Its visibility scratch
        // array overlaps the driving camera's first mode record at +170.
        // Read the active controller's mode/shot, not that changing scratch.
        const auto address=memory.load<std::uint32_t>(camera.wrapper),slot=memory.load<std::uint32_t>(camera.wrapper+0x228);
        if(!address) continue;
        if(slot>2) throw NativeBoundary(0xADCA0,"unsupported camera mode stack");
        const auto frame=memory.load<std::uint32_t>(address+4);
        auto mode=camera.controller==1?
            memory.load<std::uint32_t>(camera.wrapper+0xF0)|(memory.load<std::uint32_t>(camera.wrapper+0x11C)<<8):
            memory.load<std::uint32_t>(camera.wrapper+0x170+slot*0xBC);
        if(camera.controller==2) {
            // B58C0 owns the trackside replay/demo cameras, including B5100's
            // zoom. Adjacent records can describe the same continuous shot.
            const auto record=memory.load<std::uint32_t>(camera.wrapper+0x4A4);
            mode=record?memory.load<std::uint32_t>(record+0x10):memory.load<std::uint32_t>(camera.wrapper+0x4A0);
        }
        const auto projection=memory.load<std::uint32_t>(address+0x14);
        const auto* shot=camera.controller<=1 && camera.racer && cpu.drive && projection==1?cpu.drive->shot(camera.racer):nullptr;
        if(camera.controller==1 && shot) mode=0x1000; // Its own changes of view are not on screen.
        const bool cut=camera.cut || (shot?shot->cut && camera.step!=timing.step:camera.replaced) || (shot && !camera.replaced) || address!=camera.address || frame!=camera.frame || mode!=camera.mode || projection!=camera.projection || camera.step+1<timing.step;
        camera.cut=false;camera.replaced=shot!=nullptr;
        if(cut) {
            forget(frame+0x10);camera.paired=false;
            // Projected HUD labels must not slide across an intentional cut.
            for(auto& item:ui_) item.node=0;
        }
        std::array<float,3> current{};
        unsigned i=0;for(const auto offset:{0x68U,0x6CU,0x80U}) current[i++]=std::bit_cast<float>(memory.load<std::uint32_t>(address+offset));
        camera.original=current;
        if(shot && frame) {
            // Same handedness and matrix flags as the original pose. The pose
            // history then samples ours, and end() puts the original back.
            std::memcpy(camera.pose.data(),memory.access(frame+0x10,64),64);camera.posed=true;
            std::array<float,16> pose;std::memcpy(pose.data(),camera.pose.data(),64);
            const auto &a=shot->ahead,&u=shot->up;
            std::array<float,3> side{u[1]*a[2]-u[2]*a[1],u[2]*a[0]-u[0]*a[2],u[0]*a[1]-u[1]*a[0]};
            const float handed=(pose[5]*pose[10]-pose[6]*pose[9])*pose[0]+(pose[6]*pose[8]-pose[4]*pose[10])*pose[1]+(pose[4]*pose[9]-pose[5]*pose[8])*pose[2];
            for(i=0;i<3;++i) {pose[i]=handed<0?-side[i]:side[i];pose[4+i]=u[i];pose[8+i]=a[i];pose[12+i]=shot->eye[i];}
            pose[3]=std::bit_cast<float>(camera.pose[3]&~0x20000U);
            std::memcpy(memory.access(frame+0x10,64),pose.data(),64);
            // Paradise's angle is the width of a 16:9 picture. Keep its height
            // on every screen shape; the original already chose the aspect.
            if(current[0]>0 && current[1]>0) {const float height=shot->width*9/16;current[0]*=height/current[1];current[1]=height;}
        }
        if(!cut && camera.step!=timing.step) {camera.previous=camera.current;camera.paired=true;}
        camera.address=address;camera.frame=frame;camera.mode=mode;camera.projection=projection;camera.step=timing.step;camera.current=current;
        if(!timing.render) continue;
        if(camera.posed) {syncing_=true;original(cpu,memory,0xE90D0,frame);syncing_=false;}
        const bool interpolate=camera.paired && current!=camera.previous;
        const bool adjust_fov=cpu.camera_fov!=100 && projection==1 && current[0]>0 && current[1]>0 &&
            std::isfinite(current[0]) && std::isfinite(current[1]);
        if(interpolate) {
            const auto fraction=float(double(timing.remainder)/733333333.0);
            for(i=0;i<3;++i) current[i]=camera.previous[i]+(current[i]-camera.previous[i])*fraction;
        }
        if(adjust_fov) {
            // RwCamera +68/+6C are tan(half-angle) view extents. Widen both
            // axes together, retaining the chosen full/split-screen aspect.
            constexpr auto radians=std::numbers::pi_v<float>/180.f;
            const auto half_angle=std::clamp(std::atan(current[1])*cpu.camera_fov/100.f,radians*.5f,radians*85.f);
            const auto height=std::tan(half_angle);
            current[0]*=height/current[1];current[1]=height;
        }
        camera.rendered=current;camera.rendered_valid=true;
        if(!interpolate && !adjust_fov && !camera.posed) continue;
        // View width, height and near clipping change together in A04A0.
        // Rebuild projection through the original setter, at the same fraction
        // as the pose, then restore all three before the next simulation step.
        // FOV uses this same scope so authored zoom never compounds or feeds
        // back into the camera controller, physics or replay simulation.
        for(i=0;i<2;++i) {
            memory.store<std::uint32_t>(address+0x68+i*4,std::bit_cast<std::uint32_t>(current[i]));
            memory.store<std::uint32_t>(address+0x70+i*4,std::bit_cast<std::uint32_t>(1.f/current[i]));
        }
        camera.view_scale=std::bit_cast<float>(memory.load<std::uint32_t>(camera.wrapper+0x210));
        memory.store(camera.wrapper+0x210,std::bit_cast<std::uint32_t>(1.f/current[0]));
        syncing_=true;original(cpu,memory,0xE8490,address,std::bit_cast<std::uint32_t>(current[2]));syncing_=false;
        camera.applied=true;
    }
}
bool Presentation::matrix(Cpu& cpu,Memory& memory,std::uint32_t address,std::uint32_t identity,Matrix* output,const Matrix* source) {
    if(!drawing_ || !address) return false;
    const auto& timing=*cpu.game_timing;
    auto index=((address>>4)*2654435761U)&(poses_.size()-1);
    Pose* found=nullptr;unsigned available=static_cast<unsigned>(poses_.size());
    for(unsigned probe=0;probe<poses_.size();++probe,index=(index+1)&(poses_.size()-1)) {
        auto& candidate=poses_[index];
        // A copied shadow can still reference an old owner after a prop slot
        // is reused. Keep both identities until that snapshot stops drawing.
        if(candidate.address==address && candidate.identity==identity) {found=&candidate;break;}
        if(!candidate.applied && (!candidate.address || candidate.step+history_span_limit+1<timing.step) && available==poses_.size()) available=static_cast<unsigned>(index);
        if(!candidate.address) break;
    }
    if(!found && available<poses_.size()) {index=available;found=&poses_[index];}
    if(!found) throw NativeBoundary(cpu.eip,"presentation pose capacity exceeded");
    auto& pose=*found;
    if(!pose.applied) {
        Matrix current;
        if(source) current=*source;
        else std::memcpy(current.data(),memory.access(address,64),64);
        if(pose.address!=address || pose.identity!=identity || pose.step+history_span_limit<timing.step) {
            pose={};pose.address=address;pose.identity=identity;pose.current=current;pose.step=timing.step;
        } else if(pose.step!=timing.step) {
            pose.span=static_cast<std::uint32_t>(timing.step-pose.step);
            pose.previous=pose.current;pose.current=current;pose.step=timing.step;pose.paired=true;
        }
    }
    if(!timing.render || !pose.paired) return false;
    Matrix blended;
    if(!interpolate(pose.previous,pose.current,history_fraction(pose.span,timing.remainder),blended)) return false;
    if(output) {*output=blended;return true;}
    // Ghost playback rebuilds its draw record for each view. Reapply the same
    // pose even if this address has already been drawn, without sampling twice.
    std::memcpy(memory.access(address,64),blended.data(),64);
    if(!pose.applied) {pose.applied=true;applied_[applied_count_++]=static_cast<std::uint16_t>(index);}
    return true;
}
void Presentation::car(Cpu& cpu,Memory& memory,std::uint32_t car) {
    if(!car) return;
    const auto model=memory.load<std::uint32_t>(car+0xCEC),body=memory.load<std::uint32_t>(car+8);
    if(!model || !body) return;
    matrix(cpu,memory,model+0xD00,car);
    matrix(cpu,memory,memory.load<std::uint32_t>(body+0x10),car);
    const auto parts=memory.load<std::uint32_t>(model+0x2C),wheels=memory.load<std::uint32_t>(model+0x30);
    if(parts>8 || wheels>4) throw NativeBoundary(0x85AC0,"unsupported vehicle pose layout");
    for(unsigned i=0;i<parts;++i) matrix(cpu,memory,model+0xEC0+i*64,car);
    for(unsigned i=0;i<wheels;++i) matrix(cpu,memory,memory.load<std::uint32_t>(body+0xBB8+i*4),car);
    if(cpu.drive && cpu.game_timing->render && !memory.load<std::uint32_t>(car+0xCD0)) look(cpu,memory,car,body,wheels);
}
// The title tilts a car's body over its wheels as it draws (FD8 about the nose,
// FD4 about the side, in degrees). Add our rocking there and turn the front
// wheels. Both are put back before the next game step.
void Presentation::look(Cpu& cpu,Memory& memory,std::uint32_t car,std::uint32_t body,unsigned wheels) {
    if(look_count_>=looks_.size()) return;
    const auto scene=memory.load<std::uint32_t>(0x34AB5C);
    const bool paused=scene && memory.load<std::uint32_t>(scene+8);
    const auto shown=cpu.drive->look(car,cpu.game_timing->step,ui_fraction_,paused);
    if(!shown) return;
    auto& saved=looks_[look_count_++];saved={};saved.body=body;
    const std::array<float,2> tilt{shown->pitch,shown->roll};
    for(unsigned i=0;i<2;++i) {
        saved.tilt[i]=memory.load<std::uint32_t>(body+0xFD4+i*4);
        memory.store(body+0xFD4+i*4,std::bit_cast<std::uint32_t>(std::bit_cast<float>(saved.tilt[i])+tilt[i]*180/std::numbers::pi_v<float>));
    }
    for(unsigned i=0;shown->wheels && i<2 && i<wheels;++i) {
        // 8BC is 2 once a wheel has come off; it is then posed in the world.
        const auto address=memory.load<std::uint32_t>(body+0xBB8+i*4);
        if(!address || memory.load<std::uint32_t>(body+0x8BC+i*0x84)==2) continue;
        Matrix pose;std::memcpy(pose.data(),memory.access(address,64),64);
        // The first row is the axle, mirrored on one side of the car.
        const float mirror=pose[0]<0?-1.f:1.f,now=std::atan2(pose[2]*mirror,pose[0]*mirror);
        const float turn=shown->wheel-now,c=std::cos(turn),s=std::sin(turn);
        if(!std::isfinite(turn)) continue;
        saved.wheels[i]=address;std::memcpy(saved.poses[i].data(),pose.data(),64);
        for(unsigned row=0;row<3;++row) {
            const float x=pose[row*4],z=pose[row*4+2];
            pose[row*4]=x*c-z*s;pose[row*4+2]=x*s+z*c;
        }
        std::memcpy(memory.access(address,64),pose.data(),64);
    }
}
void Presentation::begin(Cpu& cpu,Memory& memory) {
    auto& timing=*cpu.game_timing;
    timing.loading_started=false;drawing_=true;
    ui_fraction_=float(double(timing.remainder)/733333333.0);
    if(timing.render) {
        const auto rate=memory.load<std::uint32_t>(0x352720)?50U:60U;
        timing.render_frames=clock_started_?double(timing.last_cycles-render_cycles_)*rate/733333333.0:1;
        // Draw-owned animation consumes elapsed game time, including the title's
        // slow-motion scale, without changing the fixed physics/replay delta.
        timing.render_delta=float(timing.render_frames*std::bit_cast<float>(memory.load<std::uint32_t>(0x598188)));
        // The original clock advances after an update's draw. Extra displays
        // therefore see one more clock tick than that draw did.
        timing.render_offset=(ui_fraction_-(timing.update?0.f:1.f))*
            std::bit_cast<float>(memory.load<std::uint32_t>(0x598188));
        timing.scenery_animated=false;
        render_cycles_=timing.last_cycles;clock_started_=true;
    }
    // Each original update/draw boundary is visited even during catch-up, so
    // histories retain consecutive simulation poses rather than display poses.
    // Paused updates still advance the menu/scheduler, but do not dirty scene
    // frames. Keep their stationary histories alongside the car's history so
    // the camera and car resume at the same presentation fraction.
    const auto scene=memory.load<std::uint32_t>(0x34AB5C);
    if(scene && memory.load<std::uint32_t>(scene+8)) {
        for(auto& camera:cameras_) if(camera.wrapper && camera.touched+1>=timing.step) camera.touched=timing.step;
        for(auto& frame:frames_) if(frame.address && frame.touched+1>=timing.step) frame.touched=timing.step;
    }
    if(cpu.drive) cpu.drive->watch(memory,timing.step);
    cameras(cpu,memory);
    for(auto& frame:frames_) if(frame.address && frame.touched+1>=timing.step) {
        frame.applied=matrix(cpu,memory,frame.address+0x10,frame.address);
        if(frame.applied) {
            syncing_=true;original(cpu,memory,0xE90D0,frame.address);syncing_=false;
        }
    }
    if(!timing.loading) for(unsigned i=0;i<4;++i) car(cpu,memory,memory.load<std::uint32_t>(0x2FE370+i*4));
    // The flames hang on the cars exactly where this frame draws them.
    if(cpu.drive && timing.render) cpu.drive->fade_display(memory,scene && memory.load<std::uint32_t>(scene+8)?0.f:std::clamp(timing.render_delta,0.f,.1f));
    if(cpu.drive && timing.render) cpu.drive->lines_drawn=false;
    if(cpu.drive && timing.render) cpu.drive->burn(memory,scene && memory.load<std::uint32_t>(scene+8)?0.f:std::clamp(timing.render_delta,0.f,.1f));
    if(!timing.loading) {
        // BAF50 caches the race clock for fxspark. BB0D0 evaluates both ends
        // of each spark from that time, its birth time and original velocity.
        // Sample the clock alongside the poses; paused/slow-motion updates
        // then need no special prediction or extra particle simulation.
        constexpr auto address=0x3DB098U;
        const auto current=std::bit_cast<float>(memory.load<std::uint32_t>(address));
        if(!sparks_.step || sparks_.step+1<timing.step || current<sparks_.current) {
            sparks_={};sparks_.current=current;sparks_.step=timing.step;
        } else if(sparks_.step!=timing.step) {
            sparks_.previous=sparks_.current;sparks_.current=current;sparks_.step=timing.step;sparks_.paired=true;
        }
        if(timing.render && sparks_.paired) {
            memory.store(address,std::bit_cast<std::uint32_t>(sparks_.previous+(sparks_.current-sparks_.previous)*ui_fraction_));
            sparks_.applied=true;
        }
    }
}
void Presentation::end(Cpu& cpu,Memory& memory) {
    if(!drawing_) return;
    restore_shadows(memory);
    if(ghost_position_) {std::memcpy(memory.access(ghost_position_,12),ghost_original_.data(),12);ghost_position_=0;}
    if(sparks_.applied) {memory.store(0x3DB098,std::bit_cast<std::uint32_t>(sparks_.current));sparks_.applied=false;}
    while(look_count_) {
        const auto& saved=looks_[--look_count_];
        for(unsigned i=0;i<2;++i) {
            memory.store(saved.body+0xFD4+i*4,saved.tilt[i]);
            if(saved.wheels[i]) std::memcpy(memory.access(saved.wheels[i],64),saved.poses[i].data(),64);
        }
    }
    for(unsigned i=0;i<applied_count_;++i) {
        auto& pose=poses_[applied_[i]];
        if(!pose.applied) continue;
        std::memcpy(memory.access(pose.address,64),pose.current.data(),64);pose.applied=false;
    }
    applied_count_=0;
    for(auto& camera:cameras_) if(camera.posed) std::memcpy(memory.access(camera.frame+0x10,64),camera.pose.data(),64);
    for(auto& preview:previews_) if(preview.applied) {
        std::memcpy(memory.access(preview.address,24),preview.current.data(),24);preview.applied=false;
    }
    bool synchronized=false;
    if(cpu.game_timing->render) {
        syncing_=true;
        for(auto& camera:cameras_) if(camera.applied) {
            for(unsigned i=0;i<2;++i) {
                memory.store<std::uint32_t>(camera.address+0x68+i*4,std::bit_cast<std::uint32_t>(camera.original[i]));
                memory.store<std::uint32_t>(camera.address+0x70+i*4,std::bit_cast<std::uint32_t>(1.f/camera.original[i]));
            }
            original(cpu,memory,0xE8490,camera.address,std::bit_cast<std::uint32_t>(camera.original[2]));
            memory.store(camera.wrapper+0x210,std::bit_cast<std::uint32_t>(camera.view_scale));
            camera.applied=false;synchronized=true;
        }
        for(auto& camera:cameras_) if(camera.posed) {original(cpu,memory,0xE90D0,camera.frame);synchronized=true;}
        for(auto& frame:frames_) if(frame.applied) {
            original(cpu,memory,0xE90D0,frame.address);frame.applied=false;synchronized=true;
        }
        // Rebuild original camera/frustum and child matrices before physics can
        // observe them. The original scene synchronization has no draw calls.
        if(synchronized) original(cpu,memory,0xF2620);syncing_=false;
    }
    for(auto& camera:cameras_) camera.posed=false;
    drawing_=false;
}
void Presentation::traffic(Cpu& cpu,Memory& memory,std::uint32_t manager) {
    if(!drawing_) return;
    // 9B380's view lists contain 26 groups of at most 30 vehicles. The
    // vehicle's first 64 bytes are shared by its geometry, wheels and shadow.
    const auto view=memory.load<std::uint32_t>(cpu.registers[esp]+4);
    if(view>=4) throw NativeBoundary(0x9B380,"unsupported traffic view");
    for(unsigned group=view*26;group<(view+1)*26;++group) {
        const auto count=static_cast<std::int32_t>(memory.load<std::uint32_t>(manager+0x2DF7C+group*4));
        if(count<=0) continue;
        if(count>30) throw NativeBoundary(0x9B380,"unsupported traffic draw list");
        for(unsigned i=0;i<static_cast<unsigned>(count);++i) matrix(cpu,memory,memory.load<std::uint32_t>(manager+0x2AEBC+(group*30+i)*4),manager);
    }
}
void Presentation::ghost(Cpu& cpu,Memory& memory,std::uint32_t address) {
    if(!drawing_) return;
    // 7B280 builds a render record, not a matrix: the body starts at +10,
    // wheels at +70 and articulated parts at +1B0. Keep their poses together.
    const auto model=memory.load<std::uint32_t>(0x4BA93C),body=memory.load<std::uint32_t>(0x4B9C58);
    const auto parts=memory.load<std::uint32_t>(model+0x2C),wheels=memory.load<std::uint32_t>(body+0xB88);
    if(parts>8 || wheels>4) throw NativeBoundary(0x7B280,"unsupported ghost pose layout");
    matrix(cpu,memory,address+0x10,model);
    for(unsigned i=0;i<wheels;++i) matrix(cpu,memory,address+0x70+i*64,model);
    for(unsigned i=0;i<parts;++i) matrix(cpu,memory,address+0x1B0+i*64,model);
    // 884B0 projects the separate position at ghost+5E0. 7B280 copied it
    // before smoothing the render record at +5F0, so use its displayed body.
    if(cpu.game_timing->render) {
        if(!ghost_position_) {
            ghost_position_=address-0x10;
            std::memcpy(ghost_original_.data(),memory.access(ghost_position_,12),12);
        }
        std::memcpy(memory.access(address-0x10,12),memory.access(address+0x40,12),12);
    }
}
void Presentation::shadow_source(Memory& memory,std::uint32_t manager,std::uint32_t body) {
    const auto index=memory.load<std::uint32_t>(manager+4);
    if(index>=shadow_sources_.size()) return; // 789F0 also refuses a full buffer.
    auto& source=shadow_sources_[index];
    source.record=manager+8+index*0x30;source.body=body;
    source.address=memory.load<std::uint32_t>(body+0x10);
    std::memcpy(source.pose.data(),memory.access(source.address,64),64);
}
void Presentation::shadows(Cpu& cpu,Memory& memory,std::uint32_t manager) {
    if(!drawing_) return;
    // 826E7 records the source while 789F0 copies each shadow. Later vehicle
    // updates can add/recycle bodies, and drawing can compact matrix slots.
    // Neither the live list nor its matrices still describe this snapshot.
    const auto count=memory.load<std::uint32_t>(manager+4);
    if(!count) return;
    if(count>shadows_.size()) throw NativeBoundary(0x78C10,"physics shadow capacity exceeded");
    for(unsigned i=0;i<count;++i) {
        const auto record=manager+8+i*0x30;
        const auto& source=shadow_sources_[i];
        if(source.record!=record) continue;
        Matrix pose;
        if(!matrix(cpu,memory,source.address,source.body,&pose,&source.pose)) continue;
        auto& saved=shadows_[shadow_count_++];saved.address=record;
        std::memcpy(saved.original.data(),memory.access(record,48),48);
        std::memcpy(memory.access(record,12),pose.data()+12,12);
        // Match 789F0's orientation choice, including overturned bodies.
        const std::array right=std::abs(pose[1])<=0.8f?std::array{pose[0],pose[1],pose[2]}:
            std::array{pose[10],0.f,-pose[8]};
        std::memcpy(memory.access(record+0x10,12),right.data(),12);
    }
}
void Presentation::restore_shadows(Memory& memory) {
    for(unsigned i=0;i<shadow_count_;++i) {
        const auto& saved=shadows_[i];std::memcpy(memory.access(saved.address,48),saved.original.data(),48);
    }
    shadow_count_=0;
}
void Presentation::preview(Cpu& cpu,Memory& memory,std::uint32_t address) {
    if(!drawing_) return;
    const auto step=cpu.game_timing->step;
    const auto asset=memory.load<std::uint32_t>(address+0x10);
    const auto model=asset?memory.load<std::uint32_t>(asset+0x8C):0;
    auto found=std::ranges::find(previews_,address,&Preview::address);
    if(found==previews_.end()) found=std::ranges::find_if(previews_,[&](const auto& value){return !value.address || value.step+history_span_limit+1<step;});
    if(found==previews_.end()) throw NativeBoundary(0x2E280,"presentation preview capacity exceeded");
    auto& preview=*found;
    if(preview.applied) return;
    std::array<float,6> current;std::memcpy(current.data(),memory.access(address,24),24);
    if(preview.address!=address || preview.model!=model || preview.step+history_span_limit<step) {
        preview={};preview.address=address;preview.model=static_cast<std::uint32_t>(model);preview.current=current;preview.step=step;
    } else if(preview.step!=step) {
        preview.span=static_cast<std::uint32_t>(step-preview.step);
        preview.previous=preview.current;preview.current=current;preview.step=step;preview.paired=true;
    }
    if(!preview.paired) return;
    const float fraction=history_fraction(preview.span,cpu.game_timing->remainder);
    for(unsigned i:{0U,1U,2U,3U,5U}) {
        auto delta=preview.current[i]-preview.previous[i];
        if(i<2) delta=std::remainder(delta,360.f);
        current[i]=preview.previous[i]+delta*fraction;
    }
    std::memcpy(memory.access(address,24),current.data(),24);preview.applied=true;
}
unsigned Presentation::active_poses() const {
    unsigned count=applied_count_;
    for(const auto& preview:previews_) count+=preview.applied;
    return count;
}
void Presentation::ui(Cpu& cpu,Memory& memory,std::uint32_t node,std::uint32_t parameters) {
    // Frontend page changes hide/reconfigure persistent nodes without freeing
    // them. Their new visibility and layout must not blend with the old page.
    if(!node) {for(auto& item:ui_) item.node=0;return;}
    const auto& timing=*cpu.game_timing;
    if(parameters && (!drawing_ || !timing.render)) return;
    auto index=((node>>3)*2654435761U)&(ui_.size()-1);
    Ui* found=nullptr;Ui* available=nullptr;
    for(unsigned probe=0;probe<ui_.size();++probe,index=(index+1)&(ui_.size()-1)) {
        auto& item=ui_[index];
        if(item.node==node) {found=&item;break;}
        if(!available && (!item.node || item.step+2<timing.step)) available=&item;
        if(!item.node) break;
    }
    // C14A0 can reuse a node immediately. A new item must never inherit the
    // previous occupant's position, colour or animation history.
    if(!parameters) {if(found) {found->step=UINT64_MAX;found->paired=false;}return;}
    if(!found) found=available;
    if(!found) throw NativeBoundary(0xC1306,"presentation UI capacity exceeded");
    const auto ram=memory.primary();
    // Font callbacks keep their measured layout at payload+8 (1E720/229D0).
    // BFBF0 instead reads four UVs and a texture at payload+10. A different
    // image/crop must not inherit the previous trophy's shape while scrolling.
    const auto callback=ram.load<std::uint32_t>(node+0x50);
    const std::array identity{ram.load<std::uint32_t>(node+0x48),callback,
        ram.load<std::uint32_t>(node+0x28),ram.load<std::uint32_t>(node+0x2C),ram.load<std::uint32_t>(node+0x30),
        callback==0xBFBF0?ram.load<std::uint32_t>(node+0x34):0U,
        callback==0xBFBF0?ram.load<std::uint32_t>(node+0x38):0U};
    auto* output=ram.access(parameters,32);
    // 235C6 advances the Burnout text's wipe/blur amount on original updates;
    // 22A60 only reads it. Keep it at the same display fraction as the text.
    auto* blur=identity[1]==0x22A60?ram.access(node+0x40,4):nullptr;
    std::array<float,9> current{};std::memcpy(current.data(),output,32);
    if(blur) std::memcpy(&current[8],blur,4);
    auto& item=*found;
    // Menu panels mirror their signed rectangle when the slide changes sides.
    // Blending opposite orientations collapses the panel through the screen.
    const auto flipped=(std::bit_cast<std::uint32_t>(item.current[2])^std::bit_cast<std::uint32_t>(current[2])) |
        (std::bit_cast<std::uint32_t>(item.current[3])^std::bit_cast<std::uint32_t>(current[3]));
    if(item.node!=node || item.identity!=identity || (flipped&0x80000000U) || (item.step+1!=timing.step && item.step!=timing.step) ||
       (item.step==timing.step && std::memcmp(current.data(),item.current.data(),sizeof(current)))) {
        item={};item.node=node;item.identity=identity;item.current=current;item.step=timing.step;
    } else if(item.step!=timing.step) {
        item.previous=item.current;item.current=current;item.step=timing.step;item.paired=true;
    }
    if(!item.paired || timing.render_frames>=original_cadence || !std::memcmp(item.previous.data(),current.data(),sizeof(current))) return;
    // 2F050 wraps the looping character row by its full length. Its last END
    // duplicate stays drawable even offscreen; interpolating that coordinate
    // jump sweeps it across the row (or hides it for one update). Put the old
    // position in the current wrap before blending, for either scroll direction.
    std::uint32_t count=0;float spacing=0,scale=0;
    const auto carousel=ram.load<std::uint32_t>(0x4CB364);
    if(carousel && identity[0]==ram.load<std::uint32_t>(carousel+0x34)) {
        const auto model=ram.load<std::uint32_t>(carousel+0xC);
        if(model && ram.load<std::uint32_t>(model+4)) {
            count=ram.load<std::uint32_t>(model+8);
            spacing=std::bit_cast<float>(ram.load<std::uint32_t>(0x4D922C));
            scale=std::bit_cast<float>(ram.load<std::uint32_t>(identity[0]+8));
        }
    }
    // C1210 supplies only float position, size and colour here. Sample those
    // visual values before the widescreen transform; the original font/image
    // callback draws sharp geometry and its own blur at that position. Text,
    // textures and event state are never interpolated.
    // Keep the live guest x87 stack resident; all throwing reads precede SSE.
    const auto mxcsr=_mm_getcsr();_mm_setcsr(0x1F80);
    const auto fraction=_mm_set1_ps(ui_fraction_);
    const auto period=spacing*scale*count;
    for(unsigned i=0;i<8;i+=4) {
        auto previous=_mm_loadu_ps(item.previous.data()+i);const auto next=_mm_loadu_ps(current.data()+i);
        if(i==0 && period>0) {
            const auto length=_mm_set_ss(period);
            const auto wraps=_mm_cvt_ss2si(_mm_div_ss(_mm_sub_ss(next,previous),length));
            previous=_mm_add_ss(previous,_mm_mul_ss(length,_mm_cvtsi32_ss(length,wraps)));
        }
        _mm_storeu_ps(current.data()+i,_mm_add_ps(previous,_mm_mul_ps(_mm_sub_ps(next,previous),fraction)));
    }
    if(blur) {
        const auto previous=_mm_load_ss(&item.previous[8]),next=_mm_load_ss(&current[8]);
        _mm_store_ss(&current[8],_mm_add_ss(previous,_mm_mul_ss(_mm_sub_ss(next,previous),fraction)));
    }
    _mm_setcsr(mxcsr);
    std::memcpy(output,current.data(),32);
    if(blur) std::memcpy(blur,&current[8],4); // C1309 restores this after the callback.
}
namespace {
// Spare boost bars make the title's own bar (1DDC0) longer. It is drawn once, at
// its new length and with everything you have in one fill, in place of the title's.
bool longer_boost_bar(Cpu& cpu,Memory& memory,std::uint32_t node,std::uint32_t parameters) {
    std::uint32_t racer=0;
    for(const auto widget:{0x30F784U,0x30F9A4U}) if(memory.load<std::uint32_t>(widget+0xC)==node+8) {
        const auto slot=memory.load<std::uint32_t>(widget+4);
        if(slot<2) racer=memory.load<std::uint32_t>(0x2FE370+slot*4);
    }
    std::array<float,3> full{};
    const auto pieces=cpu.drive->bar_pieces(racer,full);if(!pieces) return false;
    std::array<std::uint32_t,8> place{},look{};
    for(unsigned i=0;i<8;++i) {place[i]=memory.load<std::uint32_t>(parameters+i*4);look[i]=memory.load<std::uint32_t>(node+0x28+i*4);}
    // What C1306 does to the title's own next: the widescreen correction.
    const auto fit=cpu.hud_layout?cpu.hud_layout->transform(memory.load<std::uint32_t>(node+0x4C)):std::array<float,2>{1,0};
    const float left=std::bit_cast<float>(place[0])*fit[0]+fit[1],wide=std::bit_cast<float>(place[2])*fit[0];
    const float own=std::bit_cast<float>(look[0]),coming=std::bit_cast<float>(look[4]);
    if(!std::isfinite(left) || !(wide>1 && wide<2000) || !(std::bit_cast<float>(place[7])>0) || !std::isfinite(own)) return false;
    const auto put=[](std::uint32_t& to,float value) {to=std::bit_cast<std::uint32_t>(value);};
    put(place[0],left);put(place[2],wide*(1+ParadiseDrive::bar_step*float(pieces)));
    put(place[7],std::bit_cast<float>(place[7])*cpu.drive->display); // Comes and goes with the rest.
    float held=std::clamp(own,0.f,1.f);for(unsigned i=0;i<pieces;++i) held+=full[i];
    const float bars=float(1+pieces);
    // Rounding must not keep a full bar from being drawn as full.
    put(look[0],held>bars-.005f?1.f:held/bars);
    if(coming>=0) put(look[4],std::min(coming,1.f)/bars); // Earned while boosting; below zero is none.
    const auto store=cpu.registers[esp]-0x1000+0x100;
    for(unsigned n=0;n<8;++n) {memory.store(store+n*4,place[n]);memory.store(store+0x20+n*4,look[n]);}
    original(cpu,memory,0x1DDC0,store,store+0x20);
    return true;
}
}
namespace {
// How wide the title's font 317900 sets a text for each unit of its height (BF590).
float text_measure(const Memory& memory,std::uint32_t font,std::string_view text) {
    const auto glyphs=memory.load<std::uint32_t>(font+0x1198);if(!glyphs || text.empty()) return 0;
    const auto value=[&](std::uint32_t at) {return std::bit_cast<float>(memory.load<std::uint32_t>(at));};
    float wide=0;for(std::size_t i=0;i<text.size();++i) {
        const auto glyph=glyphs+std::uint32_t(std::uint8_t(text[i]))*20;wide+=value(glyph+8);
        if(i) wide+=value(glyph+0xC);
        if(i+1<text.size()) wide+=value(glyph+0x10);
    }
    return wide*value(font+0x1194);
}
void draw_text(Cpu& cpu,Memory& memory,std::uint32_t font,std::uint32_t text,float measure,const std::array<float,8>& place) {
    const float wide=place[2],high=place[3];if(!(wide>0) || !(high>0) || !(measure>0)) return;
    const std::array<std::uint32_t,8> look{font,text,std::bit_cast<std::uint32_t>(1/measure),std::bit_cast<std::uint32_t>(1.2f/wide),std::bit_cast<std::uint32_t>(1.2f/high)};
    const auto store=cpu.registers[esp]-0x1000+0x100;
    for(unsigned n=0;n<8;++n) {memory.store(store+n*4,std::bit_cast<std::uint32_t>(place[n]));memory.store(store+0x20+n*4,look[n]);}
    original(cpu,memory,0xBFE70,store,store+0x20);
}
// Burnout!'s burning letters (22A60) where the title has no race text: the same font, size,
// height and outline as 1ADA7 gives that one, wiped in over .4 s and faded out over the last .3.
void burning_line(Cpu& cpu,Memory& memory,std::uint32_t text) {
    constexpr std::uint32_t font=0x317900;auto& drive=*cpu.drive;const auto& shout=drive.shout;
    if(shout.text.empty() || !burning_ready(memory)) return;
    const auto number=[&](std::uint32_t at,float low,float high,float other) {const float v=std::bit_cast<float>(memory.load<std::uint32_t>(at));return v>=low && v<=high?v:other;};
    const auto words=std::string_view(shout.text).substr(0,47);
    for(std::uint32_t i=0;i<48;++i) memory.store<std::uint8_t>(text+i,i<words.size()?std::uint8_t(words[i]):std::uint8_t{});
    const float measure=text_measure(memory,font,words),high=number(0x4D4D28,8,120,36),wide=measure*high;
    if(!std::isfinite(wide) || !(wide>0) || wide>900) return;
    auto* layout=cpu.hud_layout;const bool fits=layout && layout->enabled;
    const float scale=fits?layout->scale:1,middle=320*scale+(fits?(layout->root_x+320*layout->root_scale)*(1-scale):0);
    const float outline=number(0x4D4C4C,.1f,10,1.2f),fade=std::clamp((ParadiseDrive::shout_seconds-shout.age)/.3f,0.f,1.f);
    const std::array<float,8> place{middle-wide*scale*.5f,number(0x4D1F20,1,400,115),wide*scale,high,0,0,0,255*fade*drive.display};
    const std::array<std::uint32_t,8> look{font,text,std::bit_cast<std::uint32_t>(1/measure),std::bit_cast<std::uint32_t>(outline/(wide*scale)),std::bit_cast<std::uint32_t>(outline/high),
        std::uint32_t(std::max(shout.age,0.f)*60)%60,std::bit_cast<std::uint32_t>(std::max(1-2.5f*shout.age,0.f))};
    const auto store=cpu.registers[esp]-0x1000+0x100;const float kept=layout?layout->draw_scale:1;
    for(unsigned n=0;n<8;++n) {memory.store(store+n*4,std::bit_cast<std::uint32_t>(place[n]));memory.store(store+0x20+n*4,look[n]);}
    if(layout) layout->draw_scale=scale;
    original(cpu,memory,0x22A60,store,store+0x20);
    if(layout) layout->draw_scale=kept;
}
// Road Rage and Crashbreaker speak through the title's own font, before the first
// piece of the race display each frame.
void mode_lines(Cpu& cpu,Memory& memory) {
    constexpr std::uint32_t font=0x317900,room=48;auto& drive=*cpu.drive;if(!drive.storage) return;
    auto* layout=cpu.hud_layout;const float kept=layout?layout->draw_scale:1;const bool fits=layout && layout->enabled;
    std::uint32_t text=drive.storage+0x100;
    for(const auto& line:drive.lines(memory)) {
        if(text+room>drive.storage+0x1000) break;
        const auto words=std::string_view(line.text).substr(0,room-1);
        for(std::uint32_t i=0;i<room;++i) memory.store<std::uint8_t>(text+i,i<words.size()?std::uint8_t(words[i]):std::uint8_t{});
        const float measure=text_measure(memory,font,words),wide=measure*line.size;
        if(std::isfinite(wide) && wide>0 && wide<900) {
            // The widescreen correction, about the edge or middle this line belongs to.
            const float scale=fits?layout->scale:1,shift=fits?(layout->root_x+line.x*layout->root_scale)*(1-scale):0;
            const float left=line.x-(line.side<0?0:line.side>0?wide:wide*.5f);
            if(layout) layout->draw_scale=scale;
            draw_text(cpu,memory,font,text,measure,{left*scale+shift,line.y,wide*scale,line.size,line.colour[0],line.colour[1],line.colour[2],255*drive.display});
        }
        text+=room;
    }
    if(layout) layout->draw_scale=kept;
    if(text+room<=drive.storage+0x1000) burning_line(cpu,memory,text);
}
// Our rows can make the main menu longer than it shows: dots where there is more.
void menu_dots(Cpu& cpu,Memory& memory,std::uint32_t node,std::uint32_t parameters) {
    const auto& menu=cpu.drive->menu;constexpr std::uint32_t widget=0x3287A8;
    if(memory.load<std::uint32_t>(widget+0xC)!=menu.column) return;
    for(const bool below:{false,true}) {
        const unsigned row=below?6:0;
        if((below?menu.first+7>=menu.all.size():!menu.first) || memory.load<std::uint32_t>(widget+0x4C+row*4)!=node+8 ||
           memory.load<std::uint32_t>(node+0x2C)!=menu.all[menu.first+row].text) continue;
        std::array<float,8> place;for(unsigned i=0;i<8;++i) place[i]=std::bit_cast<float>(memory.load<std::uint32_t>(parameters+i*4));
        const auto fit=cpu.hud_layout?cpu.hud_layout->transform(memory.load<std::uint32_t>(node+0x4C)):std::array<float,2>{1,0};
        const auto font=memory.load<std::uint32_t>(node+0x28),text=cpu.drive->storage+0x80;const float measure=text_measure(memory,font,"...");
        const float middle=(place[0]+place[2]*.5f)*fit[0]+fit[1],wide=place[3]*measure*fit[0];
        if(!std::isfinite(middle) || !(wide>0 && wide<400)) continue;
        place[0]=middle-wide*.5f;place[2]=wide;place[1]+=place[3]*(below?.7f:-.75f);
        draw_text(cpu,memory,font,text,measure,place);
    }
}
}
void title_ui(Cpu& cpu,Memory& memory,std::uint32_t node,std::uint32_t parameters) {
    if(cpu.presentation && cpu.game_timing) cpu.presentation->ui(cpu,memory,node,parameters);
    if(parameters && cpu.drive && cpu.drive->menu.all.size()>7 && cpu.drive->storage) {HostFloatingScope floating(cpu.floating);menu_dots(cpu,memory,node,parameters);}
    if(parameters && cpu.drive && (cpu.drive->special(memory) || cpu.drive->talking(memory))) {
        const auto hud=memory.load<std::uint32_t>(0x3D8570);
        const auto list=hud?memory.load<std::uint32_t>(hud+0x3C):0,slot=memory.load<std::uint32_t>(node+0x4C);
        if(list && slot>=list && slot-list<memory.load<std::uint32_t>(hud+0x40)*16) {
            if(!cpu.drive->lines_drawn && cpu.drive->display>0) {HostFloatingScope floating(cpu.floating);cpu.drive->lines_drawn=true;mode_lines(cpu,memory);}
            // Road Rage has no laps, places, lap times or score to show, and its own clock.
            if(cpu.drive->raging(memory)) {
                const auto drawn=memory.load<std::uint32_t>(node+0x50);bool away=drawn==0x205B0 || drawn==0x23B70;
                for(const auto held:{0x30F6A4U+0x14,0x30F6A4U+0x18,0x30F684U+0xC,0x30F684U+0x10,0x30F684U+0x14,0x30F64CU+0xC,0x30F64CU+0x10}) away|=memory.load<std::uint32_t>(held)==node+8;
                if(away) {HostFloatingScope floating(cpu.floating);memory.store(parameters+4,std::bit_cast<std::uint32_t>(std::bit_cast<float>(memory.load<std::uint32_t>(parameters+4))+4000));}
            }
        }
    }
    if(parameters && cpu.drive && cpu.drive->takedowns && cpu.drive->display>0 && memory.load<std::uint32_t>(node+0x50)==0x1DDC0) {
        HostFloatingScope floating(cpu.floating);
        // The title's own goes off the screen; it works its place out afresh every time.
        if(longer_boost_bar(cpu,memory,node,parameters))
            memory.store(parameters+4,std::bit_cast<std::uint32_t>(std::bit_cast<float>(memory.load<std::uint32_t>(parameters+4))+4000));
    }
    // A takedown clears the race display, all but the line of text naming it. Only
    // this draw is changed: C1210 works these numbers out afresh every time.
    if(!parameters || !cpu.drive || cpu.drive->display>=1) return;
    const auto ram=memory.primary();
    const auto manager=ram.load<std::uint32_t>(0x3D8570);if(!manager) return;
    const auto list=ram.load<std::uint32_t>(manager+0x3C),place=ram.load<std::uint32_t>(node+0x4C)-list;
    if(place>=ram.load<std::uint32_t>(manager+0x40)*16 || place==ram.load<std::uint32_t>(ParadiseDrive::text_widget+8)*16) return;
    auto* output=ram.access(parameters,32);
    // As in ui(): the guest's x87 values are live, so SSE only.
    const auto mxcsr=_mm_getcsr();_mm_setcsr(0x1F80);
    std::array<float,8> values{};std::memcpy(values.data(),output,32);
    values[7]*=cpu.drive->display;
    if(cpu.drive->display<=0) values[1]+=4000; // Some gauges ignore the fade; off the screen with them.
    std::memcpy(output,values.data(),32);_mm_setcsr(mxcsr);
}
void Presentation::capture_ui(std::ostream& output,const Memory& memory,std::uint64_t step) const {
    output<<'[';bool first=true;
    for(const auto& item:ui_) if(item.node && item.step<=step && item.step+1>=step) {
        if(!first) output<<',';first=false;
        output<<std::format("{{\"node\":{},\"step\":{},\"paired\":{},\"previous\":{},\"current\":{},\"source\":{},\"parent\":{}}}",
            json(hex32(item.node)),item.step,item.paired,
            json(hex_bytes(std::as_bytes(std::span(item.previous)))),json(hex_bytes(std::as_bytes(std::span(item.current)))),
            json(hex_bytes({static_cast<const std::byte*>(memory.access(item.node,0x54)),0x54})),
            json(hex_bytes({static_cast<const std::byte*>(memory.access(item.identity[0],0x40)),0x40})));
    }
    output<<']';
}
std::uint32_t Presentation::blur_alpha(double frames,std::uint64_t step,std::uint32_t alpha,std::uint32_t filter) {
    // A97C0's two original view filters must keep independent histories.
    if(filter!=0x4431F8 && filter!=0x443858) throw NativeBoundary(0xA97FF,"unsupported blur filter");
    auto& blur=blur_[filter==0x443858];
    alpha&=255U;
    // A9750/A9790 clear history for one original frame; A9C65 restores the
    // strength after drawing. Extra displays must not shorten that clear.
    if(!alpha) blur.clear_step=step;
    if(blur.clear_step==step) alpha=0;
    if(!alpha || alpha==255 || std::abs(frames-1)<cadence_tolerance) {blur.error=0;return alpha;}
    // A97C0 blends the previous displayed image. Preserve its original decay
    // per second: several short displays must retain the same total history
    // as one original 50/60 Hz frame. Zero/full strength remain exact.
    // Carry byte rounding forward so very high refresh rates do not change
    // the decay again through repeated rounding of a near-opaque blend.
    const auto value=std::pow(double(alpha)/255,frames)*255+blur.error;
    const auto rounded=static_cast<std::uint32_t>(std::clamp(value+0.5,0.0,255.0));
    blur.error=value-rounded;
    return rounded;
}
std::uint32_t title_blur_alpha(Cpu& cpu,std::uint32_t alpha,std::uint32_t filter) {
    if(!cpu.presentation || !cpu.game_timing || !cpu.game_timing->started) return alpha;
    HostFloatingScope floating(cpu.floating);
    return cpu.presentation->blur_alpha(cpu.game_timing->render_frames,cpu.game_timing->step,alpha,filter);
}
void title_presentation(Cpu& cpu,Memory& memory,std::uint32_t site,std::uint32_t object) {
    if(!cpu.presentation || !cpu.game_timing) return;
    // Frame notifications only record integer addresses; keep the guest x87
    // stack resident on this frequently called path.
    switch(site) {
    case 0:cpu.presentation->reset();return;
    case 0xE90D0:cpu.presentation->frame(cpu,object);return;
    case 0xE9040:case 0xE8F60:cpu.presentation->frame(cpu,object,true);return;
    case 0xADCA0:cpu.presentation->camera(cpu,object,0,&memory,memory.load<std::uint32_t>(cpu.registers[esp]+4));return;
    // The title films a crash with this one instead of ADCA0: same car, same wrapper.
    // A replay keeps its own view, and nothing of the race runs in it.
    case 0xA6130: {
        const bool race=memory.load<std::uint32_t>(0x2FFD74)==0;
        cpu.presentation->camera(cpu,object,1,race?&memory:nullptr,race?memory.load<std::uint32_t>(cpu.registers[esp]+4):0);return;
    }
    case 0xB58C0:cpu.presentation->camera(cpu,object,2);return;
    case 0xA9790:cpu.presentation->camera_cut(cpu,object-8);return;
    case 0x826E7:cpu.presentation->shadow_source(memory,object,memory.load<std::uint32_t>(cpu.registers[ebx]));return;
    case 0x795F5:cpu.presentation->restore_shadows(memory);return;
    }
    HostFloatingScope floating(cpu.floating);
    switch(site) {
    case 1:cpu.presentation->begin(cpu,memory);break;
    case 2:cpu.presentation->end(cpu,memory);break;
    case 0x9B380:cpu.presentation->traffic(cpu,memory,object);break;
    case 0x7BEDE:cpu.presentation->ghost(cpu,memory,object);break;
    case 0x78C10:cpu.presentation->shadows(cpu,memory,object);break;
    case 0x8EBC5: {
        // 8EB10 compacts dead physics props before this point. Bind the
        // remaining matrix slot to its actual body, including slot reuse.
        const auto manager=cpu.registers[ebx];
        const auto body=memory.load<std::uint32_t>(manager+0xD4C+(object-manager-0x14C)/16);
        cpu.presentation->matrix(cpu,memory,object,body);
        break;
    }
    case 0x2E280:cpu.presentation->preview(cpu,memory,object);break;
    }
}
}
