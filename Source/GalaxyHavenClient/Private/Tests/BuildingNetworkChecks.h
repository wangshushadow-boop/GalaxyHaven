#pragma once

#include "Building/GHBuildingDebris.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/FileHelper.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building::NetworkChecks
{
    inline bool StaticScene(const AGHGalaxyGameState& State, int32 Expected)
    {
        TInlineComponentArray<UGHBuildingBox*> Boxes;
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        State.Home().Scene()->GetComponents(Boxes);
        State.Home().Scene()->GetComponents(Models);
        int32 Fixed = 0, Visible = 0, Attached = 0;
        for (const auto* M : Models)
            if (M->IsRegistered() && M->ComponentHasTag(TEXT("HomeBuildingVisual"))) ++Visible;
        for (const auto& Part : State.Structures().Pieces())
        {
            if (Part.Fixed())
            {
                const auto* Box = Part.Body.Get();
                if (!Box || !Box->IsRegistered() || !Box->IsCollisionEnabled() || Part.GroupId) return false;
                const auto Pose = Part.Pose();
                // 逐盒消去已匹配的真实碰撞。钻损允许多盒，主盒原点可以偏离模型中心。
                for (int32 BoxIndex = 0; BoxIndex < Part.BoxCount(); ++BoxIndex)
                {
                    const FBox Shape = Part.LocalBox(BoxIndex);
                    const auto Index = Boxes.IndexOfByPredicate([&](const UGHBuildingBox* B)
                    {
                        return Part.Owns(B) && B->IsRegistered() && B->IsCollisionEnabled() &&
                            B->GetComponentLocation().Equals(Pose.TransformPosition(Shape.GetCenter()), .1) &&
                            B->GetComponentQuat().Equals(Pose.GetRotation(), .001) &&
                            B->GetUnscaledBoxExtent().Equals(Shape.GetExtent(), .1);
                    });
                    if (Index == INDEX_NONE) return false;
                    Boxes.RemoveAtSwap(Index);
                }
                int32 Count = 0;
                for (const auto* M : Models)
                    if (M->GetAttachParent() == Box && M->ComponentHasTag(TEXT("HomeBuildingVisual")) &&
                        M->IsRegistered() && !M->IsCollisionEnabled() && M->GetComponentTransform().Equals(Pose,.1))
                        ++Count;
                if (Count != 1) return false;
                Attached += Count;
                ++Fixed;
            }
            else if (Part.Body.IsValid()) return false;
        }
        return Fixed == Expected && Visible == Attached && Boxes.IsEmpty();
    }

    inline bool Shape(const AGHBuildingDebris& Group, const TArray<FPiece>& Pieces, int32 Count, double& Movement)
    {
        const auto* Body = Cast<UDynamicMeshComponent>(Group.GetRootComponent());
        if (!Body || !Body->IsCollisionEnabled() || !Body->IsSimulatingPhysics() || Group.HasAuthority() ||
            Group.GetMembers().Num() != Count)
            return false;
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        Group.GetComponents(Models);
        int32 Visible = 0;
        for (const auto* M : Models)
            if (M->IsRegistered() && M->ComponentHasTag(TEXT("HomeDebrisVisual")) && !M->IsCollisionEnabled()) ++Visible;
        const auto& Shapes = Body->GetSimpleCollisionShapes().BoxElems;
        int32 ShapeIndex = 0;
        TSet<int32> Seen;
        FTransform Original;
        for (const auto& Member : Group.GetMembers())
        {
            const auto* Part = Pieces.FindByPredicate([&](const FPiece& P) { return P.Id == Member.Id; });
            if (!Part || Part->GroupId != Group.GetGroupId() || Part->Fixed() || Part->bRemoved ||
                Seen.Contains(Member.Id) || Part->Kind != Member.Kind ||
                Part->Spec != Member.Spec || Part->Drill != Member.Drill) return false;
            // 还原脱落瞬间的整组坐标系，每个成员都必须回到原先的模型中心和朝向。
            if (Seen.IsEmpty()) Original = Member.Relative.Inverse() * Part->Pose();
            if (!(Member.Relative * Original).Equals(Part->Pose(), .01)) return false;
            for (int32 BoxIndex = 0; BoxIndex < Part->BoxCount(); ++BoxIndex)
            {
                const FBox ShapePart = Part->LocalBox(BoxIndex);
                if (!Shapes.IsValidIndex(ShapeIndex)) return false;
                const auto& Box = Shapes[ShapeIndex++];
                if (!Box.Center.Equals(Member.Relative.TransformPosition(ShapePart.GetCenter()), .01) ||
                    !Box.Rotation.Quaternion().Equals(Member.Relative.GetRotation(), .001) ||
                    !FVector(Box.X, Box.Y, Box.Z).Equals(ShapePart.GetExtent() * 2, .01)) return false;
            }
            const bool bShown = Models.ContainsByPredicate([&](const UDynamicMeshComponent* M)
                {
                    return M->IsRegistered() && M->ComponentHasTag(TEXT("HomeDebrisVisual")) &&
                        M->GetRelativeTransform().Equals(Member.Relative, .01);
                });
            if (bShown != (Member.Drill.Remaining > 0.f)) return false;
            if (bShown) --Visible;
            const auto Now = Member.Relative * Group.GetActorTransform();
            Movement = FMath::Max(Movement, FVector::Dist(Part->Pose().GetLocation(), Now.GetLocation()));
            Seen.Add(Member.Id);
        }
        return !Visible && ShapeIndex == Shapes.Num();
    }
}
