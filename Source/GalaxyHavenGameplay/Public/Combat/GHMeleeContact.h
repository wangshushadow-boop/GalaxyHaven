#pragma once

#include "CoreMinimal.h"
#include "Combat/GHImpactEvent.h"
#include "Debug/GHParamId.h"

class AGHPlanetCharacter;
struct FGHTargetScope;
namespace GH::Pack { enum class EEntry : uint8; }

namespace GH::Melee
{
    // 普攻和末击共用轻击时限，蓄力各档依次对应 Light、Heavy、Full。
    struct FWindowKeys { const TCHAR* Name; EGHParam Begin, End, Stop; };
    inline constexpr FWindowKeys WindowKeys[] = {
        {TEXT("普攻"), EGHParam::TapContactBeginMs, EGHParam::TapContactEndMs, EGHParam::ComboOpenMs},
        {TEXT("末击"), EGHParam::ThirdContactBeginMs, EGHParam::ThirdContactEndMs, EGHParam::ComboOpenMs},
        {TEXT("轻蓄"), EGHParam::LightContactBeginMs, EGHParam::LightContactEndMs, EGHParam::HeavyDurationMs},
        {TEXT("重击"), EGHParam::HeavyContactBeginMs, EGHParam::HeavyContactEndMs, EGHParam::HeavyDurationMs},
        {TEXT("满蓄"), EGHParam::FullContactBeginMs, EGHParam::FullContactEndMs, EGHParam::HeavyDurationMs}
    };
}

// 新按压、预输入和已起招的攻击各自持有武器与判定范围的快照。
struct FGHMeleeShape
{
    double ReachCm = 0., HalfAngleDeg = 0., OriginHeightCm = 0., HeightToleranceCm = 0.;
    double TrainingRadiusCm = 0., WildRadiusCm = 0.;
    int32 Revision = 0;
    uint8 WeaponEntry = 0;
    bool bSword = false;
    bool Matches(const AGHPlanetCharacter& Pawn) const;
};

struct FGHMeleeRules
{
    FGHMeleeShape Shape;
    int32 DrainBp = 0;
    FIntPoint Windows[UE_ARRAY_COUNT(GH::Melee::WindowKeys)];
    FGHMeleeControl Weak, Mid, Strong;

    bool Read(const UWorld* World, GH::Pack::EEntry Entry);
    FIntPoint Window(uint8 Tier, uint8 Combo) const;
    FGHMeleeControl Control(uint8 Tier, uint8 Combo) const;
};

struct FGHMeleeContact
{
    EGHMissReason Reason = EGHMissReason::Invalid;
    FVector Point = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    FVector Sector = FVector::ZeroVector;
    float DistanceCm = 0.f, HeightCm = 0.f, AngleDeg = 0.f;
};

namespace GH::Melee
{
    // 剑击仍以原片对齐的接触起点为准，按每段剑路分别调整扫过的时间和范围。
    struct FSwordCut
    {
        int32 FollowMs;
        double ExtraReachCm, ExtraAngleDeg;
    };
    FSwordCut SwordCut(bool Heavy, uint8 Combo);
    // 起手、候招和接触时复核同一份近战条件，动作窗口仍由动作槽裁决。
    GALAXYHAVENGAMEPLAY_API bool CanEngage(const AGHPlanetCharacter& Pawn);
    // 空手按下时选定目标，剑击只在完全挥空时用它定位未命中原因。
    GALAXYHAVENGAMEPLAY_API AActor* SelectTarget(const AGHPlanetCharacter& Pawn, const FGHTargetScope* Scope = nullptr);
    GALAXYHAVENGAMEPLAY_API void FaceTarget(AGHPlanetCharacter& Pawn, const AActor& Target);
    FVector Facing(const AGHPlanetCharacter& Pawn, const FVector& Up);
    FGHMeleeContact Probe(const FGHMeleeShape& Shape, const FVector& Center, const FVector& Up,
        const FVector& Forward, const FVector& Target, double Radius);
}
