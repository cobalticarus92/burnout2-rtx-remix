#pragma once
#include "paradise_car.h"
#include "flame_art.h"
#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace b2 {
class Memory;
// Every number of the Paradise-style handling and the takedowns. The defaults
// are listed, explained and editable in data/local/paradise-drive-9.txt, which is
// written on first use and read again whenever it is saved.
struct DriveTuning {
#define B2_DRIVE_VALUES(X) \
    X(match_top_speed,1,"OURS. 1 stretches the gears so each Burnout 2 car keeps its own top speed; 0 uses the Paradise car's") \
    X(mass,1589,"Paradise car data. Car mass, kg") \
    X(half_width,1.051,"Paradise car data. Half the body box, m; decides how heavy the car is to turn") \
    X(half_length,2.413,"") \
    X(wheel_front,1.423,"Paradise car data. Wheels ahead of and behind the centre of mass, m") \
    X(wheel_rear,1.424,"") \
    X(track_front,0.829,"Paradise car data. Half the distance between the wheels, m") \
    X(track_rear,0.869,"") \
    X(wheel_radius,0.337,"Paradise car data. Average of front and rear, m") \
    X(engine_torque,519,"Paradise car data. Peak engine torque, N m") \
    X(engine_low_end,1,"Paradise car data") \
    X(engine_falloff_rpm,2800,"Paradise car data. Rpm of peak torque") \
    X(max_rpm,4600,"Paradise car data") \
    X(engine_hold,1,"Paradise car data. How tightly the engine follows the wheels") \
    X(flywheel_weight,0.2,"Paradise car data") \
    X(flywheel_friction,250,"Paradise car data") \
    X(gear_1,2.5,"Paradise car data. Gear ratios") \
    X(gear_2,1.7,"") \
    X(gear_3,1.2,"") \
    X(gear_4,0.9,"") \
    X(gear_5,0.72,"") \
    X(reverse_gear,1,"Paradise car data") \
    X(differential,2.71,"Paradise car data") \
    X(shift_1,4500,"Paradise car data. Rpm at which each gear shifts up") \
    X(shift_2,4500,"") \
    X(shift_3,4500,"") \
    X(shift_4,4500,"") \
    X(torque_1,1,"Paradise car data. Engine strength in each gear") \
    X(torque_2,1,"") \
    X(torque_3,1,"") \
    X(torque_4,1,"") \
    X(torque_5,1,"") \
    X(reverse_torque,2.125,"Paradise car data") \
    X(power_rear,1,"Paradise car data. Drive to each rear and front wheel") \
    X(power_front,0,"") \
    X(max_mph,140,"Paradise car data. Top speed without boost") \
    X(drag,0.5,"Paradise car data. Air drag") \
    X(brake_seconds,4,"Paradise car data. Time for the brakes to reach full strength") \
    X(brake_start,3,"Paradise car data. Brake strength as the pedal is held") \
    X(brake_middle,4,"") \
    X(brake_full,5,"") \
    X(brake_straight,5,"Paradise car data. Extra braking on the body, going straight and turning") \
    X(brake_turning,0.5,"") \
    X(steer_seconds,0.5,"Paradise car data. Seconds to full lock") \
    X(steer_return,2,"Paradise car data. How much faster the wheels straighten") \
    X(steer_snap,1,"OURS. How many times quicker than Paradise the wheels answer the stick, outside a drift; 1 is Paradise's") \
    X(steer_max_deg,15,"Paradise car data. Wheel angle at low speed (the game turns the wheels 1.5 times this)") \
    X(steer_min_deg,2.5,"Paradise car data. Wheel angle at top speed") \
    X(spin_damping,0.15,"Paradise car data. Turning lost each 1/60 s at top speed") \
    X(low_speed_mph,50,"Paradise car data. That starts above this speed") \
    X(low_speed_grip,22,"Paradise car data. Extra grip when catching a slide at low speed") \
    X(low_speed_gas_cut,80,"Paradise car data. Percent of gas taken away then") \
    X(downforce_lift,0.4,"Paradise car data. Grip that grows with speed") \
    X(slide_press,0.5,"OURS. Most of the push onto the road while sliding, in car weights; Paradise has no limit") \
    X(air_pull,2,"OURS; the Paradise car has 12, which cut jumps to under half Burnout 2's. Extra pull down in the air, m/s2") \
    X(rear_grip,2.25,"Paradise car data. Tyre grip before and after it lets go") \
    X(rear_slide_grip,2.25,"") \
    X(rear_pull_bias,0,"") \
    X(rear_most_force,27000,"Paradise car data. Most force from one tyre, N") \
    X(rear_pull_peak_at,0.5,"Paradise car data. Rear grip curve, forwards") \
    X(rear_pull_peak,1.2,"") \
    X(rear_pull_floor_at,1,"") \
    X(rear_pull_floor,1,"") \
    X(rear_side_peak_at,0.3,"Paradise car data. Rear grip curve, sideways") \
    X(rear_side_peak,2,"") \
    X(rear_side_floor_at,2,"") \
    X(rear_side_floor,1.4,"") \
    X(rear_drift_peak_at,1,"") \
    X(front_grip,2.25,"Paradise car data. The same for the front tyres") \
    X(front_slide_grip,2.25,"") \
    X(front_pull_bias,0.15,"") \
    X(front_most_force,27000,"") \
    X(front_pull_peak_at,0.3,"") \
    X(front_pull_peak,2,"") \
    X(front_pull_floor_at,1.5,"") \
    X(front_pull_floor,1,"") \
    X(front_side_peak_at,0.3,"") \
    X(front_side_peak,2,"") \
    X(front_side_floor_at,2,"") \
    X(front_side_floor,1.5,"") \
    X(front_drift_peak_at,1,"") \
    X(weight_side,0.05,"Paradise car data. Weight moving between the wheels") \
    X(weight_ahead,0.15,"") \
    X(weight_side_decay,0.8,"") \
    X(weight_ahead_decay,0.8,"") \
    X(drift_min_mph,40,"Paradise car data. Slowest speed for a drift; steer and touch the brake to start") \
    X(roadster_turn_in,1,"OURS. 1 keeps the Roadster's front tyres gripping in a hard turn, so it corners like the sports car; 0 is its Paradise car's own understeer") \
    X(drift_snap,1,"OURS. How much sooner the tail comes out as a drift starts; 1 is Paradise's, more feels forced") \
    X(drift_recover,0,"OURS. How quickly the car is pulled straight when you stop steering into the drift; 0 is Paradise's, where the gas holds a drift and lifting off ends it") \
    X(handbrake_drift,1,"OURS. 1 turns a short pull on the handbrake into a drift if you keep steering and hold the gas; a long pull still spins the car round") \
    X(drift_hold_deg,36,"OURS. Past this angle the car leans against going further round, so a long drift holds instead of spinning; 90 is off") \
    X(reverse_spin,10,"OURS. How hard steering on the handbrake swings the car round while reversing, radians per second squared; 0 is Paradise's") \
    X(drift_quick_steer,2,"Paradise car data. How much quicker the steering is in a drift") \
    X(drift_gas_hold,0.75,"Paradise car data. How much the gas alone holds the drift") \
    X(drift_counter_reach,0.85,"Paradise car data. Reach of countersteering without gas") \
    X(drift_build_steer,0.4,"Paradise car data. Drift build-up from steering, gas and brake") \
    X(drift_build_gas,0.1,"") \
    X(drift_build_brake,0.6,"") \
    X(drift_counter,1.4,"Paradise car data. How fast countersteering ends it") \
    X(drift_counter_base,0.45,"") \
    X(drift_counter_torque,0.15,"Paradise car data. Turning force while countersteering") \
    X(drift_torque_low,21000,"Paradise car data. Turning force from a weak to a full drift, N m") \
    X(drift_torque_mid,36000,"") \
    X(drift_torque_high,51000,"") \
    X(drift_torque_fade,0.1,"") \
    X(drift_let_off_torque,6000,"Paradise car data. Turning kick from easing off the gas") \
    X(drift_brake_torque,12000,"Paradise car data. Turning force from braking in a drift") \
    X(drift_loose_deg,9,"Paradise car data. Past this angle the drift eases when you lift") \
    X(drift_loose_decay,0.5,"") \
    X(drift_spin_damping,0.15,"Paradise car data. Turning lost each 1/60 s in a drift") \
    X(drift_side_damping,0.02,"Paradise car data. Sideways speed lost each 1/60 s") \
    X(drift_max_deg,55,"Paradise car data. No more turning force past this angle") \
    X(drift_side_push,20,"Paradise car data. Outward push, m/s2, and the angles where it fades") \
    X(drift_peak_deg,12,"") \
    X(drift_cut_deg,50,"") \
    X(drift_scale_cut,0.001,"") \
    X(drift_full_mph,100,"") \
    X(drift_power_slide,5,"") \
    X(boost_accel,5,"Paradise car data. Boost push, m/s2") \
    X(boost_max_mph,160,"Paradise car data. Top speed with boost") \
    X(boost_kick_accel,15,"Paradise car data. Kick when boost starts, m/s2") \
    X(boost_kick_mph,100,"Paradise car data. No kick above this speed") \
    X(boost_kick_max,1,"Paradise car data. Longest and shortest kick, seconds") \
    X(boost_kick_min,0.5,"") \
    X(air_damping,0.7,"Paradise default. Pitch and roll kept when leaving the ground") \
    X(landing_damping,0.6,"Paradise car data. Pitch kept on landing") \
    X(body_lean,0.05,"Paradise car data. Metres below its centre at which the tyres push the body over") \
    X(body_spring,0.175,"Paradise car data. How far the springs sink under the car's weight, m; longer is softer") \
    X(body_roll_arm,0.05,"Paradise car data. How strongly cornering rolls the body, m") \
    X(body_dive_arm,0.45,"Paradise car data. How strongly gas and brakes tip it, m") \
    X(body_travel,0.08,"Paradise car data. Most the body can move at a wheel, m") \
    X(body_swing,1,"How much of that roll and dive is shown; 1 is Paradise's, 0 is none") \
    X(body_damping,3,"Paradise car data. How quickly the rocking settles; lower is bouncier") \
    X(wheel_show,1,"How far the front wheels are drawn turned; 1 is the true angle") \
    X(slam_touch,.2,"OURS. Cars this close count as touching, m") \
    X(slam_min_mph,3,"Burnout 3 rule, OURS number. Slowest closing speed for a slam when the cars point different ways") \
    X(slam_max_mph,10,"Burnout 3 rule, OURS number. Closing speed that is always a slam") \
    X(slam_max_deg,25,"Burnout 3 rule, OURS number. The angle between the cars that counts as different ways") \
    X(slam_range_mph,15,"Burnout 3 rule, OURS number. Speed above that for a full-strength slam") \
    X(paint_share,.12,"Burnout 3 rule, OURS number. Weaker hits than this only trade paint") \
    X(shunt_mph,6,"Burnout 3 rule, OURS number. Closing speed from behind that counts as a shunt") \
    X(shunt_range_mph,20,"") \
    X(tbone_mph,30,"OURS. Ramming a rival's side at this speed is a takedown") \
    X(slam_push_mph,25,"OURS. How fast a slammed rival is thrown sideways") \
    X(slam_seconds,1.2,"OURS; Paradise has 0.75. Longest a slammed rival is thrown away from you") \
    X(slam_weak_seconds,4,"Paradise default for rivals. How much longer a wall or traffic then wrecks it") \
    X(hard_slam_mph,9,"OURS. One slam at this closing speed while boosting is a takedown; 0 is never") \
    X(slam_turn_deg,35,"OURS. How fast it is turned away, degrees per second") \
    X(steer_away_seconds,.6,"Burnout 3 rule, OURS number. How long a slammed rival is thrown away from you") \
    X(weak_seconds,2.5,"Burnout 3 rule, OURS number. How long it is out of control; a wall or traffic then wrecks it") \
    X(weak_share,.05,"Burnout 3 code. How little of the normal wall crash speed is needed then") \
    X(weak_traffic_mph,7,"OURS. Jolt against a wall that wrecks it then") \
    X(grind_mph,40,"Burnout 3 code. Both cars must be faster than this to grind") \
    X(grind_seconds,1,"Burnout 3 code. Holding a rival against a wall this long is a takedown") \
    X(rear_hit_mph,5,"OURS. Hitting a rival's back this much faster than it is going makes it lose control") \
    X(rear_spin_deg,110,"OURS. How fast its tail then comes round, degrees per second; 0 is not at all") \
    X(rear_spin_seconds,.9,"OURS. For how long") \
    X(strike_steady,.85,"OURS. Share of the knock sideways your own car is spared when the hit was yours") \
    X(slams_to_wreck,2,"OURS. This many slams within 10 seconds wreck a rival even without a wall; 0 is never") \
    X(slam_boost,25,"Burnout 3 rule, OURS size. Boost a slam moves from the victim to the attacker") \
    X(rub_boost,10,"Burnout 3 rule, OURS size. Boost per second of rubbing") \
    X(touch_seconds,2,"Paradise default. A rival that crashes this soon after any touch is your takedown") \
    X(lean_steer,.45,"OURS. Leaning on a rival you already touch becomes a slam after steering in this long (seconds of full lock); 0 is never") \
    X(safe_seconds,2.5,"Paradise default. Nothing wrecks you for this long after the takedown view") \
    X(rub_seconds,.5,"Burnout 3 rule, OURS number. Rubbing this long also earns you their crash") \
    X(check_mph,75,"Burnout Revenge rule. Traffic going your way is knocked aside from this speed") \
    X(check_boost,10,"OURS. Boost for that") \
    X(check_launch,1.15,"OURS. How fast it is thrown ahead, as a share of your speed") \
    X(check_slow,.03,"OURS. Share of your speed it costs you") \
    X(takedown_window,4,"Burnout 3 rule, OURS number. Seconds after a hit in which their crash is yours") \
    X(takedown_range,160,"Burnout 3 code. How far away they may crash, m") \
    X(clear_wait,.12,"Burnout 3 rule, OURS number. You must stay uncrashed for this long; with the takedown camera on this passes in slow motion") \
    X(chain_window,10,"Burnout 3 rule, OURS number. Seconds to make a double, triple or spree") \
    X(takedown_boost,100,"OURS. Boost given; 100 is a full bar") \
    X(wreck_launch,4.6,"Burnout 3 rule, OURS number. Upward kick of a wrecked rival, m/s") \
    X(wreck_roll,3.6,"OURS. How fast it then rolls over, radians per second") \
    X(wreck_fire,1,"OURS. Size of the fire when a rival is wrecked; 0 is none") \
    X(finish_cue,1,"OURS. 1 makes a rival smoke, and says so, while one more hit or a wall finishes it") \
    X(rush_seconds,3,"OURS. After a takedown your boost does not run down for this long; each more in a chain adds half a second, up to five") \
    X(rush_push,3,"OURS. Extra shove while you boost in that time, m/s2") \
    X(rush_kick,4,"OURS. Speed you gain as you get your car back, m/s") \
    X(chain_show,1,"OURS. 1 shows how long you have left for the next takedown of a chain") \
    X(rival_attack_seconds,9,"OURS. About how often a rival beside you swerves at you; 0 is never") \
    X(rival_push,2.5,"OURS. How hard their slam shoves you, m/s") \
    X(player_weak,.4,"Burnout 3 rule, OURS number. Share of the wall crash speed that wrecks you just after their slam") \
    X(hit_shake,1.25,"Paradise default. Shake when you hit or are hit; fades over a second") \
    X(hit_jolt,1,"OURS. How hard a hit rocks the body on its springs") \
    X(bumper_fov,80,"Paradise car data. Bumper view angle, and with full boost at top speed") \
    X(bumper_fov_boost,105,"") \
    X(bumper_yaw_spring,.7,"Paradise car data. How quickly the bumper view follows turns, hills and leaning") \
    X(bumper_pitch_spring,.4,"") \
    X(bumper_roll_spring,.1,"") \
    X(crash_camera,1,"1 uses Paradise's crash view, 0 Burnout 2's") \
    X(crash_distance_slow,4,"Paradise default. Metres from the wreck, slow and fast") \
    X(crash_distance_fast,9,"") \
    X(crash_height,.5,"Paradise default. Metres above it") \
    X(crash_fov,80,"Paradise default. View angle") \
    X(crash_shot_seconds,2,"Paradise default. Shortest time on one crash shot before another") \
    X(crash_tumble_turn,2.5,"OURS. How fast a wreck must roll, radians per second, for the shots that travel with it") \
    X(crash_slow_every,3,"Paradise's rule: every third big crash slows time. Ours is a quarter speed; its near-freeze is not possible here. 0 is never") \
    X(crash_slow_mph,70,"OURS. Speed that counts as a big crash") \
    X(crash_slow_seconds,1,"OURS. How long that lasts") \
    X(flame_length,.25,"OURS, by a picture of Burnout 3: an ion pulse at the pipes. Its length, m") \
    X(flame_width,.06,"OURS. Half the width of the bright middle, m; the soft glow around it is about twice as wide") \
    X(flame_fade,.75,"Paradise default. Seconds the flames take to die out") \
    X(pipe_apart,.5,"OURS. Pipes this share of the way from the middle to the rear wheels") \
    X(pipe_height,.02,"OURS. Pipe height above the middle of the rear wheels, m") \
    X(camera_distance,7,"Paradise car data (6.6 to 9 by car). Metres from the swing point back to the camera") \
    X(camera_height,.9,"Paradise car data (0.8 to 1.7 by car). Camera height above the car's middle") \
    X(camera_ahead,1.6,"Paradise car data (1.4 to 2.4 by car). How far ahead of the car's centre the camera swings around") \
    X(camera_down_deg,0,"Paradise car data (0 to 5 by car). Downward tilt") \
    X(camera_fov,80,"Paradise car data. View angle at rest; the game then widens it a little, like Paradise") \
    X(camera_fov_speed,95,"Paradise car data. View angle at top speed") \
    X(camera_fov_boost,15,"Paradise default. Extra angle when boosting flat out") \
    X(camera_yaw_spring,.08,"Paradise car data. How quickly the camera swings behind the car; lower lags more") \
    X(camera_snap,1.8,"OURS. How many times quicker than Paradise the camera swings behind the car, outside a drift; 1 is Paradise's") \
    X(camera_drift_spring,.07,"Paradise car data (0.05 to 0.09 by car). ... in a drift") \
    X(camera_pitch_spring,.55,"Paradise car data. How quickly it follows hills") \
    X(camera_shake,1,"Strength of the shake, on top of the Camera shake setting in the Esc menu; 1 leaves that alone") \
    X(takedown_hide_hud,1,"OURS. 1 fades the rest of the screen display out while a takedown is announced, 0 leaves it") \
    X(takedown_camera_seconds,1.8,"The Burnout 3 view from here on. OURS, shorter than Burnout 3's 2.8. Slow-motion look at the wreck; you still steer") \
    X(takedown_camera_distance,6,"Burnout 3 default. Metres from the wreck") \
    X(takedown_camera_height,2,"Burnout 3 default. Metres above it") \
    X(takedown_camera_turn,60,"Burnout 3 default. Degrees per second around it") \
    X(takedown_camera_fov,60,"Burnout 3 default. View angle") \
    X(takedown_fly_seconds,.5,"The Paradise view from here on. Paradise default. Flight from your car to the wreck, and back") \
    X(takedown_leave_seconds,1.5,"Paradise default. When the flight back starts") \
    X(takedown_near,4,"Paradise default. Metres from a wreck that lies still, and from a fast one") \
    X(takedown_far,8,"") \
    X(takedown_cut_every,3,"OURS; Paradise cuts away only in Road Rage. Every third takedown, and each one in a chain, gets a roadside or travelling shot. 1 is always, 0 never") \
    X(takedown_cut_seconds,1.2,"OURS. How long that is") \
    X(takedown_revenge,1,"1 gives a revenge takedown Paradise's longer shot in three steps, without its flashes") \
    X(stunt_landing,10,"OURS. Boost for a clean landing: Paradise wants .75 seconds in the air and the nose within 10 degrees") \
    X(stunt_spin,25,"OURS. Boost for each half turn of a flat spin in the air") \
    X(stunt_roll,50,"OURS. Boost for each barrel roll landed") \
    X(own_car_numbers,1,"1 gives each Burnout 2 car the numbers of a Paradise car like it (our pairing); a number you change in this file still wins. 0 uses the one car above for all") \
    X(real_springs,.25,"1 puts the car itself on Paradise's softer springs, 0 on Burnout 2's; in between is a mix. Higher floats more") \
    X(spring_settle,.8,"OURS. How well the springs stop bouncing: 1 stops dead, 0.2 (Paradise's own damping) keeps bobbing") \
    X(anti_roll,1,"OURS. Anti-roll bars front and rear: links the left and right wheels so the car stays flat. 1 halves the lean, 2 cuts it to a third, 0 is none") \
    X(anti_roll_settle,.4,"OURS. How strongly the bars stop side-to-side rocking") \
    X(landing_settle_seconds,.1,"Paradise car data. After a long jump, how long the rebound is calmed") \
    X(handbrake,1,"1 makes the gear buttons (B and Y on an Xbox pad) the handbrake; automatic gears only, and not while boosting") \
    X(burnout_push,4,"OURS. Extra shove when you let go of the brake after spinning the wheels, m/s2; 0 turns the burnout off") \
    X(donut_turn,2.6,"OURS. Steer while spinning the wheels at a standstill and the car swings round its nose this fast, radians per second; 0 is off") \
    X(loose_grip,.55,"OURS. Grip on grass and gravel; 1 is as good as road. Paradise's own table is not on this PC") \
    X(surface_rear,.8,"Paradise car data. How much of that the rear and front tyres feel") \
    X(surface_front,.264,"") \
    X(air_level,1,"Paradise's self-levelling and barrel rolls in the air, 0 is off") \
    X(air_steer,.5,"OURS. Turning from the stick in the air, radians per second per second") \
    X(roll_limit,.85,"Paradise car data. Fastest barrel roll, turns per second") \
    X(wall_soft,.75,"OURS; Paradise keeps a quarter of a wall's kick. Share of the speed along the wall that you get back") \
    X(wall_spin,.75,"Paradise takes three quarters off a wall's kick. Share of the spin from a glancing wall hit that is taken away") \
    X(wall_crash_mph,90.6,"Paradise default. Speed straight into a wall that wrecks you; 0 uses Burnout 2's 61") \
    X(paradise_contact,1,"1 judges slams, shunts and paint by Paradise's rules and numbers, 0 by the Burnout 3 style ones above") \
    X(aftertouch,1,"Burnout 3 rule with Paradise's force. How strongly the stick steers your wreck, from the moment you crash; 0 is off") \
    X(impact_time,1,"Burnout 3 rule. 1 slows time while you hold boost in a crash (one player)") \
    X(tailgate_boost,8,"Burnout 3 rule, OURS number. Boost per second for sitting behind a rival") \
    X(tailgate_range,12,"Burnout 3 rule, OURS number. How close that is, m") \
    X(check_boosting,1,"The user's rule. 1 allows a traffic check only while you are boosting") \
    X(check_bars,2,"The user's rule. Shortest boost bar for a traffic check: 2 is one takedown's worth, 1 any bar, 4 the longest") \
    X(grow_boost,1,"Burnout 3 rule. 1 lets each takedown add a spare boost bar, up to three; a crash loses one") \
    X(rival_match,3,"Burnout 3 rule, OURS number. How hard one rival speeds up or slows down to stay beside you, m/s2") \
    X(psyche_out,1,"OURS; Burnout 3's own rule could not be read. 1 pays for a rival that crashes while you crowd it without touching") \
    X(hit_sounds,1,"1 plays Burnout 2's crash sounds and sparks for slams and takedowns") \
    X(takedown_sounds,1,"OURS. How loud Burnout 2's own sounds mark a rival ready to finish, a takedown, a chain and a medal target, up to 1.5; 0 is off") \
    X(exhaust,1,"1 adds pops when you lift off and smoke when pulling away") \
    X(look_back,1,"1 uses Paradise's view for looking back, 0 Burnout 2's") \
    X(camera_walls,1,"1 keeps the camera on your side of walls") \
    X(rage_seconds,180,"Road Rage from here on. Burnout 3's three minutes") \
    X(rage_bronze,5,"OURS. Takedowns for a bronze, silver and gold medal") \
    X(rage_silver,10,"") \
    X(rage_gold,15,"") \
    X(rage_rival_seconds,2.5,"OURS. How soon a wrecked rival is back") \
    X(rage_anger,2.5,"OURS. How many times more often rivals swerve at you") \
    X(rage_stick,20,"Paradise's. How hard rivals speed up or slow down to stay with you, m/s2; 0 leaves them to Burnout 2") \
    X(rage_close_mph,60,"Paradise's. The most by which they are faster than you from behind, or slower from ahead") \
    X(rage_attackers,2,"Paradise's. How many of them come right beside you at once") \
    X(rage_wait_ahead,30,"Paradise's. How far ahead of you the others keep, m") \
    X(rage_beside,3.5,"Paradise's. How far to your side the attackers drive, middle to middle, m") \
    X(rage_far,60,"OURS. A rival further behind you than this, m, is brought back close while you cannot see it, as in Paradise; 0 leaves it to catch up by driving") \
    X(rage_back_mph,300,"OURS. How much faster than you it is brought back") \
    X(rage_log,1,"1 writes how far the rivals are from you, once a second, to road-rage-log.txt beside this file") \
    X(rage_crash_damage,18,"OURS. Damage out of 100 from a crash, from being taken down, and from a slam") \
    X(rage_taken_damage,25,"") \
    X(rage_slam_damage,2,"") \
    X(rage_weight,1,"OURS. How much a car's weight counts for damage: 1 in full, 0 all cars alike") \
    X(rage_critical,70,"OURS. Damage out of 100 from which you are warned") \
    X(breaker_fill,20,"OURS. Boost for every car you wreck in a crash, percent of a bar (Crashbreaker and Road Rage)") \
    X(breaker_boost,25,"OURS. Least boost for a Crashbreaker; a full bar gives the widest and strongest") \
    X(blast_radius,30,"Burnout 3 rule. How far a full blast reaches, m") \
    X(blast_push,26,"OURS, twice what your own wreck gets: Burnout 3's proportion. How fast it throws a car beside it, m/s") \
    X(breaker_lift,13,"OURS; Burnout 3 also throws your own wreck straight up. How fast, m/s") \
    X(breaker_steer,.9,"Burnout 3 rule. After a blast time slows and the stick steers harder, for this long in game time") \
    X(breaker_steer_push,2,"OURS. How many times harder the stick steers a wreck in the air than one on the road")
#define X(name,value,help) float name=float(value);
    B2_DRIVE_VALUES(X)
#undef X
};
class ParadiseDrive {
public:
    bool handling=false,takedowns=false,camera=false,takedown_camera=false,flames=false;
    std::array<float,3> flame_tint{1,.55f,.1f}; // Of the boost flames; the menu's.
    bool takedown_orbit=false,crash_shots=true; // Burnout 3's takedown view instead of Paradise's; more than one crash view.
    bool traffic_checks=true;float steady=.35f; // Camera shake, as a share of Paradise's.
    bool any() const {return handling || takedowns || camera || flames || chosen;}
    // Road Rage and Crashbreaker (paradise_modes.inc). Road Rage needs takedowns, so
    // these keep what the player asked for.
    bool wanted_takedowns=false,wanted_takedown_camera=false;
    std::uint32_t chosen=0,storage=0; // 1 Road Rage, 2 Crashbreaker; a page of guest memory for their texts.
    bool raging(const Memory&) const;
    struct Player;
    void pack(Memory&,Player&,std::uint32_t body); // Road Rage: who attacks and who waits, once a step.
    bool rival_slides(const Memory&,std::uint32_t racer) const; // It is out of sight and too far behind: no physics until it is back.
    void rage_note(const Memory&,Player&,std::uint32_t body);
    struct Crumb {std::array<float,3> at{};float pace=0;};std::deque<Crumb> crumbs; // Your way through the last bends.
    unsigned noted=0,noted_near=0;float noted_at=0;
    void rival_pace(Memory&,std::uint32_t racer,bool rails); // Then its speed and steering, where the title sets them.
    bool breaking(const Memory&) const;
    bool special(const Memory& memory) const {return chosen && (raging(memory) || breaking(memory));}
    void start();
    // The title replays a race by driving it again from the buttons pressed. Our driving
    // and takedowns do not run there, so the cars soon stood elsewhere, and the title then
    // ended the replay and began it again, over and over. So where every car really was is
    // kept for each step (paradise_replay.inc) and the replay is led along that.
    struct Moment {
        std::uint32_t racer=0;std::array<std::uint32_t,16> place{};std::array<std::uint32_t,40> motion{};
        std::uint32_t speed=0,crashed=0,countdown=0,boost=0;
    };
    using Still=std::array<Moment,4>;
    struct Tape {std::deque<Still> frames;bool changed=false,broken=false,endless=false;} tape;
    void record(const Memory&,std::uint32_t step);
    bool replaying(const Memory&) const; // The title's replay of a race that ours had a part in.
    void lead(Memory&) const; // Puts every car where it was.
    std::vector<std::uint32_t> crash_now(const Memory&) const; // Who crashed at this point and has not yet.
    bool crash_soon(const Memory&,std::uint32_t racer) const;
    float race_clock=0; // The last race time seen; it falls when another race begins.
    std::string steer_keys="left stick",blast_keys="gear up or down"; // The buttons for it, by the names on the player's own keyboard or pad.
    struct MenuItem {std::uint32_t text=0,flags=0,type=0,mode=0;};
    struct Menu {std::uint32_t column=0;unsigned first=0;std::vector<MenuItem> all;} menu;
    std::uint32_t title_entry=0,title_text=0; // The results page's own heading, to put back.
    struct Event {
        std::uint32_t racer=0;float elapsed=0,left=0,damage=0,slam_seen=1000,over_time=0,smoke=0,crash_time=0;
        unsigned takedowns=0,medal=0;std::uint32_t wrecks=0,used=0,paid=0;float boost=0; // Wrecks already paid out as boost, and the bar in percent.
       
