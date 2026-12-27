#include "Journey/GHOnlineSession.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    UGHJourney* FindOnlineSession(const AGHPlanetCharacter* Player, const UWorld* World)
    {
        if (!World || World->GetNetMode() != NM_DedicatedServer || !IsValid(Player) ||
            Player->IsActorBeingDestroyed() || Player->GetWorld() != World) return nullptr;
        const auto* Owner = Cast<APlayerController>(Player->GetController());
        if (!IsValid(Owner) || Owner->IsActorBeingDestroyed() || !Owner->HasAuthority() ||
            Owner->GetWorld() != World || Owner->GetPawn() != Player) return nullptr;

        // 断线和切换控制器期间，旧 Pawn 和组件可能尚未销毁。
        const auto* Connection = Owner->GetNetConnection();
        const auto* Identity = Player->GetPlayerState();
        if (!IsValid(Connection) || Connection->GetConnectionState() != USOCK_Open ||
            Connection->PlayerController.Get() != Owner || !IsValid(Identity) || Identity->IsInactive() ||
            Owner->GetPlayerState<APlayerState>() != Identity) return nullptr;

        auto* Session = Owner->FindComponentByClass<UGHJourney>();
        return IsValid(Session) && Session->IsRegistered() && Session->GetOwner() == Owner &&
            Session->GetWorld() == World ? Session : nullptr;
    }

    bool IsOnlineSession(const UGHJourney* Session, const UWorld* World)
    {
        const auto* Owner = IsValid(Session) ? Cast<APlayerController>(Session->GetOwner()) : nullptr;
        return IsValid(Owner) && FindOnlineSession(Owner->GetPawn<AGHPlanetCharacter>(), World) == Session;
    }
}
