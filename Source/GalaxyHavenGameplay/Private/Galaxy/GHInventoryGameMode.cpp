#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Galaxy/GHPlanetLanding.h"
#include "Galaxy/GHShipComponent.h"
#include "Home/GHHome.h"
#include "Economy/GHCommerce.h"
#include "Coop/GHCoopComponent.h"
#include "Journey/GHJourney.h"
#include "Combat/GHSwordGuard.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildingSync.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Kismet/GameplayStatics.h"
#include "Planet/GHHomeScene.h"
#include "TimerManager.h"

AGHInventoryGameMode::AGHInventoryGameMode()
{
    DefaultPawnClass = nullptr;
    PlayerControllerClass = AGHInventoryPlayerController::StaticClass();
    GameStateClass = AGHGalaxyGameState::StaticClass();
}

FString AGHInventoryGameMode::InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId,
    const FString& Options, const FString& Portal)
{
    auto Error = Super::InitNewPlayer(NewPlayerController, UniqueId, Options, Portal);
    if (Error.IsEmpty() && UGameplayStatics::HasOption(Options, TEXT("GHFlight")))
    {
        auto& Id = CastChecked<AGHInventoryPlayerController>(NewPlayerController)->Handoff.FlightId;
        if (!FGuid::ParseExact(UGameplayStatics::ParseOption(Options, TEXT("GHFlight")), EGuidFormats::Digits, Id) ||
            !Id.IsValid()) return TEXT("航班编号无效，请重新登录。");
    }
    return Error;
}

void AGHInventoryGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
    if (GetNetMode() != NM_DedicatedServer) return;
    // 登录完成前不发物资、不打开场景。登录超时也走同一个断开入口。
    auto* Player = CastChecked<AGHInventoryPlayerController>(NewPlayer);
    if (Player->AuthenticatedSlot() == INDEX_NONE && !Player->Session->IsBound())
        GetWorldTimerManager().SetTimer(Player->LoginTimer, Player, &AGHInventoryPlayerController::Disconnect, 30.f, false);
}

bool AGHInventoryGameMode::PlayerCanRestart_Implementation(APlayerController*)
{
    // 等待同步期间也会收到引擎的重生请求。专服只在现场确认后通过 Land 分配角色。
    return false;
}

void AGHInventoryGameMode::Logout(AController* Exiting)
{
    if (auto* Player = Cast<AGHInventoryPlayerController>(Exiting)) Player->Handoff.Leave();
    Super::Logout(Exiting);
    if (GetNetMode() != NM_DedicatedServer) return;
    // Logout 内离开的控制器可能仍在世界列表里。下一帧再看现场，期间新连接也会阻止卸载。
    if (auto* State = GetGameState<AGHGalaxyGameState>())
    {
        const TWeakObjectPtr<AGHHomeScene> Closing = State->Planet().Scene();
        GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(State, [State, Closing]
        {
            if (Closing.IsValid() && Closing.Get() == State->Planet().Scene()) State->Planet().Close();
        }));
    }
}

AGHInventoryPlayerController::AGHInventoryPlayerController()
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    CreateDefaultSubobject<UGHDebugComponent>(TEXT("DebugTools"));
#endif
    CreateDefaultSubobject<UGHCommerceComponent>(TEXT("Commerce"));
    CreateDefaultSubobject<UGHCoopComponent>(TEXT("Coop"));
    CreateDefaultSubobject<UGHHomeComponent>(TEXT("Home"));
    CreateDefaultSubobject<UGHShipComponent>(TEXT("Ship"));
    CreateDefaultSubobject<UGHPlanetTravel>(TEXT("PlanetTravel"));
    CreateDefaultSubobject<UGHBuildingSync>(TEXT("BuildingSync"));
    Landing = CreateDefaultSubobject<UGHPlanetLanding>(TEXT("PlanetLanding"));
    CreateDefaultSubobject<UGHBlueprintComponent>(TEXT("Blueprints"));
    Inventory = CreateDefaultSubobject<UGHInventoryComponent>(TEXT("Inventory"));
    Session = CreateDefaultSubobject<UGHPlayerSession>(TEXT("PlayerSession"));
    CreateDefaultSubobject<UGHJourney>(TEXT("Journey"));
    CreateDefaultSubobject<UGHSwordGuard>(TEXT("SwordGuard"));
}

// 与各组件的可靠回执共用控制器通道。只清理本地等待和展示，不重做已发出的业务。
void AGHInventoryPlayerController::ClientSessionRebound_Implementation()
{
    if (auto* Journey = FindComponentByClass<UGHJourney>()) Journey->ResetClientRequests();
    if (IsValid(Inventory)) Inventory->ResetClientRequests();
    if (auto* Market = FindComponentByClass<UGHCommerceComponent>()) Market->ResetClientRequests();
    if (auto* Coop = FindComponentByClass<UGHCoopComponent>()) Coop->ResetClientRequests();
}
