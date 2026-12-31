#include "Rewards/GHFieldHunt.h"
#include "Coop/GHCoopComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHWorldCatalogs.h"
#include "Players/GHOnlineSession.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Rewards/GHQuestRewards.h"

namespace
{
    UGHPlayerSession* FieldSession(AGHPlanetCharacter* Pawn, const UWorld* World)
    {
        if (!IsValid(Pawn) || Pawn->Health() <= 0) return nullptr;
        return GH::Players::FindOnlineSession(Pawn, World);
    }

}

void FGHFieldHunt::Start(const TOptional<FGHFieldHuntRules>& SceneRules)
{
    Rules = SceneRules;
    // 种群和击败序号属于同一专服会话，空服重新开场沿用同一掉落种子。
    if (LootSeed) return;
    const FGuid Seed = FGuid::NewGuid();
    LootSeed = (uint64(Seed.A) << 32) | Seed.B;
}

void FGHFieldHunt::Record(FEncounter& Encounter, const AGHWildBeast& Beast, AGHPlanetCharacter& Player) const
{
    if (!Rules || !Encounter.Generation || Encounter.Generation != Beast.Encounter()) return;
    auto* Session = FieldSession(&Player, Beast.GetWorld());
    if (!Session) return;
    const auto& Quests = Session->State().Quest;
    const int32 Count = Quests.Entries.Num();
    const int32 Accepted = Quests.MatchingDefeat(EGHQuestKind::FieldHunt, Beast.MonsterId(), Count) ? Count : 0;
    const int64 Rescue = GH::Coop::ActiveEvent(Player);
    if (!Rescue && !Accepted) return;

    const int32 Life = Player.Actions().Life();
    const FContribution Hit{&Player, Life, Accepted, Beast.GetWorld()->GetTimeSeconds(), Session, Rescue};
    auto* Current = Encounter.Contributions.FindByPredicate([&](const FContribution& Previous)
    {
        return Previous.Pawn.Get() == &Player && Previous.Life == Life;
    });
    if (Current) *Current = Hit;
    else Encounter.Contributions.Add(Hit);
}

void FGHFieldHunt::Prune(FEncounter& Encounter, const AGHWildBeast* Beast, double Now,
    TOptional<FVector> DefeatPoint) const
{
    if (Encounter.Contributions.IsEmpty()) return;
    if (!Rules || !Beast || Encounter.Generation != Beast->Encounter())
    {
        Encounter.Contributions.Reset();
        return;
    }
    // 日常清理不能越过待补算的致命毒跳。击败时直接按本击的原定时刻复核。
    const double CreditTime = DefeatPoint ? Now : FMath::Min(Now, Beast->NextPoisonTime().Get(Now));
    Encounter.Contributions.RemoveAllSwap([&](const FContribution& Hit)
    {
        auto* Pawn = Hit.Pawn.Get();
        auto* Session = Hit.Session.Get();
        if (!Session || FieldSession(Pawn, Beast->GetWorld()) != Session ||
            (!Hit.Rescue && !Session->State().Quest.MatchingDefeat(EGHQuestKind::FieldHunt, Beast->MonsterId(), Hit.Accepted))) return true;
        // 只在击败时检查距离。有效期内短暂离开后返回仍算贡献。
        return !Rules->HasCredit(Hit.Life, Pawn->Actions().Life(), Hit.LastHitTime, CreditTime,
            DefeatPoint ? FVector::DistSquared(Pawn->GetActorLocation(), *DefeatPoint) : 0.);
    }, EAllowShrinking::No);
}

void FGHFieldHunt::Defeated(FEncounter& Encounter, const AGHWildBeast& Beast, AGHPlanetCharacter& Killer,
    double DefeatTime, const UGHWorldCatalogs& Catalogs)
{
    if (!Encounter.Generation || Encounter.Generation != Beast.Encounter() || Beast.Health() != 0 ||
        Beast.Phase() != EGHWildPhase::Down) return;

    // 在任何奖励写入之前封存本次生命。重复通知不能再分配世界序号。
    Prune(Encounter, &Beast, DefeatTime, Beast.GetActorLocation());
    auto Hits = MoveTemp(Encounter.Contributions);
    Encounter.Generation = 0;
    TArray<GH::Coop::FRescueHit, TInlineAllocator<2>> Rescuers;
    for (const auto& Hit : Hits)
        if (Hit.Rescue) Rescuers.Add({Hit.Pawn.Get(), Hit.Rescue});
    if (!Rescuers.IsEmpty()) GH::Coop::CreditDefeat(*Beast.GetWorld(), Rescuers);
    if (DefeatSerial == MAX_int32) return;
    const FDefeatEvent Event{EGHMonsterSite::Field, Beast.MonsterId(), Beast.Encounter(), ++DefeatSerial};

    struct FBeneficiary
    {
        UGHPlayerSession* Session;
        int32 PlayerId;
        FDefeatEligibility Eligibility;
    };
    TArray<FBeneficiary, TInlineAllocator<2>> Recipients;
    if (auto* Session = FieldSession(&Killer, Beast.GetWorld()))
        Recipients.Add({Session, Killer.GetPlayerState()->GetPlayerId(), {true, 0}});
    for (const auto& Hit : Hits)
    {
        if (!Hit.Accepted) continue;
        const auto* Pawn = Hit.Pawn.Get();
        auto* Match = Recipients.FindByPredicate([&](const FBeneficiary& Entry)
        {
            return Entry.Session == Hit.Session.Get();
        });
        if (Match) Match->Eligibility.Accepted = Hit.Accepted;
        else Recipients.Add({Hit.Session.Get(), Pawn->GetPlayerState()->GetPlayerId(), {false, Hit.Accepted}});
    }
    for (const auto& Entry : Recipients)
    {
        FGHQuestRewards::GrantDefeat(*Entry.Session, Catalogs.Monsters(), Catalogs.Loot(),
            Event, Entry.PlayerId, Entry.Eligibility, LootSeed);
    }
}
