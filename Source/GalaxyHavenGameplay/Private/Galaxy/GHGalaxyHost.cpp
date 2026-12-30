#include "Galaxy/GHGalaxyHost.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCatalog.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Debug/GHBusinessValidation.h"
#include "Engine/Engine.h"
#include "Containers/Ticker.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"

void FGHPlanetHold::Exchange(FGHOfflinePlayer& Data)
{
    Swap(Storage, Data.Inventory.Storage);
    Swap(Chest, Data.Inventory.Snapshot.Chest);
    Swap(Camp, Data.Session.Camp);
    Swap(Work, Data.Session.Production);
    Swap(Production, Data.Session.Journal.Production);
    Receipts.SwapReceipts(Data.Session.Rewards);
}

FGHPlayerSlot::ELogin FGHPlayerSlot::Admit(const FString& Planet, const FString& Entry, FGuid FlightId, double Now)
{
    if (Planet.IsEmpty() || !Online.IsExplicitlyNull() || (!Current.IsEmpty() && !Offline)) return ELogin::Refused;
    if (FlightId.IsValid())
    {
        if (!Offline || Flight.Id != FlightId || Flight.Destination != Planet || Now >= Flight.Deadline)
            return ELogin::Refused;
    }
    else if (Planet != Entry && Planet != Current) return ELogin::Refused;

    // 同一许可只接纳一次。普通重登撤销在途航班，即使入口恰好也是返程目的地。
    Flight = {};
    return !FlightId.IsValid() && !Current.IsEmpty() && Planet != Current ? ELogin::Redirect : ELogin::Prepare;
}

FString FGHPlayerSlot::CheckArrival(const UWorld& World, const FString& Planet, const FGHInventorySnapshot& Bag,
    const FGHJournal& Journal) const
{
    if (!Bag.Revision) return TEXT("背包尚未就绪");
    auto Next = Bag;
    if (Current != Planet)
    {
        if (const auto* Local = Holds.Find(Planet)) Next.Chest = Local->Chest;
        else Next.Chest.Init(0, GH::Inventory::MaterialCount());
    }
    return GH::Debug::ValidateLimits(Next, Journal, int32(GH::Debug::Read(&World, EGHParam::WoodLimit)),
        int32(GH::Debug::Read(&World, EGHParam::MaterialLimit)));
}

void FGHPlayerSlot::Arrive(const FString& Planet, FGHOfflinePlayer& Data)
{
    if (Current == Planet) return;
    auto& Journal = Data.Session.Journal;
    if (!Current.IsEmpty())
    {
        Journal.Production.ClearAway();
        Holds.Add(Current).Exchange(Data);
        FGHPlanetHold Local;
        if (Holds.RemoveAndCopyValue(Planet, Local)) Local.Exchange(Data);
        else Data.Inventory.Snapshot.Chest.Init(0, GH::Inventory::MaterialCount());
        // 异地设备与时钟不复制过来，保留其未来交付和失厂所需的版本及格位。
        for (const auto& Pair : Holds)
            for (const auto& Place : Pair.Value.Production.Places) Journal.Production.AddAway(Place);
        Journal.FacilityChanged = Journal.Revision;
    }
    Current = Planet;
}

FGHGalaxyHost* FGHGalaxyHost::For(const UWorld& World)
{
    auto* Galaxy = World.GetSubsystem<UGHGalaxySubsystem>();
    return Galaxy ? Galaxy->Host.Get() : nullptr;
}

int32 FGHGalaxyHost::ListeningPort(const UWorld& World)
{
    // 监听端口被占用时，UE 可能顺延分配。不能用命令行端口把玩家送到另一个进程。
    auto* Driver = World.GetNetDriver();
    FString Number;
    int32 Port = 0;
    return Driver && Driver->LowLevelGetNetworkNumber().Split(TEXT(":"), nullptr, &Number,
        ESearchCase::CaseSensitive, ESearchDir::FromEnd) && LexTryParseString(Port, *Number) &&
        Port > 0 && Port <= 65535 ? Port : 0;
}

