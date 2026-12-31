#include "Building/GHBuildingState.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHModuleGround.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHChunkStreaming.h"

using namespace GH::Building;

namespace GH::Building
{
    // 固定结构和移动残件共用紧凑变更表。Indices 指向现场，Groups 指向 Parts。
    struct FBuildingCommit
    {
        TArrayView<FPiece> Parts;
        TConstArrayView<int32> Indices;
        TConstArrayView<TArray<int32>> Groups{};
        AGHBuildingDebris* Source = nullptr;
        TConstArrayView<FImpact> Impacts{};
        const FVector* BlastCenter = nullptr;
        const TMap<int32,int32>* FragmentSources = nullptr;
    };
}

bool FPiece::CanReuseBody(const FPiece& Previous) const
{
    return Previous.Active() && Fixed() && Previous.Id == Id &&
        Previous.Kind == Kind && Previous.Rotation == Rotation && Previous.Spec == Spec &&
        Previous.LocalCm == LocalCm && Previous.Twist == Twist && Previous.SubCm == SubCm &&
        Previous.Floor.Equals(Floor) && Previous.Drill == Drill;
}

EPlacement UGHBuildingState::ResolveSupports(FStructureEdit Edit, TConstArrayView<FImpact> Impacts,
    const FVector* BlastCenter, TFunctionRef<bool()> CommitCost, TSet<FIntVector>* DeferredChunks)
{
    if (!GetOwner()->HasAuthority()) return EPlacement::Stale;
    TArray<TArray<int32>> Groups;
    if (!PrepareStock(HomePieces,Grid(),Edit,LoadRules(*GetWorld()),Groups)) return EPlacement::Stale;
    const auto* Sources = Edit.FragmentSources.IsEmpty() ? nullptr : &Edit.FragmentSources;
    const auto Status = Commit({Edit.Pending, Edit.Changed, Groups, nullptr, Impacts, BlastCenter, Sources}, CommitCost);
    if (Status != EPlacement::Ready)
    {
        // 仅已结算的地基复核要自动重试。保留接触区而不缓存试算结果，重试时按最新接头再求解。
        if (DeferredChunks)
        {
            for (const auto& Members : Groups)
            for (int32 Slot : Members)
            {
                const auto Range = GH::Planet::FChunkBox::FromWorld(GH::Planet::FrameFor(GetWorld()), Edit.Pending[Slot].WorldBounds(),
                    GH::Planet::ContactMarginCm);
                if (Range) Range->Visit([&](FIntVector Key) { DeferredChunks->Add(Key); });
            }
        }
        return Status;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven support rev=%d changes=%d groups=%d"),
        BuildRevision, Edit.Changed.Num(), Groups.Num());
    return EPlacement::Ready;
}

EPlacement UGHBuildingState::Commit(const FBuildingCommit& Edit, TFunctionRef<bool()> Charge)
{
    auto* Scene = ActiveScene();
    if (!GetOwner()->HasAuthority() || !Scene || !Scene->IsReady() || bCommitting ||
        BuildRevision == MAX_int32 || Edit.Indices.IsEmpty() || Edit.Indices.Num() != Edit.Parts.Num()) return EPlacement::Stale;
    TGuardValue<bool> Lock(bCommitting, true);
    // 支撑求解可越过视距。移交前先保留整批脱落件的接触区，不能只检查组根。
    // 二次分裂沿用原动态组已保留的现场，不能再用脱落前的固定坐标。
    if (!Edit.Source)
    {
        bool bReady = true;
        for (const auto& Members : Edit.Groups)
            for (int32 Slot : Members)
                if (!Scene->EnsureArea(Edit.Parts[Slot].WorldBounds(), GH::Planet::ContactMarginCm)) bReady = false;
        if (!bReady)
        {
            // 一次性冲击留到接触区就绪再按原编号和碰撞体核对。绞车的持续拉力由下帧重算。
            for (const auto& Hit : Edit.Impacts)
                if (!Hit.Impulse.IsZero()) Scene->Impacts.Retain(Hit);
            Scene->bStepStructures |= Scene->Impacts.Num() > 0;
            return EPlacement::Pending;
        }
    }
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
        if (bFailDebrisSpawn) return EPlacement::Stale;
#endif
        auto* Group = GetWorld()->SpawnActor<AGHBuildingDebris>();
        if (!Group) return EPlacement::Stale;
        Spawned.Add(Group);
        const auto& Root = Edit.Parts[Members[0]];
        Group->Prepare(Root, Members.Num(), Edit.Source ? Edit.Source->FromFire() : bAdvancingBurns);
        if (Edit.Source)
        {
            const auto Relative = Root.Pose().GetRelativeTransform(Edit.Parts[0].Pose());
            Group->SetActorTransform(Relative * Edit.Source->GetActorTransform(), false, nullptr, ETeleportType::TeleportPhysics);
        }
    }
    for (int32 Slot = 0; Slot < Edit.Indices.Num(); ++Slot)
    {
        const int32 I = Edit.Indices[Slot];
        auto& Part = Edit.Parts[Slot];
        Part.Body.Reset();
        if (!Part.Fixed() || !Scene->WantsCollision(Part.WorldBounds())) continue;
        if (HomePieces.IsValidIndex(I) && Part.CanReuseBody(HomePieces[I]))
        {
            Part.Body = HomePieces[I].Body;
            continue;
        }
#if WITH_DEV_AUTOMATION_TESTS
        if (Scene->FailBlueprintPart >= 0 && I - HomePieces.Num() == Scene->FailBlueprintPart) return EPlacement::Stale;
#endif
        auto* Box = Scene->MakeStockBody(Part);
        if (!Box) return EPlacement::Stale;
        Staged.Add(Box);
        Part.Body = Box;
    }
    if (!Charge()) return EPlacement::Stale;
    bCommitted = true;

    // 成员不变的钻削复用原刚体。换组时从同一份运动状态释放所有新组。
    FVector Center{}, Velocity{}, Spin{};
    if (Edit.Source && (!Spawned.IsEmpty() || Edit.Parts[0].bRemoved))
    {
        auto* Body = CastChecked<UPrimitiveComponent>(Edit.Source->GetRootComponent());
        const auto Motion = Edit.Source->Motion.Read(*Body);
        Center = Motion.Center;
        Velocity = Motion.Linear;
        Spin = Motion.Angular;
        Edit.Source->Destroy();
    }
    for (int32 Slot = 0; Slot < Edit.Indices.Num(); ++Slot)
    {
        const int32 I = Edit.Indices[Slot];
        auto& Part = Edit.Parts[Slot];
        if (I == HomePieces.Num()) HomePieces.AddDefaulted();
        // 改挂地基时即使能复用碰撞体，旧授权也已终止。
        if (!Burns.IsEmpty() && (HomePieces[I].Body != Part.Body || HomePieces[I].FloorId != Part.FloorId ||
            Part.ModuleDamage < HomePieces[I].ModuleDamage))
            Extinguish(HomePieces[I].Id);
        if (auto* Old = HomePieces[I].Body.Get(); Old && Old != Part.Body.Get()) Scene->RemoveBuilding(*Old);
        HomePieces[I] = MoveTemp(Part);
    }
    ++BuildRevision;
    UpdateBuildingGrid(Edit.Indices);
    if (!Burns.IsEmpty() && !Edit.Source && !bAdvancingBurns) RecheckBurns();
    RecordDelta(Edit.Indices);
    verify(SyncBuildings(*Scene, Edit.Indices));
    for (auto* Group : Spawned)
    {
        if (Edit.Source) Group->InheritMotion(Center, Velocity, Spin);
        else Group->ApplyReleaseImpulse(HomePieces, Edit.Impacts, Edit.BlastCenter);
    }
    // 挂点必须在本次提交内复核，不能等下一帧补墙后再判定原材料是否还在。
    OnPartsChanged.Broadcast(HomePieces, Edit.Indices, Edit.FragmentSources);
    return EPlacement::Ready;
}

