#pragma once

#include "Widgets/SWidget.h"

struct FGHBagSlot;

namespace GH::Pack
{
    // 普通背包和建材仓共用格子、拖拽图标与数量操作，库存版本和提交由各自入口校验。
    const FSlateBrush* Card(bool bSelected = false);
    void MoveDragIcon(const SWidget& Layer, SWidget& Icon, FVector2D Point);
    // 提供输入框标签时同时显示精确输入和滑条，紧凑菜单只显示当前值和快捷按钮。
    TSharedRef<SWidget> QuantityPicker(const FGHBagSlot& Stack, TAttribute<int32> Current,
        TFunction<void(int32)> Changed, FName InputTag = NAME_None);
}
