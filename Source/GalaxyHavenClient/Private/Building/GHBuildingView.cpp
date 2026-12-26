#include "Building/GHBuildingView.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHPartShape.h"
#include "Building/GHWinch.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Settings/GHPlayerSettings.h"
#include "Planet/GHPlanetCharacter.h"
#include "EngineUtils.h"

namespace GH::Building
{
    using namespace UE::Geometry;

    // 按面写入顶点色，沿用家园的无光照材质。预览只绘制边框，保留瞄准视野。
    static void AppendBuildingQuad(FDynamicMesh3& Mesh, bool bPreview, FVector P, FVector E, int32 Axis,
        int32 Sign, FColor Tint, const FTransform* Frame)
    {
        if (!Mesh.HasAttributes())
        {
            Mesh.EnableAttributes();
            Mesh.Attributes()->EnablePrimaryColors();
        }
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const int32 A = (Axis + 1) % 3, B = (Axis + 2) % 3;
        FVector Face = P, U(0), V(0);
        Face[Axis] += Sign * E[Axis];
        U[A] = E[A] * Sign;
        V[B] = E[B];
        const float Shade = bPreview ? 1.f : Axis == 2 ? (Sign > 0 ? 1.f : .28f) : Axis ? .55f : .77f;
        const auto Color = FLinearColor(Tint) * Shade;
        const int32 I = Mesh.VertexCount();
        for (const FVector& Corner : {Face-U-V, Face-U+V, Face+U+V, Face+U-V})
        {
            Mesh.AppendVertex(Frame ? Frame->TransformPosition(Corner) : Corner);
            Colors->AppendElement(FVector4f(Color.R, Color.G, Color.B, 1));
        }
        for (const auto& T : {FIndex3i(I,I+1,I+2), FIndex3i(I,I+2,I+3)})
        {
            const int32 Triangle = Mesh.AppendTriangle(T);
            Colors->SetTriangle(Triangle, T);
        }
    }

    // 预览只画棱线，跳过共面三角形之间的对角线。
    void FBuildingView::VisitEdges(const FPiece& Piece, TFunctionRef<void(FVector,FVector)> Draw)
    {
        TArray<FVector> Vertices;
        TArray<int32> Indices;
        Module::Mesh(Piece,Vertices,Indices);
        TMap<FIntPoint,FVector> Edges;
        for (int32 I = 0; I < Indices.Num(); I+=3)
        {
            const auto A = Vertices[Indices[I]];
            const auto N = (Vertices[Indices[I+1]]-A).Cross(Vertices[Indices[I+2]]-A).GetSafeNormal();
            for (int32 J = 0; J < 3; ++J)
            {
                int32 From = Indices[I+J], To = Indices[I+(J+1)%3];
                if (From > To) Swap(From,To);
                const FIntPoint Key(From,To);
                if (const auto* Existing = Edges.Find(Key))
                {
                    if (Existing->Dot(N) < .999999) Draw(Vertices[From],Vertices[To]);
                    Edges.Remove(Key);
                }
                else Edges.Add(Key,N);
            }
        }
        for (const auto& Edge : Edges) Draw(Vertices[Edge.Key.X],Vertices[Edge.Key.Y]);
    }

