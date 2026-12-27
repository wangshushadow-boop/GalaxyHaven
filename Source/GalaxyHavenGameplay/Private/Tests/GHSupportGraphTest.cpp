#include "Building/GHSupportIndex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHJointCache.h"
#include "Building/GHModulePlacement.h"
#include "GameToolsSpace.h"
#include "Building/GHStockSolid.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockStructureTest,"GalaxyHaven.Building.StockStructure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockStructureTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece P;
    P.Kind = EPart::Module;
    P.Spec.Shape = EGHShape::Rod1;
    P.Spec.Material = 1;
    TArray<FPiece> Legs;
    for (int32 I = 0; I < 3; ++I)
    {
        P.Id = P.FloorId = I+1;
        P.LocalCm = FIntVector(80*(I-1),0,50);
        Legs.Add_GetRef(P).Contacts = 1;
    }
    auto Beam = P;
    Beam.Id = 4;
    Beam.HostId = 3;
    Beam.Spec.Shape = EGHShape::Rod2;
    // 两米方材有偶数格，横向偏半格使各柱面心对准梁侧面的格心。
    Beam.LocalCm = FIntVector(10,0,110);
    Beam.Rotation = 2;
    Module::AutoLink(Legs,Beam);
    if (!TestTrue(TEXT("主接面优先，两个次接面顺序固定"),Beam.HostId == 3 && Beam.LinkId == 1 &&
        Beam.ExtraSupports == TArray<int32>{2})) return false;
    int32 Problem = 0;
    for (int32 Id : {0,1,4,5})
    {
        auto Forged = Beam;
        Forged.ExtraSupports[0] = Id;
        TestTrue(TEXT("空端、重复、自引用、缺端均拒绝"),
            Validation::CheckBatch(Legs,{Forged},{},Problem) == EPlacement::NeedSupport);
    }
    auto Gap = Beam;
    ++Gap.LocalCm.Z;
    TestTrue(TEXT("一厘米空隙拒绝传力"),
        Validation::CheckBatch(Legs,{Gap},{},Problem) == EPlacement::NeedSupport);
    auto Offset = Beam;
    Offset.LocalCm.X = 0;
    TestTrue(TEXT("仅共面且没有共同格心时不能借用原接点"),
        Validation::CheckBatch(Legs,{Offset},{},Problem) == EPlacement::NeedSupport && Problem == Beam.Id);
    TestTrue(TEXT("三处合法接头可稳定承重"),
        Validation::CheckBatch(Legs,{Beam},{},Problem) == EPlacement::Ready && !Problem);
    TestTrue(TEXT("整批登记后可引用后续支柱"),
        Validation::CheckBatch({},{Beam,Legs[0],Legs[1],Legs[2]},{},Problem) == EPlacement::Ready && !Problem);
    TestTrue(TEXT("重复编号先于占位冲突拒绝"),
        Validation::CheckBatch(Legs,{Beam,Beam},{},Problem) == EPlacement::Invalid && Problem == Beam.Id);
    auto MissingLeg = Legs;
    MissingLeg[1].bRemoved = true;
    TestTrue(TEXT("失效支柱不能用另两处接头掩盖"),
        Validation::CheckBatch(MissingLeg,{Beam},{},Problem) == EPlacement::NeedSupport && Problem == Beam.Id);
    TArray<FPiece> Parts = Legs;
    Parts.Add(Beam);
    TSet<int32> Roots{1};
    Load::ExpandFloors(Roots,Parts);
    TestEqual(TEXT("跨三个地锚重算"),Roots.Num(),3);
    Parts[3].BrokenSupports = {1,3};
    TestTrue(TEXT("中间支点继续承载"),DetachedGroups(Parts,2).IsEmpty());
    auto Cut = Parts;
    Cut[3].BrokenSupports.Add(2);
    TestTrue(TEXT("撤去全部支撑单独掉梁"),DetachedGroups(Cut,2) == TArray<TArray<int32>>{{4}});
    auto Removed = Parts;
    Removed[1].bRemoved = true;
    TestTrue(TEXT("试算不改原状态、实际拆除最后支点时脱落"),
        DetachedGroups(Removed,2) == TArray<TArray<int32>>{{4}} && DetachedGroups(Parts,2).IsEmpty());
    TestTrue(TEXT("钻去中柱顶面"),Parts[1].CutLocal(FVector(0.,0.,50.),22.));
    Parts[1].Contacts = 1; // 本次只钻去柱顶，柱底仍接地。
    TestTrue(TEXT("失去最后的完好接头只落一组"),
        DetachedGroups(Parts,2) == TArray<TArray<int32>>{{4}} && Parts[3].BrokenSupports.Num() == 2);
    const auto After = Parts[1].Drill;
    TestFalse(TEXT("重复钻同一空区无效"),Parts[1].CutLocal(FVector(0.,0.,50.),22.));
    TestTrue(TEXT("空刀不改状态"),Parts[1].Drill == After);

    auto Left = Legs[1], Right = Legs[1];
    Right.FloorId = Right.Id = 3;
    Right.LocalCm.X += 20;
    Parts = {Left,Right};
    TArray<int32> Updated;
    RebuildContacts(Parts,{3},Updated);
    TestTrue(TEXT("两根独立接地的杆只持有一条边"),Parts[1].ReferencesSupport(2) && !Parts[0].SupportCount());
    RebuildContacts(Parts,{2},Updated);
    TestTrue(TEXT("反向扫描不重接"),Updated.IsEmpty());
    Parts[0].Contacts = 0;
    TestTrue(TEXT("跨基准接头由被拆件持有时，仍能发现另一侧将悬空"),
        !CanRemoveWithoutCollapse(Parts,1,{}) && CanRemoveWithoutCollapse(Parts,0,{}) &&
        Parts[1].ReferencesSupport(2) && Parts[1].Fixed());
    Parts[0].Contacts = 1;
    Parts[1].Contacts = 0;
    TestTrue(TEXT("移走地脚后仍能通过侧面连接承载"),DetachedGroups(Parts,3).IsEmpty());
    if (!TestTrue(TEXT("从中间钻出两个分离接面"),
        Parts[1].CutLocal(FVector(-10.,0.,0.),22.) && Parts[1].Connected())) return false;
    TArray<FGHBrokenFace> Broken;
    int32 LowerId = 0;
    if (!TestTrue(TEXT("侧接头可单独断开"),SelectJoint(Parts,Parts[1],0,LowerId,nullptr,&Broken) ==
        EPlacement::Ready && LowerId == 2 && Broken.Num() == 1)) return false;
    Parts[1].BrokenFaces = Broken;
    int32 Total = 0;
    FVector OldMarker, Wrapped;
    TestTrue(TEXT("断面保留序号，客户端越界回到首个断面"),
        SelectJoint(Parts,Parts[1],0,LowerId,&OldMarker) == EPlacement::BrokenJoint &&
        SelectJoint(Parts,Parts[1],2,LowerId,&Wrapped,nullptr,&Total) == EPlacement::BrokenJoint &&
        Total == 2 && LowerId == 2 && Wrapped.Equals(OldMarker));
    TestTrue(TEXT("服务端严格拒绝越界序号"),
        SelectJoint(Parts,Parts[1],2,LowerId,nullptr) == EPlacement::Invalid && LowerId == 0);
    TestTrue(TEXT("一个断面不影响另一个完好接头"),
        DetachedGroups(Parts,3).IsEmpty() && Parts[0].Supports(Parts[1]));
    if (!TestTrue(TEXT("第二个接面有独立身份"),SelectJoint(Parts,Parts[1],1,LowerId,nullptr,&Broken) ==
        EPlacement::Ready && LowerId == 2 && Broken.Num() == 1)) return false;
    Parts[1].BrokenFaces.Append(Broken);
    RebuildContacts(Parts,{2,3},Updated);
    TestTrue(TEXT("断面不能换向恢复"),
        Module::ValidBrokenFace(Parts[0],Parts[1],Broken[0]) && Updated.IsEmpty() &&
        DetachedGroups(Parts,3) == TArray<TArray<int32>>{{3}});
    auto BadCut = Broken[0];
    BadCut.Direction = 4;
    TestFalse(TEXT("无效方向拒绝"),Module::ValidBrokenFace(Parts[0],Parts[1],BadCut));

    // 四杆围出可通行的窗洞，再沿局部方向逐层叠加。空区永远不拥有碰撞或接点。
    TArray<FPiece> Frame;
    for (int32 Level = 0; Level < 8; ++Level)
    {
        for (int32 K = 0; K < 4; ++K)
        {
            auto Bar = Beam;
            Bar.HostId = Bar.LinkId = 0;
            Bar.ExtraSupports.Reset();
            Bar.Id = Frame.Num()+1;
            Bar.FloorId = 1;
            Bar.Contacts = Bar.Id == 1;
            Bar.Floor = FTransform(FRotator(-7.,35.,0.),FVector(100.,300.,400.));
            if (K == 1 || K == 2)
            {
                Bar.Spec.Shape = EGHShape::Rod1;
                Bar.Rotation = 0;
                Bar.LocalCm = FIntVector(K == 1 ? -80 : 80,0,140*Level+70);
            }
            else Bar.LocalCm = FIntVector(10,0,140*Level+(K ? 130 : 10));
            Frame.Add(Bar);
        }
    }
    TestTrue(TEXT("八层窗框只靠接面相连，真实组合不受楼层编号限制"),
        Validation::CheckBatch({},Frame,{},Problem) == EPlacement::Ready);
    auto Probe = Frame[0];
    Probe.Spec.Shape = EGHShape::Cube;
    Probe.LocalCm.Z = 7*140+70;
    TestFalse(TEXT("窗洞中央保留净空"),Frame.ContainsByPredicate([&](const FPiece& P){ return Module::Solid::Intersects(P,Probe); }));
    Probe.LocalCm.X = -80;
    TestTrue(TEXT("窗框本身可靠阻挡"),Frame.ContainsByPredicate([&](const FPiece& P){ return Module::Solid::Intersects(P,Probe); }));
    Frame[0].Contacts = 0;
    TestTrue(TEXT("无地锚的闭环不能自撑"),Validation::CheckBatch({},Frame,{},Problem) == EPlacement::NeedSupport);
    return true;
}

