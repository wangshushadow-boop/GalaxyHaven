#include "Building/GHWinchComponent.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Net/UnrealNetwork.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHModuleGround.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"

using namespace GH::Building;

namespace
{
    // 构件通常按编号顺序追加。即使顺序改变也必须按稳定编号匹配。
    const FPiece* WinchPart(const TArray<FPiece>& Parts, int32 Id)
    {
        if (Id <= 0) return nullptr;
        if (Parts.IsValidIndex(Id - 1) && Parts[Id - 1].Id == Id) return &Parts[Id - 1];
        return Parts.FindByPredicate([Id](const FPiece& Part) { return Part.Id == Id; });
    }

    bool SameBody(const FGHWinchPoint& A, const FGHWinchPoint& B)
    {
        return A.Id == B.Id || (A.GroupId && A.GroupId == B.GroupId);
    }

    struct FCableEnd
    {
        FVector Position;
        const FPiece* Part = nullptr;
        UPrimitiveComponent* Body = nullptr;

        bool Resolve(const AGHGalaxyGameState& State, const FGHWinchPoint& Point)
        {
            Part = WinchPart(State.Planet().Structures().Pieces(), Point.Id);
            // 建筑增量和角色复制可能乱序到达，先核对挂点处是否仍有材料。
            if (!Part || !HasWinchMaterial(*Part, Point)) return false;
            if (!Point.GroupId)
            {
                if (!Part->Active()) return false;
                Position = Part->Pose().TransformPosition(Point.LocalPoint(Part->Spec));
                return true;
            }
            const auto* Scene = State.Planet().Scene();
            auto* Group = Scene ? Scene->FindDebris(Point.GroupId) : nullptr;
            if (!Group || !Group->IsActiveGroup() || Group->FromFire()) return false;
            for (const auto& Member : Group->GetMembers())
            {
                if (Member.Id != Point.Id) continue;
                Body = Cast<UPrimitiveComponent>(Group->GetRootComponent());
                Position = Group->GetActorTransform().TransformPosition(Member.Relative.TransformPosition(Point.LocalPoint(Part->Spec)));
                return Body && (Body->IsSimulatingPhysics() || Group->IsWaitingForTerrain());
            }
            return false;
        }

        FVector Velocity() const
        {
            return Body ? Body->GetPhysicsLinearVelocityAtPoint(Position) : FVector::ZeroVector;
        }
    };
}

UGHWinchComponent::UGHWinchComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHWinchComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHWinchComponent, Winch);
}

void UGHWinchComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner()) Release(TEXT("endplay"));
    Super::EndPlay(Reason);
}

int32 UGHWinchComponent::GetPoints(FVector& A, FVector& B) const
{
    if (!Winch.A.Id) return 0;
    const auto* WorldState = GetWorld()->GetGameState<AGHGalaxyGameState>();
    FCableEnd First, Second;
    if (!WorldState || !WorldState->Planet().Structures().IsReady() || !First.Resolve(*WorldState, Winch.A)) return 0;
    A = First.Position;
    if (!Second.Resolve(*WorldState, Winch.B)) return 1;
    B = Second.Position;
    return 2;
}

