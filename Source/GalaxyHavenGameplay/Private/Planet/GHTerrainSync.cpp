#include "Planet/GHTerrainSync.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"

UGHTerrainSync::UGHTerrainSync()
{
    SetIsReplicatedByDefault(true);
}

void UGHTerrainSync::BeginSync(FSimpleDelegate WhenReady)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HasAuthority() || !State->Home().Scene() || !State->Home().Terrain()) return;
    OnCaughtUp = MoveTemp(WhenReady);
    State->Home().Scene()->OnTerrainEdited.AddUObject(this, &ThisClass::Queue);
    // 晚加入只补齐当前的稀疏修改，不需要保留和重放每一次操作。
    for (const auto& Pair : State->Home().Terrain()->GetChanges()) Pending.Add(Pair.Key);
    SendNext();
}

void UGHTerrainSync::Queue(const TSet<FIntVector>& Points)
{
    Pending.Append(Points);
    SendNext();
}

void UGHTerrainSync::SendNext()
{
    if (bSending) return;
    if (Pending.IsEmpty())
    {
        OnCaughtUp.ExecuteIfBound();
        OnCaughtUp.Unbind();
        return;
    }
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Terrain = State ? State->Home().Terrain() : nullptr;
    if (!Terrain) return;
    // 每批最多约 17 KiB，等待重建完成再发下一批。等待期间同一点只发送最新值。
    constexpr int32 Limit = 1024;
    TArray<FGHTerrainSample> Samples;
    Samples.Reserve(FMath::Min(Pending.Num(), Limit));
    for (auto It = Pending.CreateIterator(); It && Samples.Num() < Limit; ++It)
    {
        auto& Sample = Samples.AddDefaulted_GetRef();
        Sample.Point = *It;
        Sample.FillMaterial = Terrain->FillAt(*It);
        Sample.Density = Terrain->GetChanges().FindChecked(*It);
        It.RemoveCurrent();
    }
    bSending = true;
    ClientSamples(++LastSent, Pending.IsEmpty() ? State->Home().Revision() : INDEX_NONE, Samples);
}

void UGHTerrainSync::ClientSamples_Implementation(uint32 Sequence, int32 TerrainRevision, const TArray<FGHTerrainSample>& Samples)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Home().Scene() : nullptr;
    if (!Scene || !Scene->IsReady() || !State->Home().Terrain()) return;
    TMap<FIntVector, float> Delta;
    TMap<FIntVector, GH::Inventory::EResource> Fills;
    for (const auto& Sample : Samples)
    {
        Delta.Add(Sample.Point, Sample.Density);
        if (Sample.FillMaterial < GH::Inventory::ResourceCount)
            Fills.Add(Sample.Point, static_cast<GH::Inventory::EResource>(Sample.FillMaterial));
    }
    State->Home().ApplyDelta(Delta, Fills, TerrainRevision);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain applied seq=%u samples=%d total=%d"),
        Sequence, Samples.Num(), State->Home().Terrain()->GetChanges().Num());
    ServerApplied(Sequence);
}

void UGHTerrainSync::ServerApplied_Implementation(uint32 Sequence)
{
    if (!bSending || Sequence != LastSent) return;
    bSending = false;
    SendNext();
}
