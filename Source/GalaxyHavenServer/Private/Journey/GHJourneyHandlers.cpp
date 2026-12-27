#include "Journey/GHJourneyHandlers.h"
#include "Combat/GHTrainingBeast.h"
#include "EngineUtils.h"
#include "Planet/GHPlanetCharacter.h"
#include "Journey/GHQuestCatalog.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    ERoute Route(EGHAction Action)
    {
        switch (Action)
        {
        case A::Open: case A::Hunt: return ERoute::Camp;
        case A::Charge: case A::ReleaseCharge: case A::CancelCharge: return ERoute::Melee;
        case A::Guard: case A::MultiHit: return ERoute::Training;
        case A::Dash: case A::Mount: case A::Dismount: return ERoute::Movement;
        case A::Harvest: case A::Mine: return ERoute::Resource;
        case A::StockCraft: return ERoute::StockCraft;
        case A::StartRecipe: case A::Collect: case A::BuildMill: return ERoute::Production;
        case A::CraftRecipe: case A::Wear: case A::Remove: return ERoute::Equipment;
        case A::Accept: case A::TurnIn: case A::Loot: return ERoute::Progress;
        case A::Learn: return ERoute::Learning;
        case A::Trade: return ERoute::Trade;
        default: return ERoute::Invalid;
        }
    }

    bool IsTransaction(ERoute Kind)
    {
        switch (Kind)
        {
        case ERoute::StockCraft: case ERoute::Resource: case ERoute::Production: case ERoute::Equipment:
        case ERoute::Progress: case ERoute::Learning: case ERoute::Trade: return true;
        default: return false;
        }
    }

    static AGHFieldStation* OpenCamp(AGHPlanetCharacter& Player)
    {
        UWorld* World = Player.GetWorld();
        for (auto* Station : TActorRange<AGHFieldStation>(World))
            if (!Station->FloorId) return Station;

        const FVector Up = Player.GetActorUpVector();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(CampGround), true, &Player);
        for (int32 I = 0; I < 8; ++I)
        {
            const FVector P = Player.GetActorLocation() + Player.GetActorRightVector().RotateAngleAxis(45 * I, Up) * 200;
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit, P + Up * 150, P - Up * 400, ECC_Visibility, Query) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Hit.ImpactNormal) < .8) continue;
            auto* Camp = World->SpawnActor<AGHFieldStation>(Hit.ImpactPoint, Player.GetActorRotation());
            if (!Camp) return nullptr;
            const FGuid Seed = FGuid::NewGuid();
            Camp->SessionSeed = (uint64(Seed.A) << 32) | Seed.B;
            return Camp;
        }
        return nullptr;
    }

    R CampAction(const FContext& C, AGHFieldStation*& Opened)
    {
        auto* Camp = C.Journal.Camp.Get();
        if (C.Intent.Action == A::Open)
        {
            if (IsValid(Camp)) return R::Success;
            if (!C.Journal.CanAdvance(A::Open)) return R::Stale;
            Opened = OpenCamp(C.Player);
            return Opened ? R::Success : R::NoFloor;
        }
        if (C.Player.Ranged().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        if (!C.Player.Actions().Allows(EGHMotion::Interact)) return R::Blocked;
        if (!Camp->InReach(C.Player)) return R::TooFar;
        if (C.Intent.Journal < C.Journal.QuestChanged || C.Intent.Journal > C.Journal.Revision) return R::Stale;
        if (!C.Journal.Quest.CanSummon()) return R::Blocked;
        // 空营地只接受遭遇号为 0 的召唤，旧的换种请求不能触发重召。
        const bool bHasBeast = IsValid(Camp->Beast);
        if (C.Intent.Motion.Encounter != (bHasBeast ? Camp->Beast->Encounter() : 0)) return R::Stale;
        const bool bHunting = C.Journal.Quest.Stage == EGHQuest::Active;
        const int32 MonsterId = bHunting ? C.Journal.Quest.MonsterId : GH::Quests::DefaultMonster;
        if (bHasBeast)
        {
            if (!bHunting || Camp->Beast->MonsterId() == MonsterId) return R::Already;
            return Camp->Beast->ChangeMonster(MonsterId) ? R::Success : R::Busy;
        }
        return Camp->SummonBeast(C.Player, MonsterId);
    }

    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action)
    {
        // 仅首次提交播放手势。重放由请求层直接返回，不进入提交路径。
        auto& Hands = Player.Hands();
        switch (Action)
        {
        case A::Harvest:
        case A::Mine:
        {
            const bool bWood = Action == A::Harvest;
            const FVector Point = Camp.GetActorTransform().TransformPosition(FVector(bWood ? -31. : 33., 0., 76.));
            Hands.ShowGesture(bWood ? EGHWorkGesture::Harvest : EGHWorkGesture::Mine, Point);
            break;
        }
        case A::StartRecipe:
        case A::CraftRecipe:
        case A::StockCraft:
            Hands.ShowGesture(EGHWorkGesture::Operate);
            break;
        case A::BuildMill:
            Hands.ShowGesture(EGHWorkGesture::Place);
            break;
        case A::Collect:
            Hands.ShowGesture(EGHWorkGesture::Pickup);
            break;
        default: break;
        }
    }
}
