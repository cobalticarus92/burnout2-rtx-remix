// Replays of a race driven with our driving, takedowns or modes. See Tape in paradise_drive.h.
namespace {
constexpr std::uint32_t tape_length=0x2FFD68,tape_step=0x2FFD6C; // The title's own recording of the buttons.
}
void ParadiseDrive::record(const Memory& memory,std::uint32_t step) {
    if(step==0) tape={};
    if(tape.broken) return;
    if(step>tape.frames.size()) {tape={};tape.broken=true;return;} // Its beginning is missing.
    tape.frames.resize(step); // The title may stay on one step for a while; the last one counts.
    auto& frame=tape.frames.emplace_back();
    for(unsigned i=0;i<frame.size();++i) {
        const auto racer=memory.load<std::uint32_t>(0x2FE370+i*4),body=racer?memory.load<std::uint32_t>(racer+8):0,matrix=body?memory.load<std::uint32_t>(body+0x10):0;
        if(!matrix) continue;
        auto& m=frame[i];m.racer=racer;
        for(unsigned n=0;n<m.place.size();++n) m.place[n]=memory.load<std::uint32_t>(matrix+n*4);
        for(unsigned n=0;n<m.motion.size();++n) m.motion[n]=memory.load<std::uint32_t>(body+0x60+n*4); // Speeds, momentum, forces, turning.
        m.speed=memory.load<std::uint32_t>(body+0x134);m.crashed=memory.load<std::uint32_t>(racer+0xCD0);
        m.countdown=memory.load<std::uint32_t>(racer+0xCD4);m.boost=memory.load<std::uint32_t>(racer+0x608);
    }
    tape.changed|=handling || takedowns || special(memory);tape.endless|=raging(memory);
}
bool ParadiseDrive::replaying(const Memory& memory) const {
    // 4CD80C: a demonstration from the disc, which has nothing to do with us.
    if(!demo(memory) || !tape.changed || tape.broken || memory.load<std::uint32_t>(0x4CD80C)) return false;
    const auto length=memory.load<std::uint32_t>(tape_length);
    return length && tape.frames.size()+1>=length && tape.frames.size()<=std::size_t(length)+1;
}
bool ParadiseDrive::crash_soon(const Memory& memory,std::uint32_t racer) const {
    const std::size_t step=memory.load<std::uint32_t>(tape_step);
    for(auto at=step;at<=step+2 && at<tape.frames.size();++at) for(const auto& m:tape.frames[at]) if(m.racer==racer && m.crashed) return true;
    return false;
}
void ParadiseDrive::lead(Memory& memory) const {
    const std::size_t step=memory.load<std::uint32_t>(tape_step);if(step>=tape.frames.size()) return;
    for(unsigned i=0;i<4;++i) {
        const auto& m=tape.frames[step][i];const auto racer=memory.load<std::uint32_t>(0x2FE370+i*4);
        if(!racer || m.racer!=racer) continue;
        const auto body=memory.load<std::uint32_t>(racer+8),matrix=body?memory.load<std::uint32_t>(body+0x10):0;if(!matrix) continue;
        for(unsigned n=0;n<m.place.size();++n) memory.store<std::uint32_t>(matrix+n*4,m.place[n]);
        for(unsigned n=0;n<m.motion.size();++n) memory.store<std::uint32_t>(body+0x60+n*4,m.motion[n]);
        memory.store<std::uint32_t>(body+0x134,m.speed);memory.store<std::uint32_t>(racer+0x608,m.boost);
        if(!memory.load<std::uint32_t>(racer+0xCD0)) continue;
        // The title ends a crash when its time runs out.
        if(m.crashed) memory.store<std::uint32_t>(racer+0xCD4,m.countdown);
        else if(!crash_soon(memory,racer)) real_to(memory,racer+0xCD4,-.001f);
    }
}
std::vector<std::uint32_t> ParadiseDrive::crash_now(const Memory& memory) const {
    std::vector<std::uint32_t> out;const std::size_t step=memory.load<std::uint32_t>(tape_step);
    if(step<tape.frames.size()) for(unsigned i=0;i<4;++i) {
        const auto& m=tape.frames[step][i];
        if(m.racer && m.crashed && m.racer==memory.load<std::uint32_t>(0x2FE370+i*4) && !memory.load<std::uint32_t>(m.racer+0xCD0)) out.push_back(m.racer);
    }
    return out;
}
// A racer is about to crash (86370). True: in the race it did not.
bool title_replay_spares(Cpu& cpu,Memory& memory,std::uint32_t racer) {return cpu.drive->replaying(memory) && !cpu.drive->crash_soon(memory,racer);}
// 88C84: the replay need not be ended for a car out of place; ours are put right each step.
bool title_replay_holds(Cpu& cpu,Memory& memory) {return cpu.drive->replaying(memory);}