namespace GH::Building::StockBaseline
{
    // 只统计试算表、变更和脱落组在采样结束时的数组容量，不含进程、网格和求解器内部开销。
    static uint64 VisibleBytes(const TArray<FPiece>& Model, const TArray<int32>& Changed,
        const TArray<TArray<int32>>& Groups)
    {
        uint64 Total = Model.GetAllocatedSize()+Changed.GetAllocatedSize()+Groups.GetAllocatedSize();
        for (const auto& P : Model)
            Total += P.ExtraSupports.GetAllocatedSize()+P.BrokenSupports.GetAllocatedSize()+
                P.BrokenFaces.GetAllocatedSize()+P.Drill.Boxes.GetAllocatedSize()+P.AssemblyPath.GetAllocatedSize();
        for (const auto& G : Groups) Total += G.GetAllocatedSize();
        return Total;
    }

    enum class EScene { Unrelated, History, Connected, FloorHistory };
    enum class EOperation { Trim, Post, Collapse };
    constexpr int32 BaySize = 8;

    // 同一根合金支柱托七层横杆。其余格子分别为独立的接地块、已删除记录或仅靠主柱承载的侧向平台。
    static bool MakeScene(EScene Scene, int32 Count, TArray<FPiece>& Parts)
    {
        TArray<int32> Ids, Updated;
        Parts.SetNum(Count);
        for (int32 I = 0; I < Count; ++I)
        {
            auto& P = Parts[I];
            P.Id = I+1;
            P.FloorId = 1;
            P.Kind = EPart::Module;
            P.Spec.Material = 9;
            if (I < BaySize)
            {
                P.Spec.Shape = I ? EGHShape::Rod2 : EGHShape::Rod1;
                P.Rotation = I ? 2 : 0;
                P.LocalCm = FIntVector(I ? 10 : 0,0,I ? 90+20*I : 50);
                P.Contacts = I == 0;
            }
            else
            {
                const int32 J = I-BaySize;
                P.Spec.Shape = EGHShape::Cube;
                if (Scene == EScene::Connected)
                    P.LocalCm = FIntVector(-20*(J%100),20*(1+J/100),10);
                else
                {
                    P.LocalCm = FIntVector(-40*(J%100),400+40*(J/100),10);
                    // 区分独立基准的历史与仍需遍历的同基准历史，活动结构保持八件。
                    if (Scene != EScene::FloorHistory) P.FloorId = P.Id;
                    P.bRemoved = Scene == EScene::History || Scene == EScene::FloorHistory;
                    P.Contacts = !P.bRemoved;
                }
            }
            Ids.Add(P.Id);
        }
        int32 Problem = 0;
        return RebuildContacts(Parts,Ids,Updated,true) &&
            Validation::CheckLoad(Parts,{},Problem) == EPlacement::Ready && !Problem;
    }

