#include "Planet/GHHomeScene.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"
#include "PhysicsEngine/BodySetup.h"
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

namespace GH::Building
{
    using FTestDismantle = TFunctionRef<bool(const FPiece&,TFunctionRef<bool()>)>;

    // 两名玩家各自以同一份旧目标报价，按服务器实际处理顺序串行提交。
    static bool VerifyStockDismantle(FAutomationTestBase& Test, AGHGalaxyGameState& State,
        UGHInventoryComponent& First, int32 Index, FTestDismantle Remove)
    {
        using namespace GH::Inventory;
        const FPiece Target = State.GetHomePieces()[Index];
        FConstructionCost Quote;
        if (!Test.TestTrue(TEXT("完整石方块拆除只返一份原石"),Target.Fixed() && Target.Body.IsValid() &&
            Quote.Refund(Target) && Quote.Returns[Stone] == GH::Stock::UnitsPerItem)) return false;
        auto* Peer = State.GetWorld()->SpawnActor<AGHInventoryPlayerController>();
        if (!Test.TestNotNull(TEXT("第二名玩家拥有独立库存"),Peer)) return false;
        ON_SCOPE_EXIT { Peer->Destroy(); };
        auto* Second = Peer->FindComponentByClass<UGHInventoryComponent>();
        if (!Test.TestNotNull(TEXT("第二名玩家背包"),Second)) return false;
        const auto A = First.GetSnapshot(), B = Second->GetSnapshot();
        const int32 Revision = State.GetBuildRevision();
        auto Full = B;
        Full.bFreeTerrain = false;
        Full.Bag[Stone] = Full.MaterialLimit;
        Full.Layout.Initialize(Full.Bag);
        const auto Before = Full;
        bool bTried = false;
        if (!Test.TestTrue(TEXT("返料装不下时原件、碰撞和仓库全不变"),
            !Remove(Target,[&]{ bTried = true; return Full.PlanConstruction(Quote); }) &&
            bTried && Full.Revision == Before.Revision && Full.Layout.Version == Before.Layout.Version &&
            Full.Bag == Before.Bag && Full.Fractions == Before.Fractions && Full.Stock == Before.Stock &&
            State.GetBuildRevision() == Revision && State.GetHomePieces()[Index].Fixed() &&
            State.GetHomePieces()[Index].Body == Target.Body && Target.Body.IsValid())) return false;
        FText Error;
        if (!Test.TestTrue(TEXT("首个请求拆下原件并只结算一次"),
            Remove(Target,[&]{ return First.ApplyConstruction(Quote,A.Revision,Error); }) &&
            State.GetBuildRevision() == Revision+1 && State.GetHomePieces()[Index].bRemoved &&
            First.GetSnapshot().Revision == A.Revision+1 && First.GetSnapshot().Stock == A.Stock &&
            First.GetSnapshot().Quantity(Stone) == A.Quantity(Stone)+1)) return false;
        int32 Attempts = 0;
        if (!Test.TestTrue(TEXT("另一名玩家的在途请求和首名重放都不能再次返料"),
            !Remove(Target,[&]{ ++Attempts; return Second->ApplyConstruction(Quote,B.Revision,Error); }) &&
            !Remove(Target,[&]{ ++Attempts; return First.ApplyConstruction(Quote,A.Revision+1,Error); }) &&
            !Attempts && State.GetBuildRevision() == Revision+1 && First.GetSnapshot().Revision == A.Revision+1 &&
            Second->GetSnapshot().Revision == B.Revision && Second->GetSnapshot().Bag == B.Bag &&
            Second->GetSnapshot().Stock == B.Stock && Second->GetSnapshot().Fractions == B.Fractions)) return false;
        UE_LOG(LogTemp,Display,TEXT("ServerStockDismantle OK full=0 players=2 success=1 stones=1 replay=0"));
        return true;
    }