        unsigned warned=0;bool critical=false; // What has been said about the clock and the damage.
        bool begun=false,over=false,totalled=false,held=true,ready=false,told=false,circling=false;
        float flight=0,burning=0,flame=0; // After a blast of your own: time left to steer, and to burn.
        float angle=0,pace=0,high=0; // The look at a totalled car.
    } event;
    struct Blast {std::array<float,3> place{};float radius=0,strength=0,delay=0;unsigned generation=0;std::uint32_t source=0;};
    std::vector<Blast> blasts,exploding;
    struct Caught {std::uint32_t racer=0,traffic=0;};
    std::vector<Caught> caught; // Traffic a blast wrecks; presentation runs the title's own routine.
    std::vector<std::uint32_t> exploded;
    struct Burst {std::array<float,3> place{};float age=0,size=0;bool trail=false;}; // A trail is fire left behind by a burning wreck.
    std::vector<Burst> bursts;
    bool finish_race=false; // Presentation runs the title's own finish.
    void mode_step(Memory&,std::uint32_t racer);
    void blow(Memory&);
    void count_takedown(Memory&);
    struct Line {std::string text;float x=0,y=0,size=0;int side=0;std::array<float,3> colour{};}; // Side: -1 starts at x, 0 is centred, 1 ends there.
    std::vector<Line> lines(const Memory&) const;
    bool talking(const Memory&) const;
    bool lines_drawn=true;
    unsigned generation=0; // Counts changes to the numbers.
    void choose(const std::filesystem::path& tuning_path); // Reads this tuning file.
    std::filesystem::path tuning_path;
    std::optional<std::string> take_message();
    void refresh_tuning(); // Reads the tuning file again if it was saved.
    DriveTuning tuning;
    std::string tuning_error;

