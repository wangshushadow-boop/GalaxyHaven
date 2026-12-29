#include "Planet/GHRegionPresence.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"

void UGHRegionPresence::Watch(const FBox& Bounds, FChanged OnChanged)
{
    auto* World = GetWorld();
    Active.Reset();
    Changed = MoveTemp(OnChanged);
    World->GameStateSetEvent.RemoveAll(this);
    World->GameStateSetEvent.AddUObject(this, &ThisClass::Bind, Bounds);
    Bind(World->GetGameState(), Bounds);
}

void UGHRegionPresence::Bind(AGameStateBase* State, FBox Bounds)
{
    Unbind();
    if (const auto* Game = Cast<AGHGalaxyGameState>(State))
    {
        Planet = &Game->Planet();
        if (const auto Box = GH::Planet::FChunkBox::FromWorld(Planet->Frame(), Bounds))
            Box->Visit([this](FIntVector Key)
            {
                Keys.Add(Key);
                Planet->RegionObservers.Add(Key, this);
            });
    }
    Refresh();
}

void UGHRegionPresence::Unbind()
{
    if (Planet.IsValid())
        for (const auto Key : Keys) Planet->RegionObservers.RemoveSingle(Key, this);
    Keys.Reset();
    Planet.Reset();
}

void UGHRegionPresence::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GameStateSetEvent.RemoveAll(this);
    Unbind();
    Changed.Unbind();
    Super::EndPlay(Reason);
}

void UGHRegionPresence::Refresh()
{
    const auto* Scene = Planet.IsValid() ? Planet->Scene() : nullptr;
    const bool bNext = Scene && Scene->IsReady() && Planet->Error().IsEmpty() &&
        Keys.ContainsByPredicate([Scene](FIntVector Key) { return Scene->ChunkInstalled(Key); });
    if (Active.IsSet() && *Active == bNext) return;
    const auto Event = !bNext ? EGHRegionState::Deactivated :
        bVisited ? EGHRegionState::Restored : EGHRegionState::Activated;
    Active = bNext;
    bVisited |= bNext;
    Changed.ExecuteIfBound(Event);
}

void UGHPlanetInstance::RefreshRegions(TConstArrayView<FIntVector> Keys)
{
    if (RegionObservers.IsEmpty()) return;
    // 整批装卸完毕后再通知。跨块只通知一次，回调可安全注销物件。
    TSet<TWeakObjectPtr<UGHRegionPresence>> Pending;
    if (Keys.IsEmpty())
    {
        for (const auto& Pair : RegionObservers) Pending.Add(Pair.Value);
    }
    else
    {
        for (const auto Key : Keys)
            for (auto It = RegionObservers.CreateConstKeyIterator(Key); It; ++It) Pending.Add(It.Value());
    }
    for (const auto& Observer : Pending)
        if (Observer.IsValid()) Observer->Refresh();
}
