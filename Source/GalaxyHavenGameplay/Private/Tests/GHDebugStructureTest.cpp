#include "Building/GHBlockMaterial.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "Building/GHBlueprintTypes.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugStructureTest, "GalaxyHaven.Debug.Structure",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugStructureTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using P = EGHParam;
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
    TestTrue(TEXT("非整档角度整批拒绝，旧朝向和版本不受影响"),
        !Apply({{P::FoundationTurn,45},{P::WallTurn,135}}).Ok() &&
        !Apply({{P::FoundationTurn,20}}).Ok() &&
        Store->Get(P::FoundationTurn) == 15. && Store->Get(P::WallTurn) == 90. &&
        Store->Revision(P::SnapEnter) == 0);
    TestTrue(TEXT("上下限合法，仅试算不修改步长"),
        Apply({{P::FoundationTurn,180},{P::WallTurn,180},{P::DecorTurn,15}},true).Ok() &&
        Store->Get(P::WallTurn) == 90. && Store->Revision(P::SnapEnter) == 0);

    auto& Pieces = State->HomePieces;
    Pieces.SetNum(2);
    Pieces[0].Id = Pieces[0].FloorId = 1;
    auto& Part = Pieces[1];
    Part.Id = 2;
    Part.FloorId = 1;
    Part.Kind = EPart::Block;
    const int64 Cell = Block::Index({0,0,0});
    Block::Append(Part.Cells, Cell, Block::Wood);
    const auto Original = Part.Cells;
    const int32 Revision = State->GetBuildRevision();
    TestTrue(TEXT("默认地基可承载"), DetachedGroups(Pieces,1).IsEmpty());
    const auto Unsafe = Apply({{P::CapacityScale,.01},{P::WoodMaxHP,40}});
    TestTrue(TEXT("拒绝使既有建筑坍塌的批次"), !Unsafe.Ok() && Unsafe.Detail.Contains(TEXT("失稳")));
    TestTrue(TEXT("拒绝后参数、版本和现场不变"), Store->Get(P::CapacityScale) == 1. &&
        Store->Get(P::WoodMaxHP) == 20. && !Store->Revision(P::SnapEnter) && Part.Fixed() &&
        Part.Cells == Original && State->GetBuildRevision() == Revision);

    TestTrue(TEXT("无损试算"), Apply({{P::CapacityScale,2},{P::WoodMaxHP,40}}, true).Ok());
    TestEqual(TEXT("试算不写"), Store->Get(P::CapacityScale), 1.);
    TestTrue(TEXT("无损调整整批生效"), Apply({{P::CapacityScale,2},{P::WoodMaxHP,40}}).Ok());
    TestEqual(TEXT("旧选位预览失效"), Store->Revision(P::SnapEnter), 1);
    if (GH::Debug::Enabled())
    {
        TestEqual(TEXT("当前世界承载倍率"), CapacityScale(*World), 2.);
        TestEqual(TEXT("未损木块按新上限承受首发"),
            Block::RemainingHP(Block::Wood, Block::MaxHP(Block::Wood,World), 12, World), 30);
        TestEqual(TEXT("纯规则保留默认耐久"), Block::MaxHP(Block::Wood), 20);
    }
    State->BlockDamage.FindOrAdd(1).Add(Cell,30);
    const auto Damaged = Apply({{P::WoodMaxHP,0,true},{P::CapacityScale,1.5}});
    TestTrue(TEXT("受损格阻止耐久复位，保留血量和同批承载"), !Damaged.Ok() &&
        Damaged.Detail.Contains(TEXT("受损")) && Store->Revision(P::SnapEnter) == 1 &&
        State->BlockDamage.FindChecked(1).FindChecked(Cell) == 30 && Store->Get(P::CapacityScale) == 2.);
    TestTrue(TEXT("木材受损不阻止矿石调整"), Apply({{P::StoneMaxHP,45}}).Ok());
    if (GH::Debug::Enabled())
        TestEqual(TEXT("铜矿与石材共用新耐久"), Block::MaxHP(Block::Copper,World), 45);
    State->BlockDamage.Reset();

    // 只有底部一格传力。101 格木材约 3.96 kN，在 3 与 6 kN 两档容量之间。
    for (int32 Y = 1; Y <= 25; ++Y)
        for (int32 X = 0; X < 4; ++X)
            Block::Append(Part.Cells, Block::Index({X,Y,0}), Block::Wood);
    const double Scale = Store->Get(P::CapacityScale);
    TestTrue(TEXT("试放与拆分对新承载一致"), Failures(Pieces,Part.Floor,nullptr,Scale).IsEmpty() &&
        DetachedGroups(Pieces,1,{},Scale).IsEmpty());
    TestTrue(TEXT("默认倍率下试放与拆分都认定超载"), !Failures(Pieces,Part.Floor).IsEmpty() &&
        !DetachedGroups(Pieces,1).IsEmpty());
    TestFalse(TEXT("恢复基线同样需要预检"), Apply({{P::CapacityScale,0,true}}).Ok());
    Part.Cells = Original;
    TestTrue(TEXT("解除风险后整体复位"),
        Apply({{P::CapacityScale,0,true},{P::WoodMaxHP,0,true},{P::StoneMaxHP,0,true}}).Ok());
    TestTrue(TEXT("复位不重建星图或建筑"), State->GetBuildRevision() == Revision && Part.Fixed() &&
        Part.Cells == Original && Store->Get(P::CapacityScale) == 1. && Store->Get(P::WoodMaxHP) == 20. &&
        Store->Get(P::StoneMaxHP) == 30.);
    Pieces = BlueprintPreset(0).Parts;
    Pieces[1].Slot = 4;
    Pieces[2].Slot = 6;
    auto& Upper = Pieces.AddDefaulted_GetRef();
    Upper.Id = 5;
    Upper.Kind = EPart::Post;
    Upper.Slot = 5;
    Upper.Level = 1;
    Upper.FloorId = 1;
    Upper.HostId = 4;
    TestTrue(TEXT("楼板偏载调整必须复核既有建筑"), !Apply({{P::DeckMargin, 39}}).Ok() &&
        Store->Get(P::DeckMargin) == 40 && Apply({{P::DeckMargin, 45}}).Ok() &&
        Store->Get(P::DeckMargin) == 45 && State->GetBuildRevision() == Revision);
    return true;
}
#endif
