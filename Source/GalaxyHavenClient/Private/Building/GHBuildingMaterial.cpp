#include "Building/GHBuildingView.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHPartShape.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Inventory/GHStock.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/GHUIDrawing.h"

namespace GH::Building
{
    using namespace UE::Geometry;

    FLinearColor FBuildingView::Paint(const FGHPartSpec& Spec)
    {
        static const FColor Palette[] = {
            FColor(185,111,59),FColor(157,161,169),FColor(97,122,146),FColor(190,104,70),FColor(209,168,112),
            FColor(138,157,169),FColor(164,78,57),FColor(128,216,232),FColor(122,139,190)};
        static_assert(UE_ARRAY_COUNT(Palette) == Stock::MaterialCount);
        if (!Stock::ValidMaterial(Spec.Material)) return FLinearColor::White;
        return FLinearColor::FromSRGBColor(Palette[Spec.Material-1]).Desaturate(Spec.Finish ? .6f : 0.f);
    }

    namespace StockAtlas
    {
        // 每列一种材质和饰面。侧面按四档长度分配纹理高度，两个端面各占一格。
        constexpr int32 Tile = 24;
        constexpr int32 Rows[] = {0,1,4,9,19};
        static_assert(UE_ARRAY_COUNT(Rows) == Stock::LengthCount+1);
        constexpr int32 SideRows = Rows[Stock::LengthCount];
        // 每种材料的第三列为裸露断面，两种饰面共用。
        constexpr int32 Width = 3*Stock::MaterialCount*Tile, Height = (4*SideRows+2)*Tile;
        constexpr float Light[] = {.57f,.84f,.8f,.64f,.51f,.98f};

        struct FPanel
        {
            int32 X, Y, H;
            FPanel(const FGHPartSpec& Spec, int32 Face, int32 Length, bool bCut = false)
            {
                X = (3*Stock::MaterialRow(Spec.Material)+(bCut ? 2 : Spec.Finish))*Tile;
                Y = (Face < 4 ? Face*SideRows+Rows[Length] : 4*SideRows+Face-4)*Tile;
                H = Face < 4 ? (Rows[Length+1]-Rows[Length])*Tile : Tile;
            }

            FVector2f UV(const FVector& UVW, int32 Axis) const
            {
                const float U = float(Axis == 0 ? UVW.Y : UVW.X);
                const float V = float(Axis == 2 ? UVW.Y : UVW.Z);
                return {(X+.5f+U*(Tile-1))/Width,(Y+.5f+V*(H-1))/Height};
            }
        };

        float Grain(uint8 Material, bool bEnd, int32 X, int32 Y, float Noise)
        {
            const float U = float(X)/Tile, V = float(Y)/Tile;
            if (Material == 1 || Material == 5)
            {
                // 端面年轮和纵向纤维共用同一组深浅带。
                const float T = bEnd ? FVector2f(U-.34f,V-.41f).Size() :
                    U+.042f*FMath::Sin(V*3.2f+U*6.f)+.016f*FMath::Sin(V*7.f);
                return 1.f+.14f*FMath::Sin(31.f*T)+.08f*FMath::Sin(53.f*T)+.07f*Noise;
            }
            if (Material <= 4)
            {
                const float Vein = FMath::Sin(11.f*U+7.f*V+1.4f*FMath::Sin(9.f*V));
                return 1.f+.17f*Noise-.21f*FMath::Max(0.f,Vein);
            }
            if (Material == 7) return Y%Tile == 0 ? .52f : 1.f+.12f*Noise;
            return 1.f+.04f*Noise+.32f*FMath::Max(0.f,1.f-7.f*FMath::Abs(U-.3f));
        }

        float Fracture(bool bWood, bool bEnd, int32 X, int32 Y, float Noise)
        {
            const float U = float(X)/Tile, V = float(Y)/Tile;
            if (bWood)
            {
                const float Fiber = bEnd ? FVector2f(U-.34f,V-.41f).Size() : U+.018f*FMath::Sin(5.f*V);
                return 1.55f+.28f*Noise+.24f*FMath::Sin(31.f*Fiber)-.7f*FMath::Max(0.f,FMath::Sin(59.f*Fiber));
            }
            const float Seam = FMath::Abs(FMath::Sin(9.f*U+6.f*V+FMath::Sin(14.f*V)+.3f*Noise));
            return 1.2f+.36f*Noise-.65f*FMath::Max(0.f,1.f-5.f*Seam);
        }

