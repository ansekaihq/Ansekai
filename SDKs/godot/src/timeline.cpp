#include "timeline.hpp"

#include <godot_cpp/core/class_db.hpp>

/**
 * Usings
 */
using godot::PackedFloat64Array;
using godot::Ref;

AnsekaiTimeline::~AnsekaiTimeline()
{
    ansekai_timeline_destroy(timeline_);
}

Ref<AnsekaiTimeline> AnsekaiTimeline::create(int64_t count, double kept)
{
    Ref<AnsekaiTimeline> line;

    line.instantiate();
    line->count_ = count > 0 ? count : 1;
    line->timeline_ = ansekai_timeline_create(static_cast<size_t>(line->count_), kept);
    return line;
}

void AnsekaiTimeline::push(double time, const PackedFloat64Array &values)
{
    // A snapshot with too few numbers would read past its end
    if (timeline_ && values.size() >= count_)
    {
        ansekai_timeline_push(timeline_, time, values.ptr());
    }
}

PackedFloat64Array AnsekaiTimeline::sample(double time, int64_t angles) const
{
    PackedFloat64Array out;

    if (!timeline_)
    {
        return out;
    }

    out.resize(count_);

    if (!ansekai_timeline_sample(timeline_, time, static_cast<uint32_t>(angles), out.ptrw()))
    {
        out.clear();
    }

    return out;
}

void AnsekaiTimeline::clear()
{
    ansekai_timeline_clear(timeline_);
}

void AnsekaiTimeline::_bind_methods()
{
    godot::ClassDB::bind_static_method("AnsekaiTimeline", godot::D_METHOD("create", "count", "kept"), &AnsekaiTimeline::create, DEFVAL(1.0));
    godot::ClassDB::bind_method(godot::D_METHOD("push", "time", "values"), &AnsekaiTimeline::push);
    godot::ClassDB::bind_method(godot::D_METHOD("sample", "time", "angles"), &AnsekaiTimeline::sample, DEFVAL(0));
    godot::ClassDB::bind_method(godot::D_METHOD("clear"), &AnsekaiTimeline::clear);
}
