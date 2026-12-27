#include "AI/GHPackCoordinator.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include <tuple>

namespace GH::AI
{
    namespace
    {
        constexpr double SightingSeconds = 1.5;
        constexpr double OrderSeconds = 1.;
        constexpr double ReservationSeconds = .3;

        bool SameTarget(const FPlayerRef& A, const FPlayerRef& B)
        {
            return A.Pawn.HasSameIndexAndSerialNumber(B.Pawn) && A.Life == B.Life;
        }

        bool SameMember(const FPackMember& A, const FPackMember& B)
        {
            return A.Beast.HasSameIndexAndSerialNumber(B.Beast) && A.Encounter == B.Encounter && A.Number == B.Number;
        }

        bool Alive(const FPackMember& Member)
        {
            const auto* Beast = Member.Beast.Get();
            return Beast && Beast->HasAuthority() && Beast->GetNumber() == Member.Number &&
                Beast->Encounter() == Member.Encounter && Beast->Health() > 0 && Beast->Phase() != EGHWildPhase::Down;
        }

        bool FocusedOn(const AGHWildBeast& Beast, const FPlayerRef& Target)
        {
            return Beast.Target() == Target.Pawn.Get() && Beast.TargetLife() == Target.Life;
        }

        bool CanAssign(const FPackMember& Member, const FPlayerRef& Target)
        {
            if (!Member.bAvailable || !Alive(Member)) return false;
            const auto& Beast = *Member.Beast.Get();
            return !Beast.StaggerEnd() && (Beast.Phase() == EGHWildPhase::Roam ||
                (Beast.Phase() == EGHWildPhase::Chase && FocusedOn(Beast, Target)));
        }

        bool InWindup(const FPackMember& Member, const FPlayerRef& Target)
        {
            return Alive(Member) && Member.Beast->Phase() == EGHWildPhase::Windup &&
                FocusedOn(*Member.Beast.Get(), Target);
        }
    }

    void FPackCoordinator::Start(AGHHomeScene& InScene, int32 InPackId)
    {
        Reset();
        if (!InScene.HasAuthority() || InPackId <= 0) return;
        Scene = &InScene;
        PackId = InPackId;
    }

    void FPackCoordinator::Reset()
    {
        Scene.Reset();
        PackId = 0;
        CurrentTime = 0.;
        Members.Reset();
        LastSeen.Reset();
        Orders.Reset();
        Reservations.Reset();
    }

    const FPackMember* FPackCoordinator::FindMember(int32 Number) const
    {
        return Members.FindByPredicate([Number](const FPackMember& Member) { return Member.Number == Number; });
    }

    bool FPackCoordinator::IsCurrent(const FPlayerRef& Target) const
    {
        const auto* Player = Target.Pawn.Get();
        return Scene.IsValid() && Player && Player->GetWorld() == Scene->GetWorld() &&
            Player->IsPlayerControlled() && Player->Health() > 0 && Player->Actions().Life() == Target.Life;
    }

    bool FPackCoordinator::IsCurrent(const FPackOrder& Order) const
    {
        const auto* Member = FindMember(Order.Member.Number);
        return LastSeen && SameTarget(LastSeen->Target, Order.Target) && CurrentTime < Order.ExpiresAt &&
            Member && SameMember(*Member, Order.Member) && CanAssign(*Member, Order.Target);
    }

    void FPackCoordinator::Update(TConstArrayView<FPackMember> InMembers, double Now)
    {
        if (!Scene.IsValid())
        {
            Reset();
            return;
        }
        CurrentTime = Now;
        Members.Reset();
        for (const auto& Member : InMembers)
        {
            if (Member.Number > 0 && Alive(Member) && Member.Beast->GetWorld() == Scene->GetWorld() &&
                !Member.PositionCm.ContainsNaN() && !FindMember(Member.Number)) Members.Add(Member);
        }
        if (!Sighting()) LastSeen.Reset();
        Orders.RemoveAll([&](const FPackOrder& Order) { return !IsCurrent(Order); });
        PrunePermits(Now);
    }

