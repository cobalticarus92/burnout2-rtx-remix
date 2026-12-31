#pragma once
// Remastered versions of the game's cars for the RTX Remix view: two of the Roadster, and one of
// every player car (cars/set/NAME.b2car, made by car-remaster/set22/convert22.py). The game keeps
// driving and damaging its own car; this draws another body in its place, part by part.
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>
struct remixapi_Interface;

namespace b2 {
class RemixCars {
public:
    using Point=std::array<float,3>;
    using Placement=std::array<std::array<double,4>,3>; // Affine, row-major, in the game's world.
    struct Part {int role=-1;Placement world{};std::shared_ptr<const std::vector<Point>> points;std::uint64_t shape=0;std::uint32_t tint=0xFFFFFFFF;}; // Tint: the paint the game gives a white car.
    struct Car {std::vector<Part> parts;unsigned id=0,lamps=0;int model=0;std::uint64_t sheet=0;}; // Sheet: the texture its hull wears, which tells the liveries apart. // Lamps: 1 head, 2 tail, 4 brake, 8 reverse, 16 left and 32 right indicator.
    struct Look {double glow=1;double height=0,lean=1;std::uint64_t frame=0;int paint=0,coat=100;bool rain=false;}; // Height: metres the lowered car is raised again.
    RemixCars(remixapi_Interface&,std::filesystem::path folder,std::function<void(const std::string&)> note);
    ~RemixCars();
    // Which remakes may be drawn. Roadster: 0 the original, 1 yellow, 2 GT-R, 3 the one of the set.
    // Coupe: 0 the original or the one of the set, 1 the JGTC race version.
    void choose(int roadster,bool set,int coupe=0);
    bool known() const;     // The parts of at least one can be recognised.
    bool ready(int model);  // Everything is on the graphics card. Asking loads it in the background.
    bool plausible(std::size_t vertices) const;
    int recognise(std::span<const Point>) const; // Which part of which car these undamaged points are (model*64+role), or -1.
    int role_in(int model,int part) const;       // The same shape in another car, which may share its wheels, or -1.
    static constexpr int hull=0,gtr=2,coupe_gt=3;
    static constexpr bool own_lamps(int model) {return model==gtr || model==coupe_gt;}
    static int model_of(int part) {return part/64;}
    bool is_wheel(int part) const;
    // The GT-R's own lamps on its left side, in the hull's space: left, up, ahead. The right side mirrors them.
    // Shares: how the light of one of the game's lamps is divided among them.
    struct Lamp {double x,y,z,radius,share;};
    static constexpr std::array<Lamp,2> gtr_heads{{{.607,.212,1.80,.03,.5},{.7115,.231,1.764,.03,.5}}};
    static constexpr std::array<Lamp,4> gtr_tails{{{.4465,.532,-2.042,.043,.44},{.5805,.526,-2.038,.039,.34},{.688,.501,-2.031,.024,.14},{.041,-.168,-2.138,.012,.08}}}; // The third also flashes; the last is the rain light.
    static constexpr std::array<Lamp,2> gtr_flashers{{{.65,.168,1.842,.03,.6},{.688,.501,-2.031,.024,.6}}};
    // Those of the race coupe, just outside their lenses.
    static constexpr std::array<Lamp,2> coupe_heads{{{.543,.235,1.965,.03,.5},{.715,.246,1.87,.03,.5}}};
    static constexpr std::array<Lamp,3> coupe_tails{{{.534,.282,-1.985,.035,.5},{.398,.282,-1.995,.03,.42},{.012,.177,-2.045,.012,.08}}}; // The last is the rain light.
    static constexpr std::array<Lamp,2> coupe_flashers{{{.850,.241,1.755,.03,.6},{.663,.282,-1.96,.025,.6}}};
    static constexpr std::span<const Lamp> lamps_of(int model,int kind) { // Kind: 0 head, 4 indicator, else behind.
        if(model==coupe_gt) return kind==0?std::span<const Lamp>(coupe_heads):kind==4?std::span<const Lamp>(coupe_flashers):std::span<const Lamp>(coupe_tails);
        return kind==0?std::span<const Lamp>(gtr_heads):kind==4?std::span<const Lamp>(gtr_flashers):std::span<const Lamp>(gtr_tails);
    }
    double raised(unsigned car) const; // How far the body was lifted when it was last drawn.
    void upload();          // A few meshes per frame.
    void draw(std::span<const Car>,const Look&);
    void clean(std::uint64_t frame);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
