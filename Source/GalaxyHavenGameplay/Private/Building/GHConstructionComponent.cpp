#include "Building/GHConstructionComponent.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"

UGHConstructionComponent::FBuildDecision UGHConstructionComponent::BuildAuthority;

UGHConstructionComponent::UGHConstructionComponent()
{
    SetIsReplicatedByDefault(true);
}

AGHPlanetCharacter& UGHConstructionComponent::Character() const
{
    return *CastChecked<AGHPlanetCharacter>(GetOwner());
}

void UGHConstructionComponent::ResetSession()
{
    BuildCenter.Reset();
    BuildSession = 0;
    LastOperation = 0;
    BuildReceipts.Reset();
    LastBuildReply = {};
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
    ServerSetBuildMode(Pawn.ControlId(), bActive, ++BuildSession);
}

void UGHConstructionComponent::ServerSetBuildMode_Implementation(uint32 Control, bool bActive, uint32 Session)
{
    if (!Character().MatchesControl(Control)) return;
    if (!bActive || !GH::Planet::CanBuild(*GetWorld()) || !GH::Home::Allowed(*GetOwner(), EGHHomeRight::Build))
    {
        BuildCenter.Reset();
        return;
    }
    // 客户端只请求进入，专服从自身角色取位置。重复进入不移动球心。
    if (!BuildCenter) BuildCenter = GetOwner()->GetActorLocation();
    ClientBuildCenter(Control, Session, *BuildCenter);
}

void UGHConstructionComponent::ClientBuildCenter_Implementation(uint32 Control, uint32 Session, FVector Center)
{
    // 进入时立即使用本地预测。快速退出再进入时，忽略上一轮的回包。
    if (BuildCenter && Session == BuildSession && Character().MatchesControl(Control)) BuildCenter = Center;
}

GH::Interaction::FSiteArea UGHConstructionComponent::GetBuildArea() const
{
    return {BuildCenter ? *BuildCenter : GetOwner()->GetActorLocation(), GH::Debug::Read(GetWorld(), EGHParam::Reach)};
}
