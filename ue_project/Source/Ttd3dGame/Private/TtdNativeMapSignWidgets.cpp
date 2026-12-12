#include "TtdHudWidget.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/Parse.h"
#include "Styling/CoreStyle.h"
#include "TtdGameWorldActor.h"
#include "TtdPlayerController.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace
{
    const FText& MapSignColourName(uint8 Index)
    {
        static const FText Colours[] = {
            NSLOCTEXT("TtdMapSignColour", "DarkBlue", "Dark blue"), NSLOCTEXT("TtdMapSignColour", "PaleGreen", "Pale green"),
            NSLOCTEXT("TtdMapSignColour", "Pink", "Pink"), NSLOCTEXT("TtdMapSignColour", "Yellow", "Yellow"),
            NSLOCTEXT("TtdMapSignColour", "Red", "Red"), NSLOCTEXT("TtdMapSignColour", "LightBlue", "Light blue"),
            NSLOCTEXT("TtdMapSignColour", "Green", "Green"), NSLOCTEXT("TtdMapSignColour", "DarkGreen", "Dark green"),
            NSLOCTEXT("TtdMapSignColour", "Blue", "Blue"), NSLOCTEXT("TtdMapSignColour", "Cream", "Cream"),
            NSLOCTEXT("TtdMapSignColour", "Mauve", "Mauve"), NSLOCTEXT("TtdMapSignColour", "Purple", "Purple"),
            NSLOCTEXT("TtdMapSignColour", "Orange", "Orange"), NSLOCTEXT("TtdMapSignColour", "Brown", "Brown"),
            NSLOCTEXT("TtdMapSignColour", "Grey", "Grey"), NSLOCTEXT("TtdMapSignColour", "White", "White"),
            NSLOCTEXT("TtdMapSignColour", "Keep", "Keep current colour"),
        };
        return Colours[FMath::Min<int32>(Index, UE_ARRAY_COUNT(Colours) - 1)];
    }

    const Ttd3dBridge::MapSignRecord* FindMapSign(const ATtdPlayerController* PC, uint32 SignId)
    {
        const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
        return World ? World->GetNativeMapSigns().FindByPredicate([SignId](const auto& Sign) { return Sign.id == SignId; }) : nullptr;
    }
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeMapSignList()
{
    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const ATtdPlayerController* PC = OwnerController.Get();
            return PC && PC->bShowNativeMapSignList ? GetNativeHudVisibility() : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(0.035f, 0.055f, 0.075f, 0.96f))
        .Padding(8.0f)
        [
            SNew(SBox).WidthOverride(340.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                    [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "ListTitle", "Sign list")) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this]()
                        {
                            const ATtdPlayerController* PC = OwnerController.Get();
                            const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
                            return World && World->CanPlaceNativeMapSign();
                        })
                        .OnClicked_Lambda([this]()
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get())
                            {
                                PC->SetToolMode(ETtdToolMode::PlaceMapSign);
                                PC->bShowNativeMapSignList = false;
                                PC->bShowNativeMapWindow = false;
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "Place", "Place sign")) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]()
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowNativeMapSignList = false;
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "Close", "Close")) ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                    [
                        SNew(SEditableTextBox)
                        .HintText(NSLOCTEXT("TtdMapSigns", "Filter", "Filter signs"))
                        .OnTextChanged_Lambda([this](const FText& Text)
                        {
                            NativeMapSignFilter = Text.ToString();
                            RefreshNativeMapSignList();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]() { return bNativeMapSignMatchCase ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                        .OnCheckStateChanged_Lambda([this](ECheckBoxState State)
                        {
                            bNativeMapSignMatchCase = State == ECheckBoxState::Checked;
                            RefreshNativeMapSignList();
                        })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "MatchCase", "Match case")) ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox).HeightOverride(238.0f)
                    [
                        SAssignNew(NativeMapSignListView, SListView<TSharedPtr<uint32>>)
                        .ListItemsSource(&NativeMapSignListItems)
                        .SelectionMode(ESelectionMode::None)
                        .OnGenerateRow_Lambda([this](TSharedPtr<uint32> Id, const TSharedRef<STableViewBase>& Table)
                            -> TSharedRef<ITableRow>
                        {
                            const uint32 SignId = *Id;
                            const auto* Sign = FindMapSign(OwnerController.Get(), SignId);
                            const FText Label = Sign ? FText::FromString(UTF8_TO_TCHAR(Sign->name)) : FText();
                            const bool bEditable = Sign && (Sign->flags & Ttd3dBridge::MAP_SIGN_EDITABLE) != 0;
                            return SNew(STableRow<TSharedPtr<uint32>>, Table)
                            [
                                SNew(SHorizontalBox)
                                + SHorizontalBox::Slot().FillWidth(1.0f)
                                [
                                    SNew(SButton)
                                    .HAlign(HAlign_Left)
                                    .OnClicked_Lambda([this, SignId]()
                                    {
                                        ATtdPlayerController* PC = OwnerController.Get();
                                        if (const auto* Row = FindMapSign(PC, SignId))
                                        {
                                            constexpr int32 Units = Ttd3dBridge::WORLD_UNITS_PER_TILE;
                                            PC->JumpCameraToTile({Row->x / Units, Row->y / Units, 0});
                                        }
                                        return FReply::Handled();
                                    })
                                    [ SNew(STextBlock).Text(Label) ]
                                ]
                                + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
                                [
                                    SNew(SButton)
                                    .Visibility(bEditable ? EVisibility::Visible : EVisibility::Collapsed)
                                    .OnClicked_Lambda([this, SignId]()
                                    {
                                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenNativeMapSignEditor(SignId);
                                        return FReply::Handled();
                                    })
                                    [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "Edit", "Edit")) ]
                                ]
                            ];
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                [
                    SNew(STextBlock).Text_Lambda([this]()
                    {
                        const ATtdPlayerController* PC = OwnerController.Get();
                        const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
                        if (!World || World->GetNativeMapSignRevision() == 0)
                            return NSLOCTEXT("TtdMapSigns", "Loading", "Loading signs...");
                        return FText::Format(NSLOCTEXT("TtdMapSigns", "Count", "{0} signs"), FText::AsNumber(NativeMapSignListItems.Num()));
                    })
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeMapSignEditor()
{
    const auto CanApply = [this]()
    {
        const ATtdPlayerController* PC = OwnerController.Get();
        const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
        return World && World->CanPlaceNativeMapSign() && !World->IsNativeMapSignCommandPending();
    };

    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const ATtdPlayerController* PC = OwnerController.Get();
            return PC && PC->OpenNativeMapSignId != Ttd3dBridge::MAP_SIGN_NONE
                ? GetNativeHudVisibility() : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(0.035f, 0.055f, 0.075f, 0.98f))
        .Padding(10.0f)
        [
            SNew(SBox).WidthOverride(350.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "EditTitle", "Edit sign")) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f)
                [
                    SAssignNew(NativeMapSignNameBox, SEditableTextBox)
                    .SelectAllTextWhenFocused(true)
                    .Text_Lambda([this]()
                    {
                        const ATtdPlayerController* PC = OwnerController.Get();
                        return PC ? FText::FromString(PC->NativeMapSignEditName) : FText();
                    })
                    .OnTextChanged_Lambda([this](const FText& Text)
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->NativeMapSignEditName = Text.ToString();
                    })
                    .OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Commit)
                    {
                        if (Commit == ETextCommit::OnEnter) ApplyNativeMapSignEdit(false);
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SComboButton)
                    .Visibility_Lambda([this]()
                    {
                        const ATtdPlayerController* PC = OwnerController.Get();
                        const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
                        return World && World->GetNativeOpenTTDSnapshot().NativeGameMode == 2
                            ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .IsEnabled_Lambda(CanApply)
                    .OnGetMenuContent_Lambda([this]()
                    {
                        FMenuBuilder Menu(true, nullptr);
                        for (uint8 Index = 0; Index <= 16; ++Index)
                        {
                            Menu.AddMenuEntry(MapSignColourName(Index), FText(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this, Index]()
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                    PC->NativeMapSignEditColour = Index < 16 ? Index : UINT8_MAX;
                            })));
                        }
                        return Menu.MakeWidget();
                    })
                    .ButtonContent()
                    [
                        SNew(STextBlock).Text_Lambda([this]()
                        {
                            const ATtdPlayerController* PC = OwnerController.Get();
                            const auto* Sign = PC ? FindMapSign(PC, PC->OpenNativeMapSignId) : nullptr;
                            const uint8 Colour = PC && PC->NativeMapSignEditColour != UINT8_MAX
                                ? PC->NativeMapSignEditColour : (Sign ? Sign->colour : UINT8_MAX);
                            return MapSignColourName(Colour);
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(SButton).IsEnabled_Lambda(CanApply).OnClicked_Lambda([this]() { return ApplyNativeMapSignEdit(false); })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "Apply", "Apply")) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(SButton).IsEnabled_Lambda(CanApply).OnClicked_Lambda([this]() { return ApplyNativeMapSignEdit(true); })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "Delete", "Delete")) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]()
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get()) PC->CloseNativeMapSignEditor();
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "Cancel", "Cancel")) ]
                    ]
                ]
            ]
        ];
}

