#include "Combat/GHTrainingRules.h"
#include "Action/GHActions.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Planet/GHPlanetCharacter.h"
#include "Misc/CommandLine.h"
#include <gametools/combat/damage.hpp>
#include <gametools/combat/hit_window.hpp>

namespace GH::Melee
{
    using P = EGHParam;

    template<class F>
    static void VisitTraining(FGHTrainingSnapshot& Rules, F&& Field)
    {
        auto& Guard = Rules.Guard;
        auto& Swing = Rules.MultiHit;
        Field(P::CounterPower,Rules.CounterPower);
        Field(P::ArmorDefense,Rules.ArmorDefense);
        Field(P::GuardDurationMs,Guard.DurationMs);
        Field(P::ParryMs,Guard.ParryMs);
        Field(P::GuardHalfAngle,Guard.HalfAngle);
        Field(P::GuardCost,Guard.StaminaCost);
        Field(P::GuardReductionBp,Guard.ReductionBp);
        Field(P::InitialPoise,Guard.InitialPoise);
        Field(P::PoiseDamage,Guard.PoiseDamage);
        Field(P::Power,Swing.Power);
        Field(P::MultiHitDurationMs,Swing.DurationMs);
        Field(P::MultiHitEvadeMs,Swing.EvadeFromMs);
        Field(P::FirstStartMs,Swing.First.X);
        Field(P::FirstEndMs,Swing.First.Y);
        Field(P::SecondStartMs,Swing.Second.X);
        Field(P::SecondEndMs,Swing.Second.Y);
    }

    void SetBaselines(UGHDebugTuning& Store)
    {
        FGHTrainingSnapshot Rules(nullptr);
        VisitTraining(Rules,[&](P Id, double Value){ Store.SetBaseline(Id,Value); });
    }

    FString Validate(TConstArrayView<double> Values, P First, UWorld* World)
    {
        const auto V = [&](P Id){ return Values[uint16(Id)]; };
        // 新键在注册表末尾追加。按域校验整批的终值，不依赖枚举的相邻关系。
        if (!FCString::Strcmp(GH::Debug::Def(First).Domain, TEXT("Melee")))
        {
            const auto Window = [&](P Begin, P End, P Stop)
            {
                const double Offset = V(P::SwordOffsetMs);
                return V(Begin) + FMath::Min(0., Offset) > 0. && V(Begin) < V(End) &&
                    V(End) + FMath::Max(0., Offset) <= V(Stop);
            };
            if (!Window(P::TapContactBeginMs,P::TapContactEndMs,P::ComboOpenMs) ||
                !Window(P::ThirdContactBeginMs,P::ThirdContactEndMs,P::ComboOpenMs) ||
                !Window(P::LightContactBeginMs,P::LightContactEndMs,P::HeavyDurationMs) ||
                !Window(P::HeavyContactBeginMs,P::HeavyContactEndMs,P::HeavyDurationMs) ||
                !Window(P::FullContactBeginMs,P::FullContactEndMs,P::HeavyDurationMs))
                return TEXT("拳与剑接触窗须在起手后，结束不晚于普攻连段起点或蓄力收招");
            if (V(P::LightMs) >= V(P::HeavyMs) || V(P::HeavyMs) >= V(P::FullMs) || V(P::FullMs) >= V(P::TimeoutMs))
                return TEXT("轻蓄、重击、满蓄、超时须严格递增");
            if (V(P::StrikeEvadeMs) >= V(P::StrikeMs) || V(P::HeavyEvadeMs) >= V(P::HeavyDurationMs))
                return TEXT("闪避起点须早于收招");
            if (V(P::ComboOpenMs) >= V(P::StrikeMs) || V(P::ComboCloseMs) < V(P::StrikeMs))
                return TEXT("连段起点须早于收招，截止不能早于收招");
            if (V(P::DashPriority) >= V(P::EvadePriority))
                return TEXT("翻滚输入优先级须高于疾步");
        }
        if (First == P::Power || (First >= P::MultiHitDurationMs && First <= P::ArmorDefense))
        {
            FGHTrainingSnapshot Rules(nullptr);
            VisitTraining(Rules,[&](P Id, auto& Field){ Field = std::remove_reference_t<decltype(Field)>(V(Id)); });
            if (!Rules.Guard.Valid()) return TEXT("招架时间不得超过举盾时长");
            if (!Rules.MultiHit.Valid()) return TEXT("双段窗口须按序、非空、不重叠，闪避和攻击须在总时长内");
        }
        if (World && (First == P::HealthLimit || First == P::StaminaLimit))
        {
            for (TActorIterator<AGHPlanetCharacter> It(World); It; ++It)
                if (It->Health() > V(P::HealthLimit) || It->Stamina() > V(P::StaminaLimit))
                    return TEXT("上限小于现有角色的生命或体力，请先调整角色当前值");
        }
        return {};
    }
}

FGHTrainingSnapshot::FGHTrainingSnapshot(const UWorld* World)
{
    const auto& Config = *GetDefault<UGHTrainingRules>();
    Guard = Config.Guard;
    MultiHit = Config.MultiHit;
    CounterPower = Config.CounterPower;
    ArmorDefense = Config.ArmorDefense;
    if (!World || !GH::Debug::Tuned(World)) return;
    if (const auto* Store = World->GetSubsystem<UGHDebugTuning>())
        GH::Melee::VisitTraining(*this,[&](EGHParam Id, auto& Field)
        {
            if (Store->Customized(Id)) Field = std::remove_reference_t<decltype(Field)>(Store->Get(Id));
        });
}

bool UGHTrainingRules::PracticeEnabled()
{
#if WITH_DEV_AUTOMATION_TESTS
    static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("GHCombatTraining"));
    return bEnabled;
#else
    return false;
#endif
}

bool FGHGuardRules::Valid() const
{
    return DurationMs > 0 && ParryMs >= 0 && ParryMs <= DurationMs && HalfAngle >= 0. && HalfAngle <= 180. &&
        StaminaCost >= 0 && ReductionBp >= 0 && ReductionBp <= gametools::combat::full_bp &&
        InitialPoise >= 0 && PoiseDamage >= 0;
}

bool FGHGuardRules::Covers(FVector Up, FVector Forward, FVector Incoming) const
{
    if (!Up.Normalize()) return false;
    Forward = FVector::VectorPlaneProject(Forward, Up);
    Incoming = FVector::VectorPlaneProject(Incoming, Up);
    if (!Forward.Normalize() || !Incoming.Normalize()) return false;
    return Forward.Dot(Incoming) + UE_DOUBLE_SMALL_NUMBER >= FMath::Cos(FMath::DegreesToRadians(HalfAngle));
}

bool FGHMultiHitRules::Valid() const
{
    using namespace gametools::combat;
    const HitWindow Windows[]{{First.X, First.Y}, {Second.X, Second.Y}};
    HitSlice Slices[2];
    return Power > 0 && EvadeFromMs >= 0 && EvadeFromMs < DurationMs &&
        collect_hit_slices(Windows, DurationMs, 0, DurationMs, Slices).status == WindowStatus::Success;
}
