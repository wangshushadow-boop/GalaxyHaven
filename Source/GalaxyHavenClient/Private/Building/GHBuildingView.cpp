#include "Building/GHBuildingView.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInterface.h"

namespace GH::Building
{
    using namespace UE::Geometry;

    // 按面写入顶点色，沿用家园的无光照材质。预览只绘制边框，保留瞄准视野。
    static FDynamicMesh3 MakeMesh(const FPiece& Part, TOptional<bool> Preview)
    {
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const auto Box = [&](FVector P, FVector E, FColor Tint)
        {
            for (int32 Axis = 0; Axis < 3; ++Axis)
            for (int32 Sign : {-1, 1})
            {
                const int32 A = (Axis + 1) % 3, B = (Axis + 2) % 3;
                FVector Face = P, U(0), V(0);
                Face[Axis] += Sign * E[Axis];
                U[A] = E[A] * Sign;
                V[B] = E[B];
                const float Shade = Preview.IsSet() ? 1.f : Axis == 2 ? (Sign > 0 ? 1.f : .28f) : Axis ? .55f : .77f;
                const auto Color = FLinearColor(Tint) * Shade;
                const int32 I = Mesh.VertexCount();
                for (const FVector& Corner : {Face-U-V, Face-U+V, Face+U+V, Face+U-V})
                {
                    Mesh.AppendVertex(Corner);
                    Colors->AppendElement(FVector4f(Color.R, Color.G, Color.B, 1));
                }
                for (const auto& T : {FIndex3i(I,I+1,I+2), FIndex3i(I,I+2,I+3)})
                    Colors->SetTriangle(Mesh.AppendTriangle(T), T);
            }
        };

        const FVector E = Part.Extent();
        if (Preview.IsSet())
        {
            const FColor Tint = Preview.GetValue() ? FColor(87,255,186) : FColor(255,91,65);
            for (int32 Axis = 0; Axis < 3; ++Axis)
            for (int32 I : {-1,1})
            for (int32 J : {-1,1})
            {
                const int32 A = (Axis+1)%3, B = (Axis+2)%3;
                FVector P(0), Size(2);
                P[A] = I * E[A];
                P[B] = J * E[B];
                Size[Axis] = E[Axis];
                Box(P, Size, Tint);
            }
            return Mesh;
        }

        const FColor Metal(51,72,90), Edge(105,130,143), Ivory(228,230,218);
        const FColor Orange(252,143,52), Light(112,255,221), Glass(30,79,95);
        Box(FVector(0), E - FVector(1), Metal);
        switch (Part.Kind)
        {
        case EPart::Foundation:
        case EPart::Roof:
        {
            const bool bRoof = Part.Kind == EPart::Roof;
            for (int32 X = -1; X <= 1; ++X)
            for (int32 Y = -1; Y <= 1; ++Y)
                Box(FVector(122*X,122*Y,E.Z-1), FVector(60,60,1), bRoof ? Edge : Ivory);
            for (int32 S : {-1,1})
            {
                Box(FVector(0,S*192,E.Z-5), FVector(199,8,5), Edge);
                Box(FVector(S*192,0,E.Z-5), FVector(8,184,5), Edge);
                for (int32 R : {-1,1})
                {
                    Box(FVector(S*199,R*145,0), FVector(1,33,3), Orange);
                    Box(FVector(R*145,S*199,0), FVector(33,1,3), Orange);
                }
            }
            break;
        }
        case EPart::Wall:
            for (int32 S : {-1,1})
            for (int32 I = -1; I <= 1; ++I)
            {
                const double X = S * (E.X - 1);
                Box(FVector(X,I*108,-46), FVector(1,52,69), Ivory);
                Box(FVector(X,I*108,60), FVector(1,52,28), Glass);
                Box(FVector(X,I*108,107), FVector(1,52,12), Ivory);
                Box(FVector(X,I*108,28), FVector(1,52,2), Light);
            }
            break;
        case EPart::Post:
            Box(FVector(0), FVector(E.X,E.Y,E.Z-36), Ivory);
            for (int32 S : {-1,1})
            {
                Box(FVector(0,0,S*(E.Z-25)), FVector(E.X,E.Y,7), Orange);
                Box(FVector(0,0,S*(E.Z-8)), FVector(E.X,E.Y,6), Edge);
            }
            break;
        case EPart::Beam:
            for (int32 S : {-1,1})
            {
                Box(FVector(0,0,S*(E.Z-3)), FVector(E.X,E.Y,3), Orange);
                Box(FVector(S*(E.X-1),0,0), FVector(1,42,2), Light);
            }
            break;
        }
        return Mesh;
    }

    static UDynamicMeshComponent* MakeVisual(AActor& Scene, UMaterialInterface* Material)
    {
        auto* Visual = NewObject<UDynamicMeshComponent>(&Scene);
        Visual->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Visual->SetCastShadow(false);
        Visual->SetMaterial(0, Material);
        return Visual;
    }

    void FBuildingView::Sync(AActor& Scene, UMaterialInterface* Material, FVector Center)
    {
        const auto& Parts = Scene.GetWorld()->GetGameState<AGHGalaxyGameState>()->GetHomePieces();
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& Part = Parts[I];
            if (auto* Existing = Part.Body.Get())
            {
                if (Part.bRemoved)
                {
                    const auto Children = Existing->GetAttachChildren();
                    for (USceneComponent* Child : Children) Child->DestroyComponent();
                    Existing->DestroyComponent();
                }
                continue;
            }
            if (Part.bRemoved) continue;
            auto* Box = NewObject<UGHBuildingBox>(&Scene);
            Box->SetMobility(EComponentMobility::Movable);
            Box->SetWorldTransform(Part.Motion ? Part.Motion->Pose : Part.Pose());
            Box->InitBoxExtent(Part.Extent());
            Box->SetCollisionObjectType(ECC_WorldDynamic);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Box->SetGenerateOverlapEvents(false);
            Box->RegisterComponent();
            Box->Bind(I, Center);
            auto* Visual = MakeVisual(Scene, Material);
            Visual->SetupAttachment(Box);
            Visual->SetMesh(MakeMesh(Part, {}));
            Visual->RegisterComponent();
        }
    }

    void FBuildingView::ShowPreview(AActor& Scene, UMaterialInterface* Material, const FPiece& Piece, bool bReady)
    {
        if (!Preview.IsValid() || PreviewKind != Piece.Kind || bReady != bValid || PreviewExtent != Piece.Extent())
        {
            if (!Preview.IsValid())
            {
                Preview = MakeVisual(Scene, Material);
                Preview->RegisterComponent();
            }
            PreviewKind = Piece.Kind;
            PreviewExtent = Piece.Extent();
            bValid = bReady;
            Preview->SetMesh(MakeMesh(Piece, bReady));
        }
        Preview->SetWorldTransform(Piece.Body.IsValid() ? Piece.Body->GetComponentTransform() : Piece.Pose());
        Preview->SetVisibility(true);
    }

    void FBuildingView::HidePreview()
    {
        if (Preview.IsValid()) Preview->SetVisibility(false);
    }
}