    static FDynamicMesh3 MakeMesh(const FPiece& Part, TOptional<EOutline> Preview, const AGHBuildingDebris* Group = nullptr)
    {
        FDynamicMesh3 Mesh;
        const auto Quad = [&](FVector P, FVector E, int32 Axis, int32 Sign, FColor Tint, const FTransform* Frame)
        {
            AppendBuildingQuad(Mesh, Preview.IsSet(), P, E, Axis, Sign, Tint, Frame);
        };
        const auto Box = [&](FVector P, FVector E, FColor Tint, const FTransform* Frame = nullptr)
        {
            for (int32 Axis = 0; Axis < 3; ++Axis)
                for (int32 Sign : {-1, 1}) Quad(P, E, Axis, Sign, Tint, Frame);
        };

        if (Preview.IsSet())
        {
            // 青色实线代表已确认的绳索，黄色虚线只表示本地选点。
            if (*Preview == EOutline::Anchor || *Preview == EOutline::Candidate)
            {
                const FColor Tint = *Preview == EOutline::Anchor ? FColor(61,255,221) : FColor(255,190,64);
                Box(FVector(0), FVector(5), Tint);
                for (int32 Axis = 0; Axis < 3; ++Axis)
                {
                    FVector Size(1.4);
                    Size[Axis] = 8.;
                    Box(FVector(0), Size, FColor::White);
                }
                return Mesh;
            }
            if (*Preview == EOutline::Rope || *Preview == EOutline::Guide)
            {
                if (*Preview == EOutline::Rope)
                    Box(FVector(0), FVector(1,1.5,1.5), FColor(61,255,221));
                else
                    for (int32 I = 0; I < 20; ++I)
                        Box(FVector(-.95+.1*I,0,0), FVector(.032,1.2,1.2), FColor(255,190,64));
                return Mesh;
            }
            if (*Preview == EOutline::Joint || *Preview == EOutline::BrokenJoint)
            {
                // 在柱脚外侧包住所选半边，白点对齐接头中心，避免标记埋入柱身。
                const FColor Tint = *Preview == EOutline::Joint ? FColor(255,190,64) : FColor(255,91,65);
                Box(FVector(0), FVector(1), Tint);
                Box(FVector(0), FVector(.34,1.05,.4), FColor::White);
                return Mesh;
            }
            if (*Preview == EOutline::Blast)
            {
                // 单位球只建一次。三个大圆与两条纬线给出纵深，中心亮点标记实际命中处。
                const FColor Fire(255,80,42), Amber(255,191,53);
                constexpr int32 Segments = 64;
                const double Step = 2. * UE_DOUBLE_PI / Segments;
                const auto Ring = [&](int32 Axis, double Offset, FColor Color)
                {
                    const int32 A = (Axis+1)%3, B = (Axis+2)%3;
                    const double Radius = FMath::Sqrt(1. - Offset * Offset);
                    const FVector Half(Radius * FMath::Tan(Step * .5) + .001, .011, .011);
                    for (int32 I = 0; I < Segments; ++I)
                    {
                        FVector P(0), T(0);
                        P[Axis] = Offset;
                        P[A] = Radius * FMath::Cos(I * Step);
                        P[B] = Radius * FMath::Sin(I * Step);
                        T[A] = -P[B];
                        T[B] = P[A];
                        const FTransform Frame(FRotationMatrix::MakeFromX(T).ToQuat(), P);
                        Box(FVector::ZeroVector, Half, Color, &Frame);
                    }
                };
                for (int32 Axis = 0; Axis < 3; ++Axis) Ring(Axis, 0., Fire);
                for (double Z : {-.55, .55}) Ring(2, Z, Amber);
                Box(FVector::ZeroVector, FVector(.035), Amber);
                return Mesh;
            }
            const FColor Tint = *Preview == EOutline::IntactBlock ? FColor(72,192,255) :
                *Preview == EOutline::DamagedBlock ? FColor(255,237,92) :
                *Preview == EOutline::FragileBlock ? FColor(255,128,35) :
                *Preview == EOutline::Ready ? FColor(87,255,186) :
                *Preview == EOutline::Cut ? FColor(255,183,54) : FColor(255,91,65);
            const auto Outline = [&](const FPiece& Piece, const FTransform* Frame)
            {
                FBuildingView::VisitEdges(Piece,[&](FVector A,FVector B)
                {
                    if (Frame)
                    {
                        A = Frame->TransformPosition(A);
                        B = Frame->TransformPosition(B);
                    }
                    const FTransform Pose(FRotationMatrix::MakeFromX(B-A).ToQuat(),(A+B)*.5);
                    Box(FVector::ZeroVector,FVector((B-A).Size()*.5+.45,.65,.65),Tint,&Pose);
                });
            };
            // 按成员剩余的局部形状拼成线框，运动时只更新组变换。
            if (Group)
            {
                for (const auto& Member : Group->GetMembers())
                    Outline(Member.Piece(), &Member.Relative);
            }
            else Outline(Part, nullptr);
            return Mesh;
        }

        if (Part.Kind == EPart::Module)
        {
            const FColor Palette[] = {FColor::White, FColor(174,112,67), FColor(157,161,169),
                FColor(97,122,146), FColor(190,104,70), FColor(209,168,112), FColor(138,157,169),
                FColor(164,78,57), FColor(142,214,223), FColor(79,110,140)};
            const FColor Tint = Palette[FMath::Min<int32>(Part.Spec.Material, UE_ARRAY_COUNT(Palette)-1)];
            TArray<FVector> Vertices;
            TArray<int32> Indices;
            Module::Mesh(Part,Vertices,Indices);
            Mesh.EnableAttributes();
            Mesh.Attributes()->EnablePrimaryColors();
            auto* Colors = Mesh.Attributes()->PrimaryColors();
            const FLinearColor Paint = FLinearColor::FromSRGBColor(Tint).Desaturate(Part.Spec.Finish ? .6f : 0.f);
            for (int32 I = 0; I < Indices.Num(); I+=3)
            {
                const auto A = Vertices[Indices[I]], B = Vertices[Indices[I+1]], C = Vertices[Indices[I+2]];
                const FVector Normal = (B-A).Cross(C-A).GetSafeNormal();
                const auto Shade = Paint * float(.65+.27*Normal.Z+.12*Normal.X-.09*Normal.Y);
                const int32 First = Mesh.VertexCount();
                // 共享几何的法向朝外。动态网格使用顺时针正面。
                for (const FVector& P : {A,C,B})
                {
                    Mesh.AppendVertex(P);
                    Colors->AppendElement(FVector4f(Shade.R,Shade.G,Shade.B,1.f));
                }
                const FIndex3i Face(First,First+1,First+2);
                Colors->SetTriangle(Mesh.AppendTriangle(Face),Face);
            }
        }
        return Mesh;
    }

