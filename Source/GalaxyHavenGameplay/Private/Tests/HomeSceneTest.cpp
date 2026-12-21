#include "Planet/GHHomeScene.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/Engine.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

void TestBuildPreviewLimits(FAutomationTestBase& Test, AGHPlanetCharacter& Walker,
    AGHGalaxyGameState& State, int32& TerrainRevision);

void TestBridgeStrike(FAutomationTestBase& Test, AGHPlanetCharacter& Walker, AGHGalaxyGameState& State,
    bool& bFailDebris, TFunctionRef<bool(TArray<GH::Building::FPiece>&)> Commit);

// 在本轮家园最后做施工，随后由 CloseHome 和 Restore 一并回收地基、墙体与记录。
static void TestGridBuild(FAutomationTestBase& Test, AGHPlanetCharacter& Walker, AGHGalaxyGameState& State)
{
    using namespace GH::Building;
    const auto& Authority = AGHPlanetCharacter::BuildAuthority;
    if (!Test.TestTrue(TEXT("框选施工使用服务端裁决"), Authority.IsBound())) return;
    auto& World = *State.GetWorld();
    const auto& Parts = State.GetHomePieces();
    const int32 OldCount = Parts.Num();
    const FVector Up = Walker.GetActorUpVector();
    const FVector Sight = Walker.GetActorLocation() + Up * 50;
    const FVector Aim = (Walker.GetActorForwardVector() * 3 - Up).GetSafeNormal();
    FPiece Plan;
    FGHBuildRequest Request;
    FVector Edge, Normal;
    int32 FloorId = 0;
    for (int32 Angle = 0; Angle < 360; Angle += 15)
    {
        const FVector Ray = Aim.RotateAngleAxis(Angle, Up);
        if (Walker.PreviewBuild(Sight, Ray, EPart::Foundation, 0, Plan, Request) != EPlacement::Ready) continue;
        const auto Local = Plan.Floor.InverseTransformPosition(Sight);
        if (Local.Z < 50) continue;
        const bool bX = FMath::Abs(Local.X) > FMath::Abs(Local.Y);
        const FVector Out = bX ? FVector(FMath::Sign(Local.X), 0, 0) : FVector(0, FMath::Sign(Local.Y), 0);
        Normal = Plan.Floor.GetUnitAxis(EAxis::Z);
        Edge = Plan.Floor.TransformPosition(Out * 190);
        if (World.LineTraceTestByChannel(Sight, Edge, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(GridSite), true, &Walker))) continue;
        if (Authority.Execute(Walker, Request, FloorId) == EPlacement::Ready) break;
    }
    if (!Test.TestTrue(TEXT("新建可见地基"), FloorId > 0 && Parts.Num() == OldCount + 1 &&
        Parts.Last().Id == FloorId && Parts.Last().Body.IsValid())) return;

    // 在距边缘 30 厘米处俯视横拖，两条射线都平行于墙，底行仍应连续。
    const auto Outward = (Edge - Parts.Last().Floor.GetLocation()).GetSafeNormal();
    const auto Tangent = Normal.Cross(Outward);
    // 偶数列的边中点是公共格线。以正侧的格心起笔，避免碰撞射线舍入到相邻格。
    Edge += Tangent * (Wall::CellWidth * .5);
    const FVector Above = Edge - Outward * 20 + Normal * 120;
    const FVector Across = Tangent * (2 * Wall::CellWidth);
    const auto Down = -Normal * 120;
    const auto Drag = Walker.PreviewWall(Above, Down - Across, Down + Across, EGHBuildAction::Line, Plan, Request);
    if (!Test.TestTrue(FString::Printf(TEXT("俯视沿同一边吸附五格，结果 %d，格数 %d"), int32(Drag),
        int32(Algo::Count(Plan.Cells, uint8(1)))), Drag == EPlacement::Ready && Request.TargetId == FloorId &&
        Algo::Count(Plan.Cells, uint8(1)) == 5 && Plan.Cells[16] && Plan.Cells[20])) return;
    if (!Test.TestTrue(TEXT("俯视不能越入地基中心"),
        Walker.PreviewWall(Above, Down, Down - Outward * 30, EGHBuildAction::Line, Plan, Request) == EPlacement::Miss &&
        Parts.Num() == OldCount + 1)) return;
    if (!Test.TestTrue(TEXT("沿墙向上拖动仍以墙面为准"),
        Walker.PreviewWall(Above, Down, Outward * 20 - Normal * 50, EGHBuildAction::Line, Plan, Request) == EPlacement::Ready &&
        Algo::Count(Plan.Cells, uint8(1)) == 4 && Plan.Cells[18 + 3 * Wall::Columns])) return;

    // 从地基的空边缘向下点一格，再横向铺到五格，覆盖中部五列。
    int32 WallId = 0;
    if (!Test.TestTrue(TEXT("空边起建，目标为地基，返回新墙编号"),
        Walker.PreviewWall(Edge + Normal * 120, -Normal, -Normal, EGHBuildAction::Line, Plan, Request) == EPlacement::Ready &&
        Request.TargetId == FloorId && Authority.Execute(Walker, Request, WallId) == EPlacement::Ready &&
        WallId > FloorId && Parts.Num() == OldCount + 2 && Parts.Last().Id == WallId &&
        Parts.Last().FloorId == FloorId && Parts.Last().Cells.Num() == Wall::Count &&
        Parts.Last().Cells[18] == 1 && Algo::Count(Parts.Last().Cells, uint8(1)) == 1)) return;
    const FTransform Pose = Parts.Last().Pose();
    const FVector Eye = Pose.TransformPosition(FVector(140, 0, 0));
    const auto Center = [&](int32 Col, int32 Row)
    {
        return Pose.TransformPosition(Wall::CellCenter(Row * Wall::Columns + Col));
    };
    const auto Preview = [&](EGHBuildAction Action, int32 Bottom, int32 Top)
    {
        return Walker.PreviewWall(Eye, (Center(16, Bottom) - Eye).GetSafeNormal(),
            (Center(20, Top) - Eye).GetSafeNormal(), Action, Plan, Request);
    };
    const auto Matches = [&](int32 Rows)
    {
        if (Parts.Num() != OldCount + 2) return false;
        const auto& Part = Parts.Last();
        if (!Part.Fixed() || Part.Id != WallId || Part.WallId != WallId ||
            Part.FloorId != FloorId || Part.Cells.Num() != Wall::Count) return false;
        for (int32 I = 0; I < Wall::Count; ++I)
            if (Part.Cells[I] != uint8(I / Wall::Columns < Rows && FMath::Abs(I % Wall::Columns - 18) <= 2)) return false;
        const auto* Box = Part.Body.Get();
        return Box && Box->IsRegistered() && Box->IsCollisionEnabled() &&
            Box->GetComponentLocation().Equals((Center(18, 0) + Center(18, Rows - 1)) * .5, .01) &&
            Box->GetUnscaledBoxExtent().Equals(FVector(10, Wall::CellWidth * 2.5, Rows * 10), .01);
    };
    int32 Id = 0;
    if (!Test.TestTrue(TEXT("底行新增四格并保留原编号"),
        Preview(EGHBuildAction::Line, 0, 0) == EPlacement::Ready && Request.TargetId == WallId &&
        Algo::Count(Plan.Cells, uint8(1)) == 4 && Authority.Execute(Walker, Request, Id) == EPlacement::Ready &&
        Id == WallId && Matches(1))) return;
    const int32 Revision = State.GetBuildRevision();
    const auto Original = Parts.Last().Body;
    const auto Foundation = Parts[OldCount].Body;
    if (FParse::Param(FCommandLine::Get(), TEXT("GHProfileGrid")))
    {
        // 固定场景预览，不提交，也不把机器相关的耗时当作正确性门槛。
        TArray<double> Samples;
        Samples.Reserve(501);
        for (int32 I = -32; I < 501; ++I)
        {
            const double Start = FPlatformTime::Seconds();
            const auto Result = Preview(EGHBuildAction::Fill, 1, 3);
            const double Elapsed = (FPlatformTime::Seconds() - Start) * 1.e6;
            if (!Test.TestTrue(TEXT("计时预览有效"), Result == EPlacement::Ready)) return;
            if (I >= 0) Samples.Add(Elapsed);
        }
        Samples.Sort();
        UE_LOG(LogTemp, Display, TEXT("GridPreview cells=15 samples=501 median_us=%.2f p95_us=%.2f"),
            Samples[250], Samples[475]);
    }
    {
        // 只阻挡材料占位，不阻挡施工射线。即使断言提前返回，也要移除测试组件。
        auto* Block = NewObject<UBoxComponent>(State.GetHomeScene());
        ON_SCOPE_EXIT { Block->DestroyComponent(); };
        Block->SetWorldTransform(FTransform(Pose.GetRotation(), Center(18, 2)));
        Block->InitBoxExtent(FVector(3));
        Block->SetCollisionObjectType(ECC_WorldDynamic);
        Block->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Block->SetCollisionResponseToAllChannels(ECR_Block);
        Block->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
        Block->SetGenerateOverlapEvents(false);
        Block->RegisterComponent();
        for (int32 Row = 1; Row <= 3; ++Row)
        for (int32 Col = 16; Col <= 20; ++Col)
        {
            const bool bHit = World.OverlapAnyTestByObjectType(Center(Col, Row), Pose.GetRotation(),
                FCollisionObjectQueryParams(ECC_WorldDynamic), FCollisionShape::MakeBox(FVector(9, 9, 9)));
            if (!Test.TestTrue(TEXT("施工区仅正中央一格有阻挡"), bHit == (Row == 2 && Col == 18))) return;
        }
        Id = 0;
        if (!Test.TestTrue(TEXT("中央一格占位，十五格框填整笔拒绝，现场不变"),
            Preview(EGHBuildAction::Fill, 1, 3) == EPlacement::Occupied && Request.TargetId == WallId &&
            Algo::Count(Plan.Cells, uint8(1)) == 15 && Authority.Execute(Walker, Request, Id) == EPlacement::Occupied &&
            !Id && State.GetBuildRevision() == Revision && Matches(1) &&
            Parts.Last().Body == Original && Parts[OldCount].Body == Foundation)) return;
    }
    if (!Test.TestTrue(TEXT("移除阻挡后原请求一次提交十五格"),
        Authority.Execute(Walker, Request, Id) == EPlacement::Ready && Id == WallId &&
        State.GetBuildRevision() == Revision + 1 && Matches(4))) return;
    if (!Test.TestTrue(TEXT("框擦刚才的十五格，五格底行完整"),
        Preview(EGHBuildAction::Erase, 1, 3) == EPlacement::Ready && Algo::Count(Plan.Cells, uint8(1)) == 15 &&
        Authority.Execute(Walker, Request, Id) == EPlacement::Ready && Id == WallId &&
        State.GetBuildRevision() == Revision + 2 && Matches(1))) return;
    UE_LOG(LogTemp, Display, TEXT("ServerGridBuild OK floor=%d wall=%d blocked=1 rejected=15 rev=%d retry=15 erased=15 final=%d"),
        FloorId, WallId, Revision, State.GetBuildRevision());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeSceneTest, "GalaxyHaven.Server.HomeScene",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHHomeSceneTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    if (!IsRunningDedicatedServer()) return true;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
    {
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    }
    if (!TestNotNull(TEXT("需要独立服务端世界"), World)) return false;
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!TestNotNull(TEXT("存在权威游戏状态"), State) ||
        !TestNull(TEXT("不占用已有家园"), State->GetHomeScene())) return false;
    TestTrue(TEXT("提供共享星球参数"), State->GetChart().Home.Id == TEXT("H1") && State->GetChart().Home.DiameterM == 200);
    TestEqual(TEXT("仅有公共星球"), State->GetChart().Planets.Num(), 25);

    if (!TestTrue(TEXT("服务端有地形数据"), State->HomeTerrain.IsValid())) return false;
    const auto SavedTerrain = State->HomeTerrain;
    const auto SavedPieces = MoveTemp(State->HomePieces);
    const auto SavedBuildings = MoveTemp(State->Buildings);
    const auto SavedHistory = MakeShared<TArray<TArray<FGHPlacedPart>>>();
    for (auto& Delta : State->BuildHistory) SavedHistory->Add(MoveTemp(Delta));
    const int32 SavedRevision = State->BuildRevision;
    const int32 SavedTerrainRevision = State->TerrainRevision;
    const auto SavedCRC = State->InitialSurfaceCRC;
    State->BuildRevision = State->TerrainRevision = 0;
    const auto Restore = [State, SavedTerrain, SavedPieces, SavedBuildings, SavedHistory, SavedRevision, SavedTerrainRevision, SavedCRC]
    {
        State->CloseHome();
        State->InitialSurfaceCRC = SavedCRC;
        State->HomeTerrain = SavedTerrain;
        State->HomePieces = SavedPieces;
        State->Buildings = SavedBuildings;
        for (int32 I = 0; I < SavedHistory->Num(); ++I) State->BuildHistory[I] = MoveTemp((*SavedHistory)[I]);
        State->BuildRevision = SavedRevision;
        State->TerrainRevision = SavedTerrainRevision;
        return true;
    };
    State->InitialSurfaceCRC.Reset();
    State->HomeTerrain = MakeShared<FHomeTerrain>(State->GetChart().TerrainSeed, State->GetChart().Home.DiameterM);

    // 未生成完就离开。迟到的异步结果不能覆盖重新打开的场景。
    TWeakObjectPtr<AGHHomeScene> First = State->OpenHome();
    State->CloseHome();
    TestFalse(TEXT("取消首次生成"), First.IsValid());
    auto* Scene = State->OpenHome();
    if (!TestNotNull(TEXT("无界面创建家园"), Scene))
    {
        Restore();
        return false;
    }
    TestTrue(TEXT("重复打开复用当前场景"), Scene == State->OpenHome());
    struct FVisit
    {
        TWeakObjectPtr<AGHInventoryPlayerController> FailedPlayer;
        TWeakObjectPtr<AGHBuildingDebris> OldGroup;
        FDelegateHandle Ready;
        double Start = FPlatformTime::Seconds();
        bool bRestored = false;
    };
    auto Visit = MakeShared<FVisit>();
    const auto RunVisit = [this, State, Visit](bool bMissingBag)
    {
        auto* Scene = State->OpenHome();
        if (!TestNotNull(TEXT("进入家园"), Scene)) return true;
        if (Scene->IsLoading() && FPlatformTime::Seconds() - Visit->Start < 40) return false;
        if (!TestTrue(TEXT("无客户端时地形碰撞就绪"), Scene->IsReady()))
        {
            State->CloseHome();
            return true;
        }
        auto* Player = State->GetWorld()->SpawnActor<AGHInventoryPlayerController>();
        ON_SCOPE_EXIT
        {
            State->CloseHome();
            TestNull(TEXT("退出后释放当前场景"), State->GetHomeScene());
            if (IsValid(Player))
            {
                TestNull(TEXT("退出后解除控制"), Player->GetPawn());
                Player->Destroy();
            }
        };
        if (!TestNotNull(TEXT("创建测试控制器"), Player)) return true;
        auto* Walker = Scene->Land(*Player);
        if (TestNotNull(TEXT("无界面降落"), Walker))
        {
            if (bMissingBag)
            {
                Visit->FailedPlayer = Player;
                auto* Component = Player->FindComponentByClass<UGHInventoryComponent>();
                if (!TestNotNull(TEXT("注入前存在库存"), Component)) return true;
                Component->DestroyComponent();
            }
            auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
            if (bMissingBag) TestNull(TEXT("模拟库存组件缺失"), Bag);
            else TestNotNull(TEXT("角色具有独立库存"), Bag);
            if (!Bag) return true;
            TestTrue(TEXT("控制权只交接一次"), Player->GetPawn() == Walker && Scene->Land(*Player) == Walker);
            const FVector Up = Walker->GetActorUpVector();
            const FVector Eye = Walker->GetActorLocation() + Up * 45;
            const FVector Aim = (Walker->GetActorForwardVector() * 3 - Up).GetSafeNormal();
            // 视图未绑定任何表现回调，构件的生成和移除也必须立即更新碰撞。
            using namespace GH::Building;
            FPiece Plan;
            bool bPlaced = false;
            for (int32 Angle = 0; Angle < 360 && !bPlaced; Angle += 30)
            {
                const FVector Ray = Aim.RotateAngleAxis(Angle, Up);
                FGHBuildRequest Valid;
                if (Walker->PreviewBuild(Eye, Ray, EPart::Foundation, 0, Plan, Valid) != EPlacement::Ready) continue;
                if (!TestTrue(TEXT("服务端建造裁决已注册"), AGHPlanetCharacter::BuildAuthority.IsBound())) break;
                const auto Reject = [&](const TCHAR* Name, auto Change, EPlacement Expected)
                {
                    auto Bad = Valid;
                    Change(Bad);
                    int32 Created = 0;
                    const auto Result = AGHPlanetCharacter::BuildAuthority.Execute(*Walker, Bad, Created);
                    TestTrue(Name, Result == Expected && !Created && State->HomePieces.IsEmpty() &&
                        State->Buildings.IsEmpty() && !State->GetBuildRevision());
                };
                Reject(TEXT("拒绝错误地形版本"), [](auto& R) { ++R.TerrainRevision; }, EPlacement::Stale);
                Reject(TEXT("拒绝错误建筑版本"), [](auto& R) { ++R.Revision; }, EPlacement::Stale);
                Reject(TEXT("拒绝错误命中编号"), [](auto& R) { ++R.TargetId; }, EPlacement::Stale);
                Reject(TEXT("拒绝错误槽位"), [](auto& R) { ++R.Slot; }, EPlacement::Stale);
                Reject(TEXT("拒绝错位的地基"), [](auto& R) { R.ExpectedFloor.X += 400; }, EPlacement::Stale);
                Reject(TEXT("拒绝错位的命中点"), [](auto& R) { R.Hit.Z += 50; }, EPlacement::Stale);
                Reject(TEXT("拒绝远程视点"), [](auto& R) { R.Eye.X += 3000; }, EPlacement::Miss);
                Reject(TEXT("拒绝零方向"), [](auto& R) { R.Aim = FVector::ZeroVector; }, EPlacement::Invalid);
                Reject(TEXT("拒绝错误类型"), [](auto& R) { R.Kind = 255; }, EPlacement::Invalid);
                Reject(TEXT("拒绝错误角度"), [](auto& R) { R.Turns = 24; }, EPlacement::Invalid);
                Reject(TEXT("拒绝非法动作"), [](auto& R) { R.Action = EGHBuildAction(255); }, EPlacement::Invalid);
                Reject(TEXT("建造不能指定残件"), [](auto& R) { R.GroupId = 1; }, EPlacement::Invalid);
                if (!TestTrue(TEXT("原始预览仍可提交"), Walker->Build(Eye, Ray, EPart::Foundation, 0,
                    Plan, true) == EPlacement::Ready)) break;
                bPlaced = true;
                const auto Part = State->GetHomePieces().Last();
                TestTrue(TEXT("服务端创建地基碰撞"), Part.Body.IsValid() && Part.Body->GetOwner() == Scene);
                TArray<FPiece> Batch{Part, Part};
                for (int32 J = 0; J < Batch.Num(); ++J)
                {
                    Batch[J].Id = Batch[J].FloorId = Part.Id + J + 1;
                    Batch[J].Body.Reset();
                }
                TArray<UGHBuildingBox*> Before;
                Scene->GetComponents(Before);
                int32 Charges = 0;
                const auto RejectCost = [&]() { ++Charges; return false; };
                const int32 Retire[] = {0};
                Scene->FailBlueprintPart = 1;
                TestFalse(TEXT("最后一件准备失败"), Scene->CommitConstruction(Batch, RejectCost, Retire));
                TestEqual(TEXT("准备失败不扣料"), Charges, 0);
                Scene->FailBlueprintPart = INDEX_NONE;
                TestFalse(TEXT("支付拒绝不提交"), Scene->CommitConstruction(Batch, RejectCost, Retire));
                TArray<UGHBuildingBox*> After;
                Scene->GetComponents(After);
                TestTrue(TEXT("清除预备组件，原件和版本不变"), Charges == 1 && Before.Num() == After.Num() &&
                    State->HomePieces.Num() == 1 && State->HomePieces[0].Fixed() &&
                    State->HomePieces[0].Body == Part.Body && Part.Body.IsValid() && State->BuildRevision == 1);
                FGHBuildRequest Remove;
                if (!TestTrue(TEXT("拆件预览保留地基"), Walker->PreviewDismantle(Eye, Ray, Plan, Remove) ==
                    EPlacement::Ready && Plan.Fixed() && State->GetBuildRevision() == 1)) break;
                int32 RemovedId = 0;
                for (int32 I = 0; I < 5; ++I)
                {
                    auto Bad = Remove;
                    if (I == 0) ++Bad.TargetId;
                    if (I == 1) Bad.Action = EGHBuildAction::Clear;
                    if (I == 2) Bad.Hit.Z += 50;
                    if (I == 3) ++Bad.TerrainRevision;
                    if (I == 4) ++Bad.GroupId;
                    TestTrue(TEXT("拒绝伪造的拆除请求且状态不变"),
                        AGHPlanetCharacter::BuildAuthority.Execute(*Walker, Bad, RemovedId) == EPlacement::Stale &&
                        !RemovedId && State->GetBuildRevision() == 1 && State->HomePieces[0].Fixed() && Part.Body.IsValid());
                }

                // 同一帧断开柱底，物理尚未积分，能确定性地复查残件仍挡着原槽位。
                if (!TestTrue(TEXT("在地基上立柱"), Walker->Build(Eye, Ray, EPart::Post, 2, Plan, true) ==
                    EPlacement::Ready)) break;
                const int32 Post = Plan.Id;
                TestTrue(TEXT("不存在、反向和自身接头均无效"), !State->BreakJoint(9999, Part.Id) &&
                    !State->BreakJoint(Part.Id, Post) && !State->BreakJoint(Post, Post) && State->BuildRevision == 2);
                TestTrue(TEXT("断开柱脚仅移交立柱"), State->BreakJoint(Post, Part.Id) && State->BuildRevision == 3 &&
                    State->HomePieces[0].Fixed() && !State->HomePieces[1].Body.IsValid() &&
                    State->HomePieces[1].BrokenSupports.Contains(Part.Id));
                auto* Group = Scene->FindDebris(Post);
                if (!TestTrue(TEXT("服务端组合碰撞已激活"), Group && Group->IsActiveGroup() &&
                    CastChecked<UPrimitiveComponent>(Group->GetRootComponent())->IsSimulatingPhysics())) break;
                TestTrue(TEXT("重复断边与过期拆除不改变版本"), !State->BreakJoint(Post, Part.Id) &&
                    AGHPlanetCharacter::BuildAuthority.Execute(*Walker, Remove, RemovedId) == EPlacement::Stale &&
                    State->BuildRevision == 3 && Scene->FindDebris(Post) == Group);
                FGHBuildRequest Blocked;
                TestTrue(TEXT("残件占用原柱位"), Walker->PreviewBuild(Eye, Ray, EPart::Post, 2, Plan, Blocked) ==
                    EPlacement::Occupied && AGHPlanetCharacter::BuildAuthority.Execute(*Walker, Blocked, RemovedId) ==
                    EPlacement::Occupied && State->BuildRevision == 3);
                FPiece Debris;
                Debris.GroupId = Post;
                TestTrue(TEXT("整组清理一次后原位可建"), State->Dismantle(Debris) && !State->Dismantle(Debris) &&
                    !Scene->FindDebris(Post) && State->BuildRevision == 4 && State->HomePieces[1].bRemoved &&
                    Walker->PreviewBuild(Eye, Ray, EPart::Post, 2, Plan, Blocked) == EPlacement::Ready && Plan.Id > Post);
                TestTrue(TEXT("服务端移除地基碰撞"), Walker->Dismantle(Eye, Ray, Plan, true) == EPlacement::Ready &&
                    State->HomePieces[0].bRemoved && !Part.Body.IsValid() && State->BuildRevision == 5);
            }
            TestTrue(TEXT("找到可施工的地基"), bPlaced);
            FHitResult Before, After;
            TestTrue(TEXT("远端伪造视点无效"), Walker->EditTerrain(ETool::Dig, Eye + Up * 3000, Aim).IsEmpty());
            if (TestTrue(TEXT("服务端独立命中地表"), Walker->TraceBrush(ETool::Dig, Eye, Aim, Before) == EBrushResult::Ready))
            {
                FHitResult FillHit;
                FVector FillAim = Aim;
                bool bCanFill = false;
                for (int32 Angle = 180; Angle < 540 && !bCanFill; Angle += 30)
                {
                    FillAim = Aim.RotateAngleAxis(Angle, Up);
                    bCanFill = Walker->TraceBrush(ETool::Fill, Eye, FillAim, FillHit) == EBrushResult::Ready;
                }
                TestTrue(TEXT("找到附近无人时可以填充的施工点"), bCanFill);
                using namespace GH::Inventory;
                const auto& Stock = Bag->GetSnapshot();
                TestTrue(TEXT("普通服初始没有填土材料"), Stock.Quantity(Soil) == 0 && Stock.Quantity(Stone) == 0);
                FAmounts Full{};
                Full[Soil] = Resources[Soil].Capacity;
                FText Error;
                TestTrue(TEXT("准备满背包"), Bag->ApplyMaterials(Full, 1, Error));
                TestTrue(TEXT("满背包拒绝整次挖掘"), Walker->EditTerrain(ETool::Dig, Eye, Aim).IsEmpty() &&
                    State->HomeTerrain->GetChanges().IsEmpty() && Stock.Revision == 2 && Stock.Quantity(Stone) == 0);
                Full[Soil] *= -1;
                TestFalse(TEXT("拒绝过期扣料请求"), Bag->ApplyMaterials(Full, 1, Error));
                TestTrue(TEXT("归还测试材料"), Bag->ApplyMaterials(Full, 2, Error));
                FActorSpawnParameters Spawn;
                Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                const FVector Beside = FillHit.ImpactPoint + Up * 120 + Up.Cross(FillAim).GetSafeNormal() * 150;
                auto* Visitor = State->GetWorld()->SpawnActor<AGHPlanetCharacter>(Beside, Walker->GetActorRotation(), Spawn);
                if (TestNotNull(TEXT("在施工点旁加入另一名角色"), Visitor))
                {
                    TestTrue(TEXT("填土不能覆盖其他角色"), Walker->TraceBrush(ETool::Fill, Eye, FillAim, FillHit) == EBrushResult::Overlap &&
                        Walker->EditTerrain(ETool::Fill, Eye, FillAim).IsEmpty());
                    Visitor->Destroy();
                }
                const FVector Stale = Before.ImpactPoint + Aim * 80;
                TestTrue(TEXT("过期命中不会挖到后面的洞壁"), Walker->EditTerrain(ETool::Dig, Eye, Aim, &Stale).IsEmpty());
                TestTrue(TEXT("拒绝未知工具且地形不变"), Walker->EditTerrain(static_cast<ETool>(255), Eye, Aim).IsEmpty() &&
                    State->HomeTerrain->GetChanges().IsEmpty());
                const auto Revision = Stock.Revision;
                TestTrue(TEXT("普通服零材料也能填土，且不改动背包"),
                    Stock.Quantity(Soil) == 0 && Stock.Quantity(Stone) == 0 &&
                    !Walker->EditTerrain(ETool::Fill, Eye, FillAim).IsEmpty() &&
                    Stock.Revision == Revision && Stock.Quantity(Soil) == 0 && Stock.Quantity(Stone) == 0);
                TestFalse(TEXT("挖掘产生脏块"), Walker->EditTerrain(ETool::Dig, Eye, Aim).IsEmpty());
                TestTrue(TEXT("挖掘成功后采集到泥土"), Stock.Revision == 4 && Stock.Quantity(Soil) > 0);
                const auto Result = Walker->TraceBrush(ETool::Dig, Eye, Aim, After);
                TestTrue(TEXT("同帧碰撞反映挖掘结果"), Result == EBrushResult::Miss || After.Distance > Before.Distance + 100);
            }
            TestGridBuild(*this, *Walker, *State);
            TestBuildPreviewLimits(*this, *Walker, *State, State->TerrainRevision);

            // 带着已开挖的地形和一组正在运动的地基、墙体离开。
            auto Pending = State->HomePieces;
            const int32 Floor = Pending.IndexOfByPredicate([](const FPiece& P)
                { return P.Fixed() && P.Kind == EPart::Foundation; });
            if (!TestTrue(TEXT("重开前有可移交的地基"), Floor != INDEX_NONE)) return true;
            const int32 Id = Pending[Floor].Id;
            Pending[Floor].Contacts = 0;
            // 同一现场先模拟无法创建残件，再在创建后拒绝扣料。两次都不能动原建筑。
            const auto Forecast = DetachedGroups(State->HomePieces, Id, {}, CapacityScale(*State->GetWorld()), Id);
            auto RemovedFloor = State->HomePieces;
            RemovedFloor[Floor].bRemoved = true;
            TestTrue(TEXT("拆地基预览与正式求解均只掉落一面墙"), Forecast.Num() == 1 && Forecast[0].Num() == 1 &&
                Forecast == DetachedGroups(RemovedFloor, Id, {}, CapacityScale(*State->GetWorld())));
            const auto OldBody = State->HomePieces[Floor].Body;
            const int32 OldRevision = State->BuildRevision;
            for (bool bFailSpawn : {true, false})
            {
                TGuardValue<bool> SpawnFailure(State->bFailDebrisSpawn, bFailSpawn);
                auto Attempt = Pending;
                bool bCostCalled = false;
                const bool bApplied = State->ResolveSupports(Attempt, {Floor}, {}, nullptr,
                    [&] { bCostCalled = true; return false; });
                TestTrue(bFailSpawn ? TEXT("残件创建失败不触发扣料") : TEXT("扣料失败销毁暂存残件"),
                    !bApplied && bCostCalled != bFailSpawn && State->BuildRevision == OldRevision &&
                    !Scene->FindDebris(Id) && State->HomePieces.Num() == Pending.Num() &&
                    State->HomePieces[Floor].Fixed() && State->HomePieces[Floor].Contacts &&
                    OldBody.IsValid() && State->HomePieces[Floor].Body == OldBody);
            }
            if (!TestTrue(TEXT("移交地基和墙体"), State->ResolveSupports(Pending, {Floor}))) return true;
            auto* Group = Scene->FindDebris(Id);
            if (!TestTrue(TEXT("形成一组双成员残件"), Group && Group->GetMembers().Num() == 2)) return true;
            Visit->OldGroup = Group;
            auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
            Group->AddActorWorldOffset(Up * 200, false, nullptr, ETeleportType::TeleportPhysics);
            Body->SetPhysicsLinearVelocity(Up * 50);
            Body->SetPhysicsAngularVelocityInRadians(Up * .2);
            const auto Pose = Group->GetActorTransform();
            const auto Relative = Group->GetMembers()[1].Relative;
            const auto BuildRev = State->BuildRevision;
            const auto TerrainRev = State->TerrainRevision;
            const auto CRC = Scene->GetSurfaceCRC();
            // 在下一次物理积分前核对，避免帧长影响速度和姿态断言。
            Visit->Ready = State->OnHomeGenerationFinished.AddLambda(
                [this, State, Visit, Id, Pose, Relative, BuildRev, TerrainRev, CRC, Up]
            {
                auto* Reopened = State->GetHomeScene();
                auto* NewGroup = Reopened ? Reopened->FindDebris(Id) : nullptr;
                if (!TestTrue(TEXT("同一组恢复两名成员"), Reopened && Reopened->IsReady() &&
                    NewGroup && NewGroup->IsActiveGroup() && NewGroup->GetMembers().Num() == 2)) return;
                auto* NewBody = CastChecked<UPrimitiveComponent>(NewGroup->GetRootComponent());
                Visit->bRestored = TestTrue(TEXT("保留地形基线、版本、刚体、成员和运动"),
                    Reopened->GetSurfaceCRC() == CRC && TerrainRev > 0 && State->TerrainRevision == TerrainRev &&
                    State->BuildRevision == BuildRev && NewBody->IsSimulatingPhysics() &&
                    NewGroup->GetActorTransform().Equals(Pose, .01) && NewGroup->GetMembers()[1].Relative.Equals(Relative) &&
                    NewBody->GetPhysicsLinearVelocity().Equals(Up * 50, .01) &&
                    NewBody->GetPhysicsAngularVelocityInRadians().Equals(Up * .2, .001));
            });
        }
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([RunVisit] { return RunVisit(true); }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Visit]
    {
        TestTrue(TEXT("缺库存早退已同时清理控制器和家园"), !Visit->FailedPlayer.IsValid() && !State->GetHomeScene());
        Visit->Start = FPlatformTime::Seconds();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([RunVisit] { return RunVisit(false); }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Visit, Restore]
    {
        if (!State->GetHomeScene())
        {
            TestTrue(TEXT("关闭后旧残件已销毁"), !Visit->OldGroup.IsValid());
            Visit->Start = FPlatformTime::Seconds();
            State->OpenHome();
            State->CloseHome(); // 取消生成不得吞掉尚未移交的运动快照。
        }
        auto* Reopened = State->OpenHome();
        if (Reopened && Reopened->IsLoading() && FPlatformTime::Seconds() - Visit->Start < 40) return false;
        State->OnHomeGenerationFinished.Remove(Visit->Ready);
        if (TestTrue(TEXT("重开家园就绪"), Reopened && Visit->bRestored))
        {
            if (!HasAnyErrors() && FParse::Param(FCommandLine::Get(), TEXT("GHKeepReopenedHome")))
            {
                UE_LOG(LogTemp, Display, TEXT("ServerReopen ready rev=%d terrain=%d samples=%d surface=%08x"),
                    State->BuildRevision, State->TerrainRevision, State->HomeTerrain->GetChanges().Num(), Reopened->GetSurfaceCRC());
                return true;
            }
            auto* Visitor = State->GetWorld()->SpawnActor<AGHInventoryPlayerController>();
            if (TestNotNull(TEXT("重开后加入控制器"), Visitor))
            {
                auto* Walker = Reopened->Land(*Visitor);
                if (TestNotNull(TEXT("重开后新玩家可以降落"), Walker))
                    TestBridgeStrike(*this,*Walker,*State,State->bFailDebrisSpawn,
                        [Reopened](auto& Parts){ return Reopened->CommitConstruction(Parts,[]{ return true; }); });
                State->CloseHome();
                Visitor->Destroy();
            }
        }
        return Restore();
    }));
    return true;
}
#endif
