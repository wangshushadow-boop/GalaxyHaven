#include "Planet/GHPlanetCharacter.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHModuleGround.h"
#include "Building/GHStockSolid.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"

bool FGHDrillShape::Valid() const
{
    if (!FMath::IsFinite(Remaining) || Remaining < 0 || Remaining > 1 || Boxes.Num() > MaxBoxes) return false;
    if (Remaining == 1 || Remaining == 0) return Boxes.IsEmpty();
    for (const auto& Box : Boxes)
        if (!Box.IsValid || Box.Min.ContainsNaN() || Box.Max.ContainsNaN() || Box.GetExtent().GetMin() <= 0)
            return false;
    return !Boxes.IsEmpty();
}

bool FGHDrillShape::Connected() const
{
    if (!Edited()) return true;
    if (Boxes.IsEmpty()) return false;
    TBitArray<> Seen(false,Boxes.Num());
    TArray<int32,TInlineAllocator<16>> Queue{0};
    Seen[0] = true;
    // 只认有面积的接触面。共边或共点的碎段不能继续传力。
    for (int32 I = 0; I < Queue.Num(); ++I)
    {
        const FBox& A = Boxes[Queue[I]];
        for (int32 J = 0; J < Boxes.Num(); ++J)
        {
            if (Seen[J]) continue;
            const FBox& B = Boxes[J];
            const FVector Overlap = A.Max.ComponentMin(B.Max) - A.Min.ComponentMax(B.Min);
            if (Overlap.GetMin() < -UE_KINDA_SMALL_NUMBER ||
                (Overlap.X > 0.) + (Overlap.Y > 0.) + (Overlap.Z > 0.) < 2) continue;
            Seen[J] = true;
            Queue.Add(J);
        }
    }
    return Queue.Num() == Boxes.Num();
}

bool GH::Building::FPiece::HasFooting(int32 Index) const
{
    return GroundModule() && Module::Solid::Contains(*this,Pose().InverseTransformPosition(
        Floor.TransformPosition(Footing(Index))));
}

bool GH::Building::FPiece::CutLocal(FVector Point, double Radius)
{
    if (Kind != EPart::Module || Point.ContainsNaN() || !FMath::IsFinite(Radius) || Radius <= 0) return false;
    // 刀盒内接选区球，沿三个轴依次剥出不重叠的余料。首刀给小型完整构件留出余量。
    double Half = Radius / FMath::Sqrt(3.);
    if (!Drill.Edited() && Extent().GetMax() > 0) Half = FMath::Min(Half,Extent().GetMax() * .8);
    // 边界向选区内取整，连续移动钻头时避免产生大量狭长碎片。
    FVector Min = Point - FVector(Half), Max = Point + FVector(Half);
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        Min[Axis] = 5. * FMath::CeilToDouble(Min[Axis] / 5.);
        Max[Axis] = 5. * FMath::FloorToDouble(Max[Axis] / 5.);
    }
    FGHDrillShape Next;
    const auto Keep = [&](FVector A, FVector B)
    {
        if ((B - A).GetMin() < .1) return;
        Next.Boxes.Emplace(A,B);
    };
    bool bCut = false;
    for (const auto& Box : CollisionBoxes())
    {
        FVector A = Box.Center - Box.Extent, B = Box.Center + Box.Extent;
        const FVector Low = A.ComponentMax(Min), High = B.ComponentMin(Max);
        if ((High - Low).GetMin() <= UE_SMALL_NUMBER)
        {
            Keep(A,B);
            continue;
        }
        bCut = true;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            FVector End = B;
            End[Axis] = Low[Axis];
            Keep(A,End);
            A[Axis] = Low[Axis];
            FVector Start = A;
            Start[Axis] = High[Axis];
            Keep(Start,B);
            B[Axis] = High[Axis];
        }
    }
    if (!bCut) return false;
    // 合并刚好共面的相邻余料，不填回已钻出的孔洞。
    if (Next.Boxes.Num() <= FGHDrillShape::MaxBoxes * 2)
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const int32 U = (Axis+1)%3, V = (Axis+2)%3;
        for (int32 I = 0; I < Next.Boxes.Num(); ++I)
        for (int32 J = Next.Boxes.Num()-1; J > I; --J)
        {
            auto& A = Next.Boxes[I];
            const auto& B = Next.Boxes[J];
            if (A.Min[U] != B.Min[U] || A.Max[U] != B.Max[U] ||
                A.Min[V] != B.Min[V] || A.Max[V] != B.Max[V] ||
                (A.Min[Axis] != B.Max[Axis] && A.Max[Axis] != B.Min[Axis])) continue;
            A += B;
            Next.Boxes.RemoveAtSwap(J,1,EAllowShrinking::No);
        }
    }
    auto Candidate = *this;
    Candidate.Drill = MoveTemp(Next);
    if (!Module::Solid::RestrictDrill(Candidate) ||
        Module::VolumeCm3(Candidate) >= Module::VolumeCm3(*this)-UE_DOUBLE_SMALL_NUMBER) return false;
    Drill = MoveTemp(Candidate.Drill);
    // 余料可能已经失去与地形接触的部分，交由现场重新采样。
    Contacts = 0;
    return true;
}