UWorld* UGHPlanetGameInstance::Launch(int32 Port)
{
    const FString Map = UGHPlanetCatalog::WorldPackage(Planet);
    if (!FPackageName::DoesPackageExist(Map))
    {
        UE_LOG(LogTemp, Error, TEXT("未生成星球地图 %s，请执行 workspace.py data"), *Map);
        return nullptr;
    }

    // 使用独立的 Game 世界上下文和 GameNetDriver。UE 负责 tick、关卡加载和进程退出清理。
    UWorld* Previous = GWorld;
    ON_SCOPE_EXIT { GWorld = Previous; };
    InitializeStandalone();
    FWorldContext& Context = *GetWorldContext();
    FURL URL(nullptr, *FString::Printf(TEXT("%s?listen?GalaxySeed=%u"), *Map, Host->Seed), TRAVEL_Absolute);
    URL.Port = Port;
    FString Error;
    if (GEngine->Browse(Context, URL, Error) == EBrowseReturnVal::Success)
    {
        UWorld* World = Context.World();
        if (World && FGHGalaxyHost::ListeningPort(*World) && World->GetNetMode() == NM_DedicatedServer &&
            Host->Worlds.FindRef(Planet).Get() == World) return World;
    }
    UE_LOG(LogTemp, Error, TEXT("星球启动失败 id=%s port=%d %s"), *Planet, Port, *Error);
    Host->Worlds.Remove(Planet);
    UWorld* Failed = Context.World();
    Shutdown();
    if (Failed)
    {
        GEngine->ShutdownWorldNetDriver(Failed);
        Failed->DestroyWorld(false);
    }
    GEngine->DestroyWorldContext(Failed);
    return nullptr;
}

UWorld* FGHGalaxyHost::Open(const FString& Planet)
{
    if (FailedHomes.Contains(Planet)) return nullptr;
    if (auto* Existing = Worlds.FindRef(Planet).Get()) return Existing;
    auto* Root = Worlds.FindRef(Entry).Get();
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Site = Catalog->Find(Planet);
    if (!Root || !Site || Planet == Entry || Root->GetNetMode() != NM_DedicatedServer) return nullptr;
    const int32 Offset = int32(Site - Catalog->Planets.GetData()) + 1;
    if (BasePort <= 0 || BasePort > 65535 - Offset) return nullptr;
    auto* Instance = NewObject<UGHPlanetGameInstance>(GEngine);
    Instance->Host = Root->GetSubsystem<UGHGalaxySubsystem>()->Host;
    Instance->Planet = Planet;
    return Instance->Launch(BasePort + Offset);
}

bool FGHGalaxyHost::Vacant(const FString& Planet) const
{
    const auto* World = Worlds.FindRef(Planet).Get();
    if (!World) return true;
    for (const auto& Pair : Players)
        if (const auto* PC = Pair.Value.Online.Get(); PC && PC->GetWorld() == World) return false;
    return true;
}

void FGHGalaxyHost::Retire(const FString& Planet)
{
    // 撤销旧航班，离线访客不能随星位转移给下一户。
    for (auto& Pair : Players)
    {
        auto& Slot = Pair.Value;
        if (Slot.Flight.Destination == Planet) Slot.Flight = {};
        if (Slot.Current == Planet && Slot.Offline) Slot.Arrive(Entry, *Slot.Offline);
        if (!FailedHomes.Contains(Planet)) Slot.Holds.Remove(Planet);
    }
    TWeakObjectPtr<UWorld> Retired;
    Worlds.RemoveAndCopyValue(Planet, Retired);
    if (!Retired.IsValid()) return;
    // 回收由主星 RPC 触发，等引擎退出世界遍历后再释放监听端口和地图。
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Retired, Planet](float)
    {
        auto* World = Retired.Get();
        auto* Instance = World ? Cast<UGHPlanetGameInstance>(World->GetGameInstance()) : nullptr;
        if (!Instance) return false;
        const auto Galaxy = Instance->Host;
        Instance->Shutdown();
        GEngine->ShutdownWorldNetDriver(World);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        GEngine->ForceGarbageCollection(true);
        if (Galaxy) Galaxy->FailedHomes.Remove(Planet);
        return false;
    }));
}
