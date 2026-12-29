#pragma once

#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildingView.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/FileHelper.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building::NetworkChecks
{
    // 以独立构件网格为准，核对合批后的世界坐标、绕序和面色。
    inline bool MatchesVisual(const UDynamicMeshComponent& Model, int32 First,
        const UE::Geometry::FDynamicMesh3& Expected, const FTransform& Pose)
    {
        const auto* Mesh = Model.GetMesh();
        if (!Mesh || First+Expected.TriangleCount() > Mesh->TriangleCount() ||
            !Mesh->HasAttributes() || !Mesh->Attributes()->HasPrimaryColors()) return false;
        const auto* Colors = Mesh->Attributes()->PrimaryColors();
        const auto* Paint = Expected.Attributes()->PrimaryColors();
        const auto& Frame = Model.GetComponentTransform();
        for (int32 I : Expected.TriangleIndicesItr())
        {
            if (!Colors->IsSetTriangle(First+I)) return false;
            const auto A = Mesh->GetTriangle(First+I), B = Expected.GetTriangle(I);
            const auto C = Colors->GetTriangle(First+I), D = Paint->GetTriangle(I);
            for (int32 J = 0; J < 3; ++J)
                if (!Frame.TransformPosition(Mesh->GetVertex(A[J])).Equals(Pose.TransformPosition(Expected.GetVertex(B[J])),.01) ||
                    !Colors->GetElement(C[J]).Equals(Paint->GetElement(D[J]))) return false;
        }
        return true;
    }

    inline bool StaticScene(const AGHGalaxyGameState& State, int32 Expected)
    {
        TInlineComponentArray<UGHBuildingBox*> Boxes;
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        State.Planet().Scene()->GetComponents(Boxes);
        State.Planet().Scene()->GetComponents(Models);
        int32 Fixed = 0, Batches = 0;
        TSet<int32> Occupied;
        TMap<const UDynamicMeshComponent*,int32> NextTriangle;
        for (const auto* M : Models)
        {
            const bool bBatch = M->ComponentHasTag(TEXT("HomeBuildingBatch"));
            if (!bBatch && !M->ComponentHasTag(TEXT("HomeBuildingDrilled"))) continue;
            if (!M->IsRegistered() || !M->IsVisible() || M->IsCollisionEnabled()) return false;
            if (bBatch) ++Batches;
            NextTriangle.Add(M,0);
        }
        const auto& Parts = State.Planet().Structures().Pieces();
        for (const auto& Part : Parts)
        {
            if (Part.Fixed())
            {
                const auto* Box = Part.Body.Get();
                if (!Box || !Box->IsRegistered() || !Box->IsCollisionEnabled() || Part.GroupId ||
                    !Parts.IsValidIndex(Box->PieceIndex) || &Parts[Box->PieceIndex] != &Part) return false;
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
                if (!Part.Drill.Edited()) Occupied.Add(Box->PieceIndex/FBuildingView::BatchSize);
                const auto Reference = FBuildingView::BodyMesh(Part);
                bool bFound = false;
                for (auto It = NextTriangle.CreateIterator(); It; ++It)
                {
                    const auto* Model = It.Key();
                    if (Model->GetAttachParent() != (Part.Drill.Edited() ? Box : nullptr) ||
                        !MatchesVisual(*Model,It.Value(),Reference,Pose)) continue;
                    It.Value() += Reference.TriangleCount();
                    if (It.Value() == Model->GetMesh()->TriangleCount()) It.RemoveCurrent();
                    bFound = true;
                    break;
                }
                if (!bFound) return false;
                ++Fixed;
            }
            else if (Part.Body.IsValid()) return false;
        }
        return Fixed == Expected && Batches == Occupied.Num() && NextTriangle.IsEmpty() && Boxes.IsEmpty();
    }

    inline bool DebrisVisual(const AGHBuildingDebris& Group)
    {
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        Group.GetComponents(Models);
        const UDynamicMeshComponent* Visual = nullptr;
        for (const auto* Model : Models)
        {
            if (!Model->ComponentHasTag(TEXT("HomeDebrisVisual"))) continue;
            if (Visual || !Model->IsRegistered() || Model->IsCollisionEnabled() ||
                Model->GetAttachParent() != Group.GetRootComponent()) return false;
            Visual = Model;
        }
        int32 First = 0;
        for (const auto& Member : Group.GetMembers())
        {
            if (!Member.BoxCount()) continue;
            const auto Mesh = FBuildingView::BodyMesh(Member);
            if (!Visual || !Mesh.TriangleCount() ||
                !MatchesVisual(*Visual,First,Mesh,Member.Relative * Group.GetActorTransform())) return false;
            First += Mesh.TriangleCount();
        }
        return First ? Visual->GetMesh()->TriangleCount() == First : !Visual;
    }

    inline bool Shape(const AGHBuildingDebris& Group, const TArray<FPiece>& Pieces, int32 Count, double& Movement)
    {
        const auto* Body = Cast<UDynamicMeshComponent>(Group.GetRootComponent());
        if (!Body || !Body->IsCollisionEnabled() || !Body->IsSimulatingPhysics() || Group.HasAuthority() ||
            Group.GetMembers().Num() != Count)
            return false;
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
            const auto Now = Member.Relative * Group.GetActorTransform();
            Movement = FMath::Max(Movement, FVector::Dist(Part->Pose().GetLocation(), Now.GetLocation()));
            Seen.Add(Member.Id);
        }
        return ShapeIndex == Shapes.Num() && DebrisVisual(Group);
    }
}
