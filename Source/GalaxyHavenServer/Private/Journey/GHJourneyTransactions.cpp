#include "Journey/GHJourneyHandlers.h"
#include "Journey/GHJourneyPlans.h"
#include "Inventory/GHStock.h"
#include "Debug/GHDebug.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    using namespace GH::Inventory;
    using A = EGHAction;
    using R = EGHResult;

    // 先限定候选的距离，再检查整个工作台足迹。偶数根并排时允许落在两件的接缝上。
    static const GH::Building::FPiece* AvailableFloor(AGHPlanetCharacter& Player, const AGHGalaxyGameState& State, FChange& Change)
    {
        const GH::Building::FPiece* Nearest = nullptr;
        double Distance = FMath::Square(GH::Debug::Read(Player.GetWorld(),EGHParam::MillReach));
        const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
        const auto* World = Player.GetWorld();
        FCollisionObjectQueryParams Objects;
        Objects.AddObjectTypesToQuery(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        for (const auto& Piece : State.GetHomePieces())
        {
            const auto Surface = AGHFieldStation::MillPose(Piece);
            if (!Surface) continue;
            for (double Shift : {0.,-10.,10.})
            {
                auto Pose = *Surface;
                Pose.AddToTranslation(Pose.GetUnitAxis(EAxis::Y)*Shift);
                const FVector P = Pose.GetLocation();
                const double D = FVector::DistSquared(Player.GetActorLocation(),P);
                if (D > Distance) continue;
                const FVector Center = P + Pose.GetUnitAxis(EAxis::Z)*AGHFieldStation::WorkHeight;
                if (World->OverlapAnyTestByObjectType(Center,Pose.GetRotation(),Objects,
                    FCollisionShape::MakeBox(AGHFieldStation::WorkExtent())) ||
                    World->LineTraceTestByChannel(Eye,Center,ECC_Visibility,
                        FCollisionQueryParams(SCENE_QUERY_STAT(ReachMill),true,&Player))) continue;
                TArray<int32> Supports;
                if (!AGHFieldStation::MillSupport(Pose,State.GetHomePieces(),Supports) || !Supports.Contains(Piece.Id))
                    continue;
                Nearest = &Piece;
                Distance = D;
                Change.MillTransform = Pose;
                Change.MillSupports = MoveTemp(Supports);
            }
        }
        return Nearest;
    }

    static R PlanResource(const FContext& C, FChange& Change)
    {
        const auto& Camp = *C.Journal.Camp;
        if (C.Intent.Resource != Camp.Revision || Camp.Revision == MAX_int32) return R::Stale;
        const bool bWood = C.Intent.Action == A::Harvest;
        return Harvest(bWood, bWood ? Camp.Wood : Camp.Metal, Change.Bag.GetValue(), Change.Remaining, C.Player.GetWorld());
    }

    static R PlanProduction(const FContext& C, FChange& Change)
    {
        const auto& J = C.Journal;
        const auto& Intent = C.Intent;
        auto& Bag = Change.Bag.GetValue();
        auto& Next = Change.Next;
        const auto* World = C.Player.GetWorld();
        const bool bWorking = J.Order == EGHOrder::Running || J.Order == EGHOrder::Ready || J.Order == EGHOrder::Refund;
        if (Intent.Action == A::BuildMill)
        {
            if (J.Mill) return R::Already;
            if (bWorking) return R::Busy;
            if (Intent.Building != C.State.GetBuildRevision()) return R::Stale;
            Change.Floor = AvailableFloor(C.Player, C.State, Change);
            if (!Change.Floor) return R::NoFloor;
            int32 Products = 0, DurationMs = 0;
            return Recipe(Intent.DefinitionId, Bag, Products, DurationMs, World);
        }

        const bool bCollect = Intent.Action == A::Collect;
        Change.bAtMill = bCollect ? C.bAtMill : IsValid(J.Mill);
        const auto* Station = Change.bAtMill ? J.Mill.Get() : J.Camp.Get();
        if (!IsValid(Station) || !Station->InReach(C.Player)) return R::TooFar;
        if (Change.bAtMill && !Station->HasSupport()) return R::Stale;
        if (Intent.OrderId != J.OrderId || Intent.OrderStage != J.Order) return R::Stale;

        if (bCollect)
        {
            const auto Status = CollectOrder(J, Bag);
            if (Status != R::Success) return Status;
            Next.Order = EGHOrder::Collected;
            Next.EndTime = 0;
            return R::Success;
        }

        if (bWorking || J.OrderId == MAX_int32) return R::Busy;
        const auto* Work = C.State.GetJourneyCatalog().Find(Intent.DefinitionId);
        const auto Status = StartOrder(Work, Station->FacilityId, Bag, Next, World);
        if (Status != R::Success) return Status;
        Next.Order = EGHOrder::Running;
        Next.EndTime = C.State.GetServerWorldTimeSeconds() + Next.OrderDurationMs / 1000.;
        ++Next.OrderId;
        return R::Success;
    }

    static R PlanEquipment(const FContext& C, FGHInventorySnapshot& Bag)
    {
        const auto Action = C.Intent.Action;
        if (Action == A::Craft || Action == A::CraftRecipe)
        {
            int32 Products = 0, DurationMs = 0;
            return Recipe(C.Intent.DefinitionId, Bag, Products, DurationMs, C.Player.GetWorld());
        }
        const bool bWear = Action == A::Wear;
        if (Bag.Layout.SurveyEquipped() == bWear) return R::Already;
        if (!Bag.PlanSurveyPack(bWear)) return bWear ? R::Missing : R::NoRoom;
        return R::Success;
    }

    static R PlanProgress(const FContext& C, FChange& Change)
    {
        auto& Next = Change.Next;
        if (C.Intent.Action == A::Accept)
            return AcceptQuest(Next, C.State.GetQuestCatalog().Find(C.Intent.DefinitionId));
        if (C.Intent.Action == A::TurnIn) return TurnIn(Next);
        if (C.Intent.Action != A::Loot || Next.PendingLoot <= 0 || Next.LootAmount <= 0 ||
            Next.LootMaterial < 0 || Next.LootMaterial >= ResourceCount) return R::NotReady;
        FAmounts Delta{};
        Delta[Next.LootMaterial] = Next.LootAmount;
        if (!Change.Bag->PlanMaterials(Delta)) return R::NoRoom;
        // 背包提交成功后才移除队首，满包时原材料、数量和抽取版本均不变。
        return R::Success;
    }

    bool JournalMatches(const FGHJourneyRequest& Intent, const FGHJournal& Journal)
    {
        // 旧请求若只错过了工单完工等无关变化，仍可用当前钱包或任务状态裁决。
        int32 Required = 0;
        switch (Intent.Action)
        {
        // 拆厂时已完工单保留成品和阶段，仍须刷新后才能改在营地领取。
        case A::Start: case A::StartRecipe: case A::Collect: Required = Journal.FacilityChanged; break;
        case A::TurnIn: Required = FMath::Max(Journal.WalletChanged, Journal.QuestChanged); break;
        case A::Accept: Required = Journal.QuestChanged; break;
        case A::Loot: Required = Journal.LootChanged; break;
        case A::Learn: case A::SellWood: case A::SellMetal: case A::BuyBrick: case A::BuyMetal: case A::Trade:
            Required = Journal.WalletChanged;
            break;
        default: return true;
        }
        return Intent.Journal >= Required && Intent.Journal <= Journal.Revision;
    }

    EGHResult Plan(ERoute Kind, const FContext& C, const FGHInventorySnapshot& Current, FChange& Change)
    {
        const auto& Intent = C.Intent;
        const auto Action = Intent.Action;
        const auto* World = C.Player.GetWorld();
        const auto* Camp = C.Journal.Camp.Get();
        // 只比较决策实际使用的快照。工单有独立编号和阶段，采集校验资源点，穿脱只核对格位和库存。
        const bool bUsesBag = Kind != ERoute::Learning && Action != A::Accept && Action != A::TurnIn;
        const bool bQuoted = Kind == ERoute::StockCraft || Kind == ERoute::Trade || Action == A::Craft || Action == A::CraftRecipe ||
            Action == A::Start || Action == A::StartRecipe || Action == A::BuildMill || Action == A::Accept || Action == A::Learn;
        if (C.Journal.Revision >= MAX_int32 - 2 ||
            !JournalMatches(Intent, C.Journal) ||
            (bUsesBag && (Intent.Inventory != Current.Revision || Intent.Layout != Current.Layout.Version)) ||
            (bQuoted && Intent.PriceVersion != QuoteVersion(Action,World))) return R::Stale;
        if (C.Player.Hands().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        const auto Motion = Action == A::Wear || Action == A::Remove ? EGHMotion::Equip : EGHMotion::Interact;
        if (!C.Player.Actions().Allows(Motion)) return R::Blocked;
        if (Kind != ERoute::Production && Kind != ERoute::Equipment && !Camp->InReach(C.Player)) return R::TooFar;

        Change.Next = C.Journal;
        if (bUsesBag) Change.Bag.Emplace(Current);
        switch (Kind)
        {
        case ERoute::StockCraft:
        {
            const auto Shape = EGHShape(Intent.StockShape);
            const int32 Count = Intent.StockCount;
            if (Stock::Index(Intent.StockMaterial,Shape) == INDEX_NONE || Count <= 0 || Count > Stock::Capacity)
                return R::Invalid;
            if (Count > Stock::Capacity - Current.StockCount(Intent.StockMaterial,Shape)) return R::NoRoom;
            return Change.Bag->PlanStockCraft(Intent.StockMaterial,Shape,Count) ? R::Success : R::Missing;
        }
        case ERoute::Resource: return PlanResource(C, Change);
        case ERoute::Production: return PlanProduction(C, Change);
        case ERoute::Equipment: return PlanEquipment(C, Change.Bag.GetValue());
        case ERoute::Progress: return PlanProgress(C, Change);
        case ERoute::Learning: return Learn(Change.Next, Intent.DefinitionId, World);
        case ERoute::Trade: return Exchange(Intent.DefinitionId, Change.Bag.GetValue(), Change.Next.Balance, World);
        default: return R::Invalid;
        }
    }
}
