#pragma once

#include "Building/GHBuildRequest.h"
#include "Planet/GHPlanetInput.h"

namespace GH::Planet
{
    // 背包与营地互斥，但都能暂时盖住正在使用的施工工具。
    // 蓝图的浏览、编辑、选区等子模式只由蓝图面板持有。
    class FSurfaceInteraction
    {
    public:
        enum class EPanel { None, Bag, Camp };

        bool BagOpen() const { return Panel == EPanel::Bag; }
        bool CampOpen() const { return Panel == EPanel::Camp; }
        bool PanelOpen() const { return Panel != EPanel::None; }
        bool Building() const { return Tool.IsSet(); }
        bool Placing() const { return Tool && *Tool == EGHBuildAction::Place; }
        bool UsingTool() const { return Building() && !PanelOpen(); }
        bool UsingStrokeTool() const
        {
            return UsingTool() && (Placing() || *Tool == EGHBuildAction::Block ||
                *Tool == EGHBuildAction::Shorten || *Tool == EGHBuildAction::Dismantle);
        }
        // Action 仅提供操作类型，是否正在放置用 Placing() 判断。
        EGHBuildAction Action() const { return Tool ? *Tool : EGHBuildAction::Place; }
        void SetTool(TOptional<EGHBuildAction> Next) { Tool = Next; }

        EBindingContext Bindings(bool bBlueprint) const
        {
            if (BagOpen()) return EBindingContext::Bag;
            return Building() || bBlueprint ? EBindingContext::Tool : EBindingContext::World;
        }

        // 开包后鼠标交给背包，镜头和松手后待发的攻击继续使用开包前的视角。
        bool UsesLookCamera(bool bLook) const { return BagOpen() ? bResumeLook : bLook; }
        void RememberLook(bool bLook) { if (!PanelOpen()) bResumeLook = bLook; }
        void OpenPanel(EPanel Next, bool bLook)
        {
            RememberLook(bLook);
            Panel = Next;
        }
        bool ClosePanel()
        {
            Panel = EPanel::None;
            return bResumeLook;
        }

        // 蓝图接管普通建造工具。切换蓝图子模式不覆盖最初的镜头选择。
        bool SwitchBlueprint(bool bRestoreLook)
        {
            Tool.Reset();
            const bool bLook = ClosePanel();
            return bRestoreLook && bLook;
        }

        void OpenSettings(bool bLook, bool bCursor)
        {
            bMenuLook = bLook;
            bInitialCursor = bCursor;
        }
        bool ResumeSettings(bool bCursor) const { return bCursor == bInitialCursor ? bMenuLook : !bCursor; }

    private:
        EPanel Panel = EPanel::None;
        TOptional<EGHBuildAction> Tool;
        bool bResumeLook = false;
        bool bMenuLook = false;
        bool bInitialCursor = false;
    };
}
