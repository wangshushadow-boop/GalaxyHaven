#include "Journey/GHJourneyService.h"
#include "Journey/GHJourneyPlans.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rewards/GHRewardDraw.h"

void FGHJourneyService::Defeated(AGHTrainingBeast& Beast, const TArray<AGHPlanetCharacter*>& Players)
{
    const auto* Game = Beast.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game || !Beast.HasAuthority() || Beast.Health() > 0) return;
    // 训练兽先按生命代次、距离和实际命中筛选参战者。这里只处理所属营地的个人结算。
    for (const auto* Player : Players)
    {
        auto* PC = IsValid(Player) ? Player->GetController() : nullptr;
        auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
        if (!Session) continue;
        const auto* Camp = Session->Journal.Camp.Get();
        const auto* Identity = Player->GetPlayerState();
        if (!IsValid(Camp) || Camp->Beast != &Beast || !Identity) continue;
        if (GrantDefeat(*Session, Game->GetQuestCatalog(), Beast.MonsterId(),
            Beast.Encounter(), Identity->GetPlayerId(), Camp->SessionSeed))
            PC->ForceNetUpdate();
    }
}

bool FGHJourneyService::GrantDefeat(UGHJourney& Session, const FGHQuestCatalog& Catalog,
    int32 MonsterId, int32 Encounter, int32 PlayerId, uint64 Seed, bool bWild)
{
    auto& J = Session.Journal;
    auto& Last = bWild ? Session.LastWildDefeat : Session.LastDefeat;
    if (PlayerId < 0 || Encounter <= Last || J.Revision == MAX_int32 || J.PendingLoot == MAX_int32 ||
        Session.Drops.Num() != J.PendingLoot) return false;
    const auto* Monster = Catalog.FindMonster(MonsterId);
    const auto* Table = Monster && Monster->bWild == bWild ? Catalog.FindTable(Monster->TableId) : nullptr;
    if (!Table) return false;

    // 每个遭遇按玩家独立抽取一次。抽样和进度一起提交，领取顺序和后续调参不会改变结果。
    // 训练兽使用正遭遇号，野兽使用负号区间，避免两条来源的首战互相覆盖。
    const uint64 DrawId = GH::Rewards::MakeDrawId(bWild ? -Encounter : Encounter, PlayerId);
    const auto Ticket = GH::Rewards::Ticket(Seed, DrawId, 1, Table->TotalWeight());
    const auto* Item = Ticket ? Table->Draw(*Ticket) : nullptr;
    if (!Item) return false;
    Last = Encounter;
    Session.Drops.Add(UGHJourney::FDrop{DrawId, Table->Id, Table->Version, Item->Material, Item->Amount});
    Session.RefreshLoot(J);
    J.LootChanged = ++J.Revision;
    if (!bWild && GH::Journey::CreditDefeat(J, MonsterId)) J.QuestChanged = J.Revision;
    UE_LOG(LogTemp, Display, TEXT("Quest defeat player=%d encounter=%d monster=%d table=%d version=%d quest=%d progress=%d pending=%d"),
        PlayerId, Encounter, MonsterId, Table->Id, Table->Version, J.QuestId, J.QuestProgress, J.PendingLoot);
    return true;
}
