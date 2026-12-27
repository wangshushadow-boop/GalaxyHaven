#include "AI/GHWildCostNet.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Planet/GHWildBeast.h"

namespace GH::AI
{
    bool FWildCostNet::Begin(UWorld& World, TArray<TWeakObjectPtr<AGHWildBeast>> Subjects)
    {
        if (IsMeasuring() || Subjects.IsEmpty()) return false;
        const auto* Driver = World.GetNetDriver();
        if (World.GetNetMode() != NM_DedicatedServer || !Driver || Driver->ClientConnections.Num() != 2) return false;
        Peers.Reset();
        for (const auto& Connection : Driver->ClientConnections)
        {
            const auto* PC = IsValid(Connection) ? Connection->PlayerController.Get() : nullptr;
            const auto* State = IsValid(PC) ? PC->GetPlayerState<APlayerState>() : nullptr;
            if (!IsValid(State) || State->GetPlayerId() < 0 || Connection->GetConnectionState() != USOCK_Open) return false;
            auto& Peer = Peers.AddDefaulted_GetRef();
            Peer.Connection = Connection.Get();
            Peer.PlayerId = State->GetPlayerId();
            Peer.LastBytes = uint32(Connection->OutTotalBytes);
        }
        if (Peers[0].PlayerId == Peers[1].PlayerId) return false;
        Herd = MoveTemp(Subjects);
        StartedAt = FPlatformTime::Cycles64();
        return true;
    }

    bool FWildCostNet::HasSameConnections(UWorld& World) const
    {
        const auto* Driver = World.GetNetDriver();
        if (!IsMeasuring() || !Driver || Driver->ClientConnections.Num() != 2) return false;
        for (const auto& Peer : Peers)
        {
            auto* Connection = Peer.Connection.Get();
            if (!Connection || Connection->GetConnectionState() != USOCK_Open ||
                !Driver->ClientConnections.Contains(Connection)) return false;
            const auto* PC = Connection->PlayerController.Get();
            const auto* State = IsValid(PC) ? PC->GetPlayerState<APlayerState>() : nullptr;
            if (!IsValid(State) || State->GetPlayerId() != Peer.PlayerId) return false;
        }
        return true;
    }

    bool FWildCostNet::RecordFlush(UWorld& World)
    {
        if (!HasSameConnections(World)) return false;
        ElapsedCycles = FPlatformTime::Cycles64() - StartedAt.GetValue();
        for (auto& Peer : Peers)
        {
            // FlushNet 统计整条连接的发送缓冲及包开销，包含非野兽流量。按网络刷新无符号差分处理跨界。
            const uint32 Total = uint32(Peer.Connection->OutTotalBytes);
            Peer.Bytes += Total - Peer.LastBytes;
            Peer.LastBytes = Total;
        }
        ++Flushes;
        return true;
    }

    bool FWildCostNet::SampleRelevance(UWorld& World)
    {
        if (!HasSameConnections(World)) return false;
        for (auto& Peer : Peers)
        {
            // 按玩家视点复核当前相关性，实际发包还受更新频率、属性变化和带宽影响。
            const FNetViewer View(Peer.Connection->PlayerController.Get());
            if (!View.ViewTarget) return false;
            int32 Relevant = 0;
            for (const auto& Ref : Herd)
            {
                const auto* Beast = Ref.Get();
                if (!Beast) return false;
                if (Beast->GetIsReplicated() && Beast->IsNetRelevantFor(View.InViewer, View.ViewTarget, View.ViewLocation))
                    ++Relevant;
            }
            Peer.RelevantMin = FMath::Min(Peer.RelevantMin, Relevant);
            Peer.RelevantMax = FMath::Max(Peer.RelevantMax, Relevant);
        }
        ++Samples;
        return true;
    }

    bool FWildCostNet::Report(int32 Steps) const
    {
        const int64 ElapsedUs = FMath::RoundToInt64(FPlatformTime::ToSeconds64(ElapsedCycles) * 1.e6);
        if (Samples != Steps || Steps <= 0 || Flushes <= 0 || ElapsedUs <= 0) return false;
        for (const auto& Peer : Peers)
            UE_LOG(LogTemp, Display,
                TEXT("WildCostNet player=%d bytes=%llu relevantMin=%d relevantMax=%d samples=%d flushes=%d elapsedUs=%lld"),
                Peer.PlayerId, Peer.Bytes, Peer.RelevantMin, Peer.RelevantMax, Samples, Flushes, ElapsedUs);
        return true;
    }
}
#endif
