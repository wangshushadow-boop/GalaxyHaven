#pragma once

#include "Combat/GHImpactEvent.h"
#include <gametools/combat/contact.hpp>

namespace GH::Combat
{
    // 人形与兽类共用接触结算和实伤反馈。目标只提交自己持有的属性和受击反应。
    [[nodiscard]] inline gametools::combat::ContactResult ResolveHit(FGHImpactEvent& Event, int32 Health,
        gametools::combat::DamagePart Damage, gametools::combat::Defense Defense = {}, gametools::combat::Impact Impact = {})
    {
        using namespace gametools::combat;
        const DamagePart Parts[]{Damage};
        const auto Result = resolve_contact({Parts}, {Health}, Defense, Impact);
        const auto& Hit = Result.hit;
        if (Hit.status == HitStatus::Success)
        {
            Event.Applied = Hit.applied;
            Event.Absorbed = Hit.absorbed;
            Event.bDowned = Hit.downed_now;
        }
        return Result;
    }
}
