#include "Planet/GHPlanetCharacter.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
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
            Part = WinchPart(State.GetHomePieces(), Point.Id);
            // 建筑增量和角色复制可能乱序到达。旧编号仍存在时，原格也必须还在该片上。
            if (!Part || !HasWinchMaterial(*Part, Point)) return false;
            if (!Point.GroupId)
            {
                if (!Part->Fixed() || !Part->Body.IsValid()) return false;
                Position = Part->Pose().TransformPosition(Point.Local);
                return true;
            }
            const auto* Scene = State.GetHomeScene();
            auto* Group = Scene ? Scene->FindDebris(Point.GroupId) : nullptr;
            if (!Group || !Group->IsActiveGroup()) return false;
            for (const auto& Member : Group->GetMembers())
            {
                if (Member.Id != Point.Id) continue;
                Body = Cast<UPrimitiveComponent>(Group->GetRootComponent());
                Position = Group->GetActorTransform().TransformPosition(Member.Relative.TransformPosition(Point.Local));
                return Body && Body->IsSimulatingPhysics();
            }
            return false;
        }

        FVector Velocity() const
        {
            return Body ? Body->GetPhysicsLinearVelocityAtPoint(Position) : FVector::ZeroVector;
        }
    };
}

void AGHPlanetCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHPlanetCharacter, Winch);
    DOREPLIFETIME(AGHPlanetCharacter, Traversal);
    DOREPLIFETIME(AGHPlanetCharacter, SprintOverride);
}

int32 AGHPlanetCharacter::GetWinchPoints(FVector& A, FVector& B) const
{
    if (!Winch.A.Id) return 0;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    FCableEnd First, Second;
    if (!State || !State->IsBuildingReady() || !First.Resolve(*State, Winch.A)) return 0;
    A = First.Position;
    if (!Second.Resolve(*State, Winch.B)) return 1;
    B = Second.Position;
    return 2;
}

EPlacement AGHPlanetCharacter::PreviewWinch(FVector Eye, FVector Aim, FGHBuildRequest& Request,
    FGHWinchPoint* Point) const
{
    using GH::Planet::EBrushResult;
    Request = {};
    if (Winch.B.Id) return EPlacement::Occupied;
    const auto* World = GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!State || !State->IsBuildingReady() || !State->HomeTerrain || State->GetTerrainRevision() < 0)
        return EPlacement::Stale;
    FHitResult Hit;
    const auto Ray = TraceSite(Eye, Aim, Hit);
    if (Ray == EBrushResult::TooFar) return EPlacement::TooFar;
    if (Ray == EBrushResult::Blocked) return EPlacement::Blocked;
    if (Ray != EBrushResult::Ready) return EPlacement::Miss;
    FGHWinchPoint Anchor;
    const auto Capture = [&](const FPiece& Part, const FTransform& Pose)
    {
        return MakeWinchPoint(Part, Pose.InverseTransformPosition(Hit.ImpactPoint),
            Pose.InverseTransformVectorNoScale(Hit.ImpactNormal), Anchor);
    };
    const auto& Parts = State->GetHomePieces();
    const FPiece* Target = nullptr;
    if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
    {
        if (!Parts.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
        Target = &Parts[Box->PieceIndex];
        if (!Target->Fixed() || !Target->Owns(Box) || !Capture(*Target, Target->Pose())) return EPlacement::Stale;
    }
    else if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
    {
        if (!Group->IsActiveGroup() || State->GetHomeScene()->FindDebris(Group->GetGroupId()) != Group)
            return EPlacement::Stale;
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
        if (!First.Resolve(*State, Winch.A)) return EPlacement::Stale;
        if (FVector::DistSquared(First.Position, Hit.ImpactPoint) > FMath::Square(1800.)) return EPlacement::TooFar;
    }
    Request.Action = EGHBuildAction::Winch;
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.Hit = Hit.ImpactPoint;
    Request.TargetId = Target->Id;
    Request.GroupId = Target->GroupId;
    Request.Kind = uint8(Target->Kind);
    Request.Slot = Target->Slot;
    Request.Revision = State->GetBuildRevision();
    Request.TerrainRevision = State->GetTerrainRevision();
    Request.WinchSerial = Winch.Serial;
    if (Point) *Point = Anchor;
    return EPlacement::Ready;
}

int32 AGHPlanetCharacter::SubmitWinchControl(EGHBuildAction Action)
{
    if (Action != EGHBuildAction::Reel && Action != EGHBuildAction::Release) return 0;
    FGHBuildRequest Request;
    Request.Action = Action;
    Request.Aim = FVector::ForwardVector;
    Request.WinchSerial = Winch.Serial;
    return SubmitBuild(Request);
}

EPlacement AGHPlanetCharacter::DecideWinch(const FGHBuildRequest& Request, int32& PieceId)
{
    if (Request.WinchSerial != Winch.Serial) return EPlacement::Stale;
    if (Request.Action == EGHBuildAction::Release)
    {
        if (!Winch.A.Id) return EPlacement::Invalid;
        ReleaseWinch(TEXT("manual"));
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
        const auto Status = PreviewWinch(Request.Eye, Request.Aim, Actual, &Point);
        if (Status != EPlacement::Ready) return Status;
        if (Actual.TargetId != Request.TargetId || Actual.GroupId != Request.GroupId ||
            Actual.Kind != Request.Kind || Actual.Slot != Request.Slot ||
            !Actual.Hit.Equals(Request.Hit, Actual.GroupId ? 15. : 1.)) return EPlacement::Stale;
        if (!Winch.A.Id) Winch.A = Point;
        else
        {
            auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
            FCableEnd First;
            if (!First.Resolve(*State, Winch.A)) return EPlacement::Stale;
            Winch.B = Point;
            CableLength = FVector::Dist(First.Position, Actual.Hit);
            State->GetHomeScene()->SetActorTickEnabled(true);
        }
        PieceId = Point.Id;
    }
    PublishWinch();
    return EPlacement::Ready;
}

