#include "Building/GHBuildingReplica.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildPreview.h"
#include "Building/GHModulePlacement.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockReplicaTest,"GalaxyHaven.Building.StockReplica",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockReplicaTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FGHPlacedPart Foot;
    Foot.Id = Foot.FloorId = Foot.Revision = 1;
    Foot.Kind = EPart::Module;
    Foot.Spec.Shape = EGHShape::Rod1;
    Foot.Spec.Material = 1;
    Foot.LocalCm.Z = 50;
    Foot.Contacts = 1;
    Foot.Floor = FTransform(FRotator(12.,-8.,23.),FVector(1245.,654.,231.));
    auto Upper = Foot;
    Upper.Id = 2;
    Upper.HostId = 1;
    Upper.LocalCm.Z = 150;
    Upper.Contacts = 0;
    TArray<FGHPlacedPart> Records;
    int32 Revision = INDEX_NONE;
    if (!TestTrue(TEXT("先收齐两件再按接面检查"),ApplyRecords(Records,Revision,INDEX_NONE,1,{Upper,Foot}) ==
        EApply::Applied && Revision == 1 && Records.Num() == 2)) return false;

    const auto Refuse = [&](FGHPlacedPart Bad)
    {
        const auto Before = Records;
        const int32 Previous = Revision;
        Bad.Revision = Previous+1;
        if (ApplyRecords(Records,Revision,Previous,Bad.Revision,{Bad}) != EApply::NeedSnapshot ||
            Revision != Previous || Records.Num() != Before.Num()) return false;
        for (int32 I = 0; I < Records.Num(); ++I)
            if (!SameRecord(Before[I],Records[I],0.)) return false;
        return true;
    };
    auto Overlap = Upper;
    Overlap.LocalCm.Z -= 1;
    Overlap.Revision = Revision+1;
    auto Partial = Records;
    int32 PartialRevision = Revision;
    TestTrue(TEXT("局部交叠的接点可以同步"),
        ApplyRecords(Partial,PartialRevision,Revision,Overlap.Revision,{Overlap}) == EApply::Applied &&
        PartialRevision == Overlap.Revision && Partial[1].LocalCm.Z == 149 && Partial[1].HostId == Foot.Id);
    auto Invalid = Upper;
    Invalid.LocalCm = Foot.LocalCm;
    TestTrue(TEXT("完全重合拒绝，原版本和接点不变"),Refuse(Invalid));
    Invalid = Upper;
    Invalid.LocalCm.Z += 1;
    TestTrue(TEXT("悬空件不能沿用旧接点"),Refuse(Invalid));
    Invalid = Upper;
    Invalid.SubCm.Z = .51;
    TestTrue(TEXT("非法位置余量拒绝"),Refuse(Invalid));
    Invalid = Upper;
    Invalid.Drill.Materialize().Emplace(FVector(-10.,-10.,-50.),FVector(10.,10.,0.));
    Invalid.Drill.Remaining = .8f;
    TestTrue(TEXT("钻损余量与体积不符不得安装"),Refuse(Invalid));
    Invalid.Drill.Remaining = .5f;
    Invalid.Drill.Materialize().Add(Invalid.Drill.Box(0).ShiftBy(FVector(0.,0.,10.)));
    TestTrue(TEXT("钻损保留区不得互相穿插"),Refuse(Invalid));
    Invalid = Upper;
    Invalid.Spec.EndCm = 101.;
    TestTrue(TEXT("同步规格不得超过一米毛坯"),Refuse(Invalid));
    Invalid = Upper;
    Invalid.Spec.Finish = 1;
    TestTrue(TEXT("原编号不得更换饰面，拒绝后保留原件"),Refuse(Invalid));
    Invalid = Upper;
    Invalid.Twist = FQuat(0.,0.,0.,0.);
    TestTrue(TEXT("无效旋转拒绝"),Refuse(Invalid));

    Upper.Revision = 2;
    Upper.Twist = FQuat(FVector::UpVector,UE_DOUBLE_PI/6.);
    TestTrue(TEXT("按原基准同编号转动，仍有真实接面"),ApplyRecords(Records,Revision,1,2,{Upper}) == EApply::Applied);
    Foot.Revision = Upper.Revision = 3;
    Foot.Contacts = 0;
    Foot.GroupId = Upper.GroupId = 1;
    TestTrue(TEXT("完整组转为动态"),ApplyRecords(Records,Revision,2,3,{Foot,Upper}) == EApply::Applied);
    Upper.Revision = Foot.Revision = 4;
    Upper.GroupId = 2;
    Upper.BrokenSupports = {1};
    TestTrue(TEXT("重击后重新分组并保留断边"),ApplyRecords(Records,Revision,3,4,{Upper,Foot}) ==
        EApply::Applied && Records[1].BrokenSupports.Contains(1));
    auto Stale = Upper;
    Stale.GroupId = 1;
    TestTrue(TEXT("旧组不可重新合并"),Refuse(Stale));
    Stale = Upper;
    Stale.BrokenSupports.Reset();
    TestTrue(TEXT("不能复活已断接头"),Refuse(Stale));
    Stale = Upper;
    Stale.Spec.EndCm = 84.;
    TestTrue(TEXT("动态残件不能伪造原位截短"),Refuse(Stale));

    TArray<FGHPlacedPart> Late;
    int32 Fresh = INDEX_NONE;
    TestTrue(TEXT("晚加入收到相同组号、断口和姿态"),
        ApplyRecords(Late,Fresh,INDEX_NONE,4,{Foot,Upper}) == EApply::Applied &&
        Fresh == 4 && Late.Num() == 2 && Late[1].GroupId == 2 &&
        Late[1].BrokenSupports == Upper.BrokenSupports && Late[1].Twist == Upper.Twist);
    const auto RoundTrip = [](const FGHPlacedPart& Source)
    {
        return SameRecord(Source,FGHPlacedPart{FPiece{Source},Source.Revision},0.);
    };
    auto Removed = Upper;
    Removed.GroupId = 0;
    Removed.bRemoved = true;
    Removed.ModuleDamage = 19;
    Removed.AssemblyPath = {1,2};
    Removed.SubCm.X = .25;
    TestTrue(TEXT("脱落与删除记录往返保留编号、战损、编组和姿态"),RoundTrip(Upper) && RoundTrip(Removed));

    // 同一跨的两端先落地，后补中柱，再使一侧断边并截短中柱。
    auto Left = Foot;
    Left.Revision = 1;
    Left.LocalCm.X = -80;
    Left.GroupId = 0;
    Left.Contacts = 1;
    auto Right = Left;
    Right.Id = Right.FloorId = 2;
    Right.LocalCm.X = 80;
    auto Beam = Left;
    Beam.Id = 3;
    Beam.Contacts = 0;
    Beam.HostId = 1;
    Beam.LinkId = 2;
    Beam.Rotation = 2;
    Beam.Spec.Shape = EGHShape::Rod2;
    Beam.LocalCm = FIntVector(10,0,110);
    auto Middle = Left;
    Middle.Revision = 2;
    Middle.Id = Middle.FloorId = 4;
    Middle.LocalCm.X = 0;
    Records.Reset();
    Revision = INDEX_NONE;
    if (!TestTrue(TEXT("双支点先架梁"),ApplyRecords(Records,Revision,INDEX_NONE,1,{Beam,Left,Right}) ==
        EApply::Applied)) return false;
    TestTrue(TEXT("后补支承漏传既有梁的接点时整笔拒绝"),Refuse(Middle));
    Beam.Revision = 2;
    Beam.ExtraSupports.Add(4);
    if (!TestTrue(TEXT("既有梁指向新编号，按同一版收齐接面"),
        RoundTrip(Beam) && ApplyRecords(Records,Revision,1,2,{Beam,Middle}) == EApply::Applied &&
        FPiece{Records[3]}.Supports(FPiece{Records[2]}))) return false;
    Beam.BrokenSupports.Add(1);
    Beam.Revision = 3;
    if (!TestTrue(TEXT("一侧接头先断"),ApplyRecords(Records,Revision,2,3,{Beam}) == EApply::Applied)) return false;
    FPiece Cut{Middle};
    if (!TestTrue(TEXT("中柱顶端就地截短"),Module::Shorten(Cut,false,80.))) return false;
    Middle = FGHPlacedPart{Cut,4};
    TestTrue(TEXT("中柱缩短后不能留虚空接点"),Refuse(Middle));
    Beam.ExtraSupports.Reset();
    Beam.Revision = 4;
    if (!TestTrue(TEXT("保留左端断边，移除中柱接点，右端独立承重"),
        ApplyRecords(Records,Revision,3,4,{Middle,Beam}) == EApply::Applied)) return false;
    Late.Reset();
    Fresh = INDEX_NONE;
    if (!TestTrue(TEXT("重新加载同一跨度的四件乱序快照"),
        ApplyRecords(Late,Fresh,INDEX_NONE,4,{Middle,Beam,Right,Left}) == EApply::Applied &&
        Fresh == Revision && Late.Num() == 4)) return false;
    TArray<FPiece> Restored;
    for (int32 I=0; I<Late.Num(); ++I)
    {
        TestTrue(TEXT("增量与快照记录完全一致"),SameRecord(Late[I],Records[I],0.));
        Restored.Add(FPiece{Late[I]});
    }
    TestTrue(TEXT("重载后左端断边没有复活，右侧独立承重"),
        !Restored[0].Supports(Restored[2]) && Restored[1].Supports(Restored[2]) &&
        !Restored[2].ReferencesSupport(4) && DetachedGroups(Restored,1).IsEmpty());
    Restored[1].bRemoved = true;
    TestTrue(TEXT("移除右侧后只有梁脱落"),DetachedGroups(Restored,1) == TArray<TArray<int32>>{{3}});
    // 两根并排的 1m 方材中段钻出缺口，只切断上半接面。分别截短断口持有者和另一端。
    for (int32 End : {0,1})
    {
        auto Base = Left;
        Base.LocalCm.X = 0;
        auto Side = Right;
        Side.LocalCm.X = 20;
        Side.HostId = Base.Id;
        TArray<FPiece> Pair{FPiece{Base},FPiece{Side}};
        if (!TestTrue(TEXT("钻开中段，保留两处接面"),Pair[1].CutLocal(FVector(-10.,0.,0.),22.) &&
            JointCount(Pair,Pair[1]) == 2)) return false;
        int32 BaseId = 0;
        TArray<FGHBrokenFace> Cuts;
        for (int32 I : {0,1})
        {
            if (!TestTrue(TEXT("找出上端断面"),SelectJoint(Pair,Pair[1],I,BaseId,nullptr,&Cuts) ==
                EPlacement::Ready && Cuts.Num() == 1)) return false;
            if (Cuts[0].Min.Z > 50.) break;
        }
        Pair[1].BrokenFaces = Side.BrokenFaces = Cuts;
        Side.Drill = Pair[1].Drill;
        Records.Reset();
        Revision = INDEX_NONE;
        if (!TestTrue(TEXT("钻孔与断口往返保留，上端断开仍靠下端连接"),Cuts[0].Min.Z > 50. && RoundTrip(Side) &&
            ApplyRecords(Records,Revision,INDEX_NONE,1,{Side,Base}) == EApply::Applied &&
            Pair[0].Supports(Pair[1]))) return false;
        auto Bad = Side;
        Bad.BrokenFaces.Reset();
        TestTrue(TEXT("不能无故清除断面"),Refuse(Bad));
        Bad = Side;
        Bad.BrokenFaces[0].Min = Bad.BrokenFaces[0].Max;
        TestTrue(TEXT("零面积伪断面拒绝"),!Module::ValidBrokenFace(Pair[0],Pair[1],Bad.BrokenFaces[0]) && Refuse(Bad));

        for (double Length : {80.,60.})
        {
            auto& Bar = Pair[End];
            TArray<int32> Updated;
            if (!TestTrue(TEXT("任一端截短均须同步断口持有者"),Module::Shorten(Bar,false,Length) &&
                RebuildContacts(Pair,{Bar.Id},Updated,true) && Updated.Contains(1) &&
                Pair[0].Supports(Pair[1]))) return false;
            const auto& Faces = Pair[1].BrokenFaces;
            if (!TestTrue(TEXT("部分截去只留剩余断区，全部截去不留虚空断区"),Length > 60. ?
                Faces.Num() == 1 && FMath::IsNearlyEqual(Faces[0].Max.Z,80.,.001) &&
                FMath::IsNearlyEqual(Faces[0].Min.Z,60.,.001) : Faces.IsEmpty())) return false;
            Side = FGHPlacedPart{Pair[1],Revision+1};
            if (!End) Base = FGHPlacedPart{Pair[0],Side.Revision};
            Bad = Side;
            Bad.BrokenFaces = Cuts;
            Late.Reset();
            Fresh = INDEX_NONE;
            TestTrue(TEXT("晚加入拒收越出剩余接面的旧断口，空状态不变"),
                ApplyRecords(Late,Fresh,INDEX_NONE,Side.Revision,{Bad,Base}) == EApply::NeedSnapshot &&
                Late.IsEmpty() && Fresh == INDEX_NONE);
            if (Length > 60.)
            {
                Bad = Side;
                Bad.BrokenFaces.Reset();
                auto Trial = Records;
                int32 TrialVersion = Revision;
                TArray<FGHPlacedPart> Forged{Bad};
                if (!End) Forged.Add(Base);
                TestTrue(TEXT("截短不能抹掉仍然存在的断口"),ApplyRecords(Trial,TrialVersion,Revision,
                    Side.Revision,Forged) == EApply::NeedSnapshot && TrialVersion == Revision &&
                    Trial[1].BrokenFaces == Records[1].BrokenFaces);
            }
            TArray<FGHPlacedPart> Delta{Side};
            if (!End) Delta.Add(Base);
            if (!TestTrue(TEXT("断口裁剪的增量与乱序快照一致"),
                ApplyRecords(Records,Revision,Revision,Side.Revision,Delta) == EApply::Applied &&
                ApplyRecords(Late,Fresh,INDEX_NONE,Side.Revision,{Side,Base}) == EApply::Applied &&
                Revision == Fresh && Late[1].BrokenFaces == Records[1].BrokenFaces &&
                FPiece{Late[0]}.Supports(FPiece{Late[1]}))) return false;
        }
    }
    return true;
}
#endif
