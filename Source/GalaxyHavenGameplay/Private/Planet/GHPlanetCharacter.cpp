#include "Planet/GHPlanetCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

AGHPlanetCharacter::AGHPlanetCharacter()
{
    PrimaryActorTick.bCanEverTick = true;
    bUseControllerRotationYaw = false;
    GetCapsuleComponent()->InitCapsuleSize(35.f, 90.f);
    auto* Movement = GetCharacterMovement();
    Movement->bOrientRotationToMovement = true;
    Movement->RotationRate = FRotator(0, 620, 0);
    SetSprinting(false);
    Movement->JumpZVelocity = 460.f;
    Movement->AirControl = .35f;
    Movement->SetWalkableFloorAngle(52.f);
}

void AGHPlanetCharacter::SetSprinting(bool bSprint)
{
    GetCharacterMovement()->MaxWalkSpeed = bSprint ? 700.f : 500.f;
}

AGHPlanetCharacter* AGHPlanetCharacter::Land(APlayerController& Player, FVector Origin, double RadiusCm)
{
    auto* World = Player.GetWorld();
    if (!World || World->GetNetMode() != NM_Standalone || !Player.IsLocalController() ||
        RadiusCm <= 0) return nullptr;

    const auto* Capsule = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent();
    const double Height = Capsule->GetScaledCapsuleHalfHeight();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeLanding), true);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;

    // 优先选择向阳面的平原。碰撞尚未就绪时不生成角色。
    constexpr int32 Samples = 96;
    for (int32 I = 0; I < 2 * Samples; ++I)
    {
        const int32 Index = I % Samples;
        const FVector Up = FRotator(52 - (Index % 8) * 7, (Index / 8) * 11 - 45, 0).Vector();
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit, Origin + Up * (RadiusCm + 2000), Origin, ECC_Visibility, Query) ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) continue;
        const double Relief = FVector::Dist(Hit.ImpactPoint, Origin) - RadiusCm;
        if (Up.Dot(Hit.ImpactNormal) < .95 || Relief < -850) continue;
        if (I < Samples && (Relief < 0 || Relief > 350)) continue;

        const FRotator Facing = FRotationMatrix::MakeFromZX(Up, FVector::UpVector).Rotator();
        const FVector Start = Hit.ImpactPoint + Up * (Height + 12);
        auto* Walker = World->SpawnActor<AGHPlanetCharacter>(Start, Facing, Params);
        if (!Walker) continue;
        Walker->Center = Origin;
        Walker->GetCharacterMovement()->SetGravityDirection(-Up);
        Player.Possess(Walker);
        if (Player.GetPawn() == Walker)
        {
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing: up=%s relief=%.1fcm"), *Up.ToString(), Relief);
            return Walker;
        }
        Walker->Destroy();
        return nullptr;
    }
    return nullptr;
}

void AGHPlanetCharacter::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    // 移动组件先于角色更新，按本步结束的位置准备下一步的重力与跳跃方向。
    const FVector Down = (Center - GetActorLocation()).GetSafeNormal();
    if (!Down.IsNearlyZero()) GetCharacterMovement()->SetGravityDirection(Down);
}