void AGHPlanetCharacter::PublishWinch()
{
    ++Winch.Serial;
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven winch player=%s serial=%d a=%d/%d b=%d/%d reel=%d"),
        *GetName(), Winch.Serial, Winch.A.Id, Winch.A.GroupId, Winch.B.Id, Winch.B.GroupId, Winch.bReeling);
}

void AGHPlanetCharacter::ReleaseWinch(const TCHAR* Reason)
{
    if (!HasAuthority() || !Winch.A.Id) return;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven winch release player=%s reason=%s"), *GetName(), Reason);
    Winch.A = {};
    Winch.B = {};
    Winch.bReeling = false;
    CableLength = 0;
    PublishWinch();
}

void AGHPlanetCharacter::UnPossessed()
{
    SetDebugSprint(0.f);
    CancelActions();
    ReleaseWinch(TEXT("unpossessed"));
    Super::UnPossessed();
}

void AGHPlanetCharacter::EndPlay(const EEndPlayReason::Type Reason)
{
    ReleaseWinch(TEXT("endplay"));
    Super::EndPlay(Reason);
}

void AGHPlanetCharacter::RefreshWinch(const TArray<FPiece>& Parts, TConstArrayView<int32> Changed)
{
    if (!Winch.A.Id) return;
    auto A = Winch.A;
    auto B = Winch.B;
    if (!RemapWinchPoint(Parts, A, Changed) ||
        (B.Id && (!RemapWinchPoint(Parts, B, Changed) || SameBody(A, B))))
    {
        ReleaseWinch(TEXT("lost anchor"));
        return;
    }
    if (A.Id == Winch.A.Id && B.Id == Winch.B.Id && A.GroupId == Winch.A.GroupId && B.GroupId == Winch.B.GroupId)
        return;
    if (Winch.Serial >= MAX_int32 - 1) return ReleaseWinch(TEXT("serial limit"));
    Winch.A = A;
    Winch.B = B;
    PublishWinch();
}

bool AGHPlanetCharacter::StepWinch(const AGHGalaxyGameState& State, double Seconds, int32 Budget, TArray<FImpact>& Batch)
{
    if (!Winch.B.Id) return false;
    FCableEnd A, B;
    if (!IsPlayerControlled() || !A.Resolve(State, Winch.A) || !B.Resolve(State, Winch.B))
    {
        ReleaseWinch(TEXT("invalid body"));
        return false;
    }

    // 单向距离约束。暂停锁住放绳长度，绳松弛时不推开物体。阻尼使用挂点处速度，含角速度。
    if (Winch.bReeling && State.WinchSpeed > 0 && FMath::IsFinite(State.WinchSpeed))
        CableLength -= FMath::Min(FMath::Max(0., CableLength - 30.), State.WinchSpeed * Seconds);
    const FVector Offset = B.Position - A.Position;
    const double Length = Offset.Size();
    if (Length <= CableLength || !FMath::IsFinite(Length)) return true;
    const FVector Axis = Offset / Length;
    const double InvMass = (A.Body ? 1. / A.Body->GetMass() : 0.) + (B.Body ? 1. / B.Body->GetMass() : 0.);
    const double Rate = FVector::DotProduct(B.Velocity() - A.Velocity(), Axis);
    const double Force = WinchTension(Length - CableLength, Rate, InvMass, State.WinchMaxForce);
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
        const double Speed = IsRoot(Part.Kind) ? State.FoundationImpactSpeed : State.ImpactSpeed;
        if (Speed <= 0 || !FMath::IsFinite(Speed) || Force * .4 < Part.MassKg() * Speed) return;
#if WITH_DEV_AUTOMATION_TESTS
        // 两端刚拉紧时确定性地放入同一物理步的撞击。仍由正式分支去重并结算。
        if (GetNetMode() == NM_DedicatedServer && !IsRoot(Part.Kind) && Batch.IsEmpty() &&
            FParse::Param(FCommandLine::Get(), TEXT("GHBlueprintImpact")))
        {
            FImpactQueue Queue;
            const auto Impulse = Direction * (Part.MassKg() * (Speed + 1.));
            if (Queue.Enqueue(Part, Part.Body->PieceIndex, Impulse, Speed))
            {
                Queue.Take(Budget, Batch);
                UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintImpact concurrent=%d impulse=%.1f"), Part.Id, Impulse.Size());
            }
        }
#endif
        if (Batch.Num() >= Budget || Batch.ContainsByPredicate([&](const auto& Hit) { return Hit.Id == Part.Id; })) return;
        Batch.Add(FImpact{Part.Body->PieceIndex, Part.Id, Part.Body, FVector::ZeroVector});
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven winch overload id=%d force=%.1f load=%.1f threshold=%.1f"),
            Part.Id, Force, Force * .4, Part.MassKg() * Speed);
    };
    Pull(A, Axis);
    Pull(B, -Axis);
    return true;
}
