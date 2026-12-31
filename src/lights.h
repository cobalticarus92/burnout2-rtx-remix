#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace b2 {
class Memory;
enum class LightKind : std::uint8_t {lamp,headlight,tail,brake,indicator,reverse,beacon,fixture,blast};
// One thing in the game's world that gives light, in the game's own coordinates.
struct SceneLight {
    std::uint64_t id=0;                 // The same light keeps its number from frame to frame.
    LightKind kind=LightKind::lamp;
    bool lit=true;                      // Whether the game has it switched on.
    std::array<float,3> position{};
    std::array<float,3> direction{};    // Unit length, or zero for light that goes everywhere.
    std::array<float,3> color{1,1,1};   // The game's display colour; its brightest channel is 1.
    float size=1;                       // Size of the glow the game draws around it, in metres.
    float level=1;                      // Moment of its blinking, 0 to 1.
    bool overhead=false;                // A lamp on a post or a mast, which the game gives a lens flare.
    bool level_changes=false;           // It blinks: a signal rather than a lamp to see by.
    float area=0;                       // Shining surface of a fixture in a ceiling or a wall, in square metres.
    std::array<float,3> along{};        // The way its long side runs, across its direction,
    float length=0,width=0;             // and its sides in metres.
    float radius=0;                     // Of the lamp itself, where it is known.
    std::vector<std::array<float,3>> bulbs; // The points of a car's lamp that this light stands for.
};
// Filled while the game draws its cars, and taken over once per frame.
struct SceneLights {
    bool enabled=false;
    bool all_around=false; // Have the game draw what is behind its camera too: it lights, shades and is reflected.
    bool reflecting=false; // While the game draws its small reflection views, which keep their own limits.
    std::vector<SceneLight> vehicles;
};
// Street lamps, runway lights and other fixed lights of the loaded part of the track.
void fixed_lights(const Memory&,std::vector<SceneLight>&);
}
