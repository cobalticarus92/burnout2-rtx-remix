#include "remix.h"
#include "remix_cars.h"
#include <chrono>
#ifndef _WIN32
namespace b2 {
struct Remix::Impl {};
Remix::Remix(void*,const std::filesystem::path&) {throw std::runtime_error("RTX Remix is available only on Windows.");}
Remix::~Remix()=default;
bool Remix::draw(const RemixDraw&) {return false;}
bool Remix::prepare() {return false;}
void Remix::discard() {}
bool Remix::present(const Image*,bool) {return false;}
void Remix::image_rectangle(int,int,int,int) {}
void Remix::vsync(bool) {}
void Remix::options(const RemixOptions&) {}
void Remix::race(const RemixRace&) {}
void Remix::lights(std::vector<SceneLight>) {}
void Remix::fire(std::vector<flame::Card>) {}
void Remix::hide() {}
bool Remix::ready() const {return false;}
std::string Remix::status() const {return {};}
bool Remix::supported() {return false;}
}
#else
#include <windows.h>
#include "../third_party/remix/remix_c.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <numbers>
#include <unordered_map>
#include <unordered_set>

namespace b2 {
namespace {
// The game's world is right-handed, in metres. Remix receives the mirror image
// along X, which is left-handed like the view space the original rasterizes in.
constexpr double mirror_x=-1;

std::uint64_t mix(std::uint64_t hash,std::uint64_t value) {
    hash^=value*0x9E3779B97F4A7C15ULL;hash=std::rotl(hash,29)*0xBF58476D1CE4E5B9ULL;return hash^(hash>>32);
}
std::uint64_t hash_bytes(std::uint64_t seed,Bytes bytes) {
    // Four independent lanes keep whole-scene hashing well under a millisecond.
    std::array<std::uint64_t,4> lanes{seed^0x9E3779B97F4A7C15ULL,seed^0xC2B2AE3D27D4EB4FULL,seed^0x165667B19E3779F9ULL,seed^0x27D4EB2F165667C5ULL};
    const auto* data=bytes.data();auto size=bytes.size();
    for(;size>=32;size-=32,data+=32) {
        std::array<std::uint64_t,4> words;std::memcpy(words.data(),data,32);
        for(unsigned i=0;i<4;++i) lanes[i]=std::rotl(lanes[i]^(words[i]*0x9E3779B185EBCA87ULL),31)*0xC2B2AE3D27D4EB4FULL;
    }
    std::uint64_t result=mix(seed,bytes.size());
    for(const auto lane:lanes) result=mix(result,lane);
    while(size) {
        std::uint64_t word=0;const auto part=std::min<std::size_t>(size,8);std::memcpy(&word,data,part);
        result=mix(result,word);data+=part;size-=part;
    }
    return result;
}
std::uint64_t handle_hash(std::uint64_t value) {return value?value:1;}
template<class T> std::uint64_t handle_value(T handle) {return reinterpret_cast<std::uint64_t>(handle);}

using Vector=std::array<double,3>;
double dot(const Vector& a,const Vector& b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
Vector cross(const Vector& a,const Vector& b) {return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
double length(const Vector& a) {return std::sqrt(dot(a,a));}
Vector normalized(const Vector& a) {const auto n=length(a);return n>1e-20?Vector{a[0]/n,a[1]/n,a[2]/n}:Vector{0,1,0};}
// Affine row-major matrix applied to column vectors.
struct Matrix {
    std::array<std::array<double,4>,3> m{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};
    Vector point(const Vector& p) const {
        Vector r;for(unsigned i=0;i<3;++i) r[i]=m[i][0]*p[0]+m[i][1]*p[1]+m[i][2]*p[2]+m[i][3];return r;
    }
    Vector direction(const Vector& p) const {
        Vector r;for(unsigned i=0;i<3;++i) r[i]=m[i][0]*p[0]+m[i][1]*p[1]+m[i][2]*p[2];return r;
    }
    Vector row(unsigned i) const {return {m[i][0],m[i][1],m[i][2]};}
    Vector translation() const {return {m[0][3],m[1][3],m[2][3]};}
    bool finite() const {for(const auto& r:m) for(const auto v:r) if(!std::isfinite(v)) return false;return true;}
    double determinant() const {return dot(row(0),cross(row(1),row(2)));}
};
Matrix operator*(const Matrix& a,const Matrix& b) {
    Matrix r;
    for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j)
        r.m[i][j]=a.m[i][0]*b.m[0][j]+a.m[i][1]*b.m[1][j]+a.m[i][2]*b.m[2][j]+(j==3?a.m[i][3]:0);
    return r;
}
std::optional<Matrix> inverse(const Matrix& a) {
    const auto d=a.determinant();if(!std::isfinite(d) || std::abs(d)<1e-12) return {};
    const auto c0=cross(a.row(1),a.row(2)),c1=cross(a.row(2),a.row(0)),c2=cross(a.row(0),a.row(1));
    Matrix r;for(unsigned i=0;i<3;++i) r.m[i]={c0[i]/d,c1[i]/d,c2[i]/d,0};
    const auto t=r.direction(a.translation());for(unsigned i=0;i<3;++i) r.m[i][3]=-t[i];
    return r;
}
Matrix mirrored(Matrix a) {
    for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j) if((i==0)!=(j==0)) a.m[i][j]*=mirror_x;
    return a;
}
bool near_matrix(const Matrix& a,const Matrix& b,double rotation,double translation) {
    for(unsigned i=0;i<3;++i) {
        for(unsigned j=0;j<3;++j) if(std::abs(a.m[i][j]-b.m[i][j])>rotation) return false;
        if(std::abs(a.m[i][3]-b.m[i][3])>translation) return false;
    }
    return true;
}
Matrix rows(const VertexConstants& constants,unsigned first) {
    Matrix r;for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j) r.m[i][j]=constants[first+i][j];return r;
}

enum class Kind : std::uint8_t {unknown,screen,points,prelit,lit,car,car_morph,car_morph_local,road,reflective,water,fixed};
struct ProgramClass {
    Kind kind=Kind::unknown;
    bool uv=true,uv_scroll=false;
    int alpha_constant=-1; // Row whose w supplies alpha; -1 uses the vertex colour.
};
// The title's scene programs, identified by their first instruction and length.
ProgramClass classify(const VertexProgram& source) {
    const auto program=normalize_vertex_program(source);
    for(const auto& screen:screen_vertex_programs()) if(program==screen) return {Kind::screen};
    unsigned count=0;while(count<program.tokens.size() && !(program.tokens[count][3]&1)) ++count;
    ++count;
    const auto first=program.tokens[0][1];
    switch(first) {
    case 0x022D001A:return {Kind::points,false};
    case 0x00EC001B:
        if(count==7) return {Kind::prelit,false};
        if(count==9) return {Kind::prelit};
        if(count==10) return {Kind::prelit,true,((program.tokens[8][1]>>13)&0xFF)==189,100};
        return {};
    case 0x00ACA51A:return {Kind::lit,true,false,103};
    case 0x00EC401B:return {Kind::prelit,true,false,-2}; // Distance fade; opaque at ordinary range.
    case 0x00EC801B:return {Kind::car,true,false,108};
    case 0x0020181B:return {Kind::car_morph,true,false,108};
    case 0x006DE01A:return {Kind::car_morph_local,true,false,108};
    case 0x006CA01A:
        if(count==29) return {Kind::reflective,false,false,104};
        if(count==19) return {Kind::water,true,true,104};
        return {Kind::road};
    default:return {};
    }
}
bool is_car(Kind kind) {return kind==Kind::car || kind==Kind::car_morph || kind==Kind::car_morph_local;}
const char* kind_name(Kind kind) {
    constexpr const char* names[]={"unknown","screen","points","prelit","lit","car","car_morph","car_morph_local","road","reflective","water","fixed"};
    return names[unsigned(kind)];
}

float real(const std::byte* bytes) {float v;std::memcpy(&v,bytes,4);return v;}
unsigned format_bytes(std::uint32_t format) {
    if(format==0x16 || format==0x40) return 4;
    if(format==0x72) return 12;
    const auto size=(format>>4)&15,type=format&15;
    return type==2?size*4:type==4?size:size*2;
}
Float4 decode(const std::byte* bytes,std::uint32_t format) {
    Float4 r{0,0,0,1};
    if(format==0x40) {
        const auto* c=reinterpret_cast<const std::uint8_t*>(bytes);
        return {c[2]/255.f,c[1]/255.f,c[0]/255.f,c[3]/255.f};
    }
    if(format==0x16) {
        std::uint32_t v;std::memcpy(&v,bytes,4);
        r[0]=float(std::int32_t(v<<21)>>21)/1023;r[1]=float(std::int32_t(v<<10)>>21)/1023;r[2]=float(std::int32_t(v)>>22)/511;return r;
    }
    if(format==0x72) return {real(bytes),real(bytes+4),0,real(bytes+8)};
    const auto size=std::min((format>>4)&15U,4U),type=format&15;
    for(unsigned i=0;i<size;++i) {
        if(type==2) r[i]=real(bytes+i*4);
        else if(type==4) r[i]=std::to_integer<unsigned>(bytes[i])/255.f;
        else {std::int16_t v;std::memcpy(&v,bytes+i*2,2);r[i]=type==1?std::max(v/32767.f,-1.f):float(v);}
    }
    return r;
}
std::uint32_t pack_color(const Float4& c) {
    const auto byte=[](float v) {return std::uint32_t(std::lround(std::clamp(v,0.f,1.f)*255));};
    return byte(c[3])<<24|byte(c[0])<<16|byte(c[1])<<8|byte(c[2]);
}

// The hour each course is painted at, from its sky: the game lights every one
// of them from 30 to 60 degrees up, also at sunset and at night.
enum class Hour : std::uint8_t {track,day,golden,sunset,dusk,night};
struct Course {const char* id;Hour dry,weather;};
constexpr std::array courses{
    Course{"ctys",Hour::day,Hour::golden},Course{"ctyl",Hour::golden,Hour::day},
    Course{"apts",Hour::day,Hour::day},Course{"aptl",Hour::night,Hour::night},
    Course{"dsts",Hour::dusk,Hour::dusk},Course{"dstl",Hour::day,Hour::day},
    Course{"fwys",Hour::sunset,Hour::night},Course{"fwyl",Hour::day,Hour::day},
    Course{"csts",Hour::night,Hour::night},Course{"cstl",Hour::day,Hour::day},
    Course{"mnts",Hour::day,Hour::day},Course{"mntl",Hour::day,Hour::day},
    Course{"p2p1",Hour::day,Hour::day},Course{"p2p2",Hour::day,Hour::day},Course{"p2p3",Hour::golden,Hour::day}};

enum class Surface : std::uint8_t {world,glossy,wet,dull,foliage,road,water,reflective,damp,paint,traffic_paint,rim,trim,glass,additive,particle,sign};
enum class Alpha : std::uint8_t {opaque,cutout,blend,additive};
struct Texture {
    std::uint64_t hash=0;std::uint32_t width=0,height=0;
    std::uint64_t key=0;   // FNV-1a of the first level's bytes: names the texture's folder in a replacement set.
    bool alpha=false;      // Any texel below fully opaque.
    float soft=0;          // Share of texels with intermediate alpha.
    float transparent=0;   // Share of texels that are almost invisible.
    float mean=1;          // Average alpha.
    std::uint64_t coat=0,flakes=0,alloy=0,rough=0; // Maps of a car's finish: lacquer and metal of its paint, metal and roughness of its wheels.
    bool paint_known=false;std::array<float,3> paint_color{.5f,.5f,.5f}; // Linear colour of its flat areas, the bright ones above all.
    std::vector<std::uint8_t> alphas; // First level, row by row: the gloss of surfaces with a sun highlight.
    std::vector<std::uint8_t> light;  // First level, row by row: brightness, which shows a road's cracks and stains.
    std::uint64_t last_used=0;
};
struct Material {
    std::uint64_t hash=0,texture=0,last_used=0,gloss=0,light=0;
    Surface surface=Surface::world;std::uint32_t address=0;std::array<std::uint64_t,3> finish{};float paleness=0;std::uint32_t track=0xFFFFFFFF;
    bool hex=false; // A replacement tagged for hex tiling.
};
// A car's texture with the places of its lamps, found from where the game puts
// their light. The shape stays in memory until those places are marked.
struct Part {std::vector<std::array<float,5>> points;std::vector<std::uint32_t> triangles;};
struct Lens {
    std::uint32_t width=0,height=0;std::vector<std::uint8_t> colors; // Red, green, blue.
    std::array<std::vector<std::uint8_t>,4> places; // Head, tail, brake and reversing lamps.
    unsigned available=0,revision=0;bool red=false,pale=false; // What the car's paint looks like.
};
// A texture with painted lamps, which the game marks in its alpha.
struct Lit {
    std::uint32_t width=0,height=0;std::vector<std::uint8_t> colors;
    std::vector<std::uint8_t> mask;bool crisp=false,lamps=false;std::uint64_t picture=0;
};
// Where such lamps are on a mesh.
struct Fixture {
    Vector position{},normal{},color{};double area=0;
    std::array<double,6> spread{}; // Mean of the squared distances: xx, yy, zz, xy, xz, yz.
    Vector along{};double length=0,width=0; // The rectangle that covers it.
};
struct Mesh {
    std::uint64_t hash=0,material=0,last_used=0;
    Vector centre{};double radius=0;
    std::vector<std::array<float,3>> shell; // Triangle corners of a very large mesh, until it is tested as a sky.
    bool dome=false;Vector extent{};
    // Triangle corners of fixed scenery, to find the layers that lie on it.
    std::shared_ptr<const std::vector<std::array<float,3>>> faces;
    bool lies=false;unsigned tests=0;std::uint64_t next_test=0;
    std::shared_ptr<const std::vector<Fixture>> fixtures;
    bool lasting=false;std::uint32_t track=0xFFFFFFFF; // Scenery and whole cars come back on the next lap.
    std::uint64_t key=0; // Scenery: the asset key mods name it by (mesh_<key>), from its geometry and texture alone.
};
struct Slot {std::uint64_t content=0;unsigned changes=0;bool dynamic=false;Mesh* mesh=nullptr;std::uint64_t last_used=0;std::size_t vertices=0,indices=0;};
struct Blend {
    std::uint8_t opacity=255;bool uniform=false;
    std::uint32_t tint=0;bool tinted=false; // One colour and opacity for the whole object.
    bool test=false,blend=false,textured=false,modulate=false;
    std::uint8_t reference=0;std::uint32_t compare=7,source=1,destination=0;
};
struct Instance {
    Mesh* mesh=nullptr;std::uint64_t material=0; // Another material than the mesh's own, if any.
    Matrix object; // Rows X and Y still include the lens for vertex programs.
    Matrix world;
    Vector sun{};
    bool clip=false,has_world=false,has_sun=false,two_sided=false,depth_write=true,depth_test=true,opaque=true,sky=false,layer=false;
    bool still=false; // At rest since the last frame: a placement worth exporting.
    Kind kind=Kind::unknown;
    Blend blend;
    std::uint32_t categories=0,order=0,port=0;
    int part=-1;bool replaced=false; // Part of a car with a remastered body, and whether that one is drawn instead.
    std::shared_ptr<const std::vector<std::array<float,3>>> shape;std::uint64_t shape_id=0,sheet=0; // Its points with the damage done to them, and its texture.
};
struct Points {
    std::vector<Float4> positions,colors;float pixels=1;
    Matrix object;std::uint64_t material=0,slot=0;Blend blend;unsigned port=0;
};
// Billboards the game has already projected: smoke, sparks, dust and lamp glow.
struct Sprites {
    std::vector<Float4> positions,colors;std::vector<std::array<float,2>> texcoords;
    std::uint64_t material=0,slot=0;Blend blend;unsigned port=0;bool glow=false;
};
struct Retained {Instance instance;std::uint64_t last_seen=0;};
// Scenery a mod replaces, registered with the runtime once instead of drawn anew every frame.
struct Fixed {std::uint64_t handle=0,look=0,last_seen=0;Mesh* mesh=nullptr;remixapi_Transform place{};};

std::uint32_t vulkan_factor(std::uint32_t value) {
    if(value<=1) return value;
    switch(value) {case 0x300:return 2;case 0x301:return 3;case 0x302:return 6;case 0x303:return 7;
        case 0x304:return 8;case 0x305:return 9;case 0x306:return 4;case 0x307:return 5;default:return 1;}
}
LRESULT CALLBACK remix_window(HWND window,UINT message,WPARAM wide,LPARAM low) {
    switch(message) {
    case WM_NCHITTEST:return HTTRANSPARENT; // Input stays with the game's own window.
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:ValidateRect(window,nullptr);return 0;
    }
    return DefWindowProcW(window,message,wide,low);
}
const char* error_name(remixapi_ErrorCode code) {
    switch(code) {
    case REMIXAPI_ERROR_CODE_SUCCESS:return "success";
    case REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS:return "invalid arguments";
    case REMIXAPI_ERROR_CODE_LOAD_LIBRARY_FAILURE:return "the runtime could not be loaded";
    case REMIXAPI_ERROR_CODE_INCOMPATIBLE_VERSION:return "the runtime version is not compatible";
    default:return "runtime error";
    }
}
}
struct Remix::Impl {
    HWND parent=nullptr,window=nullptr;
    remixapi_Interface api{};remixapi_HMODULE library=nullptr;
    std::uint64_t version=0,frame=1;
    bool visible=false,two_dimensional=true;
    POINT screen_position{};RECT rectangle{};
    std::string message="Waiting for a race";
    // Resources mirrored into the runtime.
    std::unordered_map<std::uint64_t,Texture> textures;                 // By content.
    std::unordered_map<std::uint64_t,std::uint64_t> texture_serials;    // Cached upload to content.
    std::unordered_map<std::uint64_t,Material> materials;
    std::unordered_map<std::uint64_t,Mesh> meshes;
    std::unordered_map<std::uint64_t,Slot> slots;
    std::unordered_map<std::uint64_t,unsigned> occurrences;
    std::unordered_map<std::uint32_t,ProgramClass> programs;
    // The frame being collected.
    std::vector<Instance> instances;
    std::vector<Points> points;
    std::vector<Sprites> sprites;
    unsigned last_port=0; // The view the latest solid draw belongs to.
    // Every distinct viewport of the frame. Car reflections and shadows are
    // rendered into corners of the main surface before the real view.
    struct Port {
        std::array<float,4> rectangle{};unsigned draws=0;
        std::vector<std::pair<double,double>> lenses;
        std::optional<std::array<double,2>> clip_depth; // z_clip = a * view depth + b.
        double area() const {return std::abs(double(rectangle[0])*rectangle[1]);}
    };
    std::array<float,4> viewport{};
    std::vector<Port> ports;
    unsigned depth_draws=0,skipped=0,created=0;
    bool depth_written=false;
    std::optional<std::array<double,2>> clip_depth;
    // Across frames.
    std::map<std::pair<std::uint64_t,unsigned>,Matrix> previous_world;
    std::map<std::pair<std::uint64_t,std::uint64_t>,Retained> retained;
    std::optional<Matrix> previous_view;
    Vector sun{};bool sun_valid=false;
    double sent_elevation=1000,sent_rotation=1000,sent_height=1000;Hour sent_hour=Hour::track;std::string sent_sky;
    std::unordered_map<std::string,std::string> variables;
    std::vector<std::byte> scratch;
    std::filesystem::path dump;std::ofstream dump_stream;
    std::vector<std::string> dump_lines;
    std::uint64_t failures=0;

    // What took the time of a frame that came late. Written only for such frames.
    enum Cost : unsigned {cost_texture,cost_finish,cost_picture,cost_mesh,cost_fixtures,cost_layers,cost_lights,cost_overlay,cost_present,cost_count};
    using Clock=std::chrono::steady_clock;
    struct Timer {
        double& total;Clock::time_point start=Clock::now();
        explicit Timer(double& to):total(to) {}
        ~Timer() {total+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
    };
    std::array<double,cost_count> costs{};Clock::time_point last_present{};double present_total=0;
    std::filesystem::path slow_path;std::ofstream slow_stream;unsigned slow_lines=0;bool was_traced=false;
    void finish_timing(bool traced) {
        const auto now=Clock::now();const auto whole=std::chrono::duration<double,std::milli>(now-last_present).count();
        if(traced && was_traced && whole>22 && whole<2000 && slow_lines<500 && !slow_path.empty()) {
            if(!slow_stream.is_open()) slow_stream.open(slow_path,std::ios::trunc);
            ++slow_lines;slow_stream<<std::format("frame {} took {:.1f} ms: ending it {:.1f} (layers {:.1f}, lights {:.1f}, interface {:.1f}, present {:.1f}), textures {:.1f}, car finish {:.1f}, pictures {:.1f}, {} meshes {:.1f}, lamps {:.1f}, the rest is the game\n",
                frame,whole,present_total,costs[cost_layers],costs[cost_lights],costs[cost_overlay],costs[cost_present],costs[cost_texture],costs[cost_finish],costs[cost_picture],created,costs[cost_mesh],costs[cost_fixtures]);
            slow_stream.flush();
        }
        last_present=now;was_traced=traced;costs={};present_total=0;
    }
    // Display values to light and back. Whole pictures go through these.
    static float to_light(std::uint8_t value) {
        static const auto table=[] {std::array<float,256> t{};for(unsigned i=0;i<256;++i) t[i]=float(std::pow(i/255.,2.2));return t;}();
        return table[value];
    }
    static std::byte to_display(float value) {
        static const auto table=[] {std::array<std::uint8_t,2048> t{};for(unsigned i=0;i<2048;++i) t[i]=std::uint8_t(std::lround(255*std::pow(i/2047.,2/2.2)));return t;}();
        return std::byte(table[std::size_t(std::sqrt(std::clamp(value,0.f,1.f))*2047+.5f)]);
    }

    void check(remixapi_ErrorCode code,const char* call) {
        if(code==REMIXAPI_ERROR_CODE_SUCCESS) return;
        if(++failures<=32) note(std::format("{} failed: {} ({})",call,error_name(code),unsigned(code)));
    }
    void note(const std::string& text) {
        if(dump.empty()) return;
        if(!dump_stream.is_open()) dump_stream.open(dump,std::ios::app);
        dump_stream<<"frame "<<frame<<": "<<text<<'\n';dump_stream.flush();
    }
    void variable(const std::string& key,const std::string& value) {
        auto& stored=variables[key];if(stored==value) return;
        stored=value;check(api.SetConfigVariable(key.c_str(),value.c_str()),key.c_str());
    }

    // Shaders ----------------------------------------------------------------
    // The runtime draws nothing while it compiles shaders, and has no call that
    // says so. Its log does: a line when pipelines are queued, and a summary on
    // the first frame after the last of them is done.
    std::filesystem::path log_path;std::streamoff log_position=0;
    bool settled=false,compiling_seen=false;unsigned warm_frames=0,queued=0,compiled=0;
    std::uint64_t log_checked=0;
    void read_log() {
        const auto now=GetTickCount64();if(now-log_checked<(settled && warm_frames>=90?1000U:100U)) return;
        log_checked=now;
        std::ifstream file(log_path,std::ios::binary);if(!file) return;
        file.seekg(0,std::ios::end);const auto end=std::streamoff(file.tellg());
        if(end<log_position) log_position=0;
        if(end==log_position) return;
        std::string text(std::size_t(end-log_position),'\0');file.seekg(log_position);file.read(text.data(),std::streamsize(text.size()));
        const auto complete=text.rfind('\n');if(complete==std::string::npos) return;
        text.resize(complete+1);log_position+=std::streamoff(text.size());
        for(std::size_t start=0;start<text.size();) {
            const auto next=text.find('\n',start);const auto line=std::string_view(text).substr(start,next-start);start=next+1;
            if(line.contains("[ShaderPrewarm]") && line.contains(" pipelines queued for ")) {
                const auto last=line.find(" pipelines queued for ");auto first=last;while(first && line[first-1]>='0' && line[first-1]<='9') --first;
                unsigned count=0;std::from_chars(line.data()+first,line.data()+last,count);
                if(settled) queued=compiled=0;
                queued+=count;settled=false;
            } else if(line.contains("[ShaderCompile]")) ++compiled;
            else if(line.contains("[PipelineCache]") && line.contains(" pipelines created so far")) settled=true;
        }
    }
    // Asks for every shader a race needs, before the first race. True once they are ready.
    bool ready() {
        read_log();
        if(warm_frames<90 || !settled) {
            message=compiled?std::format("Preparing path tracing shaders ({} done). This happens once and takes several minutes; keep the game open.",compiled):"Preparing path tracing shaders";
            return false;
        }
        return true;
    }
    void warm_up() {
        // The first coated OpenPBR surface makes the full shader set reachable, and
        // the next settings change queues it. The sun is corrected in the first race.
        if(warm_frames<90 && ++warm_frames==30) {
            variable("rtx.atmosphere.sunElevation","44.00");variable("rtx.atmosphere.sunRotation","-160.00");
        }
    }
    std::uint64_t backdrop_mesh=0;
    // The runtime skips a frame without geometry together with its overlay.
    void draw_backdrop() {
        const auto paint=material(Surface::paint,nullptr,0x0303U);if(!paint) return;
        const auto hash=handle_hash(0xBAC6D209);
        if(!backdrop_mesh) {
            decoded.assign(4,{});triangle_indices={0,1,2,0,2,3};
            for(unsigned i=0;i<4;++i) {
                auto& v=decoded[i];v.position[0]=i==0 || i==1?-.5f:.5f;v.position[1]=i==1 || i==2?.5f:-.5f;v.normal[2]=-1;v.color=0xFFFFFFFF;
            }
            Mesh mesh{hash,paint,frame};if(!upload(mesh,true,false)) return;
            meshes[hash]=mesh;backdrop_mesh=hash;
        }
        const auto found=meshes.find(hash);if(found==meshes.end()) {backdrop_mesh=0;return;}
        Instance instance;instance.mesh=&found->second;instance.kind=Kind::lit;instance.two_sided=true;
        instance.world.m[1][3]=2;instance.world.m[2][3]=10;
        submit(instance);
    }

    // Textures ---------------------------------------------------------------
    static std::uint8_t expand(unsigned value,unsigned bits) {return std::uint8_t((value*255+((1U<<bits)-1)/2)/((1U<<bits)-1));}
    Texture* texture(const RemixDraw::Texture& source) {
        if(!source.data) return nullptr;
        if(const auto known=texture_serials.find(source.serial);known!=texture_serials.end()) {
            const auto found=textures.find(known->second);
            if(found!=textures.end()) {found->second.last_used=frame;return &found->second;}
        }
        const Timer timer(costs[cost_texture]);const auto& data=*source.data;
        auto hash=mix(mix(mix(0xB2,data.width),data.height),unsigned(data.format)<<8|data.mip_levels);
        hash=handle_hash(hash_bytes(hash,data.bytes));
        texture_serials[source.serial]=hash;
        if(const auto found=textures.find(hash);found!=textures.end()) {found->second.last_used=frame;return &found->second;}
        Texture result{hash,data.width,data.height};result.last_used=frame;
        {
            const auto across=std::size_t((data.width+3)/4)*((data.height+3)/4);
            const bool linear=data.format==TextureFormat::argb8_linear || data.format==TextureFormat::xrgb8_linear;
            const auto first=data.format==TextureFormat::dxt1?across*8:data.format==TextureFormat::dxt3 || data.format==TextureFormat::dxt5?across*16:
                linear?std::size_t(data.pitch)*data.height:std::size_t(data.width)*data.height*(data.format==TextureFormat::rgb565?2:4);
            std::uint64_t key=0xCBF29CE484222325ULL;
            for(const auto byte:data.bytes.first(std::min(first,data.bytes.size()))) key=(key^std::to_integer<unsigned>(byte))*0x100000001B3ULL;
            result.key=key;
        }
        std::uint32_t format=0;Bytes pixels;
        std::uint64_t total=0,soft=0,clear=0;
        std::uint64_t sum=0;std::vector<std::uint8_t> sequence;sequence.reserve(std::size_t(data.width+3)*(data.height+3));
        const auto alpha=[&](unsigned value) {sequence.push_back(std::uint8_t(value));sum+=value;++total;soft+=value>=24 && value<=231;clear+=value<24;result.alpha|=value<250;};
        const auto blocks=std::size_t((data.width+3)/4)*((data.height+3)/4);
        switch(data.format) {
        case TextureFormat::dxt1:
            format=133;pixels=data.bytes;
            for(std::size_t i=0;i<blocks && i*8+8<=data.bytes.size();++i) {
                std::uint16_t c0,c1;std::uint32_t codes;
                std::memcpy(&c0,data.bytes.data()+i*8,2);std::memcpy(&c1,data.bytes.data()+i*8+2,2);std::memcpy(&codes,data.bytes.data()+i*8+4,4);
                for(unsigned t=0;t<16;++t) alpha(c0<=c1 && ((codes>>(t*2))&3)==3?0:255);
            }
            break;
        case TextureFormat::dxt3:
            format=135;pixels=data.bytes;
            for(std::size_t i=0;i<blocks && i*16+16<=data.bytes.size();++i)
                for(unsigned t=0;t<16;++t) alpha(((std::to_integer<unsigned>(data.bytes[i*16+t/2])>>((t&1)*4))&15)*17);
            break;
        case TextureFormat::dxt5:
            format=137;pixels=data.bytes;
            for(std::size_t i=0;i<blocks && i*16+16<=data.bytes.size();++i) {
                std::uint64_t block;std::memcpy(&block,data.bytes.data()+i*16,8);
                const unsigned a0=block&255,a1=(block>>8)&255;
                for(unsigned t=0;t<16;++t) {
                    const auto code=unsigned(block>>(16+t*3))&7;
                    alpha(code==0?a0:code==1?a1:a0>a1?((8-code)*a0+(code-1)*a1)/7:code==6?0:code==7?255:((6-code)*a0+(code-1)*a1)/5);
                }
            }
            break;
        default: {
            const bool linear=data.format==TextureFormat::argb8_linear || data.format==TextureFormat::xrgb8_linear;
            const bool opaque=data.format==TextureFormat::xrgb8 || data.format==TextureFormat::xrgb8_linear;
            const unsigned size=data.format==TextureFormat::rgb565?2:4;
            scratch.clear();std::size_t offset=0;
            for(unsigned level=0;level<data.mip_levels;++level) {
                const auto width=std::max(1U,data.width>>level),height=std::max(1U,data.height>>level);
                const auto pitch=linear?data.pitch:width*size;
                if(offset+std::size_t(pitch)*(height-1)+width*size>data.bytes.size()) return nullptr;
                const auto base=scratch.size();scratch.resize(base+std::size_t(width)*height*4);
                // Swizzled storage interleaves the coordinate bits, lowest X first.
                std::uint32_t mask_x=0,mask_y=0;
                for(std::uint32_t bit=1,next=1;bit<width || bit<height;bit<<=1) {
                    if(bit<width) {mask_x|=next;next<<=1;}
                    if(bit<height) {mask_y|=next;next<<=1;}
                }
                std::uint32_t sy=0;
                for(unsigned y=0;y<height;++y,sy=(sy-mask_y)&mask_y) {
                    std::uint32_t sx=0;
                    for(unsigned x=0;x<width;++x,sx=(sx-mask_x)&mask_x) {
                        const auto* texel=data.bytes.data()+offset+(linear?std::size_t(y)*pitch+x*4:std::size_t(sx|sy)*size);
                        std::array<std::uint8_t,4> value;
                        if(size==2) {
                            std::uint16_t v;std::memcpy(&v,texel,2);
                            value={expand(v&31,5),expand((v>>5)&63,6),expand(v>>11,5),255};
                        } else {std::memcpy(value.data(),texel,4);if(opaque) value[3]=255;}
                        if(!level) alpha(value[3]);
                        std::memcpy(scratch.data()+base+(std::size_t(y)*width+x)*4,value.data(),4);
                    }
                }
                offset+=std::size_t(pitch)*height;
            }
            format=44;pixels=scratch;
        }
        }
        if(total) {result.soft=float(soft)/total;result.transparent=float(clear)/total;result.mean=float(sum)/total/255;}
        const auto texels=std::size_t(data.width)*data.height;
        if(result.alpha && sequence.size()>=texels) {
            const bool compressed=data.format==TextureFormat::dxt1 || data.format==TextureFormat::dxt3 || data.format==TextureFormat::dxt5;
            result.alphas.resize(texels);const auto across=(data.width+3)/4;
            for(std::size_t y=0;y<data.height;++y) for(std::size_t x=0;x<data.width;++x) {
                const auto from=compressed?((y/4)*across+x/4)*16+(y&3)*4+(x&3):y*data.width+x;
                if(from<sequence.size()) result.alphas[y*data.width+x]=sequence[from];
            }
        }
        // Kept for the roughness of roads and other glossy ground: small textures only, as all of these are.
        if(data.width>=16 && data.height>=16 && texels<=std::size_t(512)*512) {
            const auto colors=read_colors(data);result.light.resize(texels);
            for(std::size_t i=0;i<texels;++i) result.light[i]=std::uint8_t((77U*colors[i*3]+150U*colors[i*3+1]+29U*colors[i*3+2])>>8);
        }
        remixapi_TextureInfoHostImportEXT import{};
        import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;import.vkFormat=format;
        remixapi_TextureInfo info{};
        info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=hash;
        info.width=data.width;info.height=data.height;info.depth=1;info.mipLevels=data.mip_levels;
        info.format=REMIXAPI_FORMAT_B8G8R8A8_UNORM;info.data=pixels.data();info.dataSize=pixels.size();
        remixapi_TextureHandle handle=nullptr;
        const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
        if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return nullptr;
        return &(textures[hash]=result);
    }