        UTexture2D* Texture()
        {
            static TWeakObjectPtr<UTexture2D> Atlas;
            if (Atlas.IsValid()) return Atlas.Get();
            TArray<FColor> Pixels;
            Pixels.SetNumUninitialized(Width*Height);
            FGHPartSpec Spec;
            for (Spec.Material = 1; Spec.Material <= Stock::MaterialCount; ++Spec.Material)
            for (int32 Column = 0; Column < 3; ++Column)
            for (int32 Face = 0; Face < 6; ++Face)
            for (int32 Length = 0; Length < (Face < 4 ? Stock::LengthCount : 1); ++Length)
            {
                const bool bCut = Column == 2;
                const bool bWood = bCut && Block::IsWood(Spec.Material);
                Spec.Finish = Column == 1;
                const FPanel Panel(Spec,Face,Length,bCut);
                const auto Tint = FBuildingView::Paint(Spec)*Light[Face];
                FRandomStream Random(Panel.Y+Spec.Material);
                for (int32 Y = 0; Y < Panel.H; ++Y)
                for (int32 X = 0; X < Tile; ++X)
                {
                    const bool bRim = !X || !Y || X == Tile-1 || Y == Panel.H-1;
                    const float Shade = bCut ? Fracture(bWood,Face >= 4,X,Y,Random.FRand()*2.f-1.f) :
                        bRim ? .48f : Grain(Spec.Material,Face >= 4,X,Y,Random.FRand()*2.f-1.f);
                    Pixels[(Panel.Y+Y)*Width+Panel.X+X] = (Tint*Shade).CopyWithNewOpacity(1.f).ToFColorSRGB();
                }
            }
            Atlas = UI::MakeTexture(FIntPoint(Width,Height),Pixels);
            return Atlas.Get();
        }
    }

    UMaterialInterface* FBuildingView::BodyMaterial(UMaterialInterface* VertexColor)
    {
        // 近景、切削件和残件共用图集，渲染组件持有材质，最后一个现场关闭后可回收。
        static TWeakObjectPtr<UMaterialInstanceDynamic> Shared;
        if (Shared.IsValid()) return Shared.Get();
        auto* Parent = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineMaterials/EmissiveTexturedMaterial.EmissiveTexturedMaterial"));
        if (!Parent) return VertexColor;
        TArray<FMaterialParameterInfo> Textures;
        TArray<FGuid> Ids;
        Parent->GetAllTextureParameterInfo(Textures,Ids);
        if (Textures.Num() != 1) return VertexColor;
        auto* Atlas = StockAtlas::Texture();
        if (!Atlas) return VertexColor;
        Shared = UMaterialInstanceDynamic::Create(Parent,GetTransientPackage());
        Shared->SetTextureParameterValue(Textures[0].Name,Atlas);
        return Shared.Get();
    }

    UMaterialInstanceDynamic* FBuildingView::PlacementMaterial(AActor& Owner)
    {
        // 引擎自带的单面透明贴图材质可独立调节色调与不透明度，背面不重复混色。
        auto* Parent = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OneSided.Widget3DPassThrough_Translucent_OneSided"));
        auto* Atlas = StockAtlas::Texture();
        if (!Parent || !Atlas) return nullptr;
        auto* Material = UMaterialInstanceDynamic::Create(Parent,&Owner);
        Material->SetTextureParameterValue(TEXT("SlateUI"),Atlas);
        return Material;
    }

