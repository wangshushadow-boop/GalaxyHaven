#include "Rewards/GHQuestRewards.h"
#include "Quest/GHQuestPlans.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerState.h"
#include "Players/GHOnlineSession.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rewards/GHRewardDraw.h"

void FGHQuestRewards::Defeated(AGHTrainingBeast& Beast, const TArray<AGHPlanetCharacter*>& Players)
{
    const auto* Game = Beast.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game || !Beast.HasAuthority() || Beast.Health() > 0) return;
    const FDefeatEvent Event{EGHMonsterSite::Camp, Beast.MonsterId(), Beast.Encounter(), Beast.Encounter()};
    // 训练兽先按生命代次、距离和实际命中筛选参战者。这里只处理所属营地的个人结算。
    for (const auto* Player : Players)
    {
        auto* Session = GH::Players::FindOnlineSession(Player, Beast.GetWorld());
        if (!Session) continue;
        const auto* Camp = Session->Journal.Camp.Get();
        if (!IsValid(Camp) || Camp->Beast != &Beast) continue;
        const int32 PlayerId = Player->GetPlayerState()->GetPlayerId();
        if (GrantDefeat(*Session, Game->Catalogs().Quests(), Event, PlayerId, {true, true}, Camp->SessionSeed))
            Session->GetOwner()->ForceNetUpdate();
    }
}

bool FGHQuestRewards::GrantDefeat(UGHPlayerSession& Session, const FGHQuestCatalog& Catalog,
    const FDefeatEvent& Event, int32 PlayerId, FDefeatEligibility Eligibility, uint64 Seed)
{
    if (!IsValid(&Session) || PlayerId < 0 || Event.Encounter <= 0 || (!Eligibility.bDrop && !Eligibility.bCredit))
        return false;
    const bool bCamp = Event.Site == EGHMonsterSite::Camp;
    if (bCamp && Event.Serial != Event.Encounter) return false;
    auto& J = Session.Journal;
    if (!J.CanAdvance() || !Session.Rewards.CanGrant(Event.Site, Event.Serial, Eligibility.bDrop, J.Loot)) return false;
    const auto* Monster = Catalog.FindMonster(Event.MonsterId);
    const auto* Table = Monster && Monster->Site == Event.Site ? Catalog.FindTable(Monster->TableId) : nullptr;
    if (!Table) return false;

    // 先在副本上推进任务，随后抽取失败时仍可按原序号重试整笔结算。
    TOptional<FGHQuestProgress> Credit;
    const auto Kind = GH::Quests::KindForSite(Event.Site);
    if (Eligibility.bCredit && J.Quest.TracksDefeat(Kind, Event.MonsterId))
    {
        Credit.Emplace(J.Quest);
        if (!GH::Quests::CreditDefeat(*Credit, Kind, Event.MonsterId)) Credit.Reset();
    }
    if (!Credit && !Eligibility.bDrop) return false;

    TOptional<FGHRewardQueue::FDrop> Drop;
    if (Eligibility.bDrop)
    {
        // 票号按玩家和来源隔离，野外使用世界击败序号，不能使用单只野兽的生命代次。
        const uint64 DrawId = GH::Rewards::MakeDrawId(bCamp ? Event.Serial : -Event.Serial, PlayerId);
        const auto Ticket = GH::Rewards::Ticket(Seed, DrawId, 1, Table->TotalWeight());
        const auto* Item = Ticket ? Table->Draw(*Ticket) : nullptr;
        if (!Item) return false;
        Drop = FGHRewardQueue::FDrop{DrawId, Table->Id, Table->Version, Item->Material, Item->Amount};
    }

    Session.Rewards.Grant(Event.Site, Event.Serial, Drop, J.Loot);
    ++J.Revision;
    if (Drop) J.LootChanged = J.Revision;
    if (Credit)
    {
        J.Quest = MoveTemp(*Credit);
        J.QuestChanged = J.Revision;
    }
    UE_LOG(LogTemp, Display, TEXT("Quest defeat player=%d encounter=%d monster=%d table=%d version=%d quest=%d progress=%d pending=%d serial=%d drop=%d credit=%d"),
        PlayerId, Event.Encounter, Event.MonsterId, Drop ? Drop->TableId : 0, Drop ? Drop->TableVersion : 0,
        J.Quest.Id, J.Quest.Progress, J.Loot.Pending, Event.Serial, int32(Drop.IsSet()), int32(Credit.IsSet()));
    return true;
}
