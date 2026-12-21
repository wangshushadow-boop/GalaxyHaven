#include "Building/GHBuildingView.h"
#include "Building/GHBlockMesh.h"
#include "Building/GHBlockGeometry.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHWall.h"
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
        int32 Sign, FColor Tint, const FTransform* Frame, bool bWallUV = false)
    {
        if (!Mesh.HasAttributes())
        {
            Mesh.EnableAttributes();
            Mesh.Attributes()->EnablePrimaryColors();
        }
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        auto* UV = bWallUV ? Mesh.Attributes()->PrimaryUV() : nullptr;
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
            // 以整墙左下角为原点，单位为厘米。切口、补片和运动中的残件都沿用原墙坐标。
            if (UV)
                UV->AppendElement(FVector2f(float(Axis == 1 ? Corner.X : Corner.Y + Wall::OriginalWidth * .5),
                    float(Axis == 2 ? Corner.X : Corner.Z + Wall::OriginalRows * Wall::CellHeight * .5)));
        }
        for (const auto& T : {FIndex3i(I,I+1,I+2), FIndex3i(I,I+2,I+3)})
        {
            const int32 Triangle = Mesh.AppendTriangle(T);
            Colors->SetTriangle(Triangle, T);
            if (UV) UV->SetTriangle(Triangle, T);
        }
    }

    static FDynamicMesh3 MakeMesh(const FPiece& Part, TOptional<EOutline> Preview, const AGHBuildingDebris* Group = nullptr, bool bGrid = false)
    {
        FDynamicMesh3 Mesh;
        const auto Quad = [&](FVector P, FVector E, int32 Axis, int32 Sign, FColor Tint, const FTransform* Frame)
        {
            AppendBuildingQuad(Mesh, Preview.IsSet(), P, E, Axis, Sign, Tint, Frame, Part.bStone && !Preview.IsSet());
        };
        const auto BlockQuad = [&](FVector P, FVector E, int32 Axis, int32 Sign, FColor Tint, int32)
        {
            Quad(P, E, Axis, Sign, Tint, nullptr);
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
            const FColor Tint = *Preview == EOutline::IntactBlock || *Preview == EOutline::Base ? FColor(72,192,255) :
                *Preview == EOutline::DamagedBlock || *Preview == EOutline::NearLoad ? FColor(255,237,92) :
                *Preview == EOutline::FragileBlock ? FColor(255,128,35) :
                *Preview == EOutline::Ready ? FColor(87,255,186) :
                *Preview == EOutline::Cut ? FColor(255,183,54) : FColor(255,91,65);
            if (*Preview == EOutline::Cut && Part.Kind == EPart::Wall && Part.Cells.Num() == Wall::Count)
            {
                // 只描出切口外沿。圆窗和拱门分解为多个碰撞盒，盒子之间的横线不属于轮廓。
                using namespace Wall;
                for (int32 I = 0; I < Count; ++I)
                {
                    if (!Part.Cells[I]) continue;
                    const FVector P = CellCenter(I);
                    for (int32 S : {-1,1})
                    for (int32 Face : {-1,1})
                    {
                        if (I % Columns + S < 0 || I % Columns + S >= Columns || !Part.Cells[I + S])
                            Quad(P + FVector(0,S * CellWidth * .5,0), FVector(Thickness * .5 + 2,2,CellHeight * .5 + 2),
                                0,Face,Tint,nullptr);
                        if (!Part.Cells.IsValidIndex(I + S * Columns) || !Part.Cells[I + S * Columns])
                            Quad(P + FVector(0,0,S * CellHeight * .5), FVector(Thickness * .5 + 2,CellWidth * .5 + 2,2),
                                0,Face,Tint,nullptr);
                    }
                }
                return Mesh;
            }
            const auto OutlineBox = [&](FVector Center, FVector E, const FTransform* Frame, double Stroke)
            {
                for (int32 Axis = 0; Axis < 3; ++Axis)
                for (int32 I : {-1,1})
                for (int32 J : {-1,1})
                {
                    const int32 A = (Axis+1)%3, B = (Axis+2)%3;
                    FVector P(0), Size(Stroke);
                    P[A] = I * E[A];
                    P[B] = J * E[B];
                    Size[Axis] = E[Axis];
                    Box(Center + P, Size, Tint, Frame);
                }
            };
            const auto Outline = [&](const FPiece& Piece, const FTransform* Frame)
            {
                for (const auto& Bounds : Piece.CollisionBoxes())
                    OutlineBox(Bounds.Center, Bounds.Extent, Frame, Piece.Kind == EPart::Block ? .75 : 2.);
            };
            // 按成员剩余的局部形状拼成线框，运动时只更新组变换。
            if (Group)
            {
                for (const auto& Member : Group->GetMembers())
                    Outline(Member.Piece(), &Member.Relative);
            }
            else
            {
                Outline(Part, nullptr);
                if (Part.Kind != EPart::Module && Part.Kind != EPart::Block && !Part.Body.IsValid() && Part.Cells.IsEmpty() && !Part.Drill.Edited())
                {
                    // 箭头随局部 X 转向。楼梯的两跑相反，标记落在入口踏步上。
                    const FVector Size = Part.Extent();
                    if (bGrid)
                    {
                        for (int32 I=1; I<Block::Width; ++I)
                        {
                            const double Offset = (I - Block::Width/2)*Block::Size;
                            Quad({Offset,0,Size.Z+1}, {.35,Size.Y,0},2,1,Tint,nullptr);
                            Quad({0,Offset,Size.Z+1}, {Size.X,.35,0},2,1,Tint,nullptr);
                        }
                    }
                    FVector Start(0,0,Size.Z + 5);
                    if (Part.Kind == EPart::StairDeck || Part.Kind == EPart::Stairs)
                    {
                        const auto Boxes = Part.CollisionBoxes();
                        const auto& Entry = Boxes[0];
                        Start = Entry.Center + FVector(0,0,Entry.Extent.Z + 5);
                        if (Part.Kind == EPart::StairDeck)
                            Start.Y = (Part.bLeftStairs ? -.5 : .5) * (Boxes[2].Center.Y + Boxes[2].Extent.Y);
                    }
                    const FColor Arrow(255,199,84);
                    Box(Start, FVector(20,2,1.5), Arrow);
                    for (double Side : {-1.,1.})
                    {
                        const FTransform Wing(FQuat(FVector::UpVector, Side * .65), Start + FVector(12,-Side*6,0));
                        Box(FVector::ZeroVector, FVector(11,2,1.5), Arrow, &Wing);
                    }
                    const double PivotX = Part.Kind == EPart::Fence ? -Size.X : 0.;
                    Box(FVector(PivotX,0,-Size.Z + 3), FVector(5), Arrow);
                }
                if (Part.Kind == EPart::Block && *Preview == EOutline::Ready)
                    Block::DrawMesh(Part.Cells, true, BlockQuad);
            }
            return Mesh;
        }

        if (Part.Kind == EPart::Module)
        {
            const FColor Palette[] = {FColor::White, FColor(174,112,67), FColor(157,161,169),
                FColor(97,122,146), FColor(190,104,70), FColor(209,168,112), FColor(138,157,169),
                FColor(164,78,57), FColor(142,214,223), FColor(79,110,140)};
            const FColor Tint = Palette[FMath::Min<int32>(Part.Spec.Material, UE_ARRAY_COUNT(Palette)-1)];
            for (const auto& Bounds : Part.CollisionBoxes())
                Box(Bounds.Center, Bounds.Extent, Part.Spec.Finish ? FLinearColor::FromSRGBColor(Tint).Desaturate(.6f).ToFColor(true) : Tint);
            return Mesh;
        }
        const FVector E = Part.Extent();
        const FColor Metal(51,72,90), Edge(105,130,143), Ivory(228,230,218);
        const FColor Orange(252,143,52), Light(112,255,221), Glass(30,79,95);
        if (Part.Drill.Edited())
        {
            // 局部切除后直接使用与碰撞相同的实体，避免装饰面封住孔洞。
            for (const auto& Bounds : Part.Drill.Boxes)
                Box(Bounds.GetCenter(),Bounds.GetExtent(), Part.bStone ? FColor::White : Edge);
            return Mesh;
        }
        if (Part.Kind == EPart::Wall)
        {
            // 封边由共享规则按有效顶格和邻件生成，破口与已安装梁柱不能再覆盖。
            for (const auto& Cover : Wall::CoverBoxes(Part.Cells, Part.WallCover))
                Box(Cover.Center, Cover.Extent, Part.bStone ? FColor::White : Edge);
        }
        if (Part.bStone && Part.Cells.IsEmpty() && Part.WallDamage.IsEmpty())
        {
            // 砖缝、木纹、包边都由墙面材质绘制，整墙只需一个盒子。
            Box(FVector::ZeroVector, E, FColor::White);
            return Mesh;
        }
        if (Part.Kind == EPart::Wall && (!Part.Cells.IsEmpty() || !Part.WallDamage.IsEmpty()))
        {
            // 单格厚的墙片沿局部 Y/Z 展开。只生成正反面和外露的侧面，门洞内没有封口或内部重叠面。
            using namespace Wall;
            const FVector Half(Thickness * .5, CellWidth * .5, CellHeight * .5);
            const auto Solid = [&](int32 I) { return Part.Cells.IsEmpty() ? Original(I) : Part.Cells[I] != 0; };
            int32 Scar = 0;
            for (int32 I = 0; I < Count; ++I)
            {
                if (!Solid(I)) continue;
                const int32 Y = I % Columns, Z = I / Columns;
                const FVector P = CellCenter(I);
                FColor Tint = Part.bStone ? FColor::White :
                    (Y == Columns / 2 - 4 || Y == Columns / 2 + 3) ? Metal : P.Z > 30 && P.Z < 90 ? Glass : Ivory;
                if (Part.WallDamage.IsValidIndex(Scar) && Part.WallDamage[Scar].Cell == I)
                {
                    const float Wear = float(Part.WallDamage[Scar++].Damage) / Part.WallProfile().MaxHP;
                    const float Shade = 1.f - .8f * Wear;
                    Tint = FColor(uint8(Tint.R * Shade), uint8(Tint.G * Shade), uint8(Tint.B * Shade));
                }
                const FColor CutEdge = Part.bStone ? Tint : Edge;
                for (int32 S : {-1,1})
                {
                    Quad(P, Half, 0, S, Tint, nullptr);
                    if (Y + S < 0 || Y + S >= Columns || !Solid(I + S))
                        Quad(P, Half, 1, S, CutEdge, nullptr);
                    if (Z + S < 0 || Z + S >= Rows || !Solid(I + S * Columns))
                        Quad(P, Half, 2, S, CutEdge, nullptr);
                }
            }
            return Mesh;
        }
        if (IsDeck(Part.Kind) || Part.Kind == EPart::Stairs)
        {
            // 五个侧底面和顶面的分色条严格共边。饰面不抬高踏步，也不缩小承载实体。
            const bool bSteps = Part.Kind == EPart::Stairs;
            for (const auto& Bounds : Part.CollisionBoxes())
            {
                const FVector P = Bounds.Center, Size = Bounds.Extent;
                for (int32 Axis : {0,1})
                    for (int32 S : {-1,1}) Quad(P,Size,Axis,S,Metal,nullptr);
                Quad(P,Size,2,-1,Metal,nullptr);
                const int32 Span = bSteps ? 0 : 1;
                const double Band = FMath::Min(3., Size[Span] * .25);
                FVector Center = Size, Strip = Size;
                Center[Span] -= Band;
                Strip[Span] = Band * .5;
                Quad(P,Center,2,1,bSteps ? Edge : Ivory,nullptr);
                for (int32 S : {-1,1})
                {
                    FVector Offset(0.);
                    Offset[Span] = S * (Size[Span] - Band * .5);
                    Quad(P+Offset,Strip,2,1,bSteps ? Orange : Edge,nullptr);
                }
            }
            return Mesh;
        }
        if (Part.Kind == EPart::Wall) Box(FVector::ZeroVector, E - FVector(1,0,0), Metal);
        if (Part.Kind == EPart::Fence || Part.Kind == EPart::Decor)
            Box(FVector::ZeroVector, E - FVector(1), Metal);
        switch (Part.Kind)
        {
        case EPart::Block:
            Block::DrawMesh(Part.Cells, false, BlockQuad);
            break;
        case EPart::Deck:
        case EPart::StairDeck:
        case EPart::Stairs:
            break; // 以上三种已按子盒生成。
        case EPart::Fence:
        {
            const double Width = E.X / 6;
            for (int32 I = 0; I < 6; ++I)
                Box(FVector((2*I-5)*Width,0,-5), FVector(Width-1,E.Y,E.Z-9), I%2 ? Edge : Glass);
            Box(FVector(0,0,E.Z-6), FVector(E.X,E.Y,5), Orange);
            for (int32 S : {-1,1})
                Box(FVector(S*(E.X-8),0,0), FVector(7,E.Y,E.Z), Ivory);
            break;
        }
        case EPart::Decor:
            Box(FVector(0,0,-E.Z*.65), FVector(E.X,E.Y,E.Z*.35), Edge);
            Box(FVector(0,0,E.Z*.84), FVector(E.X,E.Y,E.Z*.16), Ivory);
            Box(FVector(E.X-1,0,0), FVector(1,E.Y*.62,E.Z*.16), Light);
            for (int32 S : {-1,1})
                Box(FVector(0,S*E.Y*.7,0), FVector(E.X,2,E.Z), Orange);
            break;
        case EPart::Foundation:
        case EPart::Roof:
        {
            // 将顶面分成共边的饰板与细缝。每格都在碰撞顶面上，九块板不再叠加到内缩的盒子上。
            const bool bRoof = Part.Kind == EPart::Roof;
            Quad(FVector::ZeroVector,E,2,-1,Metal,nullptr);
            for (int32 Axis : {0,1})
                for (int32 S : {-1,1}) Quad(FVector::ZeroVector,E,Axis,S,Metal,nullptr);
            const auto Top = [&](double X, double Y, double HalfX, double HalfY, FColor Color)
            {
                Quad(FVector(X,Y,E.Z),FVector(HalfX,HalfY,0),2,1,Color,nullptr);
            };
            constexpr double Rim = 16.;
            const double Radius = E.X - (bRoof ? Rim : 0.);
            if (bRoof)
                for (int32 S : {-1,1})
                {
                    Top(S*(Radius+Rim/2),0,Rim/2,E.Y,Edge);
                    Top(0,S*(Radius+Rim/2),Radius,Rim/2,Edge);
                }
            const double Pitch = Radius * 2. / 3.;
            const double Half = Pitch / 2.;
            for (int32 X = -1; X <= 1; ++X)
            for (int32 Y = -1; Y <= 1; ++Y)
            {
                const double U = X*Pitch, V = Y*Pitch;
                Top(U,V,Half-1.,Half-1.,bRoof ? Edge : Ivory);
                for (int32 S : {-1,1})
                {
                    Top(U + S*(Half-.5),V,.5,Half,Metal);
                    Top(U,V + S*(Half-.5),Half-1.,.5,Metal);
                }
            }
            break;
        }
        case EPart::Wall:
            for (int32 S : {-1,1})
            for (int32 I = -1; I <= 1; ++I)
            {
                // 端部第二格只可能由角柱遮挡。仅中间两格遮挡时是边中柱，整跨梁不作为柱处理。
                // 外饰板与柱面重合时向底衬内收 1 毫米，保留板下搭接、墙体端面与全部封边。
                constexpr int32 N = Wall::OriginalColumns;
                const uint64 Covered = Part.WallCover;
                const bool bPost = I ? (Covered & (uint64(1) << (I < 0 ? 1 : N-2))) != 0 :
                    ((Covered >> (N/2-2)) & 15u) == 6u;
                const bool bOutside = S == (Part.Rotation ? -1 : 1);
                const double Lip = bOutside && bPost ? .9 : 1.;
                const double X = S * (E.X - 1);
                Box(FVector(X,I*(E.Y/1.5),-46), FVector(Lip,E.Y/3.-2,69), Ivory);
                Box(FVector(X,I*(E.Y/1.5),60), FVector(Lip,E.Y/3.-2,28), Glass);
                Box(FVector(X,I*(E.Y/1.5),107), FVector(Lip,E.Y/3.-2,12), Ivory);
                Box(FVector(X,I*(E.Y/1.5),28), FVector(Lip,E.Y/3.-2,2), Light);
            }
            break;
        case EPart::Post:
        case EPart::Beam:
        {
            // 按高度分带，避开原先内缩一厘米造成的柱脚、梁底缝隙。
            const bool bPost = Part.Kind == EPart::Post;
            const double Band = bPost ? 11. : 5.;
            Box(FVector::ZeroVector, FVector(E.X,E.Y,E.Z-Band), bPost ? Ivory : Metal);
            for (int32 S : {-1,1})
                Box(FVector(0,0,S*(E.Z-Band*.5)), FVector(E.X,E.Y,Band*.5), bPost ? Edge : Orange);
            break;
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

    UMaterialInterface* FBuildingView::SurfaceMaterial(const FPiece& Piece, UMaterialInterface* DefaultMaterial)
    {
        if (!Piece.bStone || !ValidSurface(Piece.Surface, true)) return DefaultMaterial;
        auto& Cached = WallMaterials[uint8(Piece.Surface)];
        if (auto* Instance = Cached.Get()) return Instance;
        auto* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GalaxyHaven/Building/M_GHWallSurface.M_GHWallSurface"));
        if (!Base) return DefaultMaterial;
        auto* Instance = UMaterialInstanceDynamic::Create(Base, GetTransientPackage());
        Instance->SetScalarParameterValue(TEXT("FinishIndex"), float(uint8(Piece.Surface)));
        Cached = Instance;
        return Instance;
    }

    void FBuildingView::AddVisual(UGHBuildingBox& Box, const FPiece& Piece, UMaterialInterface* Material)
    {
        if (Piece.Body.Get() != &Box) return;
        // 返回地表时碰撞盒可能已带有上一视图生成的模型。
        static const FName VisualTag(TEXT("HomeBuildingVisual"));
        TSet<int32> Missing;
        if (Piece.Kind == EPart::Block)
            for (int32 I = 0; I < Piece.Cells.Num(); I += Block::Stride)
                Missing.Add(Block::Chunk(Block::Coord(Block::KeyAt(Piece.Cells,I))));
        for (const USceneComponent* Child : Box.GetAttachChildren())
        {
            if (!Child || !Child->ComponentHasTag(VisualTag)) continue;
            if (Piece.Kind != EPart::Block) return;
            for (auto It = Missing.CreateIterator(); It; ++It)
                if (Child->ComponentHasTag(Block::VisualTag(*It))) It.RemoveCurrent();
        }
        const auto Attach = [&](FDynamicMesh3&& Mesh, int32 ChunkIndex)
        {
            auto* Visual = MakeVisual(*Box.GetOwner(), SurfaceMaterial(Piece, Material));
            Visual->ComponentTags.Add(VisualTag);
            if (Piece.Kind == EPart::Block) Visual->ComponentTags.Add(Block::VisualTag(ChunkIndex));
            Visual->SetupAttachment(&Box);
            // 主碰撞盒可能只覆盖构件的一部分。模型仍使用整墙或地基坐标系。
            Visual->SetRelativeTransform(Piece.Pose().GetRelativeTransform(Box.GetComponentTransform()));
            Visual->SetMesh(MoveTemp(Mesh));
            Visual->RegisterComponent();
        };
        if (Piece.Kind != EPart::Block) return Attach(BodyMesh(Piece), INDEX_NONE);

        // 只解码一次连通片，将外露面直接写入各自的块。保留未受影响的模型组件。
        if (Missing.IsEmpty()) return;
        TMap<int32,TUniquePtr<FDynamicMesh3>> Meshes;
        Block::DrawMesh(Piece.Cells, false, [&](FVector P, FVector E, int32 Axis, int32 Sign, FColor Tint, int32 I)
        {
            auto& Mesh = Meshes.FindOrAdd(I);
            if (!Mesh) Mesh = MakeUnique<FDynamicMesh3>();
            AppendBuildingQuad(*Mesh, false, P, E, Axis, Sign, Tint, nullptr);
        }, &Missing);
        for (auto& Entry : Meshes) Attach(MoveTemp(*Entry.Value), Entry.Key);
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
            auto* Visual = MakeVisual(Group, SurfaceMaterial(Piece, Material));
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
        if (Alignment.IsValid()) Alignment->SetVisibility(false);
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

    void FBuildingView::ShowJoint(AActor& Scene, UMaterialInterface* Material, const FPiece& Post, uint8 Index)
    {
        const auto Pose = Post.Pose();
        const auto Half = Post.Extent();
        const FVector Center(Index ? PostJointOffset : -PostJointOffset, 0, -Half.Z + 8);
        const FVector Size(Half.X - PostJointOffset + 2, Half.Y + 4, 7);
        const auto Style = Post.JointDamage(Index) < JointHealth ? EOutline::Joint : EOutline::BrokenJoint;
        ShowMarker(Scene, Material, Style, FTransform(Pose.GetRotation(), Pose.TransformPosition(Center), Size));
    }

    void FBuildingView::ShowBlast(AActor& Scene, UMaterialInterface* Material, const FTransform& Sphere)
    {
        ShowMarker(Scene, Material, EOutline::Blast, Sphere);
    }

    void FBuildingView::ShowPreview(AActor& Scene, UMaterialInterface* Material, const FPiece& Piece, EOutline Style,
        const AGHBuildingDebris* Group)
    {
        const auto* Options = UGHPlayerSettings::For(Scene.GetWorld());
        const bool bGrid = !Group && Piece.Kind==EPart::Foundation && Options && Options->On(GH::Options::EId::Grid);
        if (Alignment.IsValid() && (!Piece.GuideId || Group || (Options && !Options->On(GH::Options::EId::Guides))))
            Alignment->SetVisibility(false);
        const int32 GroupId = Group ? Group->GetGroupId() : 0;
        const bool bNew = !Preview.IsValid();
        EnsurePreview(Scene, Material);
        if (bNew || bPreviewGrid != bGrid || PreviewGroupId != GroupId || Style != PreviewStyle ||
            (!Group && (PreviewKind != Piece.Kind || PreviewSpec != Piece.Spec || PreviewExtent != Piece.Extent() ||
                bPreviewPlaced != Piece.Body.IsValid() || PreviewCells != Piece.Cells ||
                PreviewWallCover != Piece.WallCover || bPreviewLeft != Piece.bLeftStairs || PreviewCut != Piece.Drill)))
        {
            bPreviewGrid = bGrid;
            PreviewGroupId = GroupId;
            PreviewKind = Piece.Kind;
            PreviewSpec = Piece.Spec;
            bPreviewPlaced = Piece.Body.IsValid();
            PreviewExtent = Piece.Extent();
            PreviewCells = Piece.Cells;
            PreviewWallCover = Piece.WallCover;
            PreviewCut = Piece.Drill;
            bPreviewLeft = Piece.bLeftStairs;
            PreviewStyle = Style;
            Preview->SetMesh(MakeMesh(Piece, Style, Group, bGrid));
        }
        if (Group) Preview->SetWorldTransform(Group->GetActorTransform());
        else Preview->SetWorldTransform(Piece.Pose());
        Preview->SetVisibility(true);
    }

    static FTransform RopeTransform(FVector A, FVector B)
    {
        return FTransform(FRotationMatrix::MakeFromX(B-A).ToQuat(), (A+B)*.5, FVector(FVector::Distance(A,B)*.5,1,1));
    }

    void FBuildingView::ShowAlignment(AActor& Scene, UMaterialInterface* Material, const FPiece& Reference, const FPiece& Piece)
    {
        if (!Alignment.IsValid())
        {
            Alignment = MakeVisual(Scene, Material);
            Alignment->ComponentTags.Add(TEXT("HomePlacementGuide"));
            Alignment->SetMesh(MakeMesh({}, EOutline::Guide));
            Alignment->RegisterComponent();
        }
        const auto Pose = Piece.Pose();
        FVector A, B;
        if (Piece.Kind == EPart::Fence)
        {
            // 防御墙以起点转向，连接线与新段方向一致。
            A = Pose.TransformPosition(FVector(-Piece.Extent().X,0,Piece.Extent().Z + 6));
            B = Pose.TransformPosition(FVector(Piece.Extent().X,0,Piece.Extent().Z + 6));
        }
        else
        {
            if (Piece.GuideAxis < 0 || Piece.GuideAxis > 1) return Alignment->SetVisibility(false);
            const int32 Axis = Piece.GuideAxis, Along = 1 - Axis;
            const FVector Other = Piece.Floor.InverseTransformPosition(Reference.Pose().GetLocation());
            FVector Point = Piece.Floor.InverseTransformPosition(Pose.GetLocation());
            const FVector AlignmentAxis = Pose.InverseTransformVector(
                Piece.Floor.GetUnitAxis(Axis ? EAxis::Y : EAxis::X));
            const FVector Size = Piece.Extent();
            const double Radius = FMath::Abs(AlignmentAxis.X)*Size.X + FMath::Abs(AlignmentAxis.Y)*Size.Y;
            // 同心时画中心线，贴边时画接触边，不能把两个物品的中心斜接起来。
            const double Delta = Other[Axis] - Point[Axis];
            if (FMath::Abs(Delta) > .5) Point[Axis] += FMath::Sign(Delta)*Radius;
            Point.Z += Size.Z + 5;
            FVector End = Point;
            Point[Along] = FMath::Min(Other[Along], End[Along]) - Radius;
            End[Along] = FMath::Max(Other[Along], End[Along]) + Radius;
            A = Piece.Floor.TransformPosition(Point);
            B = Piece.Floor.TransformPosition(End);
        }
        const bool bVisible = !A.Equals(B,.01);
        if (bVisible) Alignment->SetWorldTransform(RopeTransform(A, B));
        Alignment->SetVisibility(bVisible);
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
        if (Alignment.IsValid()) Alignment->SetVisibility(false);
        if (Preview.IsValid()) Preview->SetVisibility(false);
        if (Guide.IsValid()) Guide->SetVisibility(false);
    }
}
