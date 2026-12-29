#include "Players/GHOnlineSession.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Players/GHPlayerSession.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Players
{
    int32 IdentifyPlayer(const APlayerController& Player, const FString& Ticket)
    {
        // 当前只接入本机启动器预分配的槽。未接入可信账号服务时，公开服拒绝登录。
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
        auto* Connection = Player.GetNetConnection();
        FString BindAddress;
        if (Ticket.Len() != 64 || Player.GetNetMode() != NM_DedicatedServer ||
            !GH::Players::IsLoopback(Connection) || Connection->GetConnectionState() != USOCK_Open ||
            Connection->PlayerController.Get() != &Player ||
            !FParse::Value(FCommandLine::Get(),TEXT("MULTIHOME="),BindAddress) ||
            BindAddress != TEXT("127.0.0.1")) return INDEX_NONE;

        TArray<FString> Tickets;
        FPlatformMisc::GetEnvironmentVariable(TEXT("GH_PLAYER_TICKETS")).ParseIntoArray(Tickets,TEXT(","),false);
        return Tickets.IndexOfByPredicate([&](const FString& Allowed)
        {
            return Allowed.Equals(Ticket,ESearchCase::CaseSensitive);
        });
#else
        return INDEX_NONE;
#endif
    }

    UGHPlayerSession* FindOnlineSession(const AGHPlanetCharacter* Player, const UWorld* World)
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

        auto* Session = Owner->FindComponentByClass<UGHPlayerSession>();
        return IsValid(Session) && Session->IsBound() && Session->IsRegistered() && Session->GetOwner() == Owner &&
            Session->GetWorld() == World ? Session : nullptr;
    }

    bool IsOnlineSession(const UGHPlayerSession* Session, const UWorld* World)
    {
        const auto* Owner = IsValid(Session) ? Cast<APlayerController>(Session->GetOwner()) : nullptr;
        return IsValid(Owner) && FindOnlineSession(Owner->GetPawn<AGHPlanetCharacter>(), World) == Session;
    }
}