EPlacement UGHWinchComponent::Preview(FVector Eye, FVector Aim, FGHBuildRequest& Request,
    FGHWinchPoint* Point) const
{
    Request = {};
    if (Winch.B.Id) return EPlacement::Occupied;
    const auto* World = GetWorld();
    const auto* WorldState = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!WorldState || !WorldState->Planet().Structures().IsReady() || !WorldState->Planet().Terrain() || WorldState->Planet().Revision() < 0)
        return EPlacement::Stale;
    FHitResult Hit;
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto Ray = PlacementFromTrace(Pawn->TraceSite(Eye, Aim, Hit));
    if (Ray != EPlacement::Ready) return Ray;
    FGHWinchPoint Anchor;
    const auto Capture = [&](const FPiece& Part, const FTransform& Pose)
    {
        return MakeWinchPoint(Part, Pose.InverseTransformPosition(Hit.ImpactPoint),
            Pose.InverseTransformVectorNoScale(Hit.ImpactNormal), Anchor);
    };
    const auto& Parts = WorldState->Planet().Structures().Pieces();
    const FPiece* Target = nullptr;
    if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
    {
        if (!Parts.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
        Target = &Parts[Box->PieceIndex];
        if (!Target->Fixed() || !Target->Owns(Box) || !Capture(*Target, Target->Pose())) return EPlacement::Stale;
        if (!Module::EnsurePart(WorldState->Planet().Scene(), *Target)) return EPlacement::Pending;
    }
    else if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
    {
        if (!Group->IsActiveGroup() || WorldState->Planet().Scene()->FindDebris(Group->GetGroupId()) != Group)
            return EPlacement::Stale;
        if (Group->FromFire()) return EPlacement::Blocked;
        // 同一碰撞组件可能包含多件构件，按每个成员的实际局部形状定位。
        for (const auto& Member : Group->GetMembers())
        {
            const auto* Part = WinchPart(Parts, Member.Id);
            if (Part && Part->GroupId == Group->GetGroupId() && Capture(*Part, Member.Relative * Group->GetActorTransform()))
            {
                Target = Part;
                break;
            }
        }
    }
    if (!Target) return EPlacement::Miss;
    if (Winch.A.Id)
    {
        if (SameBody(Winch.A, Anchor)) return EPlacement::Occupied;
        FCableEnd First;
        if (!First.Resolve(*WorldState, Winch.A)) return EPlacement::Stale;
        if (FVector::DistSquared(First.Position, Hit.ImpactPoint) > FMath::Square(1800.)) return EPlacement::TooFar;
        if (!WorldState->Planet().Scene()->EnsureSight(First.Position, Hit.ImpactPoint, 1.)) return EPlacement::Pending;
    }
    Request.Action = EGHBuildAction::Winch;
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.Hit = Hit.ImpactPoint;
    Request.TargetId = Target->Id;
    Request.GroupId = Target->GroupId;
    Request.Kind = uint8(Target->Kind);
    CapturePlacementVersions(Request, *WorldState, *World);
    Request.WinchSerial = Winch.Serial;
    if (Point) *Point = Anchor;
    return EPlacement::Ready;
}

EPlacement UGHWinchComponent::Decide(const FGHBuildRequest& Request, int32& PieceId)
{
    if (Request.WinchSerial != Winch.Serial) return EPlacement::Stale;
    if (Request.Action == EGHBuildAction::Release)
    {
        if (!Winch.A.Id) return EPlacement::Invalid;
        Release(TEXT("manual"));
        return EPlacement::Ready;
    }
    if (Winch.Serial >= MAX_int32 - 1) return EPlacement::Invalid;
    if (Request.Action == EGHBuildAction::Reel)
    {
        if (!Winch.B.Id) return EPlacement::Invalid;
        Winch.bReeling = !Winch.bReeling;
    }
    else
    {
        FGHBuildRequest Actual;
        FGHWinchPoint Point;
        const auto Status = Preview(Request.Eye, Request.Aim, Actual, &Point);
        if (Status != EPlacement::Ready) return Status;
        if (Actual.TargetId != Request.TargetId || Actual.GroupId != Request.GroupId ||
            Actual.Kind != Request.Kind ||
            !Actual.Hit.Equals(Request.Hit, Actual.GroupId ? 15. : 1.)) return EPlacement::Stale;
        if (!Winch.A.Id)
        {
            auto& Model = GetWorld()->GetGameState<AGHGalaxyGameState>()->Planet().Structures();
            Model.OnPartsChanged.AddUObject(this, &ThisClass::RefreshAnchors);
            Winch.A = Point;
        }
        else
        {
            auto* WorldState = GetWorld()->GetGameState<AGHGalaxyGameState>();
            FCableEnd First;
            if (!First.Resolve(*WorldState, Winch.A)) return EPlacement::Stale;
            Winch.B = Point;
            CableLength = FVector::Dist(First.Position, Actual.Hit);
            WorldState->Planet().Scene()->bStepStructures = true;
        }
        PieceId = Point.Id;
    }
    Publish();
    return EPlacement::Ready;
}

void UGHWinchComponent::Publish()
{
    ++Winch.Serial;
    GetOwner()->ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven winch player=%s serial=%d a=%d/%d b=%d/%d reel=%d"),
        *GetOwner()->GetName(), Winch.Serial, Winch.A.Id, Winch.A.GroupId, Winch.B.Id, Winch.B.GroupId, Winch.bReeling);
}

void UGHWinchComponent::Release(const TCHAR* Reason)
{
    if (!GetOwner()->HasAuthority() || !Winch.A.Id) return;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven winch release player=%s reason=%s"), *GetOwner()->GetName(), Reason);
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
        State->Planet().Structures().OnPartsChanged.RemoveAll(this);
    Winch.A = {};
    Winch.B = {};
    Winch.bReeling = false;
    CableLength = 0;
    Publish();
}