    struct Rival {
        std::uint32_t racer=0;
        // Seconds since you last hit it, touched it, finished rubbing it and it met a wall.
        float slam=1000,contact=1000,rubbed=1000,wall=1000,clear=-1;
        // Burnout 3's slam: how long it is thrown away, which way, how weak it is.
        float hold=0,length=0,most=0,weak=0,grind=0,rub=0,knock_age=1000,last_slam=1000;
        float attack=0,next_attack=5; // Its own swerve at you.
        // Road Rage: where it wants to be along the road from you and on which side, and
        // whether it is one of those attacking. Then its speed while the title moves it without physics.
        float place=0,lane=0,rail=0,top=0,raised=0;bool pack=false,leads=false,roomy=true,on_rails=false;
        bool slide=false;float late=0,proven=0; // Being brought back; how long it has been too far behind; how fast you drove where it is now.
        float spin=0,spin_way=0,spin_size=0; // Hit from behind: how long its tail still swings, which way, how hard.
        bool ahead=false,known=false,revenge=false;unsigned slams=0;
        bool called=false; // Its warning as ready to finish has sounded.
        bool struck=false;float trail=0,puff=0; // Wrecked by you: still to be thrown, and how long it smokes.
        const char* how=nullptr; // What finished it.
        float traffic=1000; // Since it met a real traffic car.
        float steer=0;           // Which way it has been steering, as slam_steer below.
        float near_time=0,near_age=1000,crashed=1000,grudge=0,wobble=1000,wobble_way=0;
        std::array<float,3> way{},last{},knock{};
    };
    struct Player {
        std::uint32_t racer=0;
        bool air=false,drifting=false,settled=false;
        std::array<float,3> force{},torque{};
        ParadiseCar car;
        // The speed our last step should have led to, and how far off it was.
        std::array<float,3> expected{},knock{},expected_speed{}; // The last is last step's speed.
        float air_time=0,since_takedown=1000,slam_steer=0;
        float slammed=1000;std::uint32_t slammed_by=0; // By a rival: how long ago, and which.
        float rush=0,kick=0,prey=0; // After a takedown: free boost, the shove back into the race; a rival ready to finish.
        float quiet=0; // Until the next such warning may sound.
        float strike=0,strike_turn=0; // Just after your own hit: how long the car is still held steady, and its last turning.
        float hit=1000,hit_size=0; // For the shake.
        bool ready=false;
        unsigned chain=0;
        std::uint32_t kind=UINT32_MAX;unsigned generation=0;DriveTuning own; // This car's numbers.
        std::array<float,3> begin_speed{}; // As the last step began, before walls had their say.
        float slam_time=0,slam_total=0,slam_way=0,shunt_time=0,shunt_speed=0;std::array<float,3> shunt_way{};
        float roll_free=0,landed=1000;bool barrel=false; // Jumps.
        bool donut=false;float spinning=0,launch=0,puff=0; // Wheelspin at a standstill, and exhaust smoke.
        float tail_time=0,tail_grace=0;std::uint32_t hunter=0;
        unsigned spare_bars=0;float spare=0; // Burnout 3's longer boost bar.
        // Traffic knocked aside: cars still to be thrown, and your speed and turning from before.
        std::vector<std::uint32_t> checks;float since_check=1000,check_touch=1000;unsigned check_chain=0;
        std::array<float,3> check_speed{},check_turn{};bool check_fresh=false;
        float safe=0; // Just after a takedown nothing wrecks you.
        // Stunts in the air: turned and rolled so far, and since landing (-1 is not landed).
        float stunt_time=0,stunt_turn=0,stunt_roll=0,stunt_wait=-1,expected_turn=0;std::array<float,3> stunt_nose{};
        float touched=0;bool impact_time=false; // While crashed: how long the wreck was steered.
        // Drawn only: how the body rocks on its springs (radians) and where the
        // front wheels point. The physics and the original's damage never see it.
        std::array<float,2> load{},rock{},rock_before{},rock_speed{};
        std::array<float,2> twist{};std::array<bool,2> twisted{};float own_spring=0; // Anti-roll bars, front and rear.
        float wheel=0,wheel_before=0;std::uint64_t look_step=0;bool looks=false;
        std::array<Rival,8> rivals{};
        Rival& rival(std::uint32_t racer);
    };
    std::array<Player,2> players;
    // Burnout 2 eases the stick in before our own steering sees it. While our
    // handling is on that is switched off; these put it back.
    struct Stick {std::uint32_t body=0;float step=0;};
    std::array<Stick,2> sticks;
    // Paradise's springs on the car itself; these put the original's back.
    struct Springs {std::uint32_t body=0;std::array<float,3> kept{},written{};};
    std::array<Springs,2> springs;
    // Sounds, sparks and smoke of the title's own, for presentation to set off.
    struct Effect {std::uint32_t kind=0,racer=0;std::array<float,3> place{},way{};float strength=0;};
    std::vector<Effect> effects;
    void effect(std::uint32_t kind,std::uint32_t racer,std::array<float,3> place,float strength,std::array<float,3> way={});
    // Single samples of the title's that a race has loaded: its display sounds (HUD) and
    // its crash sounds, each by its place in the title's own list.
    enum class Sample:std::uint32_t {ignite=0x2C,timer_end=0x4C,perfect_lap=0x10,swoosh=0x64,medal=0x6C,deep_impact=0x10010,tearing=0x100A0};
    struct Cue {Sample sample{};float volume=0,pitch=1,wait=0;};
    std::vector<Cue> cues;
    void cue(Sample sample,float volume,float pitch=1,float wait=0); // Seconds of real time, also while time is slowed.
    std::vector<Cue> due_cues(float seconds);
    struct Look {float roll=0,pitch=0,wheel=0;bool wheels=false;};
    std::optional<Look> look(std::uint32_t racer,std::uint64_t step,float fraction,bool paused) const;
    // Presentation shows these in the title's own race text; what it cannot place
    // goes to notes, which the app draws itself.
    struct Message {std::string text;unsigned player=0;};
    std::vector<Message> messages;
    std::vector<Message> later; // For when the takedown's own words are over.
    std::vector<std::string> notes;
    // Words for a Crash junction, which has no race text of its own: Presentation draws
    // them with the title's burning letters.
    struct Shout {std::string text;float age=0;} shout;
    static constexpr float shout_seconds=2;
    float display=1; // How much of the rest of the screen display is shown.
    float hidden_for=0;bool hiding=false;
    // A longer boost bar is named only once the takedown's own words and view are over.
    std::string bar_text;unsigned bar_player=0;float bar_wait=0;
    static constexpr float bar_step=52.f/125; // How much of the boost bar each spare one adds: whole marks of its pattern.
    unsigned bar_pieces(std::uint32_t racer,std::array<float,3>& full) const; // Spare bars, and how full each is.
    void fade_display(const Memory&,float seconds);
    static bool announcing(const Memory&); // One of our own texts is on the screen.
    static constexpr std::uint32_t text_widget=0x30F6D8,text_letters=0x30F8F8+0x44;

