#include "Building/GHBuildingState.h"
#include "Building/GHBuildBaseline.h"
#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHSupportIndex.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"

using namespace GH::Building;

namespace GH::Building
{
    // 固定结构在世界副本上求解。移动残件只复制命中的组，Indices 按成员顺序映射回世界槽位。
    struct FBuildingCommit
    {
        TArrayView<FPiece> Parts;
        TConstArrayView<int32> Indices;
        TConstArrayView<TArray<int32>> Groups{};
        AGHBuildingDebris* Source = nullptr;
        TConstArrayView<FImpact> Impacts{};
        const FVector* BlastCenter = nullptr;

        FPiece& Next(int32 Slot) const { return Parts[Source ? Slot : Indices[Slot]]; }
    };
}

bool FPiece::CanReuseBody(const FPiece& Previous) const
{
    return Previous.Body.IsValid() && Previous.Fixed() && Fixed() && Previous.Id == Id &&
        Previous.Kind == Kind && Previous.Rotation == Rotation && Previous.Spec == Spec &&
        Previous.LocalCm == LocalCm && Previous.Twist == Twist && Previous.SubCm == SubCm &&
        Previous.Floor.Equals(Floor) && Previous.Drill == Drill;
}

bool UGHBuildingState::ResolveSupports(TArray<FPiece>& Pending, TArray<int32> Changed,
    TConstArrayView<FImpact> Impacts, const FVector* BlastCenter, TFunctionRef<bool()> CommitCost)
{
    if (!GetOwner()->HasAuthority() || Changed.IsEmpty()) return false;
    // 同时覆盖编辑前后的接头。断开的各侧一起求解，没有接头的分量不会互相传力。
    TSet<int32> Roots;
    for (int32 Index : Changed)
    {
        Load::Include(Roots, Pending[Index], HomePieces);
        if (HomePieces.IsValidIndex(Index)) Roots.Add(HomePieces[Index].FloorId);
    }
    auto Members = Load::Members(Roots, HomePieces, Grid());
    Members.Append(Changed);
    Members.Sort();
    Members.SetNum(Algo::Unique(Members), EAllowShrinking::No);
    TArray<TArray<int32>> Groups;
    if (!EvaluateStock(Pending, Members, LoadRules(*GetWorld()), Groups, Changed)) return false;
    // 结构算法输出稳定编号，此后物理准备和变更提交都按下标访问同一份副本。
    for (auto& Group : Groups)
    {
        const int32 Root = Group[0];
        for (int32& Id : Group)
        {
            const int32 Index = Algo::BinarySearchBy(Pending, Id, &FPiece::Id);
            if (Index == INDEX_NONE || !Pending[Index].Fixed()) return false;
            Pending[Index].GroupId = Root;
            Id = Index;
            Changed.Add(Index);
        }
    }
    Changed.Sort();
    Changed.SetNum(Algo::Unique(Changed), EAllowShrinking::No);
    if (!Commit({Pending, Changed, Groups, nullptr, Impacts, BlastCenter}, CommitCost)) return false;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven support rev=%d floors=%d changes=%d groups=%d"),
        BuildRevision, Roots.Num(), Changed.Num(), Groups.Num());
    return true;
}

