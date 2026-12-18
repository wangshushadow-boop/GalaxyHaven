#include "Building/GHBlockGrid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockGeometry.h"
#include "Building/GHBlockMaterial.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockScaleTest, "GalaxyHaven.GameTools.BlockScale",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockScaleTest::RunTest(const FString&)
{
    namespace B = GH::Building::Block;
    // 固定已命中的地基和碰撞盒。只测盒内判格与单地基改形预演，不包含射线、物理、网络或渲染。
    // 每个样本轮换地基。判格连续计时 64 次后取平均，改形每次都基于未击穿的快照。
    constexpr int32 Batch = 64;
    for (const bool bChecker : {false,true})
    {
        TArray<uint8> Solid;
        for (int32 I = 0; I < B::Count; ++I)
        {
            const auto P = B::Coord(I);
            if (P.Y < 25 && (!bChecker || (P.X+P.Y+P.Z) % 2 == 0)) B::Append(Solid,I,B::Wood);
        }
        const auto Boxes = B::Boxes(Solid);
        const FIntVector Target(0,24,0);
        const FVector Point = B::Center(Target);
        const auto* Box = Boxes.FindByPredicate([Point](const auto& Candidate)
        {
            const auto D = (Point - Candidate.Center).GetAbs();
            return D.X < Candidate.Extent.X && D.Y < Candidate.Extent.Y && D.Z < Candidate.Extent.Z;
        });
        if (!TestTrue(TEXT("目标格位于顶层碰撞盒"), Box && Solid.Num()/2 == (bChecker ? 5000 : 10000) &&
            Boxes.Num() == (bChecker ? 5000 : 8))) return false;
        const FVector Hit = Point + FVector(0,0,10);

        for (int32 FloorCount : {1,10,100})
        {
            // 棋盘格专门测一次分成大量单格的极端情况，不复制到其他地基。
            if (bChecker && FloorCount > 1) break;
            TArray<TArray<uint8>> Floors;
            Floors.Init(Solid,FloorCount);
            SIZE_T GridBytes = Floors.GetAllocatedSize();
            for (const auto& Floor : Floors) GridBytes += Floor.GetAllocatedSize();
            TArray<double> PickNs, EditUs;
            TArray<TArray<uint8>> Pieces;
            TArray<B::FChange> Changes;
            for (int32 Trial = -8; Trial < 101; ++Trial)
            {
                const auto& Cells = Floors[(Trial+8)%FloorCount];
                const uint64 Start = FPlatformTime::Cycles64();
                FIntVector Cell = FIntVector::ZeroValue;
                for (int32 I = 0; I < Batch; ++I)
                    if (!B::PickCell(Cells,Hit,FVector::UpVector,Box->Center,Box->Extent,Cell))
                    {
                        AddError(TEXT("合并碰撞盒未命中顶层格"));
                        return false;
                    }
                const uint64 Picked = FPlatformTime::Cycles64();
                const bool bEdited = B::PlanEdit(Cells,{B::ETool::Erase,0,Cell,Cell},Changes,Pieces);
                const uint64 Edited = FPlatformTime::Cycles64();
                if (Cell != Target || !bEdited || Changes.Num() != 1 || Changes[0].Index != B::Index(Target) ||
                    Pieces.Num() != (bChecker ? 4999 : 1))
                {
                    AddError(TEXT("压测中的命中格、变化或连通片数量错误"));
                    return false;
                }
                if (Trial >= 0)
                {
                    PickNs.Add(FPlatformTime::ToSeconds64(Picked - Start) * 1e9 / Batch);
                    EditUs.Add(FPlatformTime::ToSeconds64(Edited - Picked) * 1e6);
                }
            }
            PickNs.Sort();
            EditUs.Sort();
            AddInfo(FString::Printf(TEXT("BlockScale checker=%d floors=%d solids=%d gridBytes=%llu boxesPerFloor=%d ")
                TEXT("samples=101 pickBatch=64 pickNsP50=%.2f pickNsP95=%.2f editUsP50=%.2f editUsP95=%.2f"),
                int32(bChecker),FloorCount,FloorCount*Solid.Num()/2,uint64(GridBytes),Boxes.Num(),
                PickNs[50],PickNs[95],EditUs[50],EditUs[95]));

            // 复用服务端按地基和格号记录受伤 HP 的数据布局，区分 0.01% 与 50% 受损。
            // GetAllocatedSize 统计容器的已分配内存，非进程峰值或网络流量。
            if (bChecker) continue;
            for (int32 DamagedPerFloor : {1,5000})
            {
                TMap<int32,TMap<int32,int32>> Damage;
                const int32 HP = B::RemainingHP(B::Wood,B::MaxHP(B::Wood),12);
                for (int32 I = 0; I < FloorCount; ++I)
                {
                    auto& Damaged = Damage.FindOrAdd(I+1);
                    for (int32 J = 0; J < DamagedPerFloor; ++J)
                        Damaged.Add(B::KeyAt(Floors[I],J*4),HP);
                }
                SIZE_T HPBytes = Damage.GetAllocatedSize();
                int32 Entries = 0;
                for (const auto& Pair : Damage)
                {
                    HPBytes += Pair.Value.GetAllocatedSize();
                    Entries += Pair.Value.Num();
                }
                TestTrue(TEXT("稀疏表只含受损格"), HP == 10 && Entries == FloorCount*DamagedPerFloor);
                AddInfo(FString::Printf(TEXT("BlockScale solids=%d hpEntries=%d hpAllocatedBytes=%llu"),
                    FloorCount*10000,Entries,uint64(HPBytes)));
            }
        }
    }
    return true;
}
#endif
