#pragma once

#include "ansekai/plugins/step_time.hpp"

// Jolt.h comes first, every other header of Jolt needs it
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

// What the worlds of the code and the world of a room both give Jolt: two layers beside the end of a step that takes too long
namespace ansekai::plugins::physics
{
    inline constexpr JPH::ObjectLayer kStill = 0;
    inline constexpr JPH::ObjectLayer kMoving = 1;
    inline constexpr JPH::BroadPhaseLayer kStillLayer(0);
    inline constexpr JPH::BroadPhaseLayer kMovingLayer(1);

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