    bool FPackCoordinator::Report(const FPackSighting& Seen)
    {
        const auto* Member = FindMember(Seen.Reporter.Number);
        if (!Member || !SameMember(*Member, Seen.Reporter) || !Alive(*Member) || !IsCurrent(Seen.Target) ||
            Seen.LastSeenCm.ContainsNaN() || !FMath::IsFinite(Seen.SeenAt) || Seen.SeenAt > CurrentTime ||
            CurrentTime >= Seen.SeenAt + SightingSeconds) return false;
        if (const auto* Previous = Sighting())
        {
            if (Previous->SeenAt > Seen.SeenAt || (Previous->SeenAt == Seen.SeenAt &&
                Previous->Reporter.Number <= Seen.Reporter.Number)) return false;
        }
        if (!LastSeen || !SameTarget(LastSeen->Target, Seen.Target)) Orders.Reset();
        LastSeen = Seen;
        return true;
    }

    const FPackSighting* FPackCoordinator::Sighting() const
    {
        return LastSeen && CurrentTime < LastSeen->SeenAt + SightingSeconds && IsCurrent(LastSeen->Target)
            ? &LastSeen.GetValue() : nullptr;
    }

    const FPackOrder* FPackCoordinator::OrderFor(const AGHWildBeast& Beast) const
    {
        if (!Sighting()) return nullptr;
        return Orders.FindByPredicate([&](const FPackOrder& Order)
        {
            return Order.Member.Beast.Get() == &Beast && IsCurrent(Order);
        });
    }

    TConstArrayView<FPackOrder> FPackCoordinator::Assign(TConstArrayView<FPackSlot> Slots, double Now,
        TConstArrayView<uint64> DeferredOrderIds)
    {
        CurrentTime = Now;
        const auto* Seen = Sighting();
        if (!Seen)
        {
            Orders.Reset();
            return Orders;
        }

        // 待复查的旧指派仍占用原成员、角色和位置，按原期限释放。
        TArray<FPackOrder, TInlineAllocator<2>> Deferred;
        for (const auto& Order : Orders)
            if (DeferredOrderIds.Contains(Order.OrderId) && IsCurrent(Order)) Deferred.Add(Order);

        struct FCandidate
        {
            const FPackSlot* Slot;
            const FPackMember* Member;
            uint64 KeepId;
        };
        TArray<FCandidate, TInlineAllocator<4>> Candidates;
        for (const auto& Slot : Slots)
        {
            const auto* Member = FindMember(Slot.Number);
            if (!Member || !CanAssign(*Member, Seen->Target) || Slot.GoalCm.ContainsNaN() ||
                !FMath::IsFinite(Slot.Cost) || Slot.Cost < 0.) continue;
            if (Deferred.ContainsByPredicate([&](const FPackOrder& Order)
            {
                return Order.Member.Number == Slot.Number || Order.Role == Slot.Role || Order.GoalCm.Equals(Slot.GoalCm);
            })) continue;
            const auto* Old = OrderFor(*Member->Beast.Get());
            Candidates.Add({&Slot, Member, Old && Old->Role == Slot.Role ? Old->OrderId : 0});
        }

        // 两个位置一并考虑，避免先抢走另一位置唯一可达的成员。优先保留旧分工，
        // 然后尽量补满空位，再按总路程和场景编号打破平局。
        const auto Rank = [](const FCandidate* Pin, const FCandidate* Flank)
        {
            const int32 Kept = int32(Pin && Pin->KeepId) + int32(Flank && Flank->KeepId);
            const int32 Count = int32(Pin != nullptr) + int32(Flank != nullptr);
            const double Cost = (Pin ? Pin->Slot->Cost : 0.) + (Flank ? Flank->Slot->Cost : 0.);
            const int32 First = Pin ? Pin->Member->Number : Flank ? Flank->Member->Number : 0;
            return std::tuple{-Kept, -Count, Cost, First, Flank ? Flank->Member->Number : 0};
        };
        const FCandidate* BestPin = nullptr;
        const FCandidate* BestFlank = nullptr;
        const auto Consider = [&](const FCandidate* Pin, const FCandidate* Flank)
        {
            if (Rank(Pin, Flank) < Rank(BestPin, BestFlank))
            {
                BestPin = Pin;
                BestFlank = Flank;
            }
        };
        for (const auto& Candidate : Candidates)
        {
            if (Candidate.Slot->Role == EPackRole::Flank)
            {
                Consider(nullptr, &Candidate);
                continue;
            }
            Consider(&Candidate, nullptr);
            for (const auto& Flank : Candidates)
                if (Flank.Slot->Role == EPackRole::Flank && Flank.Member != Candidate.Member &&
                    !Flank.Slot->GoalCm.Equals(Candidate.Slot->GoalCm)) Consider(&Candidate, &Flank);
        }

        Orders.Reset();
        Orders.Append(Deferred);
        for (const auto* Candidate : {BestPin, BestFlank})
        {
            if (!Candidate || (!Candidate->KeepId && LastOrderId == MAX_uint64)) continue;
            const auto& Slot = *Candidate->Slot;
            Orders.Add({PackId, Candidate->KeepId ? Candidate->KeepId : ++LastOrderId, *Candidate->Member,
                Seen->Target, Slot.Role, Slot.GoalCm, Now + OrderSeconds});
        }
        return Orders;
    }

