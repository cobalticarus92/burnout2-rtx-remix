// Road Rage and Crashbreaker: two entries of our own in the title's main menu.
// Road Rage is a Single Race (mode 1) run as Burnout 3's event: three minutes, laps
// that never end, rivals that come straight back, a car that takes only so much.
// Crashbreaker is a Crash junction (mode 7) where wrecked traffic fills the boost for a blast.
// The rules are Burnout 3's and Revenge's; the code and most numbers are ours.
namespace {
constexpr std::uint32_t rage_mark=0x45474152,breaker_mark=0x4B415242; // An item's type; the title only looks at it for mode 2.
constexpr std::uint32_t menu_widget=0x3287A8,crash_session=0x300540;
constexpr std::uint32_t name_rage=0,name_breaker=0x20,results_text=0x40,dots_text=0x80;
void letters(Memory& memory,std::uint32_t at,std::string_view text,std::uint32_t room) {
    for(std::uint32_t i=0;i<room;++i) memory.store<std::uint8_t>(at+i,i<text.size() && i+1<room?std::uint8_t(text[i]):std::uint8_t{});
}
ParadiseDrive::MenuItem menu_item(const Memory& memory,std::uint32_t at) {
    return {memory.load<std::uint32_t>(at),memory.load<std::uint32_t>(at+4),memory.load<std::uint32_t>(at+8),memory.load<std::uint32_t>(at+12)};
}
// The title's list has room for seven rows and draws seven, so it is given seven of
// ours at a time.
void show_menu(ParadiseDrive& drive,Memory& memory) {
    const auto items=memory.load<std::uint32_t>(drive.menu.column+4);
    const auto count=std::min<std::size_t>(drive.menu.all.size(),7);
    for(std::size_t i=0;i<count;++i) {
        const auto& item=drive.menu.all[drive.menu.first+i];const auto at=items+std::uint32_t(i)*16;
        memory.store(at,item.text);memory.store(at+4,item.flags);memory.store(at+8,item.type);memory.store(at+12,item.mode);
    }
    memory.store(drive.menu.column,std::uint32_t(count));
    // The rows are laid out afresh when the widget holds no row.
    if(memory.load<std::uint32_t>(menu_widget+0xC)==drive.menu.column) memory.store<std::uint32_t>(menu_widget+0x10,UINT32_MAX);
}
void keep_menu(ParadiseDrive& drive,const Memory& memory) { // The title locks rows after it has built them.
    const auto items=memory.load<std::uint32_t>(drive.menu.column+4);
    for(std::size_t i=0;i<7 && drive.menu.first+i<drive.menu.all.size();++i) drive.menu.all[drive.menu.first+i]=menu_item(memory,items+std::uint32_t(i)*16);
}
void results_name(ParadiseDrive& drive,Memory& memory,std::string_view text) {
    // Entry 108 of the language's texts, "Race Results", heads the results page.
    const auto language=memory.load<std::uint32_t>(0x352728);if(!drive.storage || language>15) return;
    const auto table=memory.load<std::uint32_t>(0x35272C+language*4);if(!table) return;
    const auto entry=table+108*4,ours=drive.storage+results_text;
    if(const auto now=memory.load<std::uint32_t>(entry);now!=ours) {drive.title_entry=entry;drive.title_text=now;}
    letters(memory,ours,text,0x40);memory.store(entry,ours);
}
void own_results_name(ParadiseDrive& drive,Memory& memory) {
    if(drive.title_entry && drive.storage && memory.load<std::uint32_t>(drive.title_entry)==drive.storage+results_text) memory.store(drive.title_entry,drive.title_text);
    drive.title_entry=drive.title_text=0;
}
unsigned rage_target(const DriveTuning& t,unsigned medal) {return unsigned(std::max(medal==0?t.rage_bronze:medal==1?t.rage_silver:t.rage_gold,1.f));}
void push_body(Memory& memory,std::uint32_t body,Vector way,float spin,Vector axis) {
    const float mass=real(memory,body+0x130);if(!(mass>0) || !finite(way)) return;
    store(memory,body+0x80,load(memory,body+0x80)+way*mass);
    if(spin!=0) turn_body(memory,body,axis,spin);
}
}
bool ParadiseDrive::raging(const Memory& memory) const {return chosen==1 && memory.load<std::uint32_t>(0x34AB58)==1 && !demo(memory);}
bool ParadiseDrive::breaking(const Memory& memory) const {return chosen==2 && memory.load<std::uint32_t>(0x34AB58)==7 && !demo(memory);}
void ParadiseDrive::start() { // A game begins: nothing of the last one is left.
    chosen=storage=title_entry=title_text=0;menu={};event={};finish_race=false;
    blasts.clear();exploding.clear();caught.clear();exploded.clear();bursts.clear();later.clear();shout={};tape={};
}
// 43836: the first column of the main menu is complete.
void title_menu_build(Cpu& cpu,Memory& memory,std::uint32_t object) {
    auto& drive=*cpu.drive;drive.menu={};if(!drive.storage || !object) return;
    own_results_name(drive,memory);
    const auto column=memory.load<std::uint32_t>(object+8);if(!column) return;
    const auto count=memory.load<std::uint32_t>(column),items=memory.load<std::uint32_t>(column+4);
    // 2 and 3 lock rows of this menu; the ordinary game has -1 here.
    const auto locks=memory.load<std::uint32_t>(0x2FBB48);
    if(!count || count>7 || !items || locks==2 || locks==3) return;
    letters(memory,drive.storage+name_rage,"Road Rage",0x20);letters(memory,drive.storage+name_breaker,"Crashbreaker",0x20);
    letters(memory,drive.storage+dots_text,"...",8);
    drive.menu.column=column;
    for(std::uint32_t i=0;i<count;++i) {
        const auto item=menu_item(memory,items+i*16);drive.menu.all.push_back(item);
        if(item.mode==1) drive.menu.all.push_back({drive.storage+name_rage,item.flags,rage_mark,1});
        if(item.mode==7) drive.menu.all.push_back({drive.storage+name_breaker,item.flags,breaker_mark,7});
    }
    if(drive.menu.all.size()==count) {drive.menu={};return;}
    show_menu(drive,memory);
}
// 43E0F: the title has looked for the mode it was left on. It cannot tell ours from
// the ones they borrow, nor see past the seventh row.
void title_menu_recall(Cpu& cpu,Memory& memory,std::uint32_t object) {
    auto& drive=*cpu.drive;auto& menu=drive.menu;
    if(!menu.column || memory.load<std::uint32_t>(object+8)!=menu.column) return;
    const auto mode=memory.load<std::uint32_t>(0x4CCABC),kind=memory.load<std::uint32_t>(0x4CCB24);
    const auto mark=drive.chosen==1?rage_mark:drive.chosen==2?breaker_mark:0U;
    for(std::size_t i=0;i<menu.all.size();++i) {
        const auto& item=menu.all[i];const bool ours=item.type==rage_mark || item.type==breaker_mark;
        if(item.mode!=mode || (ours?item.type!=mark:mark!=0) || (mode==2 && item.type!=kind)) continue;
        menu.first=i<7?0U:unsigned(i-6);show_menu(drive,memory);
        memory.store<std::uint32_t>(menu.column+8,std::uint32_t(i-menu.first));
        memory.store<std::uint32_t>(object+0xC,0);memory.store<std::uint32_t>(object+0x24C,0);return;
    }
}
// 44237 and 44295: up on the first row, down on the last. True: the list has moved on
// under the cursor, which stays where it is.
bool title_menu_scroll(Cpu& cpu,Memory& memory,std::uint32_t column,bool down) {
    auto& drive=*cpu.drive;auto& menu=drive.menu;
    if(!menu.column || column!=menu.column || menu.all.size()<=7) return false;
    const auto at=memory.load<std::uint32_t>(column+8);
    if(down?at!=6 || menu.first+7>=menu.all.size():at!=0 || !menu.first) return false;
    keep_menu(drive,memory);if(down) ++menu.first;else --menu.first;
    show_menu(drive,memory);return true;
}
// 4455B: a row has been picked.
void title_menu_pick(Cpu& cpu,Memory& memory,std::uint32_t item) {
    const auto type=memory.load<std::uint32_t>(item+8);auto& drive=*cpu.drive;
    drive.chosen=type==rage_mark?1:type==breaker_mark?2:0;drive.event={};own_results_name(drive,memory);
}
// 8BB08: a racer passes the line. True: there are more laps to come.
bool title_race_goes_on(Cpu& cpu,Memory& memory) {return cpu.drive->raging(memory) || (cpu.drive->tape.endless && cpu.drive->replaying(memory));}
// Our two modes leave the title's records, medals and unlocks alone.
bool title_no_record(Cpu& cpu,Memory& memory,std::uint32_t site,std::uint32_t object) {
    if(!cpu.drive || !cpu.drive->special(memory)) return false;
    if(site==0x12650) {
        // Crashbreaker shows the medal its score is worth by the title's own three targets
        // for this junction (2FC690), but does not write it among the saved ones.
        std::uint32_t medal=0;const auto stack=cpu.registers[esp],zone=memory.load<std::uint32_t>(stack+4);const float score=real(memory,stack+8);
        if(cpu.drive->breaking(memory) && zone<30 && std::isfinite(score)) for(std::uint32_t i=0;i<3;++i) if(score>=real(memory,0x2FC690+zone*12+i*4)) medal=i+1;
        for(const auto offset:{0x7CU,0x84U,0x88U}) memory.store<std::uint32_t>(object+offset,0); // Nothing unlocked.
        memory.store<std::uint32_t>(object+0x78,medal);cpu.registers[eax]=medal;
    }
    return true;
}
void ParadiseDrive::count_takedown(Memory& memory) {
    ++event.takedowns;
    constexpr const char* reached[]={"Bronze Target Reached!","Silver Target Reached!","Gold Target Reached!"};
    while(event.medal<3 && event.takedowns>=rage_target(tuning,event.medal)) later.push_back({reached[event.medal++],0});
    (void)memory;
}
// Hardly moving, with nothing underneath.
static bool slowest(const Memory& memory,std::uint32_t body) {
    if(!(length(load(memory,body+0x60))<.7f)) return false;
    const auto at=load(memory,memory.load<std::uint32_t>(body+0x10)+0x30);
    return finite(at) && open_way(memory,body,at+Vector{0,.2f,0},at-Vector{0,1.6f,0})>=1;
}
// Once per game step, before the cameras, crashed or not.
void ParadiseDrive::mode_step(Memory& memory,std::uint32_t racer) {
    const bool rage=raging(memory),breaker=breaking(memory);
    takedowns=wanted_takedowns || rage;takedown_camera=wanted_takedown_camera && takedowns;
    if(human(memory,racer)!=0) return;
    // Another race: a chain of the last one is over.
    if(const float now=real(memory,racer+0x14);std::isfinite(now)) {
        if(now<race_clock-.05f) {auto& p=player(*this,0,racer);p.chain=0;p.prey=0;p.since_takedown=1000;}
        race_clock=now;
    }
    if(!rage && !breaker) {
        if(event.racer) {event={};blasts.clear();exploding.clear();caught.clear();exploded.clear();later.clear();}
        return;
    }
    const auto& t=tuning;const float dt=real(memory,0x598188),elapsed=real(memory,racer+0x14);
    const auto body=memory.load<std::uint32_t>(racer+8);
    if(!(dt>0) || dt>.1f || !body || !memory.load<std::uint32_t>(body+0x10) || !std::isfinite(elapsed)) return;
    if(event.racer!=racer || elapsed<event.elapsed-.05f) {
        event={};event.racer=racer;blasts.clear();exploding.clear();caught.clear();exploded.clear();later.clear();finish_race=false;
        own_results_name(*this,memory);
    }
    event.elapsed=elapsed;
    if(finished(memory,racer) || memory.load<std::uint32_t>(racer+0x3C)) {event.over=true;return;}
    const bool racing=memory.load<std::uint32_t>(0x2FFDAC)!=0,crashed=memory.load<std::uint32_t>(racer+0xCD0)!=0;
    auto& p=player(*this,0,racer);
    if(racing && !event.begun) {event.begun=true;say(*this,p,rage?"Road Rage!":"Crashbreaker!");if(rage) later.push_back({std::to_string(rage_target(t,0))+" Takedowns For Bronze!",0});}
    // Crashbreaker. The gear buttons do nothing in a crash. It burns the boost you have left,
    // and every car you wreck brings more.
    if(!crashed) {event.crash_time=event.flight=event.burning=0;event.used=event.paid=0;event.held=true;event.ready=event.told=false;blasts.clear();exploded.clear();}
    else {
        event.crash_time+=slow_motion(memory)?dt*4:dt;event.wrecks=std::min(memory.load<std::uint32_t>(racer+0xC+0x3F0),32U);
        float bar=real(memory,racer+0x608);
        if(event.wrecks>event.paid && std::isfinite(bar)) {
            bar=std::clamp(bar+float(event.wrecks-event.paid)*t.breaker_fill,0.f,100.f);real_to(memory,racer+0x608,bar);
        }
        event.paid=event.wrecks;event.boost=std::isfinite(bar)?bar:0;
        event.ready=event.crash_time>.3f && !event.totalled && !(rage && event.used) && event.boost>=std::max(t.breaker_boost,1.f);
        if(event.ready && !event.told) {event.told=true;if(breaker) say(*this,p,"Crashbreaker Ready!");}
        std::uint32_t set=0;const auto data=pad_data(memory,body,set);
        const bool held=data && (real(memory,data+0x88)>.5f || real(memory,data+0x90)>.5f);
        if(held && !event.held && event.ready) {
            const float share=std::clamp(bar/100,0.f,1.f);
            blasts.push_back({load(memory,memory.load<std::uint32_t>(body+0x10)+0x30),std::max(t.blast_radius,1.f)*(.5f+.5f*share),.5f+.5f*share,0,0,body});
            say(*this,p,"Crashbreaker!");event.told=false;p.chain=0;
            cue(Sample::deep_impact,.8f,.5f);cue(Sample::tearing,.3f,.7f,.08f);cue(Sample::deep_impact,.5f,.35f,.16f); // A bang and its echo.
            event.flight=std::max(t.breaker_steer,0.f);event.burning=4;event.flame=0;
            // Revenge: all of the boost goes into it.
            real_to(memory,racer+0x608,0);p.spare=0;event.boost=0;++event.used;
            if(rage) { // Once a crash: a rival caught in it fills the bar again.
                real_to(memory,racer+0xCD4,std::max(real(memory,racer+0xCD4),4.f));
            } else {
                // The title ends a crash ten seconds in (300540+F4 is when it began). A blast buys six more.
                real_to(memory,crash_session+0xF4,std::max(real(memory,crash_session+0xF4),elapsed-4));
                real_to(memory,racer+0xCD4,std::max(real(memory,racer+0xCD4),7.f));
            }
        }
        event.held=held;
        // At the top of its flight it is slow enough for the title to put it to sleep, up in the air.
        if(event.burning>0 && slowest(memory,body)) store(memory,body+0x60,Vector{0,-.7f,0});
        // The wreck burns as it flies.
        if((event.burning-=dt)>0 && (event.flame-=dt)<=0 && bursts.size()<20) {
            event.flame=.06f;bursts.push_back({load(memory,memory.load<std::uint32_t>(body+0x10)+0x30)+Vector{0,.3f,0},0,1.5f,true});
        }
    }
    // Blasts whose time has come: the traffic they catch is wrecked by the title's own routine.
    for(std::size_t i=0;i<blasts.size();) {
        auto& blast=blasts[i];
        if((blast.delay-=dt)>0) {++i;continue;}
        if(const auto matrix=blast.source?memory.load<std::uint32_t>(blast.source+0x10):0) if(const auto at=load(memory,matrix+0x30);finite(at)) blast.place=at;
        const float reach=blast.radius;
        const std::uint32_t manager=0x48A1C0,count=std::min(memory.load<std::uint32_t>(manager+0x2E188),320U);
        for(std::uint32_t n=0;n<count && caught.size()<12;++n) {
            if(!(memory.load<std::uint32_t>(manager+0x28EA0+n/32*4)>>(n%32)&1)) continue;
            const auto traffic=manager+n*0x1F0;
            if(memory.load<std::uint32_t>(traffic+0x1A0) || memory.load<std::uint32_t>(traffic+0x190)>=0x15) continue;
            const auto gap=load(memory,traffic+0x30)-blast.place;
            if(finite(gap) && length(gap)<reach) caught.push_back({racer,traffic});
        }
        effect(3,racer,blast.place,100);
        for(unsigned n=0;n<4;++n) effect(0xB,racer,blast.place+Vector{random()*2,.5f+random()*.4f,random()*2},1,{random()*3,4,random()*3});
        if(bursts.size()<12) bursts.push_back({blast.place+Vector{0,.4f,0},0,reach*.45f});
        for(auto& view:views) if(view.racer==racer) view.impact=std::max(view.impact,3*blast.strength);
        exploding.push_back(blast);blasts.erase(blasts.begin()+std::ptrdiff_t(i));
    }
    if(!rage) return;

    // The event itself. The title's own time limit is kept out of the way.
    if(real(memory,racer+0x1C)>0) real_to(memory,racer+0x1C,elapsed+99);
    memory.store<std::uint32_t>(text_widget+0x1C,memory.load<std::uint32_t>(text_widget+0x1C)&~1U); // No "Final Lap".
    event.left=std::max(0.f,t.rage_seconds-elapsed);
    if(p.slammed<event.slam_seen && !crashed) event.damage+=t.rage_slam_damage*rage_hurt(t,memory,racer);
    event.slam_seen=p.slammed;event.damage=std::min(event.damage,100.f);
    constexpr const char* medals[]={""," - Bronze"," - Silver"," - Gold"};
    results_name(*this,memory,"Road Rage: "+std::to_string(event.takedowns)+(event.takedowns==1?" Takedown":" Takedowns")+medals[event.medal]);
    if(event.damage>=100 && crashed && !event.totalled) {event.totalled=event.over=true;event.over_time=0;say(*this,p,"Totalled!");}
    if(event.left<=0 && racing && !event.over) {event.over=true;event.over_time=0;say(*this,p,"Time Up!");}
    if(event.over) {
        event.over_time+=slow_motion(memory)?dt*4:dt;
        if(event.totalled && crashed && event.over_time<4) real_to(memory,racer+0xCD4,std::max(real(memory,racer+0xCD4),.5f));
        // A car still in its crash finishes once it is back on the road.
        if((!crashed && (!event.totalled || event.over_time>1)) || event.over_time>12) finish_race=true;
        return;
    }
    if(!crashed && racing && !hiding && !takedown.victim) { // Not over a wreck or a takedown's own text.
        if(!event.critical && event.damage>=t.rage_critical) {event.critical=true;say(*this,p,"Damage Critical!");}
        constexpr std::array<std::pair<float,const char*>,2> calls{{{60.f,"One Minute Left!"},{30.f,"30 Seconds Left!"}}};
        if(event.warned<calls.size() && event.left<=calls[event.warned].first) {
            if(event.left>calls[event.warned].first-5) say(*this,p,calls[event.warned].second);
            ++event.warned;
        }
    }
    if(event.damage>=90 && !crashed && (event.smoke-=dt)<0) {
        event.smoke=.12f;const auto matrix=memory.load<std::uint32_t>(body+0x10);
        effect(0xB,racer,load(memory,matrix+0x30)+load(memory,matrix+0x20)*1.6f+load(memory,matrix+0x10)*.4f,.8f,load(memory,body+0x60)*.6f+Vector{0,2,0});
    }
    if(!racing) return;
    for(std::uint32_t it=0x464220;it<0x470460;it+=0x3090) {
        const auto b=memory.load<std::uint32_t>(it+8);const auto m=b?memory.load<std::uint32_t>(b+0x10):0;
        if(memory.load<std::uint32_t>(it+4)==UINT32_MAX || !m) continue;
        // A wrecked rival is back in the fight sooner.
        if(memory.load<std::uint32_t>(it+0xCD0)) {if(real(memory,it+0xCD4)>t.rage_rival_seconds) real_to(memory,it+0xCD4,t.rage_rival_seconds);continue;}
        if(!crashed) p.rival(it).next_attack-=dt*std::max(t.rage_anger-1,0.f);
    }
    pack(memory,p,body);rage_note(memory,p,body);
}
namespace {
// Which way you are going along the road, and what is to the right of that.
struct Going {Vector here{},way{},right{};float pace=0;};
Going going(const Memory& memory,std::uint32_t body) {
    const auto matrix=memory.load<std::uint32_t>(body+0x10);const auto velocity=load(memory,body+0x60);
    Going out;out.here=load(memory,matrix+0x30);out.pace=length(velocity);
    out.way=unit_flat(out.pace>10?velocity:load(memory,matrix+0x20));out.right={out.way[2],0,-out.way[0]};return out;
}
// How far ahead along the road (+D30) once it is not simply beside you.
float along_road(const Memory& memory,std::uint32_t it,float straight,float far) {
    const float track=real(memory,it+0xD30);return far>60 && std::isfinite(track) && std::abs(track)>30?track:straight;
}
}
bool ParadiseDrive::rival_slides(const Memory& memory,std::uint32_t it) const {
    if(!raging(memory) || event.over || !event.racer) return false;
    for(const auto& p:players) if(p.racer==event.racer) for(const auto& rival:p.rivals) if(rival.racer==it) return rival.slide && rival.pack;
    return false;
}
// For checking a race afterwards: where the rivals were.
void ParadiseDrive::rage_note(const Memory& memory,Player& p,std::uint32_t body) {
    if(tuning.rage_log<=0 || tuning_path.empty()) return;
    const float now=real(memory,event.racer+0x14);if(!std::isfinite(now)) return;
    if(now<noted_at) {noted=noted_near=0;noted_at=0;}
    if(now<noted_at+1 && noted) return;
    static unsigned lines=0;if(++lines>7200) return; // Two hours.
    std::ofstream out(tuning_path.parent_path()/"road-rage-log.txt",lines==1?std::ios::trunc:std::ios::app);if(!out) return;
    if(!noted) out<<"\nRoad Rage. Seconds, your speed, then for each rival: metres along the road from you (- is behind), its speed, and D driving, S brought back, F far off, X wrecked.\n";
    const auto you=going(memory,body);unsigned close=0;out<<std::format("{:6.1f}  {:3.0f} mph{} ",now,you.pace/mph,memory.load<std::uint32_t>(event.racer+0xCD0)?" (crashed)":"");
    for(std::uint32_t it=0x464220;it<0x470460;it+=0x3090) {
        const auto b=memory.load<std::uint32_t>(it+8);const auto m=b?memory.load<std::uint32_t>(b+0x10):0;
        if(memory.load<std::uint32_t>(it+4)==UINT32_MAX || !m) continue;
        const auto gap=load(memory,m+0x30)-you.here;const float far=length(gap),along=along_road(memory,it,dot(gap,you.way),far);const auto& rival=p.rival(it);
        const bool wreck=memory.load<std::uint32_t>(it+0xCD0)!=0;if(!wreck && std::abs(along)<60) ++close;
        out<<std::format(" | {:+5.0f} m {:3.0f} mph {}",along,length(load(memory,b+0x60))/mph,wreck?'X':rival.slide?'S':rival.on_rails?'F':'D');
    }
    ++noted;if(close>=2) ++noted_near;noted_at=now;
    out<<std::format(" | two or more within 60 m: {}% of the race so far\n",noted_near*100/noted);
}
// Paradise's Road Rage: the nearest two rivals come beside you and attack, the rest keep
// a little way ahead, so that wherever you look there is somebody to take down.
void ParadiseDrive::pack(Memory& memory,Player& p,std::uint32_t body) {
    const auto you=going(memory,body);const auto& t=tuning;
    struct Near {Rival* rival;float along,aside,wants;};std::vector<Near> near;
    for(std::uint32_t it=0x464220;it<0x470460;it+=0x3090) {
        const auto b=memory.load<std::uint32_t>(it+8);const auto m=b?memory.load<std::uint32_t>(b+0x10):0;
        if(memory.load<std::uint32_t>(it+4)==UINT32_MAX || !m) continue;
        auto& rival=p.rival(it);const auto gap=load(memory,m+0x30)-you.here;
        const bool in=!memory.load<std::uint32_t>(it+0xCD0) && !finished(memory,it) && finite(gap) && finite(you.way);
        if(!in) {rival.pack=rival.leads=rival.slide=false;rival.lane=rival.late=0;continue;}
        // The one beside you already, and one with a score to settle, go first.
        near.push_back({&rival,dot(gap,you.way),dot(gap,you.right),length(gap)-(rival.leads?8.f:0.f)-(rival.grudge>0?10.f:0.f)});
    }
    std::ranges::sort(near,{},&Near::wants);
    const auto room=[&](float hand) { // Between you and a car's width beyond its place.
        const auto from=you.here+Vector{0,.6f,0};return open_way(memory,body,from,from+you.right*(hand*(t.rage_beside+1.8f)))>=1;
    };
    const float dt=real(memory,0x598188);const bool crashed=memory.load<std::uint32_t>(event.racer+0xCD0)!=0;
    if(!crashed && finite(you.here) && you.pace>5 && (crumbs.empty() || length(you.here-crumbs.back().at)>6)) {
        crumbs.push_back({you.here,you.pace});if(crumbs.size()>120) crumbs.pop_front();
    }
    // The view looks back, or at a wreck somewhere: a rival brought back could be seen.
    const bool seen=views[0].back || views[0].in_takedown;
    for(auto& [rival,along,aside,wants]:near) {
        rival->proven=0;float nearest=25;const auto m=memory.load<std::uint32_t>(memory.load<std::uint32_t>(rival->racer+8)+0x10);const auto at=load(memory,m+0x30);
        for(const auto& crumb:crumbs) if(const float away=length(crumb.at-at);away<nearest) {nearest=away;rival->proven=crumb.pace;}
        const float behind=-along_road(memory,rival->racer,along,length(at-you.here));
        const bool far=t.rage_far>0 && t.rage_stick>0 && behind>std::max(t.rage_far,40.f) && !seen && (!crashed || behind>150);
        rival->late=far?rival->late+dt:0;
        if(rival->late>.5f) rival->slide=true;
        if(behind<35 || (seen && behind<150) || t.rage_far<=0) rival->slide=false;
    }
    const bool right=room(1),left=room(-1);unsigned leads=0;std::array<bool,2> taken{};
    for(auto& [rival,along,aside,wants]:near) {
        const bool lead=float(leads)<t.rage_attackers;rival->pack=true;rival->leads=lead;if(lead) ++leads;
        // Its side of you. It changes sides only while it is not beside you.
        const auto free=[&](float hand) {return (hand>0?right:left) && !taken[hand>0];};
        if(rival->lane==0 || (std::abs(aside)>1.5f && std::abs(along)<8)) rival->lane=aside<0?-1.f:1.f;
        if(lead && !free(rival->lane) && free(-rival->lane) && std::abs(along)>7) rival->lane=-rival->lane;
        rival->roomy=rival->lane>0?right:left;
        const bool beside=lead && free(rival->lane),clear=std::abs(aside)>2.4f;
        if(beside) taken[rival->lane>0]=true;
        rival->place=lead?(beside?1.5f:9.f):std::max(t.rage_wait_ahead,9.f);
        // Not through you: from behind it first moves out, from ahead it first moves over.
        if(along<-4 && !clear) rival->place=-9;
        else if(along>6 && !clear) rival->place=std::max(rival->place,8.f);
    }
}
// Paradise: 60 mph faster than you when it is behind, 60 slower when it is ahead, and
// in between as fast as you, always speeding up or slowing down at 20 m/s2 at most.
void ParadiseDrive::rival_pace(Memory& memory,std::uint32_t it,bool rails) {
    const auto me=memory.load<std::uint32_t>(0x2FE370),b=memory.load<std::uint32_t>(it+8);
    if(!me || !b || it==me || human(memory,it)>=0 || human(memory,me)!=0) return;
    auto& p=player(*this,0,me);auto& rival=p.rival(it);const auto& t=tuning;
    // Its own top speed is lifted only while it is slid along, and put back at once after.
    if(rival.top>0 && !rails) {if(real(memory,b+0xDA4)==rival.raised) real_to(memory,b+0xDA4,rival.top);rival.top=0;}
    if(!rails) rival.on_rails=false;
    const auto body=memory.load<std::uint32_t>(me+8);const auto m=memory.load<std::uint32_t>(b+0x10);const float dt=real(memory,0x598188);
    if(!raging(memory) || event.racer!=me || event.over || !rival.pack || t.rage_stick<=0 || !body || !m || !memory.load<std::uint32_t>(body+0x10) ||
       !(dt>0) || dt>.1f || !memory.load<std::uint32_t>(0x2FFDAC) || memory.load<std::uint32_t>(it+0xCD0) || finished(memory,it)) return;
    const auto you=going(memory,body);const auto now=load(memory,b+0x60),nose=load(memory,m+0x20),its_side=load(memory,m),gap=load(memory,m+0x30)-you.here;
    if(!finite(gap) || !finite(now) || !finite(you.way) || !std::isfinite(you.pace)) return;
    const bool crashed=memory.load<std::uint32_t>(me+0xCD0)!=0;const float pace=crashed?0:you.pace;
    // Near you by where the cars are; further off along the track (+D30, ahead is positive).
    const float far=length(gap),along=along_road(memory,it,dot(gap,you.way),far);
    const float missing=rival.place-along,size=std::abs(missing),most=std::max(t.rage_close_mph,0.f)*mph;
    float closing=std::min({most,1.3f*size,std::sqrt(24*size)});
    if(rails && missing>150) closing=std::clamp(size-120,most,std::max(t.rage_back_mph*mph,most));
    if(rails && rival.slide) closing=std::clamp((-along-30)*2.5f,most*.9f,std::max(t.rage_back_mph*mph,most)); // Out of your sight: back at once.
    // OURS: Paradise lets those ahead drive off while you are slow or crashed; here they wait.
    float want=std::max(pace+std::copysign(closing,missing),missing>20?60*mph:14.f);
    if(rails) {
        const float speed=real(memory,b+0x134);if(!std::isfinite(speed)) return;
        if(!rival.on_rails) {rival.on_rails=true;rival.rail=speed;}
        const float step=rival.slide?1000:t.rage_stick*(missing>150?2:1)*dt;
        rival.rail=std::clamp(want,rival.rail-step,rival.rail+step);
        real_to(memory,b+0x134,rival.rail);real_to(memory,it+0x2FF8,rival.rail);
        const float top=rival.top>0?rival.top:real(memory,b+0xDA4),needs=rival.rail/mph+2;
        if(std::isfinite(top) && top>20) {
            if(needs>top) {rival.top=top;rival.raised=needs;real_to(memory,b+0xDA4,needs);}
            else if(rival.top>0) {real_to(memory,b+0xDA4,rival.top);rival.top=0;}
        }
        return;
    }
    if(rival.weak>0 || rival.spin>0 || rival.hold>0) return; // Out of control: that is your doing.
    // Paradise stops at 190 mph; at your own top speed that would leave them behind for good (OURS).
    want=std::min(want,std::max(190*mph,pace+most*.5f));
    // What the title thinks this bend can be taken at, and traffic in its way, still count.
    const float bend=real(memory,it+0x1FFC),block=real(memory,it+0x2124);
    if(std::isfinite(bend) && bend>8) {
        // It may go as fast as you did in the same place: you have shown that it can be done.
        want=std::min(want,std::max({bend*1.1f,std::min(missing>20?pace+20*mph:pace,bend*1.35f),rival.proven*1.08f}));
        if(std::isfinite(block) && block>=0 && block<bend*.9f) want=std::min(want,std::max(block*1.3f,8.f));
    }
    real_to(memory,it+0x2FF8,want);
    const bool air=memory.load<std::uint32_t>(b+0xBD4)!=0;const float speed=dot(now,nose),w=.75f*std::clamp((30-std::abs(along))/15,0.f,1.f);
    if(!air && speed>6 && speed>length(now)*.8f) push_body(memory,b,unit_flat(nose)*std::clamp(want-speed,-t.rage_stick*dt,t.rage_stick*dt),0,{0,1,0});
    // OURS: at a speed its own driver would not dare, some help to hold the road.
    if(!air && speed>bend && bend>8 && rival.attack<=0) push_body(memory,b,its_side*std::clamp(-dot(now,its_side),-6*dt,6*dt),0,{0,1,0});
    // Beside you: it steers for its place there, or at you when it attacks.
    if(w<=0 || far>40 || dot(nose,you.way)<.8f || pace<12 || memory.load<std::uint32_t>(it+0x20D4)) return;
    const float aside=dot(gap,you.right),missing_side=rival.lane*(rival.last_slam<1.5f?6.f:t.rage_beside)-aside;
    const bool outwards=missing_side*rival.lane>0;
    float over=std::clamp(missing_side*.9f,-4.f,4.f);
    if(rival.attack>0) over=aside>0?-3.4f:3.4f;
    else if(outwards && !rival.roomy) over=0;
    const auto aim=unit_flat(you.way*std::max(pace,15.f)+you.right*over);
    const float angle=std::atan2(dot(aim,its_side),dot(aim,nose))/degrees,own=real(memory,it+0x2FE8);
    if(std::isfinite(angle) && std::isfinite(own)) real_to(memory,it+0x2FE8,std::lerp(own,angle,w));
    if(!air && rival.attack<=0) push_body(memory,b,you.right*(std::clamp(over-dot(now,you.right),-3*dt,3*dt)*w),0,{0,1,0});
}
bool title_rival_slides(const Cpu& cpu,const Memory& memory,std::uint32_t racer) {return cpu.drive->rival_slides(memory,racer);}
void title_rival_pace(Cpu& cpu,Memory& memory,std::uint32_t racer,bool rails) {
    HostFloatingScope floating(cpu.floating);cpu.drive->rival_pace(memory,racer,rails);
}
// The traffic caught is a wreck by now: throw everything near each blast, and light
// the next ones. Big vehicles always go up (OURS); so do the four nearest others, as in Burnout 3.
void ParadiseDrive::blow(Memory& memory) {
    auto now=std::move(exploding);exploding.clear();
    const auto racer=memory.load<std::uint32_t>(0x2FE370);if(now.empty() || human(memory,racer)!=0) return;
    auto& p=player(*this,0,racer);const auto own=memory.load<std::uint32_t>(racer+8);if(!own) return;
    for(const auto& blast:now) {
        const auto share=[&](float away) {return std::clamp(2*(1-away/blast.radius),0.f,1.f);};
        const auto thrown=[&](std::uint32_t body) {
            const auto matrix=memory.load<std::uint32_t>(body+0x10);if(!matrix) return 1e9f;
            const auto gap=load(memory,matrix+0x30)-blast.place;const float away=length(gap),mass=real(memory,body+0x130);
            if(!finite(gap) || away>=blast.radius || !(mass>0)) return 1e9f;
            const auto out=away>.5f?unit_flat(gap):Vector{random(),0,random()};
            const float power=tuning.blast_push*blast.strength*share(away)*std::clamp(1500/mass,.12f,1.4f);
            launch(memory,body,out*(power*.8f)+Vector{0,power*.65f,0},power*.25f,unit(Vector{out[2],.3f*random(),-out[0]}));
            return away;
        };
        if(blast.source==own) {
            // Your own car goes up, and where the stick points.
            std::uint32_t set=0;const auto data=pad_data(memory,own,set);const auto matrix=memory.load<std::uint32_t>(own+0x10);
            const auto forward=stick_ahead(memory,views[0],matrix);const auto right=cross(forward,Vector{0,1,0});
            float x=data?real(memory,data+0xB4):0,y=data?real(memory,data+0xB8):0;
            if(!std::isfinite(x) || !std::isfinite(y)) x=y=0;
            launch(memory,own,(right*std::clamp(x,-1.f,1.f)+forward*std::clamp(y,-1.f,1.f))*(tuning.blast_push*.5f)+Vector{0,tuning.breaker_lift*blast.strength,0},2.5f,forward);
        }
        struct Near {std::uint32_t body=0;float away=0;bool big=false;};std::vector<Near> near;
        const auto count=std::min(memory.load<std::uint32_t>(0x2FE370+0x128),32U);
        for(std::uint32_t i=0;i<count;++i) {
            const auto body=memory.load<std::uint32_t>(0x2FE370+0xA8+i*4);
            if(!body || body==own || body==blast.source || !memory.load<std::uint32_t>(body+0xE00)) continue;
            const float away=thrown(body);
            // 224 is 1 or 2 for traffic; props are other numbers.
            const auto kind=memory.load<std::uint32_t>(body+0x224);
            if(away<blast.radius*.5f && (kind==1 || kind==2) && std::ranges::find(exploded,body)==exploded.end()) near.push_back({body,away,real(memory,body+0x130)>3500});
        }
        std::ranges::sort(near,{},&Near::away);unsigned small=0;
        if(blast.generation<2) for(const auto& next:near) {
            if(!next.big && small++>=4) continue;
            if(exploded.size()>=10) break;
            exploded.push_back(next.body);
            blasts.push_back({{},blast.radius*.7f,blast.strength*.75f,.275f+random()*.125f,blast.generation+1,next.body});
        }
        // Rivals close enough are taken down with you: the payback.
        for(std::uint32_t it=0x464220;it<0x470460;it+=0x3090) {
            const auto b=memory.load<std::uint32_t>(it+8);const auto m=b?memory.load<std::uint32_t>(b+0x10):0;
            if(memory.load<std::uint32_t>(it+4)==UINT32_MAX || !m) continue;
            const bool wrecked=memory.load<std::uint32_t>(it+0xCD0)!=0;
            const float away=length(load(memory,m+0x30)-blast.place);
            if(!(away<blast.radius) || (!wrecked && real(memory,b+0xE58)>0)) continue;
            thrown(b);
            if(wrecked || !takedowns || std::ranges::find(wrecks,it)!=wrecks.end()) continue;
            auto& rival=p.rival(it);rival.clear=-1;rival.revenge=false;
            wreck(*this,rival,"Crashbreaker Takedown!");award(*this,p,memory,rival);
            rival.slam=1000;takedown={}; // The camera stays with your own wreck.
        }
    }
}
// Paradise: a car that is finished is circled, ever slower, from ever higher.
const ParadiseDrive::Shot* ParadiseDrive::totalled_view(Memory& memory,std::uint32_t racer,View& view,std::uint32_t body,float dt,bool had) {
    auto& shot=view.shot;const auto at=centre(memory,racer);if(!finite(at)) return nullptr;
    const float seconds=slow_motion(memory)?dt*4:dt;
    if(event.over_time<=seconds*1.5f || !event.circling) {
        const auto ahead=load(memory,memory.load<std::uint32_t>(body+0x10)+0x20);
        event.circling=true;event.angle=std::atan2(ahead[0],ahead[2])+pi;event.pace=60;event.high=1;shot.cut=true;
    }
    event.pace=std::max(event.pace-5*seconds,20.f);event.angle+=event.pace*degrees*seconds;event.high+=.5f*seconds;
    shot.eye=at+Vector{std::sin(event.angle)*6.8f,event.high,std::cos(event.angle)*6.8f};
    keep_clear(*this,view,memory,body,at+Vector{0,.4f,0},shot.eye,dt);
    shot.ahead=unit(at-shot.eye);shot.up=unit(Vector{0,1,0}-shot.ahead*shot.ahead[1]);shot.width=half_tangent(75);
    shot.cut|=!had;shot.valid=finite(shot.eye) && finite(shot.ahead) && finite(shot.up);view.crashed=true;
    return shot.valid?&shot:nullptr;
}
// Whether there is something to say about takedowns: one person, in a race, driving.
bool ParadiseDrive::talking(const Memory& memory) const {
    const auto me=memory.load<std::uint32_t>(0x2FE370),second=memory.load<std::uint32_t>(0x2FE374);const auto& p=players[0];
    if(!takedowns || !me || p.racer!=me || human(memory,me)!=0 || demo(memory) || (second && human(memory,second)>=0) || hiding || takedown.victim) return false;
    if(!memory.load<std::uint32_t>(0x2FFDAC) || memory.load<std::uint32_t>(me+0xCD0) || finished(memory,me)) return false;
    if(const auto kind=memory.load<std::uint32_t>(0x34AB58);kind==7 || kind==0xE) return false; // No rivals at a Crash junction.
    return p.prey>0 || (tuning.chain_show>0 && p.chain && p.since_takedown<tuning.chain_window);
}
// What the race display says in these modes, on its own 640 by 480 grid.
std::vector<ParadiseDrive::Line> ParadiseDrive::lines(const Memory& memory) const {
    std::vector<Line> out;
    // In every race: a rival ready to finish, and the time left for the next of a chain.
    if(talking(memory)) {
        const auto& p=players[0];const Vector gold{255,210,40},hot{255,110,40};
        constexpr const char* next[]={"Double Takedown","Triple Takedown","Quadruple Takedown","Quintuple Takedown"};
        const float left=tuning.chain_window-p.since_takedown;
        if(tuning.chain_show>0 && p.chain && left>0) out.push_back({std::string(p.chain<=4?next[p.chain-1]:"Takedown Spree")+": "+std::to_string(unsigned(std::ceil(left))),320,372,20,0,left<3?hot:gold});
        if(p.prey>0) out.push_back({"Finish it!",320,396,24,0,hot});
    }
    if(!special(memory) || !event.racer || event.racer!=memory.load<std::uint32_t>(0x2FE370) || finished(memory,event.racer)) return out;
    const Vector white{255,255,255},yellow{255,210,40},red{255,60,30};
    const bool crashed=memory.load<std::uint32_t>(event.racer+0xCD0)!=0;
    if(raging(memory)) {
        const unsigned whole=unsigned(std::ceil(event.left)),left=whole%60;
        out.push_back({std::to_string(whole/60)+(left<10?":0":":")+std::to_string(left),320,34,34,0,whole<=10?red:white});
        out.push_back({"Takedowns",40,36,16,-1,white});out.push_back({std::to_string(event.takedowns),40,52,38,-1,yellow});
        constexpr const char* names[]={"Bronze ","Silver ","Gold "};
        out.push_back({event.medal<3?names[event.medal]+std::to_string(rage_target(tuning,event.medal)):std::string("Gold!"),40,91,16,-1,white});
        const auto hurt=unsigned(event.damage+.5f);
        out.push_back({"Damage",600,36,16,1,white});out.push_back({std::to_string(hurt)+"%",600,52,30,1,hurt>=80?red:hurt>=50?yellow:white});
    }
    if(crashed && !event.totalled) {
        if(event.flight>0) out.push_back({"Steer your wreck!",320,388,26,0,yellow});
        else if(event.ready) out.push_back({"Crashbreaker "+std::to_string(unsigned(event.boost))+"%: press "+blast_keys,320,388,26,0,std::fmod(event.crash_time,.5f)<.3f?yellow:red});
        else if(!event.over && event.crash_time>.3f && !(raging(memory) && event.used)) out.push_back({"Boost "+std::to_string(unsigned(event.boost))+"%: hit traffic to fill it",320,392,20,0,white});
        if(!event.over && event.crash_time<6) out.push_back({"Steer: "+steer_keys,320,416,16,0,white});
    }
    return out;
}
// What a blast throws out besides its fire, which is in flame_art.h: embers, and a ring along the road.
constexpr Vector blast_hot{1,.9f,.6f},blast_fire{1,.45f,.08f},blast_ember{.6f,.08f,.02f};
void ParadiseDrive::burst_triangles(const Lens& lens,std::vector<std::array<float,8>>& out) const {
    if(!(lens.far_plane>lens.near_plane) || !(lens.near_plane>0) || !(lens.wide>0) || !(lens.tall>0)) return;
    const float scale=lens.far_plane/(lens.far_plane-lens.near_plane);
    const auto corner=[&](Vector at,Vector tint,float alpha) {
        const auto d=at-lens.eye;const float z=dot(d,lens.ahead);
        out.push_back({dot(d,lens.right)/lens.wide,dot(d,lens.up)/lens.tall,(z-lens.near_plane)*scale,z,tint[0],tint[1],tint[2],alpha});
    };
    constexpr auto hot=blast_hot,fire=blast_fire,ember=blast_ember;constexpr unsigned ring=40;
    for(const auto& burst:bursts) {
        const float life=burst.age/1.1f;if(life>=1 || burst.age<0) continue;
        if(burst.trail) continue;
        if(burst.size>8) {
            // Embers, thrown out and falling.
            for(unsigned i=0;i<60;++i) {
                const float seed=float(i)*5.3f+burst.place[2];
                const auto way=unit(Vector{noise(seed+7),.5f+std::abs(noise(seed+47)),noise(seed+87)})*(burst.size*(1.2f+1.4f*std::abs(noise(seed+127))));
                const auto spot=[&](float t) {return burst.place+way*t+Vector{0,-4.9f*t*t,0};};
                const auto head=spot(burst.age),tail=spot(std::max(burst.age-.05f,0.f));
                if(head[1]<burst.place[1]-1 || dot(head-lens.eye,lens.ahead)<lens.near_plane+.3f || dot(tail-lens.eye,lens.ahead)<lens.near_plane+.3f) continue;
                const float alpha=1-life;corner(tail,ember,0);corner(head+lens.right*.09f,hot,alpha);corner(head-lens.right*.09f,hot,alpha);
            }
            // Burnout 3 washes the picture orange for a moment. Once a blast, and gently.
            if(const float wash=.3f*(1-burst.age/.22f);wash>0) {
                const float z=lens.near_plane*1.5f;const auto middle=lens.eye+lens.ahead*z,x=lens.right*(lens.wide*z*1.1f),y=lens.up*(lens.tall*z*1.1f);
                corner(middle-x-y,fire,wash);corner(middle+x-y,fire,wash);corner(middle+x+y,fire,wash);
                corner(middle-x-y,fire,wash);corner(middle+x+y,fire,wash);corner(middle-x+y,fire,wash);
            }
        }
        const float spread=burst.age/.4f;if(spread>=1) continue;
        const float outer=burst.size*3.3f*spread,inner=outer*.8f,alpha=.4f*(1-spread);
        const auto spot=[&](unsigned n,float far) {const float a=float(n)*2*pi/ring;return burst.place+Vector{std::sin(a)*far,0,std::cos(a)*far};};
        for(unsigned n=0;n<ring;++n) {
            const std::array at{spot(n,inner),spot(n+1,inner),spot(n,outer),spot(n+1,outer)};
            if(std::ranges::any_of(at,[&](const Vector& v) {return dot(v-lens.eye,lens.ahead)<lens.near_plane+.3f;})) continue;
            corner(at[0],fire,0);corner(at[2],hot,alpha);corner(at[1],fire,0);corner(at[1],fire,0);corner(at[2],hot,alpha);corner(at[3],hot,alpha);
        }
    }
}
