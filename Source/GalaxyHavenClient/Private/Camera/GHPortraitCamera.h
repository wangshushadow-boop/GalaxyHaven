#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

// 离屏取景不参与玩家视角切换，组件由当前展示的角色持有。
class FGHPortraitCamera
{
public:
    ~FGHPortraitCamera();
    bool IsValid() const { return Capture.IsValid(); }
    UTextureRenderTarget2D* Update(AActor* Subject, bool bRefresh);

private:
    TWeakObjectPtr<USceneCaptureComponent2D> Capture;
};