    // A chase or takedown view for one fixed game step. Presentation draws it
    // in place of the original camera's pose and puts the original back after.
    struct Shot {
        bool valid=false,cut=false;
        std::array<float,3> eye{},ahead{},up{};
        float width=0; // Tangent of half the horizontal angle, for a 16:9 screen.
    };
    struct View {
        std::uint32_t racer=0;std::uint64_t step=0;
        bool ready=false,air=false,in_takedown=false;
        std::array<float,3> follow{},velocity{},place{};
        float yaw=0,pitch=0,yaw_spring=0,pitch_spring=1,drift=0,boost=0,fov=0;
        float air_time=0,roll=0,roll_speed=0,hang=0,shaking=0;std::array<float,3> middle{};bool measured=false;
        float bump=0,impact=0;
        bool bumper=false,crashed=false,back=false;float room=1; // How far out walls let the camera go.
        float lean=0,crash_blend=0,crash_far=0;std::array<float,3> crash_way{};
        std::array<float,2> wobble{},wobble_speed{};
        // Which crash shot is on: 0 hangs behind, 1 close by, 2 ahead of it, 3 beside it, 4 the roadside.
        unsigned take=0,cuts=0;float crash_time=0,take_time=0,calm=0,hidden=0,tumble=0,take_room=1,crash_slow=0,crash_speed=0;
        bool slow_wanted=false;std::array<float,3> take_way{},spot{},seen{},roof{};
        Shot shot;
    };
    struct Takedown {std::uint32_t victim=0;float time=0,angle=0,turn=1;bool wanted=false;float pace=1;
        bool revenge=false,leaving=false;unsigned chain=0,kind=0,part=0; // Paradise's: 0 there and back, 1 with a cut, 2 revenge.
        float left=0,still=0,speed=0,room=1,hidden=0;std::array<float,3> way{},place{},spot{},seen{};
    };
    std::vector<std::uint32_t> cleared; // Wrecked traffic, far away, for presentation to take off the road.
    std::array<View,2> views;
    Takedown takedown;
    std::vector<std::uint32_t> wrecks; // Rivals to crash; presentation runs the title's own routine.
    // Called once per game step, before the original chase camera (ADCA0).
    const Shot* step_camera(Memory&,std::uint32_t wrapper,std::uint32_t racer,std::uint64_t step);
    const Shot* gameplay_view(Memory&,std::uint32_t wrapper,std::uint32_t racer,View&,std::uint32_t body,std::uint32_t mode,float dt,bool had,bool forced);
    const Shot* takedown_view(Memory&,std::uint32_t wrapper,std::uint32_t racer,View&,std::uint32_t body,std::uint32_t mode,float dt,bool had);
    unsigned crash_count=0,big_crashes=0,takedown_count=0;
    const Shot* shot(std::uint32_t racer) const;
    void watch(Memory&,std::uint64_t step); // Ends our slow motion if the race view has gone.
    void end_takedown(Memory&);
    bool slowed=false;
    const Shot* totalled_view(Memory&,std::uint32_t racer,View&,std::uint32_t body,float dt,bool had);

