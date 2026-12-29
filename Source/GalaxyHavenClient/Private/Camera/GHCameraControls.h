#pragma once

#include "CoreMinimal.h"

// 环视依赖 Slate 捕获，临时转镜只持续到松键或中断。
class FGHCameraControls
{
public:
    bool IsLook(bool bCaptured) const { return bCaptured && !bOrbiting; }
    bool IsOrbiting() const { return bOrbiting; }
    void Orbit() { bOrbiting = true; }
    void Reset() { bOrbiting = false; }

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
    bool bOrbiting = false;
    bool bResumeLook = false;
    bool bMenuLook = false;
    bool bInitialCursor = false;
};
