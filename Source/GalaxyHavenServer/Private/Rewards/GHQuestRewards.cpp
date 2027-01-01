#include "Rewards/GHQuestRewards.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerState.h"
#include "Players/GHOnlineSession.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rewards/GHRewardDraw.h"

namespace
{
    TOptional<FGHRewardDrop> DrawDefeat(const FGHRewardQueue::FDefeat& Event, const FGHLootCatalog& Loot)
    {
        const auto* Table = Loot.Find(Event.TableId);
        if (!Table) return {};
        // 同一来源共享击败序号。野外不同个体可能同时处于第一代，不能用代次生成票号。
        const int32 Serial = Event.Site == EGHMonsterSite::Camp ? Event.Serial : -Event.Serial;
        const uint64 DrawId = GH::Rewards::MakeDrawId(Serial, Event.PlayerId);
        const auto Ticket = GH::Rewards::Ticket(Event.Seed, DrawId, 1, Table->TotalWeight());
        const auto* Item = Ticket ? Table->Draw(*Ticket) : nullptr;
        if (!Item) return {};
        return FGHRewardDrop{DrawId, Table->Id, Table->Version, Item->Material, Item->Amount};
    }
}

AGHPlanetCharacter* FGHQuestRewards::FindRecipient(const FGHActorAuthority& Source, const UWorld* World)
{
    auto* Player = Source.Player();
    return Player && Player->Health() > 0 && GH::Players::FindOnlineSession(Player, World) == Source.Session.Get() ?
        Player : nullptr;
}

void FGHQuestRewards::Defeated(AGHTrainingBeast& Beast, const TArray<FGHActorAuthority>& Players)
{
    const auto* Game = Beast.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game || !Beast.HasAuthority() || Beast.Health() > 0) return;
    const FDefeatEvent Event{EGHMonsterSite::Camp, Beast.MonsterId(), Beast.Encounter(), Beast.Encounter()};
    // 状态树或前一监听器可能换控。只给仍持有命中资格的原角色结算。
    for (const auto& Participant : Players)
    {
        const auto* Player = FindRecipient(Participant, Beast.GetWorld());
        if (!Player) continue;
        auto* Session = Participant.Session.Get();
        const auto* Camp = Session->State().Camp.Get();
        if (!IsValid(Camp) || Camp->Beast != &Beast) continue;
        GrantDefeat(*Session, Game->Catalogs().Monsters(), Game->Catalogs().Loot(), Event,
            Player->GetPlayerState()->GetPlayerId(), {true, INDEX_NONE}, Camp->SessionSeed);
    }
}

bool FGHQuestRewards::GrantDefeat(UGHPlayerSession& Session, const FGHMonsterCatalog& Monsters, const FGHLootCatalog& Loot,
    const FDefeatEvent& Event, int32 PlayerId, FDefeatEligibility Eligibility, uint64 Seed)
{
    if (!IsValid(&Session) || PlayerId < 0 || Event.Serial <= 0 || Event.Encounter <= 0) return false;
    const auto* Monster = Monsters.Find(Event.MonsterId);
    if (!Monster || Monster->Site != Event.Site) return false;
    const auto& Quest = Session.State().Quest;
    const int32 Accepted = Eligibility.Accepted == INDEX_NONE ? Quest.Entries.Num() : Eligibility.Accepted;
    const bool bCredit = Quest.MatchingDefeat(GH::Quests::KindForSite(Event.Site), Event.MonsterId, Accepted) != 0;
    if (!bCredit && !Eligibility.bDrop) return false;
    FGHRewardQueue::FDefeat Award{Event.Site, Event.MonsterId, Event.Encounter, Event.Serial, PlayerId,
        bCredit ? Accepted : 0, Eligibility.bDrop ? Monster->TableId : 0, Seed, {}};
    if (!Session.RewardQueue().CanQueue(Award)) return false;
    // 同来源前一笔失败时仍按本次击败的权重抽取，随后按原顺序补交，不另发序号。
    if (Award.TableId) Award.Drawn = DrawDefeat(Award, Loot);
    if (!Session.DeferReward(Award)) return false;
    if ((!Award.TableId || Award.Drawn) && Settle(Session, Loot, Event.Site)) return true;
    Session.ScheduleRewardRetry();
    return false;
}

bool FGHQuestRewards::Settle(UGHPlayerSession& Session, const FGHLootCatalog& Loot, EGHMonsterSite Site)
{
    const auto& Queue = Session.RewardQueue();
    while (const auto* Event = Queue.Next(Site))
    {
        auto Drop = Event->Drawn;
        if (Event->TableId && !Drop)
        {
            Drop = DrawDefeat(*Event, Loot);
            if (!Drop) return false;
        }
        if (!Session.CommitReward(*Event, Drop)) return false;
        if (auto* Owner = Session.GetOwner()) Owner->ForceNetUpdate();
    }
    return true;
}

void FGHQuestRewards::Retry(UGHPlayerSession& Session)
{
    if (!Session.IsBound() || !Session.RewardQueue().HasDeferred()) return;
    const auto* World = Session.GetWorld();
    const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (Game)
    {
        Settle(Session, Game->Catalogs().Loot(), EGHMonsterSite::Camp);
        Settle(Session, Game->Catalogs().Loot(), EGHMonsterSite::Field);
    }
    Session.ScheduleRewardRetry();
}