    // How much brighter each texel is than the texture around it, in steps of its spread there.
    // Road textures repeat, so the neighbourhood wraps around the edges.
    static std::vector<float> texture_relief(const std::vector<std::uint8_t>& light,std::uint32_t width,std::uint32_t height) {
        const auto texels=std::size_t(width)*height;
        const auto radius=int(std::clamp(std::min(width,height)/16,2U,8U));
        // Two passes of a box filter, along rows and then along columns, of brightness and its square.
        const auto blur=[&](const std::vector<double>& from) {
            std::vector<double> across(texels),result(texels);
            const auto side=double(2*radius+1);
            for(std::uint32_t y=0;y<height;++y) {
                double sum=0;
                for(int d=-radius;d<=radius;++d) sum+=from[std::size_t(y)*width+(unsigned(int(width)*4+d)%width)];
                for(std::uint32_t x=0;x<width;++x) {
                    across[std::size_t(y)*width+x]=sum/side;
                    sum+=from[std::size_t(y)*width+(x+radius+1)%width]-from[std::size_t(y)*width+(unsigned(int(x)-radius+int(width)*4)%width)];
                }
            }
            for(std::uint32_t x=0;x<width;++x) {
                double sum=0;
                for(int d=-radius;d<=radius;++d) sum+=across[std::size_t(unsigned(int(height)*4+d)%height)*width+x];
                for(std::uint32_t y=0;y<height;++y) {
                    result[std::size_t(y)*width+x]=sum/side;
                    sum+=across[std::size_t((y+radius+1)%height)*width+x]-across[std::size_t(unsigned(int(y)-radius+int(height)*4)%height)*width+x];
                }
            }
            return result;
        };
        std::vector<double> value(texels),square(texels);double total=0,total_square=0;
        for(std::size_t i=0;i<texels;++i) {value[i]=light[i];square[i]=double(light[i])*light[i];total+=value[i];total_square+=square[i];}
        const auto average=blur(value),average_square=blur(square);
        const auto overall=std::sqrt(std::max(0.,total_square/double(texels)-(total/double(texels))*(total/double(texels))));
        std::vector<float> relief(texels);
        for(std::size_t i=0;i<texels;++i) {
            // A plain patch must not turn its faint grain into cracks.
            const auto spread=std::max({std::sqrt(std::max(0.,average_square[i]-average[i]*average[i])),.5*overall,6.});
            relief[i]=float(std::clamp((value[i]-average[i])/spread,-3.,3.));
        }
        return relief;
    }
    // The original multiplies the sun's highlight by the texture's alpha. The
    // same map drives the reflection here: red is its level, green the smoothness.
    // On a wet road it is the other way round: the texture lets the reflection through where it is thin.
    // A road of its own kind has no such map: it reflects alike everywhere, unless Road detail is on.
    // Road detail also reads the texture's picture. Cracks, tar seams and stains are darker than the
    // asphalt around them: there the surface turns rough and dull. Worn lanes get a little smoother.
    std::uint64_t gloss(const Texture& source,bool wet=false,bool damp=false,bool road=false) {
        const auto detail=wet || damp?0:std::clamp(options.road_detail,0,100);
        const auto texels=std::size_t(source.width)*source.height;
        const bool mapped=source.alphas.size()==texels && texels>0;
        const bool relief=detail>0 && source.light.size()==texels && texels>0;
        if(!mapped && !(road && relief)) return 0;
        const auto hash=handle_hash(mix(mix(damp?0xDA39:wet?0x3E7:road && !mapped?0x60AD:0x61055,source.hash),unsigned(detail)));
        if(const auto found=textures.find(hash);found!=textures.end()) {found->second.last_used=frame;return hash;}
        Texture result{hash,source.width,source.height};result.last_used=frame;
        auto width=source.width,height=source.height;
        std::vector<std::uint8_t> level=mapped?source.alphas:std::vector<std::uint8_t>(texels,255);
        if(wet) {const int low=*std::ranges::min_element(level);for(auto& v:level) v=std::uint8_t((255-v)*255/std::max(255-low,60));}
        const auto strength=detail/100.;
        const auto bumps=relief?texture_relief(source.light,width,height):std::vector<float>(texels,0.f);
        // The game's maps are nearly flat on many roads: spread them around their average.
        double mean=0;for(const auto v:level) mean+=v;mean/=255.*double(texels);
        // Level 0: red is the reflection's level, green the smoothness.
        std::vector<std::uint8_t> red(texels),green(texels);
        for(std::size_t i=0;i<texels;++i) {
            auto value=level[i]/255.;
            if(strength>0 && mapped) value=std::clamp(mean+(value-mean)*(1+strength),0.,1.);
            auto smooth=damp?.5+.35*value:wet?.25+.6*value:mapped?.14+.36*value:.45;
            if(strength>0) {
                const auto dark=std::clamp(-bumps[i]/2.,0.,1.),bright=std::clamp(bumps[i]/2.,0.,1.);
                smooth=smooth*(1-.7*strength*dark)+.1*strength*bright;
                value*=1-.6*strength*dark;
            }
            red[i]=std::uint8_t(std::lround(255*std::clamp(value,0.,1.)));
            green[i]=std::uint8_t(std::lround(255*std::clamp(smooth,.02,.95)));
        }
        std::vector<std::byte> pixels;pixels.reserve(texels*6);std::uint32_t levels=0;
        for(;;) {
            ++levels;
            for(std::size_t i=0;i<red.size();++i) for(const auto channel:{unsigned(red[i]),unsigned(green[i]),0U,255U}) pixels.push_back(std::byte(channel));
            if(width==1 && height==1) break;
            const auto w=std::max(1U,width/2),h=std::max(1U,height/2);
            const auto half=[&](const std::vector<std::uint8_t>& from) {
                std::vector<std::uint8_t> next(std::size_t(w)*h);
                for(std::uint32_t y=0;y<h;++y) for(std::uint32_t x=0;x<w;++x) {
                    const auto x0=std::min(x*2,width-1),x1=std::min(x*2+1,width-1),y0=std::min(y*2,height-1),y1=std::min(y*2+1,height-1);
                    next[std::size_t(y)*w+x]=std::uint8_t((from[std::size_t(y0)*width+x0]+from[std::size_t(y0)*width+x1]+from[std::size_t(y1)*width+x0]+from[std::size_t(y1)*width+x1]+2)/4);
                }
                return next;
            };
            red=half(red);green=half(green);width=w;height=h;
        }
        remixapi_TextureInfoHostImportEXT import{};import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;
        import.vkFormat=37;import.encoding=REMIXAPI_TEXTURE_ENCODING_SMOOTHNESS_IN_GREEN;
        remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=hash;
        info.width=source.width;info.height=source.height;info.depth=1;info.mipLevels=levels;
        info.format=REMIXAPI_FORMAT_R8G8B8A8_UNORM;info.data=pixels.data();info.dataSize=pixels.size();
        remixapi_TextureHandle handle=nullptr;const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
        if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return 0;
        note(std::format("specular map {:016X} from {:016X} {}x{} mean={:.2f}",hash,source.hash,source.width,source.height,source.mean));
        textures[hash]=result;return hash;
    }

    // Remix mods --------------------------------------------------------------
    // Scenery materials carry an asset key: the Remix hash of their texture, the one Remix lists in its
    // texture menus, with the hash of the texture's first level as an alias. A Remix mod
    // (rtx-remix/mods/<mod>/mod.usda) replaces a material named mat_<either hash>, like the Toolkit's mods do.
    // A mod may also list such hashes in hextile.txt, one per line: those surfaces get hex tiling.
    std::unordered_set<std::uint64_t> hex_keys;
    void read_mod_lists() {
        std::error_code error;
        for(std::filesystem::directory_iterator it(std::filesystem::path("rtx-remix")/"mods",error),end;!error && it!=end;it.increment(error)) {
            std::ifstream list(it->path()/"hextile.txt");std::string line;
            while(std::getline(list,line)) {
                std::uint64_t value=0;const auto* first=line.data();
                if(std::from_chars(first,first+std::min<std::size_t>(line.size(),16),value,16).ec==std::errc{} && value) hex_keys.insert(value);
            }
        }
        if(!hex_keys.empty()) note(std::format("hex tiling for {} textures",hex_keys.size()));
    }
    static bool scenery(Surface surface) {
        return surface==Surface::world || surface==Surface::glossy || surface==Surface::wet || surface==Surface::dull || surface==Surface::road ||
            surface==Surface::damp || surface==Surface::foliage || surface==Surface::reflective;
    }

