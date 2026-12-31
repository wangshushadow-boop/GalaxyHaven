#pragma once

#include "Debug/GHDebug.h"
#include "Animation/GHPoseTypes.h"
#include "UObject/ObjectKey.h"
#include "Widgets/SCompoundWidget.h"

class AGHPlanetCharacter;
class SGHDebugPlot;
class SGHDebugActionPlot;
class ULineBatchComponent;

// 选择目标时锁定玩家编号、角色指针和生命代次，换人后不得把旧指令转给新角色。
class SGHDebugInspect final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHDebugInspect) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, UGHDebugComponent* Service, bool bCommands);
    virtual ~SGHDebugInspect() override;
    void Stop();
    void Select(AGHPlanetCharacter* Character);
    void ViewFlags(int32 Flags);
    int32 SampleCount() const { return HistoryCount; }
    bool HasPose() const { return bHasPose; }
    bool HasDrawing() const { return Lines.IsValid(); }

private:
    TWeakObjectPtr<UGHDebugComponent> Component;
    TWeakObjectPtr<AGHPlanetCharacter> Selected;
    int32 PlayerId = -1, Life = 0;
    bool bCommandPage = false;
    FString TargetLabel, Notice, Argument = TEXT("1");
    FGHDebugBatch Pending;
    int32 Request = 0;
    TWeakPtr<FActiveTimerHandle> Timer;
    int32 FlagsMask = 0, HistoryCount = 0;
    TWeakObjectPtr<ULineBatchComponent> Lines;
    TSharedPtr<SGHDebugPlot> Speed, Frame, Ping;
    TSharedPtr<SGHDebugActionPlot> ActionPlot;
    GH::Animation::FPoseInput PoseInput;
    GH::Animation::FPoseTrace PoseTrace;
    bool bHasPose=false;
    void ObservePose(const AActor& Actor,const GH::Animation::FPoseInput& Input,const GH::Animation::FPoseTrace& Trace);
    void DescribePose(const UGHDebugTuning& Store);
    TArray<FVector> Positions;
    struct FTrail
    {
        int32 Encounter = 0;
        double LastSample = 0;
        TArray<FVector> Positions;
    };
    TMap<FObjectKey,FTrail> BeastTrails;
    TArray<FString> Events;
    int32 Guide = 0, Serial = 0;
    FVector Candidate = FVector::ZeroVector;
    double PreviewTime = -1;
    FString Summary, Activity, Details;
    bool ValidTarget() const;
    void CycleTarget();
    void Confirm();
    void Receipt(const FGHDebugReply& Reply);
    TSharedRef<SWidget> Commands();
    TSharedRef<SWidget> Metrics();
    EActiveTimerReturnType Sample(double, float);
    void Placement(const UWorld& World, int32 GuideId, const FVector& Position);
    void Draw(AGHPlanetCharacter& Pawn);
    void ClearDrawing();
};
