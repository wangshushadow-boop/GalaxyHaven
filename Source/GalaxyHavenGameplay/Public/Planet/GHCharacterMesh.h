#pragma once

#include "Components/SkeletalMeshComponent.h"
#include "GHCharacterMesh.generated.h"

// 客户端在动画求值结束、交换渲染缓冲区前叠加姿态。专用服不绑定外观逻辑。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHCharacterMesh : public USkeletalMeshComponent
{
    GENERATED_BODY()
public:
    DECLARE_DELEGATE_TwoParams(FAdjustPose, USkeletalMeshComponent&, TArray<FTransform>&);
    FAdjustPose AdjustPose;

    virtual void FinalizeBoneTransform() override
    {
        if (bNeedToFlipSpaceBaseBuffers && AdjustPose.IsBound())
            AdjustPose.Execute(*this, GetEditableComponentSpaceTransforms());
        Super::FinalizeBoneTransform();
    }
};
