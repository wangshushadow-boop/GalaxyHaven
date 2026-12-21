#include "Building/GHBlockGrid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockGeometry.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBlockShellProbe.h"
#include "Misc/AutomationTest.h"

namespace GH::Building::Block::ShellTest
{
    static bool CheckSources(FAutomationTestBase& Test)
    {
        // 第一片不在射程内。异地基和残件都与桥心同格，只有最后一片会被击穿。
        const FIntVector Origin(0,0,0);
        const int64 Middle = Index(Origin), Outside = Index({0,0,4});
        TArray<FPiece> Parts;
        Parts.SetNum(6);
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            Parts[I].Id = I+1;
            Parts[I].FloorId = (I == 2 || I == 3) ? 3 : 1;
            Parts[I].Kind = Parts[I].Id == Parts[I].FloorId ? EPart::Foundation : EPart::Block;
        }
        Append(Parts[1].Cells,Outside,Stone);
        Append(Parts[3].Cells,Middle,Copper);
        Parts[4].GroupId = 5;
        Append(Parts[4].Cells,Middle,Stone);
        TArray<uint8> Left, Right, Hits;
        for (int32 X = -2; X <= 2; ++X)
        {
            Append(Parts[5].Cells,Middle+X,Wood);
            Append(X < 0 ? Left : X > 0 ? Right : Hits,Middle+X,Wood);
        }
        const TMap<int64,int32> Previous{{Outside,7},{Middle,10}};
        FResult Result;
        const auto Matches = [&]()
        {
            const auto& Pending = Result.Edit.Pending;
            return Result.Hits == Hits && Result.Scars.Num() == 1 && Result.Scars.FindRef(Outside) == 7 &&
                Result.LocalToWorld == TArray<int32>{0,1,5,6} && Result.Edit.Changed == TArray<int32>{2,3} &&
                Pending.Num() == 4 && Pending[1].Id == 2 && Pending[1].Cells == Parts[1].Cells && Pending[1].Fixed() &&
                Pending[2].Id == 6 && Pending[2].Cells == Left && Pending[3].Id == 7 && Pending[3].Cells == Right &&
                Result.Changes.Num() == 1 && Result.Changes[0].Index == Middle;
        };
        if (!Test.TestTrue(TEXT("只重分命中片，保留另一片编号、旧伤和非连续索引"),
            PlanShot(Parts,Origin,0.,12,Previous,Result) && Matches())) return false;

        // 对照保留的稀疏入口，两条路径都要清除中格旧伤，按最小格号排列剩余片。
        auto Sparse = Parts[5].Cells;
        Sparse.Append(Parts[1].Cells);
        auto Scars = Previous;
        TArray<FChange> Changes;
        TArray<TArray<uint8>> Pieces;
        if (!Test.TestTrue(TEXT("稀疏和密集入口炮击结果一致"),
            PlanShell(Sparse,Hits,12,Scars,Changes,Pieces) && Scars.OrderIndependentCompareEqual(Result.Scars) &&
            Changes.Num() == 1 && Changes[0].Index == Middle && Changes[0].Before == Result.Changes[0].Before &&
            Changes[0].After == Result.Changes[0].After && Pieces == TArray<TArray<uint8>>{Left,Right,Parts[1].Cells}))
            return false;

