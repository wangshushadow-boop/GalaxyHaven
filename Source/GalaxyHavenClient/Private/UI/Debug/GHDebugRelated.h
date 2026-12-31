#pragma once

#include "Debug/GHDebug.h"

class SWidget;

namespace GH::Debug
{
    // 用现有稳定键表达关联字段，仍由同一领域、同一时机的批次校验和提交。
    struct FRelated
    {
        TArray<P> Keys;
        FString Title;
        FString Summary;
        TArray<FVector2f> Points;
        bool Valid = true;
    };

    FRelated Related(const FString& Domain,TFunctionRef<double(P)> ReadValue);
    TSharedRef<SWidget> RelatedEditor(const FString& Domain, const FRelated& Description,
        TFunction<double(P)> ReadValue, TFunctionRef<TSharedRef<SWidget>(P)> Field);
}
