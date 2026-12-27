#include "Combat/GHTrainingRules.h"
#include "Action/GHActions.h"
#include "Combat/GHWeaponProfiles.h"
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

    template<class G, class S, class F>
    static void VisitTraining(G& Guard, S& Swing, F&& Field)
    {
        Field(P::GuardDurationMs,Guard.DurationMs);
        Field(P::ParryMs,Guard.ParryMs);
        Field(P::RiposteMs,Guard.RiposteMs);
        Field(P::RiposteBp,Guard.RiposteBp);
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
        // 仅接入可由 UE 配置的练习规则。反击力属于怪物业务表，禁止用类默认值覆盖。
        const auto& Config = *GetDefault<UGHTrainingRules>();
        Store.SetBaseline(P::ArmorDefense, Config.ArmorDefense);
        VisitTraining(Config.Guard, Config.MultiHit, [&](P Id, double Value){ Store.SetBaseline(Id,Value); });
    }

    FString ValidateTiming(TFunctionRef<double(P)> V)
    {
        if (!ContactWindowsValid(V))
            return TEXT("拳与剑接触窗须在起手后，结束不晚于普攻连段起点或蓄力收招");
        if (V(P::LightMs) >= V(P::HeavyMs) || V(P::HeavyMs) >= V(P::FullMs) || V(P::FullMs) >= V(P::TimeoutMs))
            return TEXT("轻蓄、重击、满蓄、超时须严格递增");
        if (V(P::ChargeStepMs) <= 0 || V(P::ChargePower) <= 0)
            return TEXT("蓄力步长与基础威力须为正数");
        if (V(P::StrikeEvadeMs) >= V(P::StrikeMs) || V(P::HeavyEvadeMs) >= V(P::HeavyDurationMs))
            return TEXT("闪避起点须早于收招");
        if (V(P::ComboOpenMs) >= V(P::StrikeMs) || V(P::ComboCloseMs) < V(P::StrikeMs))
            return TEXT("连段起点须早于收招，截止不能早于收招");
        if (V(P::DashPriority) >= V(P::EvadePriority))
            return TEXT("翻滚输入优先级须高于疾步");
        return {};
    }

    FString ValidateTraining(TFunctionRef<double(P)> V)
    {
        FGHGuardRules Guard;
        FGHMultiHitRules Swing;
        VisitTraining(Guard, Swing, [&](P Id, auto& Field){ Field = std::remove_reference_t<decltype(Field)>(V(Id)); });
        if (!Guard.Valid()) return TEXT("招架时间不得超过举盾时长");
        if (!Swing.Valid()) return TEXT("双段窗口须按序、非空、不重叠，闪避和攻击须在总时长内");
        return {};
    }

    FString Validate(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World)
    {
        const auto V = [&](P Id){ return Values[uint16(Id)]; };
        // 预设可跨域，每个域只检查一次整批终值。
        bool bMelee = false, bTraining = false;
        for (TConstSetBitIterator<> It(Seen); It; ++It)
        {
            const auto& Def = Debug::Def(P(It.GetIndex()));
            bMelee |= Def.SameDomain(Debug::Def(P::LightMs));
            bTraining |= Def.SameDomain(Debug::Def(P::MultiHitDurationMs));
        }
        if (bMelee)
        {
            if (auto Error = ValidateTiming(V); !Error.IsEmpty()) return Error;
        }
        if (bTraining)
        {
            if (auto Error = ValidateTraining(V); !Error.IsEmpty()) return Error;
        }
        if (World && (Seen[uint16(P::HealthLimit)] || Seen[uint16(P::StaminaLimit)]))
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
    CounterPower = int32(GH::Debug::Read(World, EGHParam::CounterPower));
    if (const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr)
    {
        ArmorDefense = int32(Store->Get(EGHParam::ArmorDefense));
        GH::Melee::VisitTraining(Guard, MultiHit, [&](EGHParam Id, auto& Field)
        {
            Field = std::remove_reference_t<decltype(Field)>(Store->Get(Id));
        });
        return;
    }
    const auto& Config = *GetDefault<UGHTrainingRules>();
    Guard = Config.Guard;
    MultiHit = Config.MultiHit;
    ArmorDefense = Config.ArmorDefense;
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
        RiposteMs > 0 && RiposteMs <= 60000 && RiposteBp >= 0 && RiposteBp <= gametools::combat::full_bp &&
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
