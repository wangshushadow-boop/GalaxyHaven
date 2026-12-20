#include "Combat/GHImpactRouter.h"
#include "Building/GHBlockGrid.h"
#include "Building/GHBuildingDebris.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    constexpr int32 MaxMarks = 48;
    constexpr double MarkLife = 30.;

    EGHShotSurface PieceSurface(const GH::Building::FPiece& Piece, FVector Point, FVector Normal,
        FVector Center, FVector Extent)
    {
        using namespace GH::Building;
        using S = EGHShotSurface;
        if (Piece.Kind==EPart::Block)
        {
            FIntVector Cell;
            if (Block::PickCell(Piece.Cells,Point,Normal,Center,Extent,Cell))
            {
                const uint8 Material = Block::Find(Piece.Cells,Block::Index(Cell));
                if (Material==Block::Wood) return S::Wood;
                if (Material==Block::Iron || Material==Block::Copper) return S::Metal;
            }
            return S::Rock;
        }
        if (Piece.Kind!=EPart::Wall) return S::Metal;
        switch (Piece.bStone ? Piece.Surface : EGHWallSurface::Wood)
        {
        case EGHWallSurface::Timber:
        case EGHWallSurface::TimberFrame:
        case EGHWallSurface::Wood: return S::Wood;
        case EGHWallSurface::IronBrick:
        case EGHWallSurface::Steel:
        case EGHWallSurface::Copper: return S::Metal;
        case EGHWallSurface::Earth: return S::Soil;
        default: return S::Rock;
        }
    }

    EGHShotSurface ShotSurface(const FHitResult& Hit, const AGHGalaxyGameState* State)
    {
        using S = EGHShotSurface;
        const auto* Body = Hit.GetComponent();
        if (State && Body->ComponentHasTag(TEXT("HomeSurface")))
        {
            const auto Terrain = State->GetHomeTerrain();
            if (Terrain)
            {
                const auto Resource = Terrain->SurfaceMaterial((Hit.ImpactPoint-GH::Planet::HomeCenter)/100.,Hit.ImpactNormal);
                if (Resource==GH::Inventory::Soil) return S::Soil;
                if (Resource==GH::Inventory::IronOre || Resource==GH::Inventory::CopperOre) return S::Metal;
            }
            return S::Rock;
        }
        if (const auto* Box = Cast<UGHBuildingBox>(Body); Box && State && State->GetHomePieces().IsValidIndex(Box->PieceIndex))
        {
            const auto& Piece = State->GetHomePieces()[Box->PieceIndex];
            const auto& Floor = Piece.Floor;
            return PieceSurface(Piece,Floor.InverseTransformPosition(Hit.ImpactPoint),
                Floor.InverseTransformVectorNoScale(Hit.ImpactNormal),
                Floor.InverseTransformPosition(Box->GetComponentLocation()),Box->GetUnscaledBoxExtent());
        }
        // 脱落后整组共用一个碰撞体，需要在成员自己的局部空间辨认被打中的面。
        if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
        {
            for (const auto& Member : Group->GetMembers())
            {
                const auto Frame = Member.Relative*Group->GetActorTransform();
                const FVector Point = Frame.InverseTransformPosition(Hit.ImpactPoint);
                const auto Piece = Member.Piece();
                for (const auto& Box : Piece.CollisionBoxes())
                    if (FBox::BuildAABB(Box.Center,Box.Extent).ComputeSquaredDistanceToPoint(Point)<.01)
                        return PieceSurface(Piece,Point,Frame.InverseTransformVectorNoScale(Hit.ImpactNormal),
                            Box.Center,Box.Extent);
            }
        }
        return Cast<AGHFallenRock>(Hit.GetActor()) ? S::Rock : S::Metal;
    }

    // 用深色凹心、破碎的亮边和焦痕表现深度，几何仅用于显示，不参与射线、导航和物理。
    UE::Geometry::FDynamicMesh3 BulletMark(EGHShotSurface Surface, int32 Seed)
    {
        using namespace UE::Geometry;
        const bool Metal = Surface==EGHShotSurface::Metal, Wood = Surface==EGHShotSurface::Wood;
        const bool Soil = Surface==EGHShotSurface::Soil;
        const double Radius = Metal ? 2.9 : Wood ? 3.2 : Soil ? 4.8 : 4.;
        const FLinearColor Rim(Metal ? FColor(180,197,208) : Wood ? FColor(208,149,80) :
            Soil ? FColor(121,89,56) : FColor(175,158,134));
        FRandomStream Noise(Seed);
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const auto Vertex = [&](FVector V, FLinearColor Color)
        {
            Mesh.AppendVertex(V);
            Colors->AppendElement(FVector4f(Color.R,Color.G,Color.B,1.f));
        };
        const auto Face = [&](int32 A, int32 B, int32 C)
        {
            const FIndex3i Tri(A,B,C);
            Colors->SetTriangle(Mesh.AppendTriangle(Tri),Tri);
        };
        constexpr int32 Count = 16;
        Vertex(FVector::ZeroVector,FLinearColor(.003f,.002f,.002f));
        for (int32 I=0; I<Count; ++I)
        {
            const double A = UE_TWO_PI*I/Count;
            const FVector Ray = FVector(FMath::Cos(A),FMath::Sin(A),0.)*Radius;
            const float R = Noise.FRandRange(Metal ? .92f : .72f,1.05f);
            Vertex(Ray*(R*.48),FLinearColor(.012f,.009f,.007f));
            Vertex(Ray*(R*.66),Rim*Noise.FRandRange(.28f,1.f));
            Vertex(Ray*(Wood && I%8==0 ? 1.9 : R),Rim*.13f);
        }
        for (int32 I=0; I<Count; ++I)
        {
            const int32 A = 1+I*3, B = 1+((I+1)%Count)*3;
            Face(0,B,A);
            for (int32 J=0; J<2; ++J)
            {
                Face(A+J,B+J,B+J+1);
                Face(A+J,B+J+1,A+J+1);
            }
        }
        return Mesh;
    }
}

