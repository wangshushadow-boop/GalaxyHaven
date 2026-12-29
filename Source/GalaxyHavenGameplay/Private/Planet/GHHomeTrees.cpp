#include "Planet/GHHomeTrees.h"
#include "Planet/GHHomeScene.h"
#include "Algo/BinarySearch.h"
#include "Components/CapsuleComponent.h"
#include "Planet/GHChunkStreaming.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

namespace GH::Planet
{
    bool TreeHasGround(const UWorld& World, const AActor& Owner, const FTree& Tree)
    {
        const FVector Root = FrameFor(&World).ToWorld(Tree.RootM);
        const FVector Up = Tree.RootM.GetSafeNormal();
        FHitResult Hit;
        return World.LineTraceSingleByObjectType(Hit, Root + Up * 50., Root - Up * 35.,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(TreeRoot), true)) &&
            Hit.GetActor() == &Owner && Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"));
    }

    FTrunk::FTrunk(const FPlanetFrame& Frame, const FTree& Tree)
    {
        Up = Tree.RootM.GetSafeNormal();
        const double Top = Tree.HeightM * 60.;
        constexpr double Buried = 30.;
        Center = Frame.ToWorld(Tree.RootM) + Up * ((Top - Buried) * .5);
        Radius = Tree.RadiusM * 100.;
        HalfHeight = FMath::Max(Radius, (Top + Buried) * .5);
    }

    FBox FTrunk::Bounds() const
    {
        return FBox::BuildAABB(Center, Up.GetAbs() * (HalfHeight - Radius) + FVector(Radius));
    }

    UCapsuleComponent* FTrunk::Install(AActor& Owner) const
    {
        auto* Body = NewObject<UCapsuleComponent>(&Owner, NAME_None, RF_Transient);
        Body->ComponentTags.Add(TEXT("HomeTree"));
        Body->SetMobility(EComponentMobility::Static);
        Body->InitCapsuleSize(float(Radius), float(HalfHeight));
        Body->SetWorldLocationAndRotation(Center, FQuat::FindBetweenNormals(FVector::UpVector, Up));
        Body->SetGenerateOverlapEvents(false);
        Body->SetCollisionObjectType(ECC_WorldDynamic);
        Body->SetCollisionResponseToAllChannels(ECR_Block);
        Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Body->RegisterComponent();
        if (Body->IsRegistered() && Body->IsPhysicsStateCreated()) return Body;
        Body->DestroyComponent();
        return nullptr;
    }
}

bool AGHHomeScene::IsTreeActive(int32 Id) const
{
    return Trunks.FindRef(Id).IsValid();
}

int32 AGHHomeScene::TreeId(const UPrimitiveComponent* Body) const
{
    if (!Body || Body->GetOwner() != this || !Body->ComponentHasTag(TEXT("HomeTree"))) return INDEX_NONE;
    for (const auto& Pair : Trunks)
        if (Pair.Value.Get() == Body) return Pair.Key;
    return INDEX_NONE;
}

void AGHHomeScene::RemoveTrees(TConstArrayView<int32> Ids)
{
    if (Ids.IsEmpty()) return;
    const auto Trees = State->Planet().Terrain()->Trees();
    TArray<int32> Changed;
    for (int32 Id : Ids)
    {
        if (auto* Old = Trunks.FindRef(Id).Get()) Old->DestroyComponent();
        Trunks.Remove(Id);
        // 即使本端没有树干碰撞，也必须移除远景树。
        const int32 Index = Algo::BinarySearchBy(Trees, Id, &GH::Planet::FTree::Id);
        if (Index != INDEX_NONE) Changed.Add(Index);
    }
    if (!Changed.IsEmpty()) OnTreeSlotsChanged.Broadcast(Changed);
}