    // Asset export -------------------------------------------------------------
    // While switched on, the game writes what a Remix mod replaces, as it draws it, to rtx-remix/export:
    //   textures/<hash>.dds        each scenery texture, once: the game's own blocks and mips (BC1-3), or RGBA
    //   meshes/mesh_<key>.usda     each scenery mesh, once, in the space Remix draws it in, with UVs, normals
    //                              and a preview material on its texture
    //   <track>.usda               the track: every mesh at every placement seen while driving
    //   <track>.json               each texture's hashes and how the game draws it
    // A mod replaces mat_<texture hash> and mesh_<key>: see the asset keys in material() and upload().
    struct CensusEntry {
        std::uint64_t hash=0,key=0;std::uint32_t width=0,height=0;
        std::map<std::string,std::uint32_t> uses; // "kind surface alpha [level] [shines] [layer]" -> draws
        std::map<std::uint64_t,std::pair<float,bool>> lit; // Lit variants: key -> glow strength, lamps (else windows).
    };
    // A surface the game lights (lit windows, lamps: see painted_lamps) is named apart from the same texture
    // unlit, by its glow at this hour, so a mod can give each its own material: emission where the game
    // has it, at the strength the runtime would give it, and none by day.
    static std::uint64_t lit_key(std::uint64_t texture,float glow) {return handle_hash(mix(mix(texture,0x11E7),std::bit_cast<std::uint32_t>(glow)));}
    std::map<std::uint64_t,CensusEntry> census;std::uint32_t census_track=0xFFFFFFFF;
    std::unordered_set<std::uint64_t> exported_textures,exported_meshes;
    struct Placements {std::uint64_t texture=0;std::vector<Matrix> worlds;std::unordered_set<std::uint64_t> seen;};
    std::map<std::uint64_t,Placements> placements; // Mesh key -> where it was drawn on this track.
    static std::filesystem::path export_root() {return std::filesystem::path("rtx-remix")/"export";}
    void count(const Texture& albedo,Kind kind,Surface surface,Alpha alpha,bool level,bool shines,bool layer) {
        auto& entry=census[albedo.hash];entry.hash=albedo.hash;entry.key=albedo.key;entry.width=albedo.width;entry.height=albedo.height;
        constexpr const char* surfaces[]={"world","glossy","wet","dull","foliage","road","water","reflective","damp","paint","traffic_paint","rim","trim","glass","additive","particle","sign"};
        constexpr const char* alphas[]={"opaque","cutout","blend","additive"};
        ++entry.uses[std::format("{} {} {}{}{}{}",kind_name(kind),surfaces[unsigned(surface)],alphas[unsigned(alpha)],level?" level":"",shines?" shines":"",layer?" layer":"")];
    }
    static void write_dds(const std::filesystem::path& path,std::uint32_t width,std::uint32_t height,std::uint32_t mips,std::uint32_t dxgi,std::span<const std::byte> data) {
        std::array<std::uint32_t,37> header{};
        header[0]=0x20534444;header[1]=124;header[2]=0x1|0x2|0x4|0x1000|0x20000|0x80000;header[3]=height;header[4]=width;
        header[7]=mips;header[19]=32;header[20]=0x4;header[21]=0x30315844; // "DX10"
        header[27]=0x1000|(mips>1?0x400000|0x8:0);header[32]=dxgi;header[33]=3;header[35]=1;
        std::ofstream file(path,std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<const char*>(header.data()),sizeof header);file.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()));
    }
    void export_texture(const TextureData& data,const Texture& texture) {
        if(!exported_textures.insert(texture.hash).second) return;
        std::error_code error;const auto folder=export_root()/"textures";std::filesystem::create_directories(folder,error);
        const auto path=folder/std::format("{:016X}.dds",texture.hash);
        if(std::filesystem::exists(path,error)) return;
        if(data.format==TextureFormat::dxt1 || data.format==TextureFormat::dxt3 || data.format==TextureFormat::dxt5) {
            // As stored: blocks of the first level, then each smaller one.
            const std::size_t block=data.format==TextureFormat::dxt1?8:16;std::size_t size=0;std::uint32_t mips=0;
            for(;mips<std::max(1U,data.mip_levels);++mips) {
                const auto w=std::max(1U,data.width>>mips),h=std::max(1U,data.height>>mips);const auto next=std::size_t((w+3)/4)*((h+3)/4)*block;
                if(size+next>data.bytes.size()) break;
                size+=next;
            }
            if(!mips) return;
            write_dds(path,data.width,data.height,mips,data.format==TextureFormat::dxt1?72:data.format==TextureFormat::dxt3?75:78,data.bytes.first(size));
            return;
        }
        const auto colors=read_colors(data);const auto texels=std::size_t(data.width)*data.height;
        if(colors.size()<texels*3) return;
        std::vector<std::byte> rgba(texels*4);
        for(std::size_t i=0;i<texels;++i) {
            for(unsigned c=0;c<3;++c) rgba[i*4+c]=std::byte(colors[i*3+c]);
            rgba[i*4+3]=std::byte(texture.alphas.size()==texels?texture.alphas[i]:255);
        }
        write_dds(path,data.width,data.height,1,29,rgba);
    }
    // The geometry upload() just gave Remix, in the space Remix draws it in.
    std::span<const remixapi_HardcodedVertex> uploaded_vertices;std::span<const std::uint32_t> uploaded_indices;
    void export_mesh(const Mesh& mesh,const Texture& albedo) {
        if(!mesh.key || !exported_meshes.insert(mesh.key).second || uploaded_indices.empty()) return;
        std::error_code error;const auto folder=export_root()/"meshes";std::filesystem::create_directories(folder,error);
        const auto name=std::format("mesh_{:016X}",mesh.key);const auto path=folder/(name+".usda");
        if(std::filesystem::exists(path,error)) return;
        std::string text;text.reserve(uploaded_vertices.size()*96+uploaded_indices.size()*8+2048);
        const auto list=[&](auto each,std::size_t count) {text+="[";for(std::size_t i=0;i<count;++i) {if(i) text+=", ";each(i);}text+="]";};
        text+=std::format("#usda 1.0\n(\n    defaultPrim = \"{}\"\n    metersPerUnit = 0.01\n    upAxis = \"Y\"\n)\n\ndef Xform \"{}\"\n{{\n",name,name);
        text+="    def Mesh \"geometry\"\n    {\n        uniform token subdivisionScheme = \"none\"\n        uniform token orientation = \"rightHanded\"\n";
        text+="        int[] faceVertexCounts = ";list([&](std::size_t) {text+="3";},uploaded_indices.size()/3);
        // Remix takes clockwise front faces; USD's right-handed default is counter-clockwise.
        text+="\n        int[] faceVertexIndices = ";list([&](std::size_t i) {const auto corner=i/3*3+(i%3==1?2:i%3==2?1:0);text+=std::to_string(uploaded_indices[corner]);},uploaded_indices.size()/3*3);
        const auto& v=uploaded_vertices;
        text+="\n        point3f[] points = ";list([&](std::size_t i) {text+=std::format("({:.5g}, {:.5g}, {:.5g})",v[i].position[0],v[i].position[1],v[i].position[2]);},v.size());
        text+="\n        normal3f[] normals = ";list([&](std::size_t i) {text+=std::format("({:.4f}, {:.4f}, {:.4f})",v[i].normal[0],v[i].normal[1],v[i].normal[2]);},v.size());
        text+=" (\n            interpolation = \"vertex\"\n        )\n";
        // USD puts the texture's origin at the bottom; the game at the top.
        text+="        texCoord2f[] primvars:st = ";list([&](std::size_t i) {text+=std::format("({:.6g}, {:.6g})",v[i].texcoord[0],1-v[i].texcoord[1]);},v.size());
        text+=" (\n            interpolation = \"vertex\"\n        )\n";
        text+=std::format("        rel material:binding = </{}/Looks/mat_{:016X}>\n    }}\n",name,albedo.hash);
        text+=std::format("    def Scope \"Looks\"\n    {{\n        def Material \"mat_{:016X}\"\n        {{\n",albedo.hash);
        text+="            token outputs:surface.connect = <Shader.outputs:surface>\n            def Shader \"Shader\"\n            {\n";
        text+="                uniform token info:id = \"UsdPreviewSurface\"\n                color3f inputs:diffuseColor.connect = <../Texture.outputs:rgb>\n";
        text+="                float inputs:roughness = 0.7\n                token outputs:surface\n            }\n";
        text+="            def Shader \"Texture\"\n            {\n                uniform token info:id = \"UsdUVTexture\"\n";
        text+=std::format("                asset inputs:file = @../textures/{:016X}.dds@\n",albedo.hash);
        text+="                float2 inputs:st.connect = <../Reader.outputs:result>\n                token inputs:wrapS = \"repeat\"\n                token inputs:wrapT = \"repeat\"\n";
        text+="                float3 outputs:rgb\n            }\n            def Shader \"Reader\"\n            {\n                uniform token info:id = \"UsdPrimvarReader_float2\"\n";
        text+="                string inputs:varname = \"st\"\n                float2 outputs:result\n            }\n        }\n    }\n}\n";
        std::ofstream(path,std::ios::binary|std::ios::trunc)<<text;
    }
    void export_place(const Instance& instance) {
        const auto& mesh=*instance.mesh;
        if(!mesh.key || !exported_meshes.contains(mesh.key)) return;
        const auto found=materials.find(mesh.material);
        auto& entry=placements[mesh.key];if(found!=materials.end()) entry.texture=found->second.texture;
        const auto world=mirrored(instance.world);
        // One placement per pose: rotation to a thousandth, position to 5 cm.
        std::uint64_t pose=0x9A1C;
        for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j) pose=mix(pose,std::uint64_t(std::llround(world.m[i][j]*(j==3?20:1000))));
        if(entry.worlds.size()<1024 && entry.seen.insert(pose).second) entry.worlds.push_back(world);
    }
    void write_census() {
        if(census.empty() || census_track==0xFFFFFFFF) {census.clear();placements.clear();return;}
        std::error_code error;const auto folder=export_root();std::filesystem::create_directories(folder,error);
        const auto course=courses[census_track%courses.size()];
        const auto stem=std::format("{}{}{}",course.id,census_track>=courses.size()?"-reverse":"",race.weather?"-weather":"");
        {
            std::ofstream file(folder/(stem+".json"),std::ios::trunc);
            file<<"{\"track\":\""<<course.id<<"\",\"textures\":[\n";
            bool first=true;
            for(const auto& [hash,entry]:census) {
                file<<(first?"":",\n")<<std::format(R"({{"hash":"{:016X}","key":"{:016X}","width":{},"height":{},"uses":{{)",entry.hash,entry.key,entry.width,entry.height);
                bool inner=true;for(const auto& [use,draws]:entry.uses) {file<<(inner?"":",")<<'"'<<use<<"\":"<<draws;inner=false;}
                file<<"}";
                if(!entry.lit.empty()) {
                    file<<",\"lit\":[";inner=true;
                    for(const auto& [key,variant]:entry.lit) {file<<(inner?"":",")<<std::format(R"({{"key":"{:016X}","glow":{},"lamps":{}}})",key,variant.first,variant.second);inner=false;}
                    file<<"]";
                }
                file<<"}";first=false;
            }
            file<<"\n]}\n";
        }
        // The track as a stage, like a capture's: one instance per placement, referencing the meshes above.
        std::size_t count=0;
        {
            std::ofstream file(folder/(stem+".usda"),std::ios::trunc);
            file<<"#usda 1.0\n(\n    defaultPrim = \"RootNode\"\n    metersPerUnit = 0.01\n    upAxis = \"Y\"\n)\n\ndef Xform \"RootNode\"\n{\n    def Xform \"instances\"\n    {\n";
            for(const auto& [key,entry]:placements) for(std::size_t n=0;n<entry.worlds.size();++n,++count) {
                const auto& m=entry.worlds[n].m;
                file<<std::format("        def Xform \"inst_{:016X}_{}\" (\n            prepend references = @./meshes/mesh_{:016X}.usda@\n        )\n        {{\n",key,n,key);
                // USD multiplies row vectors: the translation is the last row. Remix's captures place things in
                // the world mirrored in X from what it is sent (meshes themselves are not), and so does this stage.
                file<<std::format("            matrix4d xformOp:transform = ( ({}, {}, {}, 0), ({}, {}, {}, 0), ({}, {}, {}, 0), ({}, {}, {}, 1) )\n",
                    -m[0][0],m[1][0],m[2][0],-m[0][1],m[1][1],m[2][1],-m[0][2],m[1][2],m[2][2],-m[0][3],m[1][3],m[2][3]);
                file<<"            uniform token[] xformOpOrder = [\"xformOp:transform\"]\n        }\n";
            }
            file<<"    }\n}\n";
        }
        note(std::format("export: {} textures, {} meshes at {} placements written for {} in {}",census.size(),placements.size(),count,stem,path_text(folder)));
        census.clear();placements.clear();
    }

    // Materials --------------------------------------------------------------
    static remixapi_Float3D float3(double x,double y,double z) {return {float(x),float(y),float(z)};}
    // How much a lacquer must reflect from the front to give .3 of the light of such a paint.
    static float coat_reflectivity(float paint,float darkening) {
        float reflected=.053f;
        for(unsigned i=0;i<8;++i) {
            const auto root=std::sqrt(reflected),index=(1+root)/(1-root),average=(index-1)/(4.08567f+1.00071f*index);
            const auto inside=1-(1-average)/(index*index),shown=paint*(1-darkening+darkening*(1-inside)/(1-paint*inside));
            reflected=std::clamp(.3f*shown/(.7f+.3f*shown),.053f,.17f);
        }
        return reflected;
    }
    std::uint64_t material(Surface surface,const Texture* albedo,std::uint32_t address,float glass_alpha=0,std::uint64_t light=0,float strength=0) {
        const auto wrap=[](std::uint32_t mode) {return std::uint8_t(mode==1?1:mode==2?2:0);};
        const auto wrap_u=wrap(address&15),wrap_v=wrap((address>>8)&15);
        const auto tint=surface==Surface::sign?std::bit_cast<std::uint32_t>(glass_alpha):unsigned(std::lround(glass_alpha*16));
        auto hash=handle_hash(mix(mix(mix(0x3A7E81A1,unsigned(surface)),albedo?albedo->hash:0),std::uint64_t(wrap_u|wrap_v<<2)|std::uint64_t(tint)<<4));
        if(light) hash=handle_hash(mix(mix(hash,light),std::bit_cast<std::uint32_t>(strength)));
        const bool painted_body=surface==Surface::paint || surface==Surface::traffic_paint;
        if(painted_body && albedo) hash=handle_hash(mix(mix(hash,std::uint64_t(options.paint)<<16|unsigned(options.coat)<<2|unsigned(options.matte_trim)<<1|unsigned(race.rain)),albedo->flakes));
        if(surface==Surface::glossy || surface==Surface::road) hash=handle_hash(mix(hash,0x40AD0000U|unsigned(std::clamp(options.road_detail,0,100))));
        std::array<std::uint64_t,3> finish{};std::wstring flakes_path,rough_path;
        if(auto found=materials.find(hash);found!=materials.end()) {found->second.last_used=frame;return hash;}
        const auto path=albedo?std::format(L"0x{:016X}",albedo->hash):std::wstring();
        remixapi_MaterialInfo info{};
        info.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO;info.hash=hash;
        info.spriteSheetRow=info.spriteSheetCol=1;info.filterMode=1;info.wrapModeU=wrap_u;info.wrapModeV=wrap_v;
        remixapi_MaterialInfoTranslucentEXT translucent{};
        remixapi_MaterialInfoOpaqueEXT opaque{};
        remixapi_MaterialInfoOpenPbrEXT pbr{};
        remixapi_MaterialInfoOpaqueClearCoatEXT coat{};
        remixapi_MaterialInfoOpaqueSubsurfaceEXT thin{};
        remixapi_MaterialInfoOpaqueSkyLitParticleEXT sky_lit{};
        remixapi_MaterialInfoOpaqueSpecGlossEXT spec_gloss{};
        remixapi_MaterialInfoDielectricSpecularEXT reflectance{};
        std::uint64_t gloss_hash=0;std::wstring gloss_path;const PaintRecipe* recipe=nullptr;
        if(surface==Surface::glass) {
            // Vehicle windows are single-sided panes in the original meshes.
            translucent.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_TRANSLUCENT_EXT;
            translucent.refractiveIndex=1.5f;
            const auto clear=std::clamp(1-glass_alpha,0.04f,0.95f);
            translucent.transmittanceColor=float3(clear,clear,clear);
            translucent.transmittanceMeasurementDistance=0.003f;
            translucent.thinWallThickness_hasvalue=1;translucent.thinWallThickness_value=0.003f;
            info.pNext=&translucent;
        } else {
            info.albedoTexture=albedo?path.c_str():nullptr;
            opaque.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_EXT;
            opaque.albedoConstant=float3(.5,.5,.5);opaque.opacityConstant=1;
            opaque.roughnessConstant=.7f;opaque.thinFilmThickness_value=200;
            opaque.useDrawCallAlphaState=1;opaque.alphaTestType=7;
            opaque.enableDlssControlMask=1;opaque.dlssControlMaskIntensity=1;
            opaque.dlssControlMaskToneStrength=.3f;opaque.dlssControlMaskStructuralStrength=.7f;
            info.pNext=&opaque;
            // Every opaque surface uses the energy-conserving OpenPBR model.
            pbr.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPEN_PBR_EXT;
            pbr.bodySize=104;pbr.revision=1;pbr.flags=REMIXAPI_OPEN_PBR_FLAG_USE_NEW_BSDF|REMIXAPI_OPEN_PBR_FLAG_SPECULAR;
            pbr.specularWeight=1;pbr.specularColor=float3(1,1,1);pbr.specularIor=1.5f;
            pbr.coatColor=float3(1,1,1);pbr.fuzzColor=float3(1,1,1);pbr.fuzzRoughness=.5f;
            opaque.pNext=&pbr;
            // The roughness comes from a generated map: see gloss().
            const auto use_gloss=[&] {
                gloss_path=std::format(L"0x{:016X}",gloss_hash);opaque.roughnessTexture=gloss_path.c_str();opaque.roughnessConstant=0;
                spec_gloss.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT;
                spec_gloss.roughnessEncoding=REMIXAPI_TEXTURE_ENCODING_SMOOTHNESS_IN_GREEN;spec_gloss.metalAlbedoLuminanceMax=1;
                reflectance.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_DIELECTRIC_SPECULAR_EXT;
                reflectance.bodySize=24;reflectance.revision=2;reflectance.dielectricSpecular=float3(.04,.04,.04);
                pbr.specularWeight=1;pbr.pNext=&spec_gloss;spec_gloss.pNext=&reflectance;
            };
            switch(surface) {
            case Surface::world:opaque.roughnessConstant=.75f;pbr.diffuseRoughness=.5f;break;
            // Scenery the original gave a sun highlight: asphalt, glass fronts, metal.
            case Surface::glossy:case Surface::wet:case Surface::damp:
                opaque.roughnessConstant=.7f;pbr.diffuseRoughness=.5f;pbr.specularWeight=.5f;
                if(albedo) gloss_hash=gloss(*albedo,surface==Surface::wet,surface==Surface::damp);
                if(surface==Surface::damp) {opaque.roughnessConstant=.3f;pbr.specularWeight=1;}
                if(gloss_hash) use_gloss();
                break;
            // Dry concrete: what the texture says about gloss is left out.
            case Surface::dull:opaque.roughnessConstant=.9f;pbr.diffuseRoughness=.6f;pbr.specularWeight=.2f;break;
            case Surface::foliage:
                opaque.roughnessConstant=.6f;pbr.diffuseRoughness=.3f;pbr.specularWeight=.5f;
                // A leaf card passes part of the sunlight falling on its back.
                if(albedo) {
                    thin.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SUBSURFACE_EXT;
                    thin.subsurfaceTransmittanceColor=float3(.5,.5,.5);thin.subsurfaceMeasurementDistance=.05f;
                    thin.subsurfaceSingleScatteringAlbedo=float3(.5,.5,.5);thin.subsurfaceSingleScatteringAlbedoTexture=path.c_str();
                    pbr.pNext=&thin;
                }
                break;
            case Surface::road:
                opaque.roughnessConstant=.55f;pbr.diffuseRoughness=.8f;
                if(albedo && options.road_detail>0) gloss_hash=gloss(*albedo,false,false,true);
                if(gloss_hash) use_gloss();
                break;
            case Surface::water:opaque.roughnessConstant=.06f;pbr.specularIor=1.33f;break;
            case Surface::reflective:opaque.roughnessConstant=.08f;break;
            case Surface::paint:case Surface::traffic_paint:
                // Pigment under lacquer. The lacquer gives the sharp reflection, so the
                // pigment itself is rough; light bouncing inside the lacquer deepens its
                // colour. Everyday traffic has an older, slightly dulled finish.
                // The textures have some of that depth painted in already: half is enough.
                // The runtime traces a sharp reflection only where the lacquer gives at least a
                // quarter of a pixel's light and is smoother than .0316. A real lacquer does not
                // over white or yellow, so the paler the paint, the denser this one gets. Pale
                // paint also keeps more of its own brightness. glass_alpha is the paleness.
                opaque.roughnessConstant=.5f;pbr.diffuseRoughness=.1f;
                if(albedo && options.paint==1) {opaque.roughnessConstant=race.rain?.18f:.28f;break;}
                recipe=albedo && surface==Surface::paint?paint_recipe(options.paint):nullptr;
                if(albedo && albedo->flakes) {
                    flakes_path=std::format(L"0x{:016X}",albedo->flakes);finish[1]=albedo->flakes;
                    opaque.metallicTexture=flakes_path.c_str();
                    // The original adds a fifth of a soft picture of the surroundings to every
                    // part of the body. Fine flakes below the lacquer do the same: bright where
                    // they face the sky, dark along the sides.
                    opaque.roughnessConstant=options.paint==0?.3f:.4f;
                }
                if(recipe) {
                    opaque.roughnessConstant=recipe->rough;if(recipe->film>0) {opaque.thinFilmThickness_hasvalue=1;opaque.thinFilmThickness_value=recipe->film;}
                    if(!recipe->coat) break;
                }
                pbr.flags|=REMIXAPI_OPEN_PBR_FLAG_COAT;pbr.coatIor=1.6f;pbr.coatDarkening=.5f-.2f*std::min(glass_alpha/.5f,1.f);
                coat.clearCoatWeight=1;coat.clearCoatRoughness=race.rain?.02f:.025f;
                if(recipe && recipe->depth>0) {const auto through=coat_tint(*recipe,albedo->paint_color[0],albedo->paint_color[1],albedo->paint_color[2]);pbr.coatColor={through[0],through[1],through[2]};pbr.coatDarkening=1;}
                if(recipe && recipe->film>0) {coat.pearlescentColor={.62f,.16f,.95f};coat.pearlescentWeight=1;coat.pearlescentExponent=1.6f;} // Violet towards the edges.
                if(albedo) {
                    const auto reflected=std::sqrt((recipe?coat_reflection:coat_reflectivity(glass_alpha,pbr.coatDarkening))*float(options.coat)/100);
                    pbr.coatIor=std::clamp((1+reflected)/(1-reflected),1.f,3.f);if(!options.coat) coat.clearCoatWeight=0;
                }
                if(albedo && albedo->coat && options.matte_trim) {pbr.coatWeightTexture=finish[0]=albedo->coat;pbr.coatWeightTextureChannel=0;}
                coat.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_CLEAR_COAT_EXT;
                pbr.pNext=&coat;break;
            // Bright alloy in a dark tyre.
            case Surface::rim:
                opaque.roughnessConstant=.6f;pbr.diffuseRoughness=.3f;pbr.specularWeight=.7f;
                if(albedo && albedo->alloy && albedo->rough) {
                    flakes_path=std::format(L"0x{:016X}",albedo->alloy);rough_path=std::format(L"0x{:016X}",albedo->rough);
                    finish[1]=albedo->alloy;finish[2]=albedo->rough;
                    opaque.metallicTexture=flakes_path.c_str();opaque.roughnessTexture=rough_path.c_str();
                }
                break;
            // Bumpers, grilles, undersides and cabins, which the original left without reflections.
            case Surface::trim:opaque.roughnessConstant=.6f;pbr.diffuseRoughness=.3f;pbr.specularWeight=.7f;break;
            case Surface::additive:opaque.roughnessConstant=1;pbr.specularWeight=0;break;
            case Surface::particle:
                opaque.roughnessConstant=1;pbr.specularWeight=0;
                sky_lit.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SKY_LIT_PARTICLE_EXT;sky_lit.skyLitParticle=1;
                pbr.pNext=&sky_lit;break;
            // Signs and markers of the game itself. They shine by day and by night alike.
            case Surface::sign:
                opaque.roughnessConstant=1;pbr.specularWeight=0;
                info.emissiveTexture=info.albedoTexture;info.emissiveColorConstant=float3(1,1,1);info.emissiveIntensity=glass_alpha*4;
                opaque.albedoConstant=float3(.2,.2,.2);break;
            case Surface::glass:break;
            }
        }
        // The key Remix mods find this material by: see read_mod_lists().
        remixapi_AssetKeyEXT asset{};
        const bool keyed=albedo && scenery(surface);
        if(keyed) {
            // A lit surface has its own key (see lit_key) and no alias, so a mod's unlit material for the
            // texture never takes its night glow away.
            const bool glowing=light && strength>0;
            asset.sType=REMIXAPI_STRUCT_TYPE_ASSET_KEY_EXT;asset.pNext=info.pNext;asset.key=glowing?lit_key(albedo->hash,strength):albedo->hash;
            asset.aliases_values=&albedo->key;asset.aliases_count=albedo->key && !glowing?1:0;
            info.pNext=&asset;
        }
        std::wstring light_path;
        if(light) {
            light_path=std::format(L"0x{:016X}",light);info.emissiveTexture=light_path.c_str();
            info.emissiveColorConstant=float3(1,1,1);info.emissiveIntensity=strength;
        }
        remixapi_MaterialHandle handle=nullptr;
        const auto code=api.CreateMaterial(&info,&handle);check(code,"CreateMaterial");
        if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return 0;
        materials[hash]={hash,albedo?albedo->hash:0,frame,gloss_hash,light,surface,address,finish,painted_body?glass_alpha:0,race.track,
            keyed && (hex_keys.contains(albedo->hash) || hex_keys.contains(albedo->key))};return hash;
    }

    // Geometry ---------------------------------------------------------------
    static void triangles(std::uint32_t primitive,std::uint32_t count,std::span<const std::uint32_t> indices,bool flip,std::vector<std::uint32_t>& output) {
        output.clear();
        const auto total=indices.empty()?count:std::uint32_t(indices.size());
        const auto at=[&](std::uint32_t i) {return indices.empty()?i:indices[i];};
        const auto add=[&](std::uint32_t a,std::uint32_t b,std::uint32_t c) {
            a=at(a);b=at(b);c=at(c);if(a==b || b==c || a==c) return;
            output.push_back(a);output.push_back(flip?c:b);output.push_back(flip?b:c);
        };
        switch(primitive) {
        case 5:for(std::uint32_t i=0;i+2<total;i+=3) add(i,i+1,i+2);break;
        case 6:for(std::uint32_t i=0;i+2<total;++i) if(i&1) add(i+1,i,i+2);else add(i,i+1,i+2);break;
        case 7:case 10:for(std::uint32_t i=1;i+1<total;++i) add(0,i,i+1);break;
        case 8:for(std::uint32_t i=0;i+3<total;i+=4) {add(i,i+1,i+2);add(i,i+2,i+3);}break;
        case 9:for(std::uint32_t i=0;i+3<total;i+=2) {add(i,i+1,i+3);add(i,i+3,i+2);}break;
        default:break;
        }
    }
    // Gives every decoded line a square section: a post where it stands upright, a wire elsewhere.
    void solid_lines(std::uint32_t primitive,std::uint32_t count,std::span<const std::uint32_t> indices,std::uint32_t low) {
        const auto ends=std::move(decoded);decoded.clear();triangle_indices.clear();
        const auto total=indices.empty()?count:std::uint32_t(indices.size());
        const auto at=[&](std::uint32_t i) {return (indices.empty()?i:indices[i])-low;};
        for(std::uint32_t i=0;i+1<total;i+=primitive==2?2:1) {
            const auto &from=ends[at(i)],&to=ends[at(i+1)];
            const Vector along{double(to.position[0])-from.position[0],double(to.position[1])-from.position[1],double(to.position[2])-from.position[2]};
            const auto size=length(along);if(!(size>.01) || !std::isfinite(size)) continue;
            const auto axis=normalized(along);const bool post=std::abs(axis[1])>.7;
            const double half=post?.07:size<6?.045:.015;
            const auto side=normalized(cross(axis,post?Vector{1,0,0}:Vector{0,1,0})),other=cross(axis,side);
            const auto base=std::uint32_t(decoded.size());
            for(unsigned k=0;k<8;++k) {
                auto vertex=k<4?from:to;const double x=(k&3)==0 || (k&3)==3?-half:half,y=(k&3)<2?-half:half;
                for(unsigned a=0;a<3;++a) vertex.position[a]=float(vertex.position[a]+side[a]*x+other[a]*y);
                decoded.push_back(vertex);
            }
            for(std::uint32_t k=0;k<4;++k) {
                const auto next=(k+1)&3;
                for(const auto v:{k,next,next+4,k,next+4,k+4}) triangle_indices.push_back(base+v);
            }
            for(const auto v:{0U,2U,1U,0U,3U,2U,4U,5U,6U,4U,6U,7U}) triangle_indices.push_back(base+v);
        }
    }
    std::vector<std::uint32_t> triangle_indices,output_indices;
    std::vector<remixapi_HardcodedVertex> decoded,output_vertices;
    std::vector<Vector> face_normals;
    // The original world has no normals. Derive them from the triangles, and keep
    // edges sharper than about 40 degrees hard.
    void generate_normals() {
        const auto corners=triangle_indices.size();
        output_vertices.resize(corners);output_indices.resize(corners);face_normals.resize(corners/3);
        std::unordered_map<std::uint64_t,std::vector<std::uint32_t>> shared;shared.reserve(decoded.size());
        const auto key=[](const float* p) {
            std::array<std::int64_t,3> q;for(unsigned i=0;i<3;++i) q[i]=std::llround(double(p[i])*512);
            return mix(mix(mix(1,std::uint64_t(q[0])),std::uint64_t(q[1])),std::uint64_t(q[2]));
        };
        for(std::size_t i=0;i<corners;i+=3) {
            std::array<Vector,3> p;
            for(unsigned j=0;j<3;++j) {const auto* s=decoded[triangle_indices[i+j]].position;p[j]={s[0],s[1],s[2]};}
            const Vector a{p[1][0]-p[0][0],p[1][1]-p[0][1],p[1][2]-p[0][2]},b{p[2][0]-p[0][0],p[2][1]-p[0][1],p[2][2]-p[0][2]};
            face_normals[i/3]=cross(a,b);
            for(unsigned j=0;j<3;++j) shared[key(decoded[triangle_indices[i+j]].position)].push_back(std::uint32_t(i/3));
        }
        for(std::size_t i=0;i<corners;++i) {
            auto vertex=decoded[triangle_indices[i]];
            const auto& face=face_normals[i/3];const auto unit=normalized(face);Vector sum{};
            for(const auto other:shared[key(vertex.position)]) {
                const auto& normal=face_normals[other];const auto size=length(normal);
                if(size>0 && dot(normal,unit)>=.766*size) for(unsigned a=0;a<3;++a) sum[a]+=normal[a];
            }
            sum=normalized(length(sum)>0?sum:face);
            for(unsigned a=0;a<3;++a) vertex.normal[a]=float(sum[a]);
            output_vertices[i]=vertex;output_indices[i]=std::uint32_t(i);
        }
    }
    // Uploads decoded/triangle_indices under a handle; refresh replaces a live mesh in place.
    bool upload(Mesh& mesh,bool normals,bool refresh) {
        const Timer timer(costs[cost_mesh]);
        if(triangle_indices.empty()) return false;
        std::span<const remixapi_HardcodedVertex> vertices=decoded;std::span<const std::uint32_t> indices=triangle_indices;
        if(!normals) {generate_normals();vertices=output_vertices;indices=output_indices;}
        Vector low{1e30,1e30,1e30},high{-1e30,-1e30,-1e30};
        for(const auto& v:vertices) for(unsigned a=0;a<3;++a) {
            if(!std::isfinite(v.position[a]) || std::abs(v.position[a])>1e7) return false;
            low[a]=std::min(low[a],double(v.position[a]));high[a]=std::max(high[a],double(v.position[a]));
        }
        for(unsigned a=0;a<3;++a) mesh.centre[a]=(low[a]+high[a])/2;
        mesh.extent={high[0]-low[0],high[1]-low[1],high[2]-low[2]};
        mesh.radius=length({high[0]-low[0],high[1]-low[1],high[2]-low[2]})/2;
        if(!refresh && indices.size()>=24) {
            mesh.shell.reserve(indices.size());
            for(const auto index:indices) {const auto* p=vertices[index].position;mesh.shell.push_back({p[0],p[1],p[2]});}
        }
        remixapi_MeshInfoSurfaceTriangles surface{};
        surface.vertices_values=vertices.data();surface.vertices_count=vertices.size();
        surface.indices_values=indices.data();surface.indices_count=indices.size();
        surface.material=reinterpret_cast<remixapi_MaterialHandle>(mesh.material);
        remixapi_MeshInfoRefreshGeometryEXT again{};again.sType=REMIXAPI_STRUCT_TYPE_MESH_INFO_REFRESH_GEOMETRY_EXT;
        remixapi_MeshInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_MESH_INFO;info.hash=mesh.hash;info.pNext=refresh?&again:nullptr;
        info.surfaces_values=&surface;info.surfaces_count=1;
        // Scenery is named by geometry and texture alone, so a mod's mesh_<key> survives changes to the settings.
        remixapi_AssetKeyEXT asset{};
        if(mesh.key) {asset.sType=REMIXAPI_STRUCT_TYPE_ASSET_KEY_EXT;asset.pNext=info.pNext;asset.key=mesh.key;info.pNext=&asset;}
        uploaded_vertices=vertices;uploaded_indices=indices;
        remixapi_MeshHandle handle=nullptr;
        // The batched call leaves a mesh that exists as it was, whatever it is asked.
        const auto create=api.CreateMeshBatched && !refresh?api.CreateMeshBatched:api.CreateMesh;
        const auto code=create(&info,&handle);check(code,"CreateMesh");++created;
        return code==REMIXAPI_ERROR_CODE_SUCCESS;
    }

    void skip(const RemixDraw& draw,Kind kind,const char* reason) {
        ++skipped;if(recording()) record(draw,kind,reason,nullptr,nullptr,0);
        else if(!dump.empty()) first_time(draw,kind,reason);
    }
    // Diagnostics: each kind of draw that is left out, the first time it is met.
    std::unordered_set<std::uint64_t> met;
    void first_time(const RemixDraw& draw,Kind kind,const char* reason) {
        auto key=mix(hash_bytes(unsigned(kind),std::as_bytes(std::span(reason,std::strlen(reason)))),std::uint64_t(draw.program_id)<<32|draw.state.primitive);
        std::string pictures;
        for(const auto& t:draw.textures) if(t.data) {key=mix(key,t.serial);pictures+=std::format(" {}x{}",t.data->width,t.data->height);}
        key=mix(key,std::uint64_t(draw.count)<<32|draw.indices.size());
        if(met.size()>4000 || !met.insert(key).second) return;
        std::vector<std::string> lines;lines.swap(dump_lines);record(draw,kind,reason,nullptr,nullptr,0);
        std::string first;
        if(draw.program) first=std::format(" first={:08X}",normalize_vertex_program(*draw.program).tokens[0][1]);
        for(const auto& line:dump_lines) note("first"+first+pictures+" "+line);
        dump_lines.swap(lines);
    }
    // Diagnostics: "key=value" lines beside the dump file apply while the game runs.
    std::filesystem::file_time_type live_time{};
    void live_settings() {
        if(dump.empty() || frame%30) return;
        auto path=dump;path.replace_extension(".live");std::error_code error;
        const auto time=std::filesystem::last_write_time(path,error);if(error || time==live_time) return;
        live_time=time;std::ifstream file(path);std::string line;
        while(std::getline(file,line)) {
            while(!line.empty() && line.back()<=' ') line.pop_back();
            const auto split=line.find('=');if(split==std::string::npos) continue;
            if(line.starts_with("b2.")) {
                float value=1;std::from_chars(line.data()+split+1,line.data()+line.size(),value);note("live "+line);
                if(line.starts_with("b2.lamps")) lamp_gain=value;else if(line.starts_with("b2.vehicles")) vehicle_gain=value;
                continue;
            }
            note("live "+line);variables.erase(line.substr(0,split));variable(line.substr(0,split),line.substr(split+1));
        }
    }
    bool recording() const {return !dump.empty() && frame%600==300;}
    void record(const RemixDraw& draw,Kind kind,const char* result,const Texture* texture,const Mesh* mesh,std::uint32_t categories) {
        const auto& s=draw.state;const auto& c=draw.constants;
        if(is_car(kind)) dump_lines.push_back(std::format("part w={:.1f} mesh={:016X} size={:.2f}x{:.2f}x{:.2f} at {:.2f},{:.2f},{:.2f} env={:08X}/{:08X} spec={:08X}/{:08X} f2={:08X} uv9={:X} c110={:.2f},{:.2f},{:.2f},{:.2f} c111={:.2f},{:.2f},{:.2f},{:.2f}",
            c[99][3],mesh?mesh->hash:0,mesh?mesh->extent[0]:0,mesh?mesh->extent[1]:0,mesh?mesh->extent[2]:0,mesh?mesh->centre[0]:0,mesh?mesh->centre[1]:0,mesh?mesh->centre[2]:0,
            s.factor0[0],s.factor1[0],s.factor0[3],s.factor1[3],s.factor0[2],draw.layout[9].format,c[110][0],c[110][1],c[110][2],c[110][3],c[111][0],c[111][1],c[111][2],c[111][3]));
        dump_lines.push_back(std::format("{} {} prim={} n={}/{} tex={}x{} a={:.2f}/{:.2f} modes={:X},{:X},{:X},{:X} blend={} {:X},{:X},{:X} at={} {:X}:{} zt={} zw={} cull={}:{:X}:{} po={} fog={} cov={:016X} cat={:X} mesh={:016X} r={:.1f} c=({:.1f},{:.1f},{:.1f}) c100=({:.2f},{:.2f},{:.2f},{:.2f}) c104=({:.2f},{:.2f},{:.2f},{:.2f}) c107=({:.2f},{:.2f},{:.2f},{:.2f}) c108=({:.2f},{:.2f},{:.2f},{:.2f}) v3={:X} v2={:X} comb={:X} ao={:X} ci={:08X}:{:08X}:{:08X}:{:08X},{:08X}:{:08X}:{:08X}:{:08X} fi={:08X},{:08X}",
            kind_name(kind),result,s.primitive,draw.count,draw.indices.size(),texture?texture->width:0,texture?texture->height:0,texture?texture->transparent:0,texture?texture->soft:0,
            s.texture_modes[0],s.texture_modes[1],s.texture_modes[2],s.texture_modes[3],s.blend,s.blend_source,s.blend_destination,s.blend_equation,s.alpha_test,s.alpha_function,s.alpha_reference,
            s.depth_test,s.depth_write,s.cull,s.cull_face,s.front_ccw,s.polygon_offset,s.fog_enable,s.coverage,categories,mesh?mesh->hash:0,mesh?mesh->radius:0,
            mesh?mesh->centre[0]:0,mesh?mesh->centre[1]:0,mesh?mesh->centre[2]:0,
            c[100][0],c[100][1],c[100][2],c[100][3],c[104][0],c[104][1],c[104][2],c[104][3],c[107][0],c[107][1],c[107][2],c[107][3],c[108][0],c[108][1],c[108][2],c[108][3],
            draw.layout[3].stream<16?draw.layout[3].format:0,draw.layout[2].stream<16?draw.layout[2].format:0,s.combiner_control,s.alpha_outputs[0],s.color_inputs[0],s.color_inputs[1],s.color_inputs[2],s.color_inputs[3],s.alpha_inputs[0],s.alpha_inputs[1],s.alpha_inputs[2],s.alpha_inputs[3],s.final_inputs[0],s.final_inputs[1]));
    }

    void draw(const RemixDraw& draw) {
        const auto& state=draw.state;const auto& constants=draw.constants;
        ProgramClass program{Kind::fixed};
        if(draw.program) {
            auto found=programs.find(draw.program_id);
            if(found==programs.end()) found=programs.emplace(draw.program_id,classify(*draw.program)).first;
            program=found->second;
        }
        const auto kind=program.kind;
        if(kind==Kind::screen) {
            if(recording() && state.depth_test && draw.layout[0].stream<16) {
                const auto& stream=draw.streams[draw.layout[0].stream];std::string sample;
                for(unsigned v=0;v<std::min(draw.count,4U);++v) {
                    const auto at=std::size_t(v)*stream.stride+draw.layout[0].offset;if(at+format_bytes(draw.layout[0].format)>stream.bytes.size()) break;
                    const auto p=decode(stream.bytes.data()+at,draw.layout[0].format);sample+=std::format(" ({:.3f},{:.3f},{:.6f},{:.5f})",p[0],p[1],p[2],p[3]);
                }
                note(std::format("  screen format={:X}{}",draw.layout[0].format,sample));record(draw,kind,"screen",nullptr,nullptr,0);
            }
            if(!dump.empty() && (state.depth_test || state.primitive!=8)) first_time(draw,kind,"screen");
            // Quads, or a strip of them joined by repeated corners, as the names over rivals are.
            const bool strip=state.primitive==6 && draw.count%6==4;
            if((state.primitive==8 || strip) && state.depth_test && !state.depth_write && state.blend && state.blend_equation==0x8006) draw_sprites(draw);
            return;
        }
        if(kind==Kind::unknown) {skip(draw,kind,"unknown-program");return;}
        if(!(state.color_mask&0x010101)) {skip(draw,kind,"no-colour");return;}
        // Lamp posts and overhead wires are lines, which have no body to trace.
        const bool lines=state.primitive==2 || state.primitive==4;
        if(state.primitive==3 || (lines && kind!=Kind::prelit)) {skip(draw,kind,"lines");return;}
        if((state.primitive==1)!=(kind==Kind::points) && kind!=Kind::fixed) {skip(draw,kind,"primitive");return;}
        if(state.primitive==1 && kind==Kind::fixed) {skip(draw,kind,"fixed-points");return;}
        if(state.cull && state.cull_face==0x408) return;
        if(state.coverage!=UINT64_MAX && std::popcount(state.coverage)<32) {skip(draw,kind,"fading-out");return;}
        if(draw.layout[0].stream>=16) {skip(draw,kind,"no-position");return;}

        std::array<float,4> rectangle{constants[58][0],constants[58][1],constants[59][0],constants[59][1]};
        if(kind==Kind::fixed) {
            // Without a vertex program the transform itself holds the middle of the
            // view. Put it back, or these draws look like another viewport.
            const Vector w{constants[3][0],constants[3][1],constants[3][2]};
            if(const auto scale=dot(w,w);scale>1e-12) for(unsigned i=0;i<2;++i)
                rectangle[2+i]+=float(dot(Vector{constants[i][0],constants[i][1],constants[i][2]},w)/scale);
        }
        auto seen=std::ranges::find_if(ports,[&](const Port& known) {
            for(unsigned i=0;i<4;++i) if(std::abs(rectangle[i]-known.rectangle[i])>1.5f) return false;
            return true;
        });
        if(seen==ports.end()) {
            if(ports.size()>=64) {skip(draw,kind,"viewports");return;}
            ports.push_back({rectangle});seen=std::prev(ports.end());
        }
        const auto port=unsigned(seen-ports.begin());if(kind!=Kind::fixed && state.depth_test) last_port=port;
        if(state.depth_test) {++depth_draws;++seen->draws;}

        Alpha alpha=Alpha::opaque;
        if(state.blend) {
            if(state.blend_equation!=0x8006) {skip(draw,kind,"subtractive");return;}
            if(state.blend_destination==1) {if(state.blend_source) alpha=Alpha::additive;else {skip(draw,kind,"no-output");return;}}
            else if(state.blend_source==1 && state.blend_destination==0) alpha=Alpha::opaque;
            else if(state.blend_source==0 || state.blend_source==0x306 || state.blend_source==0x307) {skip(draw,kind,"multiply");return;}
            else if(state.blend_source==0x304 || state.blend_source==0x305) {skip(draw,kind,"destination-alpha");return;}
            else alpha=Alpha::blend;
        }
        // The first ordinary 2D texture is the surface colour; later stages are
        // detail, environment or framebuffer inputs that ray tracing replaces.
        Texture* albedo=nullptr;unsigned stage=0;
        if(program.uv || kind==Kind::points) for(;stage<4;++stage) if(draw.textures[stage].data) {albedo=texture(draw.textures[stage]);break;}
        if(kind==Kind::points && alpha==Alpha::opaque && !albedo) {skip(draw,kind,"opaque-points");return;}

        if(draw.indices.size()>200000) return;
        std::uint32_t low=0,high=draw.count-1;
        if(!draw.indices.empty()) {
            const auto [minimum,maximum]=std::ranges::minmax_element(draw.indices);low=*minimum;high=*maximum;
            if(high>=draw.count) return;
        }
        const auto attribute=[&](unsigned index,std::uint32_t vertex) {
            const auto& a=draw.layout[index];
            if(a.stream>=16) return draw.current.attributes[index];
            const auto& stream=draw.streams[a.stream];
            const auto offset=std::size_t(vertex)*stream.stride+a.offset;
            if(offset+format_bytes(a.format)>stream.bytes.size()) return Float4{0,0,0,1};
            return decode(stream.bytes.data()+offset,a.format);
        };
        if(kind==Kind::points) {draw_points(draw,alpha,albedo,stage,attribute,port);return;}

        const auto position_format=draw.layout[0].format;
        if(((position_format>>4)&15)<3) {skip(draw,kind,"2d-position");return;}

        float constant_alpha=-1;
        if(program.alpha_constant>=0) constant_alpha=is_car(kind)?std::clamp(constants[108][3]+constants[107][3],0.f,1.f):
            std::clamp(constants[std::size_t(program.alpha_constant)][3],0.f,1.f);
        else if(program.alpha_constant==-2) constant_alpha=1;
        // Distant scenery fades between levels of detail. A path traced object is
        // there or not, so it changes over half way and stays the same solid mesh.
        if((kind==Kind::prelit || kind==Kind::lit) && state.depth_write && constant_alpha>=0) {
            if(constant_alpha<.5f) {skip(draw,kind,"fading-out");return;}
            constant_alpha=1;
        }
        // So do cars, between 150 and 250 metres away. Half faded, a body would pass for a
        // window, which has no paint. Windows themselves are always half clear.
        if(is_car(kind) && constant_alpha>=0 && constant_alpha<.98f &&
            constants[96][3]*constants[96][3]+constants[97][3]*constants[97][3]*.6f+constants[99][3]*constants[99][3]>120.f*120) {
            if(constant_alpha<(albedo?.5f:.28f)) {skip(draw,kind,"fading-out");return;}
            constant_alpha=albedo?1:constant_alpha>.55f?.6f:.5f;
        }
        const bool faded=constant_alpha>=0 && constant_alpha<.98f;
        if(constant_alpha>=0 && constant_alpha<.02f && alpha!=Alpha::opaque) {skip(draw,kind,"invisible");return;}

        // In the rain the game swaps its road textures for others ("APT_Road_LaneWET"),
        // whose alpha is a map of puddles: about two thirds there, and full elsewhere.
        // It draws streaks of light first and then this road over them. A traced road
        // is solid, reflects by itself, and has nothing below to show.
        const bool bare=alpha==Alpha::blend && kind==Kind::prelit && state.depth_write && albedo && albedo->alpha && albedo->transparent<.02f &&
            level_ground(draw,attribute) && (airport() || full_alpha(draw,attribute));
        if(bare) alpha=Alpha::opaque;
        // RenderWare leaves blending on for any texture with an alpha channel.
        // Only genuinely soft surfaces stay blended; the rest become cutouts.
        const bool vertex_alpha=constant_alpha<0 && draw.layout[3].stream<16;
        Blend blend;blend.textured=albedo!=nullptr;
        blend.source=vulkan_factor(state.blend_source);blend.destination=vulkan_factor(state.blend_destination);
        if(constant_alpha>=0) {blend.uniform=true;blend.opacity=std::uint8_t(std::lround(constant_alpha*255));}
        // Street lamps, gantries and sign posts share a texture that is about half
        // transparent all over and has no holes: alpha 137, tested against 140. The
        // original multiplies it by four first, so that they are solid.
        const auto shift=state.alpha_outputs[std::clamp(state.combiner_control&15,1U,8U)-1]>>15&7;const auto alpha_scale=shift==2?2U:shift==4?4U:1U;
        const bool prop=constant_alpha>=0 && (kind==Kind::prelit || kind==Kind::lit) && state.depth_write;
        const bool whole=prop && !faded && alpha!=Alpha::additive && albedo && albedo->alpha && albedo->transparent<.02f;
        if(whole) alpha=Alpha::opaque;
        else if(alpha==Alpha::blend && !faded && !vertex_alpha) {
            if(!albedo || !albedo->alpha) alpha=Alpha::opaque;
            else if(state.depth_write && albedo->transparent>.02f && albedo->soft<.35f) alpha=Alpha::cutout;
        } else if(alpha==Alpha::blend && vertex_alpha && state.depth_write && albedo && albedo->transparent>.02f && albedo->soft<.35f) alpha=Alpha::cutout;
        if(alpha==Alpha::opaque && !bare && !whole && state.alpha_test && albedo && albedo->alpha) alpha=Alpha::cutout;
        if(alpha==Alpha::cutout) {
            blend.test=true;blend.compare=6; // Greater or equal.
            blend.reference=std::uint8_t(state.alpha_test && state.alpha_function!=0x207?std::clamp(state.alpha_reference/alpha_scale,64U,160U):128U);
        } else if(alpha!=Alpha::opaque) {
            blend.blend=true;blend.modulate=alpha==Alpha::additive;
            if(state.alpha_test && state.alpha_function>=0x200 && state.alpha_function<0x207) {
                blend.test=true;blend.compare=state.alpha_function-0x200;blend.reference=std::uint8_t(std::min(state.alpha_reference,255U));
            }
        }
        Surface surface=Surface::world;
        if(is_car(kind)) surface=alpha==Alpha::blend && (!albedo || !albedo->alpha || faded)?Surface::glass:car_surface(draw,albedo);
        // Wheels are the only such objects with a texture this large.
        else if(kind==Kind::lit && alpha==Alpha::opaque && albedo && albedo->width==512 && albedo->height>=256) surface=Surface::rim;
        else if(kind==Kind::road) surface=Surface::road;
        else if(kind==Kind::water) surface=std::abs(constants[189][0])+std::abs(constants[189][1])>1e-6f?Surface::water:dull_ground(draw,attribute)?Surface::dull:Surface::glossy; // Only water scrolls.
        else if(kind==Kind::reflective) surface=Surface::reflective;
        else if(alpha==Alpha::cutout) surface=Surface::foliage;
        // Only the airport's are wet textures. Elsewhere a bare road is dry asphalt with the usual specular map;
        // in the rain it turns damp below, like the other roads.
        else if(bare) surface=!airport()?Surface::glossy:options.airport_shine?Surface::wet:Surface::dull;
        else if(alpha==Alpha::blend && kind==Kind::prelit && dull_ground(draw,attribute)) surface=Surface::dull; // Paint on a dull road.
        if(alpha==Alpha::additive) surface=Surface::additive;
        // Only the airport has wet textures. Elsewhere the dry road gets a film of water.
        if(race.rain && options.wet_roads && !airport() && alpha==Alpha::opaque && (surface==Surface::glossy || surface==Surface::road) && level_ground(draw,attribute)) surface=Surface::damp;
        // The start, finish and checkpoint signs are the only textured solids drawn
        // without a vertex program and without fog.
        if(kind==Kind::fixed && albedo && state.depth_write && !state.fog_enable && surface!=Surface::additive) {
            if(!options.markers) return;
            surface=Surface::sign;
        }
        if(is_car(kind) && albedo) for(unsigned a=0;a<3;++a) ambient[a]=std::max(ambient[a],constants[108][a]);
        if((surface==Surface::paint || surface==Surface::traffic_paint || surface==Surface::rim) && albedo) car_finish(*albedo,surface,*draw.textures[stage].data);
        float paleness=0;
        if((surface==Surface::paint || surface==Surface::traffic_paint) && albedo) {
            const auto color=body_color(constants);constexpr std::array<float,3> weight{.2126f,.7152f,.0722f};
            for(unsigned a=0;a<3;++a) paleness+=weight[a]*albedo->paint_color[a]*std::pow(color[a],2.2f);
            paleness=std::round(std::clamp(paleness,0.f,1.f)*16)/16; // In steps, so that a car keeps its material.
        }
        const auto address=stage<4?state.texture_address[stage]:0x0101U;
        // Tunnel lamps, lit windows and the like: the original adds a constant to the
        // lit texture where its alpha allows, so this part shines in the dark.
        const bool shines=options.fixtures && kind==Kind::prelit && alpha==Alpha::opaque && albedo && surface==Surface::world && (state.combiner_control&15)==2 &&
            state.color_inputs[0]==0xC4C80000 && state.color_inputs[1]==0xC1D820CC;
        Lit* lit=nullptr;float shine=0;
        if(shines) {
            const auto added=state.factor0[state.combiner_control&0x1000?1:0];const auto peak=std::max({added>>16&255,added>>8&255,added&255});
            if(recording()) note(std::format("  shining {}x{} {:016X} added={:08X}",albedo->width,albedo->height,albedo->hash,added));
            if(peak>=16) {shine=std::round(float(peak)/16)/16;lit=painted_lamps(*albedo,*draw.textures[stage].data);}
        }
        const float glow=lit && lit->picture?(lit->crisp && lit->lamps?lamp_glow():lens_strength()*(lit->crisp?3:1))*shine:0;
        const auto material_hash=material(surface,albedo,address,surface==Surface::glass?(constant_alpha>=0?constant_alpha:.5f):surface==Surface::sign?sign_strength():paleness,
            lit?lit->picture:0,glow);
        if(!material_hash) {skip(draw,kind,"material");return;}
        if(options.export_assets && albedo && scenery(surface)) {
            census_track=race.track;
            count(*albedo,kind,surface,alpha,level_ground(draw,attribute),shines,alpha==Alpha::blend && kind==Kind::prelit && state.depth_test && !lines);
            if(glow>0) census[albedo->hash].lit.try_emplace(lit_key(albedo->hash,glow),glow,lit->lamps);
        }

        // Identify geometry by content, so a mesh keeps its handle wherever the
        // game streams it, and by its place in memory once it is seen to deform.
        // content starts as the geometry alone, and takes in the material at the end.
        auto content=mix(mix(0x6E05,unsigned(kind)),state.primitive);
        auto place=mix(mix(mix(content,material_hash),draw.count),draw.indices.size());
        for(unsigned i=0;i<16;++i) {
            if(draw.layout[i].stream>=16) continue;
            content=mix(content,std::uint64_t(i)<<32|draw.layout[i].offset<<8|draw.layout[i].format);
        }
        for(unsigned i=0;i<draw.streams.size();++i) {
            const auto& stream=draw.streams[i];const auto begin=std::min(std::size_t(low)*stream.stride,stream.bytes.size());
            const auto end=std::min(std::size_t(high+1)*stream.stride,stream.bytes.size());
            content=mix(hash_bytes(content,stream.bytes.subspan(begin,end-begin)),stream.stride);
            place=mix(place,std::uint64_t(i<draw.addresses.size()?draw.addresses[i]:0)<<16|stream.stride);
        }
        // The runtime expects clockwise front faces, also where nothing is culled.
        const bool flip=state.cull?state.front_ccw!=(state.cull_face==0x404):state.front_ccw;
        const auto index_hash=hash_bytes(flip,std::as_bytes(draw.indices));
        content=mix(content,index_hash);place=mix(place,index_hash);
        if(kind==Kind::car_morph) content=mix(content,std::bit_cast<std::uint32_t>(constants[111][3]));
        if(kind==Kind::car_morph_local) content=hash_bytes(content,std::as_bytes(std::span(constants[111])));
        if(program.uv_scroll) {content=hash_bytes(content,std::as_bytes(std::span(constants[189]).first(2)));}
        const auto occurrence=occurrences[place]++;
        const auto geometry=content;
        place=handle_hash(mix(place,0xD15C0000ULL+occurrence));content=handle_hash(mix(content,material_hash));

        auto& slot=slots[place];
        if(slot.content && slot.content!=content && slot.last_used+2>=frame) slot.changes+=4;
        else if(slot.changes) --slot.changes;
        if(slot.changes>=8) slot.dynamic=true;
        const bool unchanged=slot.content==content;slot.content=content;slot.last_used=frame;
        Mesh* mesh=nullptr;bool refresh=false,made=false;
        if(!slot.dynamic) {
            if(auto found=meshes.find(content);found!=meshes.end()) mesh=&found->second;
        } else if(auto found=meshes.find(place);found!=meshes.end()) {
            mesh=&found->second;refresh=!unchanged;
        }
        // A mesh made before the export was switched on is sent once more, to be written.
        if(mesh && options.export_assets && mesh->key && !exported_meshes.contains(mesh->key)) refresh=true;
        if(!mesh || refresh) {
            triangles(state.primitive,draw.count,draw.indices,flip,triangle_indices);
            for(auto& index:triangle_indices) index-=low;
            decoded.assign(high-low+1,{});
            const bool normals=draw.layout[2].stream<16 && (((draw.layout[2].format>>4)&15)>=3 || draw.layout[2].format==0x16);
            for(std::uint32_t i=low;i<=high;++i) {
                auto position=attribute(0,i);Float4 normal=normals?attribute(2,i):Float4{0,1,0,0};
                if(kind==Kind::car_morph || kind==Kind::car_morph_local) {
                    const auto target=attribute(12,i),bent=attribute(11,i);auto factor=constants[111][3];
                    if(kind==Kind::car_morph_local) {
                        const auto limits=attribute(9,i);const auto range=constants[111][3];float squared=0;
                        for(unsigned a=0;a<3;++a) {const auto d=position[a]-constants[111][a];squared+=d*d;}
                        factor=range!=0?std::min(std::max((range-squared)/range,limits[2]),limits[3]):limits[2];
                    }
                    for(unsigned a=0;a<3;++a) {position[a]+=(target[a]-position[a])*factor;normal[a]+=(bent[a]-normal[a])*factor;}
                }
                auto& vertex=decoded[i-low];
                const auto unit=normalized({normal[0]*mirror_x,normal[1],normal[2]});
                for(unsigned a=0;a<3;++a) {vertex.position[a]=a?position[a]:float(position[a]*mirror_x);vertex.normal[a]=float(unit[a]);}
                if(program.uv) {
                    const auto uv=attribute(9,i);vertex.texcoord[0]=uv[0];vertex.texcoord[1]=uv[1];
                    if(program.uv_scroll) {vertex.texcoord[0]+=constants[189][0];vertex.texcoord[1]+=constants[189][1];}
                }
                // Cars carry their colour per instance. What is left of it here is the original light.
                auto color=kind==Kind::lit || is_car(kind)?Float4{1,1,1,1}:attribute(3,i);
                if(constant_alpha>=0) color[3]=1; // The instance carries it.
                vertex.color=pack_color(color);
            }
            if(recording() && normals) {
                unsigned along=0,against=0;
                for(std::size_t i=0;i+2<triangle_indices.size();i+=3) {
                    std::array<Vector,3> p;Vector n{};
                    for(unsigned j=0;j<3;++j) {
                        const auto& v=decoded[triangle_indices[i+j]];p[j]={v.position[0],v.position[1],v.position[2]};
                        for(unsigned a=0;a<3;++a) n[a]+=v.normal[a];
                    }
                    const auto side=dot(cross({p[1][0]-p[0][0],p[1][1]-p[0][1],p[1][2]-p[0][2]},{p[2][0]-p[0][0],p[2][1]-p[0][1],p[2][2]-p[0][2]}),n);
                    if(side>0) ++along;else if(side<0) ++against;
                }
                note(std::format("winding {} cull={} ccw={} face={:X} flip={} along={} against={}",kind_name(kind),state.cull,state.front_ccw,state.cull_face,flip,along,against));
            }
            if(lines) solid_lines(state.primitive,draw.count,draw.indices,low);
            const auto hash=slot.dynamic?place:content;
            Mesh candidate=mesh?*mesh:Mesh{hash,material_hash,frame};
            // A changed topology cannot be refreshed in place.
            if(refresh && (slot.vertices!=decoded.size() || slot.indices!=triangle_indices.size())) {
                release_fixed([&](const Fixed& i) {return i.mesh->hash==hash;});
                api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(hash));refresh=false;
            }
            candidate.lasting=!slot.dynamic && !slot.changes && !program.uv_scroll && kind!=Kind::fixed && kind!=Kind::car_morph && kind!=Kind::car_morph_local;candidate.track=race.track;
            candidate.key=albedo && scenery(surface) && !slot.dynamic && !lines?handle_hash(mix(mix(geometry,albedo->hash),0x3E5A)):0;
            if(!upload(candidate,normals,refresh)) {skip(draw,kind,"geometry");return;}
            if(options.export_assets && albedo && candidate.key) {export_texture(*draw.textures[stage].data,*albedo);export_mesh(candidate,*albedo);}
            slot.vertices=decoded.size();slot.indices=triangle_indices.size();
            candidate.faces.reset();candidate.lies=false;candidate.tests=0;candidate.fixtures.reset();
            if(normals && facing_votes<4000 && facing_votes>-4000) count_facing();
            if(lit && lit->lamps && !slot.dynamic) candidate.fixtures=find_fixtures(*lit,address);
            if(!slot.dynamic && !lines && state.depth_test && (alpha==Alpha::blend?kind==Kind::prelit:alpha==Alpha::opaque && state.depth_write && !is_car(kind) && kind!=Kind::lit)) {
                auto faces=std::make_shared<std::vector<std::array<float,3>>>();faces->reserve(triangle_indices.size());
                for(const auto index:triangle_indices) {const auto* p=decoded[index].position;faces->push_back({p[0],p[1],p[2]});}
                candidate.faces=std::move(faces);
            }
            mesh=&(meshes[hash]=candidate);made=true;
            if(is_car(kind) && albedo && surface!=Surface::glass && alpha!=Alpha::additive && !slot.dynamic && !slot.changes) keep_part(hash,*albedo,*draw.textures[stage].data);
        }
        mesh->last_used=frame;

        Instance instance;instance.mesh=mesh;instance.kind=kind;instance.blend=blend;instance.port=port;
        instance.two_sided=!state.cull || lines || surface==Surface::foliage;instance.opaque=alpha==Alpha::opaque || alpha==Alpha::cutout;
        instance.depth_write=state.depth_write;instance.depth_test=state.depth_test;instance.order=std::uint32_t(instances.size());
        if(kind==Kind::fixed) instance.object=rows(constants,8);
        else {
            instance.clip=true;instance.object=rows(constants,96);
            for(unsigned j=0;j<4;++j) instance.object.m[2][j]=constants[99][j];
            const auto x=length(instance.object.row(0)),y=length(instance.object.row(1)),w=length(instance.object.row(2));
            if(!(w>1e-8) || !(x>0) || !(y>0)) {skip(draw,kind,"transform");return;}
            if(state.depth_test) {
                ports[port].lenses.emplace_back(x/w,y/w);
                if(!ports[port].clip_depth) {
                    const Vector z{constants[98][0],constants[98][1],constants[98][2]};
                    const auto a=dot(z,instance.object.row(2))/(w*w);ports[port].clip_depth={a,constants[98][3]-a*constants[99][3]};
                }
            }
        }
        if(!instance.object.finite()) {skip(draw,kind,"transform");return;}
        if(is_car(kind)) {
            if(surface!=Surface::glass) {
                auto color=body_color(constants);color[3]=constant_alpha>=0?constant_alpha:1;
                instance.blend.tint=pack_color(color);instance.blend.tinted=true;
            }
            instance.world=rows(constants,100);instance.has_world=instance.world.finite() && std::abs(instance.world.determinant())>1e-9;
            instance.sun={-constants[104][0],-constants[104][1],-constants[104][2]};instance.has_sun=length(instance.sun)>.1;
        }
        // A background dome is drawn before the scene, or without writing depth.
        instance.sky=instance.opaque && !state.depth_write && !state.polygon_offset && !lines;
        if(instance.opaque && state.depth_write) depth_written=true;
        if(surface==Surface::additive && !state.depth_write) instance.categories|=REMIXAPI_INSTANCE_CATEGORY_BIT_PARTICLE;
        if(alpha==Alpha::opaque)
            if(const auto found=materials.find(material_hash);found!=materials.end() && found->second.hex) instance.categories|=REMIXAPI_INSTANCE_CATEGORY_BIT_HEX_TILING;
        if(alpha!=Alpha::opaque && alpha!=Alpha::additive && (state.polygon_offset || (kind==Kind::road && !state.depth_write)))
            instance.categories|=REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_STATIC;
        // Road arrows and lettering, and whatever else lies on something solid, are
        // blended into the surface below. That is settled once the frame is complete.
        instance.layer=alpha==Alpha::blend && kind==Kind::prelit && state.depth_test && !lines;
        if(instance.layer && !state.depth_write && level_ground(draw,attribute)) mesh->lies=true;
        if(recording() && made) note(std::format("  created {} dynamic={} refresh={} changes={} alpha={:.2f} scroll={}",kind_name(kind),slot.dynamic,refresh,slot.changes,constant_alpha,program.uv_scroll));
        find_part(instance,draw,geometry,index_hash,low,high,attribute);if(instance.part>=0 && albedo) instance.sheet=albedo->key;
        if(recording()) record(draw,kind,bare?"bare":alpha==Alpha::opaque?"opaque":alpha==Alpha::cutout?"cutout":alpha==Alpha::blend?"blend":"additive",albedo,mesh,instance.categories);
        instances.push_back(std::move(instance));
    }
    // Remastered bodies -------------------------------------------------------
    std::unique_ptr<RemixCars> bodies;
    struct Shape {int part=-1;std::shared_ptr<const std::vector<std::array<float,3>>> points;std::uint64_t last_used=0;};
    std::unordered_map<std::uint64_t,Shape> shapes;           // By geometry.
    std::unordered_map<std::uint64_t,int> outlines;           // Triangles and counts of parts once seen undamaged.
    struct Racer {unsigned id=0;Vector place{},step{};std::uint64_t seen=0;};std::vector<Racer> racers;unsigned next_racer=1;
    std::size_t cars_shown=0;
    unsigned remakes() const {return unsigned(options.roadster)|unsigned(options.car_set)<<8|unsigned(options.coupe)<<9;}
    // The choice whose outlines are in use. A new one starts with the next frame; until then a part must not be
    // remembered under it, or the car would keep its original body.
    unsigned chosen_remakes=0;
    // Which part of a remastered car a draw belongs to, and where its points are now.
    template<class Attribute> void find_part(Instance& instance,const RemixDraw& draw,std::uint64_t geometry,std::uint64_t index_hash,std::uint32_t low,std::uint32_t high,const Attribute& attribute) {
        const auto kind=instance.kind;if(!chosen_remakes || !bodies || !(is_car(kind) || kind==Kind::lit) || !bodies->plausible(high-low+1)) return;
        const auto key=mix(geometry,chosen_remakes);auto found=shapes.find(key);
        if(found==shapes.end()) {
            const auto& constants=draw.constants;const auto count=high-low+1;
            std::vector<std::array<float,3>> rest(count),now;
            for(std::uint32_t i=0;i<count;++i) {const auto p=attribute(0,low+i);rest[i]={p[0],p[1],p[2]};}
            Shape shape;const auto outline=mix(mix(index_hash,count),draw.indices.size()^std::uint64_t(chosen_remakes)<<40);
            shape.part=bodies->recognise(rest);
            if(shape.part>=0) outlines[outline]=shape.part;
            // Dents may also be written into the points themselves.
            else if(const auto known=outlines.find(outline);is_car(kind) && known!=outlines.end()) shape.part=known->second;
            if(shape.part>=0 && is_car(kind)) {
                now=std::move(rest);
                if(kind!=Kind::car) for(std::uint32_t i=0;i<count;++i) {
                    const auto target=attribute(12,low+i);auto factor=constants[111][3];auto& p=now[i];
                    if(kind==Kind::car_morph_local) {
                        const auto limits=attribute(9,low+i);const auto range=constants[111][3];float squared=0;
                        for(unsigned a=0;a<3;++a) {const auto d=p[a]-constants[111][a];squared+=d*d;}
                        factor=range!=0?std::min(std::max((range-squared)/range,limits[2]),limits[3]):limits[2];
                    }
                    for(unsigned a=0;a<3;++a) p[a]+=(target[a]-p[a])*factor;
                }
                shape.points=std::make_shared<const std::vector<std::array<float,3>>>(std::move(now));
                if(!dump.empty() && first_shapes.insert(shape.part).second) note(std::format("remastered car: part {} recognised, {} points, {}",shape.part,count,kind_name(kind)));
            }
            found=shapes.emplace(key,std::move(shape)).first;
        }
        found->second.last_used=frame;instance.part=found->second.part;instance.shape=found->second.points;instance.shape_id=key;
    }
    std::unordered_set<int> first_shapes;
    // The game draws a car's body first, then what hangs on it, its wheels last.
    std::vector<RemixCars::Car> replaced_cars;unsigned lamp_covers=0;
    // The GT-R lights the road from its own lamps: what the game's lights of such a car become.
    std::vector<SceneLight> own_lights;                                     // Everything reported, with those lights moved.
    std::unordered_map<std::uint64_t,std::vector<Vector>> moved_glows;      // By light: the lamps its glows may move to.
    static int lamp_kind(LightKind kind) {return kind==LightKind::headlight?0:kind==LightKind::tail?1:kind==LightKind::brake?2:kind==LightKind::reverse?3:kind==LightKind::indicator?4:-1;}
    // Where a light sits on this car, if it belongs to it. The next car may be close, so each kind only counts at its own end.
    static std::optional<Vector> lamp_place(const Matrix& back,const SceneLight& light,int kind) {
        const auto p=back.point({light.position[0],light.position[1],light.position[2]});
        if(std::abs(p[0])>1.15 || std::abs(p[1])>1.4 || std::abs(p[2])>3.1 || (kind==0 && p[2]<0) || (kind>=1 && kind<=3 && p[2]>0)) return {};
        return p;
    }
    void move_lights() {
        own_lights.clear();moved_glows.clear();if(std::none_of(replaced_cars.begin(),replaced_cars.end(),[](const auto& c) {return RemixCars::own_lamps(c.model);})) return;
        std::vector<std::optional<Matrix>> backs;for(const auto& car:replaced_cars) {Matrix body;body.m=car.parts[0].world;backs.push_back(RemixCars::own_lamps(car.model)?inverse(body):std::optional<Matrix>{});}
        for(const auto& light:reported) {
            const int kind=lamp_kind(light.kind);bool moved=false;
            if(kind>=0 && kind!=3) for(std::size_t n=0;n<replaced_cars.size() && !moved;++n) {
                if(!backs[n]) continue;const auto place=lamp_place(*backs[n],light,kind);if(!place) continue;
                const auto& car=replaced_cars[n];Matrix body;body.m=car.parts[0].world;const auto lift=bodies->raised(car.id);const double side=(*place)[0]<0?-1:1;
                const auto lamps=RemixCars::lamps_of(car.model,kind);
                auto& glows=moved_glows[light.id];
                for(std::size_t i=0;i<lamps.size();++i) {
                    const auto& lamp=lamps[i];auto own=light;own.bulbs.clear();own.id=mix(light.id,0x67D0+i);own.radius=float(lamp.radius);own.level=light.level*float(lamp.share);
                    const auto at=body.point({side*lamp.x,lamp.y+lift,lamp.z}),way=normalized(body.direction({0,0,lamp.z<0?-1.:1.}));
                    for(unsigned a=0;a<3;++a) {own.position[a]=float(at[a]);own.direction[a]=float(way[a]);}
                    if(kind==1 || kind==2) {
                        own.color={1,.072f,.047f};                             // The red of these lamps.
                        if(car.model==RemixCars::gtr && i==2 && car.lamps&(side>0?16U:32U)) own.level=0;     // It is flashing amber.
                        if(i+1<lamps.size()) glows.push_back(at);
                    } else glows.push_back(at);
                    own_lights.push_back(std::move(own));
                }
                moved=true;
            }
            if(!moved) own_lights.push_back(light);
        }
        if(recording()) {
            note(std::format("GT-R lights: {} of the game's lights became {}",moved_glows.size(),own_lights.size()-(reported.size()-moved_glows.size())));
            Matrix body;body.m=replaced_cars[0].parts[0].world;
            if(backs[0]) for(const auto& light:reported) if(const int kind=lamp_kind(light.kind);kind>=0) if(const auto p=lamp_place(*backs[0],light,kind))
                note(std::format("  game's lamp kind={} lit={} at left {:.3f} up {:.3f} ahead {:.3f} bulbs={}",kind,light.lit,(*p)[0],(*p)[1],(*p)[2],light.bulbs.size()));
        }
    }
    void find_cars() {
        replaced_cars.clear();own_lights.clear();moved_glows.clear();lamp_covers=0;cars_shown=0;std::erase_if(shapes,[&](const auto& i) {return i.second.last_used+240<frame;});std::erase_if(racers,[&](const Racer& r) {return r.seen+60<frame;});
        if(!remakes() || !bodies || !bodies->known()) return;
        auto& cars=replaced_cars;std::vector<Vector> places;
        for(auto& i:instances) {
            if(i.part<0 || i.sky || !i.world.finite()) continue;
            const auto model=RemixCars::model_of(i.part);
            // A car whose remake is still loading keeps its original parts, and so do those drawn after it.
            if(i.part%64==RemixCars::hull) {cars.emplace_back();cars.back().model=bodies->ready(model)?model:0;cars.back().sheet=i.sheet;places.push_back(i.world.translation());}
            if(cars.empty() || !cars.back().model) continue;
            const int role=bodies->role_in(cars.back().model,i.part);if(role<0) continue;
            if(bodies->is_wheel(i.part)) {
                const auto t=i.world.translation();const auto& p=places.back();if(length({t[0]-p[0],t[1]-p[1],t[2]-p[2]})>60) continue;
            }
            i.replaced=true;cars.back().parts.push_back({role,i.world.m,i.shape,i.shape_id,i.blend.tinted?i.blend.tint:0xFFFFFFFF});
        }
        for(std::size_t n=cars.size();n-->0;) if(!cars[n].model) {cars.erase(cars.begin()+std::ptrdiff_t(n));places.erase(places.begin()+std::ptrdiff_t(n));}
        // Lit lamps are pieces of their own, in another kind of draw, hung exactly where the body is.
        auto& covers=lamp_covers;
        for(auto& i:instances) {
            if(i.replaced || i.sky || is_car(i.kind) || i.mesh->radius>3 || !i.world.finite()) continue;
            for(const auto& car:cars) {
                Matrix body;body.m=car.parts[0].world;
                if(near_matrix(i.world,body,.01,.03)) {i.replaced=true;++covers;break;}
            }
        }
        const auto hour=current_hour();const bool dark=hour==Hour::night || hour==Hour::dusk;
        for(std::size_t n=0;n<cars.size();++n) {
            // The same car as in the last frame is the one nearest to where it was heading.
            const auto& place=places[n];Racer* best=nullptr;double nearest=6;
            for(auto& r:racers) {
                if(r.seen==frame) continue;
                const auto d=std::min(length({r.place[0]+r.step[0]-place[0],r.place[1]+r.step[1]-place[1],r.place[2]+r.step[2]-place[2]}),length({r.place[0]-place[0],r.place[1]-place[1],r.place[2]-place[2]}));
                if(d<nearest) {nearest=d;best=&r;}
            }
            if(!best) {racers.push_back({next_racer++,place,{},frame});best=&racers.back();}
            else {for(unsigned a=0;a<3;++a) best->step[a]=place[a]-best->place[a];best->place=place;best->seen=frame;}
            cars[n].id=best->id;
            Matrix body;body.m=cars[n].parts[0].world;const auto back=inverse(body);if(!back) continue;
            for(const auto& light:reported) {
                const int kind=lamp_kind(light.kind);
                if(kind<0 || !(light.lit || (dark && kind<2)) || light.level<=.5f) continue;
                if(const auto p=lamp_place(*back,light,kind)) cars[n].lamps|=kind<4?1U<<kind:(*p)[0]>0?16U:32U;
            }
        }
        move_lights();
    }
    void replace_cars() {
        const auto& cars=replaced_cars;if(cars.empty() || !bodies) return;
        RemixCars::Look look;look.frame=frame;look.glow=lens_strength()*.3;look.paint=options.paint;look.coat=options.coat;look.rain=race.rain;
        look.height=.085*(100-std::clamp(options.roadster_height,0,100))/100.*(options.roadster==2);look.lean=std::clamp(options.roadster_lean,0,100)/100.;
        bodies->draw(cars,look);cars_shown=cars.size();
        if(recording()) {
            std::string text;for(const auto& c:cars) text+=std::format(" car {} parts={} lamps={}",c.id,c.parts.size(),c.lamps);
            note(std::format("remastered cars: {}{} lamp covers hidden={}",cars.size(),text,lamp_covers));
        }
    }
    // The original reflects a cube map in the painted parts of a car, by a strength
    // it sets for each part. Traffic keeps it at any distance while path tracing (see
    // title_full_traffic); the first frames after switching over may still lack it.
    std::unordered_map<std::uint64_t,bool> painted;
    Surface car_surface(const RemixDraw& draw,const Texture* albedo) {
        auto part=mix(mix(mix(0xCA12,draw.count),draw.indices.size()),albedo?albedo->hash:0);
        part=mix(part,draw.addresses.empty()?0:draw.addresses[0]);
        const auto strength=draw.state.factor0[0]>>24;
        if(painted.size()>8192) painted.clear();
        if(strength>=8) painted[part]=true;
        else painted.try_emplace(part,false);
        if(const auto known=painted.find(part);known!=painted.end() && !known->second) return Surface::trim;
        return albedo && albedo->width*albedo->height>=512*512?Surface::paint:Surface::traffic_paint;
    }
    // The game multiplies a car's colour by the light on it: the sun's part, which
    // changes along the road, and the ambient part, which is the same all over a
    // track. White parts, which every car has, show how strong that one is.
    Float4 ambient{};
    Float4 body_color(const VertexConstants& constants) const {
        Float4 color{1,1,1,1};
        for(unsigned a=0;a<3;++a) if(ambient[a]>1e-4f) color[a]=std::clamp(constants[108][a]/ambient[a],0.f,1.f);
        // No paint is quite as white as the brightest texel.
        for(unsigned a=0;a<3;++a) color[a]*=.95f;
        return color;
    }
    // One sheet holds all of a car: flat areas of paint between photographs of its
    // lamps, grilles and engine. Paint has no detail at all, so that tells black
    // paint from black plastic.
    void car_finish(Texture& image,Surface surface,const TextureData& data) {
        const bool rim=surface==Surface::rim;
        const auto* recipe=surface==Surface::paint?paint_recipe(options.paint):nullptr;
        const double metal=rim?1:recipe?recipe->metal:options.paint==0?.42:surface==Surface::paint?(options.paint==4?.3:options.paint==3?.6:0):options.paint==3?.45:0;
        const auto coat=rim?0:handle_hash(mix(0xC0A7,image.hash)),rough=rim?handle_hash(mix(0x50F7,image.hash)):0;
        const auto flakes=metal>0?handle_hash(mix(mix(0xF1A5,image.hash),rim?1000:std::llround(metal*100))):0;
        const auto keep=[&](std::uint64_t hash) {
            if(!hash) return true;
            const auto found=textures.find(hash);if(found==textures.end()) return false;
            found->second.last_used=frame;return true;
        };
        // Wheels and body may share a sheet, so each has its own maps.
        auto& first=rim?image.rough:image.coat;auto& second=rim?image.alloy:image.flakes;const auto main=rim?rough:coat;
        if((rim || image.paint_known) && keep(main) && keep(flakes)) {first=main;second=flakes;return;}
        first=second=0;const Timer timer(costs[cost_finish]);
        const int w=int(image.width),h=int(image.height);const auto texels=std::size_t(w)*std::size_t(h);
        const auto colors=read_colors(data);if(colors.size()<texels*3 || w<8 || h<8) return;
        const auto smooth=[](double v,double from,double to) {const auto t=std::clamp((v-from)/(to-from),0.,1.);return t*t*(3-2*t);};
        std::vector<float> light(texels);for(std::size_t i=0;i<texels;++i) light[i]=.3f*colors[i*3]+.59f*colors[i*3+1]+.11f*colors[i*3+2];
        std::vector<std::uint8_t> lacquer(texels,255),share(texels),roughness(texels);
        if(rim) for(std::size_t i=0;i<texels;++i) {
            const auto* c=&colors[i*3];const double high=std::max({c[0],c[1],c[2]}),low=std::min({c[0],c[1],c[2]});
            const auto alloy=smooth(light[i],70,135)*(1-smooth(high>0?(high-low)/high:0,.15,.4));
            share[i]=std::uint8_t(std::lround(255*alloy));roughness[i]=std::uint8_t(std::lround(255*(.82-.5*alloy)));
        } else {
            // Average steps between neighbours around each texel: of everything, and
            // of dark texels among themselves, which leaves out the edge of a stripe.
            std::array<std::vector<double>,3> sums;for(auto& s:sums) s.assign(std::size_t(w+1)*std::size_t(h+1),0);
            for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
                const auto at=[&](int u,int v) {return double(light[std::size_t(v)*std::size_t(w)+std::size_t(u)]);};
                const double here=at(x,y),right=at(std::min(x+1,w-1),y),below=at(x,std::min(y+1,h-1));
                const bool dark=here<110 && right<110 && below<110;const double step=std::abs(right-here)+std::abs(below-here);
                const std::array<double,3> value{step,dark?step:0,dark?1.:0.};
                for(unsigned k=0;k<3;++k) {
                    auto& s=sums[k];const auto i=std::size_t(y+1)*std::size_t(w+1)+std::size_t(x+1);
                    s[i]=value[k]+s[i-1]+s[i-std::size_t(w+1)]-s[i-std::size_t(w+2)];
                }
            }
            const int reach=std::max(2,w/128);std::array<double,3> colored{};double weights=0;
            for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
                const int x0=std::max(0,x-reach),x1=std::min(w,x+reach+1),y0=std::max(0,y-reach),y1=std::min(h,y+reach+1);
                const auto total=[&](unsigned k) {
                    const auto& s=sums[k];const auto row=std::size_t(w+1);
                    return s[std::size_t(y1)*row+std::size_t(x1)]-s[std::size_t(y0)*row+std::size_t(x1)]-s[std::size_t(y1)*row+std::size_t(x0)]+s[std::size_t(y0)*row+std::size_t(x0)];
                };
                const auto i=std::size_t(y)*std::size_t(w)+std::size_t(x);const double area=double(x1-x0)*(y1-y0),count=total(2);
                if(total(0)<area) {
                    const double much=light[i]*light[i];weights+=much;
                    for(unsigned a=0;a<3;++a) colored[a]+=much*to_light(colors[i*3+a]);
                }
                const auto plastic=count>0?smooth(total(1)/count,1.5,6)*(1-smooth(light[i],70,120)):0;
                lacquer[i]=std::uint8_t(std::lround(255*(1-.8*plastic)));
                share[i]=std::uint8_t(std::lround(255*metal*(1-smooth(total(0)/area,3,12))));
            }
            image.paint_known=true;
            if(weights>0) for(unsigned a=0;a<3;++a) image.paint_color[a]=float(colored[a]/weights);
        }
        if(make_map(main,image.width,image.height,std::move(rim?roughness:lacquer))) first=main;
        if(flakes && make_map(flakes,image.width,image.height,std::move(share))) second=flakes;
        note(std::format("car finish {:016X} {}x{} rim={} map={:016X} metal={:016X} paint=({:.2f},{:.2f},{:.2f})",image.hash,w,h,rim,first,second,image.paint_color[0],image.paint_color[1],image.paint_color[2]));
    }
    // A map with one value per texel, in every channel.
    bool make_map(std::uint64_t hash,std::uint32_t full_width,std::uint32_t full_height,std::vector<std::uint8_t> level) {
        std::vector<std::byte> pixels;pixels.reserve(std::size_t(full_width)*full_height*6);auto width=full_width,height=full_height;std::uint32_t levels=0;
        for(;;) {
            ++levels;for(const auto value:level) for(unsigned a=0;a<4;++a) pixels.push_back(std::byte(a<3?value:255));
            if(width==1 && height==1) break;
            const auto w=std::max(1U,width/2),h=std::max(1U,height/2);std::vector<std::uint8_t> next(std::size_t(w)*h);
            for(std::uint32_t y=0;y<h;++y) for(std::uint32_t x=0;x<w;++x) {
                const auto x0=std::min(x*2,width-1),x1=std::min(x*2+1,width-1),y0=std::min(y*2,height-1),y1=std::min(y*2+1,height-1);
                next[std::size_t(y)*w+x]=std::uint8_t((level[std::size_t(y0)*width+x0]+level[std::size_t(y0)*width+x1]+level[std::size_t(y1)*width+x0]+level[std::size_t(y1)*width+x1]+2)/4);
            }
            level=std::move(next);width=w;height=h;
        }
        remixapi_TextureInfoHostImportEXT import{};import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;import.vkFormat=37;
        remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=hash;
        info.width=full_width;info.height=full_height;info.depth=1;info.mipLevels=levels;
        info.format=REMIXAPI_FORMAT_R8G8B8A8_UNORM;info.data=pixels.data();info.dataSize=pixels.size();
        remixapi_TextureHandle handle=nullptr;const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
        if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return false;
        Texture result{hash,full_width,full_height};result.last_used=frame;textures[hash]=result;return true;
    }
    // A lit panel for each hour, a little brighter than the scene around it.
    float sign_strength() const {
        switch(current_hour()) {
        case Hour::golden:return .4f;case Hour::sunset:return .1f;case Hour::dusk:return .008f;case Hour::night:return .0025f;default:return .875f;
        }
    }
    template<class Attribute> void draw_points(const RemixDraw& draw,Alpha alpha,Texture* albedo,unsigned stage,const Attribute& attribute,unsigned port) {
        if(draw.count>8192) {skip(draw,Kind::points,"too-many-points");return;}
        Points batch;batch.port=port;batch.pixels=draw.constants[104][1];
        if(!(batch.pixels>0) || !std::isfinite(batch.pixels)) {skip(draw,Kind::points,"point-size");return;}
        batch.object=rows(draw.constants,96);for(unsigned j=0;j<4;++j) batch.object.m[2][j]=draw.constants[99][j];
        if(!batch.object.finite()) return;
        const auto total=draw.indices.empty()?draw.count:std::uint32_t(draw.indices.size());
        for(std::uint32_t i=0;i<total;++i) {
            const auto vertex=draw.indices.empty()?i:draw.indices[i];
            const auto color=attribute(1,vertex);if(color[3]<1.f/255 && alpha!=Alpha::opaque) continue;
            batch.positions.push_back(attribute(0,vertex));batch.colors.push_back(color);
        }
        if(batch.positions.empty()) return;
        batch.material=material(alpha==Alpha::additive?Surface::additive:Surface::particle,albedo,stage<4?draw.state.texture_address[stage]:0x0303U);
        batch.slot=mix(mix(0x90147,draw.addresses.empty()?0:draw.addresses[0]),batch.material);
        batch.slot=mix(batch.slot,occurrences[batch.slot]++);
        batch.blend.blend=alpha!=Alpha::opaque;batch.blend.textured=albedo!=nullptr;batch.blend.modulate=true;
        batch.blend.source=vulkan_factor(draw.state.blend_source);batch.blend.destination=vulkan_factor(draw.state.blend_destination);
        if(recording()) record(draw,Kind::points,"points",albedo,nullptr,0);
        points.push_back(std::move(batch));
    }

    // Rain is thinner than a pixel and gone in a moment, which path tracing only
    // turns into noise. The original renderer lays it and its splashes over the scene.
    bool over_scene(const RemixDraw& draw) {
        const auto& s=draw.state;
        // Snowflakes are points, without a vertex program, and as short-lived.
        if(options.raster_rain && !draw.program && s.primitive==1 && s.point_sprite && s.depth_test && !s.depth_write && s.blend && s.blend_equation==0x8006) {
            if(recording()) record(draw,Kind::fixed,"snow",nullptr,nullptr,0);
            return true;
        }
        if(!options.raster_rain || !race.rain || !draw.program || !s.depth_test || s.depth_write || !s.blend || s.blend_equation!=0x8006) return false;
        const auto* image=draw.textures[0].data;if(!image) return false;
        const bool streaks=s.primitive==2 && s.blend_source==1 && s.blend_destination==1 && image->width==16 && image->height==64;
        const bool splashes=s.primitive==8 && s.blend_source==0x302 && s.blend_destination==0x303 && s.alpha_reference==12 && image->width==64 && image->height==64;
        if(!streaks && !splashes) return false;
        auto found=programs.find(draw.program_id);
        if(found==programs.end()) found=programs.emplace(draw.program_id,classify(*draw.program)).first;
        if(found->second.kind!=Kind::screen) return false;
        if(recording()) record(draw,Kind::screen,"rain",nullptr,nullptr,0);
        return true;
    }
    bool airport() const {const auto course=race.track%courses.size();return race.track<courses.size()*2 && (course==2 || course==3);}
    // The airport's roads, aprons and runways: level ground on two of the tracks.
    template<class Attribute> bool dull_ground(const RemixDraw& draw,const Attribute& attribute) const {
        return !options.airport_shine && airport() && level_ground(draw,attribute);
    }
    // A road that fades out at its edge lies over another one.
    template<class Attribute> static bool full_alpha(const RemixDraw& draw,const Attribute& attribute) {
        const auto total=draw.indices.empty()?draw.count:std::uint32_t(draw.indices.size());const auto step=std::max(1U,total/48);
        for(std::uint32_t i=0;i<total;i+=step) if(attribute(3,draw.indices.empty()?i:draw.indices[i])[3]<.98f) return false;
        return true;
    }
    template<class Attribute> static bool level_ground(const RemixDraw& draw,const Attribute& attribute) {
        const auto total=draw.indices.empty()?draw.count:std::uint32_t(draw.indices.size());if(total<3) return false;
        const auto at=[&](std::uint32_t i) {const auto p=attribute(0,draw.indices.empty()?i:draw.indices[i]);return Vector{p[0],p[1],p[2]};};
        double level=0,all=0;const auto step=std::max(1U,total/24);
        for(std::uint32_t i=0;i+2<total;i+=step) {
            const auto first=draw.state.primitive==5?i/3*3:i;const auto a=at(first),b=at(first+1),c=at(first+2);
            const auto face=cross({b[0]-a[0],b[1]-a[1],b[2]-a[2]},{c[0]-a[0],c[1]-a[1],c[2]-a[2]});
            level+=std::abs(face[1]);all+=length(face);
        }
        return all>0 && level>.8*all;
    }
    // Painted lamps ----------------------------------------------------------
    std::unordered_map<std::uint64_t,Lit> lit_textures;
    Lit* painted_lamps(const Texture& image,const TextureData& data) {
        auto [found,fresh]=lit_textures.try_emplace(image.hash);auto& lit=found->second;
        const auto texels=std::size_t(image.width)*image.height;
        if(fresh && image.alphas.size()==texels) {
            lit.width=image.width;lit.height=image.height;lit.mask=image.alphas;lit.colors=read_colors(data);
            // Some marks are fainter than others: measure from the brightest point.
            const unsigned top=*std::ranges::max_element(lit.mask);if(top>=48) for(auto& v:lit.mask) v=std::uint8_t(v*255U/top);
            const auto bright=std::ranges::count_if(lit.mask,[](auto v) {return v>=190;});
            lit.crisp=image.soft<.15f;
            // Lamps are small parts of a texture. The rest are lit rooms, or a wall that is bright all over.
            lit.lamps=bright>0 && double(bright)<.25*double(texels);
            note(std::format("painted lamps {:016X} {}x{} bright={:.3f} soft={:.2f} crisp={} lamps={}",image.hash,image.width,image.height,double(bright)/double(texels),image.soft,lit.crisp,lit.lamps));
        }
        if(lit.mask.empty()) return nullptr;
        const auto hash=handle_hash(mix(0x9A1417,image.hash));lit.picture=hash;
        if(const auto known=textures.find(hash);known!=textures.end()) {known->second.last_used=frame;return &lit;}
        std::vector<std::array<float,3>> level(texels);
        for(std::size_t i=0;i<texels;++i) {
            const auto t=std::clamp((lit.mask[i]/255.f-.12f)/.75f,0.f,1.f),amount=t*t*(3-2*t);
            if(amount<=0) continue; // Already black.
            Vector color;for(unsigned a=0;a<3;++a) color[a]=to_light(lit.colors[i*3+a]);
            if(lit.lamps) color=whiter(color);
            for(unsigned a=0;a<3;++a) level[i][a]=float(color[a])*amount;
        }
        if(!make_picture(hash,lit.width,lit.height,std::move(level))) lit.picture=0;
        return &lit;
    }
    // The game paints some tunnel lamps pure yellow, for the eye only: as light that
    // would turn everything yellow. Near white, such a lamp keeps a trace of its hue.
    static Vector whiter(Vector color) {
        const auto peak=std::max({color[0],color[1],color[2]});
        if(peak<=0 || color[0]<color[1]*.9 || color[1]<color[0]*.3 || color[2]>color[1]) return color;
        constexpr Vector white{1,.95,.88};
        for(unsigned a=0;a<3;++a) color[a]=std::max(color[a],peak*(.12*color[a]/peak+.88*white[a]));
        return color;
    }
    // Finds the rectangle with the same spread as the lamp's bright parts. Returns
    // how far they are from lying in one plane.
    static double fit_fixture(Fixture& lamp) {
        const auto n=lamp.normal=normalized(lamp.normal);const auto& s=lamp.spread;
        const auto first=normalized(std::abs(n[1])<.9?cross(n,Vector{0,1,0}):cross(n,Vector{1,0,0})),second=cross(n,first);
        const auto between=[&](const Vector& a,const Vector& b) {
            return s[0]*a[0]*b[0]+s[1]*a[1]*b[1]+s[2]*a[2]*b[2]+s[3]*(a[0]*b[1]+a[1]*b[0])+s[4]*(a[0]*b[2]+a[2]*b[0])+s[5]*(a[1]*b[2]+a[2]*b[1]);
        };
        const auto a=between(first,first),b=between(first,second),c=between(second,second);
        const auto turn=.5*std::atan2(2*b,a-c),middle=(a+c)/2,apart=std::hypot((a-c)/2,b);
        for(unsigned i=0;i<3;++i) lamp.along[i]=first[i]*std::cos(turn)+second[i]*std::sin(turn);
        lamp.length=std::max(std::sqrt(12*std::max(middle+apart,0.)),.1);lamp.width=std::max(std::sqrt(12*std::max(middle-apart,0.)),.1);
        return std::sqrt(std::max(between(n,n),0.));
    }
    static Fixture joined(const Fixture& a,const Fixture& b) {
        Fixture both;both.area=a.area+b.area;const auto share=b.area/both.area;const auto d=minus(b.position,a.position);
        for(unsigned i=0;i<3;++i) {
            both.position[i]=a.position[i]+d[i]*share;both.color[i]=a.color[i]+(b.color[i]-a.color[i])*share;both.normal[i]=a.normal[i]+(b.normal[i]-a.normal[i])*share;
        }
        const std::array<double,6> step{d[0]*d[0],d[1]*d[1],d[2]*d[2],d[0]*d[1],d[0]*d[2],d[1]*d[2]};
        for(unsigned i=0;i<6;++i) both.spread[i]=a.spread[i]+(b.spread[i]-a.spread[i])*share+step[i]*share*(1-share);
        return both;
    }
    // Which side of a triangle is its front, as told by the meshes that have normals.
    long facing_votes=0;
    void count_facing() {
        for(std::size_t i=0,n=0;i+2<triangle_indices.size() && n<60;i+=3,++n) {
            std::array<Vector,3> p;Vector sum{};
            for(unsigned j=0;j<3;++j) {
                const auto& v=decoded[triangle_indices[i+j]];p[j]={v.position[0],v.position[1],v.position[2]};
                for(unsigned a=0;a<3;++a) sum[a]+=v.normal[a];
            }
            const auto side=dot(cross(minus(p[1],p[0]),minus(p[2],p[0])),sum);facing_votes+=side>0?1:side<0?-1:0;
        }
    }
    // Looks along the mesh being made for the bright parts of its texture.
    std::shared_ptr<const std::vector<Fixture>> find_fixtures(const Lit& lit,std::uint32_t address) {
        const Timer timer(costs[cost_fixtures]);std::vector<Fixture> lamps;
        const auto wrapped=[](double v,std::uint32_t size,std::uint32_t mode) {
            if(mode==2) {v=std::abs(std::remainder(v,2.));} else if(mode==1) v-=std::floor(v); else v=std::clamp(v,0.,.9999);
            return std::min(std::uint32_t(v*size),size-1);
        };
        for(std::size_t i=0;i+2<triangle_indices.size();i+=3) {
            std::array<const remixapi_HardcodedVertex*,3> v;std::array<Vector,3> p;
            for(unsigned j=0;j<3;++j) {v[j]=&decoded[triangle_indices[i+j]];p[j]={v[j]->position[0],v[j]->position[1],v[j]->position[2]};}
            const auto ab=minus(p[1],p[0]),ac=minus(p[2],p[0]);auto normal=cross(ab,ac);const auto area=length(normal)/2;if(area<1e-4) continue;
            normal=normalized(normal);
            if(!lit.crisp && std::abs(normal[1])<.3) continue; // A window, not a lamp.
            const auto steps=unsigned(std::clamp(std::ceil(std::sqrt(2*area)/.12),3.,110.));const auto piece=area/(double(steps)*steps);
            for(unsigned x=0;x<steps;++x) for(unsigned y=0;y+x<steps;++y) for(unsigned half=0;half<2;++half) {
                if(half && x+y+1>=steps) continue;
                const double s=(x+(half?2./3:1./3))/steps,t=(y+(half?2./3:1./3))/steps;
                const auto uv=[&](unsigned a) {return v[0]->texcoord[a]+(v[1]->texcoord[a]-v[0]->texcoord[a])*s+(v[2]->texcoord[a]-v[0]->texcoord[a])*t;};
                const auto texel=std::size_t(wrapped(uv(1),lit.height,address>>8&15))*lit.width+wrapped(uv(0),lit.width,address&15);
                if(lit.mask[texel]<190) continue;
                Vector at;for(unsigned a=0;a<3;++a) at[a]=p[0][a]+ab[a]*s+ac[a]*t;
                Fixture* best=nullptr;double nearest=1;
                for(auto& lamp:lamps) {
                    const auto off=minus(lamp.position,at);const auto d=dot(off,off); // Squared, like the limit of one metre.
                    if(d<nearest && dot(lamp.normal,normal)>.9*length(lamp.normal)) {nearest=d;best=&lamp;}
                }
                Fixture spot;spot.position=at;spot.normal=normal;spot.area=piece;
                for(unsigned a=0;a<3;++a) spot.color[a]=to_light(lit.colors[texel*3+a]);
                if(best) *best=joined(*best,spot);else if(lamps.size()<800) lamps.push_back(spot);
            }
        }
        // Neighbours in a row become one strip, as long as it stays straight and mostly bright.
        for(auto& lamp:lamps) fit_fixture(lamp);
        for(std::size_t i=0;i<lamps.size();++i) for(std::size_t j=i+1;j<lamps.size();) {
            const auto& a=lamps[i];const auto& b=lamps[j];
            if(length(minus(a.position,b.position))>8 || dot(a.normal,b.normal)<.95) {++j;continue;}
            auto both=joined(a,b);const auto uneven=fit_fixture(both);
            if(uneven>.12 || both.length>8 || both.area<.45*both.length*both.width) {++j;continue;}
            lamps[i]=both;lamps[j]=lamps.back();lamps.pop_back();j=i+1;
        }
        std::erase_if(lamps,[](const Fixture& lamp) {return lamp.area<.015;});
        if(recording()) for(std::size_t i=0;i<lamps.size() && i<12;++i) note(std::format("  fixture {:.2f}x{:.2f} bright={:.2f} color=({:.2f},{:.2f},{:.2f}) of {}",
            lamps[i].length,lamps[i].width,lamps[i].area,lamps[i].color[0],lamps[i].color[1],lamps[i].color[2],lamps.size()));
        if(lamps.empty()) return nullptr;
        return std::make_shared<const std::vector<Fixture>>(std::move(lamps));
    }
    struct Fitted {std::shared_ptr<const std::vector<Fixture>> fixtures;std::uint64_t last_seen=0;};
    std::unordered_map<std::uint64_t,Fitted> fitted;
    unsigned fitted_track=~0U;
    // Lamps stay on when the camera turns away from them, unlike the meshes they are on.
    void gather_fixtures(const Vector& eye,std::vector<SceneLight>& output) {
        const auto track=unsigned(race.track);if(track!=fitted_track) {fitted.clear();fitted_track=track;}
        const Matrix identity;const double side=facing_votes<0?-1:1;
        if(options.fixtures) for(const auto& i:instances)
            if(i.mesh->fixtures && !i.sky && i.world.m==identity.m) fitted[i.mesh->hash]={i.mesh->fixtures,frame};
        if(!options.fixtures) fitted.clear();
        struct Near {double distance;SceneLight light;std::uint64_t seen;};std::vector<Near> lamps;
        for(auto i=fitted.begin();i!=fitted.end();) {
            const auto& [fixtures,seen]=i->second;bool close=false;
            for(std::size_t n=0;n<fixtures->size();++n) {
                const auto& f=(*fixtures)[n];const Vector at{f.position[0]*mirror_x,f.position[1],f.position[2]};
                const auto distance=length(minus(at,eye));close|=distance<500;if(distance>220 || f.normal[1]*side>.5) continue; // Not floors.
                SceneLight light;light.id=handle_hash(mix(mix(0xF1C7,i->first),n));light.kind=LightKind::fixture;light.area=float(f.area);
                light.position={float(at[0]),float(at[1]),float(at[2])};
                light.direction={float(f.normal[0]*side*mirror_x),float(f.normal[1]*side),float(f.normal[2]*side)};
                light.along={float(f.along[0]*mirror_x),float(f.along[1]),float(f.along[2])};light.length=float(f.length);light.width=float(f.width);
                const auto color=whiter(f.color);const auto peak=std::max({color[0],color[1],color[2],1e-3});
                for(unsigned a=0;a<3;++a) light.color[a]=float(std::pow(color[a]/peak,1/2.2));
                lamps.push_back({distance,light,seen});
            }
            if(!close || seen+3600<frame) i=fitted.erase(i);else ++i;
        }
        std::ranges::sort(lamps,{},&Near::distance);
        // The same lamp on another level of detail, or one the game lights itself.
        const auto twin=[&](const SceneLight& a,const SceneLight& b,double reach) {
            return length({a.position[0]-b.position[0],a.position[1]-b.position[1],a.position[2]-b.position[2]})<reach;
        };
        const auto covers=[](const SceneLight& a,const SceneLight& b) {
            const Vector d{b.position[0]-a.position[0],b.position[1]-a.position[1],b.position[2]-a.position[2]};
            const Vector n{a.direction[0],a.direction[1],a.direction[2]},u{a.along[0],a.along[1],a.along[2]};const auto l=dot(d,u),h=dot(d,n);
            return n[0]*b.direction[0]+n[1]*b.direction[1]+n[2]*b.direction[2]>.8 && std::abs(h)<.4 && std::abs(l)<std::max(a.length/2-.2f,.4f) &&
                dot(d,d)-l*l-h*h<std::pow(std::max(a.width/2,.4f),2);
        };
        std::vector<Near> chosen;
        for(const auto& lamp:lamps) {
            if(chosen.size()>=160) break;
            if(std::ranges::any_of(reported,[&](const SceneLight& other) {return other.kind==LightKind::lamp && other.size>=5 && !other.level_changes && twin(lamp.light,other,2.5);})) continue;
            const auto same=std::ranges::find_if(chosen,[&](const Near& other) {return covers(lamp.light,other.light) || covers(other.light,lamp.light);});
            if(same==chosen.end()) chosen.push_back(lamp);else if(lamp.seen>same->seen) *same=lamp;
        }
        for(const auto& lamp:chosen) output.push_back(lamp.light);
        if(recording()) note(std::format("fixtures meshes={} near={} chosen={} facing={}",fitted.size(),lamps.size(),chosen.size(),facing_votes));
    }
    // The runtime blends a decal into the next solid surface along the ray, however
    // far behind. So a fence or a window must not be one, only what truly lies on a wall.
    void find_layers() {
        const Timer timer(costs[cost_layers]);const Matrix identity;unsigned budget=8;
        for(auto& layer:instances) {
            if(!layer.layer || layer.sky) continue;
            auto& mesh=*layer.mesh;const bool fixed=layer.world.m==identity.m;
            if(!mesh.lies && fixed && mesh.faces && budget && mesh.tests<20 && mesh.next_test<=frame) {
                --budget;++mesh.tests;mesh.next_test=frame+30;
                const auto& faces=*mesh.faces;const auto count=faces.size()/3;const auto step=std::max<std::size_t>(1,count/16);
                unsigned samples=0,found=0;
                for(std::size_t f=0;f<count;f+=step) {
                    const auto a=corner(faces,f*3),b=corner(faces,f*3+1),c=corner(faces,f*3+2);
                    const auto n=cross(minus(b,a),minus(c,a));if(length(n)<1e-6) continue;
                    ++samples;found+=on_solid({(a[0]+b[0]+c[0])/3,(a[1]+b[1]+c[1])/3,(a[2]+b[2]+c[2])/3},normalized(n));
                }
                mesh.lies=samples && found*10>=samples*7;
                if(recording() && (mesh.lies || mesh.tests==1 || mesh.tests==20)) note(std::format("layer mesh={:016X} on solid={}/{} decal={}",mesh.hash,found,samples,mesh.lies));
            }
            if(mesh.lies) layer.categories|=REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_STATIC;
        }
    }
    static Vector corner(const std::vector<std::array<float,3>>& faces,std::size_t i) {return {faces[i][0],faces[i][1],faces[i][2]};}
    static Vector minus(const Vector& a,const Vector& b) {return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
    bool on_solid(const Vector& point,const Vector& normal) const {
        const Matrix identity;
        for(const auto& solid:instances) {
            if(!solid.opaque || solid.sky || !solid.depth_write || !solid.mesh->faces || !(solid.world.m==identity.m)) continue;
            const auto& mesh=*solid.mesh;bool close=true;
            for(unsigned a=0;a<3;++a) close&=std::abs(point[a]-mesh.centre[a])<=mesh.extent[a]/2+.1;
            if(!close) continue;
            const auto& faces=*mesh.faces;const std::array<float,3> at{float(point[0]),float(point[1]),float(point[2])};
            for(std::size_t i=0;i+2<faces.size();i+=3) {
                bool near_it=true;
                for(unsigned a=0;a<3;++a) {
                    const auto [low,high]=std::minmax({faces[i][a],faces[i+1][a],faces[i+2][a]});const auto room=.12f+.02f*(high-low);
                    near_it&=at[a]>=low-room && at[a]<=high+room;
                }
                if(!near_it) continue;
                const auto a=corner(faces,i),b=corner(faces,i+1),c=corner(faces,i+2);
                const auto n=cross(minus(b,a),minus(c,a));const auto size=length(n);if(size<1e-8) continue;
                if(std::abs(dot(n,normal))<.96*size || std::abs(dot(n,minus(point,a)))>.1*size) continue;
                const auto slack=-.01*size*size;
                if(dot(cross(minus(b,a),minus(point,a)),n)>=slack && dot(cross(minus(c,b),minus(point,b)),n)>=slack && dot(cross(minus(a,c),minus(point,c)),n)>=slack) return true;
            }
        }
        return false;
    }
    void draw_sprites(const RemixDraw& draw) {
        if(draw.count>16384 || !draw.indices.empty() || draw.layout[0].stream>=16 || ((draw.layout[0].format>>4)&15)!=4) return;
        const bool additive=draw.state.blend_destination==1;
        if(!additive && draw.state.blend_destination!=0x303) {skip(draw,Kind::screen,"sprite-blend");return;}
        const auto attribute=[&](unsigned index,std::uint32_t vertex) {
            const auto& a=draw.layout[index];if(a.stream>=16) return draw.current.attributes[index];
            const auto& stream=draw.streams[a.stream];const auto offset=std::size_t(vertex)*stream.stride+a.offset;
            return offset+format_bytes(a.format)>stream.bytes.size()?Float4{0,0,0,0}:decode(stream.bytes.data()+offset,a.format);
        };
        Texture* albedo=nullptr;unsigned stage=0;
        for(;stage<4;++stage) if(draw.textures[stage].data) {albedo=texture(draw.textures[stage]);break;}
        Sprites batch;
        const bool strip=draw.state.primitive==6,marker=strip && !additive;
        if(marker && !options.markers) return;
        for(std::uint32_t i=0;i+3<draw.count;i+=strip?6:4) {
            const auto source=[&](unsigned j) {return i+(strip && j>=2?5-j:j);}; // A strip crosses over.
            std::array<Float4,4> corner;bool valid=true;float opacity=0;
            for(unsigned j=0;j<4;++j) {
                corner[j]=attribute(0,source(j));opacity=std::max(opacity,attribute(3,source(j))[3]);
                // Interface and lens effects have no depth of their own.
                valid&=corner[j][3]>0 && corner[j][2]>0 && corner[j][2]<1 && std::isfinite(corner[j][0]) && std::isfinite(corner[j][1]);
            }
            if(!valid || opacity<1.f/255) continue;
            for(unsigned j=0;j<4;++j) {
                const auto uv=attribute(9,source(j));batch.positions.push_back(corner[j]);batch.colors.push_back(attribute(3,source(j)));batch.texcoords.push_back({uv[0],uv[1]});
            }
        }
        if(batch.positions.empty()) return;
        batch.material=material(additive?Surface::additive:marker?Surface::sign:Surface::particle,albedo,stage<4?draw.state.texture_address[stage]:0x0303U,marker?sign_strength():0);
        batch.port=last_port;batch.glow=additive && !strip && albedo && albedo->width==128 && albedo->height==128;
        batch.slot=mix(0x5B217E,batch.material);batch.slot=mix(batch.slot,occurrences[batch.slot]++);
        batch.blend.blend=batch.blend.modulate=true;batch.blend.textured=albedo!=nullptr;
        batch.blend.source=vulkan_factor(draw.state.blend_source);batch.blend.destination=vulkan_factor(draw.state.blend_destination);
        if(recording()) record(draw,Kind::screen,additive?"glow":marker?"marker":"sprite",albedo,nullptr,0);
        sprites.push_back(std::move(batch));
    }

    // Replaced scenery -------------------------------------------------------
    // This runtime loses a mesh replacement drawn with DrawInstance: it never marks it as seen, and
    // collects it before the frame is traced, together with an original the mod keeps. Retained
    // instances are marked. Mods list the asset keys of the meshes they replace in replaced-meshes.txt.
    PFN_remixapi_CreateRetainedInstance create_fixed=nullptr;PFN_remixapi_UpdateRetainedInstances update_fixed=nullptr;
    PFN_remixapi_DestroyRetainedInstances destroy_fixed=nullptr;PFN_remixapi_DrawRetainedInstances draw_fixed=nullptr;
    std::unordered_set<std::uint64_t> replaced_meshes;std::vector<Fixed> fixed;std::unordered_map<std::uint64_t,std::vector<std::size_t>> fixed_by_mesh;
    std::vector<Instance> displaced;
    void find_replaced() {
        const auto find=[&](auto& call,const char* name) {call=reinterpret_cast<std::remove_reference_t<decltype(call)>>(GetProcAddress(library,name));return call!=nullptr;};
        if(!(find(create_fixed,"remixapi_CreateRetainedInstance") & find(update_fixed,"remixapi_UpdateRetainedInstances") & find(destroy_fixed,"remixapi_DestroyRetainedInstances") & find(draw_fixed,"remixapi_DrawRetainedInstances"))) return;
        std::error_code error;
        for(const auto& mod:std::filesystem::directory_iterator("rtx-remix/mods",error)) {
            std::ifstream list(mod.path()/"replaced-meshes.txt");
            for(std::string line;std::getline(list,line);) if(!line.empty() && line[0]!='#') if(const auto key=std::strtoull(line.c_str(),nullptr,16)) replaced_meshes.insert(key);
        }
        note(std::format("replaced meshes: {}",replaced_meshes.size()));
    }
    void index_fixed() {fixed_by_mesh.clear();for(std::size_t i=0;i<fixed.size();++i) fixed_by_mesh[fixed[i].mesh->hash].push_back(i);}
    void release_fixed(const auto& unwanted) {
        std::vector<std::uint64_t> handles;for(const auto& i:fixed) if(unwanted(i)) handles.push_back(i.handle);
        if(handles.empty()) return;
        check(destroy_fixed(handles.data(),std::uint32_t(handles.size())),"DestroyRetainedInstances");
        std::erase_if(fixed,unwanted);index_fixed();
    }
    // True when the placement is registered. One that moved is settled after the others have found theirs.
    bool keep_fixed(const Instance& instance,const remixapi_InstanceInfo& info,std::uint64_t look,bool settle) {
        Fixed* best=nullptr;double nearest=25;
        if(const auto found=fixed_by_mesh.find(instance.mesh->hash);found!=fixed_by_mesh.end()) for(const auto index:found->second) {
            auto& i=fixed[index];if(i.look!=look) continue;
            if(std::memcmp(&i.place,&info.transform,sizeof i.place)==0) {i.last_seen=frame;return true;}
            if(i.last_seen==frame) continue;
            double apart=0;for(unsigned a=0;a<3;++a) {const double d=i.place.matrix[a][3]-info.transform.matrix[a][3];apart+=d*d;}
            if(apart<nearest) {nearest=apart;best=&i;}
        }
        if(!settle) return false;
        if(best) {
            remixapi_RetainedInstanceUpdate change{};change.handle=best->handle;change.transform=info.transform;change.flags=REMIXAPI_RETAINED_UPDATE_TRANSFORM;
            check(update_fixed(&change,1),"UpdateRetainedInstances");best->place=info.transform;best->last_seen=frame;return true;
        }
        Fixed made;made.look=look;made.last_seen=frame;made.mesh=instance.mesh;made.place=info.transform;
        const auto code=create_fixed(&info,&made.handle);check(code,"CreateRetainedInstance");if(code!=REMIXAPI_ERROR_CODE_SUCCESS || !made.handle) return false;
        fixed_by_mesh[made.mesh->hash].push_back(fixed.size());fixed.push_back(made);return true;
    }
    void finish_fixed() {
        for(const auto& i:std::exchange(displaced,{})) submit(i,true);
        if(fixed.empty()) return;
        // The runtime keeps showing a replacement whose instance is hidden, so what the game stopped drawing goes.
        release_fixed([&](const Fixed& i) {return i.last_seen!=frame;});
        if(fixed.empty()) return;
        check(draw_fixed(nullptr),"DrawRetainedInstances");
    }

    // Frame ------------------------------------------------------------------
    void submit(const Instance& instance,bool settle=false) {
        const auto& blend=instance.blend;
        remixapi_InstanceInfoBlendEXT state{};state.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO_BLEND_EXT;
        state.alphaTestEnabled=blend.test;state.alphaTestReferenceValue=blend.reference;state.alphaTestCompareOp=blend.test?blend.compare:7;
        state.alphaBlendEnabled=blend.blend;
        state.srcColorBlendFactor=state.srcAlphaBlendFactor=blend.blend?blend.source:1;
        state.dstColorBlendFactor=state.dstAlphaBlendFactor=blend.blend?blend.destination:0;
        // Prelit vertex colours are the original lighting, which path tracing
        // replaces. They colour a surface only when it has no texture.
        state.textureColorArg1Source=blend.textured?1:0;state.textureColorArg2Source=2;
        state.textureColorOperation=!blend.textured?2:blend.modulate || is_car(instance.kind) || instance.kind==Kind::lit?3:1;
        state.textureAlphaArg1Source=blend.textured?1:0;state.textureAlphaArg2Source=blend.uniform?3:2;
        state.textureAlphaOperation=blend.textured?3:2;
        state.tFactor=blend.tinted?blend.tint:std::uint32_t(blend.opacity)<<24|0xFFFFFF;
        if(blend.tinted) state.textureColorArg2Source=state.textureAlphaArg2Source=3;
        state.writeMask=15;
        state.isVertexColorBakedLighting=blend.textured && !blend.modulate && !is_car(instance.kind) && instance.kind!=Kind::lit;
        remixapi_InstanceInfoDecalOrderEXT order{};
        if(instance.categories&REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_STATIC) {
            order.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO_DECAL_ORDER_EXT;order.sortOrder=std::min(decals++,255U);state.pNext=&order;
        }
        remixapi_InstanceInfoMaterialOverrideEXT other{};
        if(instance.material) {
            other.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO_MATERIAL_OVERRIDE_EXT;other.pNext=state.pNext;
            other.material=reinterpret_cast<remixapi_MaterialHandle>(instance.material);state.pNext=&other;
        }
        remixapi_InstanceInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO;info.pNext=&state;
        info.categoryFlags=instance.categories;info.mesh=reinterpret_cast<remixapi_MeshHandle>(instance.mesh->hash);
        const auto world=mirrored(instance.world);
        for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j) info.transform.matrix[i][j]=float(world.m[i][j]);
        info.doubleSided=instance.two_sided;
        bool registered=false;
        if(instance.mesh->key && !(info.categoryFlags&REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_STATIC) && replaced_meshes.contains(instance.mesh->key)) {
            auto look=mix(mix(mix(info.categoryFlags,info.doubleSided),state.tFactor),instance.material);
            for(const auto v:{state.alphaTestEnabled,std::uint32_t(state.alphaTestReferenceValue),state.alphaTestCompareOp,state.alphaBlendEnabled,state.srcColorBlendFactor,state.dstColorBlendFactor,state.textureColorOperation,state.textureColorArg2Source,state.textureAlphaArg2Source,state.isVertexColorBakedLighting}) look=mix(look,v);
            registered=keep_fixed(instance,info,look,settle);
            if(!registered && !settle) {displaced.push_back(instance);registered=true;}
        }
        if(!registered) check(api.DrawInstance(&info),"DrawInstance");
        instance.mesh->last_used=frame;
        for(const auto used:{instance.mesh->material,instance.material}) if(const auto found=materials.find(used);found!=materials.end()) {
            found->second.last_used=frame;
            if(const auto image=textures.find(found->second.texture);image!=textures.end()) image->second.last_used=frame;
            if(const auto image=textures.find(found->second.gloss);image!=textures.end()) image->second.last_used=frame;
            if(const auto image=textures.find(found->second.light);image!=textures.end()) image->second.last_used=frame;
            for(const auto map:found->second.finish) if(map) if(const auto image=textures.find(map);image!=textures.end()) image->second.last_used=frame;
        }
    }
    unsigned decals=0;
    // Glows, smoke and sparks are one card each, placed by its transform. Sharing
    // one changing mesh would tell the runtime that a card flew to wherever the
    // next one in the list was, and its image would be dragged along.
    unsigned cards=0;
    bool draw_card(std::uint64_t paint,const Blend& blend,const std::array<Vector,4>& corner,const std::array<std::array<float,2>,4>& uv,const Float4& color) {
        if(cards>=3000) return false;
        auto hash=mix(0xCA2D,paint);
        for(const auto& t:uv) for(const auto v:t) hash=mix(hash,std::uint64_t(std::llround(double(v)*1024)));
        hash=handle_hash(hash);auto found=meshes.find(hash);
        if(found==meshes.end()) {
            decoded.assign(4,{});triangle_indices={0,1,2,0,2,3};
            for(unsigned i=0;i<4;++i) {
                auto& v=decoded[i];v.position[0]=float((i==0 || i==1?-.5:.5)*mirror_x);v.position[1]=i==1 || i==2?.5f:-.5f;v.normal[2]=-1;
                v.texcoord[0]=uv[i][0];v.texcoord[1]=uv[i][1];v.color=0xFFFFFFFF;
            }
            Mesh mesh{hash,paint,frame};if(!upload(mesh,true,false)) return false;
            found=meshes.emplace(hash,mesh).first;
        }
        Vector middle{},across{},up{};
        for(unsigned a=0;a<3;++a) {
            middle[a]=(corner[0][a]+corner[1][a]+corner[2][a]+corner[3][a])/4;
            across[a]=(corner[2][a]+corner[3][a]-corner[0][a]-corner[1][a])/2;up[a]=(corner[1][a]+corner[2][a]-corner[0][a]-corner[3][a])/2;
        }
        const auto facing=normalized(cross(across,up));if(!(length(across)>1e-5) || !(length(up)>1e-5)) return true;
        Instance instance;instance.mesh=&found->second;instance.kind=Kind::points;instance.blend=blend;instance.two_sided=true;
        for(unsigned a=0;a<3;++a) instance.world.m[a]={across[a],up[a],facing[a],middle[a]};
        instance.blend.tint=pack_color(color);instance.blend.tinted=true;instance.categories=REMIXAPI_INSTANCE_CATEGORY_BIT_PARTICLE;
        submit(instance);++cards;return true;
    }
    static bool one_color(const Float4* c) {
        for(unsigned i=1;i<4;++i) for(unsigned a=0;a<4;++a) if(std::abs(c[i][a]-c[0][a])>.02f) return false;
        return true;
    }

    std::optional<Matrix> find_view(unsigned& agreement,const char*& source) {
        // Scenery is stored in world space, so its transforms are the view
        // itself. A car supplies its exact world matrix as a second opinion.
        struct Cluster {const Matrix* matrix;unsigned count;};
        std::vector<Cluster> clusters;const Cluster* best=nullptr;std::optional<Matrix> car;
        for(const auto& i:instances) {
            if(!i.depth_test) continue;
            if(i.has_world && !car) {
                if(const auto back=inverse(i.world)) car=i.object**back;
            }
            auto found=std::ranges::find_if(clusters,[&](const Cluster& c) {return near_matrix(*c.matrix,i.object,2e-4,.02);});
            if(found!=clusters.end()) ++found->count;else if(clusters.size()<256) clusters.push_back({&i.object,1});
        }
        for(const auto& c:clusters) if(!best || c.count>best->count) best=&c;
        agreement=best?best->count:0;
        if(car) {
            for(const auto& c:clusters) if(c.count>=2 && near_matrix(*c.matrix,*car,2e-3,.1)) {source="scenery+car";agreement=c.count;return *c.matrix;}
            source="car";return car;
        }
        if(best && best->count>=3) {source="scenery";return *best->matrix;}
        return {};
    }
    void draw_particles(const Matrix& camera,const std::array<double,2>& lens) {
        for(auto& batch:points) {
            for(unsigned j=0;j<4;++j) {batch.object.m[0][j]/=lens[0];batch.object.m[1][j]/=lens[1];}
            std::size_t capacity=16;while(capacity<batch.positions.size()) capacity*=2;
            const Vector right{camera.m[0][0],camera.m[1][0],camera.m[2][0]},up{camera.m[0][1],camera.m[1][1],camera.m[2][1]},forward{camera.m[0][2],camera.m[1][2],camera.m[2][2]};
            const auto origin=camera.translation();
            if(batch.positions.size()+cards<=1500) {
                for(std::size_t i=0;i<batch.positions.size();++i) {
                    const auto& p=batch.positions[i];const auto view=batch.object.point({p[0],p[1],p[2]}),world=camera.point(view);if(!(view[2]>0)) continue;
                    const auto half=batch.pixels*.5*view[2]/(lens[1]*std::max(1.f,std::abs(viewport[1])));std::array<Vector,4> corner;
                    for(unsigned c=0;c<4;++c) for(unsigned a=0;a<3;++a) corner[c][a]=world[a]+(right[a]*(c<2?-1:1)+up[a]*(c==1 || c==2?1:-1))*half;
                    draw_card(batch.material,batch.blend,corner,{{{0,1},{0,0},{1,0},{1,1}}},batch.colors[i]);
                }
                continue;
            }
            decoded.assign(capacity*4,{});triangle_indices.clear();
            for(std::size_t i=0;i<capacity;++i) {
                const bool live=i<batch.positions.size();Vector view{},world=origin;double half=0;std::uint32_t color=0;
                if(live) {
                    const auto& p=batch.positions[i];view=batch.object.point({p[0],p[1],p[2]});world=camera.point(view);
                    if(view[2]>0) half=batch.pixels*.5*view[2]/(lens[1]*std::max(1.f,std::abs(viewport[1])));
                    color=pack_color(batch.colors[i]);
                }
                for(unsigned corner=0;corner<4;++corner) {
                    const double x=corner==0 || corner==1?-1:1,y=corner==1 || corner==2?1:-1;
                    auto& v=decoded[i*4+corner];
                    for(unsigned a=0;a<3;++a) {
                        const auto sign=a?1:mirror_x;
                        v.position[a]=float((world[a]+(right[a]*x+up[a]*y)*half)*sign);v.normal[a]=float(-forward[a]*sign);
                    }
                    v.texcoord[0]=x<0?0.f:1.f;v.texcoord[1]=y<0?1.f:0.f;v.color=color;
                }
                const auto base=std::uint32_t(i*4);for(const auto k:{0U,1U,2U,0U,2U,3U}) triangle_indices.push_back(base+k);
            }
            const auto hash=handle_hash(mix(batch.slot,capacity));
            auto found=meshes.find(hash);const bool refresh=found!=meshes.end();
            Mesh mesh=refresh?found->second:Mesh{hash,batch.material,frame};
            if(!upload(mesh,true,refresh)) continue;
            Instance instance;instance.mesh=&(meshes[hash]=mesh);instance.kind=Kind::points;instance.blend=batch.blend;
            instance.two_sided=true;instance.categories=REMIXAPI_INSTANCE_CATEGORY_BIT_PARTICLE;
            submit(instance);
        }
    }
    // Flames of this mod. They shine by themselves and cover what is behind them. An additive
    // card would get the runtime's level for lamp glows instead, which daylight washes out.
    std::vector<flame::Card> flames;
    std::uint64_t flame_paint(const flame::V& tint) {
        constexpr std::uint64_t name=0xB2F1A3E000000001ULL;
        std::array<float,3> color;std::uint64_t key=0xF1A3E;
        // As little of its own light as still shows: next to nothing in the dark, a little by day.
        float glow=1.5f;switch(current_hour()) {case Hour::night:case Hour::dusk:glow=.02f;break;case Hour::sunset:glow=.15f;break;case Hour::golden:glow=.5f;break;default:break;}
        key=mix(key,std::bit_cast<std::uint32_t>(glow));
        for(unsigned i=0;i<3;++i) {const auto step=std::lround(std::clamp(tint[i],0.f,1.f)*10);key=mix(key,std::uint64_t(step));color[i]=std::pow(float(step)/10,2.2f);}
        const auto hash=handle_hash(key);if(materials.contains(hash)) return hash;
        auto image=textures.find(name);
        if(image==textures.end()) {
            const auto& alpha=flame::ready_picture();std::vector<std::uint8_t> pixels(alpha.size()*4,255);for(std::size_t i=0;i<alpha.size();++i) pixels[i*4+3]=alpha[i];
            remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.hash=name;
            info.width=info.height=flame::sheet;info.depth=1;info.mipLevels=1;info.format=REMIXAPI_FORMAT_R8G8B8A8_SRGB;info.data=pixels.data();info.dataSize=pixels.size();
            remixapi_TextureHandle handle=nullptr;const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
            if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return 0;
            Texture made;made.hash=name;made.width=made.height=flame::sheet;made.alpha=true;made.last_used=frame;textures.emplace(name,std::move(made));
        } else image->second.last_used=frame;
        const auto path=std::format(L"0x{:016X}",name);
        remixapi_MaterialInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO;info.hash=hash;info.spriteSheetRow=info.spriteSheetCol=1;info.filterMode=1;
        info.albedoTexture=info.emissiveTexture=path.c_str();info.emissiveColorConstant=float3(color[0],color[1],color[2]);info.emissiveIntensity=glow;
        remixapi_MaterialInfoOpaqueEXT opaque{};opaque.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_EXT;opaque.albedoConstant=float3(.5,.5,.5);opaque.opacityConstant=1;
        opaque.roughnessConstant=1;opaque.thinFilmThickness_value=200;opaque.useDrawCallAlphaState=1;opaque.alphaTestType=7;info.pNext=&opaque;
        remixapi_MaterialHandle handle=nullptr;const auto code=api.CreateMaterial(&info,&handle);check(code,"CreateMaterial");
        if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return 0;
        Material made;made.hash=hash;made.texture=name;made.last_used=frame;made.surface=Surface::additive;made.track=race.track;materials[hash]=made;return hash;
    }
    void draw_flames() {
        Blend blend;blend.blend=blend.textured=blend.modulate=true;blend.source=vulkan_factor(0x302);blend.destination=vulkan_factor(0x303); // As the game numbers them: unconverted, the cards are solid squares.
        for(const auto& card:flames) {
            const auto paint=flame_paint(card.tint);if(!paint) return;
            std::array<Vector,4> corner;for(unsigned c=0;c<4;++c) for(unsigned a=0;a<3;++a) corner[c][a]=card.corner[c][a];
            draw_card(paint,blend,corner,card.uv,{card.tint[0],card.tint[1],card.tint[2],card.alpha});
        }
    }
    // Undoes the projection the game applied, corner by corner.
    unsigned draw_unprojected(const Matrix& camera,const std::array<double,2>& lens) {
        unsigned total=0;if(!clip_depth) return total;
        const auto [a,b]=*clip_depth;const Vector forward{camera.m[0][2],camera.m[1][2],camera.m[2][2]};
        for(const auto& batch:sprites) {
            std::size_t capacity=64;while(capacity<batch.positions.size()) capacity*=2;
            decoded.assign(capacity,{});triangle_indices.clear();
            const auto origin=camera.translation();
            for(auto& v:decoded) for(unsigned k=0;k<3;++k) {v.position[k]=float(origin[k]*(k?1:mirror_x));v.normal[k]=float(-forward[k]*(k?1:mirror_x));}
            bool shared=false;
            for(std::size_t i=0;i+3<batch.positions.size();i+=4) {
                std::array<Vector,4> world;bool valid=true;
                for(unsigned j=0;j<4;++j) {
                    const auto& p=batch.positions[i+j];const auto depth=b/(p[2]-a);
                    valid&=std::isfinite(depth) && depth>.05 && depth<5000;
                    world[j]=camera.point({(p[0]-viewport[2])/viewport[0]*depth/lens[0],(p[1]-viewport[3])/viewport[1]*depth/lens[1],depth});
                }
                if(!valid || (batch.glow && !wanted_glow(world,origin))) continue;
                if(batch.glow) for(unsigned k=0;k<3;++k) {
                    const auto middle=(world[0][k]+world[1][k]+world[2][k]+world[3][k])/4;
                    for(auto& corner:world) corner[k]=middle+(corner[k]-middle)*options.glow_size/100;
                }
                ++total;
                if(one_color(&batch.colors[i]) && draw_card(batch.material,batch.blend,world,{batch.texcoords[i],batch.texcoords[i+1],batch.texcoords[i+2],batch.texcoords[i+3]},batch.colors[i])) continue;
                shared=true;
                for(unsigned j=0;j<4;++j) {
                    auto& v=decoded[i+j];for(unsigned k=0;k<3;++k) v.position[k]=float(world[j][k]*(k?1:mirror_x));
                    v.texcoord[0]=batch.texcoords[i+j][0];v.texcoord[1]=batch.texcoords[i+j][1];v.color=pack_color(batch.colors[i+j]);
                }
            }
            if(!shared) continue;
            for(std::uint32_t i=0;i+3<capacity;i+=4) for(const auto k:{0U,1U,2U,0U,2U,3U}) triangle_indices.push_back(i+k);
            const auto hash=handle_hash(mix(batch.slot,capacity));
            auto found=meshes.find(hash);const bool refresh=found!=meshes.end();
            Mesh mesh=refresh?found->second:Mesh{hash,batch.material,frame};
            if(!upload(mesh,true,refresh)) continue;
            mesh.shell={};
            Instance instance;instance.mesh=&(meshes[hash]=mesh);instance.kind=Kind::screen;instance.blend=batch.blend;
            instance.two_sided=true;instance.categories=REMIXAPI_INSTANCE_CATEGORY_BIT_PARTICLE;
            submit(instance);
        }
        return total;
    }
    // The painted sky is a huge shell around the track. Left in the scene it would
    // shut out the sun, so find it by how much of the upper view it covers.
    bool covers_sky(std::vector<std::array<float,3>> corners,const Matrix& world,const Vector& eye) {
        for(auto& p:corners) {const auto q=world.point({p[0],p[1],p[2]});for(unsigned a=0;a<3;++a) p[a]=float(q[a]);}
        unsigned hits=0;double distance=0;constexpr unsigned total=96;
        for(unsigned i=0;i<total;++i) {
            const auto height=.3+.65*(i+.5)/total,turn=i*2.399963229728653,flat=std::sqrt(1-height*height);
            const Vector ray{flat*std::cos(turn),height,flat*std::sin(turn)};double nearest=1e30;
            for(std::size_t t=0;t+2<corners.size();t+=3) {
                const auto at=[&](std::size_t k) {return Vector{corners[k][0]-eye[0],corners[k][1]-eye[1],corners[k][2]-eye[2]};};
                const auto a=at(t),b=at(t+1),c=at(t+2);
                const Vector e{b[0]-a[0],b[1]-a[1],b[2]-a[2]},f{c[0]-a[0],c[1]-a[1],c[2]-a[2]};
                const auto p=cross(ray,f);const auto d=dot(e,p);if(std::abs(d)<1e-9) continue;
                const Vector s{-a[0],-a[1],-a[2]};const auto u=dot(s,p)/d;if(u<0 || u>1) continue;
                const auto q=cross(s,e);const auto v=dot(ray,q)/d;if(v<0 || u+v>1) continue;
                const auto reach=dot(f,q)/d;if(reach>0) nearest=std::min(nearest,reach);
            }
            if(nearest<1e30) {++hits;distance+=nearest;}
        }
        std::array<float,3> low{1e30f,1e30f,1e30f},high{-1e30f,-1e30f,-1e30f};
        for(const auto& p:corners) for(unsigned a=0;a<3;++a) {low[a]=std::min(low[a],p[a]);high[a]=std::max(high[a],p[a]);}
        note(std::format("cover {}/{} at {:.0f} m, triangles {}, x {:.0f}..{:.0f} y {:.0f}..{:.0f} z {:.0f}..{:.0f} eye {:.0f},{:.0f},{:.0f}",hits,total,hits?distance/hits:0,corners.size()/3,
            low[0],high[0],low[1],high[1],low[2],high[2],eye[0],eye[1],eye[2]));
        return hits*100>=total*12 && distance/hits>200;
    }
    void update_sun() {
        std::array<Vector,1> total{};unsigned count=0;
        for(const auto& i:instances) if(i.has_sun && i.has_world) {
            const auto direction=normalized(i.world.direction(i.sun));
            for(unsigned a=0;a<3;++a) total[0][a]+=direction[a];++count;
        }
        if(count) {sun=normalized(total[0]);sun_valid=true;}
        if(!sun_valid) return;
        constexpr auto degrees=180/std::numbers::pi;
        const auto height=std::clamp(std::asin(std::clamp(sun[1],-1.,1.))*degrees,4.,85.);
        const auto rotation=std::atan2(sun[0]*mirror_x,sun[2])*degrees;
        const auto hour=current_hour();
        double elevation=height;
        switch(hour) {
        case Hour::golden:elevation=18;break;
        case Hour::sunset:elevation=4;break;
        case Hour::dusk:elevation=-3;break;
        case Hour::night:elevation=-35;break;
        default:break;
        }
        // Avoid restarting light history for changes nobody can see.
        auto turn=std::abs(rotation-sent_rotation);turn=std::min(turn,std::abs(360-turn));
        if(hour==sent_hour && std::abs(elevation-sent_elevation)<.75 && std::abs(height-sent_height)<.75 && turn<.75) return;
        sent_hour=hour;sent_elevation=elevation;sent_height=height;sent_rotation=rotation;
        variable("rtx.atmosphere.sunElevation",std::format("{:.2f}",elevation));
        variable("rtx.atmosphere.sunRotation",std::format("{:.2f}",rotation));
        // After dark the light the game aims at its cars is the moon.
        const bool moon=hour==Hour::night || hour==Hour::dusk;
        variable("rtx.atmosphere.moon0.enabled",moon?"True":"False");
        variable("rtx.atmosphere.moon0.elevation",std::format("{:.2f}",height));
        variable("rtx.atmosphere.moon0.rotation",std::format("{:.2f}",hour==Hour::dusk?std::remainder(rotation+180,360.):rotation));
    }
    // Lights -----------------------------------------------------------------
    // One unit of the sky's light is about 8192 lux, so a light of real strength
    // lands at its real ratio to the sun and the moon.
    static constexpr double lux_per_unit=8192;
    std::vector<SceneLight> reported;
    struct Shining {SceneLight light;std::array<float,3> radiance{};std::uint64_t seen=0;};
    std::unordered_map<std::uint64_t,Shining> shining;
    float lamp_gain=1,vehicle_gain=1; // For measurements.
    // Images the lights project (gobos), drawn once each. They shape a lamp's light
    // as its reflector and lens would, which a plain cone cannot.
    enum class Pattern : std::uint8_t {beam,road,flood,sweep,none};
    static constexpr std::array<double,4> pattern_angle{100,160,130,60}; // Full angle across the image.
    std::array<std::uint64_t,4> patterns{};
    std::uint64_t pattern(Pattern kind) {
        if(kind==Pattern::none) return 0;
        auto& known=patterns[std::size_t(kind)];if(known) return known;
        constexpr unsigned width=512,height=256;std::vector<std::uint8_t> pixels(std::size_t(width)*height*4);
        const auto reach=std::tan(pattern_angle[std::size_t(kind)]/360*std::numbers::pi);
        const auto bell=[](double value,double middle,double spread) {const auto d=(value-middle)/spread;return std::exp(-.5*d*d);};
        const auto ease=[](double t) {t=std::clamp(t,0.,1.);return t*t*(3-2*t);};
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            // Where the ray through this texel lands on a plane one unit away.
            const auto u=((x+.5)/width*2-1)*reach,v=(1-(y+.5)/height*2)*reach*height/width;
            const auto across=std::atan(u)*180/std::numbers::pi,up=std::atan(v)*180/std::numbers::pi;double value=0;
            switch(kind) {
            case Pattern::beam: // A dipped headlight: a bright band under a sharp edge, and a wide weak foreground.
                value=(.85*bell(across,0,8)*bell(up,-1.6,1.4)+.3*bell(across,0,18)*bell(up,-4,3)+.06*bell(across,0,26)*bell(up,-11,7))*ease((1.2-up)/1.8)+.006*bell(across,0,25)*bell(up,2,9);break;
            case Pattern::road: { // A street lamp: a long pool along the road, as even as its lens can make it.
                const auto along=std::abs(u),side=std::abs(v);
                const auto even=std::min(.42+std::pow(1+u*u+v*v,1.1)*.1,1.); // Stronger to the sides, where the road is farther away.
                value=even*ease((4.6-along)/2.4)*ease((2.3-side)/1.5);break;
            }
            case Pattern::flood: { // A floodlight: a hard-edged field with the ribs of its glass.
                const auto field=ease((1.9-std::abs(u))/.5)*ease((.95-std::abs(v))/.3);
                value=field*(.82+.18*std::cos(u*26))*(.7+.3*bell(std::hypot(u,v),0,.8));break;
            }
            case Pattern::sweep: // A rotating beacon: a narrow upright fan with a bright core.
                value=.85*bell(across,0,3.5)*bell(up,0,5)+.15*bell(across,0,9)*bell(up,0,10);break;
            case Pattern::none:break;
            }
            // Dark at the border, which the runtime continues outside the image.
            const auto byte=x==0 || y==0 || x+1==width || y+1==height?std::uint8_t(0):std::uint8_t(std::lround(std::clamp(value,0.,1.)*255));
            auto* p=&pixels[(std::size_t(y)*width+x)*4];p[0]=p[1]=p[2]=byte;p[3]=255;
        }
        remixapi_TextureInfoHostImportEXT import{};import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;import.vkFormat=37;
        remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=0xB2BEA300+unsigned(kind);
        info.width=width;info.height=height;info.depth=1;info.mipLevels=1;info.format=REMIXAPI_FORMAT_R8G8B8A8_UNORM;info.data=pixels.data();info.dataSize=pixels.size();
        remixapi_TextureHandle handle=nullptr;const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
        return known=code==REMIXAPI_ERROR_CODE_SUCCESS?info.hash:0;
    }
    // Which way the road runs under a lamp: towards the next one along it. Decided once.
    std::unordered_map<std::uint64_t,Vector> roads;
    Vector road_at(const SceneLight& lamp) {
        if(const auto known=roads.find(lamp.id);known!=roads.end()) return known->second;
        Vector way{};double nearest=90;
        for(const auto& other:reported) if(other.kind==LightKind::lamp && other.size==lamp.size) {
            const Vector d{other.position[0]-lamp.position[0],0.,other.position[2]-lamp.position[2]};const auto distance=length(d);
            if(distance>22 && distance<nearest && std::abs(other.position[1]-lamp.position[1])<12) {nearest=distance;way=normalized(d);}
        }
        if(roads.size()>8192) roads.clear();
        return roads[lamp.id]=way;
    }
    // The cold floodlights high over the airport's apron.
    static bool mast(const SceneLight& light) {return light.size>=5 && light.color[2]>light.color[0]*1.1f;}
    bool place_light(std::uint64_t id,const remixapi_LightInfo& info,bool create) {
        if(create) {
            remixapi_LightHandle handle=nullptr;const auto code=api.CreateLightBatched?api.CreateLightBatched(&info,&handle):api.CreateLight(&info,&handle);
            check(code,"CreateLight");return code==REMIXAPI_ERROR_CODE_SUCCESS;
        }
        const auto code=api.UpdateLightDefinition(reinterpret_cast<remixapi_LightHandle>(id),&info);check(code,"UpdateLightDefinition");
        return code==REMIXAPI_ERROR_CODE_SUCCESS;
    }
    // A lamp in a wall or a ceiling shines from its whole surface, so its light is even and
    // its shadows soft. A small bright ball in front of it would burn a spot into the wall.
    bool send_fixture(const SceneLight& light,const std::array<float,3>& radiance,bool create) {
        remixapi_LightInfoRectEXT rect{};rect.sType=REMIXAPI_STRUCT_TYPE_LIGHT_INFO_RECT_EXT;
        const auto way=normalized({light.direction[0]*mirror_x,light.direction[1],light.direction[2]});
        const Vector along{light.along[0]*mirror_x,light.along[1],light.along[2]};
        const auto across=normalized(cross(way,along)),straight=cross(across,way);constexpr double out=.1;
        rect.position=float3(light.position[0]*mirror_x+way[0]*out,light.position[1]+way[1]*out,light.position[2]+way[2]*out);
        rect.xAxis=float3(straight[0],straight[1],straight[2]);rect.xSize=light.length;
        rect.yAxis=float3(across[0],across[1],across[2]);rect.ySize=light.width;
        rect.direction=float3(way[0],way[1],way[2]);rect.volumetricRadianceScale=1;
        remixapi_LightInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_LIGHT_INFO;info.pNext=&rect;info.hash=light.id;
        info.radiance={radiance[0],radiance[1],radiance[2]};
        return place_light(light.id,info,create);
    }
    bool send_light(const SceneLight& light,const std::array<float,3>& radiance,float radius,bool create) {
        if(light.kind==LightKind::fixture) return send_fixture(light,radiance,create);
        remixapi_LightInfoSphereEXT sphere{};sphere.sType=REMIXAPI_STRUCT_TYPE_LIGHT_INFO_SPHERE_EXT;
        const Vector direction{light.direction[0]*mirror_x,light.direction[1],light.direction[2]};
        // Just outside the glass or the housing, which would keep the light in.
        const bool lamp=light.kind==LightKind::lamp;
        const double out=lamp || light.kind==LightKind::beacon?0:.12;
        sphere.position=float3(light.position[0]*mirror_x+direction[0]*out,light.position[1]+direction[1]*out-(light.size>=5?.4:0),light.position[2]+direction[2]*out);
        sphere.radius=radius;sphere.volumetricRadianceScale=1;
        remixapi_LightInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_LIGHT_INFO;info.pNext=&sphere;info.hash=light.id;
        info.radiance={radiance[0],radiance[1],radiance[2]};info.isDynamic=!lamp;
        remixapi_LightInfoGoboEXT gobo{};
        Pattern image=Pattern::none;Vector aim=direction,top{0,1,0};float cone=85,softness=.4f;
        switch(light.kind) {
        case LightKind::headlight:image=Pattern::beam;cone=52;softness=.1f;break;
        case LightKind::beacon:if(length(direction)>.5) {image=Pattern::sweep;cone=34;softness=.1f;}break;
        case LightKind::lamp:
            if(light.size<5 || light.level_changes) break;
            if(mast(light)) {image=Pattern::flood;cone=72;} else {image=Pattern::road;cone=81;}
            softness=.1f;aim={0,-1,0};
            if(const auto way=road_at(light);length(way)>.5) top=normalized(cross(Vector{way[0]*mirror_x,0.,way[2]},Vector{0,1,0}));
            else if(image==Pattern::road) {image=Pattern::none;softness=.4f;} // A lone lamp lights a round pool.
            else top={0,0,1};
            break;
        default:break;
        }
        if(length(aim)>.5) {
            const auto unit=normalized(aim);
            sphere.shaping_hasvalue=1;sphere.shaping_value.direction=float3(unit[0],unit[1],unit[2]);
            sphere.shaping_value.coneAngleDegrees=cone;sphere.shaping_value.coneSoftness=softness;sphere.shaping_value.focusExponent=0;
            if(const auto hash=pattern(image)) {
                gobo.sType=REMIXAPI_STRUCT_TYPE_LIGHT_INFO_GOBO_EXT;gobo.bodySize=48;gobo.revision=1;gobo.textureHash=hash;
                gobo.up=float3(top[0],top[1],top[2]);gobo.fovDegrees=float(pattern_angle[std::size_t(image)]);gobo.wrapMode=REMIXAPI_LIGHT_GOBO_WRAP_CLAMP;sphere.pNext=&gobo;
            }
        }
        return place_light(light.id,info,create);
    }
    void update_lights(const Vector& eye) {
        if(!api.CreateLight || !api.UpdateLightDefinition || !api.DestroyLight) return;
        const auto hour=current_hour();const bool dark=hour==Hour::night || hour==Hour::dusk;
        unsigned sent=0,lit=0;std::array<unsigned,9> kinds{};
        auto everything=own_lights.empty()?reported:own_lights;gather_fixtures(eye,everything);
        for(const auto& light:everything) {
            const auto known=shining.find(light.id);const bool lamp=light.kind==LightKind::lamp;
            const auto distance=length({light.position[0]-eye[0],light.position[1]-eye[1],light.position[2]-eye[2]});
            if(distance>(known==shining.end()?300:340)) continue;
            // An hour chosen in the menu also switches on what that hour needs.
            const bool follows=lamp || light.kind==LightKind::headlight || light.kind==LightKind::tail;
            double candela=0;float radius=.06f;
            if(options.lights && (light.lit || (dark && follows))) switch(light.kind) {
            case LightKind::lamp:
                // Posts and masts by the size of their flare; runway, tunnel and warning lights are small.
                // A street lamp gives about 5000 candela downwards, for 10 to 20 lux on the road.
                if(light.size>=5) candela=mast(light)?26000:std::clamp(180.*light.size*light.size,3000.,12000.);
                else candela=light.overhead?std::clamp(60.*light.size*light.size,160.,1500.):std::clamp(15.*light.size,60.,250.);
                candela*=options.lamps/100.*lamp_gain;radius=light.size>=5?.25f:.1f;break;
            case LightKind::fixture:
                // Tunnel lighting gives 50 to 100 lux at night, and ten times that by day for eyes used to the sun.
                candela=std::clamp(1200.*light.area,120.,1500.*std::max(1.,light.length/3.5))*options.lamps/100.*lamp_gain*tunnel_hour();break;
            case LightKind::headlight:candela=28000;break;
            case LightKind::tail:candela=14;break;
            case LightKind::brake:candela=90;break;
            case LightKind::indicator:candela=160;break;
            case LightKind::reverse:candela=200;break;
            case LightKind::beacon:candela=length({light.direction[0],light.direction[1],light.direction[2]})>.5?6000:900;radius=.08f;break;
            case LightKind::blast:candela=9000.*light.size;radius=.8f;break; // OURS: an explosion, by the size of its fireball.
            }
            if(!lamp && light.kind!=LightKind::fixture && light.kind!=LightKind::blast) candela*=options.vehicles/100.*vehicle_gain;
            if(light.radius>0) radius=light.radius;
            candela*=light.level;
            if(candela<=0 && known==shining.end()) continue;
            // Display colours to light, at the stated strength whatever the hue.
            Vector color;for(unsigned a=0;a<3;++a) color[a]=std::pow(double(light.color[a]),2.2);
            if(light.kind==LightKind::headlight) color={1,.9,.76};
            else if(lamp && light.overhead && light.size<5) color=whiter(color); // Tunnel lamps the game lights itself.
            const auto strength=std::max(color[0]*.2126+color[1]*.7152+color[2]*.0722,.2);
            std::array<float,3> radiance;const auto face=light.kind==LightKind::fixture?double(light.length)*light.width:std::numbers::pi*radius*radius;
            const auto scale=candela/(face*lux_per_unit)/strength;
            for(unsigned a=0;a<3;++a) radiance[a]=float(color[a]*scale);
            ++kinds[unsigned(light.kind)];lit+=candela>0;
            if(known==shining.end()) {
                if(send_light(light,radiance,radius,true)) {shining[light.id]={light,radiance,frame};++sent;}
                continue;
            }
            auto& now=known->second;now.seen=frame;
            if(now.light.position==light.position && now.light.direction==light.direction && now.radiance==radiance) continue;
            if(send_light(light,radiance,radius,false)) {now.light=light;now.radiance=radiance;++sent;}
        }
        for(auto i=shining.begin();i!=shining.end();) {
            auto& item=i->second;const auto missing=frame-item.seen;
            if(missing>90) {check(api.DestroyLight(reinterpret_cast<remixapi_LightHandle>(i->first)),"DestroyLight");i=shining.erase(i);continue;}
            // A car that left the picture keeps its lights for a moment, then goes dark.
            if(missing>3 && item.radiance!=std::array<float,3>{}) {item.radiance={};send_light(item.light,item.radiance,.1f,false);}
            ++i;
        }
        if(recording()) note(std::format("lights reported={} known={} lit={} sent={} lamps={} heads={} tails={} brakes={} indicators={} reverse={} beacons={} fixtures={} hour={}",
            reported.size(),shining.size(),lit,sent,kinds[0],kinds[1],kinds[2],kinds[3],kinds[4],kinds[5],kinds[6],kinds[7],unsigned(hour)));
        if(recording()) for(unsigned i=0,shown=0;i<everything.size() && shown<60;++i) {
            const auto& l=everything[everything.size()-1-i];const auto d=length({l.position[0]-eye[0],l.position[1]-eye[1],l.position[2]-eye[2]});if(d>120) continue;
            ++shown;note(std::format("  light {:016X} kind={} overhead={} lit={} at ({:.2f},{:.2f},{:.2f}) d={:.1f} dir=({:.2f},{:.2f},{:.2f}) color=({:.2f},{:.2f},{:.2f}) size={:.1f} level={:.2f}",
                l.id,unsigned(l.kind),l.overhead,l.lit,l.position[0],l.position[1],l.position[2],d,l.direction[0],l.direction[1],l.direction[2],l.color[0],l.color[1],l.color[2],l.size,l.level));
        }
    }
    // Which of the game's glows to keep. A glow lies on the line from the eye to its
    // lamp, a little nearer. The ones drawn twice as high as wide stand for the
    // reflection on a wet road, which is traced here.
    unsigned dropped_glows=0;
    bool wanted_glow(std::array<Vector,4>& corner,const Vector& eye) {
        Vector middle{},across{},up{};
        for(unsigned a=0;a<3;++a) {
            middle[a]=(corner[0][a]+corner[1][a]+corner[2][a]+corner[3][a])/4-eye[a];
            across[a]=corner[3][a]-corner[0][a];up[a]=corner[1][a]-corner[0][a];
        }
        if(length(up)>length(across)*1.5) {++dropped_glows;return false;}
        const auto distance=length(middle);const auto ray=normalized(middle);
        const SceneLight* owner=nullptr;std::size_t place=0;double nearest=1;
        for(const auto& light:reported) for(const auto& bulb:light.bulbs) {
            const Vector to{bulb[0]-eye[0],bulb[1]-eye[1],bulb[2]-eye[2]};const auto along=dot(to,ray);
            if(along<distance-1 || along>distance*1.06+4) continue;
            const auto aside=std::sqrt(std::max(dot(to,to)-along*along,0.))/(.1+.004*along);
            if(aside<nearest) {nearest=aside;owner=&light;place=std::size_t(&bulb-light.bulbs.data());}
        }
        bool wanted=options.lamp_glows;
        if(owner) {
            const bool rear=owner->kind==LightKind::tail || owner->kind==LightKind::brake || owner->kind==LightKind::reverse;
            wanted=options.car_glows==2 || (options.car_glows==1 && !(rear && (glowing.contains(owner->id) || moved_glows.contains(owner->id))));
            if(const auto own=moved_glows.find(owner->id);wanted && own!=moved_glows.end() && !own->second.empty()) {
                // On the GT-R the glow hangs at its own lamps. An indicator has one in front and one behind: the one that faces the eye.
                const auto& lamps=own->second;auto n=place%lamps.size();
                if(owner->kind==LightKind::indicator) {
                    const auto reach=[&](const Vector& p) {return length({p[0]-eye[0],p[1]-eye[1],p[2]-eye[2]});};
                    n=0;for(std::size_t i=1;i<lamps.size();++i) if(reach(lamps[i])<reach(lamps[n])) n=i;
                }
                for(auto& c:corner) for(unsigned a=0;a<3;++a) c[a]+=lamps[n][a]-owner->bulbs[place][a];
            }
        }
        dropped_glows+=!wanted;return wanted;
    }

    // Car lamps --------------------------------------------------------------
    // The game paints lamps on its cars and hangs a glow in front of them. Here the
    // painted lamp itself shines: the parts of a car's texture close to the points
    // where the game puts its light become a map of what gives light.
    std::unordered_map<std::uint64_t,Part> parts;           // By mesh, until marked.
    std::unordered_map<std::uint64_t,Lens> lenses;          // By texture.
    std::unordered_set<std::uint64_t> marked,glowing;       // Finished meshes; lights whose lamp shines.
    bool override_ready=false;unsigned lens_pictures=0;
    static std::vector<std::uint8_t> read_colors(const TextureData& data) {
        std::vector<std::uint8_t> result(std::size_t(data.width)*data.height*3);
        const auto put=[&](std::uint32_t x,std::uint32_t y,unsigned r,unsigned g,unsigned b) {
            if(x>=data.width || y>=data.height) return;
            auto* p=&result[(std::size_t(y)*data.width+x)*3];p[0]=std::uint8_t(r);p[1]=std::uint8_t(g);p[2]=std::uint8_t(b);
        };
        if(data.format==TextureFormat::dxt1 || data.format==TextureFormat::dxt3 || data.format==TextureFormat::dxt5) {
            const bool dxt1=data.format==TextureFormat::dxt1;const std::size_t size=dxt1?8:16;const auto across=(data.width+3)/4;
            for(std::uint32_t by=0;by<(data.height+3)/4;++by) for(std::uint32_t bx=0;bx<across;++bx) {
                const auto at=(std::size_t(by)*across+bx)*size+(dxt1?0:8);if(at+8>data.bytes.size()) return result;
                std::uint16_t c[2];std::uint32_t codes;std::memcpy(c,data.bytes.data()+at,4);std::memcpy(&codes,data.bytes.data()+at+4,4);
                std::array<std::array<unsigned,3>,4> color{};
                for(unsigned i=0;i<2;++i) color[i]={expand(c[i]>>11,5),expand((c[i]>>5)&63,6),expand(c[i]&31,5)};
                for(unsigned a=0;a<3;++a) {
                    const auto x=color[0][a],y=color[1][a];
                    if(!dxt1 || c[0]>c[1]) {color[2][a]=(2*x+y)/3;color[3][a]=(x+2*y)/3;} else color[2][a]=(x+y)/2;
                }
                for(unsigned t=0;t<16;++t) {const auto& v=color[(codes>>(t*2))&3];put(bx*4+(t&3),by*4+t/4,v[0],v[1],v[2]);}
            }
            return result;
        }
        const bool linear=data.format==TextureFormat::argb8_linear || data.format==TextureFormat::xrgb8_linear;
        const unsigned size=data.format==TextureFormat::rgb565?2:4;std::uint32_t mask_x=0,mask_y=0;
        for(std::uint32_t bit=1,next=1;bit<data.width || bit<data.height;bit<<=1) {
            if(bit<data.width) {mask_x|=next;next<<=1;}
            if(bit<data.height) {mask_y|=next;next<<=1;}
        }
        std::uint32_t sy=0;
        for(std::uint32_t y=0;y<data.height;++y,sy=(sy-mask_y)&mask_y) {
            std::uint32_t sx=0;
            for(std::uint32_t x=0;x<data.width;++x,sx=(sx-mask_x)&mask_x) {
                const auto at=linear?std::size_t(y)*data.pitch+x*4:std::size_t(sx|sy)*size;if(at+size>data.bytes.size()) continue;
                if(size==2) {std::uint16_t v;std::memcpy(&v,data.bytes.data()+at,2);put(x,y,expand(v>>11,5),expand((v>>5)&63,6),expand(v&31,5));}
                else {const auto* p=reinterpret_cast<const std::uint8_t*>(data.bytes.data()+at);put(x,y,p[2],p[1],p[0]);}
            }
        }
        return result;
    }
    static double ease(double from,double to,double value) {const auto t=std::clamp((value-from)/(to-from),0.,1.);return t*t*(3-2*t);}
    static double redness(const std::uint8_t* c) {return (c[0]-std::max(c[1],c[2]))/255.;}
    static double whiteness(const std::uint8_t* c) {
        const auto high=std::max({c[0],c[1],c[2]}),low=std::min({c[0],c[1],c[2]});return high/255.*(1-.8*(high-low)/std::max<double>(high,1));
    }
    // Remembers the shape of a car part that was just uploaded.
    void keep_part(std::uint64_t mesh,const Texture& image,const TextureData& data) {
        if(!override_ready || marked.contains(mesh) || parts.size()>4096 || data.width>1024 || data.height>1024) return;
        auto& lens=lenses[image.hash];
        if(lens.colors.empty()) {
            lens.width=data.width;lens.height=data.height;lens.colors=read_colors(data);
            std::size_t red=0,pale=0;const auto texels=lens.colors.size()/3;
            for(std::size_t i=0;i<texels;++i) {red+=redness(&lens.colors[i*3])>.25;pale+=whiteness(&lens.colors[i*3])>.6;}
            lens.red=red*4>texels;lens.pale=pale*3>texels;
        }
        Part part;part.triangles=triangle_indices;part.points.reserve(decoded.size());
        for(const auto& v:decoded) part.points.push_back({float(v.position[0]*mirror_x),v.position[1],v.position[2],v.texcoord[0],v.texcoord[1]});
        parts[mesh]=std::move(part);
    }
    // Marks the texels of one part that lie around the given points, in the part's own space.
    static bool mark(Lens& lens,const Part& part,unsigned kind,const std::vector<Vector>& bulbs) {
        const bool rear=kind==1 || kind==2;const double reach=(rear?lens.red:lens.pale)?.15:.24;
        // By colour, and by distance alone for lamps that are not painted in their own colour.
        std::vector<std::pair<std::uint32_t,std::array<std::uint8_t,2>>> found;double chosen=0,plain=0;
        for(std::size_t t=0;t+2<part.triangles.size();t+=3) {
            std::array<const std::array<float,5>*,3> p;for(unsigned j=0;j<3;++j) p[j]=&part.points[part.triangles[t+j]];
            bool close=false;
            for(const auto& bulb:bulbs) {
                bool inside=true;
                for(unsigned a=0;a<3;++a) inside&=bulb[a]>std::min({(*p[0])[a],(*p[1])[a],(*p[2])[a]})-reach && bulb[a]<std::max({(*p[0])[a],(*p[1])[a],(*p[2])[a]})+reach;
                close|=inside;
            }
            if(!close) continue;
            std::array<double,3> u,v;for(unsigned j=0;j<3;++j) {u[j]=double((*p[j])[3])*lens.width-.5;v[j]=double((*p[j])[4])*lens.height-.5;}
            const auto area=(u[1]-u[0])*(v[2]-v[0])-(u[2]-u[0])*(v[1]-v[0]);if(!(std::abs(area)>1e-6) || !std::isfinite(area)) continue;
            const auto u0=std::floor(std::min({u[0],u[1],u[2]})),u1=std::ceil(std::max({u[0],u[1],u[2]})),v0=std::floor(std::min({v[0],v[1],v[2]})),v1=std::ceil(std::max({v[0],v[1],v[2]}));
            if(u1-u0>lens.width+2. || v1-v0>lens.height+2. || std::abs(u0)>1e6 || std::abs(v0)>1e6) continue;
            // Half a texel beyond the edge, so that no seam stays dark.
            const auto border=std::min(1.,.5*std::max({std::hypot(u[1]-u[0],v[1]-v[0]),std::hypot(u[2]-u[0],v[2]-v[0]),std::hypot(u[2]-u[1],v[2]-v[1])})/std::abs(area));
            for(auto y=long(v0);y<=long(v1);++y) for(auto x=long(u0);x<=long(u1);++x) {
                const auto b=((x-u[0])*(v[2]-v[0])-(u[2]-u[0])*(y-v[0]))/area,c=((u[1]-u[0])*(y-v[0])-(x-u[0])*(v[1]-v[0]))/area,a=1-b-c;
                if(a<-border || b<-border || c<-border) continue;
                double distance=1;
                for(const auto& bulb:bulbs) {
                    Vector d;for(unsigned k=0;k<3;++k) d[k]=(*p[0])[k]*a+(*p[1])[k]*b+(*p[2])[k]*c-bulb[k];
                    distance=std::min(distance,length(d));
                }
                if(distance>=reach) continue;
                const auto wrap=[](long value,long size) {value%=size;return std::uint32_t(value<0?value+size:value);};
                const auto texel=wrap(y,long(lens.height))*lens.width+wrap(x,long(lens.width));const auto* color=&lens.colors[std::size_t(texel)*3];
                const auto by_color=(rear?ease(.12,.35,redness(color)):ease(.3,.6,whiteness(color)))*(1-ease(reach*.6,reach,distance)),by_place=1-ease(.05,.1,distance);
                chosen+=by_color;plain+=by_place;
                found.push_back({texel,{std::uint8_t(std::lround(by_color*255)),std::uint8_t(std::lround(by_place*255))}});
            }
        }
        if(found.empty()) return false;
        const unsigned use=chosen<.2*plain?1:0;bool changed=false;auto& places=lens.places[kind];
        if(places.empty()) places.assign(std::size_t(lens.width)*lens.height,0);
        for(const auto& [texel,value]:found) if(value[use]>places[texel]+4) {places[texel]=value[use];changed|=value[use]>24;}
        if(changed) lens.available|=1U<<kind;
        return changed;
    }
    // The light a car's texture gives with these lamps on.
    std::uint64_t lens_picture(std::uint64_t image,const Lens& lens,unsigned lit) {
        const auto hash=handle_hash(mix(mix(mix(0x1E45,image),lit),lens.revision));
        if(const auto found=textures.find(hash);found!=textures.end()) {found->second.last_used=frame;return hash;}
        if(lens_pictures>=2) return 0; // The next frame makes the others.
        ++lens_pictures;
        constexpr std::array<std::array<double,3>,4> colors{{{.6,.55,.47},{.12,.008,.004},{1,.06,.03},{.5,.47,.43}}};
        std::vector<std::array<float,3>> level(std::size_t(lens.width)*lens.height);
        for(unsigned kind=0;kind<4;++kind) if((lit>>kind&1) && !lens.places[kind].empty()) for(std::size_t i=0;i<level.size();++i) if(const auto place=lens.places[kind][i]) {
            // The ribs and edges of the painted glass stay visible.
            const auto* c=&lens.colors[i*3];const auto detail=.35+.65*std::max({c[0],c[1],c[2]})/255.;
            for(unsigned a=0;a<3;++a) level[i][a]=std::max(level[i][a],float(colors[kind][a]*detail*place/255));
        }
        return make_picture(hash,lens.width,lens.height,std::move(level))?hash:0;
    }
    bool make_picture(std::uint64_t hash,std::uint32_t full_width,std::uint32_t full_height,std::vector<std::array<float,3>> level) {
        const Timer timer(costs[cost_picture]);
        std::vector<std::byte> pixels;pixels.reserve(std::size_t(full_width)*full_height*6);auto width=full_width,height=full_height;std::uint32_t levels=0;
        for(;;) {
            ++levels;
            for(const auto& c:level) pixels.insert(pixels.end(),{to_display(c[2]),to_display(c[1]),to_display(c[0]),std::byte{255}});
            if(width==1 && height==1) break;
            const auto w=std::max(1U,width/2),h=std::max(1U,height/2);std::vector<std::array<float,3>> next(std::size_t(w)*h);
            for(std::uint32_t y=0;y<h;++y) for(std::uint32_t x=0;x<w;++x) {
                const auto x0=std::min(x*2,width-1),x1=std::min(x*2+1,width-1),y0=std::min(y*2,height-1),y1=std::min(y*2+1,height-1);
                for(unsigned a=0;a<3;++a) next[std::size_t(y)*w+x][a]=(level[std::size_t(y0)*width+x0][a]+level[std::size_t(y0)*width+x1][a]+level[std::size_t(y1)*width+x0][a]+level[std::size_t(y1)*width+x1][a])/4;
            }
            level=std::move(next);width=w;height=h;
        }
        remixapi_TextureInfoHostImportEXT import{};import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;import.vkFormat=44;
        remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=hash;
        info.width=full_width;info.height=full_height;info.depth=1;info.mipLevels=levels;
        info.format=REMIXAPI_FORMAT_B8G8R8A8_UNORM;info.data=pixels.data();info.dataSize=pixels.size();
        remixapi_TextureHandle handle=nullptr;const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
        if(code!=REMIXAPI_ERROR_CODE_SUCCESS) return false;
        Texture result{hash,full_width,full_height};result.last_used=frame;textures[hash]=result;return true;
    }
    // Bright enough to see in this hour's light, as real lamps are, without drowning the picture.
    float lens_strength() const {
        switch(current_hour()) {
        case Hour::golden:return .8f;case Hour::sunset:return .25f;case Hour::dusk:return .05f;case Hour::night:return .02f;default:return 1.5f;
        }
    }
    // Tunnels are lit more strongly by day, for eyes used to the sun.
    double tunnel_hour() const {
        switch(current_hour()) {case Hour::night:return 1;case Hour::dusk:return 1.5;case Hour::sunset:return 4;case Hour::golden:return 8;default:return 15;}
    }
    // How a painted lamp looks that a light stands for. Several times whiter than the
    // wall around it, but too weak to light the tunnel a second time: what surfaces
    // shed is found by chance, and shows as blotches.
    float lamp_glow() const {return float(.016*tunnel_hour());}
    void light_lenses() {
        glowing.clear();lens_pictures=0;if(!override_ready || !options.car_lenses) return;
        const auto hour=current_hour();const bool dark=hour==Hour::night || hour==Hour::dusk;
        struct Lamp {const SceneLight* light;unsigned kind;bool lit;};std::vector<Lamp> lamps;
        for(const auto& light:reported) {
            const int kind=light.kind==LightKind::headlight?0:light.kind==LightKind::tail?1:light.kind==LightKind::brake?2:light.kind==LightKind::reverse?3:-1;
            if(kind>=0 && !light.bulbs.empty()) lamps.push_back({&light,unsigned(kind),(light.lit || (dark && kind<2)) && light.level>.5f});
        }
        unsigned shining_parts=0;
        for(auto& i:instances) {
            if(!is_car(i.kind) || !i.has_world || i.sky) continue;
            const auto base=materials.find(i.mesh->material);if(base==materials.end() || base->second.surface==Surface::glass) continue;
            const auto found=lenses.find(base->second.texture);if(found==lenses.end()) continue;
            auto& lens=found->second;const auto pending=parts.find(i.mesh->hash);
            if(pending==parts.end() && !lens.available) continue;
            const auto origin=i.world.point({i.mesh->centre[0]*mirror_x,i.mesh->centre[1],i.mesh->centre[2]});
            std::optional<Matrix> back;std::array<std::vector<Vector>,4> bulbs;unsigned lit=0;std::vector<std::uint64_t> owners;bool any=false;
            for(const auto& lamp:lamps) {
                const auto& p=lamp.light->position;if(length({p[0]-origin[0],p[1]-origin[1],p[2]-origin[2]})>i.mesh->radius+.4) continue;
                if(!back && !(back=inverse(i.world))) break;
                const auto local=back->point({p[0],p[1],p[2]});bool inside=true;
                for(unsigned a=0;a<3;++a) inside&=std::abs(local[a]-i.mesh->centre[a]*(a?1:mirror_x))<i.mesh->extent[a]/2+.25;
                if(!inside) continue;
                if(lamp.lit) {lit|=1U<<lamp.kind;owners.push_back(lamp.light->id);}
                if(pending!=parts.end()) for(const auto& b:lamp.light->bulbs) {bulbs[lamp.kind].push_back(back->point({b[0],b[1],b[2]}));any=true;}
            }
            if(any) {
                bool changed=false;for(unsigned kind=0;kind<4;++kind) if(!bulbs[kind].empty()) changed|=mark(lens,pending->second,kind,bulbs[kind]);
                if(changed) ++lens.revision;
                if(!dump.empty()) note(std::format("lamps on mesh={:016X} texture={:016X} {}x{} bulbs={}/{}/{}/{} changed={} available={:X} red={} pale={}",i.mesh->hash,base->second.texture,lens.width,lens.height,
                    bulbs[0].size(),bulbs[1].size(),bulbs[2].size(),bulbs[3].size(),changed,lens.available,lens.red,lens.pale));
                marked.insert(i.mesh->hash);parts.erase(pending);
            }
            lit&=lens.available;if(!lit) continue;
            const auto picture=lens_picture(base->second.texture,lens,lit);const auto image=textures.find(base->second.texture);
            if(!picture || image==textures.end()) continue;
            const auto plain=base->second;
            i.material=material(plain.surface,&image->second,plain.address,plain.paleness,picture,lens_strength()*.5f);
            if(i.material) {++shining_parts;glowing.insert(owners.begin(),owners.end());}
        }
        if(recording()) note(std::format("car lamps: {} parts shine, {} lights, {} textures, {} parts waiting",shining_parts,glowing.size(),lenses.size(),parts.size()));
    }

    // Weather ----------------------------------------------------------------
    RemixOptions options;RemixRace race;
    std::uint32_t sent_track=RemixRace::unknown;unsigned world_changes=0;
    Hour current_hour() const {
        if(options.time>0 && options.time<int(remix_times.size())) return Hour(options.time);
        if(race.track>=courses.size()*2) return Hour::day;
        const auto& course=courses[race.track%courses.size()];return race.weather?course.weather:course.dry;
    }
    // Tells the runtime which of the preset files in remix/weather to show.
    void update_weather() {
        constexpr std::array presets{"","Clear","PartlyCloudy","Cloudy","Overcast","Fog","Storm"};
        static_assert(presets.size()==remix_weathers.size());
        const bool follow=options.weather<=0 || options.weather>=int(presets.size());
        variable("rtx.weather.followGame",follow?"True":"False");
        variable("rtx.weather.preset",follow?"":presets[std::size_t(options.weather)]);
        std::string ids="b2-default";
        if(race.track<courses.size()*2) {
            const std::string id=std::string("b2-")+courses[race.track%courses.size()].id;
            ids=race.weather?id+"-weather,"+id+","+ids:id+","+ids;
        }
        variable("rtx.weather.gameWeather",ids);
        variable("rtx.weather.gameSky","True");
        const auto sky=options.fog==100?std::string():options.fog<=0?std::string("fogVisibilityMeters=0"):
            std::format("fogVisibilityMeters*={:.3f}",100./options.fog);
        if(sky!=sent_sky && api.SetGameValue) {sent_sky=sky;check(api.SetGameValue("__sky.settings",sky.c_str()),"SetGameValue");}
        variable("rtx.atmosphere.nightGainStops",std::format("{}",options.night));
        // Left to the settings files until somebody moves the slider.
        if(options.exposure || variables.contains("rtx.autoExposure.halo.compensationNightStops"))
            variable("rtx.autoExposure.halo.compensationNightStops",std::format("{:.1f}",options.exposure*.5));
        // A new course shares nothing with the last one, so nothing should blend over.
        if(race.track!=sent_track) {
            sent_track=race.track;variable("rtx.skyProvider.worldChangeCount",std::format("{}",++world_changes));
            note(std::format("race track={} weather={} ids={}",int(race.track),race.weather,ids));
        }
    }
    void evict() {
        if(frame%128) return;
        std::erase_if(slots,[&](const auto& i) {return i.second.last_used+600<frame;});
        // What belongs to the track stays for the next lap, which would otherwise build all
        // of it again while driving. A track needs a few tens of megabytes. When it ends,
        // its meshes go a few at a time.
        const bool known=race.track!=RemixRace::unknown;unsigned budget=256;
        release_fixed([&](const Fixed& i) {return i.last_seen+300<frame;}); // Sooner than any mesh.
        for(auto i=meshes.begin();i!=meshes.end() && budget;) {
            const auto& mesh=i->second;const bool stays=known && mesh.lasting && mesh.track==race.track && meshes.size()<12000;
            if(mesh.last_used+(stays?36000:600)>=frame) {++i;continue;}
            --budget;
            api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(i->second.hash));i=meshes.erase(i);
        }
        for(auto i=materials.begin();i!=materials.end();) {
            if(i->second.last_used+(known && i->second.track==race.track && materials.size()<6000?37200:1800)>=frame) {++i;continue;}
            api.DestroyMaterial(reinterpret_cast<remixapi_MaterialHandle>(i->second.hash));i=materials.erase(i);
        }
        for(auto i=textures.begin();i!=textures.end();) {
            if(i->second.last_used+(known && textures.size()<2000?39000:3600)>=frame) {++i;continue;}
            api.DestroyTexture(reinterpret_cast<remixapi_TextureHandle>(i->second.hash));i=textures.erase(i);
        }
        std::erase_if(parts,[&](const auto& i) {return !meshes.contains(i.first);});
        // A texture that comes back later brings its meshes along, which are then marked again.
        if(std::erase_if(lenses,[&](const auto& i) {return !textures.contains(i.first);})) marked.clear();
        if(texture_serials.size()>16384) texture_serials.clear();
    }
    void reset_frame() {
        instances.clear();points.clear();sprites.clear();occurrences.clear();clip_depth.reset();ports.clear();
        depth_draws=skipped=created=decals=cards=last_port=0;depth_written=false;flames.clear();dump_lines.clear();prepared.reset();++frame;
    }
    void hide() {if(visible) {ShowWindow(window,SW_HIDE);visible=false;}}
    void show() {
        POINT origin{};ClientToScreen(parent,&origin);
        if(!visible) {ShowWindow(window,SW_SHOWNOACTIVATE);visible=true;}
        // The runtime's menu follows its window; a child hears nothing when its parent moves.
        if(origin.x!=screen_position.x || origin.y!=screen_position.y) {screen_position=origin;SendMessageW(window,WM_EXITSIZEMOVE,0,0);}
    }
    // The view of a frame that can be path traced.
    struct View {Matrix view,camera;std::array<double,2> lens{};unsigned agreement=0;const char* source="";};
    std::optional<View> prepared;
    unsigned without_scenery=0;
    bool prepare() {
        prepared.reset();
        const auto reject=[&](const char* reason) {
            if(recording()) write_dump(reason,{},{});
            message=reason;previous_view.reset();return false;
        };
        const Port* main=nullptr;
        for(const auto& i:ports) if(i.draws>=12 && i.lenses.size()>=8 && (!main || i.area()>main->area())) main=&i;
        if(recording()) for(const auto& i:ports) note(std::format("viewport scale=({:.1f},{:.1f}) offset=({:.1f},{:.1f}) draws={}",i.rectangle[0],i.rectangle[1],i.rectangle[2],i.rectangle[3],i.draws));
        if(!main || instances.size()<12) return reject("Waiting for a 3D scene");
        viewport=main->rectangle;clip_depth=main->clip_depth;auto lenses=main->lenses;
        // Two large views of similar weight are two players.
        unsigned second=0;for(const auto& i:ports) if(&i!=main && i.area()>main->area()*.6) second=std::max(second,i.draws);
        if(second*3>main->draws) return reject("Split screen uses the original renderer");
        const auto chosen=unsigned(main-ports.data());
        std::erase_if(instances,[&](const Instance& i) {return i.port!=chosen;});
        std::erase_if(points,[&](const Points& i) {return i.port!=chosen;});
        // The game also draws its glows for the small views that cars reflect.
        std::erase_if(sprites,[&](const Sprites& i) {return i.port!=chosen;});
        const auto middle=lenses.size()/2;
        std::ranges::nth_element(lenses,lenses.begin()+std::ptrdiff_t(middle),{},&std::pair<double,double>::first);
        std::array<double,2> lens;lens[0]=lenses[middle].first;
        std::ranges::nth_element(lenses,lenses.begin()+std::ptrdiff_t(middle),{},&std::pair<double,double>::second);
        lens[1]=lenses[middle].second;
        for(auto& i:instances) if(i.clip) for(unsigned j=0;j<4;++j) {i.object.m[0][j]/=lens[0];i.object.m[1][j]/=lens[1];}
        unsigned agreement=0;const char* source="";
        const auto view=find_view(agreement,source);
        const auto camera=view?inverse(*view):std::nullopt;
        if(!camera || !camera->finite()) return reject("The camera could not be identified");
        if(std::abs(dot(normalized(view->row(2)),normalized(view->row(1))))>.02 || std::abs(dot(normalized(view->row(0)),normalized(view->row(1))))>.02)
            return reject("The camera is not a plain perspective view");
        // The car select screen shows a car in front of a picture. A race always has scenery.
        if(std::string_view(source)!="car") without_scenery=0;
        else if(!previous_view || ++without_scenery>10) return reject("Menus keep the original picture");
        prepared=View{*view,*camera,lens,agreement,source};return true;
    }
    // Menus, loading, video and split screen: the original picture fills the
    // Remix view. The runtime composites only frames that have a camera.
    bool present_flat(const Image* image) {
        remixapi_CameraInfoParameterizedEXT parameters{};parameters.sType=REMIXAPI_STRUCT_TYPE_CAMERA_INFO_PARAMETERIZED_EXT;
        parameters.position=float3(0,2,0);parameters.forward=float3(0,0,1);parameters.up=float3(0,1,0);parameters.right=float3(1,0,0);
        parameters.fovYInDegrees=50;parameters.aspect=16.f/9;parameters.nearPlane=.1f;parameters.farPlane=1000;
        remixapi_CameraInfo camera{};camera.sType=REMIXAPI_STRUCT_TYPE_CAMERA_INFO;camera.pNext=&parameters;camera.type=REMIXAPI_CAMERA_TYPE_WORLD;
        check(api.SetupCamera(&camera),"SetupCamera");draw_backdrop();warm_up();
        if(image && !image->rgba.empty())
            check(api.DrawScreenOverlay(image->rgba.data(),image->width,image->height,REMIXAPI_FORMAT_R8G8B8A8_UNORM,1),"DrawScreenOverlay");
        const auto code=api.Present(nullptr);check(code,"Present");return code==REMIXAPI_ERROR_CODE_SUCCESS;
    }
    bool present(const Image* overlay,bool allowed) {
        live_settings();
        if(bodies) {bodies->choose(options.roadster,options.car_set,options.coupe);chosen_remakes=remakes();if(ready()) bodies->upload();bodies->clean(frame);}
        const auto began=Clock::now();bool traced=false;
        struct Finish {
            Impl& i;const Clock::time_point& began;const bool& traced;
            ~Finish() {i.evict();i.present_total=std::chrono::duration<double,std::milli>(Clock::now()-began).count();i.finish_timing(traced);i.reset_frame();}
        } finish{*this,began,traced};
        if(!allowed) {hide();previous_view.reset();return false;}
        if(!ready()) {
            // Keep the original picture visible. The runtime needs an occasional
            // frame to notice that its compiler has finished.
            hide();previous_view.reset();
            if(warm_frames<90 || frame%15==0) present_flat(nullptr);
            return false;
        }
        show();
        if(!prepared) return present_flat(overlay);
        traced=true;
        const auto view=std::optional(prepared->view),camera=std::optional(prepared->camera);
        const auto lens=prepared->lens;const auto agreement=prepared->agreement;const auto* source=prepared->source;
        const auto position=camera->translation();
        const auto forward=normalized(view->row(2)),up=normalized(view->row(1)),right=normalized(view->row(0));

        bool cut=!previous_view;
        if(previous_view) {
            const auto before=*inverse(*previous_view);const auto old=before.translation();
            cut=length({position[0]-old[0],position[1]-old[1],position[2]-old[2]})>15 || dot(normalized(previous_view->row(2)),forward)<.6;
        }
        previous_view=*view;if(cut) {previous_world.clear();retained.clear();}

        // Recover world transforms, reusing the previous bits for things at rest.
        std::map<std::pair<std::uint64_t,unsigned>,Matrix> current;std::unordered_map<std::uint64_t,unsigned> copies;
        const Matrix identity;
        for(auto& i:instances) {
            if(!i.has_world) i.world=*camera*i.object;
            const std::pair key{i.mesh->hash,copies[i.mesh->hash]++};
            if(!is_car(i.kind)) {
                if(near_matrix(i.world,identity,1e-3,.05)) {i.world=identity;i.still=true;}
                else if(const auto old=previous_world.find(key);old!=previous_world.end() && near_matrix(i.world,old->second,4e-4,.008)) {i.world=old->second;i.still=true;}
            }
            current[key]=i.world;
            if(i.sky) continue;
            // Geometry that travels with the camera, or encloses the whole view, is a painted sky.
            const auto centre=i.world.point({i.mesh->centre[0]*mirror_x,i.mesh->centre[1],i.mesh->centre[2]});
            const auto distance=length({centre[0]-position[0],centre[1]-position[1],centre[2]-position[2]});
            const auto t=i.world.translation();
            const auto travel=length({t[0]-position[0],t[1]-position[1],t[2]-position[2]});
            if(i.kind!=Kind::road && i.mesh->radius>60 && travel<3) i.sky=true;
            else if(const auto reach=i.mesh->radius*std::max({length(i.world.row(0)),length(i.world.row(1)),length(i.world.row(2))});!is_car(i.kind) && reach>100 && distance<reach*1.5) {
                if(!i.mesh->shell.empty()) {
                    i.mesh->dome=covers_sky(i.mesh->shell,mirrored(i.world),{position[0]*mirror_x,position[1],position[2]});i.mesh->shell={};
                    note(std::format("shell mesh={:016X} kind={} radius={:.0f} dome={} moves={} depth write={}",i.mesh->hash,kind_name(i.kind),reach,i.mesh->dome,!(i.world.m==identity.m),i.depth_write));
                }
                i.sky=i.mesh->dome;
            } else if(i.mesh->dome) i.sky=true;
        }
        previous_world=std::move(current);find_layers();light_lenses();

        double near_plane=.1,far_plane=5000;
        if(clip_depth) {
            const auto [a,b]=*clip_depth;
            if(a>1 && b<0) {near_plane=std::clamp(-b/a,.02,5.);far_plane=std::clamp(-b/(a-1),100.,20000.);}
        }
        remixapi_CameraInfoFrameEventsEXT events{};events.sType=REMIXAPI_STRUCT_TYPE_CAMERA_INFO_FRAME_EVENTS_EXT;
        events.flags=cut?REMIXAPI_CAMERA_FRAME_EVENT_CAMERA_CUT:0;
        remixapi_CameraInfoParameterizedEXT parameters{};parameters.sType=REMIXAPI_STRUCT_TYPE_CAMERA_INFO_PARAMETERIZED_EXT;
        parameters.pNext=cut?&events:nullptr;
        const auto flipped=[](const Vector& v) {return float3(v[0]*mirror_x,v[1],v[2]);};
        parameters.position=flipped(position);parameters.forward=flipped(forward);parameters.up=flipped(up);parameters.right=flipped(right);
        parameters.fovYInDegrees=float(2*std::atan(1/lens[1])*180/std::numbers::pi);parameters.aspect=float(lens[1]/lens[0]);
        parameters.nearPlane=float(near_plane);parameters.farPlane=float(far_plane);
        remixapi_CameraInfo camera_info{};camera_info.sType=REMIXAPI_STRUCT_TYPE_CAMERA_INFO;camera_info.pNext=&parameters;camera_info.type=REMIXAPI_CAMERA_TYPE_WORLD;
        find_cars();
        update_sun();update_weather();{const Timer timer(costs[cost_lights]);update_lights(position);}
        check(api.SetupCamera(&camera_info),"SetupCamera");

        replace_cars();
        unsigned skies=0,drawn=0,kept=0;
        for(const auto& i:instances) {
            if(i.sky) {++skies;continue;}
            if(i.replaced) {i.mesh->last_used=frame;++drawn;continue;}
            submit(i);++drawn;
            if(options.export_assets && i.mesh->key && i.still) export_place(i); // Not a cone in flight.
            if(is_car(i.kind) || !(i.opaque || i.categories&REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_STATIC) || !(i.world.m==identity.m)) continue;
            retained[{i.mesh->hash,0}]={i,frame};
        }
        // The game draws only what its camera sees. Keep scenery that just left
        // the view, so it still casts shadows and appears in reflections.
        const auto half_x=std::atan(1/lens[0]),half_y=std::atan(1/lens[1]);
        for(auto i=retained.begin();i!=retained.end();) {
            auto& item=i->second;
            if(item.last_seen==frame) {++i;continue;}
            const auto& mesh=*item.instance.mesh;const Vector centre{mesh.centre[0]*mirror_x,mesh.centre[1],mesh.centre[2]};
            const auto local=view->point(centre);const auto distance=length(local);
            const auto outside=[&](double axis,double half) {return std::abs(axis)*std::cos(half)-local[2]*std::sin(half)>mesh.radius;};
            const bool hidden=local[2]<-mesh.radius || outside(local[0],half_x) || outside(local[1],half_y);
            if(!hidden || distance-mesh.radius>350 || item.last_seen+3600<frame || !meshes.contains(i->first.first)) {i=retained.erase(i);continue;}
            submit(item.instance);++kept;++i;
        }
        finish_fixed();
        dropped_glows=0;draw_flames();draw_particles(*camera,lens);const auto billboards=draw_unprojected(*camera,lens);
        if(recording()) note(std::format("glows left out: {}",dropped_glows));
        if(const Timer timer(costs[cost_overlay]);overlay && !overlay->rgba.empty())
            check(api.DrawScreenOverlay(overlay->rgba.data(),overlay->width,overlay->height,REMIXAPI_FORMAT_R8G8B8A8_UNORM,1),"DrawScreenOverlay");
        if(recording()) {
            write_dump(std::format("view={} agreement={} lens=({:.4f},{:.4f}) near={:.3f} far={:.1f} cut={} drawn={} sky={} kept={} points={} sprites={} skipped={} created={} meshes={} textures={} materials={} sun=({:.2f},{:.2f},{:.2f}) elevation={:.1f} rotation={:.1f}",
                source,agreement,lens[0],lens[1],near_plane,far_plane,cut,drawn,skies,kept,points.size(),billboards,skipped,created,meshes.size(),textures.size(),materials.size(),sun[0],sun[1],sun[2],sent_elevation,sent_rotation),position,forward);
        }
        remixapi_ErrorCode code;{const Timer timer(costs[cost_present]);code=api.Present(nullptr);}check(code,"Present");
        message=std::format("Path tracing: {} objects",drawn+kept);
        return code==REMIXAPI_ERROR_CODE_SUCCESS;
    }
    void write_dump(const std::string& summary,const Vector& position,const Vector& forward) {
        note(summary+std::format(" position=({:.2f},{:.2f},{:.2f}) forward=({:.3f},{:.3f},{:.3f})",position[0],position[1],position[2],forward[0],forward[1],forward[2]));
        for(const auto& line:dump_lines) dump_stream<<"  "<<line<<'\n';
        for(const auto& i:instances) if(i.sky) dump_stream<<"  sky order="<<i.order<<std::format(" mesh={:016X}\n",i.mesh->hash);
        dump_stream.flush();
    }
};
constexpr std::string_view wrong_runtime="The runtime in the remix folder is not RTX Remix Plus 2.2 or newer. Replace it with the Remix Plus download for x64 games.";
bool Remix::supported() {return true;}
Remix::Remix(void* parent_window,const std::filesystem::path& folder):impl_(std::make_unique<Impl>()) {
    auto& r=*impl_;r.parent=static_cast<HWND>(parent_window);
    const auto runtime=std::filesystem::absolute(folder)/"d3d9.dll";
    if(!std::filesystem::is_regular_file(runtime))
        throw std::runtime_error("RTX Remix Plus is missing. Unpack its download for x64 games into "+path_text(folder)+".");
    if(const auto* path=_wgetenv(L"B2_REMIX_DUMP")) r.dump=path;
    else if(std::filesystem::is_regular_file(std::filesystem::absolute(folder)/"diagnostics.on")) {
        // Kept beside the runtime: the last run and the one before it.
        r.slow_path=std::filesystem::absolute(folder)/"slow-frames.log";
        r.dump=std::filesystem::absolute(folder)/"diagnostics.log";std::error_code error;
        auto before=r.dump;before.replace_extension(".prev.log");std::filesystem::rename(r.dump,before,error);
    }
    r.read_mod_lists();
    // The scene setup belongs to this game. An explicit user choice still wins.
    const auto config=std::filesystem::absolute(folder)/"burnout2.conf";
    if(!GetEnvironmentVariableW(L"DXVK_RTX_CONFIG_FILE",nullptr,0) && std::filesystem::is_regular_file(config)) {
        auto files=config.wstring();
        if(std::filesystem::is_regular_file("rtx.conf")) files+=L","+std::filesystem::absolute("rtx.conf").wstring();
        SetEnvironmentVariableW(L"DXVK_RTX_CONFIG_FILE",files.c_str());
    }
    static const ATOM window_class=[] {
        WNDCLASSEXW description{};description.cbSize=sizeof(description);description.lpfnWndProc=remix_window;
        description.hInstance=GetModuleHandleW(nullptr);description.lpszClassName=L"Burnout2RemixView";
        return RegisterClassExW(&description);
    }();
    if(!window_class) throw std::runtime_error("The RTX Remix view could not be registered.");
    RECT client{};GetClientRect(r.parent,&client);
    SetWindowLongPtrW(r.parent,GWL_STYLE,GetWindowLongPtrW(r.parent,GWL_STYLE)|WS_CLIPCHILDREN);
    r.rectangle={0,0,std::max(client.right,1L),std::max(client.bottom,1L)};
    r.window=CreateWindowExW(WS_EX_NOPARENTNOTIFY,L"Burnout2RemixView",L"",WS_CHILD|WS_CLIPSIBLINGS,0,0,r.rectangle.right,r.rectangle.bottom,
        r.parent,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!r.window) throw std::runtime_error("The RTX Remix view could not be created.");
    // Remix Plus 2.2 is the first with everything used here: the materials, the sky and the weather.
    auto code=remixapi_lib_loadRemixDllAndInitializeMinVersion(runtime.c_str(),REMIXAPI_VERSION_MAKE(1,13,0),&r.api,&r.library,&r.version);
    if(code!=REMIXAPI_ERROR_CODE_SUCCESS) {
        DestroyWindow(r.window);r.window=nullptr;
        if(code==REMIXAPI_ERROR_CODE_INCOMPATIBLE_VERSION || code==REMIXAPI_ERROR_CODE_GET_PROC_ADDRESS_FAILURE || code==REMIXAPI_ERROR_CODE_LOAD_LIBRARY_FAILURE)
            throw std::runtime_error(std::string(wrong_runtime));
        throw std::runtime_error(std::format("RTX Remix could not start: {} ({}).",error_name(code),unsigned(code)));
    }
    remixapi_StartupInfo startup{};startup.sType=REMIXAPI_STRUCT_TYPE_STARTUP_INFO;startup.hwnd=r.window;startup.combineGuiInFinalColor=1;
    code=r.api.Startup(&startup);
    if(code!=REMIXAPI_ERROR_CODE_SUCCESS) {
        remixapi_lib_shutdownAndUnloadRemixDll(&r.api,r.library);DestroyWindow(r.window);r.window=nullptr;
        throw std::runtime_error(std::format("RTX Remix could not create its device: {} ({}). A ray tracing graphics card and a current driver are required.",error_name(code),unsigned(code)));
    }
    if(const auto query=reinterpret_cast<PFN_remixapi_GetInstanceMaterialOverrideVersion>(GetProcAddress(r.library,"remixapi_GetInstanceMaterialOverrideVersion"))) r.override_ready=query()>=1;
    r.bodies=std::make_unique<RemixCars>(r.api,std::filesystem::absolute(folder)/"cars",[&r](const std::string& text) {r.note(text);});
    r.log_path=std::filesystem::absolute("rtx-remix/logs/remix-dxvk.log");r.find_replaced();
    r.note(std::format("started, api {}.{}.{}",r.version>>48,(r.version>>16)&0xFFFFFFFF,r.version&0xFFFF));
}
Remix::~Remix() {
    auto& r=*impl_;
    r.write_census();
    r.bodies.reset();
    if(r.api.Shutdown) {
        for(const auto& [id,light]:r.shining) r.api.DestroyLight(reinterpret_cast<remixapi_LightHandle>(id));
        r.release_fixed([](const Fixed&) {return true;});
        for(const auto& [hash,mesh]:r.meshes) r.api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(hash));
        for(const auto& [hash,material]:r.materials) r.api.DestroyMaterial(reinterpret_cast<remixapi_MaterialHandle>(hash));
        for(const auto& [hash,texture]:r.textures) r.api.DestroyTexture(reinterpret_cast<remixapi_TextureHandle>(hash));
        remixapi_lib_shutdownAndUnloadRemixDll(&r.api,r.library);
    }
    if(r.window) DestroyWindow(r.window);
}
bool Remix::draw(const RemixDraw& draw) {if(impl_->over_scene(draw)) return true;impl_->draw(draw);return false;}
bool Remix::prepare() {return impl_->prepare();}
void Remix::discard() {impl_->evict();impl_->reset_frame();}
bool Remix::present(const Image* overlay,bool allowed) {return impl_->present(overlay,allowed);}
void Remix::image_rectangle(int x,int y,int width,int height) {
    auto& r=*impl_;const RECT next{x,y,x+std::max(width,1),y+std::max(height,1)};
    if(EqualRect(&next,&r.rectangle)) return;
    r.rectangle=next;SetWindowPos(r.window,HWND_TOP,x,y,next.right-x,next.bottom-y,SWP_NOACTIVATE|SWP_NOOWNERZORDER);
}
void Remix::hide() {impl_->hide();}
bool Remix::ready() const {return impl_->settled && impl_->warm_frames>=90;}
void Remix::options(const RemixOptions& options) {
    if(impl_->options.export_assets && !options.export_assets) impl_->write_census();
    impl_->options=options;
}
void Remix::race(const RemixRace& race) {
    if(race.track!=impl_->race.track || race.weather!=impl_->race.weather) {impl_->ambient={};impl_->write_census();}
    impl_->race=race;
}
void Remix::lights(std::vector<SceneLight> lights) {impl_->reported=std::move(lights);}
void Remix::fire(std::vector<flame::Card> puffs) {impl_->flames=std::move(puffs);}
void Remix::vsync(bool enabled) {impl_->variable("rtx.enableVsync",enabled?"1":"0");}
std::string Remix::status() const {return impl_->message;}
}
#endif
