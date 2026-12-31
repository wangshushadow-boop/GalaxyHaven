#include "Galaxy/GHGalaxyHost.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHHomeScene.h"
#include "Galaxy/GHGalaxyGameState.h"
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

FGHPlayerSlot::FAdmission FGHPlayerSlot::Admit(const FString& Planet, const FString& Entry, FGuid FlightId, double Now)
{
    if (Planet.IsEmpty() || !Online.IsExplicitlyNull() || (!Current.IsEmpty() && !Offline)) return {ELogin::Refused};
    FAdmission Admission{ELogin::Prepare};
    if (FlightId.IsValid())
    {
        if (!Offline || Flight.Id != FlightId || Flight.Destination != Planet || Now >= Flight.Deadline)
            return {ELogin::Refused};
        Admission = {ELogin::Prepare, Flight.Deadline, MoveTemp(Flight.Plan)};
    }
    else if (Planet != Entry && Planet != Current) return {ELogin::Refused};
    else if (!Current.IsEmpty() && Planet != Current) Admission.Result = ELogin::Redirect;

    // 只在验票成功后交出航单和原期限。普通重登撤销旧票。
    Flight = {};
    return Admission;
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

const FGHPlayerSlot* FGHGalaxyHost::ActiveSlot(const AGHInventoryPlayerController& Player,
    const AGHGalaxyGameState* Game) const
{
    const int32 Id = Player.AuthenticatedSlot();
    const auto* Slot = Players.Find(Id);
    if (!Game || !Slot || Slot->Online.Get() != &Player || Slot->Flight.Id.IsValid() ||
        !Homes.Names.IsValidIndex(Id) || Game->GetChart().HasTestHome() ||
        Slot->Current != Game->GetChart().Generation.PlanetId || Worlds.FindRef(Slot->Current).Get() != Player.GetWorld() ||
        FailedHomes.Contains(Slot->Current) || !Game->Planet().Scene() || !Game->Planet().Scene()->IsReady()) return nullptr;
    return Slot;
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

// 签约、乘机与重登共用同一准入条件。空服卸载场景后可重新安装碰撞和站点。
static bool ReadyForArrival(const UWorld& World, const FString& Planet)
{
    const auto* State = World.GetGameState<AGHGalaxyGameState>();
    return World.GetNetMode() == NM_DedicatedServer && State && !State->GetChart().bFailed &&
        State->GetChart().Generation.PlanetId == Planet && State->Planet().Terrain() &&
        (!State->Planet().Scene() || State->Planet().Error().IsEmpty()) && FGHGalaxyHost::ListeningPort(World);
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
        if (World && Host->Worlds.FindRef(Planet).Get() == World && ReadyForArrival(*World, Planet)) return World;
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

UWorld* FGHGalaxyHost::Open(const FString& Planet, const FString& NewTemplate)
{
    if (FailedHomes.Contains(Planet)) return nullptr;
    if (auto* Existing = Worlds.FindRef(Planet).Get())
        return NewTemplate.IsEmpty() && ReadyForArrival(*Existing, Planet) ? Existing : nullptr;
    auto* Root = Worlds.FindRef(Entry).Get();
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Site = Catalog->Find(Planet);
    if (!Root || !Site || Planet == Entry || Root->GetNetMode() != NM_DedicatedServer) return nullptr;
    const int32 Offset = int32(Site - Catalog->Planets.GetData()) + 1;
    if (BasePort <= 0 || BasePort > 65535 - Offset) return nullptr;
    auto* Instance = NewObject<UGHPlanetGameInstance>(GEngine);
    Instance->Host = Root->GetSubsystem<UGHGalaxySubsystem>()->Host;
    Instance->Planet = Planet;
    Instance->NewTemplate = NewTemplate;
    return Instance->Launch(BasePort + Offset);
}

// 还未验票或刚送出返航指令的连接可能暂时没有槽位，不能在交接中拆掉网络驱动。
static bool InUse(const FGHGalaxyHost& Host, const FString& Planet, const UWorld* World)
{
    if (World)
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
            if (const auto* PC = It->Get(); PC && PC->GetNetConnection()) return true;
    const double Now = FPlatformTime::Seconds();
    for (const auto& Pair : Host.Players)
    {
        const auto& Slot = Pair.Value;
        // 验票后 Flight 已清除，直到落地提交前 Current 仍属于出发星。
        if (Slot.Online.IsValid() && Slot.Current == Planet) return true;
        if (Slot.Flight.Id.IsValid() && Now < Slot.Flight.Deadline &&
            (Slot.Current == Planet || Slot.Flight.Destination == Planet)) return true;
    }
    return false;
}

bool FGHGalaxyHost::Vacant(const FString& Planet) const
{
    return !FailedHomes.Contains(Planet) && !InUse(*this, Planet, Worlds.FindRef(Planet).Get());
}

void FGHGalaxyHost::SetHomeIsolation(const FString& Planet, bool bIsolated)
{
    if (FailedHomes.Contains(Planet) == bIsolated) return;
    if (bIsolated) FailedHomes.Add(Planet);
    else FailedHomes.Remove(Planet);
    RefreshHomes();
}

void FGHGalaxyHost::Retire(const FString& Planet)
{
    const auto Retired = Worlds.FindRef(Planet);
    // 故障卸载只清现场，角色持有的离线快照和在途返航仍有效。
    if (FailedHomes.Contains(Planet))
    {
        if (Retired.IsValid())
            for (const auto& Pair : Players)
                if (const auto* PC = Pair.Value.Online.Get(true); PC && PC->GetWorld() == Retired.Get()) return;
    }
    else for (auto& Pair : Players)
    {
        auto& Slot = Pair.Value;
        if (Slot.Current == Planet || Slot.Flight.Destination == Planet) Slot.Flight = {};
        if (Slot.Current == Planet && Slot.Offline) Slot.Arrive(Entry, *Slot.Offline);
        Slot.Holds.Remove(Planet);
    }
    if (!Retired.IsValid())
    {
        Worlds.Remove(Planet);
        SetHomeIsolation(Planet, false);
        return;
    }
    SetHomeIsolation(Planet, true);
    const auto Galaxy = Retired->GetSubsystem<UGHGalaxySubsystem>()->Host;
    // 等引擎退出世界遍历，且撤权返航的 ClientTravel 已送达，再释放监听端口。
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Retired, Planet, Galaxy](float)
    {
        auto* World = Retired.Get();
        if (World && InUse(*Galaxy, Planet, World)) return true;
        Galaxy->Worlds.Remove(Planet);
        if (auto* Instance = World ? Cast<UGHPlanetGameInstance>(World->GetGameInstance()) : nullptr)
        {
            Instance->Shutdown();
            GEngine->ShutdownWorldNetDriver(World);
            World->DestroyWorld(false);
            GEngine->DestroyWorldContext(World);
            GEngine->ForceGarbageCollection(true);
        }
        Galaxy->SetHomeIsolation(Planet, false);
        return false;
    }));
}
