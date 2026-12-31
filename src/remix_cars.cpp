#include "remix_cars.h"
#include "remix.h"
#ifdef _WIN32
#include <windows.h>
#include "../third_party/remix/remix_c.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <execution>
#include <format>
#include <fstream>
#include <future>
#include <map>
#include <tuple>
#include <unordered_map>

namespace b2 {
namespace {
using Placement=RemixCars::Placement;using Point=RemixCars::Point;using Vec=std::array<double,3>;
std::uint64_t mix(std::uint64_t hash,std::uint64_t value) {
    hash^=value*0x9E3779B97F4A7C15ULL;hash=std::rotl(hash,29)*0xBF58476D1CE4E5B9ULL;return hash^(hash>>32);
}
Vec cross(const Vec& a,const Vec& b) {return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
double dot(const Vec& a,const Vec& b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
Vec operator*(double s,const Vec& a) {return {a[0]*s,a[1]*s,a[2]*s};}
Vec unit(const Vec& a) {const auto n=std::sqrt(dot(a,a));return n>1e-12?Vec{a[0]/n,a[1]/n,a[2]/n}:Vec{1,0,0};}
Vec column(const Placement& m,unsigned j) {return {m[0][j],m[1][j],m[2][j]};}
Placement columns(const Vec& x,const Vec& y,const Vec& z,const Vec& t) {
    Placement r;for(unsigned i=0;i<3;++i) r[i]={x[i],y[i],z[i],t[i]};return r;
}
Placement times(const Placement& a,const Placement& b) {
    Placement r{};for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j) r[i][j]=a[i][0]*b[0][j]+a[i][1]*b[1][j]+a[i][2]*b[2][j]+(j==3?a[i][3]:0);return r;
}
double determinant(const Placement& m) {return dot(column(m,0),cross(column(m,1),column(m,2)));}
Placement inverse(const Placement& m) {
    const Vec r0{m[0][0],m[0][1],m[0][2]},r1{m[1][0],m[1][1],m[1][2]},r2{m[2][0],m[2][1],m[2][2]};
    const auto c0=cross(r1,r2),c1=cross(r2,r0),c2=cross(r0,r1);const auto d=dot(r0,c0);Placement r{};
    for(unsigned i=0;i<3;++i) {r[i]={c0[i]/d,c1[i]/d,c2[i]/d,0};r[i][3]=-(r[i][0]*m[0][3]+r[i][1]*m[1][3]+r[i][2]*m[2][3]);}
    return r;
}
#pragma pack(push,1)
struct Vertex {float p[3],n[3],u[2];std::uint32_t c;};
struct Paint {char name[16];std::int32_t kind,lamp,albedo,normal;float color[3],rough,metal,coat,glow,shine[3];};
struct Entry {std::uint32_t role,corner,spin,paint,vertices,triangles;};
struct Maps {std::int32_t rough=-1,metal=-1,glow=-1,tinted=0;}; // Of the cars of the set.
#pragma pack(pop)
struct Binding {std::array<std::uint16_t,8> beside;std::array<std::uint8_t,8> weight;};
static_assert(sizeof(Vertex)==36 && sizeof(Paint)==72 && sizeof(Binding)==24);
struct Piece {Entry entry{};std::vector<Vertex> vertices;std::vector<Binding> bindings;std::vector<std::uint32_t> indices;std::vector<remixapi_Float2D> flakes;std::uint64_t mesh=0;bool sent=false;}; // Flakes: a second mapping in metres, for the grain of a paint.
struct Image {std::uint32_t width=0,height=0,color=0,format=37,levels=0;std::vector<std::uint8_t> texels;std::uint64_t hash=0;bool sent=false;};
struct Role {std::string name;Point pivot{};std::vector<Point> rest;};
struct Model {
    std::vector<Role> roles;std::array<Point,4> corners{};std::array<std::array<float,5>,4> wheels{};
    std::vector<Paint> paints;std::vector<Image> images;std::vector<Piece> pieces;
    std::vector<Maps> maps;std::vector<std::pair<std::uint64_t,std::uint64_t>> sheets; // The game's sheet for each livery, and the image that replaces it.
    std::size_t wheel=0;bool lowered=false,complete=false;std::size_t next=0;std::string problem;
};
bool bodywork(const Paint& paint) {const std::string_view name(paint.name,strnlen(paint.name,16));return name=="paint" || name=="red" || name=="stripe";}
// The grain of a paint needs an even mapping wherever the paint is: each triangle is seen along the axis it
// faces. Points where that changes are doubled.
// The runtime takes the direction in which a flake leans from the first mapping, that of the sheet of colours.
// There, plain paint is squashed to a point or a line, which gives none. Such triangles get one point of the
// sheet, from the middle of a triangle within four texels, and the even mapping at less than two texels.
void map_flakes(Piece& piece) {
    std::unordered_map<std::uint64_t,std::uint32_t> known;std::unordered_map<std::uint64_t,std::array<float,2>> plain;
    const auto old=std::move(piece.vertices);const auto bindings=std::move(piece.bindings);piece.vertices.clear();piece.bindings.clear();
    for(std::size_t i=0;i+2<piece.indices.size();i+=3) {
        Vec n{};for(unsigned k=0;k<3;++k) for(unsigned a=0;a<3;++a) n[a]+=old[piece.indices[i+k]].n[a];
        unsigned axis=0;for(unsigned a=1;a<3;++a) if(std::abs(n[a])>std::abs(n[axis])) axis=a;
        const std::array<const Vertex*,3> v{&old[piece.indices[i]],&old[piece.indices[i+1]],&old[piece.indices[i+2]]};
        const auto even=[&](const Vertex& p) {return remixapi_Float2D{p.p[axis==0?2:0],p.p[axis==1?2:1]};};
        const auto area=[](double ax,double ay,double bx,double by) {return std::abs(ax*by-ay*bx);};const auto a=even(*v[0]),b=even(*v[1]),c=even(*v[2]);
        const bool squashed=area(v[1]->u[0]-v[0]->u[0],v[1]->u[1]-v[0]->u[1],v[2]->u[0]-v[0]->u[0],v[2]->u[1]-v[0]->u[1])<2e-3*area(b.x-a.x,b.y-a.y,c.x-a.x,c.y-a.y);
        std::uint64_t cell=0;std::array<float,2> spot{};
        if(squashed) {
            for(unsigned k=0;k<2;++k) spot[k]=(v[0]->u[k]+v[1]->u[k]+v[2]->u[k])/3;
            const auto part=[](float x) {return std::uint64_t(std::int64_t(std::floor(x*256))&0x3FFF);};
            cell=part(spot[0])<<14|part(spot[1])|1ULL<<28;spot=plain.try_emplace(cell,spot).first->second;
        }
        for(unsigned k=0;k<3;++k) {
            auto& index=piece.indices[i+k];const auto [at,fresh]=known.try_emplace(cell<<34|std::uint64_t(index)*3+axis,std::uint32_t(piece.vertices.size()));
            if(fresh) {
                const auto e=even(*v[k]);piece.vertices.push_back(*v[k]);piece.bindings.push_back(bindings[index]);piece.flakes.push_back(e);
                if(squashed) {auto& u=piece.vertices.back().u;u[0]=spot[0]+e.x*5e-4f;u[1]=spot[1]+e.y*5e-4f;}
            }
            index=at->second;
        }
    }
    piece.entry.vertices=std::uint32_t(piece.vertices.size());
}
std::unique_ptr<Model> read(const std::filesystem::path& path,std::uint64_t seed,bool outline=false) {
    auto model=std::make_unique<Model>();std::ifstream file(path,std::ios::binary);
    const auto fail=[&](const char* text) {model->problem=text;return std::move(model);};
    if(!file) return fail("the file is missing");
    const auto get=[&](auto* to,std::size_t count) {file.read(reinterpret_cast<char*>(to),std::streamsize(sizeof(*to)*count));return bool(file);};
    char magic[8];std::uint32_t head[5]{};if(!get(magic,8) || std::memcmp(magic,"B2CAR\0\0",7) || (magic[7]!=2 && magic[7]!=3)) return fail("not a car file of this version");
    const bool set=magic[7]==3; // Of the set: compressed pictures, more maps and liveries.
    if(!get(head,set?5:4) || head[0]>32 || head[0]<2 || head[1]>512 || head[2]>64 || head[3]>4096 || head[4]>16) return fail("not a car file of this version");
    for(unsigned i=0;i<head[0];++i) {
        char name[17]{};Role role;std::uint32_t count=0;if(!get(name,16) || !get(role.pivot.data(),3) || !get(&count,1) || count>65535) return fail("damaged");
        role.name=name;role.rest.resize(count);if(!get(role.rest.data(),count)) return fail("damaged");model->roles.push_back(std::move(role));
    }
    model->wheel=head[0]-1;if(outline) return model;
    if(!get(model->corners.data(),4) || !get(model->wheels.data(),4)) return fail("damaged");
    for(const auto& w:model->wheels) model->lowered|=std::abs(w[3])>.01f;
    model->sheets.resize(head[4]);if(head[4] && !get(model->sheets.data(),head[4])) return fail("damaged");
    for(const auto& [key,image]:model->sheets) if(image>=head[2]) return fail("damaged");
    model->paints.resize(head[1]);model->maps.resize(head[1]);
    for(unsigned i=0;i<head[1];++i) {
        if(!get(&model->paints[i],1) || (set && !get(&model->maps[i],1))) return fail("damaged");
        const auto& p=model->paints[i];const auto& m=model->maps[i];for(const auto n:{p.albedo,p.normal,m.rough,m.metal,m.glow}) if(n>=int(head[2])) return fail("damaged");
    }
    if(set) for(unsigned i=0;i<head[2];++i) {
        Image image;std::uint32_t about[6];if(!get(about,6) || about[0]>8192 || about[1]>8192 || about[5]>200000000) return fail("damaged");
        image.width=about[0];image.height=about[1];image.color=about[2];image.format=about[3];image.levels=about[4];image.hash=mix(mix(0xCA7E,seed),i)|1;
        image.texels.resize(about[5]);if(!get(image.texels.data(),image.texels.size())) return fail("damaged");model->images.push_back(std::move(image));
    } else for(unsigned i=0;i<head[2];++i) {
        Image image;std::uint32_t size[3];if(!get(size,3) || size[0]>4096 || size[1]>4096) return fail("damaged");
        image.width=size[0];image.height=size[1];image.color=size[2];image.hash=mix(mix(0xCA7E,seed),i)|1;
        image.texels.resize(std::size_t(size[0])*size[1]*4);if(!get(image.texels.data(),image.texels.size())) return fail("damaged");
        // Smaller copies, each half the size of the last.
        auto w=size[0],h=size[1];std::size_t from=0;
        while(w>1 || h>1) {
            const auto nw=std::max(w/2,1U),nh=std::max(h/2,1U);const auto to=image.texels.size();image.texels.resize(to+std::size_t(nw)*nh*4);
            for(unsigned y=0;y<nh;++y) for(unsigned x=0;x<nw;++x) for(unsigned c=0;c<4;++c) {
                unsigned sum=0;for(unsigned k=0;k<4;++k) sum+=image.texels[from+(std::size_t(std::min(y*2+(k>>1),h-1))*w+std::min(x*2+(k&1),w-1))*4+c];
                image.texels[to+(std::size_t(y)*nw+x)*4+c]=std::uint8_t((sum+2)/4);
            }
            from=to;w=nw;h=nh;
        }
        image.levels=std::uint32_t(std::bit_width(std::max(image.width,image.height)));model->images.push_back(std::move(image));
    }
    std::vector<Entry> table(head[3]);if(!get(table.data(),table.size())) return fail("damaged");
    for(const auto& e:table) {
        if(e.vertices>4000000 || e.triangles>8000000 || e.role>=head[0] || e.paint>=head[1] || e.corner>3) return fail("damaged");
        Piece piece;piece.entry=e;piece.vertices.resize(e.vertices);piece.bindings.resize(e.vertices);piece.indices.resize(std::size_t(e.triangles)*3);
        std::vector<std::uint16_t> beside(std::size_t(e.vertices)*8);std::vector<std::uint8_t> weight(beside.size());
        if(!get(piece.vertices.data(),e.vertices) || !get(beside.data(),beside.size()) || !get(weight.data(),weight.size()) || !get(piece.indices.data(),piece.indices.size())) return fail("damaged");
        const auto limit=model->roles[e.role].rest.size();
        for(std::size_t v=0;v<e.vertices;++v) for(unsigned k=0;k<8;++k) {
            if(beside[v*8+k]>=limit) return fail("damaged");
            piece.bindings[v].beside[k]=beside[v*8+k];piece.bindings[v].weight[k]=weight[v*8+k];
        }
        for(const auto i:piece.indices) if(i>=e.vertices) return fail("damaged");
        // Mirrored along X like everything the runtime gets, which turns the triangles round.
        for(std::size_t i=0;i<piece.indices.size();i+=3) std::swap(piece.indices[i+1],piece.indices[i+2]);
        for(auto& v:piece.vertices) {v.p[0]=-v.p[0];v.n[0]=-v.n[0];}
        if(bodywork(model->paints[e.paint])) map_flakes(piece);
        piece.mesh=mix(mix(0xCA4E5,seed),model->pieces.size())|1;model->pieces.push_back(std::move(piece));
    }
    return model;
}
void fill(remixapi_HardcodedVertex& to,const Vertex& v) {
    std::memset(&to,0,sizeof(to));std::memcpy(to.position,v.p,12);std::memcpy(to.normal,v.n,12);to.texcoord[0]=v.u[0];to.texcoord[1]=v.u[1];to.color=v.c;
}
}
struct RemixCars::Impl {
    remixapi_Interface& api;std::filesystem::path folder;std::function<void(const std::string&)> note;
    // One car each: 1 yellow, 2 GT-R, 3 the race coupe, then the set in the order of its names. The outline tells its parts, the model draws it.
    struct Slot {std::filesystem::path path;std::string name;std::unique_ptr<Model> outline,model;std::future<std::unique_ptr<Model>> loading;bool tried=false,active=false;};
    std::vector<Slot> slots;int roadster=-1,coupe=-1;bool set=false,listed=false;
    std::unordered_map<std::uint64_t,bool> materials;std::unordered_map<unsigned,double> lifted; // By car.
    // A dented copy of one piece, for one car.
    struct Dent {std::uint64_t mesh=0,shape=0,used=0,updated=0;bool bent=false,sent=false;std::vector<Point> applied;std::vector<remixapi_HardcodedVertex> vertices;};
    std::map<std::pair<unsigned,std::uint32_t>,Dent> dents; // Car, piece.
    unsigned errors=0;
    void check(remixapi_ErrorCode code,const char* what) {if(code!=REMIXAPI_ERROR_CODE_SUCCESS && errors++<20) note(std::format("remastered car: {} failed with {}",what,unsigned(code)));}
    void list() {
        grain_file=folder/"paint"/"glitter.bin";listed=true;slots.resize(4);slots[3].path=folder/"coupe_gt.b2car";slots[3].name="coupe_gt";slots[1].path=folder/"yellow.b2car";slots[1].name="yellow";slots[2].path=folder/"gtr.b2car";slots[2].name="gtr";
        std::error_code error;std::vector<std::filesystem::path> found;
        for(const auto& f:std::filesystem::directory_iterator(folder/"set",error)) if(f.path().extension()==".b2car") found.push_back(f.path());
        std::sort(found.begin(),found.end());for(const auto& f:found) {slots.emplace_back();slots.back().path=f;slots.back().name=f.stem().string();}
        for(std::size_t i=1;i<slots.size();++i) {
            auto& s=slots[i];s.outline=read(s.path,i,true);if(!s.outline->problem.empty()) {note(std::format("remastered car {} cannot be used: {}",s.name,s.outline->problem));s.outline.reset();}
        }
        note(std::format("remastered cars: {} of the set",found.size()));
    }
    const Model* outline(int i) const {return i>0 && std::size_t(i)<slots.size() && slots[std::size_t(i)].active?slots[std::size_t(i)].outline.get():nullptr;}
    Model* model(int i) const {if(!outline(i)) return nullptr;auto* m=slots[std::size_t(i)].model.get();return m && m->problem.empty()?m:nullptr;}
    void collect() {
        for(auto& s:slots) if(s.loading.valid() && s.loading.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            s.model=s.loading.get();const auto& m=*s.model;
            note(m.problem.empty()?std::format("remastered car {}: {} pieces, {} materials loaded",s.name,m.pieces.size(),m.paints.size()):std::format("remastered car {} cannot be used: {}",s.name,m.problem));
        }
    }
    // An image goes to the graphics card when a material first needs it.
    std::wstring picture(Model& m,std::int64_t index) {
        if(index<0) return {};
        auto& image=m.images[std::size_t(index)];if(!image.sent) {image.sent=true;
            remixapi_TextureInfoHostImportEXT import{};import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;
            import.vkFormat=image.format;import.encoding=image.color?REMIXAPI_TEXTURE_ENCODING_NONE:REMIXAPI_TEXTURE_ENCODING_NORMAL_TANGENT_XY;
            remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=image.hash;
            info.width=image.width;info.height=image.height;info.depth=1;info.mipLevels=image.levels;
            info.format=image.format==145?REMIXAPI_FORMAT_BC7_UNORM:image.format==141?REMIXAPI_FORMAT_BC5_UNORM:REMIXAPI_FORMAT_R8G8B8A8_UNORM;info.data=image.texels.data();info.dataSize=image.texels.size();
            remixapi_TextureHandle handle=nullptr;check(api.CreateTexture(&info,&handle),"CreateTexture");
        }
        return std::format(L"0x{:016X}",image.hash);
    }
    // Bodywork takes the finish the settings give every car; see Surface::paint in remix.cpp.
    int finish=0,lacquer=100;bool rain=false;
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
    // Livery: the image in place of the car's first sheet. Tint: how the game colours it.
    // Scattered flakes of metal in the paint, made with Patina: how each leans, and how much light it catches.
    // The paint between them is flat, because the lacquer follows the same surface and has to stay smooth.
    std::uint64_t grain=0,lean=0;bool grain_tried=false;std::filesystem::path grain_file;
    void read_grain() {
        grain_tried=true;constexpr int size=1024;std::vector<std::uint8_t> level(size*size*3);std::ifstream file(grain_file,std::ios::binary);
        if(!file.read(reinterpret_cast<char*>(level.data()),std::streamsize(level.size()))) return;
        std::vector<std::uint8_t> seen,tilt;unsigned levels=0;
        for(int w=size;;w/=2) {
            ++levels;for(int i=0;i<w*w;++i) {const auto* v=&level[std::size_t(i)*3];seen.insert(seen.end(),{v[2],v[2],v[2],255});tilt.insert(tilt.end(),{v[0],v[1],255,255});}
            if(w==1) break;
            std::vector<std::uint8_t> next(std::size_t(w/2)*std::size_t(w/2)*3);
            for(int y=0;y<w/2;++y) for(int x=0;x<w/2;++x) for(int a=0;a<3;++a) {int t=2;for(int k=0;k<4;++k) t+=level[std::size_t(((y*2+(k>>1))*w+x*2+(k&1))*3+a)];next[std::size_t((y*(w/2)+x)*3+a)]=std::uint8_t(a<2?128+(t/4-128)*7/10:t/4);} // From afar the paint is smooth.
            level=std::move(next);
        }
        const auto send=[&](const std::vector<std::uint8_t>& texels,std::uint32_t encoding,std::uint64_t hash)->std::uint64_t {
            remixapi_TextureInfoHostImportEXT import{};import.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO_HOST_IMPORT_EXT;import.vkFormat=37;import.encoding=encoding;
            remixapi_TextureInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_TEXTURE_INFO;info.pNext=&import;info.hash=hash;info.width=info.height=size;info.depth=1;info.mipLevels=levels;
            info.format=REMIXAPI_FORMAT_R8G8B8A8_UNORM;info.data=texels.data();info.dataSize=texels.size();remixapi_TextureHandle handle=nullptr;const auto code=api.CreateTexture(&info,&handle);check(code,"CreateTexture");
            return code==REMIXAPI_ERROR_CODE_SUCCESS?hash:0;
        };
        grain=send(seen,REMIXAPI_TEXTURE_ENCODING_NONE,0xF1A5E0000A11CE5ULL);lean=send(tilt,REMIXAPI_TEXTURE_ENCODING_NORMAL_TANGENT_XY,0xF1A5E0000A11CE7ULL);
    }
    std::uint64_t material(Model& m,int chosen,std::uint32_t index,float shine,bool amber=false,std::uint32_t livery=0,std::uint32_t tint=0xFFFFFFFF) {
        const auto& paint=m.paints[index];const auto& maps=m.maps[index];const bool body=bodywork(paint);if(!maps.tinted) livery=0,tint=0xFFFFFFFF;
        std::array<float,3> painted;for(unsigned a=0;a<3;++a) painted[a]=paint.color[a]*std::pow(float(tint>>(16-8*a)&255)/255,2.2f);
        const float lightness=std::min(.2126f*painted[0]+.7152f*painted[1]+.0722f*painted[2],1.f),light=maps.tinted?std::round(lightness*16)/16:lightness;
        const auto hash=mix(mix(mix(mix(mix(0x3A7CA5,std::uint64_t(chosen)),std::uint64_t(livery)<<32|std::uint32_t(maps.tinted?std::lround(light*16):0)),index),std::bit_cast<std::uint32_t>(shine)),body?(paint_recipe(finish)?std::uint64_t(tint)<<32:0)|std::uint64_t(finish)<<16|unsigned(lacquer)<<1|unsigned(rain):amber?1:0)|1;
        if(materials.contains(hash)) return hash;
        const bool pane=paint.kind>0 && !(shine>0);const auto sheet=maps.tinted && livery<m.sheets.size()?std::int64_t(m.sheets[livery].second):std::int64_t(paint.albedo);
        const auto color=picture(m,sheet),albedo=pane?std::wstring():color,normal=picture(m,paint.normal),rough=picture(m,maps.rough),metal=picture(m,maps.metal),glow=shine>0?picture(m,maps.glow):std::wstring();
        remixapi_MaterialInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO;info.hash=hash;
        info.spriteSheetRow=info.spriteSheetCol=1;info.filterMode=1;info.wrapModeU=info.wrapModeV=1;
        info.albedoTexture=albedo.empty()?nullptr:albedo.c_str();info.normalTexture=normal.empty()?nullptr:normal.c_str();info.emissiveTexture=glow.empty()?nullptr:glow.c_str();
        remixapi_MaterialInfoTranslucentEXT glass{};remixapi_MaterialInfoOpaqueEXT opaque{};remixapi_MaterialInfoOpenPbrEXT pbr{};remixapi_MaterialInfoOpaqueClearCoatEXT coat{};remixapi_MaterialInfoOpaqueDetailLayersEXT grains{};std::wstring grain_path,lean_path;
        if(pane) { // A lit lens is all light.
            glass.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_TRANSLUCENT_EXT;glass.refractiveIndex=1.5f;
            const auto clear=[](float v) {return std::clamp(v,.004f,.97f);};
            glass.transmittanceColor={clear(paint.color[0]),clear(paint.color[1]),clear(paint.color[2])};
            glass.transmittanceMeasurementDistance=.003f;glass.thinWallThickness_hasvalue=paint.kind==1;glass.thinWallThickness_value=.003f;info.pNext=&glass;if(!color.empty()) {glass.transmittanceTexture=color.c_str();glass.useDiffuseLayer=1;} // The runtime tints a thin pane only through this layer.
            if(paint.kind==2) glass.transmittanceMeasurementDistance=.05f;
        } else {
            opaque.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_EXT;opaque.albedoConstant={1,1,1};opaque.opacityConstant=1;
            opaque.roughnessConstant=paint.rough;opaque.metallicConstant=paint.metal;if(!rough.empty()) opaque.roughnessTexture=rough.c_str();if(!metal.empty()) opaque.metallicTexture=metal.c_str();opaque.thinFilmThickness_value=200;
            opaque.useDrawCallAlphaState=1;opaque.alphaTestType=7;
            opaque.enableDlssControlMask=1;opaque.dlssControlMaskIntensity=1;opaque.dlssControlMaskToneStrength=.3f;opaque.dlssControlMaskStructuralStrength=.7f;info.pNext=&opaque;
            pbr.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPEN_PBR_EXT;pbr.bodySize=104;pbr.revision=1;pbr.flags=REMIXAPI_OPEN_PBR_FLAG_USE_NEW_BSDF|REMIXAPI_OPEN_PBR_FLAG_SPECULAR;
            pbr.specularWeight=1;pbr.specularColor=pbr.coatColor=pbr.fuzzColor={1,1,1};pbr.specularIor=1.5f;pbr.fuzzRoughness=.5f;opaque.pNext=&pbr;
            if(body) {
                opaque.roughnessConstant=.5f;opaque.metallicConstant=0;pbr.diffuseRoughness=.1f;
                const auto* recipe=std::string_view(paint.name)=="stripe"?nullptr:paint_recipe(finish);
                if(recipe) {
                    opaque.metallicConstant=recipe->metal;opaque.roughnessConstant=recipe->rough;if(recipe->film>0) {opaque.thinFilmThickness_hasvalue=1;opaque.thinFilmThickness_value=recipe->film;}
                }
                if(recipe && !recipe->coat) {}
                else if(finish==1) opaque.roughnessConstant=rain?.18f:.28f; // The original's soft shine, without lacquer.
                else {
                    // Fine flakes below the lacquer, for the soft silvery sheen of the car select screen.
                    // Metal colours what it reflects, which turns a pure yellow into gold: that keeps a third of it.
                    const float metal=(finish==0?.42f:finish==4?.3f:finish==3?.6f:0)*(light>.4f?.33f:1.f);
                    if(metal>0 && !recipe && std::string_view(paint.name)!="stripe") {opaque.metallicConstant=metal;opaque.roughnessConstant=finish==0?.3f:.4f;}
                    pbr.flags|=REMIXAPI_OPEN_PBR_FLAG_COAT;pbr.coatDarkening=.5f-.2f*std::min(light/.5f,1.f);
                    const auto reflected=std::sqrt((recipe?coat_reflection:coat_reflectivity(light,pbr.coatDarkening))*float(lacquer)/100);pbr.coatIor=std::clamp((1+reflected)/(1-reflected),1.f,3.f);
                    coat.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_CLEAR_COAT_EXT;coat.clearCoatWeight=lacquer?1.f:0.f;coat.clearCoatRoughness=rain?.02f:.025f;pbr.pNext=&coat;
                    if(recipe && recipe->depth>0) {const auto through=coat_tint(*recipe,painted[0],painted[1],painted[2]);pbr.coatColor={through[0],through[1],through[2]};pbr.coatDarkening=1;}
                    if(recipe && recipe->grain) {
                        if(!grain_tried) read_grain();
                        if(grain) {
                            grain_path=std::format(L"0x{:016X}",grain);grains.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_DETAIL_LAYERS_EXT;
                            grains.layerMaskTexture=grain_path.c_str();grains.layerMaskStrength=1;grains.layerTexcoordScale=grains.detailNormalTexcoordScale={1/.18f,1/.18f};
                            if(lean) {lean_path=std::format(L"0x{:016X}",lean);grains.detailNormalTexture=lean_path.c_str();grains.detailNormalStrength=1;}
                            const auto coded=[](float v) {return std::pow(std::clamp(v,0.f,1.f),1/2.2f);};
                            const float most=std::max({painted[0],painted[1],painted[2],.02f});const auto bright=[&](float v) {return coded(v/most*.8f+.12f);}; // In the paint's colour, paler.
                            grains.layerAlbedo={bright(painted[0]),bright(painted[1]),bright(painted[2])};grains.layerMetallic=1;grains.layerRoughness=recipe->rough;coat.pNext=&grains;
                        }
                    }
                    if(recipe && recipe->film>0) {coat.pearlescentColor={.62f,.16f,.95f};coat.pearlescentWeight=1;coat.pearlescentExponent=1.6f;} // Violet towards the edges.
                }
            } else if(paint.coat>0) {
                // As on the game's own cars: the runtime traces a sharp reflection only where the lacquer gives
                // about a quarter of the light, so pale paint gets a denser one than real lacquer.
                const float reflected=std::clamp(.3f*light/.7f,.053f,.13f),root=std::sqrt(reflected);
                pbr.flags|=REMIXAPI_OPEN_PBR_FLAG_COAT;pbr.coatIor=(1+root)/(1-root);pbr.coatDarkening=.3f;
                coat.sType=REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_CLEAR_COAT_EXT;coat.clearCoatWeight=paint.coat;coat.clearCoatRoughness=.025f;pbr.pNext=&coat;
            }
        }
        if(shine>0) {
            if(amber) info.emissiveColorConstant={1,.36f,.013f};else info.emissiveColorConstant={paint.shine[0],paint.shine[1],paint.shine[2]};
            info.emissiveIntensity=shine;}
        remixapi_MaterialHandle handle=nullptr;const auto code=api.CreateMaterial(&info,&handle);check(code,"CreateMaterial");materials[hash]=code==REMIXAPI_ERROR_CODE_SUCCESS;return hash;
    }
    void create(std::uint64_t mesh,std::uint64_t paint,std::span<const remixapi_HardcodedVertex> vertices,std::span<const std::uint32_t> indices,bool refresh,const std::vector<remixapi_Float2D>& flakes={}) {
        remixapi_MeshInfoSurfaceTriangles surface{};surface.vertices_values=vertices.data();surface.vertices_count=vertices.size();
        surface.indices_values=indices.data();surface.indices_count=indices.size();surface.material=reinterpret_cast<remixapi_MaterialHandle>(paint);
        remixapi_MeshInfoRefreshGeometryEXT again{};again.sType=REMIXAPI_STRUCT_TYPE_MESH_INFO_REFRESH_GEOMETRY_EXT;
        remixapi_MeshInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_MESH_INFO;info.hash=mesh;info.pNext=refresh?&again:nullptr;
        remixapi_MeshInfoSurfaceSecondaryTexcoord second{flakes.data(),flakes.size()};remixapi_MeshInfoSecondaryTexcoordEXT seconds{};seconds.sType=REMIXAPI_STRUCT_TYPE_MESH_INFO_SECONDARY_TEXCOORD_EXT;seconds.surfaces_values=&second;seconds.surfaces_count=1;
        if(!flakes.empty()) {seconds.pNext=info.pNext;info.pNext=&seconds;}
        info.surfaces_values=&surface;info.surfaces_count=1;
        remixapi_MeshHandle handle=nullptr;check(api.CreateMesh(&info,&handle),"CreateMesh");
    }
    // Moves a piece by the dents of the original points around it, and turns its normals along.
    static void bend(const Piece& piece,std::span<const Point> moved,std::vector<remixapi_HardcodedVertex>& out) {
        const auto count=piece.vertices.size();out.resize(count);std::vector<Vec> before(count),after(count);
        for(std::size_t i=0;i<count;++i) {
            fill(out[i],piece.vertices[i]);const auto& b=piece.bindings[i];Vec d{};double sum=0;
            for(unsigned k=0;k<8;++k) if(const double w=b.weight[k];w>0) {sum+=w;for(unsigned a=0;a<3;++a) d[a]+=w*moved[b.beside[k]][a];}
            if(sum>0) for(unsigned a=0;a<3;++a) out[i].position[a]+=float(d[a]/sum)*(a?1.f:-1.f);
        }
        const auto face=[](const float* a,const float* b,const float* c) {return cross({double(b[0])-a[0],double(b[1])-a[1],double(b[2])-a[2]},{double(c[0])-a[0],double(c[1])-a[1],double(c[2])-a[2]});};
        for(std::size_t i=0;i<piece.indices.size();i+=3) {
            const auto a=piece.indices[i],b=piece.indices[i+1],c=piece.indices[i+2];
            const auto old=face(piece.vertices[a].p,piece.vertices[b].p,piece.vertices[c].p),now=face(out[a].position,out[b].position,out[c].position);
            for(const auto v:{a,b,c}) for(unsigned k=0;k<3;++k) {before[v][k]+=old[k];after[v][k]+=now[k];}
        }
        for(std::size_t i=0;i<count;++i) {
            const auto o=unit(before[i]),n=unit(after[i]);Vec r;for(unsigned a=0;a<3;++a) r[a]=out[i].normal[a]+n[a]-o[a];
            r=unit(r);for(unsigned a=0;a<3;++a) out[i].normal[a]=float(r[a]);
        }
    }
    void submit(std::uint64_t mesh,std::uint64_t paint,bool textured,const Placement& world,std::uint32_t tint=0xFFFFFFFF) {
        remixapi_InstanceInfoBlendEXT state{};state.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO_BLEND_EXT;state.alphaTestCompareOp=7;
        state.srcColorBlendFactor=state.srcAlphaBlendFactor=1;state.writeMask=15;state.tFactor=0xFFFFFFFF;
        // The colour of plain materials is in the vertices.
        state.textureColorArg1Source=textured?1:0;state.textureColorArg2Source=2;state.textureColorOperation=textured?1:2;
        state.textureAlphaArg1Source=0;state.textureAlphaArg2Source=2;state.textureAlphaOperation=2;
        if(textured && tint!=0xFFFFFFFF) {state.tFactor=tint;state.textureColorArg2Source=3;state.textureColorOperation=3;}
        remixapi_InstanceInfoMaterialOverrideEXT other{};other.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO_MATERIAL_OVERRIDE_EXT;other.material=reinterpret_cast<remixapi_MaterialHandle>(paint);
        if(paint) state.pNext=&other;
        remixapi_InstanceInfo info{};info.sType=REMIXAPI_STRUCT_TYPE_INSTANCE_INFO;info.pNext=&state;info.mesh=reinterpret_cast<remixapi_MeshHandle>(mesh);
        for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j) info.transform.matrix[i][j]=float(world[i][j]*((i==0)!=(j==0)?-1:1));
        check(api.DrawInstance(&info),"DrawInstance");
    }
    // The mesh of a piece as this car's damage has left it.
    static unsigned dent_key(const Car& car) {return car.id|unsigned(car.model)<<24;}
    void damage(Model& m,const Car& car,const std::array<const Part*,32>& parts,std::uint64_t frame) {
        struct Job {std::uint32_t piece;Dent* dent;const std::vector<Point>* moved;bool changed;};std::vector<Job> jobs;std::array<std::vector<Point>,32> moves;
        std::array<signed char,32> state{}; // Per part: 0 not looked at, 1 as built, 2 dented.
        for(std::uint32_t i=0;i<m.pieces.size();++i) {
            const auto role=m.pieces[i].entry.role;if(role==m.wheel || !parts[role] || !parts[role]->points) continue;
            const auto& part=*parts[role];const auto known=dents.find({dent_key(car),i});
            if(known!=dents.end()) {known->second.used=frame;if(known->second.shape==part.shape || known->second.updated+2>frame) continue;}
            const auto& rest=m.roles[role].rest;if(part.points->size()!=rest.size()) continue;
            if(!state[role]) {
                auto& move=moves[role];move.resize(rest.size());double most=0;
                for(std::size_t v=0;v<rest.size();++v) for(unsigned a=0;a<3;++a) {move[v][a]=std::clamp((*part.points)[v][a]-rest[v][a],-2.f,2.f);most=std::max(most,double(std::abs(move[v][a])));}
                state[role]=most>.003?2:1;
            }
            if(state[role]==1) {if(known!=dents.end()) {known->second.bent=false;known->second.shape=part.shape;}continue;}
            auto& dent=dents[{dent_key(car),i}];dent.used=frame;dent.shape=part.shape;dent.updated=frame;dent.bent=true;
            if(!dent.mesh) dent.mesh=mix(mix(m.pieces[i].mesh,0xDE47),car.id)|1;
            const auto& move=moves[role];double change=1;
            if(dent.applied.size()==move.size()) {change=0;for(std::size_t v=0;v<move.size();++v) for(unsigned a=0;a<3;++a) change=std::max(change,double(std::abs(move[v][a]-dent.applied[v][a])));}
            if(change<.0015) continue;
            dent.applied=move;jobs.push_back({i,&dent,&move,true});
        }
        std::for_each(std::execution::par,jobs.begin(),jobs.end(),[&](Job& job) {bend(m.pieces[job.piece],*job.moved,job.dent->vertices);});
        for(auto& job:jobs) {const auto& piece=m.pieces[job.piece];create(job.dent->mesh,material(m,car.model,piece.entry.paint,0),job.dent->vertices,piece.indices,job.dent->sent,piece.flakes);job.dent->sent=true;job.dent->vertices.clear();job.dent->vertices.shrink_to_fit();}
    }
};
RemixCars::RemixCars(remixapi_Interface& api,std::filesystem::path folder,std::function<void(const std::string&)> note):impl_(new Impl{api,std::move(folder),std::move(note)}) {}
RemixCars::~RemixCars() {
    auto& r=*impl_;if(!r.api.DestroyMesh) return;
    for(const auto& [key,dent]:r.dents) if(dent.sent) r.api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(dent.mesh));
    for(const auto& s:r.slots) if(s.model) for(const auto& p:s.model->pieces) if(p.sent) r.api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(p.mesh));
    for(const auto& [hash,made]:r.materials) if(made) r.api.DestroyMaterial(reinterpret_cast<remixapi_MaterialHandle>(hash));
    for(const auto& s:r.slots) if(s.model) for(const auto& i:s.model->images) if(i.sent) r.api.DestroyTexture(reinterpret_cast<remixapi_TextureHandle>(i.hash));
}
void RemixCars::choose(int roadster,bool set,int coupe) {
    auto& r=*impl_;r.collect();if(!roadster && !set && !coupe && !r.listed) return;
    if(!r.listed) r.list();
    if(roadster==r.roadster && set==r.set && coupe==r.coupe) return;
    r.roadster=roadster;r.set=set;r.coupe=coupe;
    for(std::size_t i=1;i<r.slots.size();++i) {
        auto& s=r.slots[i];s.active=s.outline && (i<3?roadster==int(i):i==3?coupe==1:s.name=="road"?roadster==3:s.name=="coupe"?set && !coupe:set);
    }
    for(const auto& [key,dent]:r.dents) if(dent.sent) r.api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(dent.mesh));
    r.dents.clear();
}
double RemixCars::raised(unsigned car) const {const auto i=impl_->lifted.find(car);return i==impl_->lifted.end()?0:i->second;}
bool RemixCars::known() const {for(const auto& s:impl_->slots) if(s.active) return true;return false;}
bool RemixCars::ready(int model) {
    auto& r=*impl_;if(!r.outline(model)) return false;auto& s=r.slots[std::size_t(model)];
    if(!s.tried) {s.tried=true;s.loading=std::async(std::launch::async,[path=s.path,model] {return read(path,std::uint64_t(model));});}
    const auto* m=r.model(model);return m && m->complete;
}
bool RemixCars::plausible(std::size_t vertices) const {
    for(const auto& s:impl_->slots) if(s.active) for(const auto& role:s.outline->roles) if(role.rest.size()==vertices) return true;
    return false;
}
bool RemixCars::is_wheel(int part) const {const auto* o=part<0?nullptr:impl_->outline(model_of(part));return o && std::size_t(part%64)==o->wheel;}
int RemixCars::role_in(int model,int part) const {
    if(model==model_of(part)) return part%64;
    const auto* from=impl_->outline(model_of(part));const auto* to=impl_->outline(model);if(!from || !to) return -1;
    const auto& rest=from->roles[std::size_t(part%64)].rest;
    for(std::size_t i=0;i<to->roles.size();++i) if(to->roles[i].rest==rest) return int(i);
    return -1;
}
int RemixCars::recognise(std::span<const Point> points) const {
    int found=-1;double best=0;
    for(std::size_t n=1;n<impl_->slots.size();++n) {
        const auto* outline=impl_->outline(int(n));if(!outline) continue;const auto& roles=outline->roles;
        for(std::size_t i=0;i<roles.size();++i) {
            const auto& rest=roles[i].rest;const bool wheel=i==outline->wheel;if(rest.size()!=points.size()) continue;std::size_t same=0;
            for(std::size_t v=0;v<rest.size();++v) {
                const auto& p=points[v];const auto& q=rest[v];
                // The Roadster's is known only from a car in the world, so a wheel may be turned or mirrored.
                if(wheel) same+=std::abs(std::abs(p[0])-std::abs(q[0]))<.006f && std::abs(std::hypot(p[1],p[2])-std::hypot(q[1],q[2]))<.006f;
                else same+=std::abs(p[0]-q[0])<.003f && std::abs(p[1]-q[1])<.003f && std::abs(p[2]-q[2])<.003f;
            }
            // Dents may already have moved some of them.
            const auto share=double(same)/double(std::max<std::size_t>(rest.size(),1));if(share>=(wheel?.9:.4) && share>best) {best=share;found=int(n*64+i);}
        }
    }
    return found;
}
void RemixCars::upload() {
    auto& r=*impl_;const auto began=std::chrono::steady_clock::now();std::vector<remixapi_HardcodedVertex> vertices;
    for(std::size_t n=1;n<r.slots.size();++n) {
        auto* m=r.model(int(n));if(!m || m->complete) continue;
        while(m->next<m->pieces.size()) {
            auto& piece=m->pieces[m->next++];vertices.resize(piece.vertices.size());for(std::size_t i=0;i<vertices.size();++i) fill(vertices[i],piece.vertices[i]);
            r.create(piece.mesh,r.material(*m,int(n),piece.entry.paint,0),vertices,piece.indices,false,piece.flakes);piece.sent=true;
            if(std::chrono::steady_clock::now()-began>std::chrono::milliseconds(3)) return;
        }
        m->complete=true;r.note(std::format("remastered car {} is on the graphics card",r.slots[n].name));
    }
}
void RemixCars::draw(std::span<const Car> cars,const Look& look) {
    auto& r=*impl_;if(r.lifted.size()>64) r.lifted.clear();
    r.finish=std::clamp(look.paint,0,int(remix_paints.size())-1);r.lacquer=std::clamp(look.coat,0,200);r.rain=look.rain;
    for(const auto& car:cars) {
        auto* const known=r.model(car.model);if(!known || !known->complete) continue;auto& m=*known;const auto wheel=int(m.wheel);
        std::uint32_t livery=0;for(std::uint32_t i=0;i<m.sheets.size();++i) if(m.sheets[i].first==car.sheet) livery=i;
        std::array<const Part*,32> parts{};std::array<const Part*,4> wheels{};unsigned count=0;
        for(const auto& part:car.parts) if(part.role==wheel) {if(count<4) wheels[count++]=&part;} else if(part.role>=0 && part.role<32 && !parts[std::size_t(part.role)]) parts[std::size_t(part.role)]=&part;
        if(!parts[hull]) continue;
        const auto& body=parts[hull]->world;const auto back=inverse(body);
        struct Hub {bool shown=false,fixed=false;Placement still{},spinning{};};std::array<Hub,4> hubs;
        std::array<double,4> travel{};unsigned attached=0;double raise=car.model==gtr?look.height:0;const double leaning_share=car.model==gtr?look.lean:1;
        for(unsigned i=0;i<count;++i) {
            auto local=times(back,wheels[i]->world);const auto side=determinant(local)<0?-1.:1.;
            auto axle=unit([&] {auto a=column(local,0);for(auto& v:a) v*=side;return a;}());const double facing=axle[0]<0?-1:1;for(auto& v:axle) v*=facing; // To the left, whichever way round it hangs.
            const auto place=column(local,3);
            unsigned corner=i;double nearest=1e9;
            for(unsigned c=0;c<4;++c) {double d=0;for(unsigned a=0;a<3;++a) d+=std::pow(place[a]-m.corners[c][a],2);if(d<nearest) {nearest=d;corner=c;}}
            const bool on=nearest<.35*.35 && std::abs(axle[0])>.6;if(!on) corner=i;
            auto& hub=hubs[corner];if(hub.shown) continue;hub.shown=true;hub.fixed=on;
            // The original has one wheel, mirrored for the other side. These have a side of their own.
            const auto turned=columns(axle,unit(column(local,1)),facing*unit(column(local,2)),place);
            if(!on) {hub.spinning=times(body,turned);continue;}
            travel[corner]=place[1]-m.corners[corner][1];attached|=1U<<corner;
            const auto forward=unit(cross(axle,{0,1,0})),up=cross(forward,axle);
            const auto frame=columns(axle,up,forward,{0,0,0});
            const auto lean=double(m.wheels[corner][3])*leaning_share,c=std::cos(lean),s=std::sin(lean);
            const auto leaning=columns({c,s,0},{-s,c,0},{0,0,1},{0,0,0});auto spin=times(inverse(frame),turned);for(auto& row:spin) row[3]=0;
            const Vec middle{place[0]+m.wheels[corner][0],place[1]+m.wheels[corner][1]*leaning_share,place[2]+m.wheels[corner][2]};
            const auto still=times(frame,leaning);auto placed=still;for(unsigned a=0;a<3;++a) placed[a][3]=middle[a];
            hub.still=times(body,placed);hub.spinning=times(hub.still,spin);
        }
        // A lowered body rides up with the wheels before they reach its arches or it reaches the road.
        if(m.lowered && attached==15) {
            const double wheel_radius=.373,rear=(travel[0]+travel[1])/2,front=(travel[2]+travel[3])/2,roll=((travel[1]-travel[0])+(travel[3]-travel[2]))/4/.805;
            const auto road=[&](double x,double z) {const auto t=(z+1.396)/2.686;return -.023-wheel_radius+rear*(1-t)+front*t+roll*x;};
            for(const auto& [x,z]:{std::pair{1.,2.16},{-1.,2.16},{.8,-2.14},{-.8,-2.14}}) raise=std::max(raise,road(x,z)+.02+.345);
            for(const auto t:travel) raise=std::max(raise,t-.03);
            raise=std::min(raise,.25);
        }
        if(car.model==coupe_gt && attached==15) {
            const double wheel_radius=.309,rear=(travel[0]+travel[1])/2,front=(travel[2]+travel[3])/2,roll=((travel[1]-travel[0])+(travel[3]-travel[2]))/4/.7275;
            const auto road=[&](double x,double z) {const auto t=(z+1.225)/2.435;return -wheel_radius+rear*(1-t)+front*t+roll*x;};
            for(const auto& [x,z,low]:{std::tuple{1.05,2.12,-.233},{-1.05,2.12,-.233},{1.,-2.15,-.249},{-1.,-2.15,-.249}}) raise=std::max(raise,road(x,z)+.02-low);
            for(const auto t:travel) raise=std::max(raise,t-.02);
            raise=std::min(raise,.25);
        }
        r.lifted[car.id]=raise;r.damage(m,car,parts,look.frame);
        const auto strength=[&](const Paint& paint)->float {
            double s=0;const auto lamp=paint.lamp&15;
            if(lamp==1) s=car.lamps&4?1.8:1;
            else if(lamp==2) s=car.lamps&1?1:0;
            else if(lamp==3) s=car.lamps&4?1.3:car.lamps&2?.6:0;
            else if(lamp==4) s=car.lamps&4?1.2:0;   // Of the set, as the game divides its lamps.
            else if(lamp==5) s=car.lamps&8?1:0;
            else if(lamp==6) s=car.lamps&2?.7:0;
            return float(std::round(s*paint.glow*look.glow*1000)/1000);
        };
        for(std::uint32_t i=0;i<m.pieces.size();++i) {
            const auto& piece=m.pieces[i];const auto& e=piece.entry;const auto& paint=m.paints[e.paint];Placement world;auto mesh=piece.mesh;std::uint32_t tint=0xFFFFFFFF;
            if(int(e.role)==wheel) {
                const auto& hub=hubs[e.corner];if(!hub.shown || (!e.spin && !hub.fixed)) continue;world=e.spin?hub.spinning:hub.still;
            } else {
                if(!parts[e.role]) continue;world=parts[e.role]->world;if(m.maps[e.paint].tinted) tint=parts[e.role]->tint|0xFF000000;
                if(raise) for(unsigned a=0;a<3;++a) world[a][3]+=world[a][1]*raise;
                if(const auto dent=r.dents.find({Impl::dent_key(car),i});dent!=r.dents.end() && dent->second.bent && dent->second.sent) mesh=dent->second.mesh;
            }
            const bool amber=(paint.lamp>>4)&(car.lamps>>4); // An indicator of its side is flashing.
            const auto shine=amber?float(std::round(2*(car.model==coupe_gt?paint.glow:std::max(paint.glow,1.7f))*look.glow*1000)/1000):paint.lamp?strength(paint):0.f;
            r.submit(mesh,shine>0 || bodywork(paint) || livery?r.material(m,car.model,e.paint,shine,amber,livery,tint):0,paint.albedo>=0,world,tint);
        }
    }
}
void RemixCars::clean(std::uint64_t frame) {
    auto& r=*impl_;r.collect();if(frame%64) return;
    std::erase_if(r.dents,[&](const auto& i) {
        if(i.second.used+300>=frame) return false;
        if(i.second.sent) r.api.DestroyMesh(reinterpret_cast<remixapi_MeshHandle>(i.second.mesh));
        return true;
    });
}
}
#endif
