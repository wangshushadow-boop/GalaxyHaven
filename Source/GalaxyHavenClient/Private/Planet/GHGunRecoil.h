#pragma once

#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    struct FGunRecoil
    {
        float PitchDeg = 0.f;
        float CameraDeg = 0.f;
        float Spread = 0.f;
    };

    // 和本次开火动画共用时间轴。先快速后坐再缓慢回正，换枪、装填或动作中断时立即结束。
    inline FGunRecoil GunRecoil(Pack::EEntry Entry, float Phase)
    {
        const float Kick = FMath::SmoothStep(0.f,.08f,Phase) * (1.f-FMath::SmoothStep(.08f,.56f,Phase));
        const float Bloom = FMath::SmoothStep(0.f,.06f,Phase) * (1.f-FMath::SmoothStep(.06f,.78f,Phase));
        switch (Entry)
        {
        case Pack::EEntry::Rifle:      return {3.5f*Kick, 1.05f*Kick, 5.f*Bloom};
        case Pack::EEntry::Pistol:     return {5.f*Kick,   1.4f*Kick, 7.f*Bloom};
        case Pack::EEntry::LongPistol: return {7.f*Kick,   2.1f*Kick, 10.f*Bloom};
        default: return {};
        }
    }

    inline FGunRecoil GunRecoil(const AGHPlanetCharacter& Pawn)
    {
        float Phase;
        FVector Target;
        if (Pawn.HeldItem()!=EGHHeldItem::Firearm || Pawn.Ranged().Reloading() || !Pawn.Ranged().GetUse(Phase,Target)) return {};
        return GunRecoil(Pack::EEntry(Pawn.Hands().HeldEntry()),Phase);
    }
}
