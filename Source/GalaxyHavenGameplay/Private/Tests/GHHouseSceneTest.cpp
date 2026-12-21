#include "Planet/GHHomeScene.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHConstruction.h"
#include "Building/GHBlueprintTypes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::HouseTest
{
    // 夹具仅改变本次施工的站位。射线、碰撞、支撑和最终提交均走普通玩家的专服入口。
    struct FHouse
    {
        FAutomationTestBase& Test;
        AGHGalaxyGameState& State;
        AGHPlanetCharacter& Pawn;
        const TArray<FPiece>& Parts;
        FTransform Base;
        int32 Revision = 0;

        FHouse(FAutomationTestBase& InTest, AGHGalaxyGameState& InState, AGHPlanetCharacter& InPawn)
            : Test(InTest), State(InState), Pawn(InPawn), Parts(State.GetHomePieces()) {}

        bool Error(const TCHAR* At, EPlacement Result, int32 Part = 0)
        {
            Test.AddError(FString::Printf(TEXT("住宅 %s 失败，版本=%d 结果=%d 构件=%d"),At,Revision,int32(Result),Part));
            return false;
        }

        bool Submit(const FGHBuildRequest& Request)
        {
            int32 Id = 0;
            const auto Result = AGHPlanetCharacter::BuildAuthority.Execute(Pawn,Request,Id);
            if (Result != EPlacement::Ready || !Id || State.GetBuildRevision() != Revision + 1)
                return Error(TEXT("提交"),Result,Id);
            ++Revision;
            return true;
        }

        // 在本服生成的星球表面找一片九块地基共用标高的场地，按玩家可选档位抬高首块。
        bool Start()
        {
            const auto Settings = Tuning(*Pawn.GetWorld());
            const auto Center = Planet::HomeCenter;
            const double Radius = State.GetHomeTerrain()->Radius() * 100.;
            int32 Tested = 0;
            // 搜索方式与降落选址一致。单人出生点附近能站立，不一定能同时满足九块地基的 81 个支点。
            for (int32 I = 0; I < 1200; ++I)
            {
                const auto Up = FRotator(52 - (I % 24) * 4, (I / 24) * 7 - 45, 0).Vector();
                FHitResult Hit;
                if (!Pawn.GetWorld()->LineTraceSingleByObjectType(Hit, Center + Up * (Radius + 2000.), Center,
                    FCollisionObjectQueryParams(ECC_WorldStatic),FCollisionQueryParams(SCENE_QUERY_STAT(HouseSite),true)) ||
                    Up.Dot(Hit.ImpactNormal) < .95) continue;
                const auto Origin = Hit.ImpactPoint + Up * 400.;
                Pawn.SetActorLocationAndRotation(Origin,FRotationMatrix::MakeFromZX(Up,FVector::UpVector).Rotator());
                Pawn.GetCharacterMovement()->SetGravityDirection(-Up);
                const FVector Eye = Origin + Up * 50.;
                FPiece Anchor;
                FGHBuildRequest Request;
                if (Pawn.PreviewBuild(Eye,-Up,EPart::Foundation,1,Anchor,Request,true,Settings.MaxLiftSteps)
                    != EPlacement::Ready) continue;
                ++Tested;
                Base = Anchor.Floor;
                bool bFits = true;
                for (int32 Y = -1; Y <= 1 && bFits; ++Y)
                for (int32 X = -1; X <= 1 && bFits; ++X)
                {
                    if (!X && !Y) continue;
                    FPiece Tile;
                    bFits = Geometry::SetGrid(Tile,Anchor,FIntPoint(X,Y)) &&
                        Validation::CheckSpace(*Pawn.GetWorld(),Parts,Tile,Settings,true) == EPlacement::Ready;
                }
                if (bFits)
                {
                    UE_LOG(LogTemp,Display,TEXT("ServerHouseScene site=%d tested=%d"),I,Tested);
                    return Submit(Request);
                }
            }
            return Error(TEXT("等高选址"),EPlacement::Uneven,Tested);
        }

        FVector Eye() const { return Pawn.GetActorLocation() + Pawn.GetActorUpVector()*50.; }
        FVector Point(int32 X, int32 Y, int32 L, double Side = 0., double Offset = 0., double Z = 0.) const
        {
            return Base.TransformPosition(FVector(X*400. + Side,Y*400. + Offset,L*320. + Z));
        }

        // 在已开口的格子站到实际踏出平台。中间层的楼板尚未改建时也能用同一站位。
        static double SideAt(int32 X, int32 Y, int32 L)
        {
            if (Y == 0 && X == -1 && L <= 1) return 140.;
            if (Y == 0 && X == 0 && L >= 1) return -140.;
            return 0.;
        }

        bool Select(int32 X,int32 Y,int32 L,EGHBuildRecipe Mode,EPart Kind,int32 Turns,
            FConstructionPlan& Plan,FGHBuildRequest& Request,FIntPoint End = FIntPoint::ZeroValue)
        {
            const bool bFrame = Mode == EGHBuildRecipe::Frame || Mode == EGHBuildRecipe::Braced;
            const double Side = bFrame ? 0. : SideAt(X,Y,L);
            const auto Stand = bFrame ? Point(0,0,L,0.,0.,92.) : Point(X,Y,L,Side,50.,92.);
            Pawn.SetActorLocation(Stand);
            const auto From = Eye();
            const auto Aim = (Point(X,Y,L,Side,-50.)-From).GetSafeNormal();
            const auto Last = End == FIntPoint::ZeroValue ? Aim :
                (Point(X+End.X,Y+End.Y,L)-From).GetSafeNormal();
            const auto Result = Pawn.PlanBatch(From,Aim,Last,Mode,Kind,Turns,L,Plan,Request);
            if (Result != EPlacement::Ready || Request.Level != L || Request.EndOffset != End)
                return Error(*FString::Printf(TEXT("选区 (%d,%d) 层=%d 模式=%d 类别=%d 朝向=%d"),
                    X,Y,L,int32(Mode),int32(Kind),Turns),Result,Plan.Problem);
            return true;
        }

        bool Build(int32 X,int32 Y,int32 L,EGHBuildRecipe Mode,EPart Kind,int32 Turns,
            FIntPoint End = FIntPoint::ZeroValue)
        {
            FConstructionPlan Plan;
            FGHBuildRequest Request;
            return Select(X,Y,L,Mode,Kind,Turns,Plan,Request,End) && Submit(Request);
        }

        bool Open(int32 X,int32 Y,int32 Side,Wall::EOpening Shape)
        {
            Pawn.SetActorLocation(Point(X,Y,0,0.,0.,92.));
            const auto Center = Point(X,Y,0,0.,0.,130.);
            const auto Direction = Base.TransformVector(Geometry::Turn(FVector::ForwardVector,Side));
            FPiece Preview;
            FGHBuildRequest Request;
            const auto Aim = (Center + Direction*190. - Eye()).GetSafeNormal();
            const auto Result = Pawn.PreviewWall(Eye(),Aim,Aim,EGHBuildAction::Cut,Preview,Request,nullptr,Shape);
            if (Result != EPlacement::Ready) return Error(TEXT("门窗开洞"),Result,Request.TargetId);
            if (!Submit(Request)) return false;
            return Test.TestFalse(TEXT("门窗开口后原碰撞已移除"),Pawn.GetWorld()->LineTraceTestByChannel(
                Center + Direction*150.,Center + Direction*220.,ECC_Visibility));
        }

        bool FirstCell(int32 Level)
        {
            Pawn.SetActorLocation(Point(0,1,Level,0.,0.,92.));
            FPiece Preview;
            FGHBuildRequest Request;
            const FVector Down = -Base.GetUnitAxis(EAxis::Z);
            const auto Result = Pawn.PreviewWall(Point(0,1,Level,190.,10.,120.),Down,Down,
                EGHBuildAction::Line,Preview,Request);
            if (Result != EPlacement::Ready) return Error(TEXT("墙格起笔"),Result,Request.TargetId);
            const auto* Host = Parts.FindByPredicate([&](const FPiece& P) { return P.Id == Request.TargetId; });
            const int32 HostId = Level ? Request.TargetId : 0;
            if (!Test.TestTrue(TEXT("命中实际承载面"),Host && (Level ? IsDeck(Host->Kind) && Host->Level == Level-1 :
                Host->Kind == EPart::Foundation) && Preview.Level == Level && Preview.HostId == HostId)) return false;
            if (!Submit(Request)) return false;
            return Test.TestTrue(TEXT("起笔格落在真实板面"),Parts.Last().Level == Level && Parts.Last().HostId == HostId &&
                Parts.Last().Cells.Num() == Wall::Count && Parts.Last().Cells[18] &&
                Parts.Last().Body.IsValid() && Parts.Last().Body->GetComponentLocation().Equals(
                    Point(0,1,Level,190.,10.,10.),.05));
        }

        bool DrillThirdFloor()
        {
            const int32 Third = Parts.IndexOfByPredicate([](const FPiece& P)
            { return P.Fixed() && P.Kind == EPart::Wall && P.Level == 2 && P.Cells.Num() == Wall::Count; });
            if (!Test.TestTrue(TEXT("找到三楼新隔墙"),Third != INDEX_NONE)) return false;
            const int32 Lower = Parts.Num();
            if (!FirstCell(0) || !FirstCell(1)) return false;
            TWeakObjectPtr<UGHBuildingBox> Before[] = {Parts[Lower].Body,Parts[Lower+1].Body};
            const auto Unchanged = [&]()
            {
                for (int32 I = 0; I < 2; ++I)
                {
                    const auto& P = Parts[Lower+I];
                    if (!P.Fixed() || P.FloorId != Parts[Third].FloorId || P.Slot != Parts[Third].Slot ||
                        P.Level != I || !P.Cells.IsValidIndex(18) || !P.Cells[18] || P.Body != Before[I] || !P.Body.IsValid() ||
                        !P.Body->IsCollisionEnabled()) return false;
                }
                return true;
            };
            Pawn.SetActorLocation(Point(0,1,2,0.,0.,92.));
            const auto Aim = [&](double D) { return (Point(0,1,2,190.,D,D) - Eye()).GetSafeNormal(); };
            const auto Edit = [&](EGHBuildAction Action)
            {
                FPiece Preview;
                FGHBuildRequest Request;
                const auto Result = Pawn.PreviewWall(Eye(),Aim(10.),Aim(150.),Action,Preview,Request);
                if (Result != EPlacement::Ready || Request.TargetId != Parts[Third].Id)
                    return Error(TEXT("隔墙框选"),Result,Request.TargetId);
                return Submit(Request);
            };
            if (!Edit(EGHBuildAction::Fill)) return false;
            Planet::FTerrainBrush Drill(Planet::ETool::Dig,Planet::FTerrainBrush::MinSteps);
            Drill.Tune(Pawn.GetWorld());
            FHitResult Hit;
            if (!Test.TestTrue(TEXT("钻机命中三楼隔墙"),Pawn.Hands().SetHeld(EGHHeldItem::Drill) &&
                Pawn.TraceBrush(Drill,Eye(),Aim(70.),Hit) == Planet::EBrushResult::Ready &&
                Parts[Third].Owns(Cast<UGHBuildingBox>(Hit.GetComponent())))) return false;
            Pawn.ServerEditTerrain(uint8(Drill.Tool),Eye(),Aim(70.),Hit.ImpactPoint,0,
                Drill.HalfMeters,Drill.Revision,Parts[Third].Id,nullptr,Revision);
            ++Revision;
            Pawn.Hands().SetHeld(EGHHeldItem::Empty);
            const auto Solid = [&](double D)
            {
                return Pawn.GetWorld()->LineTraceTestByChannel(Point(0,1,2,170.,D,D),
                    Point(0,1,2,210.,D,D),ECC_Visibility);
            };
            if (!Test.TestTrue(TEXT("三楼有孔且边角仍有实体，低层同槽保留"),State.GetBuildRevision() == Revision &&
                Parts[Third].Fixed() && !Solid(70.) && Solid(10.) && Unchanged())) return false;
            return Edit(EGHBuildAction::Erase) && Test.TestTrue(TEXT("擦除其余隔墙后同槽低层仍完整"),
                Parts[Third].bRemoved && !Parts[Third].Body.IsValid() && !Solid(10.) && Unchanged());
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHouseSceneTest,"GalaxyHaven.Server.HouseScene",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHHouseSceneTest::RunTest(const FString&)
{
    using namespace GH::Building;
    if (!IsRunningDedicatedServer()) return true;
    AGHGalaxyGameState* State = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
    {
        auto* World = Context.World();
        if (World && World->GetNetMode() == NM_DedicatedServer)
        {
            State = World->GetGameState<AGHGalaxyGameState>();
            break;
        }
    }
    if (!TestTrue(TEXT("住宅使用独立空服"),State && !State->GetHomeScene() && State->GetHomeTerrain() &&
        State->GetBuildRevision() == 0 && State->GetHomePieces().IsEmpty() && State->Buildings.IsEmpty() &&
        AGHPlanetCharacter::BuildAuthority.IsBound())) return false;
    const auto InitialCRC = State->InitialSurfaceCRC;
    auto* Scene = State->OpenHome();
    if (!TestNotNull(TEXT("创建专服住宅场景"),Scene)) return false;
    const double Start = FPlatformTime::Seconds();
    const bool bKeep = FParse::Param(FCommandLine::Get(),TEXT("GHKeepHouse"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,State,Scene,InitialCRC,Start,bKeep]
    {
        if (Scene->IsLoading() && FPlatformTime::Seconds() - Start < 40.) return false;
        AGHInventoryPlayerController* Controller = nullptr;
        ON_SCOPE_EXIT
        {
            if (bKeep && !HasAnyErrors())
            {
                APawn* Builder = Controller->GetPawn();
                Controller->UnPossess();
                if (Builder) Builder->Destroy();
                Controller->Destroy();
                return;
            }
            State->CloseHome();
            if (IsValid(Controller)) Controller->Destroy();
            State->HomePieces.Reset();
            State->Buildings.Reset();
            State->BuildRevision = 0;
            State->InitialSurfaceCRC = InitialCRC;
            for (auto& Delta : State->BuildHistory) Delta.Reset();
        };
        if (!TestTrue(TEXT("真实星球碰撞就绪"),Scene->IsReady())) return true;
        Controller = State->GetWorld()->SpawnActor<AGHInventoryPlayerController>();
        if (!TestNotNull(TEXT("测试控制器"),Controller)) return true;
        auto* Walker = Scene->Land(*Controller);
        if (!TestNotNull(TEXT("住宅测试角色"),Walker)) return true;
        HouseTest::FHouse House(*this,*State,*Walker);
        if (!House.Start()) return true;
        const auto& Parts = State->GetHomePieces();
        for (int32 X : {-1,1})
        for (int32 Y : {-1,1})
            if (!House.Build(0,0,0,EGHBuildRecipe::Rectangle,EPart::Foundation,0,FIntPoint(X,Y))) return true;
        if (!TestEqual(TEXT("四次分区补齐九块地基"),Parts.Num(),9)) return true;
        for (const auto& P : Parts)
            if (!TestTrue(TEXT("每根地基独立接地且共用标高"),P.Kind == EPart::Foundation && P.Contacts == 0x1ff &&
                P.Floor.GetLocation().Equals(House.Point(P.GridCell.X,P.GridCell.Y,0),.05))) return true;

        // 先铺整板并在板上建四柱，再换梯口，覆盖已承载依附件的换板事务。
        for (int32 L = 0; L < 3; ++L)
        {
            if (!House.Build(-1,-1,L,L ? EGHBuildRecipe::Frame : EGHBuildRecipe::Braced,EPart::Post,1,FIntPoint(2,2)))
                return true;
            if (L)
            {
                FConstructionPlan Plan;
                FGHBuildRequest Request;
                if (!House.Select(L-2,0,L-1,EGHBuildRecipe::Stairwell,EPart::StairDeck,L == 1 ? 2 : 0,
                    Plan,Request)) return true;
                if (!TestTrue(TEXT("换板重挂四柱并增加楼梯"),Plan.Added.Num() == 6 && Plan.Retired.Num() == 5 &&
                    Plan.ReplacedDeck == Parts[Plan.Retired[0]].Id)) return true;
                const int32 First = Parts.Num();
                const int32 NewId = Plan.Added[0].Id;
                TArray<TWeakObjectPtr<UGHBuildingBox>> Before;
                for (int32 Index : Plan.Retired) Before.Add(Parts[Index].Body);
                TInlineComponentArray<UGHBuildingBox*> Original(Scene);
                int32 Id = 0;
                Scene->FailBlueprintPart = 5;
                const auto Rejected = Walker->BuildAuthority.Execute(*Walker,Request,Id);
                Scene->FailBlueprintPart = INDEX_NONE;
                int32 Charges = 0;
                const bool bPaid = Scene->CommitConstruction(Plan.Added,[&] { ++Charges; return false; },Plan.Retired);
                TInlineComponentArray<UGHBuildingBox*> Current(Scene);
                if (!TestTrue(TEXT("末件失败、扣料拒绝均不改版本、编号或实体"),
                    Rejected == EPlacement::Stale && !Id && !bPaid && Charges == 1 &&
                    State->GetBuildRevision() == House.Revision && Parts.Num() == First && Original.Num() == Current.Num()))
                    return true;
                for (int32 I = 0; I < 5; ++I)
                    if (!TestTrue(TEXT("原板及四柱仍有原碰撞"),Before[I].IsValid() &&
                        Parts[Plan.Retired[I]].Body == Before[I] && Before[I]->IsCollisionEnabled())) return true;
                if (!House.Submit(Request)) return true;
                for (int32 I = 0; I < 5; ++I)
                    if (!TestTrue(TEXT("旧碰撞退役，新柱和梯段重挂到开口板"),
                        Parts[Plan.Retired[I]].bRemoved && !Before[I].IsValid() &&
                        Parts[First+I+1].HostId == NewId && Parts[First].Supports(Parts[First+I+1]))) return true;
            }
            for (int32 I = -1; I <= 1; ++I)
            {
                for (int32 Side = 0; Side < 4; ++Side)
                {
                    const int32 X = Side == 0 ? 1 : Side == 2 ? -1 : I;
                    const int32 Y = Side == 1 ? 1 : Side == 3 ? -1 : I;
                    if (!House.Build(X,Y,L,EGHBuildRecipe::Line,EPart::Wall,Side)) return true;
                }
            }
            if (!L && (!House.Open(0,-1,3,Wall::EOpening::Door) || !House.Open(1,0,0,Wall::EOpening::Window) ||
                !House.Open(-1,0,2,Wall::EOpening::Window))) return true;
            if (L == 2 && !House.FirstCell(L)) return true;
            for (int32 X = -1; X <= 1; ++X)
            for (int32 Y = -1; Y <= 1; ++Y)
                if (!House.Build(X,Y,L,EGHBuildRecipe::Rectangle,L == 2 ? EPart::Roof : EPart::Deck,0)) return true;
        }
        int32 Active = 0, Walls = 0, Decks = 0, Roofs = 0, Stairs = 0;
        for (const auto& P : Parts)
        {
            if (!P.Fixed()) continue;
            if (!TestTrue(TEXT("所有静态件都有碰撞"),P.Body.IsValid() && P.Body->IsCollisionEnabled())) return true;
            ++Active;
            Walls += P.Kind == EPart::Wall;
            Decks += IsDeck(P.Kind);
            Roofs += P.Kind == EPart::Roof;
            Stairs += P.Kind == EPart::Stairs;
            if (P.Kind == EPart::Foundation && !TestTrue(TEXT("逐根承重有效"),DetachedGroups(Parts,P.Id).IsEmpty()))
                return true;
        }
        if (!TestTrue(TEXT("三层住宅和三楼起笔完整"),House.Revision == 77 && Active == 191 && Walls == 37 &&
            Decks == 18 && Roofs == 9 && Stairs == 2)) return true;
        TArray<int32> Selection;
        for (const auto& P : Parts) if (P.Fixed()) Selection.Add(P.Id);
        TArray<FPiece> Sources;
        FBlueprintDesign Full, Restored;
        TArray<uint8> Bytes;
        const auto Captured = CaptureBlueprint(Parts, Selection, Selection[0], Full, Sources);
        if (!TestTrue(*FString::Printf(TEXT("191 件九根住宅设计采集，结果 %d"), int32(Captured)),
            Captured == EPlacement::Ready && EncodeBlueprint(Full,Bytes) && DecodeBlueprint(Bytes,Restored) &&
            Restored.Parts.Num() == 191 && Restored.Parts[8].Kind == EPart::Foundation)) return true;
        UE_LOG(LogTemp,Display,TEXT("HouseDesign members=191 roots=9 bytes=%d"),Bytes.Num());
        UE_LOG(LogTemp, Display,TEXT("ServerHouseScene OK active=%d walls=%d decks=%d roofs=%d stairs=%d rollback=2 rev=%d"),
            Active,Walls,Decks,Roofs,Stairs,House.Revision);
        if (!bKeep && House.DrillThirdFloor())
            UE_LOG(LogTemp,Display,TEXT("ServerHouseScene drilled=3 removed=3 preserved=1,2 rev=%d"),House.Revision);
        return true;
    }));
    if (bKeep)
    {
        // 仅此自动化用例安排初始站位。两人收到完整快照后从南门内侧出发，此后只允许正常移动。
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,State,Start]
        {
            if (HasAnyErrors()) return true;
            TArray<AGHPlanetCharacter*> Visitors;
            for (auto It = State->GetWorld()->GetPlayerControllerIterator(); It; ++It)
            {
                if (!It->IsValid() || !It->Get()->GetNetConnection()) continue;
                auto* Pawn = Cast<AGHPlanetCharacter>(It->Get()->GetPawn());
                if (Pawn && Pawn->GetPlayerState()) Visitors.Add(Pawn);
            }
            if (Visitors.Num() < 2 && FPlatformTime::Seconds() - Start < 120.) return false;
            if (!TestEqual(TEXT("两名访客到达"),Visitors.Num(),2)) return true;
            if (Visitors[0]->GetPlayerState()->GetPlayerId() > Visitors[1]->GetPlayerState()->GetPlayerId())
                Visitors.Swap(0,1);
            const auto& Base = State->GetHomePieces()[0].Floor;
            for (int32 I = 0; I < 2; ++I)
            {
                auto* Pawn = Visitors[I];
                const auto Spawn = Base.TransformPosition(FVector(I ? 110. : -110.,-480.,96.));
                auto* Movement = Pawn->GetCharacterMovement();
                Pawn->SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
                Movement->StopMovementImmediately();
                Movement->SetGravityDirection(-Base.GetUnitAxis(EAxis::Z));
                Movement->bForceNextFloorCheck = true;
                TestTrue(TEXT("访客从门内起步"),Pawn->SetActorLocationAndRotation(Spawn,Base.GetRotation(),
                    false,nullptr,ETeleportType::TeleportPhysics));
                Pawn->ForceNetUpdate();
            }
            return true;
        }));
    }
    return true;
}
#endif
