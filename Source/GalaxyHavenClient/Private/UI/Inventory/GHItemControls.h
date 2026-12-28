#pragma once

#include "Input/Reply.h"
#include "Widgets/SWidget.h"

namespace GH::Pack
{
    // 普通背包和建材仓共用格子、拖拽图标与数量操作，库存版本和提交由各自入口校验。
    const FSlateBrush* Card(bool bSelected = false);
    void MoveDragIcon(const SWidget& Layer, SWidget& Icon, FVector2D Point);
    TSharedRef<SWidget> QuantityButtons(int32 Count, TAttribute<int32> Current, TFunction<FReply(int64)> Select);
}
