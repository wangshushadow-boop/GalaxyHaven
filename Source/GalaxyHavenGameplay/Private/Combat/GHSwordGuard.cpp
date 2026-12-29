#include "Combat/GHSwordGuard.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"

UGHSwordGuard::UGHSwordGuard()
{
    SetIsReplicatedByDefault(true);
}

void UGHSwordGuard::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHSwordGuard, GuardReceipt, COND_OwnerOnly);
}

int32 UGHSwordGuard::BeginSwordGuard(AGHPlanetCharacter& Fighter)
{
    if (GetNetMode() != NM_Client || Fighter.GetController() != GetOwner()) return 0;
    GuardSequence = FMath::Max(GuardSequence, GuardReceipt.Press);
    if (GuardSequence == MAX_int32) return 0;
    ServerSwordGuard(&Fighter, true, ++GuardSequence, Fighter.Actions().Life(), Fighter.Hands().HeldEntry());
    return GuardSequence;
}

void UGHSwordGuard::EndSwordGuard(AGHPlanetCharacter& Fighter, int32 Press, int32 Life, uint8 Entry)
{
    if (Press > 0 && Press == GuardSequence)
        ServerSwordGuard(&Fighter, false, Press, Life, Entry);
}

void UGHSwordGuard::ServerSwordGuard_Implementation(AGHPlanetCharacter* Fighter, bool bRaised, int32 Press,
    int32 ExpectedLife, uint8 Entry)
{
    const auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (GetNetMode() != NM_DedicatedServer || !Session || !Session->IsBound() || Press <= 0) return;
    const bool bCurrent = IsValid(Fighter) && CastChecked<APlayerController>(GetOwner())->GetPawn() == Fighter &&
        Fighter->Hands().HeldEntry() == Entry;
    if (!bRaised)
    {
        if (bCurrent && GuardReceipt.Press == Press && GuardReceipt.Serial)
            Fighter->Actions().SetSwordGuard(false, ExpectedLife);
        return;
    }
    if (Press <= GuardReceipt.Press) return;
    GuardReceipt.Press = Press;
    GuardReceipt.Serial = 0;
    if (bCurrent)
    {
        auto& Moves = Fighter->Actions();
        const int32 Before = Moves.AuthorityFrame().Serial;
        Moves.SetSwordGuard(true, ExpectedLife);
        // 排队与立即举剑都会发布新帧。拒绝不改变动作，也要让本人结束等待。
        if (Moves.AuthorityFrame().Serial > Before) GuardReceipt.Serial = Moves.AuthorityFrame().Serial;
    }
    GetOwner()->ForceNetUpdate();
}