void UGHWinchComponent::RefreshAnchors(const TArray<FPiece>& Parts, TConstArrayView<int32> Changed,
    const TMap<int32,int32>* FragmentSources)
{
    if (!Winch.A.Id) return;
    auto A = Winch.A;
    auto B = Winch.B;
    if (!RemapWinchPoint(Parts, A, Changed, FragmentSources) ||
        (B.Id && (!RemapWinchPoint(Parts, B, Changed, FragmentSources) || SameBody(A, B))))
    {
        Release(TEXT("lost anchor"));
        return;
    }
    if (A.Id == Winch.A.Id && B.Id == Winch.B.Id && A.GroupId == Winch.A.GroupId && B.GroupId == Winch.B.GroupId)
        return;
    // 火致脱落不能把原有挂点的拉力传给另一端，单挂点也同步解除。
    const auto* Scene = GetWorld()->GetGameState<AGHGalaxyGameState>()->Planet().Scene();
    for (int32 Id : {A.GroupId, B.GroupId})
        if (const auto* Group = Id && Scene ? Scene->FindDebris(Id) : nullptr; Group && Group->FromFire())
            return Release(TEXT("fire debris"));
    if (Winch.Serial >= MAX_int32 - 1) return Release(TEXT("serial limit"));
    Winch.A = A;
    Winch.B = B;
    Publish();
}

bool UGHWinchComponent::Step(const AGHGalaxyGameState& WorldState, double Seconds, int32 Budget, TArray<FImpact>& Batch)
{
    if (!Winch.B.Id) return false;
    FCableEnd A, B;
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->IsPlayerControlled() || !A.Resolve(WorldState, Winch.A) || !B.Resolve(WorldState, Winch.B))
    {
        Release(TEXT("invalid body"));
        return false;
    }

    // 端点有效但沿途缺块时保留挂点，本步不收绳也不施力。
    auto* Scene = WorldState.Planet().Scene();
    if ((A.Body && !A.Body->IsSimulatingPhysics()) || (B.Body && !B.Body->IsSimulatingPhysics()) ||
        !Scene || !Scene->EnsureSight(A.Position, B.Position, 1.)) return true;

    // 单向距离约束。暂停锁住放绳长度，绳松弛时不推开物体。阻尼使用挂点处速度，含角速度。
    const double ReelSpeed = GH::Debug::Read(GetWorld(), EGHParam::WinchSpeed);
    if (Winch.bReeling && ReelSpeed > 0 && FMath::IsFinite(ReelSpeed))
        CableLength -= FMath::Min(FMath::Max(0., CableLength - 30.), ReelSpeed * Seconds);
    const FVector Offset = B.Position - A.Position;
    const double Length = Offset.Size();
    if (Length <= CableLength || !FMath::IsFinite(Length)) return true;
    const FVector Axis = Offset / Length;
    const double InvMass = (A.Body ? 1. / A.Body->GetMass() : 0.) + (B.Body ? 1. / B.Body->GetMass() : 0.);
    const double Rate = FVector::DotProduct(B.Velocity() - A.Velocity(), Axis);
    const double Force = WinchTension(Length - CableLength, Rate, InvMass, GH::Debug::Read(GetWorld(), EGHParam::WinchMaxForce));
    if (Force <= 0) return true;
    const auto Pull = [&](const FCableEnd& End, FVector Direction)
    {
        if (End.Body)
        {
            End.Body->AddForceAtLocation(Direction * Force, End.Position);
            return;
        }
        // 将持续拉力折算成 0.4 秒的等效接头载荷。只共用 G6 断边与分组，不再给新组额外撞击冲量。
        // 超出本步预算的牵引由下步重算，松绳后不会留下待结算的拉力。
        const auto& Part = *End.Part;
        const double Speed = GH::Debug::Read(GetWorld(), Part.Contacts ? EGHParam::FoundationImpactSpeed : EGHParam::ImpactSpeed);
        if (Speed <= 0 || !FMath::IsFinite(Speed) || Force * .4 < Part.MassKg() * Speed) return;
        if (Batch.Num() >= Budget || Batch.ContainsByPredicate([&](const auto& Hit) { return Hit.Id == Part.Id; })) return;
        Batch.Add(FImpact{Part.Body->PieceIndex, Part.Id, Part.Body, FVector::ZeroVector});
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven winch overload id=%d force=%.1f load=%.1f threshold=%.1f"),
            Part.Id, Force, Force * .4, Part.MassKg() * Speed);
    };
    Pull(A, Axis);
    Pull(B, -Axis);
    return true;
}