GH::Planet::EBrushResult AGHPlanetCharacter::TraceSite(FVector Eye, FVector Aim, FHitResult& Hit) const
{
    using namespace GH::Planet;
    const UWorld* World = GetWorld();
    if (!World || World->GetNetMode() != NM_Standalone || !HasAuthority() || !IsPlayerControlled() ||
        Eye.ContainsNaN() || Aim.ContainsNaN() || !Aim.Normalize() ||
        FVector::DistSquared(Eye, GetActorLocation()) > FMath::Square(900.0)) return EBrushResult::Miss;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeBrush), true, this);
    if (!World->LineTraceSingleByChannel(Hit, Eye, Eye + Aim * 3000, ECC_Visibility, Query)) return EBrushResult::Miss;
    const FVector Target = Hit.ImpactPoint;
    const FVector Body = GetActorLocation();
    if (FVector::DistSquared(Target, Body) > FMath::Square(1200.0)) return EBrushResult::TooFar;
    // 第三人称相机可以绕过矮墙，角色仍只能修改自己看得到的表面。
    const FVector From = Body + GetActorUpVector() * 50;
    if (World->LineTraceTestByChannel(From, Target + (From - Target).GetSafeNormal() * 5, ECC_Visibility, Query))
        return EBrushResult::Blocked;
    return EBrushResult::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::Build(FVector Eye, FVector Aim, GH::Building::EPart Part, int32 Turns,
    GH::Building::FPiece& Plan, bool bCommit)
{
    using namespace GH::Building;
    using GH::Planet::EBrushResult;
    FHitResult Hit;
    const auto Ray = TraceSite(Eye, Aim, Hit);
    if (Ray == EBrushResult::TooFar) return EPlacement::TooFar;
    if (Ray == EBrushResult::Blocked) return EPlacement::Blocked;
    if (Ray != EBrushResult::Ready) return EPlacement::Miss;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomeTerrain) return EPlacement::Miss;
    // 提交时从射线重新求解，客户端不提交构件坐标。
    const auto Result = GH::Building::Plan(*GetWorld(), Center, State->HomePieces, Hit, Part, Turns, Plan);
    if (Result != EPlacement::Ready) return Result;
    if (FVector::DistSquared(Plan.Pose().GetLocation(), GetActorLocation()) > FMath::Square(1200.0))
        return EPlacement::TooFar;
    if (bCommit)
    {
        // 复用已清理的槽位，保留其余构件的碰撞索引。
        const int32 Free = State->HomePieces.IndexOfByPredicate([](const FPiece& P)
        {
            return P.bRemoved && !P.Body.IsValid();
        });
        if (Free == INDEX_NONE) State->HomePieces.Add(Plan);
        else State->HomePieces[Free] = Plan;
    }
    return Result;
}

GH::Building::EPlacement AGHPlanetCharacter::Dismantle(FVector Eye, FVector Aim, GH::Building::FPiece& Plan, bool bCommit)
{
    using namespace GH::Building;
    using GH::Planet::EBrushResult;
    FHitResult Hit;
    const auto Ray = TraceSite(Eye, Aim, Hit);
    if (Ray == EBrushResult::TooFar) return EPlacement::TooFar;
    if (Ray == EBrushResult::Blocked) return EPlacement::Blocked;
    if (Ray != EBrushResult::Ready) return EPlacement::Miss;
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Box || !State || !State->HomeTerrain || !State->HomePieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Miss;
    auto& Target = State->HomePieces[Box->PieceIndex];
    if (Target.bRemoved || Target.Body.Get() != Box) return EPlacement::Miss;
    Plan = Target;
    if (bCommit)
    {
        Target.bRemoved = true;
        if (!Target.Motion) State->ResolveSupports(Target.Floor);
    }
    return EPlacement::Ready;
}

GH::Planet::EBrushResult AGHPlanetCharacter::TraceBrush(GH::Planet::ETool Tool, FVector Eye, FVector Aim, FHitResult& Hit) const
{
    using namespace GH::Planet;
    const auto Result = TraceSite(Eye, Aim, Hit);
    if (Result != EBrushResult::Ready) return Result;
    if (!Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EBrushResult::Miss;

    // 填土时为胶囊和插值误差留出空间，防止角色被埋进新网格。
    if (Tool == ETool::Fill)
    {
        const FVector Body = GetActorLocation(), Target = Hit.ImpactPoint;
        const double R = GetCapsuleComponent()->GetScaledCapsuleRadius();
        const FVector Half = GetActorUpVector() * (GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - R);
        if (FMath::PointDistToSegment(Target, Body - Half, Body + Half) < FHomeTerrain::BrushRadius * 100 + R + 40)
            return EBrushResult::Overlap;
        // 填土不能覆盖已落地的岩块或建筑。
        FCollisionObjectQueryParams Objects(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, Objects,
            FCollisionShape::MakeSphere(FHomeTerrain::BrushRadius * 100))) return EBrushResult::Overlap;
    }
    return EBrushResult::Ready;
}

TArray<FIntVector> AGHPlanetCharacter::EditTerrain(GH::Planet::ETool Tool, FVector Eye, FVector Aim)
{
    FHitResult Hit;
    if (TraceBrush(Tool, Eye, Aim, Hit) != GH::Planet::EBrushResult::Ready) return {};
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomeTerrain) return {};
    return State->HomeTerrain->Apply(Tool, (Hit.ImpactPoint - Center) / 100.0, Aim);
}
