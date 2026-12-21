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
    // 恢复、重建等测试只需约定时刻的一次结构损失。标记只表示本端已就绪，
    // 由本次专服测试预先指定目标，客户端仍须等待真正的权威增量。
    inline bool SignalLoss(const FGHBuildRequest& Request)
    {
        FString Session;
        if (!FParse::Value(FCommandLine::Get(), TEXT("GHLossSession="), Session)) return false;
        const auto Marker = FString::Printf(TEXT("loss-%d-%d-%d"), Request.Revision, Request.TargetId, Request.GroupId);
        return FFileHelper::SaveStringToFile(TEXT("ready"), *(Session / Marker));
    }

    // 玩家面向地基的 -X 侧。晚加入时先由甲独自建造，挖掘场景还需要后方一块齐平地基。
    inline bool FindSite(AGHPlanetCharacter& A, const AGHPlanetCharacter* B, bool bDig, FGHBuildRequest& Request)
    {
        const FVector Mid = B ? (A.GetActorLocation() + B->GetActorLocation()) * .5 : A.GetActorLocation();
        const FVector Up = (Mid - Planet::HomeCenter).GetSafeNormal();
        const FVector Side = B ? B->GetActorLocation() - A.GetActorLocation() : A.GetActorRightVector();
        const FVector Across = Up.Cross(Side).GetSafeNormal();
        for (double Angle : {0., 90., -30., 30., -60., 60.})
        for (double Range : {600., 560., 650., 700., 500.})
        for (double Sign : {1., -1.})
        {
            const FVector Front = Across.RotateAngleAxis(Angle, Up) * Sign;
            const FVector Eye = Mid + Front * Range + Up * 200;
            FPiece Plan;
            if (A.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Plan, Request) != EPlacement::Ready) continue;
            const auto Direction = Plan.Floor.InverseTransformVector(Front);
            const int32 Turns = (24 + FMath::RoundToInt(FMath::Atan2(Direction.Y, Direction.X) * 12 / UE_PI)) % 24;
            if (A.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Plan, Request) != EPlacement::Ready) continue;
            if (!bDig) return true;
            // 只搜索静态地表，不生成测试专用构件。后续放置仍由真实请求复核。
            const FVector Z = Plan.Floor.GetUnitAxis(EAxis::Z);
            bool bClear = Plan.FoundationDepth < 150;
            for (double X : {208., 400., 592.})
            for (double Y : {-192., 0., 192.})
            {
                const FVector P = Plan.Floor.TransformPosition(FVector(X, Y, 0));
                FHitResult Hit;
                bClear &= A.GetWorld()->LineTraceSingleByObjectType(Hit, P + Z * 240, P - Z * 240,
                    FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(TestFooting), true)) &&
                    Z.Dot(P - Hit.ImpactPoint) > 1;
            }
            if (!bClear) continue;
            const FVector P = Plan.Floor.TransformPosition(FVector(-235, 0, 130));
            FHitResult TestHit;
            if (A.TraceBrush(Planet::ETool::Dig, P, -Z, TestHit) != Planet::EBrushResult::Ready) continue;
            return true;
        }
        return false;
    }

    // 不能只数网络记录。静态碰撞或模型若没随成员移交，清理后重建时会出现重影。
    inline bool StaticScene(const AGHGalaxyGameState& State, int32 Expected)
    {
        TInlineComponentArray<UGHBuildingBox*> Boxes;
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        State.GetHomeScene()->GetComponents(Boxes);
        State.GetHomeScene()->GetComponents(Models);
        int32 Fixed = 0, Visible = 0, Attached = 0;
        for (const auto* M : Models)
            if (M->IsRegistered() && M->ComponentHasTag(TEXT("HomeBuildingVisual"))) ++Visible;
        for (const auto& Part : State.GetHomePieces())
        {
            if (Part.Fixed())
            {
                const auto* Box = Part.Body.Get();
                if (!Box || !Box->IsRegistered() || !Box->IsCollisionEnabled() || Part.GroupId) return false;
                const auto Pose = Part.Pose();
                // 逐盒消去已匹配的真实碰撞。封边、开口和梯段允许多盒，主盒原点可以偏离模型中心。
                for (const auto& Shape : Part.CollisionBoxes())
                {
                    const auto Index = Boxes.IndexOfByPredicate([&](const UGHBuildingBox* B)
                    {
                        return Part.Owns(B) && B->IsRegistered() && B->IsCollisionEnabled() &&
                            B->GetComponentLocation().Equals(Pose.TransformPosition(Shape.Center), .1) &&
                            B->GetComponentQuat().Equals(Pose.GetRotation(), .001) &&
                            B->GetUnscaledBoxExtent().Equals(Shape.Extent, .1);
                    });
                    if (Index == INDEX_NONE) return false;
                    Boxes.RemoveAtSwap(Index);
                }
                int32 Count = 0;
                for (const auto* M : Models)
                    if (M->GetAttachParent() == Box && M->ComponentHasTag(TEXT("HomeBuildingVisual")) &&
                        M->IsRegistered() && !M->IsCollisionEnabled() && M->GetComponentTransform().Equals(Pose,.1))
                        ++Count;
                if (!Count || (Part.Kind != EPart::Block && Count != 1)) return false;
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
                Seen.Contains(Member.Id) || uint8(Part->Kind) != Member.Kind || Part->Slot != Member.Slot ||
                !FMath::IsNearlyEqual(Part->FoundationDepth, Member.FoundationDepth, .01)) return false;
            // 还原脱落瞬间的整组坐标系，每个成员都必须回到原先的模型中心和朝向。
            if (Seen.IsEmpty()) Original = Member.Relative.Inverse() * Part->Pose();
            if (!(Member.Relative * Original).Equals(Part->Pose(), .01)) return false;
            for (const auto& ShapePart : Member.Piece().CollisionBoxes())
            {
                if (!Shapes.IsValidIndex(ShapeIndex)) return false;
                const auto& Box = Shapes[ShapeIndex++];
                if (!Box.Center.Equals(Member.Relative.TransformPosition(ShapePart.Center), .01) ||
                    !Box.Rotation.Quaternion().Equals(Member.Relative.GetRotation(), .001) ||
                    !FVector(Box.X, Box.Y, Box.Z).Equals(ShapePart.Extent * 2, .01)) return false;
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

    inline bool AimRoof(AGHPlanetCharacter& Player, const AGHBuildingDebris& Group, FGHBuildRequest& Request)
    {
        const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
        const auto Pose = Group.GetMembers()[0].Relative * Group.GetActorTransform();
        FPiece Plan;
        for (double X : {0., -155., 155.})
        for (double Y : {0., -155., 155.})
        {
            const auto Aim = (Pose.TransformPosition(FVector(X, Y, 0)) - Eye).GetSafeNormal();
            if (Player.PreviewDismantle(Eye, Aim, Plan, Request) == EPlacement::Ready &&
                Request.GroupId == Group.GetGroupId()) return true;
        }
        return false;
    }
}