void UGHImpactRouter::HitSurface(AGHPlanetCharacter& Pawn, FVector Point, FVector Normal)
{
    auto* World = GetWorld();
    if (Pawn.GetWorld()!=World || World->GetNetMode()!=NM_Client || Normal.IsNearlyZero()) return;
    // 只在权威落点附近找本机组件。表面已拆除时不把弹痕投到后面的物体上。
    FHitResult Hit;
    if (!World->LineTraceSingleByChannel(Hit,Point+Normal*3.,Point-Normal*3.,ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(BulletSurface),true,&Pawn)) || !Hit.IsValidBlockingHit() ||
        !Hit.GetComponent() || Cast<APawn>(Hit.GetActor()) || Hit.ImpactNormal.Dot(Normal)<.9) return;
    auto* Parent = Hit.GetComponent();
    const auto Surface = ShotSurface(Hit,World->GetGameState<AGHGalaxyGameState>());
    const EAudio Cue = Surface==EGHShotSurface::Metal ? EAudio::Metal : Surface==EGHShotSurface::Wood ?
        EAudio::Wood : Surface==EGHShotSurface::Soil ? EAudio::Soil : EAudio::Rock;
    Sound(Cue,Hit.ImpactPoint,1,false);
    if (!MarkMaterial)
        MarkMaterial = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/GalaxyHaven/Terrain/M_GHBuildPreview.M_GHBuildPreview"));
    if (!MarkMaterial) return;

    // 同一位置连续中弹时刷新原弹孔，避免叠放透明面。队列始终按最近一次命中排序。
    const double Now = World->GetTimeSeconds();
    const int32 Previous = Marks.IndexOfByPredicate([&](const FMark& Mark)
    {
        const auto* Mesh = Mark.Mesh.Get();
        return Mesh && Mark.Parent.Get()==Parent && Mark.Surface==Surface &&
            Mesh->GetUpVector().Dot(Hit.ImpactNormal)>.98 &&
            FVector::DistSquared(Mesh->GetComponentLocation(),Hit.ImpactPoint)<1.;
    });
    if (Previous!=INDEX_NONE)
    {
        auto* Mesh = Marks[Previous].Mesh.Get();
        Mesh->SetMaterial(0,MarkMaterial);
        Marks.RemoveAt(Previous,1,EAllowShrinking::No);
        Marks.Add({Mesh,Parent,Surface,Hit.ImpactPoint,Hit.ImpactNormal,Now});
        return;
    }
    if (Marks.Num()>=MaxMarks)
    {
        if (auto* Old = Marks[0].Mesh.Get()) Old->DestroyComponent();
        Marks.RemoveAt(0,1,EAllowShrinking::No);
    }
    auto* Mark = NewObject<UDynamicMeshComponent>(Parent->GetOwner(),NAME_None,RF_Transient);
    Mark->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
    Mark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mark->SetCanEverAffectNavigation(false);
    Mark->SetCastShadow(false);
    Mark->SetupAttachment(Parent);
    const FTransform Frame(FRotationMatrix::MakeFromZ(Hit.ImpactNormal).ToQuat(),Hit.ImpactPoint+Hit.ImpactNormal*.35);
    Mark->SetRelativeTransform(Frame.GetRelativeTransform(Parent->GetComponentTransform()));
    Mark->SetMesh(BulletMark(Surface,int32(GetTypeHash(Point))));
    Mark->SetMaterial(0,MarkMaterial);
    Mark->RegisterComponent();
    Marks.Add({Mark,Parent,Surface,Hit.ImpactPoint,Hit.ImpactNormal,Now});
}

void UGHImpactRouter::UpdateMarks(double Now)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const bool Edited = State && State->GetTerrainRevision()!=TerrainRevision;
    if (Edited) TerrainRevision = State->GetTerrainRevision();
    Marks.RemoveAll([&](const FMark& Mark)
    {
        auto* Mesh = Mark.Mesh.Get();
        auto* Parent = Mark.Parent.Get();
        if (!Mesh) return true;
        const double Age = Now-Mark.At;
        bool Remove = Age>=MarkLife || !Parent || Mesh->GetAttachParent()!=Parent || !Parent->IsCollisionEnabled();
        if (!Remove && Edited && Parent->ComponentHasTag(TEXT("HomeSurface")))
        {
            FHitResult Hit;
            Remove = !Parent->LineTraceComponent(Hit,Mark.Point+Mark.Normal,Mark.Point-Mark.Normal,
                FCollisionQueryParams(SCENE_QUERY_STAT(BulletTerrain),true));
        }
        if (Remove)
        {
            Mesh->DestroyComponent();
            return true;
        }
        if (Age>MarkLife-3.)
        {
            auto* Fade = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
            if (!Fade) Fade = Mesh->CreateDynamicMaterialInstance(0,MarkMaterial);
            if (Fade) Fade->SetScalarParameterValue(TEXT("PreviewOpacity"),float(FMath::SmoothStep(0.,3.,MarkLife-Age)));
        }
        return false;
    });
}

void UGHImpactRouter::ClearMarks()
{
    for (const FMark& Mark : Marks)
        if (auto* Mesh = Mark.Mesh.Get()) Mesh->DestroyComponent();
    Marks.Reset();
}