    // 两处试验平台只提供真实地表和障碍碰撞，退出本次家园时随场景销毁。
    // 所有落件、扣费都用角色和专服的原入口，测试不直接写结构表。
    static bool VerifyStockBatch(FAutomationTestBase& Test,AGHGalaxyGameState& State,AGHPlanetCharacter& Pawn,
        UGHInventoryComponent& Bag, FTestDismantle Remove)
    {
        GH::Inventory::FAmounts Materials{};
        Materials[GH::Inventory::Stone] = 70;
        FText Error;
        if (!Test.TestTrue(TEXT("备齐批量试验原料"),
            Bag.ApplyMaterials(Materials,Bag.GetSnapshot().Revision,Error))) return false;
        auto Supply = Bag.GetSnapshot();
        const int32 Slot = GH::Stock::Index(2,EGHShape::Cube);
        const auto BeforeCraft = Bag.GetSnapshot();
        if (!Test.TestTrue(TEXT("批量加工七十块方材"),Supply.PlanStockCraft(2,EGHShape::Cube,70))) return false;
        auto Duplicate = Supply;
        if (!Test.TestTrue(TEXT("同一笔加工重复确认只能提交一次"),
            Bag.CommitSnapshot(MoveTemp(Supply),BeforeCraft.Revision,BeforeCraft.Layout.Version) &&
            !Bag.CommitSnapshot(MoveTemp(Duplicate),BeforeCraft.Revision,BeforeCraft.Layout.Version) &&
            Bag.GetSnapshot().Revision == BeforeCraft.Revision+1 &&
            Bag.GetSnapshot().Quantity(GH::Inventory::Stone) == BeforeCraft.Quantity(GH::Inventory::Stone)-70 &&
            Bag.GetSnapshot().StockCount(2,EGHShape::Cube)==70)) return false;
        const auto Up = Pawn.GetActorUpVector();
        const auto OriginalLocation = Pawn.GetActorLocation();
        // 此处仍在上一次挖填并恢复过残件的星球。整套试验平台和角色一起移到上方净空，
        // 避免天然坡面或附近残件在平台之前截住建造射线。所有操作在同一帧内完成。
        if (!Test.TestTrue(TEXT("角色移入批量试验区"),Pawn.SetActorLocation(OriginalLocation+Up*1000.,
            false,nullptr,ETeleportType::TeleportPhysics))) return false;
        ON_SCOPE_EXIT { Pawn.SetActorLocation(OriginalLocation,false,nullptr,ETeleportType::TeleportPhysics); };
        const auto Frame = FRotationMatrix::MakeFromZX(Up,
            FMath::Abs(Up.Z)<.99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
        FVector Origin;
        FTransform DragPlane = FTransform::Identity;
        const auto Box = [&](FVector Center,FVector Extent,bool bGround)
        {
            auto* Shape = NewObject<UBoxComponent>(State.GetHomeScene());
            Shape->SetMobility(EComponentMobility::Static);
            Shape->InitBoxExtent(Extent);
            Shape->SetWorldTransform(FTransform(DragPlane.GetRotation(),DragPlane.TransformPosition(Center)));
            Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Shape->SetCollisionObjectType(bGround ? ECC_WorldStatic : ECC_WorldDynamic);
            Shape->SetCollisionResponseToAllChannels(ECR_Block);
            if (bGround) Shape->ComponentTags.Add(TEXT("HomeSurface"));
            else Shape->SetCollisionResponseToChannel(ECC_Visibility,ECR_Ignore);
            Shape->SetGenerateOverlapEvents(false);
            Shape->RegisterComponent();
        };
        const auto Platform = [&](double Range)
        {
            Origin = Pawn.GetActorLocation()+Frame.GetAxisX()*Range+Up*20.;
            DragPlane = FTransform(Frame,Origin);
            Box(FVector(90.,90.,-5.),FVector(130.,130.,5.),true);
            // 按首击的真实命中点和方材局部轴构造末端射线，与玩家拖动使用同一个放置平面。
            FGHBuildRequest Intent,Actual;
            Intent.Eye = Origin+Up*200.;
            Intent.Aim = -Up;
            Intent.Spec.Shape = EGHShape::Cube;
            Intent.Spec.Material = 2;
            FConstructionPlan Plan;
            const auto Status = Pawn.PreviewStock(Intent,Plan,Actual);
            if (!Test.TestTrue(FString::Printf(TEXT("平台首击 状态=%d 偏离=%.3fcm"),int32(Status),
                FVector::Dist(Origin,Actual.Hit)),Status==EPlacement::Ready && Plan.Added.Num()==1 &&
                Plan.Added[0].GroundModule() && Actual.Hit.Equals(Origin,.1))) return false;
            DragPlane = FTransform(Plan.Added[0].Pose().GetRotation(),Actual.Hit);
            return true;
        };
        const auto Count = [&](EGHBuildPattern Pattern,int32 Width,int32 Depth,int32 Layers,int32 Added,
            int32 Skipped,int32 Shortage,bool bCommit)
        {
            FGHBuildRequest Intent,Actual;
            Intent.Eye = Origin+Up*200.;
            Intent.Aim = -Up;
            const auto End = DragPlane.TransformPosition(FVector((Width-1)*20.,(Depth-1)*20.,0.));
            Intent.EndAim = (End-Intent.Eye).GetSafeNormal();
            Intent.Pattern = Pattern;
            Intent.Layers = Layers;
            Intent.Spec.Shape = EGHShape::Cube;
            Intent.Spec.Material = 2;
            const int32 Before = Bag.GetSnapshot().StockCount(2,EGHShape::Cube);
            const int32 InventoryVersion = Bag.GetSnapshot().Revision;
            const int32 Revision = State.GetBuildRevision();
            const int32 Size = State.GetHomePieces().Num();
            FConstructionPlan Plan;
            const auto Status = Pawn.PreviewStock(Intent,Plan,Actual);
            const FString Case = FString::Printf(TEXT("%d×%d×%d 状态=%d 末格=(%d,%d) 实装=%d 跳过=%d 缺料=%d"),
                Width,Depth,Layers,int32(Status),Actual.EndOffset.X,Actual.EndOffset.Y,
                Plan.Added.Num(),Plan.SkippedCount,Plan.Shortage);
            if (!Test.TestTrue(Case,Status==EPlacement::Ready && Actual.EndOffset==FIntPoint(Width-1,Depth-1) &&
                !Plan.bRisk && Plan.Added.Num()==Added &&
                Plan.SkippedCount==Skipped && Plan.Skipped.Num()==Skipped && Plan.Shortage==Shortage &&
                Plan.Cost.Required(Slot)==Added)) return false;
            if (!Test.TestTrue(TEXT("仅预览、取消均不改世界及余额"),State.GetBuildRevision()==Revision &&
                State.GetHomePieces().Num()==Size && Bag.GetSnapshot().Revision==InventoryVersion &&
                Bag.GetSnapshot().StockCount(2,EGHShape::Cube)==Before)) return false;
            if (!bCommit) return true;
            int32 First = 0;
            const auto Receipt = AGHPlanetCharacter::BuildAuthority.Execute(Pawn,Actual,First);
            if (!Test.TestTrue(TEXT("专服只为成功落位的方材结算"),Receipt==EPlacement::Ready && First>0 &&
                State.GetBuildRevision()==Revision+1 && State.GetHomePieces().Num()==Size+Added &&
                Bag.GetSnapshot().Revision==InventoryVersion+1 &&
                Bag.GetSnapshot().StockCount(2,EGHShape::Cube)==Before-Added)) return false;
            for (int32 I=Size; I<Size+Added; ++I)
            {
                const auto& P = State.GetHomePieces()[I];
                if (!Test.TestTrue(TEXT("成功件的身份、接地和碰撞都已发布"),
                    P.Id==First+I-Size && P.Fixed() && P.GroundModule() && P.Contacts && P.Body.IsValid() &&
                    P.Pose().Equals(Plan.Added[I-Size].Pose(),.01))) return false;
            }
            return true;
        };
        if (!Platform(480.)) return false;
        const int32 FootIndex = State.GetHomePieces().Num();
        if (!Count(EGHBuildPattern::Line,5,1,1,5,0,0,false) ||
            !Count(EGHBuildPattern::Plane,3,4,1,12,0,0,false) ||
            !Count(EGHBuildPattern::Volume,2,2,3,12,0,0,false)) return false;
        Box(FVector(20.,0.,10.),FVector(3.),false);
        Box(FVector(40.,60.,10.),FVector(3.),false);
        // 第一处障碍挡底层一个位置。其上两件即使旁边有杆，也不能沿用未生成的地脚。
        if (!Count(EGHBuildPattern::Volume,2,2,3,9,3,0,false) ||
            !Count(EGHBuildPattern::Plane,3,4,1,10,2,0,true)) return false;
        if (!Platform(-650.)) return false;
        if (!Count(EGHBuildPattern::Plane,10,10,1,60,0,40,true)) return false;
        UE_LOG(LogTemp,Display,TEXT("ServerStockBatch OK line=5 plane=12 volume=12 skipped=2 blockedPaid=10 unsupported=2 shortage=40 shortagePaid=60 cancel=0"));

        // 瞄准石方块的顶面，把四米石杆的末端对齐中心，真实搭接 10 × 20 cm。
        // 按默认弯矩和 1.95 m 力臂，接面能承受约 4.62 kN。一根 3.14 kN 安全，两根会断开。
        Materials[GH::Inventory::Stone] = 40;
        if (!Test.TestTrue(TEXT("备齐悬臂用石材"),
            Bag.ApplyMaterials(Materials,Bag.GetSnapshot().Revision,Error))) return false;
        Supply = Bag.GetSnapshot();
        if (!Test.TestTrue(TEXT("批量加工两根四米石方"),Supply.PlanStockCraft(2,EGHShape::Rod4,2) &&
            Bag.CommitSnapshot(MoveTemp(Supply),Bag.GetSnapshot().Revision,Bag.GetSnapshot().Layout.Version) &&
            Bag.GetSnapshot().StockCount(2,EGHShape::Rod4)==2)) return false;
        FGHBuildRequest Intent,Actual;
        const auto& Foot = State.GetHomePieces()[FootIndex];
        const int32 FootId = Foot.Id;
        Intent.Eye = Foot.Pose().TransformPosition(FVector(0.,0.,180.));
        Intent.Aim = -Foot.Pose().GetUnitAxis(EAxis::Z);
        Intent.Spec.Material = 2;
        Intent.Spec.Shape = EGHShape::Rod4;
        Intent.FaceOffset = FIntPoint(-200,0);
        Intent.Turns = 8;
        FConstructionPlan Plan;
        if (!Test.TestTrue(TEXT("同一支点先试放单根，未超载"),
            Pawn.PreviewStock(Intent,Plan,Actual)==EPlacement::Ready && Actual.TargetId==FootId &&
            !Plan.bRisk && Plan.Added.Num()==1 && Plan.Added[0].HostId==FootId)) return false;
        Intent.Pattern = EGHBuildPattern::Volume;
        Intent.EndAim = Intent.Aim;
        Intent.Layers = 2;
        const int32 Version = State.GetBuildRevision();
        const int32 StockRevision = Bag.GetSnapshot().Revision;
        const int32 Start = State.GetHomePieces().Num();
        if (!Test.TestTrue(TEXT("两根叠放预警但允许提交，试算不扣料"),
            Pawn.PreviewStock(Intent,Plan,Actual)==EPlacement::Ready && Plan.bRisk && Plan.Problem &&
            Plan.Added.Num()==2 && Plan.Cost.Required(GH::Stock::Index(2,EGHShape::Rod4))==2 &&
            State.GetBuildRevision()==Version && StockRevision==Bag.GetSnapshot().Revision)) return false;
        int32 First = 0;
        if (!Test.TestTrue(TEXT("超载提交只发布一次，按两根实扣"),
            AGHPlanetCharacter::BuildAuthority.Execute(Pawn,Actual,First)==EPlacement::Ready &&
            First==Plan.Added[0].Id && State.GetBuildRevision()==Version+1 &&
            State.GetHomePieces().Num()==Start+2 && Bag.GetSnapshot().Revision==StockRevision+1 &&
            Bag.GetSnapshot().StockCount(2,EGHShape::Rod4)==0)) return false;
        const auto& Parts = State.GetHomePieces();
        const auto* Group = State.GetHomeScene()->FindDebris(First);
        if (!Test.TestTrue(TEXT("根部断裂，地脚留在原位而两杆一起进入物理场景"),
            Parts[FootIndex].Fixed() && Parts[Start].BrokenSupports.Contains(FootId) &&
            Parts[Start].GroupId==First && Parts[Start+1].GroupId==First &&
            Group && Group->IsActiveGroup() && Group->GetMembers().Num()==2)) return false;
        int32 Replay = 0;
        if (!Test.TestTrue(TEXT("重放超载请求不能再扣费或创建残件"),
            AGHPlanetCharacter::BuildAuthority.Execute(Pawn,Actual,Replay)!=EPlacement::Ready &&
            !Replay && State.GetBuildRevision()==Version+1 && Bag.GetSnapshot().Revision==StockRevision+1 &&
            State.GetHomeScene()->FindDebris(First)==Group)) return false;
        UE_LOG(LogTemp,Display,TEXT("ServerStockOverload OK stable=1 risk=2 paid=2 groups=1 members=2 replay=0"));
        return VerifyStockDismantle(Test,State,Bag,Start-1,Remove);
    }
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
    const auto SavedGrid = MoveTemp(State->BuildingGrid);
    const auto SavedSamples = MoveTemp(State->AssemblySamples);
    const auto SavedSnapshot = MoveTemp(State->BuildSnapshot);
    const auto SavedHistory = MakeShared<TArray<TSharedPtr<const GH::Building::FBuildingBatch>>>();
    for (auto& Delta : State->BuildHistory) SavedHistory->Add(MoveTemp(Delta));
    const int32 SavedRevision = State->BuildRevision;
    const int32 SavedTerrainRevision = State->TerrainRevision;
    const auto SavedCRC = State->InitialSurfaceCRC;
    State->BuildRevision = State->TerrainRevision = 0;
    const auto Restore = [State, SavedTerrain, SavedPieces, SavedBuildings, SavedHistory, SavedRevision,
        SavedTerrainRevision, SavedCRC, SavedGrid, SavedSamples, SavedSnapshot]
    {
        State->CloseHome();
        State->InitialSurfaceCRC = SavedCRC;
        State->HomeTerrain = SavedTerrain;
        State->HomePieces = SavedPieces;
        State->Buildings = SavedBuildings;
        State->BuildingGrid = SavedGrid;
        State->AssemblySamples = SavedSamples;
        State->BuildSnapshot = SavedSnapshot;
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
            auto Supply = Bag->GetSnapshot();
            const int32 Initial = Supply.StockCount(1,EGHShape::Cube);
            if (!TestTrue(TEXT("用开局木材加工两块方材"), Supply.PlanStockCraft(1,EGHShape::Cube,2) &&
                Bag->CommitSnapshot(MoveTemp(Supply),Bag->GetSnapshot().Revision,Bag->GetSnapshot().Layout.Version))) return true;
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
                const int32 PaidRevision = Stock.Revision;
                FAmounts Full{};
                Full[Soil] = Resources[Soil].Capacity;
                FText Error;
                TestTrue(TEXT("准备满背包"), Bag->ApplyMaterials(Full, PaidRevision, Error));
                TestTrue(TEXT("满背包拒绝整次挖掘"), Walker->EditTerrain(ETool::Dig, Eye, Aim).IsEmpty() &&
                    State->HomeTerrain->GetChanges().IsEmpty() && Stock.Revision == PaidRevision + 1 && Stock.Quantity(Stone) == 0);
                Full[Soil] *= -1;
                TestFalse(TEXT("拒绝过期扣料请求"), Bag->ApplyMaterials(Full, PaidRevision, Error));
                TestTrue(TEXT("归还测试材料"), Bag->ApplyMaterials(Full, PaidRevision + 1, Error));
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
                TestTrue(TEXT("挖掘成功后采集到泥土"), Stock.Revision == PaidRevision + 3 && Stock.Quantity(Soil) > 0);
                const auto Result = Walker->TraceBrush(ETool::Dig, Eye, Aim, After);
                TestTrue(TEXT("同帧碰撞反映挖掘结果"), Result == EBrushResult::Miss || After.Distance > Before.Distance + 100);
            }
            FGHBuildRequest Input, Quote;
            Input.Eye = Eye;
            Input.Spec.Material = 1;
            Input.Spec.Shape = EGHShape::Cube;
            FConstructionPlan Plan;
            int32 Id = 0;
            const auto& Authority = AGHPlanetCharacter::BuildAuthority;
            if (!TestTrue(TEXT("权威入口已注册"),Authority.IsBound())) return true;
            for (int32 Angle = 0; Angle < 360 && !Id; Angle += 15)
            {
                Input.Aim = Aim.RotateAngleAxis(Angle,Up);
                if (Walker->PreviewStock(Input,Plan,Quote)!=EPlacement::Ready) continue;
                auto Forged = Quote;
                Forged.Kind = uint8(EPart::None);
                int32 FakeId = 0;
                TestTrue(TEXT("篡改构件类型被拒且未计费"),Authority.Execute(*Walker,Forged,FakeId)!=EPlacement::Ready &&
                    !FakeId && State->HomePieces.IsEmpty() && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+2);
                if (!TestTrue(TEXT("单件预览应只有一个落位"),Plan.Added.Num()==1)) return true;
                // 两根方材沿同一斜切面拼合。用第二件创建失败和扣费失败分别验证整笔回滚。
                auto Low = Plan.Added[0];
                auto High = Low;
                Low.Spec.Shape = EGHShape::Rod1;
                Low.Spec.EndCm = 80.;
                Low.Spec.EndSlope = FVector2D(.5,0.);
                Low.LocalCm.Z = 40;
                High.Id = Low.Id+1;
                High.Spec.Shape = EGHShape::Rod1;
                High.Spec.StartSlope = Low.Spec.EndSlope;
                High.Spec.EndCm = 80.;
                High.LocalCm.Z = 120;
                High.HostId = Low.Id;
                TArray<FPiece> Trial{Low,High};
                const auto Baseline = State->BuildRevision;
                for (const bool bFailShape : {true,false})
                {
                    TGuardValue<int32> Failure(Scene->FailBlueprintPart,bFailShape ? 1 : INDEX_NONE);
                    bool bCostCalled = false;
                    const auto Pay = [&]()
                    {
                        bCostCalled = true;
                        TInlineComponentArray<UGHBuildingBox*> Staged;
                        Scene->GetComponents(Staged);
                        TestTrue(TEXT("扣费前两件斜切碰撞已就绪且尚未响应射线"),
                            Staged.Num()==2 && Staged[0]->GetBodySetup() && Staged[1]->GetBodySetup() &&
                            Staged[0]->GetBodySetup()->AggGeom.ConvexElems.Num()==1 &&
                            Staged[1]->GetBodySetup()->AggGeom.ConvexElems.Num()==1 &&
                            Staged[0]->GetCollisionResponseToChannel(ECC_Visibility)==ECR_Ignore &&
                            Staged[1]->GetCollisionResponseToChannel(ECC_Visibility)==ECR_Ignore);
                        // 直接查询暂存凸体，外包盒伸出的空角不可挡住射线。
                        for (auto* Box : Staged)
                        {
                            FHitResult Cut;
                            const auto Transform = Box->GetComponentTransform();
                            const double Sign = Transform.GetLocation().Equals(Low.Pose().GetLocation(),.01) ? 1. : -1.;
                            const auto From = Transform.TransformPosition(FVector(-8.*Sign,0.,55.*Sign));
                            const auto To = Transform.TransformPosition(FVector(-8.*Sign,0.,25.*Sign));
                            TestTrue(TEXT("斜端射线命中真实切面"),Box->LineTraceComponent(Cut,From,To,
                                FCollisionQueryParams(SCENE_QUERY_STAT(StockBevel),false)) &&
                                FMath::IsNearlyEqual(Cut.Distance,19.,.25));
                        }
                        return false;
                    };
                    const bool bApplied = Scene->CommitConstruction(Trial,Pay);
                    TInlineComponentArray<UGHBuildingBox*> Remains;
                    Scene->GetComponents(Remains);
                    if (!TestTrue(bFailShape ? TEXT("创建第二件失败回滚第一件且不扣款") :
                        TEXT("拒付后没有残留碰撞、版本或余额变化"),!bApplied && bCostCalled != bFailShape &&
                        Remains.IsEmpty() && State->HomePieces.IsEmpty() && State->BuildRevision==Baseline &&
                        Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+2)) return true;
                }
                if (Authority.Execute(*Walker,Quote,Id)!=EPlacement::Ready) Id=0;
            }
            if (!TestTrue(TEXT("实扣一根且立即有碰撞"),Id && State->HomePieces.Num()==1 &&
                State->HomePieces[0].Body.IsValid() && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+1)) return true;
            int32 Second = 0;
            TestTrue(TEXT("重放不能再扣一次"),Authority.Execute(*Walker,Quote,Second)!=EPlacement::Ready &&
                !Second && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+1);
            // 斜射线瞄准顶面。射向中心容易先命中侧面，使第二件恰与起伏地表相交。
            const auto FirstPose = State->HomePieces[0].Pose();
            const auto Top = FirstPose.TransformPosition(FVector(0.,0.,10.));
            Input.Eye = FirstPose.TransformPosition(FVector(-40.,0.,110.));
            Input.Aim = (Top-Input.Eye).GetSafeNormal();
            if (!TestTrue(TEXT("沿首件顶面添加第二件"),Walker->PreviewStock(Input,Plan,Quote)==EPlacement::Ready &&
                Quote.TargetId == Id && Authority.Execute(*Walker,Quote,Second)==EPlacement::Ready && Second>Id &&
                Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial &&
                State->HomePieces[1].Pose().GetLocation().Equals(FirstPose.TransformPosition(FVector(0.,0.,20.)),.01)))
                return true;
            auto Pending = State->HomePieces;
            const int32 Floor = 0;
            Pending[Floor].Contacts = 0;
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
            if (!TestTrue(TEXT("两根失去支承的方材一起移交"), State->ResolveSupports(Pending, {Floor}))) return true;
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
                {
                    auto* Bag = Visitor->FindComponentByClass<UGHInventoryComponent>();
                    if (TestNotNull(TEXT("重开后玩家库存存在"),Bag))
                        TestTrue(TEXT("服务端方材线面体建造"),GH::Building::VerifyStockBatch(*this,*State,*Walker,*Bag,
                            [&](const GH::Building::FPiece& Target,TFunctionRef<bool()> Charge)
                            { return State->Dismantle(Target,Charge); }));
                }
                State->CloseHome();
                Visitor->Destroy();
            }
        }
        return Restore();
    }));
    return true;
}
#endif