    static bool Measure(EScene Scene, EOperation Op, const TArray<FPiece>& Parts, const FBuildingGrid& Grid,
        const TCHAR* SceneName, const TCHAR* OpName)
    {
        const int32 Count = Parts.Num();
        const int32 Span = Scene == EScene::Connected ? Count : BaySize;
        const bool bPost = Op == EOperation::Post, bCollapse = Op == EOperation::Collapse;
        constexpr int32 Warmup = 3, Samples = 20;
        TArray<double> Times, CopyTimes, ContactTimes, StructureTimes;
        TArray<double> GraphTimes, JointTimes, SolveTimes, CompareTimes;
        FJointCache Cache;
        double First = 0., FirstGraph = 0., FirstJoints = 0., FirstSolve = 0., FirstCompare = 0.;
        int64 Cold = 0, Geometry = 0, Cuts = 0, JointHits = 0, Broken = 0, Direct = 0, Checks = 0, JointDifferences = 0;
        int64 Builds = 0, Hits = 0, GraphBytes = 0, Passes = 0, Folded = 0, Differences = 0;
        uint64 Peak = 0;
        int64 Scanned = 0, Pairs = 0, OldPairs = 0, Edges = 0, Rounds = 0;
        int64 FloorVisits = 0, FloorRemoved = 0;
        uint32 Fracture = 0;
        int32 Copied = 0, Final = 0, Domain = 0, Affected = 0, GroupCount = 0;
        // 每轮在相同只读现场上调用正式局部结算，计至生成提交清单。首样单列，预热和断言不进入分位数。
        for (int32 I = -Warmup-1; I < Samples; ++I)
        {
            Baseline::FSample Sample;
            const double Begin = FPlatformTime::Seconds();
            FStructureEdit Edit;
            TArray<TArray<int32>> Groups;
            if (bCollapse) Edit.Add(0,Parts[0]).Contacts = 0;
            else
            {
                auto& P = bPost ? Edit.Add(Count,Parts[0]) : Edit.Add(BaySize-1,Parts[BaySize-1]);
                if (bPost)
                {
                    P.Id = P.FloorId = Count+1;
                    P.LocalCm.X += 80;
                }
                else if (!Module::Shorten(P,false,180.)) return false;
                Edit.ContactIds.Add(P.Id);
                Edit.bRejectDuplicate = true;
            }
            if (!PrepareStock(Parts,&Grid,Edit,{},Groups,{.Cache = &Cache})) return false;
            const double Elapsed = 1000.*(FPlatformTime::Seconds()-Begin);

            const auto& Changed = Edit.Changed;
            const auto& Model = Edit.Pending;
            Copied = int32(Sample.Copied);
            Final = Count + int32(Changed.Last() == Count);
            Domain = int32(Sample.Nodes);
            GroupCount = Groups.Num();
            if (Final != Count+int32(bPost) || Domain != Span+int32(bPost) || GroupCount != int32(bCollapse)) return false;
            for (int32 J = 0; J < Changed.Num(); ++J)
                if (Model[J].Id != Changed[J]+1 || (J && Changed[J] <= Changed[J-1])) return false;
            if (bCollapse)
            {
                if (Groups[0].Num() != Span || Changed.Num() != Span) return false;
                for (int32 J = 0; J < Span; ++J)
                    if (Groups[0][J] != J || Changed[J] != J || Model[J].GroupId != 1) return false;
            }
            else if (bPost)
            {
                if (Changed.Num() != 2 || Changed[0] != 1 || Changed[1] != Count ||
                    !Model[0].ReferencesSupport(Count+1) || !Model[0].ReferencesSupport(1)) return false;
            }
            else if (Changed.Num() != 1 || Changed[0] != BaySize-1 || !Model[0].ReferencesSupport(BaySize-1) ||
                Module::SpanCm(Model[0].Spec) != 180.) return false;
            Affected = Changed.Num();
            if (I == -Warmup-1)
            {
                First = Elapsed;
                FirstGraph = Sample.Graph*1000.;
                FirstJoints = Sample.Joints*1000.;
                FirstSolve = Sample.Solve*1000.;
                FirstCompare = Sample.Compare*1000.;
                Scanned = Sample.Scanned;
                FloorVisits = Sample.FloorVisits;
                FloorRemoved = Sample.FloorRemoved;
                Pairs = Sample.Pairs;
                OldPairs = Sample.OldPairs;
                Edges = Sample.Edges;
                Rounds = Sample.Rounds;
                Fracture = Sample.Fracture;
            }
            if (Sample.Fracture != Fracture || Sample.Rounds != Rounds) return false;
            // 计数与峰值包含首样和预热，避免漏掉首次建图或偶发对照差异。
            Builds += Sample.GraphBuilds;
            Hits += Sample.GraphHits;
            Cold += Sample.JointCold;
            Geometry += Sample.JointGeometry;
            Cuts += Sample.JointCuts;
            JointHits += Sample.JointHits;
            Broken += Sample.JointBroken;
            Direct += Sample.JointDirect;
            Checks += Sample.JointChecks;
            JointDifferences += Sample.JointDifferences;
            GraphBytes = FMath::Max(GraphBytes,Sample.GraphBytes);
            Passes += Sample.Passes;
            Folded += Sample.Folded;
            Differences += Sample.Differences;
            if (I < 0) continue;
            Times.Add(Elapsed);
            CopyTimes.Add(Sample.Copy*1000.);
            ContactTimes.Add(Sample.Contacts*1000.);
            StructureTimes.Add(Sample.Structure*1000.);
            GraphTimes.Add(Sample.Graph*1000.);
            JointTimes.Add(Sample.Joints*1000.);
            SolveTimes.Add(Sample.Solve*1000.);
            CompareTimes.Add(Sample.Compare*1000.);
            Peak = FMath::Max(Peak,VisibleBytes(Model,Changed,Groups));
        }
        for (auto* Series : {&Times,&CopyTimes,&ContactTimes,&StructureTimes,&GraphTimes,&JointTimes,&SolveTimes,&CompareTimes})
            Series->Sort();
        constexpr int32 P95 = (Samples*95+99)/100-1;
        UE_LOG(LogTemp,Display,TEXT("StockPerf baseline scene=%s op=%s initial=%d final=%d removed=%d copied=%d changed=%d domain=%d groups=%d ")
            TEXT("warmup=%d n=%d first_ms=%.6f median_ms=%.6f p95_ms=%.6f max_ms=%.6f peak_visible_bytes=%llu ")
            TEXT("p95_copy_ms=%.6f p95_contacts_ms=%.6f p95_structure_ms=%.6f scanned=%lld pairs=%lld old_pairs=%lld edges=%lld rounds=%lld fracture=%u ")
            TEXT("first_graph_ms=%.6f first_solve_ms=%.6f first_compare_ms=%.6f p95_graph_ms=%.6f p95_solve_ms=%.6f p95_compare_ms=%.6f ")
            TEXT("first_joints_ms=%.6f p95_joints_ms=%.6f total_joint_cold=%lld total_joint_geometry=%lld total_joint_cuts=%lld ")
            TEXT("total_joint_hits=%lld total_joint_broken=%lld total_joint_direct=%lld total_joint_checks=%lld total_joint_differences=%lld ")
            TEXT("floor_visits=%lld floor_removed=%lld total_graph_builds=%lld total_graph_hits=%lld peak_graph_bytes=%lld ")
            TEXT("total_passes=%lld total_folded=%lld total_differences=%lld"),
            SceneName,OpName,Count,Final,Scene == EScene::History || Scene == EScene::FloorHistory ? Count-BaySize : 0,Copied,
            Affected,Domain,GroupCount,Warmup,Samples,First,.5*(Times[(Samples-1)/2]+Times[Samples/2]),Times[P95],Times.Last(),Peak,
            CopyTimes[P95],ContactTimes[P95],StructureTimes[P95],Scanned,Pairs,OldPairs,Edges,Rounds,Fracture,
            FirstGraph,FirstSolve,FirstCompare,GraphTimes[P95],SolveTimes[P95],CompareTimes[P95],
            FirstJoints,JointTimes[P95],Cold,Geometry,Cuts,JointHits,Broken,Direct,Checks,JointDifferences,
            FloorVisits,FloorRemoved,Builds,Hits,GraphBytes,Passes,Folded,Differences);
        return true;
    }

