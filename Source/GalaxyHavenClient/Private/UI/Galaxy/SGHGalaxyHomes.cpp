#include "UI/Galaxy/SGHGalaxyMap.h"
#include "UI/GHUIStyle.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHPlayerSession.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SGHGalaxyMap::HomeOptions(const FString& Id)
{
    using namespace GH::UIStyle;
    using A = EGHHomeAction;
    const auto Stack = SNew(SVerticalBox);
    const auto Note = [&](const FString& Text, FLinearColor Tint = Light)
    {
        Stack->AddSlot().AutoHeight().Padding(0, 6)[Paragraph(Text, Tint)];
    };
    Stack->AddSlot().AutoHeight()[MakeCaption(FText::FromString(TEXT("私人家园  /  ") + Id), 18)];
    if (!Player.IsValid()) return Stack;
    const TWeakObjectPtr<UGHHomeComponent> Homes = Player->FindComponentByClass<UGHHomeComponent>();
    const auto* View = Homes.IsValid() ? Homes->Find(Id) : nullptr;
    const auto* Site = GetDefault<UGHPlanetCatalog>()->Find(Id);
    const bool bHub = GH::Planet::Role(*Player->GetWorld()) == EGHPlanetRole::Hub;
    if (!bHub) Note(TEXT("请返回中央主星办理租购、授权或转乘家园航班。"), Gold);
    if (!View || !Site)
    {
        if (bHub) Note(TEXT("正在同步家园报价…"));
        return Stack;
    }
    const auto Climate = [](const FString& Key) -> FString
    {
        if (Key == TEXT("Home")) return TEXT("湿润河谷");
        if (Key == TEXT("Arid")) return TEXT("干旱岩地");
        return Key;
    };
    const TCHAR* Access = View->Access == EGHHomeAccess::Builder ? TEXT("协作者") :
        View->Access == EGHHomeAccess::Visitor ? TEXT("访客") : TEXT("无权限");
    if (!View->bFree)
    {
        if (View->bSealPending)
        {
            Note(TEXT("租约已结束，专服正在保存封存状态，暂不可进入或回收。"), Alert);
            return Stack;
        }
        if (View->bFrozen)
            Note(TEXT("专服重启后无法确认剩余租期，家园已冻结。主人可退租，或等到期后回收。"), Alert);
        else if (!View->bExpired && !View->bCanVisit && (View->bOwner || View->Access != EGHHomeAccess::None))
        {
            Note(TEXT("家园暂不可用，恢复后可重新前往。"), Alert);
            return Stack;
        }
        if (!View->bOwner && !View->bCanVisit)
        {
            Note(View->bExpired ? TEXT("家园已封存，暂不可进入。") : TEXT("已签约，须获主人邀请才能前往。"));
            return Stack;
        }
        Note(Climate(View->TemplateId) + TEXT("    ·    ") + (View->bOwner ? TEXT("我的家园") : Access), Cyan);
        if (View->bExpired) Note(TEXT("租约已结束，家园已封存。"), Alert);
        else if (!View->Until) Note(TEXT("永久产权"));
        else Note(TEXT("到期  ") + FDateTime::FromUnixTimestamp(View->Until).ToString(TEXT("%Y-%m-%d %H:%M UTC")));
    }
    if (!View->bExpired && !View->bFrozen)
        Note(TEXT("访客仅参观，协作者可建造与拆除。私人箱子、生产设施和授权由主人管理。"), Muted);
    if (!bHub || (!View->bFree && !View->bOwner)) return Stack;

    const TWeakObjectPtr<UGHPlayerSession> Session = Player->FindComponentByClass<UGHPlayerSession>();
    Stack->AddSlot().AutoHeight().Padding(0, 4)
    [
        SNew(STextBlock).ColorAndOpacity(Gold).Text_Lambda([Session]
        {
            return Session.IsValid() ? FText::Format(INVTEXT("余额  {0} 星币"), Session->State().Wallet.Balance) : FText();
        })
    ];
    // 切换角色或报价时重建详情，旧确认不能转给新角色。
    const auto Choice = MakeShared<FString>();
    const auto Confirm = MakeShared<TOptional<A>>();
    const auto Offer = [&](A Command, const FString& Caption, bool bConfirm = false)
    {
        const auto Label = TAttribute<FText>::CreateLambda([Confirm, Command, Caption]
        {
            return FText::FromString(Confirm->IsSet() && Confirm->GetValue() == Command ? TEXT("确认") + Caption : Caption);
        });
        const auto Tag = FName(*(TEXT("Home") + StaticEnum<A>()->GetNameStringByValue(int64(Command))));
        const auto Button = ActionButton(Tag, Label, [Homes, Id, Actor = Viewer, Revision = View->Revision,
            Journal = JournalRevision, Session, Choice, Confirm, Command, bConfirm]
        {
            const auto* Current = Homes.IsValid() ? Homes->Find(Id) : nullptr;
            if (!Current || Current->Revision != Revision || !Actor.Resolve(Homes->GetOwner()) ||
                !Session.IsValid() || Journal != Session->State().Revision || Homes->IsWaiting())
                return FReply::Handled();
            if (bConfirm && (!Confirm->IsSet() || Confirm->GetValue() != Command)) *Confirm = Command;
            else
            {
                Confirm->Reset();
                Homes->Request(Actor, Id, Command, *Choice);
            }
            return FReply::Handled();
        });
        Button->SetEnabled(TAttribute<bool>::CreateLambda([Homes]
        {
            return Homes.IsValid() && !Homes->IsWaiting();
        }));
        Stack->AddSlot().AutoHeight().Padding(0, 3)[Button];
    };
    if (View->bFree)
    {
        Note(TEXT("选择地貌，签约后固定"), Cyan);
        *Choice = Site->Templates[0];
        const auto Row = SNew(SHorizontalBox);
        for (const auto& Key : Site->Templates)
        {
            const auto Label = TAttribute<FText>::CreateLambda([Choice, Key, Name = Climate(Key)]
            {
                return FText::FromString(*Choice == Key ? TEXT("✓ ") + Name : Name);
            });
            const auto ClimateButton = ActionButton(FName(*(TEXT("Climate") + Key)), Label, [Homes, Choice, Confirm, Key]
            {
                if (Homes.IsValid() && Homes->IsWaiting()) return FReply::Handled();
                *Choice = Key;
                Confirm->Reset();
                return FReply::Handled();
            });
            ClimateButton->SetEnabled(TAttribute<bool>::CreateLambda([Homes]
            {
                return Homes.IsValid() && !Homes->IsWaiting();
            }));
            Row->AddSlot().Padding(1, 0)[ClimateButton];
        }
        Stack->AddSlot().AutoHeight()[Row];
    }
    if (View->bExpired)
    {
        Note(Id + TEXT(" · 回收清单"), Cyan);
        Note(View->Manifest.IsEmpty() ? FString(TEXT("无待领物资和工单")) : View->Manifest);
        Note(TEXT("回收后将清空建筑和地形。主星服务站按 J 领取箱内物资，切换工位领取成品或退料。"), Gold);
        Offer(A::Recover, TEXT("回收家园并取回物资"), true);
    }
    else if (View->bFrozen) Offer(A::Release, TEXT("退租 · 不退还租金"), true);
    else if (View->bFree || View->Until)
    {
        Offer(View->bFree ? A::Rent : A::Renew, FString::Printf(TEXT("%s %d 天 · %d 星币"),
            View->bFree ? TEXT("租用") : TEXT("续租"), View->Days, View->Rent), true);
        Offer(A::Buy, FString::Printf(TEXT("买断 · %d 星币"), View->Price), true);
        if (!View->bFree) Offer(A::Release, TEXT("退租 · 不退还租金"), true);
    }
    if (View->bOwner && !View->bExpired && !View->bFrozen && !View->Peer.IsEmpty())
    {
        Note(View->Peer + TEXT("    ·    ") + Access, Cyan);
        if (View->Access != EGHHomeAccess::Visitor) Offer(A::Invite, TEXT("设为访客"));
        if (View->Access != EGHHomeAccess::Builder) Offer(A::Collaborate, TEXT("设为协作者"));
        if (View->Access != EGHHomeAccess::None) Offer(A::Revoke, TEXT("撤销访问权限"));
    }
    Stack->AddSlot().AutoHeight().Padding(0, 6)
    [
        SNew(STextBlock).ColorAndOpacity(Cyan).AutoWrapText(true)
            .Text_Lambda([Homes]{ return Homes.IsValid() ? Homes->Status() : FText(); })
    ];
    return Stack;
}