bool UGHBuildingState::Commit(const FBuildingCommit& Edit, TFunctionRef<bool()> Charge)
{
    auto* Scene = ActiveScene();
    if (!GetOwner()->HasAuthority() || !Scene || !Scene->IsReady() || bCommitting ||
        BuildRevision == MAX_int32 || Edit.Indices.IsEmpty()) return false;
    TGuardValue<bool> Lock(bCommitting, true);
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage CommitTime(&Baseline::FSample::Commit);
#endif
    TArray<AGHBuildingDebris*> Spawned;
    TArray<UGHBuildingBox*> Staged;
    bool bCommitted = false;
    ON_SCOPE_EXIT
    {
        if (!bCommitted)
        {
            for (auto* Box : Staged) Scene->RemoveBuilding(*Box);
            for (auto* Group : Spawned) Group->Destroy();
        }
    };

    // 旧实体一直可用，临时碰撞不响应射线。生成失败或库存拒付时只撤销本次准备。
    for (const auto& Members : Edit.Groups)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (bFailDebrisSpawn) return false;
#endif
        auto* Group = GetWorld()->SpawnActor<AGHBuildingDebris>();
        if (!Group) return false;
        Spawned.Add(Group);
        const auto& Root = Edit.Parts[Members[0]];
        Group->Prepare(Root, Members.Num());
        if (Edit.Source)
        {
            const auto Relative = Root.Pose().GetRelativeTransform(Edit.Parts[0].Pose());
            Group->SetActorTransform(Relative * Edit.Source->GetActorTransform(), false, nullptr, ETeleportType::TeleportPhysics);
        }
    }
    for (int32 Slot = 0; Slot < Edit.Indices.Num(); ++Slot)
    {
        const int32 I = Edit.Indices[Slot];
        auto& Part = Edit.Next(Slot);
        Part.Body.Reset();
        if (!Part.Fixed()) continue;
        if (HomePieces.IsValidIndex(I) && Part.CanReuseBody(HomePieces[I]))
        {
            Part.Body = HomePieces[I].Body;
            continue;
        }
#if WITH_DEV_AUTOMATION_TESTS
        if (Scene->FailBlueprintPart >= 0 && I - HomePieces.Num() == Scene->FailBlueprintPart) return false;
#endif
        auto* Box = Scene->MakeStockBody(Part);
        if (!Box) return false;
        Staged.Add(Box);
        Part.Body = Box;
    }
    if (!Charge()) return false;
    bCommitted = true;

    // 钻削保留原刚体，清理或二次断裂才移交整组。
    FVector Center{}, Velocity{}, Spin{};
    if (Edit.Source && (!Spawned.IsEmpty() || Edit.Parts[0].bRemoved))
    {
        auto* Body = CastChecked<UPrimitiveComponent>(Edit.Source->GetRootComponent());
        Center = Body->GetCenterOfMass();
        Velocity = Body->GetPhysicsLinearVelocity();
        Spin = Body->GetPhysicsAngularVelocityInRadians();
        Edit.Source->Destroy();
    }
    for (int32 Slot = 0; Slot < Edit.Indices.Num(); ++Slot)
    {
        const int32 I = Edit.Indices[Slot];
        auto& Part = Edit.Next(Slot);
        if (I == HomePieces.Num()) HomePieces.AddDefaulted();
        if (auto* Old = HomePieces[I].Body.Get(); Old && Old != Part.Body.Get()) Scene->RemoveBuilding(*Old);
        HomePieces[I] = MoveTemp(Part);
    }
    ++BuildRevision;
    UpdateBuildingGrid(Edit.Indices);
    RecordDelta(Edit.Indices);
    verify(SyncBuildings(*Scene, Edit.Indices));
    for (auto* Group : Spawned)
    {
        if (Edit.Source) Group->InheritMotion(Center, Velocity, Spin);
        else Group->ApplyReleaseImpulse(HomePieces, Edit.Impacts, Edit.BlastCenter);
    }
    // 挂点必须在本次提交内复核，不能等下一帧补墙后再判定原材料是否还在。
    OnPartsChanged.Broadcast(HomePieces, Edit.Indices);
    OnRevisionPublished.Broadcast();
    return true;
}

