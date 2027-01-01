#include "Rewards/GHFieldHunt.h"
#include "Coop/GHCoopComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHWorldCatalogs.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Players/GHOnlineSession.h"
#include "Rewards/GHQuestRewards.h"

void FGHFieldHunt::Start(const TOptional<FGHFieldHuntRules>& SceneRules)
{
    Rules = SceneRules;
    // 种群和击败序号属于同一专服会话，空服重新开场沿用同一掉落种子。
    if (LootSeed) return;
    const FGuid Seed = FGuid::NewGuid();
    LootSeed = (uint64(Seed.A) << 32) | Seed.B;
}

void FGHFieldHunt::Record(FEncounter& Encounter, const AGHWildBeast& Beast, const FGHActorAuthority& Player) const
{
    if (!Rules || !Encounter.Generation || Encounter.Generation != Beast.Encounter()) return;
    if (!GH::Players::FindDefeatRecipient(Player, Beast.GetWorld())) return;
    const auto& Quests = Player.Session->State().Quest;
    const int32 Count = Quests.Entries.Num();
    const int32 Accepted = Quests.MatchingDefeat(EGHQuestKind::FieldHunt, Beast.MonsterId(), Count) ? Count : 0;
    const int64 Rescue = GH::Coop::ActiveEvent(Player);
    if (!Rescue && !Accepted) return;

    const FContribution Hit{Player, Accepted, Beast.GetWorld()->GetTimeSeconds(), Rescue};
    auto* Current = Encounter.Contributions.FindByPredicate([&](const FContribution& Previous)
    {
        return Previous.Source == Player;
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
        const auto* Pawn = GH::Players::FindDefeatRecipient(Hit.Source, Beast->GetWorld());
        if (!Pawn || (!Hit.Rescue && !Hit.Source.Session->State().Quest.MatchingDefeat(
            EGHQuestKind::FieldHunt, Beast->MonsterId(), Hit.Accepted))) return true;
        // 只在击败时检查距离。有效期内短暂离开后返回仍算贡献。
        return !Rules->HasCredit(Hit.Source.Actor.Life, Pawn->Actions().Life(), Hit.LastHitTime, CreditTime,
            DefeatPoint ? FVector::DistSquared(Pawn->GetActorLocation(), *DefeatPoint) : 0.);
    }, EAllowShrinking::No);
}

void FGHFieldHunt::Defeated(FEncounter& Encounter, const AGHWildBeast& Beast, const FGHActorAuthority& Killer,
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
        if (Hit.Rescue) Rescuers.Add({Hit.Source, Hit.Rescue});
    if (!Rescuers.IsEmpty()) GH::Coop::CreditDefeat(*Beast.GetWorld(), Rescuers);
    if (DefeatSerial == MAX_int32) return;
    const FDefeatEvent Event{EGHMonsterSite::Field, Beast.MonsterId(), Beast.Encounter(), ++DefeatSerial};

    // 掉落与助攻共用命中时的归属。先合并击杀者自己的任务进度，救援写入后逐人复核。
    const auto Grant = [&](const FGHActorAuthority& Source, FDefeatEligibility Eligibility)
    {
        const auto* Player = GH::Players::FindDefeatRecipient(Source, Beast.GetWorld());
        if (!Player) return;
        FGHQuestRewards::GrantDefeat(*Source.Session.Get(), Catalogs.Monsters(), Catalogs.Loot(),
            Event, Player->GetPlayerState()->GetPlayerId(), Eligibility, LootSeed);
    };
    const auto* KillerHit = Hits.FindByPredicate([&](const FContribution& Hit){ return Hit.Source == Killer; });
    Grant(Killer, {true, KillerHit ? KillerHit->Accepted : 0});
    for (const auto& Hit : Hits)
        if (Hit.Accepted && &Hit != KillerHit) Grant(Hit.Source, {false, Hit.Accepted});
}
