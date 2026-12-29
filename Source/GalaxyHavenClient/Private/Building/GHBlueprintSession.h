#pragma once

#include "Building/GHBuildGesture.h"
#include "Building/GHPlacementSequence.h"

class UGHBlueprintComponent;

namespace GH::Building
{
    class FBuildFocus;
    struct FBlueprintDesign;
    struct FConstructionPlan;

    // 登记只属于当前组合。施工回执与普通放置共用序列，退出面板仍要跟踪已提交的操作。
    class FBlueprintSession
    {
    public:
        bool CanRegister(const FPlacementSequence& Sequence, bool bReplace = false) const
        {
            return !Submitted() && !Sequence.Pending() && (!bRegistering || (bReplace && Quick()));
        }
        enum class EPrepare { Choose, Replace, AdjustPlate };
        bool Register(UGHBlueprintComponent& Component, const FPlacementSequence& Sequence,
            const FBlueprintDesign& Design, EPrepare How);
        bool RegisterRefit(UGHBlueprintComponent& Component, const FPlacementSequence& Sequence,
            const FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId);
        void Close(UGHBlueprintComponent* Component);
        void Discard(FPlacementSequence& Sequence, FObjectKey Character);

        bool Quick() const { return Serial && !RefitBase; }
        int32 RefitId() const { return RefitBase ? Serial : 0; }
        bool Submitted() const { return Operation != 0; }
        bool Busy() const { return bRegistering || Submitted(); }
        bool Reusable(const UGHBlueprintComponent& Component) const;
        bool CanPreview(const UGHBlueprintComponent& Component) const;
        int32 Sets(const FConstructionPlan& Plan) const;

        enum class EEvent { None, Registered, Timeout, Querying, Syncing, Replaced, Finished };
        struct FUpdate
        {
            EEvent Event = EEvent::None;
            EPlacement Result = EPlacement::Invalid;
        };
        FUpdate Poll(UGHBlueprintComponent* Component, const FPlacementSequence& Sequence,
            FObjectKey Character, bool bSceneAndBagReady);

        FBuildAlignment Alignment;
        FBuildGesture Gesture;

        const TOptional<FGHBuildRequest>& Shown() const { return Candidate; }
        const TOptional<FGHBuildRequest>& Locked() const { return Anchor; }
        const TOptional<FGHBuildRequest>& Volume() const { return Footprint; }
        bool NeedsConfirmation() const { return RefitBase || Footprint; }
        bool CanConfirm() const { return Candidate && bReady && !Busy() && !bRefitSent; }
        void Show(const FGHBuildRequest& Request, EPlacement Result);
        void Invalidate() { Candidate.Reset(); Alignment.ObserveGrip({}); }
        bool MatchesPreview(const FGHBuildRequest& Request) const;
        bool Lock(const FGHBuildRequest& ShownAtPress, FVector2D Point = FVector2D::ZeroVector);
        void CancelPress()
        {
            if (!Anchor) return;
            Anchor.Reset();
            Invalidate();
        }
        bool AdjustLayers(int32 Step);
        void ResetPlacement();

        FGHBuildRequest Intent(FGuid Handle, FVector Eye, FVector Aim) const;
        EPlacement Preview(const UGHBlueprintComponent& Component, const FGHBuildRequest& Input,
            FBuildFocus& Focus, bool bSourceCurrent, FConstructionPlan& Plan, FGHBuildRequest& Request) const;
        enum class EDecision { Preview, Changed, VolumeLocked, Submitted };
        EDecision Resolve(const FGHBuildRequest& Request, EPlacement Result, bool bClick,
            FPlacementSequence& Sequence, AGHPlanetCharacter& Pawn);

    private:
        bool Start(UGHBlueprintComponent& Component, int32 Id, int32 Parts, int32 BaseId, bool bKeepAlignment = false);
        bool WaitingForUpload(const UGHBlueprintComponent* Component) const;
        bool MatchesBase(const FGHBuildRequest& Request) const;

        int32 Serial = 0;
        int32 SetSize = 0;
        int32 RefitBase = 0;
        bool bRefitSent = false;
        bool bRegistering = false;
        double Deadline = 0.;
        int32 Operation = 0;
        TOptional<FGHBuildRequest> Candidate, Anchor, Footprint;
        bool bReady = false;
    };
}
