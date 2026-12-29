#pragma once

#include "Input/Reply.h"

class APlayerController;
class SWidget;

namespace GH::UI
{
    // 左右键留给面板的点击、拖放和取消，其余鼠标键仍可触发快捷操作。
    inline bool IsPanelClick(FKey Button)
    {
        return Button == EKeys::LeftMouseButton || Button == EKeys::RightMouseButton;
    }

    // 切到普通界面时归还光标。恢复环视仍由地表的 SetViewCapture 处理。
    inline FReply FocusPanel(const TSharedRef<SWidget>& Target)
    {
        return FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock().SetUserFocus(Target);
    }

    // 仅用于没有 Slate 事件可返回回复的切换，例如自动降落或快照更新。
    void ApplyReply(APlayerController* Player, const TSharedRef<SWidget>& Source, const FReply& Reply);
}