    static bool Run(FAutomationTestBase& Test)
    {
        for (int32 Count : {100,1000,10000})
        for (EScene Scene : {EScene::Unrelated,EScene::History,EScene::Connected,EScene::FloorHistory})
        {
            const TCHAR* SceneName = Scene == EScene::Connected ? TEXT("connected") :
                Scene == EScene::FloorHistory ? TEXT("floor_history") :
                Scene == EScene::History ? TEXT("history") : TEXT("unrelated");
            TArray<FPiece> Parts;
            if (!Test.TestTrue(FString::Printf(TEXT("%s %d 件初始结构稳定"),SceneName,Count),
                MakeScene(Scene,Count,Parts))) return false;
            FBuildingGrid Grid;
            Grid.Reset(Parts);
            for (EOperation Op : {EOperation::Trim,EOperation::Post,EOperation::Collapse})
            {
                const TCHAR* OpName = Op == EOperation::Trim ? TEXT("trim") :
                    Op == EOperation::Post ? TEXT("post") : TEXT("collapse");
                if (!Test.TestTrue(FString::Printf(TEXT("%s %s %d 件核对重算范围、变更件与脱落组"),SceneName,OpName,Count),
                    Measure(Scene,Op,Parts,Grid,SceneName,OpName))) return false;
            }
        }
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockPerfTest,"GalaxyHaven.Building.StockPerf",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockPerfTest::RunTest(const FString&)
{
    using namespace GH::Building;
    for (int32 Count : {1,64,256})
    {
        TArray<FPiece> Parts;
        TArray<int32> Ids, Updated;
        std::vector<GH::Aabb> Boxes;
        Boxes.reserve(Count);
        for (int32 I = 0; I < Count; ++I)
        {
            auto& P = Parts.AddDefaulted_GetRef();
            P.Id = P.FloorId = I+1;
            P.Kind = EPart::Module;
            P.Spec.Shape = EGHShape::Rod4;
            P.Spec.Material = 1;
            P.Rotation = 2;
            P.LocalCm = FIntVector(0,20*I,10);
            Boxes.push_back(GH::ToAabb(P.WorldBounds()));
            Ids.Add(P.Id);
        }
        const GH::AabbIndex Bounds(MoveTemp(Boxes));
        TArray<double> Times;
        constexpr int32 Warmup = 3, Samples = 40;
        for (int32 I = -Warmup; I < Samples; ++I)
        {
            auto Model = Parts;
            const double Start = FPlatformTime::Seconds();
            RebuildContacts(Model,Ids,Updated);
            const double Milliseconds = 1000.*(FPlatformTime::Seconds()-Start);
            if (!TestTrue(TEXT("每相邻一对恰好一处接头"),Updated.Num() == Count-1 &&
                (Count == 1 || Model.Last().ReferencesSupport(Count-1)))) return false;
            if (I >= 0) Times.Add(Milliseconds);
        }
        Times.Sort();
        UE_LOG(LogTemp,Display,TEXT("StockPerf contact count=%d updated=%d warmup=%d n=%d median_ms=%.4f p95_ms=%.4f max_ms=%.4f spatial_index_bytes=%llu"),
            Count,Updated.Num(),Warmup,Samples,.5*(Times[19]+Times[20]),Times[37],Times.Last(),uint64(Bounds.reserved_bytes()));
    }

    // 128 个独立跨，每跨一根支柱托起七层横杆。另设 32×32 的连通平台，仅第一块接地。
    // 初始场景的生成不计时，单次计时从复制当前试算表开始，到实际承载结算完成为止。
    constexpr int32 SceneSize = 1024;
    TArray<FPiece> Bays, Deck;
    TArray<int32> All;
    for (int32 I = 0; I < SceneSize; ++I)
    {
        auto& P = Bays.AddDefaulted_GetRef();
        const int32 Layer = I%8;
        P.Id = I+1;
        P.FloorId = I-Layer+1;
        P.Kind = EPart::Module;
        P.Spec.Material = 1;
        P.Spec.Shape = Layer ? EGHShape::Rod2 : EGHShape::Rod1;
        P.Rotation = Layer ? 2 : 0;
        P.LocalCm = FIntVector((I/8)*300+(Layer ? 10 : 0),0,Layer ? 90+20*Layer : 50);
        P.Contacts = Layer ? 0 : 1;
        auto& Cell = Deck.Add_GetRef(P);
        Cell.FloorId = 1;
        Cell.Spec.Material = 9;
        Cell.Spec.Shape = EGHShape::Cube;
        Cell.Rotation = 0;
        Cell.LocalCm = FIntVector((I%32)*20,(I/32)*20,10);
        Cell.Contacts = I ? 0 : 1;
        All.Add(I+1);
    }
    TArray<int32> Links;
    int32 Problem = 0;
    if (!TestTrue(TEXT("两套千件场景均无穿插且稳定"),
        RebuildContacts(Bays,All,Links,true) && Links.Num()==SceneSize-SceneSize/8 &&
        RebuildContacts(Deck,All,Links,true) && Links.Num()==SceneSize-1 &&
        Validation::CheckLoad(Bays,{},Problem)==EPlacement::Ready && !Problem &&
        Validation::CheckLoad(Deck,{},Problem)==EPlacement::Ready && !Problem)) return false;

    enum class EWork { Trim, Post, Collapse };
    for (const auto Work : {EWork::Trim,EWork::Post,EWork::Collapse})
    {
        const bool bTrim = Work==EWork::Trim, bPost = Work==EWork::Post;
        const TCHAR* Label = bTrim ? TEXT("trim") : bPost ? TEXT("post") : TEXT("collapse");
        TArray<FPiece> Current = Work==EWork::Collapse ? Deck : Bays;
        constexpr int32 Warmup = 3, Samples = 20;
        TArray<double> Times;
        uint64 Peak = 0;
        int32 Affected = 0, Domain = 0;
        for (int32 I = -Warmup; I < Samples; ++I)
        {
            if (!I && bPost) Current = Bays;
            const int32 Start = (I+Warmup)*8;
            const double Begin = FPlatformTime::Seconds();
            auto Model = Current;
            TArray<int32> Changed;
            TArray<TArray<int32>> Groups;
            int32 Root = 1;
            if (bTrim)
            {
                auto& Bar = Model[Start+7];
                Root = Bar.FloorId;
                if (!Module::Shorten(Bar,false,180.) || !RebuildContacts(Model,{Bar.Id},Changed,true))
                    return TestTrue(TEXT("局部截短并复核占位"),false);
                Changed.AddUnique(Start+7);
            }
            else if (bPost)
            {
                auto Post = Model[Start];
                Post.Id = Post.FloorId = Root = Model.Num()+1;
                Post.LocalCm.X += 80;
                Model.Add(Post);
                if (!RebuildContacts(Model,{Root},Changed,true))
                    return TestTrue(TEXT("后补支柱并重查旧梁"),false);
                Changed.AddUnique(Model.Num()-1);
            }
            else
            {
                Model[0].Contacts = 0;
                Changed.Add(0);
            }
            TSet<int32> Roots{Root};
            const auto Members = Load::Members(Roots,Model,nullptr);
            const bool bSolved = EvaluateStock(Model,Members,{},Groups,Changed);
            const double Milliseconds = 1000.*(FPlatformTime::Seconds()-Begin);
            if (!TestTrue(TEXT("求解成功"),bSolved)) return false;
            if (bTrim)
            {
                if (!TestTrue(TEXT("截短顶杆保留已有接面，仅改本杆"),Groups.IsEmpty() &&
                    Changed.Num()==1 && Model[Start+7].ReferencesSupport(Model[Start+6].Id))) return false;
            }
            else if (bPost)
            {
                if (!TestTrue(TEXT("连续补柱每次只写新柱和跨内旧梁"),Groups.IsEmpty() &&
                    Changed.Num()==2 && Changed.Contains(Start+1) && Model[Start+1].ReferencesSupport(Root))) return false;
            }
            else if (!TestTrue(TEXT("单锚撤销后全部成员整体失稳"),
                Groups.Num()==1 && Groups[0].Num()==SceneSize && Groups[0][0]==1 &&
                Groups[0].Last()==SceneSize)) return false;
            if (I < 0) continue;

            Times.Add(Milliseconds);
            Peak = FMath::Max(Peak,StockBaseline::VisibleBytes(Model,Changed,Groups));
            Affected = Groups.IsEmpty() ? Changed.Num() : Groups[0].Num();
            Domain = Members.Num();
            if (bPost) Current = MoveTemp(Model);
        }
        Times.Sort();
        UE_LOG(LogTemp,Display,TEXT("StockPerf %s initial=%d final=%d changed=%d domain=%d warmup=%d n=%d median_ms=%.4f p95_ms=%.4f max_ms=%.4f peak_visible_bytes=%llu"),
            Label,SceneSize,Current.Num(),Affected,Domain,Warmup,Samples,.5*(Times[9]+Times[10]),Times[18],Times.Last(),Peak);
    }
    return !Baseline::Enabled() || StockBaseline::Run(*this);
}
#endif
