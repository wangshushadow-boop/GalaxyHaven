#include "Building/GHBlueprintComponent.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHBlueprintInternal.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

namespace GH::Building::Blueprint
{
    EPlacement PrepareUpdates(TConstArrayView<FBuildSite> Sites, TConstArrayView<FPiece> Parts,
        const FConstructionPlan& Plan, TArray<FSiteUpdate>& Updates)
    {
        auto Changed = Plan.Remounted;
        if (Plan.ReplacedDeck)
        {
            const auto* Plate = Plan.Added.FindByPredicate([](const FPiece& P){ return P.Kind == EPart::StairDeck; });
            if (!Plate) return EPlacement::Invalid;
            Changed.Add(Plan.ReplacedDeck,Plate->Id);
        }
        TArray<FSiteUpdate> Pending;
        int32 Remaining = MaxSiteBytes;
        for (const auto& Original : Sites)
        {
            bool bBridge = false;
            for (const auto& Seat : Original.BridgeSeats) bBridge |= Changed.Contains(Seat.Value);
            if (!bBridge &&
                !Original.Built.ContainsByPredicate([&](const FPiece& P)
                {
                    return Changed.Contains(P.Id) || Changed.Contains(P.HostId) || Changed.Contains(P.LinkId) ||
                        P.ExtraSupports.ContainsByPredicate([&](int32 Id){ return Changed.Contains(Id); });
                })) continue;
            if (Original.Revision == MAX_int32) return EPlacement::Limit;
            FSiteUpdate Update{Original,{}};
            ++Update.Site.Revision;
            for (auto& Seat : Update.Site.BridgeSeats)
                if (const auto* Next = Changed.Find(Seat.Value)) Seat.Value = *Next;
            bool bConflict = false;
            for (auto& P : Update.Site.Built)
            {
                if (const int32* Id = Changed.Find(P.Id))
                {
                    const auto* Current = Parts.FindByPredicate([&](const FPiece& Old)
                        { return Old.Fixed() && Old.Id == P.Id; });
                    const auto* Next = Plan.Added.FindByPredicate([&](const FPiece& N){ return N.Id == *Id; });
                    if (!Current || !Next) return EPlacement::Stale;
                    // 原址已经因其他人的改建失配时，保留旧修订供玩家重新采集，不能替其认领现状。
                    if (!SameMember(P,*Current)) { bConflict = true; break; }
                    P = GeometryOnly(*Next);
                    P.AssemblyPath = Next->AssemblyPath;
                    continue;
                }
                // 仅选中子件的无根设计，以及尚未确认的分区，也需要重映射外接点。
                if (const int32* Host = Changed.Find(P.HostId)) P.HostId = *Host;
                if (const int32* Link = Changed.Find(P.LinkId)) P.LinkId = *Link;
                for (int32& Id : P.ExtraSupports)
                    if (const auto* Next = Changed.Find(Id)) Id = *Next;
            }
            if (bConflict) continue;
            if (!PrepareSite(Update.Site,Update.Bytes) || Update.Bytes.Num() > Remaining) return EPlacement::Limit;
            Remaining -= Update.Bytes.Num();
            Pending.Add(MoveTemp(Update));
        }
        Updates = MoveTemp(Pending);
        return EPlacement::Ready;
    }
}

GH::Building::EPlacement UGHBlueprintComponent::PrepareRemount(const GH::Building::FConstructionPlan& Plan,
    TArray<GH::Building::FSiteUpdate>& Updates) const
{
    using namespace GH::Building;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !GetOwner()->HasAuthority()) return EPlacement::Stale;
    return Blueprint::PrepareUpdates(Records,State->GetHomePieces(),Plan,Updates);
}

void UGHBlueprintComponent::PublishRemount(TArray<GH::Building::FSiteUpdate>& Updates)
{
    for (auto& Update : Updates) SaveSite(MoveTemp(Update.Site),Update.Bytes);
}
