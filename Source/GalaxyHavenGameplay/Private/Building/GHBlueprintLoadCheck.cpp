#include "Building/GHBlueprintLoadCheck.h"
#include "Building/GHBuildingLoad.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include <gametools/destruction/collapse.hpp>

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace GH::Building
{
    namespace
    {
        namespace D = gametools::destruction;

        int32 Rounds(const UWorld& World)
        {
#if WITH_DEV_AUTOMATION_TESTS
            if (FParse::Param(FCommandLine::Get(), TEXT("GHBlueprintLoad"))) return 1;
#endif
            return int32(GH::Debug::Read(&World, EGHParam::BlueprintRounds));
        }

        // 仅用于观测。现有玩法另有抗弯矩、双支点和接触多边形约束，不在 D4 中伪造额外承载边。
        struct FGraph
        {
            std::vector<D::StabilityNode> Nodes;
            std::vector<D::Anchor> Anchors;
            std::vector<D::StabilityEdge> Edges;
            std::vector<D::NodeLoad> Loads;
            std::vector<D::EdgeCapacity> Caps;
            std::vector<D::NodeId> Destroyed;
            std::vector<D::ConnectionId> Broken;
            TArray<FIntPoint> Actual;

            bool Read(const TArray<const FPiece*>& Parts, const TArray<FPiece>* After, double Scale)
            {
                TMap<int32,const FPiece*> Next;
                if (After)
                    for (const auto& P : *After)
                        if (P.FloorId == Parts[0]->FloorId && !P.bRemoved) Next.Add(P.Id, &P);

                for (const auto* Upper : Parts)
                {
                    if (Upper->Kind == EPart::Block) return false;
                    const auto* End = After ? Next.FindRef(Upper->Id) : Upper;
                    if (!End) Destroyed.push_back(Upper->Id);
                    else if (End->Cells != Upper->Cells || End->Contacts != Upper->Contacts) return false;
                    if (End && End->GroupId) Actual.Emplace(End->GroupId, Upper->Id);
                    const uint64 Id = Upper->Id;
                    const auto Kind = Upper->Kind;
                    Nodes.push_back({Id, Kind == EPart::Decor || Kind == EPart::Stairs});
                    double KN = 0.;
                    if (IsRoot(Kind))
                    {
                        KN = Load::BearingKN * FMath::CountBits(uint32(Upper->Contacts));
                        if (Upper->Contacts) Anchors.push_back({Id, 0});
                    }
                    if (Kind == EPart::Wall) KN = Load::WallKN * (Upper->bStone ? Load::StoneFactor : 1.);
                    if (Kind == EPart::Beam) KN = Load::BeamKN;
                    if (Kind == EPart::Post) KN = Load::PostKN;
                    const double Weight = Upper->MassKg()*Load::WeightKN*1000.;
                    const double Capacity = KN*Scale*1000.;
                    if (!FMath::IsFinite(Weight) || !FMath::IsFinite(Capacity) || Weight < 0 ||
                        Capacity < 0 || Weight >= double(MAX_int64) || Capacity >= double(MAX_int64)) return false;
                    Loads.push_back({Id, uint64(FMath::RoundToInt64(Weight)),
                        KN ? uint64(FMath::RoundToInt64(Capacity)) : MAX_uint64});

                    for (const auto* Lower : Parts)
                    {
                        if (!Lower->Supports(*Upper)) continue;
                        const bool bPost = Kind == EPart::Post;
                        const auto* Base = After ? Next.FindRef(Lower->Id) : Lower;
                        for (uint8 Hole = 0; Hole < (bPost ? 2 : 1); ++Hole)
                        {
                            if (bPost && Upper->JointDamage(Hole) >= JointHealth) continue;
                            const uint64 Key = bPost ? PostJointId(*Upper,*Lower,Hole) : JointId(*Upper,*Lower);
                            Edges.push_back({Key, Id, uint64(Lower->Id), std::nullopt, 0});
                            Caps.push_back({Key, MAX_uint64});
                            if (End && Base && (!Base->Supports(*End) || (bPost && End->JointDamage(Hole) >= JointHealth)))
                                Broken.push_back(Key);
                        }
                    }
                }
                // 切墙重标和新增构件没有一一映射，直接损毁模型不适用。
                return !After || Next.Num() + int32(Destroyed.size()) == Parts.Num();
            }
        };

        void Compare(int32 Root, FGraph& Graph, int32 Budget)
        {
            const double Start = FPlatformTime::Seconds();
            D::CollapsePlan Plan;
            do
            {
                Plan = D::plan_collapse(Graph.Nodes, Graph.Anchors, Graph.Edges, Graph.Loads, Graph.Caps,
                    Graph.Destroyed, Graph.Broken, Budget);
                if (Plan.status != D::CollapseStatus::Incomplete || Budget >= 64) break;
                Budget = FMath::Min(64, Budget*2);
            } while (true);
            TArray<FIntPoint> Predicted;
            int32 Step = 0;
            for (const auto& Round : Plan.rounds)
            {
                for (const auto& Group : Round.detached_groups)
                    for (auto Id : Group) Predicted.Emplace(int32(Group.front()), int32(Id));
                UE_LOG(LogTemp, Display, TEXT("GalaxyHaven D5 floor=%d round=%d separated=%d nodes=%d edges=%d anchors=%d groups=%d"),
                    Root, ++Step, int32(Round.separated.size()), int32(Round.overloaded_nodes.size()),
                    int32(Round.overloaded_edges.size()), int32(Round.revoked_anchors.size()), int32(Round.detached_groups.size()));
            }
            // 即便脱落件相同，合并为一个刚体和拆成两个刚体也算差异。
            const auto Less = [](FIntPoint A, FIntPoint B){ return A.X == B.X ? A.Y < B.Y : A.X < B.X; };
            const auto Label = [](FIntPoint Pair){ return FString::Printf(TEXT("%d/%d"), Pair.X, Pair.Y); };
            Graph.Actual.Sort(Less);
            Predicted.Sort(Less);
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven D5 floor=%d status=%d budget=%d destroyed=%d broken=%d remaining=%d predicted=[%s] actual=[%s] equal=%d us=%.1f"),
                Root, int32(Plan.status), Budget, int32(Plan.destroyed.size()), int32(Plan.broken.size()), int32(Plan.remaining.size()),
                *FString::JoinBy(Predicted, TEXT(","), Label),
                *FString::JoinBy(Graph.Actual, TEXT(","), Label),
                int32(Plan.status == D::CollapseStatus::Success && Graph.Actual == Predicted),
                (FPlatformTime::Seconds()-Start)*1e6);
        }
    }

    void CheckBlueprintLoad(const UWorld& World, const TArray<FPiece>& Parts, const TArray<FPiece>& Added)
    {
        if (!Rounds(World)) return;
        TSet<int32> Roots;
        for (const auto& P : Added) Roots.Add(P.FloorId);
        for (int32 Root : Roots)
        {
            TArray<const FPiece*> Model;
            for (const auto& P : Parts) if (P.FloorId == Root && P.Fixed()) Model.Add(&P);
            for (const auto& P : Added) if (P.FloorId == Root) Model.Add(&P);
            FGraph Graph;
            if (!Graph.Read(Model, nullptr, CapacityScale(World))) continue;
            const auto Support = D::analyze_stability(Graph.Nodes, Graph.Anchors, Graph.Edges);
            const auto LoadResult = D::analyze_load(Support, Graph.Loads, Graph.Caps);
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven D4 floor=%d nodes=%d edges=%d status=%d overload=%d"),
                Root, Model.Num(), int32(Graph.Edges.size()), int32(LoadResult.status), int32(LoadResult.overloaded_nodes.size()));
        }
    }

    void CheckBlueprintCollapse(const UWorld& World, const TArray<FPiece>& Parts, const TArray<FPiece>& Pending,
        TConstArrayView<int32> Floors)
    {
        const int32 Budget = Rounds(World);
        if (!Budget) return;
        for (int32 Root : Floors)
        {
            TArray<const FPiece*> Model;
            for (const auto& P : Parts) if (P.FloorId == Root && P.Fixed()) Model.Add(&P);
            FGraph Graph;
            if (!Model.IsEmpty() && Graph.Read(Model, &Pending, CapacityScale(World)))
                Compare(Root, Graph, Budget);
            else UE_LOG(LogTemp, Display, TEXT("GalaxyHaven D5 floor=%d skipped=geometry"), Root);
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintLoad, "GalaxyHaven.GameTools.BlueprintLoad",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintLoad::RunTest(const FString&)
{
    using namespace gametools::destruction;
    const StabilityNode Nodes[]{{10},{20},{30},{40,true}};
    const Anchor Anchors[]{{10,2},{20,2}};
    const StabilityEdge Edges[]{{1,10,30,1,1},{2,20,30,1,1},{3,30,40,1,1}};
    const NodeLoad Loads[]{{10,0,100},{20,0,100},{30,11,100},{40,0,100}};
    EdgeCapacity Caps[]{{1,8},{2,8},{3,100}};
    const auto LoadResult = analyze_load(analyze_stability(Nodes, Anchors, Edges), Loads, Caps);
    TestTrue(TEXT("11 N 按连接编号分成 6 和 5"), LoadResult.edges == std::vector<LoadValue>{{1,6},{2,5},{3,0}});
    const ConnectionId Cut[]{1};
    const auto Fire = [&](int32 Limit){ return plan_collapse(Nodes, Anchors, Edges, Loads, Caps, {}, Cut, Limit); };
    const auto First = Fire(1);
    TestTrue(TEXT("预算耗尽无差量"), First.status == CollapseStatus::Incomplete && First.rounds.empty() && First.remaining.empty());
    const auto Second = Fire(2);
    TestTrue(TEXT("第二轮脱落"), Second.status == CollapseStatus::Success && Second.rounds.size() == 2 &&
        Second.rounds.back().detached_groups == std::vector<std::vector<NodeId>>{{30,40}});
    Caps[1].capacity = 11;
    TestTrue(TEXT("恰好承载不脱落"), Fire(1).remaining.size() == 4);
    return true;
}
#endif
