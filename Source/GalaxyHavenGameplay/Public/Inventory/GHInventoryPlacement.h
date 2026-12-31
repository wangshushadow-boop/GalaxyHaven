#pragma once

#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"

// 一次同步放置。先在副本扣料，通过交付保护后才向 UE 申请延迟生成的实体。
struct FGHInventoryPlacement
{
    explicit FGHInventoryPlacement(UGHInventoryComponent& Source)
        : Next(Source.GetSnapshot()), Bag(Source), Revision(Next.Revision), Layout(Next.Layout.Version) {}

    FGHInventorySnapshot Next;

    template<class T, class Validate, class Install>
    EGHResult Commit(AGHPlanetCharacter& Pawn, const FTransform& Pose, EGHHomeRight Right, Validate ValidTarget, Install Bind)
    {
        using namespace GH::Inventory;
        using R = EGHResult;
        const auto Current = [&]
        {
            return IsValid(Bag.GetOwner()) && Bag.GetOwner()->HasAuthority() &&
                Bag.InteractionPawn(Right) == &Pawn && Bag.Snapshot.Revision == Revision &&
                Bag.Snapshot.Layout.Version == Layout && Pawn.Actions().Allows(EGHMotion::Interact) && ValidTarget();
        };
        if (!Current()) return R::Stale;
        const int64 Items = int64(Next.Revision) - Revision, Slots = int64(Next.Layout.Version) - Layout;
        if (Items < 0 || Items > 1 || Slots < 0 || Slots > 1 || !(Items || Slots)) return R::Invalid;
        if (Next.ChangesLeft() < 0) return R::InventoryLimit;
        if (auto Result = Bag.PendingGrants().Check(Next); Result != EChange::Success) return InventoryResult(Result);

        auto* Pending = Pawn.GetWorld()->SpawnActorDeferred<T>(T::StaticClass(), Pose, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!IsValid(Pending)) return R::Blocked;
        // 生成钩子可能更新库存或切换角色。过期时取消预留，不进入 BeginPlay。
        const auto Status = Current() ? InventoryResult(Bag.PendingGrants().Check(Next)) : R::Stale;
        if (Status != R::Success)
        {
            Pending->Destroy();
            return Status;
        }
        // 保存的是扣料、工位和实体同一时刻的状态。失败时销毁尚未发布的实体。
        Bag.Snapshot = MoveTemp(Next);
        Bind(*Pending);
        if (!GH::Players::CommitCharacter(Bag.GetOwner()))
        {
            Pending->Destroy();
            return R::Blocked;
        }
        Pending->FinishSpawning(Pose);
        Bag.GetOwner()->ForceNetUpdate();
        return R::Success;
    }
private:
    UGHInventoryComponent& Bag;
    const int32 Revision, Layout;
};
