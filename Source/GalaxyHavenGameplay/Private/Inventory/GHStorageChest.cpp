#include "Inventory/GHStorageChest.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"

AGHStorageChest::AGHStorageChest()
{
    bReplicates = true;
    Presence = CreateDefaultSubobject<UGHRegionPresence>(TEXT("Presence"));
    auto* Body = CreateDefaultSubobject<UBoxComponent>(TEXT("Chest"));
    Body->InitBoxExtent(FVector(30,50,31));
    Body->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetRootComponent(Body);
}

void AGHStorageChest::BeginPlay()
{
    Super::BeginPlay();
    Presence->Watch(GetRootComponent()->Bounds.GetBox(),
        UGHRegionPresence::FChanged::CreateUObject(this, &ThisClass::OnRegionChanged));
}

void AGHStorageChest::OnRegionChanged(EGHRegionState State)
{
    auto* Body = CastChecked<UBoxComponent>(GetRootComponent());
    Body->SetCollisionEnabled(State == EGHRegionState::Deactivated ?
        ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics);
    Display.ExecuteIfBound(*this);
}

AGHStorageChest* AGHStorageChest::Build(AGHPlanetCharacter& Builder)
{
    if (!Builder.HasAuthority() || !Builder.Actions().Allows(EGHMotion::Interact)) return nullptr;
    auto* World = Builder.GetWorld();
    const FVector Up = Builder.GetActorUpVector();
    const FVector Origin = Builder.GetActorLocation();
    // 八个候选共用一次检查，覆盖探地射线和斜坡上旋转后的箱体。
    constexpr double Reach = 260., Lift = 30.;
    const FVector Half(31,51,32);
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr;
        !Scene || !Scene->IsReady() || !Scene->EnsureArea(FBox::BuildAABB(Origin, FVector(Reach)), Lift + Half.Size())) return nullptr;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(ChestPlacement),true,&Builder);
    // 从正前方开始检查附近空位，沿球面重力方向落地，不能隔墙放置。
    for (double Turn : {0.,45.,-45.,90.,-90.,135.,-135.,180.})
    {
        const FVector Forward = Builder.GetActorForwardVector().RotateAngleAxis(Turn,Up);
        const FVector Start = Origin + Forward * 170 + Up * 80;
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit,Start,Start - Up * 320,ECC_Visibility,Query) ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Hit.ImpactNormal.Dot(Up) < .72 ||
            FVector::DistSquared(Hit.ImpactPoint,Origin) > Reach*Reach) continue;
        const auto Pose = FRotationMatrix::MakeFromZX(Hit.ImpactNormal,Forward).ToQuat();
        const FVector Center = Hit.ImpactPoint + Hit.ImpactNormal * Lift;
        FCollisionObjectQueryParams Obstructions(ECC_WorldDynamic);
        Obstructions.AddObjectTypesToQuery(ECC_PhysicsBody);
        Obstructions.AddObjectTypesToQuery(ECC_Pawn);
        if (World->LineTraceTestByChannel(Origin,Center,ECC_Visibility,Query) ||
            World->OverlapAnyTestByObjectType(Center,Pose,Obstructions,FCollisionShape::MakeBox(Half))) continue;
        FActorSpawnParameters Params;
        Params.Owner = Builder.GetController();
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        return World->SpawnActor<AGHStorageChest>(Center,Pose.Rotator(),Params);
    }
    return nullptr;
}

bool AGHStorageChest::InReach(const AGHPlanetCharacter& Character) const
{
    if (Character.GetWorld() != GetWorld() || !GetOwner() || GetOwner() != Character.GetController()) return false;
    const FVector Start = Character.GetActorLocation();
    if (FVector::DistSquared(Start,GetActorLocation()) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::ChestReach))) return false;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr;
        !Scene || !Scene->IsReady() || !Scene->EnsureMovement(Start, GetActorLocation(), 1.)) return false;
    if (!GetRootComponent()->IsCollisionEnabled()) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ChestAccess),false,&Character);
    Query.AddIgnoredActor(this);
    return !GetWorld()->LineTraceTestByChannel(Start,GetActorLocation(),ECC_Visibility,Query);
}
