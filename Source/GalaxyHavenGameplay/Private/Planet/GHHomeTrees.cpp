#include "Planet/GHHomeScene.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

int32 AGHHomeScene::TreeId(const UPrimitiveComponent* Body) const
{
    if (!Body || Body->GetOwner() != this || !Body->ComponentHasTag(TEXT("HomeTree"))) return INDEX_NONE;
    for (const auto& Pair : Trunks)
        if (Pair.Value.Get() == Body) return Pair.Key;
    return INDEX_NONE;
}

void AGHHomeScene::SyncTrees()
{
    const auto Field = State->Home().Terrain();
    for (const auto& Tree : Field->Trees())
    {
        if (Field->TreeRemoved(Tree.Id))
        {
            if (auto* Old = Trunks.FindRef(Tree.Id).Get()) Old->DestroyComponent();
            Trunks.Remove(Tree.Id);
            continue;
        }
        if (Trunks.FindRef(Tree.Id).IsValid()) continue;

        // 只有树干阻挡角色、工具和建筑。树冠、草丛不参与碰撞。
        const FVector Up = Tree.RootM.GetSafeNormal();
        const double Top = Tree.HeightM * .6;
        constexpr double Buried = .3;
        auto* Body = NewObject<UCapsuleComponent>(this);
        Body->ComponentTags.Add(TEXT("HomeTree"));
        Body->SetMobility(EComponentMobility::Static);
        Body->InitCapsuleSize(float(Tree.RadiusM * 100.), float((Top + Buried) * 50.));
        Body->SetWorldLocationAndRotation(GH::Planet::HomeCenter + Tree.RootM * 100. + Up * ((Top - Buried) * 50.),
            FQuat::FindBetweenNormals(FVector::UpVector, Up));
        Body->SetGenerateOverlapEvents(false);
        Body->SetCollisionObjectType(ECC_WorldDynamic);
        Body->SetCollisionResponseToAllChannels(ECR_Block);
        Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Body->RegisterComponent();
        if (!Body->IsRegistered() || !Body->IsPhysicsStateCreated())
        {
            bReady = false;
            State->Home().Fail(INVTEXT("树木碰撞创建失败，请重新连接服务器。"));
            return;
        }
        Trunks.Add(Tree.Id, Body);
    }
}

TArray<int32> AGHHomeScene::UnsupportedTrees(const TSet<FIntVector>& Points) const
{
    // 先用切口与断面的包围盒筛选。只有根部射线周围的网格角点发生过变化才查碰撞。
    FBox Bounds(ForceInit);
    for (const auto& P : Points) Bounds += FVector(P);
    Bounds = Bounds.ExpandBy(1.5);
    const auto Changed = [&](FVector Root)
    {
        if (!Bounds.IsInsideOrOn(Root)) return false;
        for (int32 Z = FMath::CeilToInt(Root.Z - 1.5); Z <= Root.Z + 1.5; ++Z)
        for (int32 Y = FMath::CeilToInt(Root.Y - 1.5); Y <= Root.Y + 1.5; ++Y)
        for (int32 X = FMath::CeilToInt(Root.X - 1.5); X <= Root.X + 1.5; ++X)
            if (Points.Contains(FIntVector(X,Y,Z))) return true;
        return false;
    };

    TArray<int32> Lost;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TreeRoot), true);
    const FCollisionObjectQueryParams Ground(ECC_WorldStatic);
    for (const auto& Tree : State->Home().Terrain()->Trees())
    {
        if (!Trunks.Contains(Tree.Id) || !Changed(Tree.RootM)) continue;
        const FVector Root = GH::Planet::HomeCenter + Tree.RootM * 100.;
        const FVector Up = Tree.RootM.GetSafeNormal();
        FHitResult Hit;
        if (!GetWorld()->LineTraceSingleByObjectType(Hit, Root + Up * 50., Root - Up * 35., Ground, Query) ||
            Hit.GetActor() != this || !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
            Lost.Add(Tree.Id);
    }
    return Lost;
}
