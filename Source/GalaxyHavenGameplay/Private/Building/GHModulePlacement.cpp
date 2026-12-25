#include "Building/GHModulePlacement.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHPartShape.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building::Module
{
    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part)
    {
        if (!Host.Fixed() || !Cost(Part.Spec) || Turns < 0 || Turns >= 24 ||
            Point.ContainsNaN() || !Normal.IsNormalized()) return EPlacement::Invalid;
        Part.Kind = EPart::Module;
        Part.FloorId = Host.FloorId;
        Part.HostId = Host.Id;
        Part.Floor = Host.Floor;
        Part.Rotation = uint8(Turns%4 * 6);
        const auto P = Host.Floor.InverseTransformPosition(Point);
        const auto N = Host.Floor.InverseTransformVectorNoScale(Normal);
        const int32 Axis = N.GetAbs().GetMax() == FMath::Abs(N.Z) ? 2 : (FMath::Abs(N.X) > FMath::Abs(N.Y) ? 0 : 1);
        if (FMath::Abs(N[Axis]) < .999) return EPlacement::Invalid;
        const auto Relative = Host.Pose().GetRelativeTransform(Host.Floor);
        const auto Domain = FBox::BuildAABB(FVector::ZeroVector,Host.Extent()).TransformBy(Relative);
        auto Half = Extent(Part);
        if (Turns%2) Swap(Half.X,Half.Y);
        // 在被点中的面上按最小模数定位。比承载面大的板可外挑，杆的端面优先对心。
        FVector Center = P;
        for (int32 I = 0; I < 3; ++I)
        {
            if (I == Axis)
                Center[I] += FMath::Sign(N[I])*Half[I];
            else
            {
                const double Span = Domain.GetSize()[I];
                const double Start = Domain.Min[I]+Half[I];
                const double Pitch = FMath::Min(2.*Half[I],100.);
                Center[I] = Span <= 2.*Half[I]+.1 ? Domain.GetCenter()[I] :
                    FMath::Clamp(Start+FMath::RoundToDouble((P[I]-Start)/Pitch)*Pitch,Start,Domain.Max[I]-Half[I]);
            }
        }
        if (Center.ContainsNaN() || Center.GetMin() < MIN_int32+1024 || Center.GetMax() > MAX_int32-1024)
            return EPlacement::Limit;
        Part.LocalCm = FIntVector(FMath::RoundToInt(Center.X), FMath::RoundToInt(Center.Y), FMath::RoundToInt(Center.Z));
        return Supports(Host,Part) ? EPlacement::Ready : EPlacement::NeedSupport;
    }

    // 主面由射线锁定，所有其他实心接面按下方优先、编号次序排列。输入顺序不影响接头序号。
    void AutoLink(TConstArrayView<FPiece> Parts, FPiece& Part, TConstArrayView<FPiece> Pending)
    {
        if (Part.Kind != EPart::Module || !Part.HostId) return;
        const auto Center = Part.Pose().GetLocation();
        const double Radius = Part.Extent().Size();
        TArray<int32,TInlineAllocator<8>> Ids;
        const auto Collect = [&](TConstArrayView<FPiece> Candidates)
        {
            for (const auto& P : Candidates)
            {
                if (!P.Fixed() || P.Id <= 0 || P.Id == Part.HostId || P.Id >= Part.Id ||
                    P.Kind == EPart::Block || P.Kind == EPart::Stairs || P.Kind == EPart::Decor ||
                    P.Kind == EPart::Fence || Part.BrokenSupports.Contains(P.Id)) continue;
                if (FVector::DistSquared(Center,P.Pose().GetLocation()) >
                    FMath::Square(Radius+P.Extent().Size()+.1)) continue;
                int32 Direction;
                FVector Local;
                if (ContactFace(P,Part,Local,Direction))
                    Ids.Add(Direction == 3 ? -P.Id : P.Id);
            }
        };
        Collect(Parts);
        Collect(Pending);
        Ids.Sort([](int32 A, int32 B){ return A < 0 && B < 0 ? A > B : A < B; });
        Part.LinkId = 0;
        Part.ExtraSupports.Reset();
        for (const int32 Key : Ids)
        {
            const int32 Id = FMath::Abs(Key);
            if (!Part.LinkId) Part.LinkId = Id;
            else if (Id != Part.LinkId && (Part.ExtraSupports.IsEmpty() || Id != Part.ExtraSupports.Last()))
                Part.ExtraSupports.Add(Id);
        }
    }

    EPlacement Repeat(const TArray<FPiece>& Parts, const FPiece& Origin, FVector Eye, FVector Aim,
        FIntPoint& End, FConstructionPlan& Plan)
    {
        const auto Pose = Origin.Pose();
        const auto Start = Pose.InverseTransformPosition(Eye);
        const auto Direction = Pose.InverseTransformVectorNoScale(Aim);
        const auto Size = Extent(Origin)*2.;
        const bool bVertical = Size.Z > Size.X && Size.Z > Size.Y && Size.X == Size.Y;
        const bool bArea = Size.X >= 100. && Size.Y >= 100. && Size.Z <= 20.;
        const int32 Axis = bVertical ? (FMath::Abs(Direction.X) > FMath::Abs(Direction.Y) ? 0 : 1) : 2;
        if (FMath::Abs(Direction[Axis]) < .0001) return EPlacement::Miss;
        const double Distance = -Start[Axis] / Direction[Axis];
        if (Distance <= 0. || Distance > 3000.) return EPlacement::TooFar;
        const FVector Delta = Start + Distance*Direction;
        End = FIntPoint(FMath::RoundToInt(bVertical ? Delta.Z/Size.Z : Delta.X/Size.X),
            bArea ? FMath::RoundToInt(Delta.Y/Size.Y) : 0);
        const int32 Width = FMath::Abs(End.X)+1, Depth = FMath::Abs(End.Y)+1;
        if (Width > Construction::MaxSide || Depth > Construction::MaxSide ||
            Origin.Id > MAX_int32 - Width*Depth) return EPlacement::Limit;

        const auto* Host = Parts.FindByPredicate([&](const FPiece& P){ return P.Id == Origin.HostId; });
        if (!Host && !Origin.GroundModule()) return EPlacement::Stale;
        FConstructionPlan Pending;
        for (int32 J = 0; J < Depth; ++J)
        for (int32 I = 0; I < Width; ++I)
        {
            auto P = Origin;
            P.Id += Pending.Added.Num();
            const double X = I * FMath::Sign(End.X);
            const double Y = J * FMath::Sign(End.Y);
            const FVector Local = FVector(Origin.LocalCm) + Origin.Floor.InverseTransformVectorNoScale(
                Pose.TransformVectorNoScale(bVertical ? FVector(0,0,X*Size.Z) : FVector(X*Size.X,Y*Size.Y,0)));
            if (Local.GetMin() < MIN_int32+1024 || Local.GetMax() > MAX_int32-1024) return EPlacement::Limit;
            P.LocalCm = FIntVector(FMath::RoundToInt(Local.X),FMath::RoundToInt(Local.Y),FMath::RoundToInt(Local.Z));
            if (!I && !J)
            {
                if (!Pending.Cost.AddModule(P.Spec)) return EPlacement::Invalid;
                Pending.Added.Add(MoveTemp(P));
                continue;
            }
            P.LinkId = 0;
            P.ExtraSupports.Reset();
            if (Origin.GroundModule() && !bVertical)
            {
                P.Floor.SetLocation(P.Floor.TransformPosition(FVector(P.LocalCm-Origin.LocalCm)));
                P.FloorId = P.Id;
                P.LocalCm = Origin.LocalCm;
            }
            else if (!Host || !Supports(*Host,P))
            {
                const int32 Prev = Pending.Added.Num() - (I ? 1 : Width);
                if (Prev < 0) return EPlacement::NeedSupport;
                P.HostId = Pending.Added[Prev].Id;
                if (!Supports(Pending.Added[Prev],P)) return EPlacement::NeedSupport;
            }
            AutoLink(Parts,P,Pending.Added);
            if (!Pending.Cost.AddModule(P.Spec)) return EPlacement::Invalid;
            Pending.Added.Add(MoveTemp(P));
        }
        Plan = MoveTemp(Pending);
        return EPlacement::Ready;
    }

    EPlacement Preview(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, const FHitResult& Hit,
        FGHPartSpec Spec, int32 Turns, FPiece& Part, FGHBuildRequest& Request)
    {
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        const int32 Last = Parts.IsEmpty() ? 0 : Parts.Last().Id;
        if (Last >= MAX_int32) return EPlacement::Limit;
        const auto& World = *Pawn.GetWorld();
        Part.Id = Last+1;
        Part.Kind = EPart::Module;
        Part.Spec = Spec;
        if (!Cost(Spec)) return EPlacement::Invalid;
        EPlacement Result;
        if (Box)
        {
            if (!Parts.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            const auto& Host = Parts[Box->PieceIndex];
            if (!Host.Owns(Box)) return EPlacement::Stale;
            Request.TargetId = Host.Id;
            Result = Fit(Host,Hit.ImpactPoint,Hit.ImpactNormal,Turns,Part);
            if (Result == EPlacement::Ready) AutoLink(Parts,Part);
        }
        else
        {
            Result = Ground(World,Hit,Turns,Part);
            if (Result == EPlacement::Ready) AlignGround(Parts,Part);
        }
        if (Result != EPlacement::Ready) return Result;
        const auto Settings = Tuning(World);
        Result = Validation::CheckSpace(World,Parts,Part,Settings,false);
        if (Result != EPlacement::Ready) return Result;
        FConstructionPlan Plan;
        Plan.Added.Add(Part);
        Result = Construction::CheckStructure(Parts, Plan, Settings, LoadRules(World));
        if (Result != EPlacement::Ready) return Result;
        const auto* Bag = Pawn.GetController() ? Pawn.GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Bag) return EPlacement::Stale;
        Request.InventoryRevision = Bag->GetSnapshot().Revision;
        Inventory::FAmounts Need{};
        GetIngredients(Spec, Need);
        for (int32 I = 0; I < Inventory::ResourceCount; ++I)
            if (Bag->GetSnapshot().Quantity(I) < Need[I]) return EPlacement::Shortage;
        return EPlacement::Ready;
    }
}