void STtdHudWidget::UpdateNativeMapSignWidgets()
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !World || !PC->bShowNativeMapSignList)
        FilteredNativeMapSignRevision = UINT32_MAX;
    else if (FilteredNativeMapSignRevision != World->GetNativeMapSignRevision())
        RefreshNativeMapSignList();

    const uint32 SignId = PC ? PC->OpenNativeMapSignId : Ttd3dBridge::MAP_SIGN_NONE;
    if (SignId != FocusedNativeMapSignId && !bShowQuitConfirmation &&
        NativeMapSignNameBox.IsValid() && FSlateApplication::IsInitialized())
    {
        if (SignId != Ttd3dBridge::MAP_SIGN_NONE)
        {
            FSlateApplication::Get().SetKeyboardFocus(NativeMapSignNameBox.ToSharedRef(), EFocusCause::SetDirectly);
        }
        else if (NativeMapSignNameBox->HasAnyUserFocusOrFocusedDescendants())
        {
            FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::SetDirectly);
        }
        FocusedNativeMapSignId = SignId;
    }
}

void STtdHudWidget::RefreshNativeMapSignList()
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
    if (!World || !NativeMapSignListView.IsValid()) return;

    TArray<FString> Terms;
    const TCHAR* Remaining = *NativeMapSignFilter;
    FString Term;
    while (FParse::Token(Remaining, Term, false))
    {
        if (!Term.IsEmpty()) Terms.Add(Term);
    }
    const ESearchCase::Type SearchCase = bNativeMapSignMatchCase ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase;
    const bool bEditor = World->GetNativeOpenTTDSnapshot().NativeGameMode == 2;

    NativeMapSignListItems.Reset();
    for (const auto& Sign : World->GetNativeMapSigns())
    {
        if (!bEditor && (Sign.flags & Ttd3dBridge::MAP_SIGN_DEITY) != 0) continue;
        const FString Name(UTF8_TO_TCHAR(Sign.name));
        if (Terms.ContainsByPredicate([&Name, SearchCase](const FString& Word) { return !Name.Contains(Word, SearchCase); })) continue;
        NativeMapSignListItems.Add(MakeShared<uint32>(Sign.id));
    }
    FilteredNativeMapSignRevision = World->GetNativeMapSignRevision();
    NativeMapSignListView->RequestListRefresh();
}

FReply STtdHudWidget::ApplyNativeMapSignEdit(bool bDelete)
{
    ATtdPlayerController* PC = OwnerController.Get();
    ATtdGameWorldActor* World = PC ? PC->GetWorldActor() : nullptr;
    if (World && PC->OpenNativeMapSignId != Ttd3dBridge::MAP_SIGN_NONE)
    {
        World->RequestRenameNativeMapSign(PC->OpenNativeMapSignId, PC->NativeMapSignEditRevision,
            bDelete ? FString() : PC->NativeMapSignEditName, PC->NativeMapSignEditColour);
    }
    return FReply::Handled();
}
