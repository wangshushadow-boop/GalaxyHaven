#pragma once

#include "CoreMinimal.h"

// 记录本地视图捕获的用途。是否真正持有鼠标仍以 Slate 为准。
class FGHCameraControls
{
public:
    bool IsLook(bool bCaptured) const { return bCaptured && Mode == EMode::Idle; }
    bool IsOrbiting() const { return Mode == EMode::Orbit || IsBuildDrag(); }
    bool IsBuildDrag() const { return IsPanning() || IsFlying(); }
    bool IsPanning() const { return Mode == EMode::Pan; }
    bool IsFlying() const { return Mode == EMode::Fly; }
    bool IsPressed() const { return Mode == EMode::Press || IsDragging(); }
    bool IsDragging() const { return Mode == EMode::Drag; }
    bool CanClick(double DistanceSquared) const { return Mode == EMode::Press && DistanceSquared <= ClickToleranceSquared; }
    void Press() { Mode = EMode::Press; }
    void Orbit() { Mode = EMode::Orbit; }
    void Move(double DistanceSquared) { if (DistanceSquared > ClickToleranceSquared) CancelClick(); }
    void CancelClick() { if (IsPressed()) Mode = EMode::Drag; }
    void Reset() { Mode = EMode::Idle; }

    void BeginDrag(bool bPan, bool bLook, double Threshold);
    bool MoveDrag(FVector2D& Delta);
    void MarkMoved() { if (IsBuildDrag()) Drag.bMoved = true; }

    // 面板、设置和临时切镜可相互嵌套，分别记录进入前的环视选择。
    void RememberLook(bool bLook) { bResumeLook = bLook; }
    bool ResumeLook() const { return bResumeLook; }
    void OpenSettings(bool bLook, bool bCursor)
    {
        bMenuLook = bLook;
        bInitialCursor = bCursor;
    }
    bool ResumeSettings(bool bCursor) const { return bCursor == bInitialCursor ? bMenuLook : !bCursor; }

private:
    friend class FGHCamera;
    static constexpr double ClickToleranceSquared = 16.;
    enum class EMode { Idle, Press, Drag, Orbit, Pan, Fly };
    EMode Mode = EMode::Idle;
    struct FDrag
    {
        bool bLook = false;
        bool bMoved = false;
        FVector2D Travel = FVector2D::ZeroVector;
        double ThresholdSquared = 0.;
        double PressedAt = 0.;
    } Drag;
    bool bResumeLook = false;
    bool bMenuLook = false;
    bool bInitialCursor = false;
};