bool AGHHomeScene::SyncTrees(TConstArrayView<FIntVector> ChangedKeys, TConstArrayView<int32> Restored)
{
    using GH::Planet::FTrunk;
    const auto& Frame = State->Planet().Frame();
    const auto Field = State->Planet().Terrain();
    const auto Trees = Field->Trees();
    // 天然位置在本次访问内不变。索引只存槽位，砍伐和冲毁记录始终按编号查询。
    if (TreeSlots.IsEmpty())
    {
        for (int32 I = 0; I < Trees.Num(); ++I)
        {
            const auto Range = GH::Planet::FChunkBox::FromWorld(Frame, FTrunk(Frame, Trees[I]).Bounds());
            if (Range) Range->Visit([&](FIntVector Key) { TreeSlots.FindOrAdd(Key).Add(I); });
        }
    }
    TSet<int32> Candidates;
    if (!Restored.IsEmpty())
    {
        for (int32 Slot : Restored) Candidates.Add(Slot);
    }
    else if (ChangedKeys.IsEmpty())
    {
        for (int32 I = 0; I < Trees.Num(); ++I) Candidates.Add(I);
    }
    else
    {
        for (const auto Key : ChangedKeys)
            if (const auto* Slots = TreeSlots.Find(Key)) Candidates.Append(*Slots);
    }
    TArray<int32> Changed;
    for (const int32 I : Candidates)
    {
        const auto& Tree = Trees[I];
        const FTrunk Trunk(Frame, Tree);
        if (Field->TreeRemoved(Tree.Id) || !WantsCollision(Trunk.Bounds()))
        {
            if (auto* Old = Trunks.FindRef(Tree.Id).Get()) Old->DestroyComponent();
            if (Trunks.Remove(Tree.Id)) Changed.Add(I);
            continue;
        }
        if (IsTreeActive(Tree.Id)) continue;
        auto* Body = Trunk.Install(*this);
        if (!Body)
        {
            bReady = false;
            State->Planet().Fail(INVTEXT("树木碰撞创建失败，请重新连接服务器。"));
            return false;
        }
        Trunks.Add(Tree.Id, Body);
        Changed.Add(I);
    }
    // 释放订阅时还原天然远景，即使该处没有安装树干碰撞。
    if (!Restored.IsEmpty()) OnTreeSlotsChanged.Broadcast(Restored);
    else if (!ChangedKeys.IsEmpty() && !Changed.IsEmpty()) OnTreeSlotsChanged.Broadcast(Changed);
    return !Changed.IsEmpty();
}

bool AGHHomeScene::PrepareTrees(const TMap<FIntVector, float>& Samples, TArray<int32>& Roots)
{
    // 先用切口与断面的包围盒筛选。只有根部射线周围的网格角点发生过变化才查碰撞。
    FBox Bounds(ForceInit);
    for (const auto& Sample : Samples) Bounds += FVector(Sample.Key);
    Bounds = Bounds.ExpandBy(1.5);
    const auto Changed = [&](FVector Root)
    {
        if (!Bounds.IsInsideOrOn(Root)) return false;
        for (int32 Z = FMath::CeilToInt(Root.Z - 1.5); Z <= Root.Z + 1.5; ++Z)
        for (int32 Y = FMath::CeilToInt(Root.Y - 1.5); Y <= Root.Y + 1.5; ++Y)
        for (int32 X = FMath::CeilToInt(Root.X - 1.5); X <= Root.X + 1.5; ++X)
            if (Samples.Contains(FIntVector(X,Y,Z))) return true;
        return false;
    };

    const auto Field = State->Planet().Terrain();
    const auto Trees = Field->Trees();
    bool bComplete = true;
    for (int32 I = 0; I < Trees.Num(); ++I)
    {
        const auto& Tree = Trees[I];
        if (Field->TreeRemoved(Tree.Id) || !Changed(Tree.RootM)) continue;
        Roots.Add(I);
        const FVector Root = State->Planet().Frame().ToWorld(Tree.RootM);
        if (!EnsureMovement(Root, Root, 50.)) bComplete = false;
    }
    return bComplete;
}

TArray<int32> AGHHomeScene::UnsupportedTrees(TConstArrayView<int32> Roots) const
{
    TArray<int32> Lost;
    const auto Trees = State->Planet().Terrain()->Trees();
    for (int32 I : Roots)
    {
        const auto& Tree = Trees[I];
        if (!GH::Planet::TreeHasGround(*GetWorld(), *this, Tree)) Lost.Add(Tree.Id);
    }
    return Lost;
}