EPlacement UGHBuildingState::Dismantle(const FPiece& Target, TFunctionRef<bool()> CommitCost)
{
    auto* Scene = ActiveScene();
    if (!GetOwner()->HasAuthority() || !Scene || !FootingsReady() || Target.bRemoved) return EPlacement::Stale;
    if (!Target.GroupId)
    {
        if (!Module::EnsurePart(Scene, Target)) return EPlacement::Pending;
        if (!Target.Active()) return EPlacement::Stale;
        const int32 Index = Target.Body->PieceIndex;
        if (!HomePieces.IsValidIndex(Index) || HomePieces[Index].Id != Target.Id) return EPlacement::Stale;
        return CommitConstruction({.Retired = MakeArrayView(&Index, 1)}, CommitCost);
    }
    auto* Group = Scene->FindDebris(Target.GroupId);
    if (!Group || !Group->IsActiveGroup()) return EPlacement::Stale;
    const auto Changed = DebrisIndices.FindRef(Target.GroupId);
    if (Changed.Num() != Group->GetMembers().Num()) return EPlacement::Stale;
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

EPlacement UGHBuildingState::CutDebris(AGHBuildingDebris& Group, int32 TargetPiece, const FOpening& Cut, TFunctionRef<bool()> Authorized)
{
    auto* Scene = ActiveScene();
    if (!GetOwner()->HasAuthority() || !Scene || !Group.IsActiveGroup() ||
        Scene->FindDebris(TargetPiece) != &Group) return EPlacement::Stale;
    const auto Members = DebrisMembers(TargetPiece);
    if (Members.IsEmpty() || Members.Num() != Group.GetMembers().Num() || !Grid()) return EPlacement::Stale;
    FStructureEdit Edit;
    const auto Result = PlanOpening(Cut,Members,&Edit);
    if (Result != EPlacement::Ready) return Result;
    FStockModel Model{HomePieces,Edit,{}};
    TArray<TArray<int32>> Groups;
    if (!Edit.FragmentSources.IsEmpty() && !Model.Prepare(*Grid())) return EPlacement::Stale;
    if (!RegroupDebris(Edit.Pending,Groups)) return EPlacement::Stale;
    if (Groups.Num() == 1 && Groups[0].Num() == Members.Num() && Edit.FragmentSources.IsEmpty())
    {
        // 只改变局部形状时保留原刚体，未命中的同组成员不重复发布。
        Groups.Reset();
        int32 Write = 0;
        for (int32 I = 0; I < Members.Num(); ++I)
        {
            if (Edit.Pending[I].Drill == HomePieces[Members[I]].Drill) continue;
            Edit.Changed[Write] = Members[I];
            if (Write != I) Edit.Pending[Write] = MoveTemp(Edit.Pending[I]);
            ++Write;
        }
        Edit.Changed.SetNum(Write,EAllowShrinking::No);
        Edit.Pending.SetNum(Write,EAllowShrinking::No);
    }
    return Commit({Edit.Pending,Edit.Changed,Groups,&Group,{},nullptr,&Edit.FragmentSources}, Authorized);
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
        Commit({Parts, Changed, Groups, &Source}) != EPlacement::Ready) return false;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven debris split group=%d target=%d speed=%.1f members=%d groups=%d"),
        Id, TargetId, Speed, Changed.Num(), Groups.Num());
    return true;
}