    // Boost flames, as Paradise switches them: on at once, dying out over .75 s.
    struct Flame {
        std::uint32_t racer=0;bool lit=false;float age=0,fade=0,clock=0,strength=0;
        std::array<float,3> place{},side{},up{},ahead{};
        std::array<std::array<float,3>,4> pipes{};unsigned count=0; // In the car's own axes.
        float gas=0,pop=0,low=0; // Low: 1 as the boost runs out.
    };
    std::array<Flame,4> fires;
    void burn(const Memory&,float seconds); // Once per drawn frame, with the cars where they are drawn.
    struct Lens {std::array<float,3> eye{},right{},up{},ahead{};float wide=1,tall=1,near_plane=.1f,far_plane=1000;};
    // The fire itself, boost and blasts, as cards of the sheet in flame_art.h.
    std::vector<flame::Card> fire_cards(const std::array<float,3>& eye) const;
    // Triangles for them: x y z w in clip space, r g b a, then u v.
    static std::vector<std::array<float,10>> card_triangles(const Lens&,const std::vector<flame::Card>&);
    // What else a blast throws out: x y z w in clip space, then r g b a.
    void burst_triangles(const Lens&,std::vector<std::array<float,8>>&) const;
    std::vector<std::array<float,8>> blast_triangles(const Lens& lens) const {std::vector<std::array<float,8>> out;burst_triangles(lens,out);return out;}
    float random();
private:
    std::vector<std::array<float,3>> shake;
    std::uint32_t seed=0x2F6E2B1;
    std::filesystem::file_time_type tuning_time{};
    bool tuning_loaded=false;
};
}
