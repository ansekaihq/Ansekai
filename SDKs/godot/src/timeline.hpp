#pragma once

#include <ansekai/ansekai.h>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>

// Snapshots of numbers by the time of a room, to draw others smoothly at the render time of the room
//   var line := AnsekaiTimeline.create(4)   # x, y, z and a turn
//   line.push(change.time, [at.x, at.y, at.z, yaw])
//   var now := line.sample(room.render_time(), 1 << 3)   # the fourth number is an angle
class AnsekaiTimeline : public godot::RefCounted
{
    GDCLASS(AnsekaiTimeline, godot::RefCounted)

public:
    ~AnsekaiTimeline();

    // Count numbers in every snapshot, kept seconds of them stay behind the newest
    static godot::Ref<AnsekaiTimeline> create(int64_t count, double kept);

    void push(double time, const godot::PackedFloat64Array &values);

    // The numbers at a time, blended between the snapshots around it, empty while there is none
    // A bit of angles marks a number as an angle in radians, it turns the short way around
    godot::PackedFloat64Array sample(double time, int64_t angles) const;

    void clear();

protected:
    static void _bind_methods();

private:
    ansekai_timeline *timeline_ = nullptr;
    int64_t count_ = 0;
};
