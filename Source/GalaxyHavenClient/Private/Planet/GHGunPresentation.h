#pragma once

#include "Inventory/GHItemCatalog.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    struct FGunRecoil
    {
        float PitchDeg = 0.f;
        float CameraDeg = 0.f;
        float Spread = 0.f;
    };

    // 同一枪型共用模型、烘焙握点、动作和后坐，物品编号只决定玩法数据。
    struct FGunPresentation
    {
        EGHFirearmStyle Style;
        FString Mesh;
        FName Ready, Aim, Fire, Reload;
        FTransform Grip;
        FGunRecoil Peak;

        FGunPresentation(EGHFirearmStyle InStyle, const TCHAR* Name, const FTransform& Hand,
            FGunRecoil InPeak, double Scale, FVector Pivot = FVector::ZeroVector)
            : Style(InStyle), Mesh(FString::Printf(TEXT("/Game/TechPreview/%s/%s/StaticMeshes/%s"),Name,Name,Name)),
              Ready(*(FString(Name)+TEXT("Ready"))), Aim(*(FString(Name)+TEXT("Aim"))),
              Fire(*(FString(Name)+TEXT("Fire"))), Reload(*(FString(Name)+TEXT("Reload"))), Peak(InPeak)
        {
            // 长管手枪的原点位于枪管，需要单独移到握把。
            const FQuat Align = FRotator(0,90,0).Quaternion();
            Grip = FTransform(Align,Align.RotateVector(-Pivot*Scale),FVector(Scale))*Hand;
        }

        FGunRecoil Recoil(float Phase) const
        {
            const float Kick = FMath::SmoothStep(0.f,.08f,Phase) * (1.f-FMath::SmoothStep(.08f,.56f,Phase));
            const float Bloom = FMath::SmoothStep(0.f,.06f,Phase) * (1.f-FMath::SmoothStep(.06f,.78f,Phase));
            return {Peak.PitchDeg*Kick, Peak.CameraDeg*Kick, Peak.Spread*Bloom};
        }
    };

    inline const FGunPresentation* FindGun(const Pack::FItemDefinition* Item)
    {
        if (!Item || Item->GunStyle == EGHFirearmStyle::None) return nullptr;
        static const FTransform Rifle(FQuat(-.103714,-.081582,.991231,-.006964).GetNormalized(),FVector(-6.48825,3.43613,-.81352));
        static const FTransform Pistol(FQuat(-.022873,-.024093,.995902,.084119).GetNormalized(),FVector(-7.15028,2.94203,.26185));
        static const FGunPresentation Guns[] = {
            {EGHFirearmStyle::Rifle,TEXT("Rifle"),Rifle,{3.5f,1.05f,5.f},.101},
            {EGHFirearmStyle::Pistol,TEXT("Pistol"),Pistol,{5.f,1.4f,7.f},.103},
            {EGHFirearmStyle::LongPistol,TEXT("LongPistol"),Pistol,{7.f,2.1f,10.f},.096,FVector(0,148,1)}
        };
        static_assert(UE_ARRAY_COUNT(Guns) + 1 == int32(EGHFirearmStyle::Count));
        for (const auto& Gun : Guns)
            if (Gun.Style == Item->GunStyle) return &Gun;
        return nullptr;
    }

    inline const FGunPresentation* HeldGun(const AGHPlanetCharacter& Pawn)
    {
        return FindGun(Pack::FindItem(Pack::EEntry(Pawn.Hands().HeldEntry())));
    }

    inline FGunRecoil GunRecoil(const AGHPlanetCharacter& Pawn)
    {
        float Phase;
        FVector Target;
        const auto* GunState = Pawn.Ranged();
        if (!GunState || Pawn.HeldItem()!=EGHHeldItem::Firearm || GunState->Reloading() || !GunState->GetUse(Phase,Target)) return {};
        const auto* Gun = HeldGun(Pawn);
        return Gun ? Gun->Recoil(Phase) : FGunRecoil{};
    }
}