    void FBuildingView::AppendBox(FDynamicMesh3& Mesh, FVector P, FVector E, FLinearColor Tint,
        const FTransform* Frame, const FGHPartSpec* Spec)
    {
        if (Spec && !Module::ValidSpec(*Spec)) return;
        if (!Mesh.HasAttributes())
        {
            Mesh.EnableAttributes();
            Mesh.Attributes()->EnablePrimaryColors();
        }
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        auto* UVs = Mesh.Attributes()->PrimaryUV();
        const int32 Length = Spec ? Module::ShapeIndex(Spec->Shape) : INDEX_NONE;
        const FVector Size(Module::PitchCm,Module::PitchCm,Spec ? Module::SpanCm(*Spec) : 0.);
        for (int32 Axis = 0; Axis < 3; ++Axis)
        for (int32 Sign : {-1, 1})
        {
            const int32 A = (Axis + 1) % 3, B = (Axis + 2) % 3;
            FVector Face = P, U(0), V(0);
            Face[Axis] += Sign * E[Axis];
            U[A] = E[A] * Sign;
            V[B] = E[B];
            TOptional<StockAtlas::FPanel> Panel;
            if (Spec) Panel.Emplace(*Spec,2*Axis+int32(Sign > 0),Length);
            const int32 I = Mesh.VertexCount();
            for (const FVector& Corner : {Face-U-V, Face-U+V, Face+U+V, Face+U-V})
            {
                Mesh.AppendVertex(Frame ? Frame->TransformPosition(Corner) : Corner);
                Colors->AppendElement(FVector4f(Tint.R,Tint.G,Tint.B,1));
                if (Panel) UVs->AppendElement(Panel->UV(Corner/Size + FVector(.5),Axis));
            }
            for (const auto& T : {FIndex3i(I,I+1,I+2), FIndex3i(I,I+2,I+3)})
            {
                const int32 Triangle = Mesh.AppendTriangle(T);
                Colors->SetTriangle(Triangle,T);
                if (Panel) UVs->SetTriangle(Triangle,T);
            }
        }
    }

    FDynamicMesh3 FBuildingView::BodyMesh(const FPartGeometry& Part)
    {
        FDynamicMesh3 Mesh;
        AppendBody(Mesh,Part);
        return Mesh;
    }

    void FBuildingView::AppendBody(FDynamicMesh3& Mesh, const FPartGeometry& Part, const FTransform* Frame)
    {
        if (Part.Kind != EPart::Module || !Module::ValidSpec(Part.Spec)) return;
        TArray<FVector> Vertices;
        TArray<int32> Indices;
        Module::Mesh(Part,Vertices,Indices);
        if (!Mesh.HasAttributes())
        {
            Mesh.EnableAttributes();
            Mesh.Attributes()->EnablePrimaryColors();
        }
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        auto* UVs = Mesh.Attributes()->PrimaryUV();
        const auto Tint = Paint(Part.Spec);
        const auto Bounds = Part.StockBounds();
        const int32 Length = Module::ShapeIndex(Part.Spec.Shape);
        for (int32 I = 0; I < Indices.Num(); I+=3)
        {
            const auto A = Vertices[Indices[I]], B = Vertices[Indices[I+1]], C = Vertices[Indices[I+2]];
            const FVector N = (B-A).Cross(C-A);
            const int32 Axis = N.X != 0. ? 0 : N.Y != 0. ? 1 : 2;
            const int32 Face = 2*Axis+int32(N[Axis] > 0.);
            const bool bCut = FMath::Abs(A[Axis]) < Bounds.Max[Axis]-1.e-5;
            const StockAtlas::FPanel Panel(Part.Spec,Face,Length,bCut);
            const auto Shade = Tint*StockAtlas::Light[Face]*(bCut ? 1.35f : 1.f);
            const int32 First = Mesh.VertexCount();
            // 切口和余盒仍从同一根方材取样，不在每个子盒上重复生成接缝。
            for (const FVector& P : {A,C,B})
            {
                Mesh.AppendVertex(Frame ? Frame->TransformPosition(P) : P);
                const FVector UVW = (P-Bounds.Min)/Bounds.GetSize();
                UVs->AppendElement(Panel.UV(UVW,Axis));
                Colors->AppendElement(FVector4f(Shade.R,Shade.G,Shade.B,1.f));
            }
            const FIndex3i Corners(First,First+1,First+2);
            const int32 Triangle = Mesh.AppendTriangle(Corners);
            Colors->SetTriangle(Triangle,Corners);
            UVs->SetTriangle(Triangle,Corners);
        }
    }
}
