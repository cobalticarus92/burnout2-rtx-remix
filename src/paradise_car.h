#pragma once
#include <array>

namespace b2 {
struct DriveTuning;
// One fixed step of a car the way Burnout Paradise works it out: engine and
// gearbox onto four spinning wheels, a grip curve and a grip limit per tyre,
// steering, drift and boost, in Paradise's order. Our own code. It works in the
// plane of the car and knows nothing about Burnout 2; paradise_drive.cpp feeds it.
struct ParadiseCar {
    using Vector=std::array<float,3>;
    struct Input {
        float dt=0,gas=0,brake=0,steer=0; // The pedals are already swapped in reverse.
        bool handbrake=false;std::array<float,4> surface{1,1,1,1}; // Grip under each wheel; 1 is road.
        bool boost=false,reverse=false,hit=false; // hit: something else just shoved the car.
        float stretch=1; // This car's top speed over the Paradise car's.
    };
    struct Motion {float side=0,ahead=0,spin=0;}; // m/s, m/s, rad/s about up.
    // Wheels 0 and 1 are the front pair, 2 and 3 the rear; even ones are on -side.
    std::array<float,4> wheel{},drive{};
    std::array<bool,4> sliding{};
    bool rolling=false; // False until the wheels have been set to the road speed.
    float flywheel=104.72f,rpm=1000,clutch=1;int gear=1; // Gear 0 is reverse.
    float steer=0,most_steer=15,angle=0; // Stick after smoothing, degrees, radians.
    float brakes=0;
    int drift=0; // 1 with a positive stick, -1 with a negative one, 0 is none.
    float scale=0,drift_time=0,gripped=0,let_off=0,held_speed=0,counter=0,quick_steer=0;
    float boosting=0,since_kick=10,kick=0;
    bool flicked=false; // The drift came out of a handbrake turn.
    bool hand=false;float hand_time=0,hand_off=10; // Handbrake: on, for how long, since when off.
    std::array<float,4> surface{1,1,1,1};
    std::array<float,2> transfer{};Vector last{};
    float press=0; // N, straight down, from sliding.

    void land(const DriveTuning&,Motion,float stretch); // Wheels to road speed, as after a jump.
    void leave_drift();
    // Moves the car on by one step. The axes are the car's side, up and nose.
    void step(const DriveTuning&,const Input&,Motion&,const Vector& side,const Vector& up,const Vector& ahead,float climb);
    float drawn_angle(Motion) const; // Where the front wheels point, radians about up.
private:
    float engine(const DriveTuning&,const Input&,float ahead,float gas);
    void turn_wheels(const DriveTuning&,const Input&,Motion,float stick,float gas);
    void slide(const DriveTuning&,const Input&,Motion&,Motion& push,float stick,float gas);
    float brake_strength(const DriveTuning&,const Input&,float mph);
    void tyres(const DriveTuning&,Motion&,unsigned first,float pressed,float direction,const std::array<bool,4>& locked,const std::array<float,4>& load,float dt);
};
}