bool UGHBuildingState::Dismantle(const FPiece& Target, TFunctionRef<bool()> CommitCost)
{
    if (!GetOwner()->HasAuthority() || Target.bRemoved) return false;
    if (!Target.GroupId)
    {
        if (!Target.Body.IsValid()) return false;
        const int32 Index = Target.Body->PieceIndex;
        if (!HomePieces.IsValidIndex(Index) || HomePieces[Index].Id != Target.Id) return false;
        return CommitConstruction({.Retired = MakeArrayView(&Index, 1)}, CommitCost);
    }
    auto* Scene = ActiveScene();
    auto* Group = Scene ? Scene->FindDebris(Target.GroupId) : nullptr;
    if (!Group || !Group->IsActiveGroup()) return false;
    const auto Changed = DebrisIndices.FindRef(Target.GroupId);
    if (Changed.Num() != Group->GetMembers().Num()) return false;
    TArray<FPiece> Parts;
    Parts.Reserve(Changed.Num());
    for (int32 I : Changed)
    {
        auto& Part = Parts.Add_GetRef(HomePieces[I]);
        Part.GroupId = 0;
        Part.bRemoved = true;
    }
    return Commit({Parts, Changed, {}, Group}, CommitCost);
}

bool UGHBuildingState::CutDebris(AGHBuildingDebris& Group, int32 TargetPiece, FVector Point, double Radius)
{
    auto* Scene = ActiveScene();
    if (!GetOwner()->HasAuthority() || !Scene || !Group.IsActiveGroup() ||
        Scene->FindDebris(TargetPiece) != &Group) return false;
    const auto Members = DebrisMembers(TargetPiece);
    const auto& Shapes = Group.GetMembers();
    if (Members.Num() != Shapes.Num()) return false;
    const FVector Local = Group.GetActorTransform().InverseTransformPosition(Point);
    int32 Index = INDEX_NONE;
    FVector CutPoint = FVector::ZeroVector;
    double Best = 4.;
    for (int32 I = 0; I < Shapes.Num(); ++I)
    {
        const auto& Member = Shapes[I];
        const FVector P = Member.Relative.InverseTransformPosition(Local);
        const double Distance = Member.LocalDistanceSquared(P);
        if (Distance >= Best) continue;
        Best = Distance;
        Index = Members[I];
        CutPoint = P;
    }
    if (Index == INDEX_NONE) return false;
    FPiece Next = HomePieces[Index];
    if (!Next.CutLocal(CutPoint, Radius)) return false;
    if (Next.Drill.Remaining <= 0 && !Members.ContainsByPredicate([&](int32 I)
        { return I != Index && HomePieces[I].Drill.Remaining > 0; }))
        return Dismantle(HomePieces[Index]);
    return Commit({MakeArrayView(&Next, 1), MakeArrayView(&Index, 1), {}, &Group});
}

bool UGHBuildingState::SplitDebris(AGHBuildingDebris& Source, double Speed, FVector LocalPoint)
{
    auto* Scene = ActiveScene();
    const int32 Id = Source.GetGroupId();
    if (!GetOwner()->HasAuthority() || !Scene || !Source.IsActiveGroup() || Scene->FindDebris(Id) != &Source)
        return false;
    const auto Changed = DebrisIndices.FindRef(Id);
    if (Changed.Num() < 2 || Changed.Num() != Source.GetMembers().Num()) return false;
    TArray<FPiece> Parts;
    Parts.Reserve(Changed.Num());
    double Best = DBL_MAX;
    int32 TargetId = 0;
    for (int32 I = 0; I < Changed.Num(); ++I)
    {
        Parts.Add(HomePieces[Changed[I]]);
        const auto& Member = Source.GetMembers()[I];
        const double Distance = Member.LocalDistanceSquared(Member.Relative.InverseTransformPosition(LocalPoint));
        if (Distance >= Best) continue;
        Best = Distance;
        TargetId = Member.Id;
    }
    TArray<TArray<int32>> Groups;
    if (!PlanDebrisSplit(Parts, TargetId, Speed, GH::Debug::Read(GetWorld(), EGHParam::ImpactSpeed), Groups) ||
        !Commit({Parts, Changed, Groups, &Source})) return false;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven debris split group=%d target=%d speed=%.1f members=%d groups=%d"),
        Id, TargetId, Speed, Changed.Num(), Groups.Num());
    return true;
}