    void FPackCoordinator::PrunePermits(double Now)
    {
        Reservations.RemoveAll([&](FReservation& Entry)
        {
            const auto& Permit = Entry.Permit;
            if (!IsCurrent(Permit.Target)) return true;
            // 起招后只看原攻击能否继续。重新分工、成员忙碌和许可超时都不能开第二个名额。
            if (InWindup(Permit.Member, Permit.Target))
            {
                Entry.bStarted = true;
                return false;
            }
            const auto* Member = FindMember(Permit.Member.Number);
            return Entry.bStarted || Now >= Permit.ExpiresAt || !Member || !SameMember(*Member, Permit.Member) ||
                !Alive(*Member) || Member->Beast->StaggerEnd() || Member->Beast->Phase() != EGHWildPhase::Chase ||
                !FocusedOn(*Member->Beast.Get(), Permit.Target);
        });
    }

    TOptional<FAttackPermit> FPackCoordinator::TryReserveAttack(const AGHWildBeast& Beast, FPlayerRef Target,
        uint64 OrderId, double Now)
    {
        const auto* Member = FindMember(Beast.GetNumber());
        // 成员快照早于本步的身体更新。击退结束后，个体已复核落点、距离与视线，可立即申请名额。
        if (!Member || Member->Beast.Get() != &Beast || !Alive(*Member) || Beast.StaggerEnd() ||
            Beast.Phase() != EGHWildPhase::Chase || !IsCurrent(Target) || !FocusedOn(Beast, Target) ||
            LastSerial == MAX_uint64) return {};
        CurrentTime = Now;
        const auto* Order = OrderFor(Beast);
        if (OrderId != (Order ? Order->OrderId : 0)) return {};
        PrunePermits(Now);
        for (const auto& Entry : Reservations)
            if (SameMember(Entry.Permit.Member, *Member) || SameTarget(Entry.Permit.Target, Target)) return {};
        // 编组重建时，已有预警可能早于这次编组的许可记录。
        for (const auto& Other : Members)
            if (InWindup(Other, Target)) return {};
        const FAttackPermit Permit{*Member, Target, OrderId, ++LastSerial, Now + ReservationSeconds};
        Reservations.Add({Permit});
        return Permit;
    }

    bool FPackCoordinator::Release(const FAttackPermit& Permit)
    {
        return Reservations.RemoveAll([&](const FReservation& Entry)
        {
            const auto& Held = Entry.Permit;
            return Held.Serial == Permit.Serial && Held.OrderId == Permit.OrderId &&
                SameMember(Held.Member, Permit.Member) && SameTarget(Held.Target, Permit.Target) &&
                !(IsCurrent(Held.Target) && InWindup(Held.Member, Held.Target));
        }) != 0;
    }
}