bool AGHPlanetCharacter::DrillObject(const FHitResult& Hit, int32 TargetPiece, AActor* MovingTarget,
    int32 BuildVersion, const GH::Planet::FTerrainBrush& Brush, FText& Feedback)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!HasAuthority() || !Scene || !Scene->IsReady() || (MovingTarget && Hit.GetActor() != MovingTarget))
        return false;
    const FVector Point = Hit.ImpactPoint;
    if (TargetPiece == INDEX_NONE)
    {
        auto* Rock = Cast<AGHFallenRock>(MovingTarget);
        return Rock && State->HomeTerrain && Rock->Chip(*Scene,*State->HomeTerrain,Point,Brush.RadiusCm());
    }
    if (TargetPiece <= 0 || State->GetBuildRevision() != BuildVersion || BuildVersion == MAX_int32) return false;
    const double Radius = Brush.CuttingRadiusCm();
    auto& Parts = State->HomePieces;
    if (MovingTarget)
    {
        auto* Group = Cast<AGHBuildingDebris>(MovingTarget);
        if (!Group || !Group->IsActiveGroup() || Scene->FindDebris(TargetPiece) != Group) return false;
        // 刚体的多个成员共用一个碰撞组件，按当前姿态定位被钻到的那一个。
        const FVector Local = Group->GetActorTransform().InverseTransformPosition(Point);
        int32 Id = 0;
        FVector CutPoint = FVector::ZeroVector;
        double Best = 4.;
        for (const auto& Member : Group->GetMembers())
        {
            const FVector P = Member.Relative.InverseTransformPosition(Local);
            const double Distance = Module::Solid::DistanceSquared(Member.Piece(),P);
            if (Distance >= Best) continue;
            Best = Distance;
            Id = Member.Id;
            CutPoint = P;
        }
        const int32 Index = Parts.IndexOfByPredicate([&](const FPiece& P)
            { return P.Id == Id && P.GroupId == TargetPiece && !P.bRemoved; });
        if (Index == INDEX_NONE) return false;
        auto Next = Parts[Index];
        if (!Next.CutLocal(CutPoint,Radius)) return false;
        if (Next.Drill.Remaining <= 0.f && !Parts.ContainsByPredicate([&](const FPiece& P)
            { return P.GroupId == TargetPiece && P.Id != Id && P.Drill.Remaining > 0; }))
            return State->Dismantle(Parts[Index]);
        Parts[Index].Drill = MoveTemp(Next.Drill);
        const int32 Changed[] = {Index};
        Scene->SyncBuildings(Changed);
        State->PublishPieces(Changed);
        return true;
    }

    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box || !Parts.IsValidIndex(Box->PieceIndex)) return false;
    const int32 Index = Box->PieceIndex;
    const auto& Part = Parts[Index];
    if (!Part.Fixed() || Part.Id != TargetPiece || !Part.Owns(Box)) return false;
    if (CheckDismantle(*GetWorld(),Part) != EPlacement::Ready)
    {
        Feedback = INVTEXT("请先完成支撑上的生产工单");
#if WITH_DEV_AUTOMATION_TESTS
        UE_LOG(LogTemp, Display, TEXT("Drill blocked reason=MillInUse id=%d rev=%d"), Part.Id, BuildVersion);
#endif
        return false;
    }
    if (Part.Kind != EPart::Module) return false;
    auto Pending = Parts;
    auto& Next = Pending[Index];
    if (!Next.CutLocal(Part.Pose().InverseTransformPosition(Point),Radius)) return false;
    Next.bRemoved = Next.Drill.Remaining <= 0;
    if (!Next.bRemoved) Next.Contacts = Module::GroundContacts(*GetWorld(),Next);
    return State->ResolveSupports(Pending,{Index});
}