    FDynamicMesh3 FBuildingView::BodyMesh(const FPiece& Piece)
    {
        return MakeMesh(Piece, {});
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

    void FBuildingView::AddVisual(UGHBuildingBox& Box, const FPiece& Piece, UMaterialInterface* Material)
    {
        if (Piece.Body.Get() != &Box) return;
        // 返回地表时碰撞盒可能已带有上一视图生成的模型。
        static const FName VisualTag(TEXT("HomeBuildingVisual"));
        for (const USceneComponent* Child : Box.GetAttachChildren())
            if (Child && Child->ComponentHasTag(VisualTag)) return;
        auto* Visual = MakeVisual(*Box.GetOwner(), Material);
        Visual->ComponentTags.Add(VisualTag);
        Visual->SetupAttachment(&Box);
        // 主碰撞盒可能只覆盖构件的一部分。模型仍使用方材局部坐标系。
        Visual->SetRelativeTransform(Piece.Pose().GetRelativeTransform(Box.GetComponentTransform()));
        Visual->SetMesh(BodyMesh(Piece));
        Visual->RegisterComponent();
    }

    void FBuildingView::AddDebris(AGHBuildingDebris& Group, UMaterialInterface* Material)
    {
        if (!Group.IsActiveGroup()) return;
        static const FName VisualTag(TEXT("HomeDebrisVisual"));
        auto* Root = Group.GetRootComponent();
        const auto Children = Root->GetAttachChildren();
        for (USceneComponent* Child : Children)
            if (Child && Child->ComponentHasTag(VisualTag)) Child->DestroyComponent();
        for (const auto& Member : Group.GetMembers())
        {
            if (Member.Drill.Remaining <= 0.f) continue;
            const FPiece Piece = Member.Piece();
            auto* Visual = MakeVisual(Group, Material);
            Visual->ComponentTags.Add(VisualTag);
            Visual->SetupAttachment(Root);
            Visual->SetRelativeTransform(Member.Relative);
            Visual->SetMesh(BodyMesh(Piece));
            Visual->RegisterComponent();
        }
    }

    void FBuildingView::EnsurePreview(AActor& Scene, UMaterialInterface* Material)
    {
        if (!Preview.IsValid())
        {
            Preview = MakeVisual(Scene, Material);
            Preview->ComponentTags.Add(TEXT("HomeBuildingPreview"));
            Preview->RegisterComponent();
            LastOpacity = 1.f;
        }
        const auto* Options = UGHPlayerSettings::For(Scene.GetWorld());
        const float Opacity = Options ? Options->Get(GH::Options::EId::Opacity) : 1.f;
        if (LastOpacity == Opacity) return;
        LastOpacity = Opacity;
        if (Opacity >= 1.f) return Preview->SetMaterial(0, Material);
        if (!TransparentPreview.IsValid())
        {
            auto* Parent = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/GalaxyHaven/Terrain/M_GHBuildPreview.M_GHBuildPreview"));
            if (!Parent) return;
            TransparentPreview = UMaterialInstanceDynamic::Create(Parent, &Scene);
        }
        TransparentPreview->SetScalarParameterValue(TEXT("PreviewOpacity"),Opacity);
        Preview->SetMaterial(0,TransparentPreview.Get());
    }

    void FBuildingView::ShowMarker(AActor& Scene, UMaterialInterface* Material, EOutline Style, const FTransform& Pose)
    {
        const bool bRebuild = !Preview.IsValid() || PreviewStyle != Style;
        EnsurePreview(Scene, Material);
        if (bRebuild)
        {
            PreviewStyle = Style;
            Preview->SetMesh(MakeMesh({}, Style));
        }
        Preview->SetWorldTransform(Pose);
        Preview->SetVisibility(true);
    }

    void FBuildingView::ShowConnection(AActor& Scene, UMaterialInterface* Material, FVector Point, bool bIntact)
    {
        ShowMarker(Scene, Material, bIntact ? EOutline::Joint : EOutline::BrokenJoint,
            FTransform(FQuat::Identity, Point, FVector(10.)));
    }

    void FBuildingView::ShowBlast(AActor& Scene, UMaterialInterface* Material, const FTransform& Sphere)
    {
        ShowMarker(Scene, Material, EOutline::Blast, Sphere);
    }

    void FBuildingView::ShowPreview(AActor& Scene, UMaterialInterface* Material, const FPiece& Piece, EOutline Style,
        const AGHBuildingDebris* Group)
    {
        const int32 GroupId = Group ? Group->GetGroupId() : 0;
        const bool bNew = !Preview.IsValid();
        EnsurePreview(Scene, Material);
        if (bNew || PreviewGroupId != GroupId || Style != PreviewStyle ||
            (!Group && (PreviewKind != Piece.Kind || PreviewSpec != Piece.Spec || PreviewExtent != Piece.Extent() ||
                bPreviewPlaced != Piece.Body.IsValid() ||
                PreviewCut != Piece.Drill)))
        {
            PreviewGroupId = GroupId;
            PreviewKind = Piece.Kind;
            PreviewSpec = Piece.Spec;
            bPreviewPlaced = Piece.Body.IsValid();
            PreviewExtent = Piece.Extent();
            PreviewCut = Piece.Drill;
            PreviewStyle = Style;
            Preview->SetMesh(MakeMesh(Piece, Style, Group));
        }
        if (Group) Preview->SetWorldTransform(Group->GetActorTransform());
        else Preview->SetWorldTransform(Piece.Pose());
        Preview->SetVisibility(true);
    }

    static FTransform RopeTransform(FVector A, FVector B)
    {
        return FTransform(FRotationMatrix::MakeFromX(B-A).ToQuat(), (A+B)*.5, FVector(FVector::Distance(A,B)*.5,1,1));
    }

    void FBuildingView::ShowWinchPoint(AActor& Scene, UMaterialInterface* Material, FVector Hit, const FVector* First)
    {
        ShowMarker(Scene, Material, EOutline::Candidate, FTransform(Hit));
        if (!First || First->Equals(Hit, .01))
        {
            if (Guide.IsValid()) Guide->SetVisibility(false);
            return;
        }
        if (!Guide.IsValid())
        {
            Guide = MakeVisual(Scene, Material);
            Guide->ComponentTags.Add(TEXT("HomeWinchPreview"));
            Guide->SetMesh(MakeMesh({}, EOutline::Guide));
            Guide->RegisterComponent();
        }
        Guide->SetWorldTransform(RopeTransform(*First, Hit));
        Guide->SetVisibility(true);
    }

    void FBuildingView::UpdateWinches(AActor& Scene, UMaterialInterface* Material)
    {
        // 模型池只保留几何，不缓存端点归属。每帧按当前有效的角色与残件姿态定位。
        int32 NumAnchors = 0, NumRopes = 0;
        const auto Draw = [&](auto& Pool, int32& Used, EOutline Shape, const FTransform& Pose)
        {
            if (Pool.Num() == Used) Pool.AddDefaulted();
            auto& Visual = Pool[Used++];
            if (!Visual.IsValid())
            {
                Visual = MakeVisual(Scene, Material);
                Visual->ComponentTags.Add(Shape == EOutline::Rope ? TEXT("HomeWinchRope") : TEXT("HomeWinchAnchor"));
                Visual->SetMesh(MakeMesh({}, Shape));
                Visual->RegisterComponent();
            }
            Visual->SetWorldTransform(Pose);
            Visual->SetVisibility(true);
        };
        for (auto* Owner : TActorRange<AGHPlanetCharacter>(Scene.GetWorld()))
        {
            if (!Owner->GetWinch().A.Id) continue;
            FVector A, B;
            const int32 Count = Owner->GetWinchPoints(A, B);
            if (Count < 1) continue;
            Draw(Anchors, NumAnchors, EOutline::Anchor, FTransform(A));
            if (Count < 2) continue;
            Draw(Anchors, NumAnchors, EOutline::Anchor, FTransform(B));
            if (!A.Equals(B, .01)) Draw(Ropes, NumRopes, EOutline::Rope, RopeTransform(A, B));
        }
        for (int32 I = NumAnchors; I < Anchors.Num(); ++I)
            if (Anchors[I].IsValid()) Anchors[I]->SetVisibility(false);
        for (int32 I = NumRopes; I < Ropes.Num(); ++I)
            if (Ropes[I].IsValid()) Ropes[I]->SetVisibility(false);
    }

    void FBuildingView::HidePreview()
    {
        if (Preview.IsValid()) Preview->SetVisibility(false);
        if (Guide.IsValid()) Guide->SetVisibility(false);
    }
}
