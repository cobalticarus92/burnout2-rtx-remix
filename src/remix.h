#pragma once
#include "flame_art.h"
#include "lights.h"
#include "render.h"
#include <memory>
#include <string>

namespace b2 {
// One original draw, described before the raster renderer consumes it. All
// references stay valid only for the duration of Remix::draw().
struct RemixDraw {
    const RenderState& state;
    const VertexConstants& constants;
    const VertexProgram* program;      // Null for the fixed-function pipeline.
    std::uint32_t program_id;          // Changes whenever the program does.
    const VertexLayout& layout;
    std::span<const VertexStream> streams;
    std::span<const std::uint32_t> addresses; // Guest address of each stream; empty for inline vertices.
    const ProgramVertex& current;
    std::uint32_t count;
    std::span<const std::uint32_t> indices;   // Relative to the first vertex of the streams.
    struct Texture {const TextureData* data=nullptr;std::uint64_t serial=0;};
    std::array<Texture,4> textures;    // Only ordinary 2D textures backed by guest memory.
};
// The race the game is showing, read from its own memory once per frame.
struct RemixRace {
    static constexpr std::uint32_t unknown=0xFFFFFFFF;
    std::uint32_t track=unknown; // Course 0-14, plus 15 when it is driven in reverse.
    bool weather=false;          // The event uses the bad-weather version of its course.
    bool rain=false;             // Rain is falling.
};
// Choices of the settings menu. The defaults follow the game.
struct RemixOptions {
    int weather=0;       // 0: the track's own; otherwise one of remix_weathers.
    int time=0;          // 0: the track's own; otherwise one of remix_times.
    int fog=100;         // Percent of the weather's own density.
    int night=3;         // Stops added to moonlight and stars.
    bool markers=true;   // Start, finish and checkpoint signs, and markers over rivals.
    bool lights=true;    // Street lamps and car lights shine on the scene.
    int lamps=100;       // Percent of a real street lamp.
    int vehicles=100;    // Percent of real car lights.
    int exposure=0;      // Half stops added to the picture at night.
    bool lamp_glows=true;  // The game's glow around street lamps and signals.
    int car_glows=1;       // The game's glow around car lamps: one of remix_car_glows.
    bool car_lenses=true;  // The lamps in a car's own texture shine.
    bool raster_rain=true; // Rain and its splashes come from the original renderer.
    bool fixtures=true;  // Lamps painted on tunnels, ceilings and signs shine.
    bool all_around=true; // The game also draws what is behind its camera.
    bool wet_roads=true;  // Roads get wet in the rain where the game has no wet texture for them.
    bool airport_shine=false; // The airport's roads reflect as if they were wet.
    int paint=0;         // Finish of the bodywork: one of remix_paints.
    int coat=100;        // Percent of the reflection of the lacquer over it.
    bool matte_trim=true; // Grilles and plastics on the painted parts have less lacquer.
    int glow_size=50;    // Percent of the size the game gives its glows.
    int road_detail=60;  // Percent: how much cracks, seams and stains in a road's texture take from its reflection.
    bool export_assets=false; // Write scenery textures, meshes and placements to rtx-remix/export, for making Remix mods.
    int roadster=0;           // The body drawn for the Roadster: one of remix_roadsters.
    int roadster_height=100;  // Percent of the GT-R spec car's lowering, and
    int roadster_lean=100;    // of the lean of its wheels.
    bool car_set=true;        // Every other player car is drawn as its remake, where cars/set has one.
    int coupe=0;              // The body drawn for the Coupe: one of remix_coupes.
    bool operator==(const RemixOptions&) const=default;
};
inline constexpr std::array remix_weathers{"Follow the track","Clear","Light clouds","Cloudy","Overcast","Fog","Storm"};
inline constexpr std::array remix_car_glows{"Off","Headlights only","All"};
inline constexpr std::array remix_paints{"Showroom","Original","Gloss","Metallic","Metallic racers, plain traffic","Two-layer metallic","Pearl","Matte","Chrome"};
// The last four are for racers; everyday traffic keeps a plain gloss. A base of some metal under a smooth
// clear coat, or bare. Film: nanometres of a thin layer that shifts the colour with the angle.
// Depth: how much light the coat takes on its way to the base and back, a little more of the colours the
// paint is not. That makes the shade deep and leaves the gleams bright. Grain: the fine metal of remix/cars/paint/glitter.bin.
struct PaintRecipe {float metal,rough;bool coat;float film,depth;bool grain;};
inline constexpr int first_recipe=5;
inline constexpr std::array paint_recipes{PaintRecipe{.55f,.22f,true,0,.5f,true},PaintRecipe{.5f,.24f,true,420,0,false},PaintRecipe{.2f,.5f,false,0,0,false},PaintRecipe{1,.03f,false,0,0,false}};
inline const PaintRecipe* paint_recipe(int paint) {const auto i=paint-first_recipe;return i>=0 && i<int(paint_recipes.size())?&paint_recipes[unsigned(i)]:nullptr;}
inline std::array<float,3> coat_tint(const PaintRecipe& recipe,float r,float g,float b) {
    const float most=std::max({r,g,b,.02f});const auto part=[&](float v) {return (1-recipe.depth)*std::pow(std::clamp(v/most,.02f,1.f),.25f);};return {part(r),part(g),part(b)};
}
inline constexpr float coat_reflection=.0533f; // Of a real clear coat, refractive index 1.6, seen head-on.
inline constexpr std::array remix_roadsters{"Original","Vanilla remake (yellow)","GT-R spec"};
inline constexpr std::array remix_coupes{"Original","JGTC spec"};
inline constexpr std::array remix_times{"Follow the track","Day","Golden hour","Sunset","Dusk","Night"};
// RTX Remix Plus renderer. Rebuilds the game's 3D scene from its draws and
// path traces it through the Remix C API in a child window over the game image.
// The original renderer keeps running: menus, video and any frame this class
// cannot represent show its picture inside the same Remix view.
class Remix {
public:
    Remix(void* parent_window,const std::filesystem::path& runtime_folder); // Throws with a readable reason.
    ~Remix();
    Remix(const Remix&)=delete;
    Remix& operator=(const Remix&)=delete;
    bool draw(const RemixDraw&); // True when the original renderer should lay this draw over the scene.
    bool prepare(); // Once all draws are in: can this frame be path traced?
    void discard(); // Drops the collected frame and keeps showing the last one.
    // Ends the collected frame. The overlay is the separated interface of a path
    // traced frame, or the complete original picture of any other. Returns false
    // with the view hidden when the original window must be shown instead.
    bool present(const Image* overlay,bool allowed);
    void image_rectangle(int x,int y,int width,int height); // Client pixels of the parent window.
    void vsync(bool);
    void options(const RemixOptions&);
    void race(const RemixRace&);
    void lights(std::vector<SceneLight>); // Everything that gives light in the coming frame.
    void fire(std::vector<flame::Card>); // Flames of this mod in the coming frame, which the game does not draw itself.
    void hide();
    bool ready() const; // False while the runtime still compiles shaders.
    std::string status() const;
    static bool supported();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
