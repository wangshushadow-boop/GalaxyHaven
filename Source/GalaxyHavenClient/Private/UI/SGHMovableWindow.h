#pragma once

#include "Framework/SlateDelegates.h"
#include "Settings/GHOptionTypes.h"
#include "Widgets/SCompoundWidget.h"

class UGHPlayerSettings;

// 占满可用区域，只有窗口实体参与命中。标题栏子控件优先处理输入。
class SGHMovableWindow final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHMovableWindow)
        : _Anchor(.5,.5), _Inset(8), _VerticalSlack(0), _TitleHeight(43), _BlockClicks(false) {}
        SLATE_DEFAULT_SLOT(FArguments, Content)
        SLATE_ARGUMENT(FVector2D, Anchor)
        SLATE_ARGUMENT(FMargin, Inset)
        SLATE_ARGUMENT(float, VerticalSlack)
        SLATE_ARGUMENT(float, TitleHeight)
        SLATE_ARGUMENT(bool, BlockClicks)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, UGHPlayerSettings* InSettings, FName InId);
    bool Contains(FVector2D Screen) const;
    static TSharedRef<SWidget> TitleBar(const TSharedRef<SWidget>& Content, FOnClicked Close,
        FName CloseTag = NAME_None, const FText& CloseLabel = INVTEXT("×"));

private:
    using FLayout = GH::Options::FWindowLayout;
    void OnArrangeChildren(const FGeometry&, FArrangedChildren&) const override;
    FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override;
    FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
    FReply OnMouseButtonDoubleClick(const FGeometry&, const FPointerEvent&) override;
    FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
    FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
    void OnMouseCaptureLost(const FCaptureLostEvent&) override;

    enum class EHandle { None, Title, Corner };
    EHandle HandleAt(FVector2D Screen) const;
    FLayout Layout() const;
    void Drag(const FGeometry& Geo, FVector2D Screen);

    TWeakObjectPtr<UGHPlayerSettings> Settings;
    FName Id;
    FMargin Inset;
    float VerticalSlack = 0;
    float TitleHeight = 0;
    bool bBlockClicks = false;
    FLayout Default, Start, Pending;
    EHandle Handle = EHandle::None;
    FVector2D Press;
};