        const auto Rejected = [&]()
        {
            return !PlanShot(Parts,Origin,0.,12,Previous,Result) && Matches();
        };
        Parts[5].Id = MAX_int32;
        if (!Test.TestTrue(TEXT("分片新编号耗尽时保留上次结果"),Rejected())) return false;
        Parts[5].Id = 6;
        Parts[4].GroupId = 0;
        Parts[4].Cells = Parts[1].Cells;
        if (!Test.TestTrue(TEXT("拒绝射程外重复格"),Rejected())) return false;
        Parts[4].Cells = {0};
        if (!Test.TestTrue(TEXT("拒绝不完整的格记录"),Rejected())) return false;
        Parts[4].Cells.Reset();
        Append(Parts[4].Cells,SectionCells,Wood);
        return Test.TestTrue(TEXT("拒绝超出地基的格号"),Rejected());
    }

    static bool Measure(FAutomationTestBase& Test, const TCHAR* Name, int32 HalfLength, int32 CenterHP, int32 Y = 0)
    {
        // 满地基击中顶面，条形试件击中中点。混材两组只改变中心格已有耐久。
        const FIntVector Origin(0, HalfLength ? Y : 95, 0);
        const int64 Middle = Index(Origin);
        const bool bPierced = CenterHP == 10;
        TArray<FPiece> Parts;
        Parts.SetNum(2);
        Parts[0].Id = Parts[0].FloorId = Parts[1].FloorId = 1;
        Parts[1].Id = 2;
        Parts[1].Kind = EPart::Block;
        TArray<uint8> Hits, Left, Right;
        TMap<int64,int32> Previous, ExpectedHP;
        if (CenterHP) Previous.Add(Middle, CenterHP);
        for (int32 S = 0; S < 6; ++S)
        for (int64 I = SectionStart(S); I < SectionStart(S) + SectionCells; ++I)
        {
            const auto P = Coord(I);
            if (HalfLength && (P.Y != Y || P.Z || FMath::Abs(P.X) > HalfLength)) continue;
            const uint8 Material = CenterHP && FMath::Abs(P.X) == 1 ? Stone : Wood;
            Append(Parts[1].Cells,I,Material);
            if (bPierced && I != Middle) Append(I < Middle ? Left : Right,I,Material);
            const auto D = P - Origin;
            if (FMath::Abs(D.X) + FMath::Abs(D.Y) + FMath::Abs(D.Z) > 1) continue;
            Append(Hits,I,Material);
            // 半径一格，威力 12。石材扣 6，木材扣 10，击穿时清除旧伤。
            const int32 HP = Material == Stone ? 24 : I == Middle && CenterHP ? CenterHP-10 : 10;
            if (HP) ExpectedHP.Add(I,HP);
        }
        const auto Matches = [&](const FResult& Result)
        {
            const auto& Pending = Result.Edit.Pending;
            if (Result.Hits != Hits || !Result.Scars.OrderIndependentCompareEqual(ExpectedHP) ||
                Pending.Num() != (bPierced ? 3 : 2) || Pending[0].Id != 1 || Pending[1].Id != 2 ||
                !Pending[1].Fixed()) return false;
            if (!bPierced) return Result.Changes.IsEmpty() && Result.Edit.Changed.IsEmpty() &&
                Result.LocalToWorld == TArray<int32>{0,1} && Pending[1].Cells == Parts[1].Cells;
            return Result.Changes.Num() == 1 && Result.Changes[0].Index == Middle &&
                Result.Changes[0].Before == Wood && !Result.Changes[0].After &&
                Result.Edit.Changed == TArray<int32>{1,2} && Result.LocalToWorld == TArray<int32>{0,1,2} &&
                Pending[1].Cells == Left && Pending[2].Id == 3 && Pending[2].FloorId == 1 &&
                Pending[2].Fixed() && Pending[2].Cells == Right;
        };

        // 容量采样与计时分开。选格的材料表移入分片阶段，共享缓冲只计一次。
        FBuffers Bytes;
        FResult First;
        {
            TGuardValue<FBuffers*> Guard(Capture, &Bytes);
            if (!Test.TestTrue(TEXT("炮击命中格、耐久和分片编号正确"),
                PlanShot(Parts,Origin,Size,12,Previous,First) && Matches(First))) return false;
        }
        if (!Test.TestTrue(TEXT("炮击直接修改选格表，无第二份材料、稀疏中转或解码副本"),
            Bytes.Selection >= size_t(HalfLength ? SectionCells : SectionCells * 6) * sizeof(uint32) &&
            (!HalfLength || FMath::Max(Bytes.Selection, Bytes.Owner) < 2 * SectionCells * sizeof(uint32)) &&
            Bytes.Owner && !Bytes.Decoded && !Bytes.Materials && !Bytes.Sparse))
            return false;
        TArray<double> Samples;
        for (int32 Trial = -8; Trial < 101; ++Trial)
        {
            FResult Result;
            const uint64 Start = FPlatformTime::Cycles64();
            const bool bOk = PlanShot(Parts,Origin,Size,12,Previous,Result);
            const uint64 End = FPlatformTime::Cycles64();
            if (!bOk || !Matches(Result))
            {
                Test.AddError(FString::Printf(TEXT("炮击规划不一致，样本 %s 第 %d 次"), Name, Trial));
                return false;
            }
            if (Trial >= 0) Samples.Add(FPlatformTime::ToSeconds64(End-Start) * 1e6);
        }
        Samples.Sort();
        const auto TotalBytes = Bytes.Selection + Bytes.Owner + Bytes.Materials + Bytes.Sparse + Bytes.Decoded;
        Test.AddInfo(FString::Printf(TEXT("BlockShellScale case=%s solids=%d hits=%d removed=%d scars=%d pieces=%d ")
            TEXT("samples=101 planUsP50=%.2f planUsP95=%.2f conversionBytes=%llu ")
            TEXT("selection=%llu owner=%llu materials=%llu sparse=%llu decoded=%llu"),
            Name,Parts[1].Cells.Num()/Stride,Hits.Num()/Stride,First.Changes.Num(),First.Scars.Num(),First.Edit.Pending.Num()-1,
            Samples[50],Samples[95],uint64(TotalBytes),uint64(Bytes.Selection),uint64(Bytes.Owner),
            uint64(Bytes.Materials),uint64(Bytes.Sparse),uint64(Bytes.Decoded)));

        // 同一地基的重复格必须拒绝。残件拥有相同的旧格号时不应参与静态选格。
        if (!bPierced)
        {
            auto& Other = Parts.AddDefaulted_GetRef();
            Other.Id = 3;
            Other.FloorId = 1;
            Other.Kind = EPart::Block;
            Append(Other.Cells,Middle,Stone);
            if (!Test.TestTrue(TEXT("重复占格拒绝且保留上次规划"),
                !PlanShot(Parts,Origin,Size,12,Previous,First) && Matches(First))) return false;
            Other.GroupId = Other.Id;
            if (!Test.TestTrue(TEXT("跳过已脱落的同格残件"),
                PlanShot(Parts,Origin,Size,12,Previous,First) && Matches(First))) return false;
        }
        return true;
    }
}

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
        for (int32 S = 0; S < 2; ++S)
        for (int64 I = B::SectionStart(S); I < B::SectionStart(S) + B::SectionCells; ++I)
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
        if (!TestTrue(TEXT("目标格位于顶层碰撞盒"), Box && Solid.Num()/B::Stride == (bChecker ? 5000 : 10000) &&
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
                int32(bChecker),FloorCount,FloorCount*Solid.Num()/B::Stride,uint64(GridBytes),Boxes.Num(),
                PickNs[50],PickNs[95],EditUs[50],EditUs[95]));

            // 复用服务端按地基和格号记录受伤 HP 的数据布局，区分 0.01% 与 50% 受损。
            // GetAllocatedSize 统计容器的已分配内存，非进程峰值或网络流量。
            if (bChecker) continue;
            for (int32 DamagedPerFloor : {1,5000})
            {
                TMap<int32,TMap<int64,int32>> Damage;
                const int32 HP = B::RemainingHP(B::Wood,B::MaxHP(B::Wood),12);
                for (int32 I = 0; I < FloorCount; ++I)
                {
                    auto& Damaged = Damage.FindOrAdd(I+1);
                    for (int32 J = 0; J < DamagedPerFloor; ++J)
                        Damaged.Add(B::KeyAt(Floors[I],J*2*B::Stride),HP);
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
    return B::ShellTest::CheckSources(*this) &&
        B::ShellTest::Measure(*this,TEXT("Sparse"),2,0) &&
        B::ShellTest::Measure(*this,TEXT("Full"),0,0) &&
        B::ShellTest::Measure(*this,TEXT("Scar"),8,11) &&
        B::ShellTest::Measure(*this,TEXT("Pierce"),8,10) &&
        B::ShellTest::Measure(*this,TEXT("PierceTop"),8,10,95);
}
#endif
