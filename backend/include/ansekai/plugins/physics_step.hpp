#pragma once

// Jolt.h comes first, every other header of Jolt needs it
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <chrono>

// What the worlds of the code and the world of a room both give Jolt: two layers, and an end for a step that takes too long
namespace ansekai::plugins::physics
{
    inline constexpr JPH::ObjectLayer kStill = 0;
    inline constexpr JPH::ObjectLayer kMoving = 1;
    inline constexpr JPH::BroadPhaseLayer kStillLayer(0);
    inline constexpr JPH::BroadPhaseLayer kMovingLayer(1);

    // The time of a step. A step has no end of its own: thousands of bodies in one place all touch each other. Jolt asks for every pair and every contact,
    // once the time is over the answer is that they don't touch and the step ends soon after
    class StepTime
    {
    public:
        using Clock = std::chrono::steady_clock;

        void start(Clock::time_point end)
        {
            end_ = end;
            asked_ = 0;
            over_ = false;
        }

        bool over() const
        {
            return over_;
        }

        // The clock is read now and then only
        bool ask() const
        {
            if (!over_ && (++asked_ & 63) == 0)
            {
                over_ = Clock::now() > end_;
            }

            return over_;
        }

    private:
        Clock::time_point end_ = Clock::time_point::max();
        mutable unsigned asked_ = 0;
        mutable bool over_ = false;
    };

    // What never moves doesn't collide with itself
    class Layers final : public JPH::BroadPhaseLayerInterface
    {
    public:
        JPH::uint GetNumBroadPhaseLayers() const override
        {
            return 2;
        }

        JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
        {
            return layer == kStill ? kStillLayer : kMovingLayer;
        }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
        const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
        {
            return layer == kStillLayer ? "still" : "moving";
        }
#endif
    };

    class LayerVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter
    {
    public:
        explicit LayerVsBroadPhase(const StepTime &time) : time_(time)
        {
        }

        bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad) const override
        {
            return (layer == kMoving || broad == kMovingLayer) && !time_.over();
        }

    private:
        const StepTime &time_;
    };

    class LayerPairs final : public JPH::ObjectLayerPairFilter
    {
    public:
        explicit LayerPairs(const StepTime &time) : time_(time)
        {
        }

        bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override
        {
            return (first == kMoving || second == kMoving) && !time_.ask();
        }

    private:
        const StepTime &time_;
    };

    // Two bodies can have thousands of contacts of their own, a level is one body
    class ContactTime : public JPH::ContactListener
    {
    public:
        explicit ContactTime(const StepTime &time) : time_(time)
        {
        }

        JPH::ValidateResult OnContactValidate(const JPH::Body &, const JPH::Body &, JPH::RVec3Arg, const JPH::CollideShapeResult &) override
        {
            return time_.ask() ? JPH::ValidateResult::RejectAllContactsForThisBodyPair : JPH::ValidateResult::AcceptContact;
        }

    private:
        const StepTime &time_;
    };
} // namespace ansekai::plugins::physics
