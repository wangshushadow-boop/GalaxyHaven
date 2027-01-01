#include "Building/GHBlockMaterial.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "Data/GHDataTables.h"
#include "Building/GHBlueprintTypes.h"
#include "Building/GHBuildPreview.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugStructureTest, "GalaxyHaven.Debug.Structure",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugStructureTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using P = EGHParam;
    const FString Settings = TEXT("[Tuning]\nBuilding.ReachCm=21000\nBuilding.MovePixels=7\n");
    TestTrue(TEXT("合法的建造设置可以载入"),
        GH::Data::ValidateProjectCapacity(Settings + TEXT("Building.SnapEnterCm=12\nBuilding.SnapExitCm=16\n")).IsEmpty());
    TestTrue(TEXT("分件转角与其他未知键一样拒绝整份设置"),
        !GH::Data::ValidateProjectCapacity(Settings + TEXT("Building.DecorTurnDeg=60\n")).IsEmpty() &&
        !GH::Data::ValidateProjectCapacity(Settings + TEXT("Building.Unknown=60\n")).IsEmpty());
    TestTrue(TEXT("拒绝越界的施工半径"),
        !GH::Data::ValidateProjectCapacity(Settings + TEXT("Building.ReachCm=0\n")).IsEmpty());
    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* State = World->SpawnActor<AGHGalaxyGameState>();
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (!TestTrue(TEXT("独立结构世界"), State && Store)) return false;
    World->SetGameState(State);
    const auto Apply = [&](TArray<FGHDebugChange> Changes, bool bPreview = false)
    {
        FGHDebugBatch Batch;
        Batch.Base = Store->Revision(P::SnapEnter);
        Batch.Changes = MoveTemp(Changes);
        return Store->Apply(Batch, false, bPreview);
    };
    TestTrue(TEXT("非法接触容差与反向吸附整批拒绝，不改变世界和版本"),
        !Apply({{P::SnapEnter,21},{P::SnapExit,18}}).Ok() &&
        !Apply({{P::SnapExit,22},{P::Skin,1.1}}).Ok() &&
        Store->Get(P::SnapEnter) == 10. && Store->Get(P::SnapExit) == 15. &&
        Store->Get(P::Skin) == .5 && Store->Revision(P::SnapEnter) == 0);
    TestTrue(TEXT("上下限合法，仅试算不修改容差与吸附"),
        Apply({{P::SnapEnter,12},{P::SnapExit,16},{P::Skin,1}},true).Ok() &&
        Store->Get(P::SnapEnter) == 10. && Store->Get(P::Skin) == .5 && Store->Revision(P::SnapEnter) == 0);

    auto& Pieces = State->Planet().Structures().HomePieces;
    Pieces.SetNum(2);
    auto& Base = Pieces[0];
    Base.Id = Base.FloorId = 1;
    Base.Kind = EPart::Module;
    Base.Spec.Shape = EGHShape::Cube;
    Base.Spec.Material = 1;
    Base.LocalCm.Z = 10;
    Base.Contacts = 1;
    auto& Part = Pieces[1];
    Part.Id = 2;
    Part.FloorId = Part.HostId = 1;
    Part.Kind = EPart::Module;
    Part.Spec.Shape = EGHShape::Rod4;
    Part.Spec.Material = 1;
    Part.LocalCm.Z = 220;
    const auto Original = Part.Spec;
    const int32 Revision = State->Planet().Structures().Revision();
    TestTrue(TEXT("默认地基可承载"), DetachedGroups(Pieces,1).IsEmpty());
    const auto Unsafe = Apply({{P::CapacityScale,.01},{P::WoodMaxHP,40}});
    TestTrue(TEXT("拒绝使既有建筑坍塌的批次"), !Unsafe.Ok() && Unsafe.Detail.Contains(TEXT("失稳")));
    TestTrue(TEXT("拒绝后参数、版本和现场不变"), Store->Get(P::CapacityScale) == 20. &&
        Store->Get(P::WoodMaxHP) == 20. && !Store->Revision(P::SnapEnter) && Part.Fixed() &&
        Part.Spec == Original && State->Planet().Structures().Revision() == Revision);

    TestTrue(TEXT("无损试算"), Apply({{P::CapacityScale,10},{P::WoodMaxHP,40}}, true).Ok());
    TestEqual(TEXT("试算不写"), Store->Get(P::CapacityScale), 20.);
    TestTrue(TEXT("无损调整整批生效"), Apply({{P::CapacityScale,10},{P::WoodMaxHP,40}}).Ok());
    TestEqual(TEXT("旧选位预览失效"), Store->Revision(P::SnapEnter), 1);
    if (GH::Debug::Enabled())
    {
        TestEqual(TEXT("当前世界承载倍率"), CapacityScale(*World), 10.);
        TestEqual(TEXT("未损木块按新上限承受首发"),
            Block::RemainingHP(Block::Wood, Block::MaxHP(Block::Wood,World), 12, World), 30);
        TestEqual(TEXT("纯规则保留默认耐久"), Block::MaxHP(Block::Wood), 20);
    }
    Part.ModuleDamage = 10;
    const auto Damaged = Apply({{P::WoodMaxHP,0,true},{P::CapacityScale,1.5}});
    TestTrue(TEXT("受损格阻止耐久复位，保留血量和同批承载"), !Damaged.Ok() &&
        Damaged.Detail.Contains(TEXT("损伤")) && Store->Revision(P::SnapEnter) == 1 &&
        Part.ModuleDamage == 10 && Store->Get(P::CapacityScale) == 10.);
    TestTrue(TEXT("木材受损不阻止矿石调整"), Apply({{P::StoneMaxHP,45}}).Ok());
    if (GH::Debug::Enabled())
        TestEqual(TEXT("铜矿与石材共用新耐久"), Block::MaxHP(Block::Copper,World), 45);
    Part.ModuleDamage = 0;
    TestTrue(TEXT("解除风险后整体复位"),
        Apply({{P::CapacityScale,0,true},{P::WoodMaxHP,0,true},{P::StoneMaxHP,0,true}}).Ok());
    TestTrue(TEXT("复位不重建星图或建筑"), State->Planet().Structures().Revision() == Revision && Part.Fixed() &&
        Part.Spec == Original && Store->Get(P::CapacityScale) == 20. && Store->Get(P::WoodMaxHP) == 20. &&
        Store->Get(P::StoneMaxHP) == 30.);

    // 射线平行擦过地基方块，只有补射能命中。覆盖调参、候选搜索、投影和首击复核。
    auto* Actor = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("吸附测试实体"), Actor)) return false;
    auto* Box = NewObject<UGHBuildingBox>(Actor);
    Actor->SetRootComponent(Box);
    Box->InitBoxExtent(Base.Extent());
    Box->SetWorldTransform(Base.Pose());
    Box->SetCollisionObjectType(ECC_WorldDynamic);
    Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Box->SetCollisionResponseToAllChannels(ECR_Block);
    Box->RegisterComponent();
    Box->Bind(0);
    Base.Body = Box;
    int32 Target = 0;
    const auto Snap = [&](double Gap)
    {
        FHitResult Hit;
        const FVector Center = Box->GetComponentLocation();
        const FVector Eye = Center + FVector(210., Box->GetUnscaledBoxExtent().Y + Gap, 0.);
        return TrySnapStockSurface(*State, Eye, -FVector::ForwardVector, 300.,
            FCollisionQueryParams::DefaultQueryParam, {Center, 100.}, Target, Hit)
            && Target == Base.Id && Hit.GetComponent() == Box;
    };
    TestTrue(TEXT("默认 10/15 厘米进退，脱离后不能借用退出半径"),
        !Snap(11.) && Snap(9.) && Snap(14.) && !Snap(16.) && !Target && !Snap(14.));
    TestTrue(TEXT("调至 14/20 厘米后下一次选位即生效"),
        Apply({{P::SnapEnter,14},{P::SnapExit,20}}).Ok() &&
        !Snap(15.) && Snap(13.) && Snap(19.) && !Snap(21.) && !Target);
    TestTrue(TEXT("退出半径可以独立调大"),
        Apply({{P::SnapEnter,8},{P::SnapExit,22}}).Ok() && Snap(7.) && Snap(21.) && !Snap(23.));
    TestTrue(TEXT("进入距离归零后清除吸附目标并停止补射"),
        Snap(7.) && Apply({{P::SnapEnter,0}}).Ok() && !Snap(1.) && !Target);
    return true;
}
#endif
