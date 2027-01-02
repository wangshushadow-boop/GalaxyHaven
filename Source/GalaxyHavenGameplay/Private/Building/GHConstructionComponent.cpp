#include "Building/GHConstructionComponent.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"

UGHConstructionComponent::FBuildDecision UGHConstructionComponent::BuildAuthority;
UGHConstructionComponent::FBuildMessage UGHConstructionComponent::BuildMessage;

EGHHomeRight GH::Building::BuildRight(EGHBuildAction Action)
{
    return Action == EGHBuildAction::Place || Action == EGHBuildAction::Blueprint ?
        EGHHomeRight::Build : EGHHomeRight::Dismantle;
}

GH::Building::EPlacement GH::Building::CheckBuildAccess(const AActor& Actor, EGHBuildAction Action)
{
    const auto* World = Actor.GetWorld();
    if (!World) return EPlacement::Stale;
    if (!Planet::CanBuild(*World)) return EPlacement::PlanetRestricted;
    const auto Right = BuildRight(Action);
    if (Home::Allowed(Actor, Right)) return EPlacement::Ready;
    return Right == EGHHomeRight::Build ? EPlacement::BuildDenied : EPlacement::DismantleDenied;
}

UGHConstructionComponent::UGHConstructionComponent()
{
    SetIsReplicatedByDefault(true);
}

AGHPlanetCharacter& UGHConstructionComponent::Character() const
{
    return *CastChecked<AGHPlanetCharacter>(GetOwner());
}

void UGHConstructionComponent::ResetSession(bool bSameOwner)
{
    if (!bSameOwner) NextBlockShot = 0.;
    BuildCenter.Reset();
    BuildSession = 0;
    History.Reset();
    LastBuildReply = {};
    Character().Hands().SyncCarry();
#if WITH_DEV_AUTOMATION_TESTS
    BuildSent.Reset();
#endif
}

void UGHConstructionComponent::SetBuildMode(bool bActive)
{
    const auto& Pawn = Character();
    if (BuildCenter.IsSet() == bActive || !Pawn.CanSendInput() ||
        (bActive && !GH::Planet::CanBuild(*GetWorld()))) return;
    if (bActive) BuildCenter = GetOwner()->GetActorLocation();
    else BuildCenter.Reset();
    ServerSetBuildMode(FGHActionEpoch(Pawn), bActive, ++BuildSession);
}

void UGHConstructionComponent::ServerSetBuildMode_Implementation(const FGHActionEpoch& Epoch, bool bActive, uint32 Session)
{
    if (GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Character())) return;
    if (!bActive || GH::Building::CheckBuildAccess(*GetOwner(), EGHBuildAction::Place) != GH::Building::EPlacement::Ready)
    {
        BuildCenter.Reset();
        Character().Hands().SyncCarry();
        return;
    }
    // 客户端只请求进入，专服从自身角色取位置。重复进入不移动球心。
    if (!BuildCenter) BuildCenter = GetOwner()->GetActorLocation();
    Character().Hands().SyncCarry();
    ClientBuildCenter(Epoch, Session, *BuildCenter);
}

void UGHConstructionComponent::ClientBuildCenter_Implementation(const FGHActionEpoch& Epoch, uint32 Session, FVector Center)
{
    // 进入时立即使用本地预测。快速退出再进入时，忽略上一轮的回包。
    if (BuildCenter && Session == BuildSession && Epoch.Matches(Character())) BuildCenter = Center;
}

GH::Interaction::FSiteArea UGHConstructionComponent::GetBuildArea() const
{
    return {BuildCenter ? *BuildCenter : GetOwner()->GetActorLocation(), GH::Debug::Read(GetWorld(), EGHParam::Reach)};
}
