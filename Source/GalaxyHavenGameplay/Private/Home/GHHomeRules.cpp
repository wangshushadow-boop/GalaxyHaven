#include "Home/GHHomeRules.h"
#include "Data/GHBusinessDefaults.h"
#include "Economy/GHTradePlans.h"
#include "Planet/GHPlanetCatalog.h"

namespace GH::Home
{
    bool Permits(bool bOwner, EGHHomeAccess Access, EGHHomeRight Right)
    {
        if (bOwner) return true;
        if (Right == EGHHomeRight::Visit) return Access != EGHHomeAccess::None;
        return Access == EGHHomeAccess::Builder &&
            (Right == EGHHomeRight::Build || Right == EGHHomeRight::Dismantle);
    }

    void FDeed::Seal()
    {
        bFrozen = false;
        bSealed = true;
        bSealPending = false;
        Gate.Reset();
        Guest.Reset();
        Access = EGHHomeAccess::None;
        ++Revision;
    }

    bool FDeed::Allows(const FString& Name, EGHHomeRight Right, int64 Now) const
    {
        return Now > 0 && !bFrozen && !Name.IsEmpty() && !Owner.IsEmpty() && !Expired(Now) &&
            Permits(Name == Owner, Name == Guest ? Access : EGHHomeAccess::None, Right);
    }

    bool Plan(FDeed& Site, int64& Balance, const FOffer& Offer, const FString& Name, const FString& Peer,
        EGHHomeAction Action, const FString& TemplateId, const FGHPlanetDefinition& Definition, int64 Now)
    {
        using A = EGHHomeAction;
        if (Name.IsEmpty() || Definition.Role != EGHPlanetRole::Home || Definition.Id != Site.Id ||
            Site.Revision == MAX_int64 || Now <= 0 || Offer.Days <= 0 || Offer.Rent <= 0 || Offer.Price <= 0) return false;
        const int64 Period = int64(Offer.Days) * 86400;
        const bool bNew = Site.Owner.IsEmpty();
        if (bNew)
        {
            if ((Action != A::Rent && Action != A::Buy) ||
                !Definition.Templates.ContainsByPredicate([&](const FString& Key)
                { return Key.Equals(TemplateId, ESearchCase::CaseSensitive); })) return false;
        }
        else if (Name != Site.Owner || (Site.bFrozen && Action != A::Release) ||
            (Action == A::Recover ? !Site.bSealed : Site.Expired(Now))) return false;

        switch (Action)
        {
        case A::Rent:
        case A::Renew:
        case A::Buy:
        {
            if (!bNew && (Action == A::Rent || !Site.Until)) return false;
            const int64 Start = bNew ? Now : Site.Until;
            if (Start > MAX_int64 - Period ||
                Economy::ApplyBalance(Balance, -(Action == A::Buy ? Offer.Price : Offer.Rent)) != EGHResult::Success)
                return false;
            if (bNew)
            {
                Site.Owner = Name;
                Site.TemplateId = TemplateId;
            }
            Site.Until = Action == A::Buy ? 0 : Start + Period;
            break;
        }
        case A::Release:
            if (!Site.Until) return false;
            Site.Until = Now;
            Site.Seal();
            return true;
        case A::Invite:
        case A::Collaborate:
            if (Peer.IsEmpty() || Peer == Name) return false;
            Site.Guest = Peer;
            Site.Access = Action == A::Invite ? EGHHomeAccess::Visitor : EGHHomeAccess::Builder;
            break;
        case A::Revoke:
            if (Site.Guest.IsEmpty()) return false;
            Site.Guest.Reset();
            Site.Access = EGHHomeAccess::None;
            break;
        case A::Recover:
            Site.Owner.Reset();
            Site.TemplateId.Reset();
            Site.bSealed = false;
            Site.Until = 0;
            break;
        default: return false;
        }
        ++Site.Revision;
        return true;
    }

    FOffer CurrentOffer()
    {
        const auto& Tuning = *GetDefault<UGHOfferTuning>();
        return {Tuning.FirstRentGoal, Tuning.HomePrice, Tuning.RentDays};
    }

    FString PeerName(const FRegistry& Registry, const FDeed& Site, int32 Slot)
    {
        if (!Site.Guest.IsEmpty()) return Site.Guest;
        return Registry.Names.Num() == 2 ? Registry.Names[1 - Slot] : FString();
    }
}
