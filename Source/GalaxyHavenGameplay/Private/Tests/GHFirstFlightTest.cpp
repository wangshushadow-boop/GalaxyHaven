#include "Planet/GHTerrainToolComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHSkillCatalog.h"
#include "Building/GHBuildingSync.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHResourcePlanner.h"
#include "Quest/GHQuestCatalog.h"
#include "Tests/AutomationCommon.h"

namespace GH::Planet::FirstFlight
{
    // 仅布置试验站位与视线。使用开服时已验收的林地终点、矿洞步道和真实碰撞。
    struct FSite
    {
        FVector Foot, Eye, Aim;
        int32 Tree = INDEX_NONE;
    };

    TOptional<FSite> FindSite(AGHGalaxyGameState& State, AGHPlanetCharacter& Pawn, bool bWood)
    {
        auto& Planet = State.Planet();
        const auto Field = Planet.Terrain();
        const auto& Frame = Planet.Frame();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(FirstFlight), true, &Pawn);
        const auto Kind = bWood ? EResourceRoute::Wood : EResourceRoute::Copper;
        const auto* Route = Field->Routes().FindByPredicate([&](const auto& R){ return R.Kind == Kind; });
        if (!Route) return {};
        auto& World = *State.GetWorld();
        const auto& Path = Route->PointsM;
        const int32 First = bWood ? Path.Num() - 1 : Field->ApproachTrail().Num();
        for (int32 I = Path.Num() - 1; I >= First && I > 0; --I)
        {
            const FVector P = Frame.ToWorld(Path[I]), Up = Path[I].GetSafeNormal();
            if (!Planet.Scene()->EnsureMovement(P, P, 1000.)) continue;
            FHitResult Ground;
            if (!TraceGround(World, Ground, P + Up * 110., P - Up * 100., Query, Up, .8)) continue;
            const FVector Eye = Ground.ImpactPoint + Up * 140.;
            if (bWood)
            {
                for (const auto& Tree : Field->Trees())
                {
                    if (!Route->TreeIds.Contains(Tree.Id) || FVector::Dist(Path[I], Tree.RootM) > NearTreeM) continue;
                    const FVector Target = Frame.ToWorld(Tree.RootM) + Tree.RootM.GetSafeNormal() * 120.;
                    FHitResult Hit;
                    if (World.LineTraceSingleByChannel(Hit, Eye, Target, ECC_Visibility, Query) &&
                        Planet.Scene()->TreeId(Hit.GetComponent()) == Tree.Id)
                        return FSite{Ground.ImpactPoint, Eye, (Target - Eye).GetSafeNormal(), Tree.Id};
                }
                continue;
            }
            const auto Side = FVector::CrossProduct(Path[I-1], Path[I]).GetSafeNormal();
            for (const auto Aim : {Side, -Side})
            {
                FTerrainBrush Brush(ETool::Dig);
                Brush.Tune(&World);
                FHitResult Hit;
                if (!TraceGround(World, Hit, Eye, Eye + Aim * Brush.RangeCm, Query, FVector::ZeroVector, 0.)) continue;
                Brush.FitSurface(Hit, Aim);
                const auto Plan = Field->PlanBrush(Brush, Frame.ToLocal(Hit.ImpactPoint), Aim, 0);
                if (Plan.Amounts[Inventory::CopperOre] > 0) return FSite{Ground.ImpactPoint, Eye, Aim};
            }
        }
        return {};
    }

    bool Prepared(AGHPlanetCharacter& Pawn, AGHHomeScene& Scene, FVector Foot)
    {
        const FBox Area = FBox::BuildAABB(Foot, FVector(1000.));
        return Pawn.PrepareTransfer(Area) && Scene.EnsureArea(Area, 0.);
    }

    bool Position(AGHPlanetCharacter& Pawn, const FPlanetFrame& Frame, FVector Foot, FVector Forward)
    {
        const FVector Up = Frame.UpAt(Foot);
        const FRotator Facing = FRotationMatrix::MakeFromZX(Up, Forward).Rotator();
        const FVector Body = Foot + Up * (Pawn.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + GroundClearanceCm);
        auto* Movement = Pawn.GetCharacterMovement();
        Movement->StopMovementImmediately();
        Movement->SetGravityDirection(-Up);
        if (!Pawn.TeleportTo(Body, Facing)) return false;
        Movement->bForceNextFloorCheck = true;
        Pawn.GetController()->ClientSetLocation(Pawn.GetActorLocation(), Facing);
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFirstFlightTest, "GalaxyHaven.Server.FirstFlight",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFirstFlightTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Planet::FirstFlight;
    struct FRun
    {
        double Started = FPlatformTime::Seconds();
        int32 Traveler = INDEX_NONE, Copper = 0;
        bool bWood = true, bPlaced = false;
        TOptional<FSite> Site;
        int32 Operation = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const TCHAR* Expected = Run->bWood ? TEXT("A1") : Run->Copper ? TEXT("C") : TEXT("B1");
        if (FPlatformTime::Seconds() - Run->Started > 420.)
        {
            AddError(FString::Printf(TEXT("首航等待超时 planet=%s op=%d"), Expected, Run->Operation));
            return true;
        }
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            auto* State = World && World->GetNetMode() == NM_DedicatedServer ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (!State || State->GetChart().Generation.PlanetId != Expected) continue;
            auto& Planet = State->Planet();
            auto* Host = FGHGalaxyHost::For(*World);
            if (!Host || !Planet.Scene() || !Planet.Scene()->IsReady()) continue;
            for (const auto& [Id, Slot] : Host->Players)
            {
                if (Slot.Current != Expected || (Run->Traveler != INDEX_NONE && Run->Traveler != Id)) continue;
                auto* PC = Slot.Online.Get();
                auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
                if (!Pawn || Pawn->GetWorld() != World) continue;
                const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                const auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
                const auto* Sync = PC->FindComponentByClass<UGHBuildingSync>();
                if (!Bag || !Session || !Session->IsBound() || !Sync || !Sync->Ready()) return false;
                const auto& Stock = Bag->GetSnapshot();
                const auto& Journal = Session->State();
                const auto& Trip = Journal.Quest.Get(GH::Quests::FirstVoyage);
                const int32 Wood = Stock.Quantity(GH::Inventory::Wood);
                const int32 Copper = Stock.Quantity(GH::Inventory::CopperOre);
                if (Run->Copper || (Run->bWood && !Run->Site))
                {
                    // 甲在 A1 时必须看到乙已在 C 完成交易，双人返港后再按两个账户核账。
                    const FGHPlayerSlot* Other = nullptr;
                    for (const auto& Pair : Host->Players)
                        if (Pair.Key != Id && Pair.Value.Current == TEXT("C")) Other = &Pair.Value;
                    auto* Resident = Other ? Other->Online.Get() : nullptr;
                    auto* Partner = Resident ? Resident->GetPawn<AGHPlanetCharacter>() : nullptr;
                    const auto* Shop = Resident ? Resident->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                    const auto* Book = Resident ? Resident->FindComponentByClass<UGHPlayerSession>() : nullptr;
                    if (!Partner || !Shop || !Book || !Book->IsBound()) return false;
                    const auto& Goods = Shop->GetSnapshot();
                    const auto& Account = Book->State();
                    const auto& Hunt = Account.Quest.Get(GH::Quests::DefaultQuest);
                    if (Run->Copper)
                    {
                        UE_LOG(LogTemp, Display, TEXT("FirstFlight returned wood=%d coins=%lld copper=%d partner_wood=%d partner_coins=%lld"),
                            Wood, Journal.Wallet.Balance, Copper, Goods.Quantity(GH::Inventory::Wood), Account.Wallet.Balance);
                        TestTrue(TEXT("首次收入和技能用时随人跨星，双方里程碑各自独立"),
                            Journal.Wallet.FirstIncomeMs > 0 && Journal.Wallet.FirstSkillMs >= Journal.Wallet.FirstIncomeMs &&
                            Journal.Wallet.FirstSkillMs <= Session->PlayedMs() && Account.Wallet.FirstIncomeMs > 0 &&
                            Account.Wallet.FirstIncomeMs <= Book->PlayedMs() && Account.Wallet.FirstSkillMs == -1 &&
                            Journal.Wallet.FirstRentMs == -1 && Account.Wallet.FirstRentMs == -1);
                        TestTrue(TEXT("双人返港落点分离，首航与讨伐收益归各自账户"),
                            Partner->GetWorld() == World && FVector::Dist(Partner->GetActorLocation(), Pawn->GetActorLocation()) > 100. &&
                            Copper == Run->Copper && Wood == 8 && Trip.Stage == EGHQuest::Claimed &&
                            Journal.Wallet.Balance == 4 && Journal.Skills.Knows(GH::Skills::DefaultDash) &&
                            Goods.Quantity(GH::Inventory::Wood) == 1 && !Goods.Quantity(GH::Inventory::CopperOre) &&
                            !Goods.Quantity(GH::Inventory::Stone) && Hunt.Stage == EGHQuest::Claimed &&
                            Account.Wallet.Balance == 102 && !Account.Skills.Knows(GH::Skills::DefaultDash));
                        return true;
                    }
                    if (Goods.Quantity(GH::Inventory::Stone) != 2 || Hunt.Stage != EGHQuest::Active) return false;
                }
                if (Pawn->HeldItem() != EGHHeldItem::Drill || !Pawn->Actions().Allows(EGHMotion::Tool)) return false;
                if (!Run->Site)
                {
                    if (!TestTrue(TEXT("入场账目与委托阶段"), Run->bWood ?
                        Wood == 5 && Trip.Stage == EGHQuest::Active && !Trip.Progress :
                        Wood == 8 && !Copper && Trip.Stage == EGHQuest::Claimed)) return true;
                    Run->Traveler = Id;
                    Run->Site = FindSite(*State, *Pawn, Run->bWood);
                    if (!Run->Site) return false;
                }
                const auto& Site = *Run->Site;
                if (!Run->bPlaced)
                {
                    if (!Prepared(*Pawn, *Planet.Scene(), Site.Foot)) return false;
                    Run->bPlaced = Position(*Pawn, Planet.Frame(), Site.Foot, Site.Aim);
                    return !TestTrue(TEXT("抵达采集站位"), Run->bPlaced);
                }
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround() ||
                    !Sync->Covers(FBox::BuildAABB(Site.Foot, FVector(1800.)))) return false;

                // 采集完成后客户端立即前往星港。先让两端重新装入远处的站点和地面。
                const auto& Sites = Planet.Terrain()->Landmarks();
                const auto Direction = (Sites.Port - Sites.Plateau).GetSafeNormal();
                const FVector Port = Planet.Frame().ToWorld(Sites.Port - Direction * 2.);
                if (!Prepared(*Pawn, *Planet.Scene(), Port) || !AGHFieldStation::Ready(*World)) return false;
                FTerrainBrush Brush(ETool::Dig);
                Brush.Tune(World);
                FHitResult Hit;
                auto& Tool = *Pawn->TerrainTool();
                if (Tool.TraceBrush(Brush, Site.Eye, Site.Aim, Hit) != GH::Interaction::ESiteResult::Ready) return false;
                FGHTerrainRequest Request(*State, Brush, Site.Eye, Site.Aim, Hit.ImpactPoint);
                Request.CoverageGeneration = Sync->Generation();
                Request.InventoryRevision = Stock.Revision;
                Request.TreeId = Site.Tree;
                const FGHActionEpoch Epoch(*Pawn);
                Tool.ServerEditTerrain_Implementation(Epoch, Request, ++Run->Operation);
                if (Stock.Revision == Request.InventoryRevision) return false;
                const int32 Awarded = Stock.Revision;
                const double Until = Tool.NextEditTime;
                Tool.ServerEditTerrain_Implementation(Epoch, Request, Run->Operation);
                const auto* Receipt = Tool.History.Receipts.Find(Run->Operation);
                if (!TestTrue(TEXT("同号采集重放保留成功回执，不重复入包或延长冷却"), Receipt &&
                    Receipt->Reply.bSuccess && Stock.Revision == Awarded && Tool.NextEditTime == Until)) return true;
                Tool.ServerEditTerrain_Implementation(Epoch, Request, ++Run->Operation);
                const auto* Blocked = Tool.History.Receipts.Find(Run->Operation);
                if (!TestTrue(TEXT("冷却中下一笔返回原因，现场与库存不变"), Blocked && !Blocked->Reply.bSuccess &&
                    Blocked->Reply.Message.ToString().Contains(TEXT("冷却")) && Stock.Revision == Awarded &&
                    Tool.NextEditTime == Until)) return true;
                const int32 Ore = Stock.Quantity(GH::Inventory::CopperOre);
                const auto& After = Session->State().Quest.Get(GH::Quests::FirstVoyage);
                if (!TestTrue(TEXT("真实采集只提交一次并更新委托"), Planet.Revision() == 1 &&
                    (Run->bWood ? Stock.Quantity(GH::Inventory::Wood) == 10 && After.Stage == EGHQuest::Ready &&
                        After.Progress == 5 && Planet.Terrain()->TreeRemoved(Site.Tree) : Ore > 0))) return true;
                if (!TestTrue(TEXT("采集后回到当地登船区"), Position(*Pawn, Planet.Frame(), Port, Direction) &&
                    AGHFieldStation::AtPort(*Pawn))) return true;
                UE_LOG(LogTemp, Display, TEXT("FirstFlight planet=%s player=%d wood=%d copper=%d"), Expected, Id,
                    Stock.Quantity(GH::Inventory::Wood), Ore);
                Run->bWood = false;
                Run->Copper = Ore;
                Run->Site.Reset();
                Run->bPlaced = false;
                Run->Operation = 0;
                return false;
            }
        }
        return false;
    }));
    return true;
}
#endif
