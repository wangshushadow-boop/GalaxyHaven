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
    if (!State || !State->HasAuthority() || !State->GetHomeScene() || !State->HomeTerrain) return;
    OnCaughtUp = MoveTemp(WhenReady);
    State->GetHomeScene()->OnTerrainEdited.AddUObject(this, &ThisClass::Queue);
    // 晚加入只补齐当前的稀疏修改，不需要保留和重放每一次操作。
    for (const auto& Pair : State->HomeTerrain->GetChanges()) Pending.Add(Pair.Key);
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
    if (!State || !State->HomeTerrain) return;
    // 每批最多约 17 KiB，等待重建完成再发下一批。等待期间同一点只发送最新值。
    constexpr int32 Limit = 1024;
    TArray<FGHTerrainSample> Samples;
    Samples.Reserve(FMath::Min(Pending.Num(), Limit));
    for (auto It = Pending.CreateIterator(); It && Samples.Num() < Limit; ++It)
    {
        auto& Sample = Samples.AddDefaulted_GetRef();
        Sample.Point = *It;
        Sample.FillMaterial = State->HomeTerrain->FillAt(*It);
        Sample.Density = State->HomeTerrain->GetChanges().FindChecked(*It);
        It.RemoveCurrent();
    }
    bSending = true;
    ClientSamples(++LastSent, Pending.IsEmpty() ? State->TerrainRevision : INDEX_NONE, Samples);
}

void UGHTerrainSync::ClientSamples_Implementation(uint32 Sequence, int32 TerrainRevision, const TArray<FGHTerrainSample>& Samples)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || !Scene->IsReady() || !State->HomeTerrain) return;
    TMap<FIntVector, float> Delta;
    TMap<FIntVector, GH::Inventory::EResource> Fills;
    for (const auto& Sample : Samples)
    {
        Delta.Add(Sample.Point, Sample.Density);
        if (Sample.FillMaterial < GH::Inventory::ResourceCount)
            Fills.Add(Sample.Point, static_cast<GH::Inventory::EResource>(Sample.FillMaterial));
    }
    const auto Dirty = State->HomeTerrain->ApplyDelta(Delta, Fills);
    Scene->RefreshTerrain(Dirty);
    // 分批接收时不能拿只更新了一部分的地面预览申请建造。
    State->TerrainRevision = TerrainRevision;
    if (TerrainRevision != INDEX_NONE) Scene->SyncDebris();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain applied seq=%u samples=%d chunks=%d total=%d"),
        Sequence, Samples.Num(), Dirty.Num(), State->HomeTerrain->GetChanges().Num());
    ServerApplied(Sequence);
}

void UGHTerrainSync::ServerApplied_Implementation(uint32 Sequence)
{
    if (!bSending || Sequence != LastSent) return;
    bSending = false;
    SendNext();
}
