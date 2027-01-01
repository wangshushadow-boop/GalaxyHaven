#pragma once

#include "AI/GHWildDecision.h"

class AGHHomeScene;

namespace GH::AI
{
    struct FPackMember
    {
        TWeakObjectPtr<AGHWildBeast> Beast;
        int32 Encounter = 0;
        int32 Number = 0;
        FVector PositionCm = FVector::ZeroVector;
        bool bAvailable = false; // 本轮目击与分工的快照，起招时重新核实个体状态。
    };

    struct FPackSighting
    {
        FGHActorIntent Target;
        FVector LastSeenCm = FVector::ZeroVector;
        double SeenAt = 0.;
        FPackMember Reporter;
    };

    enum class EPackRole : uint8 { Pin, Flank };

    // 只提交本轮已经由地表寻路确认可达的候选点。
    struct FPackSlot
    {
        int32 Number;
        EPackRole Role;
        FVector GoalCm;
        double Cost;
    };

    struct FPackOrder
    {
        int32 PackId;
        uint64 OrderId;
        FPackMember Member;
        FGHActorIntent Target;
        EPackRole Role;
        FVector GoalCm;
        double ExpiresAt;
    };

    struct FAttackPermit
    {
        FPackMember Member;
        FGHActorIntent Target;
        uint64 OrderId;
        uint64 Serial;
        double ExpiresAt;
    };

    // 每个显式编组由野兽服务持有一份。共享目击和分工不修改个体的锁定目标。
    class FPackCoordinator
    {
    public:
        void Start(AGHHomeScene& InScene, int32 InPackId);
        void Reset();
        bool IsActive() const { return PackId != 0 && Scene.IsValid(); }
        void Update(TConstArrayView<FPackMember> InMembers, double Now);
        bool Report(const FPackSighting& Seen);
        const FPackSighting* Sighting() const;
        // 本轮未搜完的位置可以暂留原指派，不能产生新指派或延长有效期。
        TConstArrayView<FPackOrder> Assign(TConstArrayView<FPackSlot> Slots, double Now,
            TConstArrayView<uint64> DeferredOrderIds = {});
        const FPackOrder* OrderFor(const AGHWildBeast& Beast) const;

        // 退回单体行动时传 0，仍与本组其他成员共用同一目标的预警名额。
        TOptional<FAttackPermit> TryReserveAttack(const AGHWildBeast& Beast, FGHActorIntent Target,
            uint64 OrderId, double Now);
        bool Release(const FAttackPermit& Permit);

    private:
        struct FReservation
        {
            FAttackPermit Permit;
            bool bStarted = false;
        };

        const FPackMember* FindMember(int32 Number) const;
        bool IsCurrent(const FGHActorIntent& Target) const;
        bool IsCurrent(const FPackOrder& Order) const;
        void PrunePermits(double Now);

        TWeakObjectPtr<AGHHomeScene> Scene;
        int32 PackId = 0;
        double CurrentTime = 0.;
        TArray<FPackMember> Members;
        TOptional<FPackSighting> LastSeen;
        TArray<FPackOrder> Orders;
        TArray<FReservation> Reservations;
        // 跨卸载保留序号，迟到的释放不能命中新编组中的许可。
        uint64 LastOrderId = 0;
        uint64 LastSerial = 0;
    };
}
