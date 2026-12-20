#include "TtdHudWidget.h"
#include "TtdHudIcons.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/Crc.h"
#include "Rendering/DrawElementTypes.h"
#include "Rendering/DrawElements.h"
#include "Rendering/RenderingCommon.h"
#include "Rendering/SlateRenderer.h"

#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Styling/CoreStyle.h"
#include "TtdCameraPawn.h"
#include "TtdGameWorldActor.h"
#include "TtdNativeHudVisibility.h"
#include "TtdNativeFleetRows.h"
#include "TtdNativeSpeedText.h"
#include "TtdPlayerController.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Containers/StringConv.h"
#include "presentation_3d/NativeFleetSort.hpp"
#include "presentation_3d/NativeHeightmapOptions.hpp"
#include "presentation_3d/NativeHudLayout.hpp"

#include <cstring>

namespace
{
    constexpr float NativeTransparencyScreenPadding = 12.0f;

    TSharedRef<SWidget> MakeTtdFramedHeader(ETtdHudIcon Icon, const FString& Title, FOnClicked OnClose)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
            [ SNew(STtdIconGlyph).Icon(Icon).Size(18.0f) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [
                SNew(STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
                .ColorAndOpacity(FLinearColor(0.84f, 0.92f, 1.0f))
                .Text(FText::FromString(Title))
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SButton)
                .ButtonColorAndOpacity(FLinearColor(0.45f, 0.18f, 0.20f, 1.0f))
                .OnClicked(OnClose)
                [ SNew(STextBlock).Text(FText::FromString(TEXT("×"))) ]
            ];
    }

    TSharedRef<SWidget> MakeTtdVehicleStatusBadge(TWeakObjectPtr<ATtdPlayerController> OwnerPC, TFunction<int32()> SelectedVehicleId)
    {
        const auto GetId = MakeShared<TFunction<int32()>>(MoveTemp(SelectedVehicleId));
        const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
        return SNew(SHorizontalBox)
            .Visibility_Lambda([OwnerPC, GetId]()
            {
                const int32 Id = (*GetId)();
                const auto* PC = OwnerPC.Get();
                return PC && Id >= 0 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush)
                .BorderBackgroundColor_Lambda([OwnerPC, GetId]()
                {
                    const int32 Id = (*GetId)();
                    const auto* PC = OwnerPC.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA || Id < 0) return FLinearColor(0.25f, 0.28f, 0.34f, 0.95f);
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [Id](const auto& X) { return X.id == static_cast<uint32>(Id); });
                    if (!D) return FLinearColor(0.25f, 0.28f, 0.34f, 0.95f);
                    const uint32 RelPct = ttd3d::presentation::NativeReliabilityToPercent(D->reliability);
                    if ((D->state_flags & 0x04) != 0 || RelPct < 50u)
                        return FLinearColor(0.66f, 0.18f, 0.18f, 0.96f); // Coral red: crashed / low reliability
                    if ((D->state_flags & 0x10) != 0 || (D->state_flags & 0x01) != 0)
                        return FLinearColor(0.62f, 0.44f, 0.12f, 0.96f); // Amber: stopped / in depot
                    return FLinearColor(0.14f, 0.52f, 0.28f, 0.96f);     // Emerald green: running
                })
                .Padding(FMargin(6.0f, 2.0f))
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
                    .ColorAndOpacity(FLinearColor(0.98f, 0.99f, 1.0f))
                    .Text_Lambda([OwnerPC, GetId]()
                    {
                        const int32 Id = (*GetId)();
                        const auto* PC = OwnerPC.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!WA || Id < 0) return FText::GetEmpty();
                        const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                            [Id](const auto& X) { return X.id == static_cast<uint32>(Id); });
                        if (!D) return FText::FromString(TEXT("STATUS: LOADING"));
                        const uint32 RelPct = ttd3d::presentation::NativeReliabilityToPercent(D->reliability);
                        if ((D->state_flags & 0x04) != 0) return FText::FromString(TEXT("CRASHED"));
                        if ((D->state_flags & 0x10) != 0) return FText::FromString(FString::Printf(TEXT("IN DEPOT · %u%% REL"), RelPct));
                        if ((D->state_flags & 0x01) != 0) return FText::FromString(FString::Printf(TEXT("STOPPED · %u%% REL"), RelPct));
                        if (RelPct < 50u) return FText::FromString(FString::Printf(TEXT("LOW RELIABILITY · %u%%"), RelPct));
                        return FText::FromString(FString::Printf(TEXT("RUNNING · %u%% REL"), RelPct));
                    })
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f, 0.0f, 0.0f)
            [
                SNew(SButton)
                .ToolTipText(FText::FromString(TEXT("Follow selected vehicle with the camera (pan or Esc to stop following)")))
                .ButtonColorAndOpacity_Lambda([OwnerPC, GetId]()
                {
                    const int32 Id = (*GetId)();
                    const auto* PC = OwnerPC.Get();
                    return (PC && Id >= 0 && PC->GetFollowNativeVehicleId() == Id)
                        ? FLinearColor(0.16f, 0.56f, 0.78f, 0.96f)
                        : FLinearColor(0.18f, 0.22f, 0.28f, 0.96f);
                })
                .OnClicked_Lambda([OwnerPC, GetId]()
                {
                    const int32 Id = (*GetId)();
                    if (auto* PC = OwnerPC.Get(); PC && Id >= 0)
                    {
                        if (PC->GetFollowNativeVehicleId() == Id)
                        {
                            PC->ClearFollowNativeVehicle();
                        }
                        else
                        {
                            PC->SetFollowNativeVehicle(Id);
                        }
                    }
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
                    .ColorAndOpacity(FLinearColor(0.96f, 0.98f, 1.0f))
                    .Text_Lambda([OwnerPC, GetId]()
                    {
                        const int32 Id = (*GetId)();
                        const auto* PC = OwnerPC.Get();
                        return FText::FromString((PC && Id >= 0 && PC->GetFollowNativeVehicleId() == Id)
                            ? TEXT("Following")
                            : TEXT("Follow"));
                    })
                ]
            ];
    }

    ETtdHudIcon ResolveNativeFleetRowIcon(const FTtdOpenTTDRegionSnapshot& Snap, const Ttd3dBridge::VehicleRecord& V, uint8 VehicleType)
    {
        const auto* Eng = Snap.Engines.FindByPredicate([&V](const Ttd3dBridge::EngineRecord& E) { return E.id == V.engine_id; });
        if (VehicleType == 0)
        {
            const bool bIsWagon = (V.role_flags & 0x01) == 0 || (Eng && (Eng->flags & 0x01) != 0);
            if (bIsWagon)
            {
                if (V.cargo_type == 0 || V.cargo_type == 2) return ETtdHudIcon::VehCoach;
                if (V.cargo_type == 3) return ETtdHudIcon::VehTanker;
                return ETtdHudIcon::VehFreight;
            }
            const uint8 EngineClass = Eng ? Eng->reserved[0] : V.reserved;
            if (EngineClass == 0) return ETtdHudIcon::VehSteam;
            if (EngineClass == 1) return ETtdHudIcon::VehDiesel;
            return ETtdHudIcon::VehElectric;
        }
        if (VehicleType == 1)
        {
            if (Eng)
            {
                const uint8 Rt = Eng->reserved[1];
                const auto* RtRec = Snap.RoadTypes.FindByPredicate([Rt](const Ttd3dBridge::RoadTypeRecord& R) { return R.type == Rt; });
                if (RtRec && (RtRec->flags & 0x04) != 0) return ETtdHudIcon::VehTram;
            }
            return (V.role_flags & 0x04) != 0 ? ETtdHudIcon::VehBus : ETtdHudIcon::VehTruck;
        }
        if (VehicleType == 2) return ETtdHudIcon::VehShip;
        return (Eng && Eng->max_speed >= 550u) ? ETtdHudIcon::VehJet : ETtdHudIcon::VehPropPlane;
    }

    FString LookupNativeEngineDisplayName(const FTtdOpenTTDRegionSnapshot& Snap, uint16 EngineId)
    {
        if (const auto* Eng = Snap.Engines.FindByPredicate([EngineId](const Ttd3dBridge::EngineRecord& E) { return E.id == EngineId; }))
        {
            if (Eng->name[0] != '\0') return FString(UTF8_TO_TCHAR(Eng->name));
        }
        return FString::Printf(TEXT("Model #%u"), EngineId);
    }

    FString LookupNativeVehicleDisplayName(const FTtdOpenTTDRegionSnapshot& Snap, uint32 PrimaryId, const TCHAR* FallbackPrefix)
    {
        if (const auto* Detail = Snap.VehicleDetails.FindByPredicate([PrimaryId](const Ttd3dBridge::VehicleDetailRecord& D) { return D.id == PrimaryId; }))
        {
            if (Detail->name[0] != '\0') return FString(UTF8_TO_TCHAR(Detail->name));
            if (Detail->display_name[0] != '\0') return FString(UTF8_TO_TCHAR(Detail->display_name));
            if (Detail->unit_number > 0) return FString::Printf(TEXT("%s %u"), FallbackPrefix, Detail->unit_number);
        }
        return FString::Printf(TEXT("%s #%u"), FallbackPrefix, PrimaryId);
    }

    FLinearColor ResolveNativeFleetStatusDotColor(const FTtdOpenTTDRegionSnapshot& Snap, uint32 PrimaryId, bool bFreeWagon)
    {
        if (bFreeWagon) return FLinearColor(0.55f, 0.65f, 0.78f, 1.0f);
        const auto* D = Snap.VehicleDetails.FindByPredicate([PrimaryId](const Ttd3dBridge::VehicleDetailRecord& X) { return X.id == PrimaryId; });
        if (!D) return FLinearColor(0.48f, 0.54f, 0.62f, 1.0f);
        const uint32 RelPct = ttd3d::presentation::NativeReliabilityToPercent(D->reliability);
        if ((D->state_flags & 0x04) != 0 || RelPct < 50u) return FLinearColor(0.92f, 0.30f, 0.28f, 1.0f);
        if ((D->state_flags & 0x10) != 0 || (D->state_flags & 0x01) != 0) return FLinearColor(0.94f, 0.72f, 0.20f, 1.0f);
        return FLinearColor(0.24f, 0.84f, 0.46f, 1.0f);
    }

    FString FormatNativeFleetRowText(const FTtdOpenTTDRegionSnapshot& Snap, const Ttd3dBridge::VehicleRecord& V, uint8 VehicleType)
    {
        const FString EngineName = LookupNativeEngineDisplayName(Snap, V.engine_id);
        if (VehicleType == 0 && (V.role_flags & 0x08) != 0)
        {
            return FString::Printf(TEXT("Free Wagon #%u · %s"), V.id, *EngineName);
        }
        if (VehicleType == 0 && (V.role_flags & 0x01) == 0)
        {
            const FString HeadName = LookupNativeVehicleDisplayName(Snap, V.consist_head_id, TEXT("Train"));
            return FString::Printf(TEXT("Car #%u (%s) · %s"), V.id, *HeadName, *EngineName);
        }
        const TCHAR* Kind = VehicleType == 0 ? TEXT("Train") : VehicleType == 1 ? TEXT("Road Vehicle") : VehicleType == 2 ? TEXT("Ship") : TEXT("Aircraft");
        const uint32 PrimaryId = VehicleType == 0 ? V.consist_head_id : V.id;
        const FString VehName = LookupNativeVehicleDisplayName(Snap, PrimaryId, Kind);
        if (VehicleType == 0)
        {
            int32 CarCount = 0;
            for (const auto& Part : Snap.TrainFleetVehicles)
            {
                if (Part.consist_head_id == PrimaryId) ++CarCount;
            }
            if (CarCount > 1)
            {
                return FString::Printf(TEXT("%s · %s (%d cars) · %s"), *VehName, *EngineName, CarCount, *TtdNativeSpeedText(V.display_speed_text));
            }
        }
        return FString::Printf(TEXT("%s · %s · %s"), *VehName, *EngineName, *TtdNativeSpeedText(V.display_speed_text));
    }

    class STtdFinanceChart : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(STtdFinanceChart) {}
            SLATE_ARGUMENT(TWeakObjectPtr<ATtdPlayerController>, OwnerController)
        SLATE_END_ARGS()

        void Construct(const FArguments& InArgs)
        {
            OwnerPC = InArgs._OwnerController;
        }

        virtual FVector2D ComputeDesiredSize(float /*LayoutScaleMultiplier*/) const override
        {
            return FVector2D(360.0f, 110.0f);
        }

        virtual int32 OnPaint(
            const FPaintArgs& /*Args*/,
            const FGeometry& AllottedGeometry,
            const FSlateRect& /*MyCullingRect*/,
            FSlateWindowElementList& OutDrawElements,
            int32 LayerId,
            const FWidgetStyle& /*InWidgetStyle*/,
            bool /*bParentEnabled*/) const override
        {
            const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
            const FVector2D Size = AllottedGeometry.GetLocalSize();
            if (Size.X < 60.0f || Size.Y < 40.0f) return LayerId;

            // Dark recessed chart background
            FSlateDrawElement::MakeBox(
                OutDrawElements, LayerId,
                AllottedGeometry.ToPaintGeometry(),
                WhiteBrush, ESlateDrawEffect::None,
                FLinearColor(0.03f, 0.05f, 0.08f, 0.94f));

            const FSlateFontInfo SmallFont = FCoreStyle::GetDefaultFontStyle("Mono", 8);
            const float PadLeft = 10.0f;
            const float PadRight = 10.0f;
            const float PadTop = 18.0f;
            const float PadBottom = 18.0f;
            const float PlotW = FMath::Max(20.0f, Size.X - PadLeft - PadRight);
            const float PlotH = FMath::Max(20.0f, Size.Y - PadTop - PadBottom);
            const float BaseY = PadTop + PlotH * 0.72f;

            // Legend header
            FSlateDrawElement::MakeText(
                OutDrawElements, LayerId + 1,
                AllottedGeometry.ToPaintGeometry(FVector2f(Size.X, 14.0f), FSlateLayoutTransform(FVector2f(PadLeft, 3.0f))),
                FText::FromString(TEXT("3-Year Chart:  Rev (Green)  Exp (Red)  Net (Gold)")),
                SmallFont, ESlateDrawEffect::None, FLinearColor(0.74f, 0.82f, 0.90f));

            // Horizontal zero baseline
            TArray<FVector2D> BasePts;
            BasePts.Add(FVector2D(PadLeft, BaseY));
            BasePts.Add(FVector2D(PadLeft + PlotW, BaseY));
            FSlateDrawElement::MakeLines(
                OutDrawElements, LayerId + 1,
                AllottedGeometry.ToPaintGeometry(),
                BasePts, ESlateDrawEffect::None,
                FLinearColor(0.32f, 0.42f, 0.54f, 0.85f), true, 1.0f);

            const ATtdPlayerController* PC = OwnerPC.Get();
            const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
            if (!WA || !WA->GetNativeOpenTTDSnapshot().bCompanyValid) return LayerId + 2;
            const auto& Years = WA->GetNativeOpenTTDSnapshot().FinanceYears;
            if (Years.IsEmpty()) return LayerId + 2;

            struct FYearBar
            {
                int32 Year = 0;
                double Revenue = 0.0;
                double Expenses = 0.0;
                double Net = 0.0;
            };
            TArray<FYearBar> Bars;
            const int32 Count = FMath::Min(Years.Num(), 3);
            double MaxMag = 1.0;
            for (int32 i = Count - 1; i >= 0; --i)
            {
                const auto& Y = Years[i];
                FYearBar B;
                B.Year = Y.economy_year;
                // Revenue categories (7..10) are stored negative in OpenTTD; expenses positive.
                for (int32 c = 7; c <= 10; ++c) B.Revenue += FMath::Max(0.0, static_cast<double>(-Y.category_amounts[c]));
                static const int32 ExpCats[] = { 0, 1, 2, 3, 4, 5, 6, 11, 12 };
                for (const int32 c : ExpCats) B.Expenses += FMath::Max(0.0, static_cast<double>(Y.category_amounts[c]));
                B.Net = B.Revenue - B.Expenses;
                MaxMag = FMath::Max(MaxMag, FMath::Max3(B.Revenue, B.Expenses, FMath::Abs(B.Net)));
                Bars.Add(B);
            }

            const float GroupW = PlotW / FMath::Max(1, Bars.Num());
            const float BarW = FMath::Clamp(GroupW * 0.22f, 8.0f, 24.0f);
            const float MaxUpH = BaseY - PadTop - 4.0f;
            const float MaxDownH = (PadTop + PlotH) - BaseY - 2.0f;

            TArray<FVector2D> NetPts;
            for (int32 g = 0; g < Bars.Num(); ++g)
            {
                const FYearBar& B = Bars[g];
                const float CenterX = PadLeft + GroupW * (g + 0.5f);

                const float RevH = static_cast<float>((B.Revenue / MaxMag) * MaxUpH);
                if (RevH >= 1.0f)
                {
                    FSlateDrawElement::MakeBox(
                        OutDrawElements, LayerId + 1,
                        AllottedGeometry.ToPaintGeometry(FVector2f(BarW, RevH), FSlateLayoutTransform(FVector2f(CenterX - BarW * 1.15f, BaseY - RevH))),
                        WhiteBrush, ESlateDrawEffect::None,
                        FLinearColor(0.20f, 0.78f, 0.42f, 0.95f));
                }

                const float ExpH = static_cast<float>((B.Expenses / MaxMag) * MaxUpH);
                if (ExpH >= 1.0f)
                {
                    FSlateDrawElement::MakeBox(
                        OutDrawElements, LayerId + 1,
                        AllottedGeometry.ToPaintGeometry(FVector2f(BarW, ExpH), FSlateLayoutTransform(FVector2f(CenterX + BarW * 0.15f, BaseY - ExpH))),
                        WhiteBrush, ESlateDrawEffect::None,
                        FLinearColor(0.88f, 0.30f, 0.28f, 0.95f));
                }

                const float NetY = B.Net >= 0.0
                    ? BaseY - static_cast<float>((B.Net / MaxMag) * MaxUpH)
                    : BaseY + static_cast<float>((FMath::Abs(B.Net) / MaxMag) * MaxDownH);
                NetPts.Add(FVector2D(CenterX, NetY));
                FSlateDrawElement::MakeBox(
                    OutDrawElements, LayerId + 2,
                    AllottedGeometry.ToPaintGeometry(FVector2f(6.0f, 6.0f), FSlateLayoutTransform(FVector2f(CenterX - 3.0f, NetY - 3.0f))),
                    WhiteBrush, ESlateDrawEffect::None,
                    FLinearColor(0.96f, 0.78f, 0.22f, 1.0f));

                FSlateDrawElement::MakeText(
                    OutDrawElements, LayerId + 2,
                    AllottedGeometry.ToPaintGeometry(FVector2f(48.0f, 14.0f), FSlateLayoutTransform(FVector2f(CenterX - 16.0f, Size.Y - 15.0f))),
                    FText::FromString(FString::Printf(TEXT("%d"), B.Year)),
                    SmallFont, ESlateDrawEffect::None, FLinearColor(0.80f, 0.88f, 0.96f));
            }

            if (NetPts.Num() >= 2)
            {
                FSlateDrawElement::MakeLines(
                    OutDrawElements, LayerId + 2,
                    AllottedGeometry.ToPaintGeometry(),
                    NetPts, ESlateDrawEffect::None,
                    FLinearColor(0.96f, 0.78f, 0.22f, 0.95f), true, 2.0f);
            }

            return LayerId + 3;
        }

    private:
        TWeakObjectPtr<ATtdPlayerController> OwnerPC;
    };

    FString NativeMultiplayerRecordString(const char* Value, int32 Capacity)
    {
        if (Value == nullptr || Capacity <= 0) return FString();
        int32 Length = 0;
        while (Length < Capacity && Value[Length] != '\0') ++Length;
        const FUTF8ToTCHAR Converted(Value, Length);
        return FString(Converted.Length(), Converted.Get());
    }

    FString NativeMultiplayerStatusLabel(uint32 Status)
    {
        switch (static_cast<Ttd3dBridge::MultiplayerServerStatus>(Status))
        {
        case Ttd3dBridge::MultiplayerServerStatus::Online: return TEXT("Online");
        case Ttd3dBridge::MultiplayerServerStatus::Full: return TEXT("Full");
        case Ttd3dBridge::MultiplayerServerStatus::Banned: return TEXT("Banned");
        case Ttd3dBridge::MultiplayerServerStatus::TooOld: return TEXT("Incompatible version");
        case Ttd3dBridge::MultiplayerServerStatus::Offline: return TEXT("Offline");
        default: return TEXT("Unknown");
        }
    }

    FString NativeMultiplayerCalendarDate(int32 CalendarDate)
    {
        uint64 RemainingDays = static_cast<uint64>(FMath::Max(0, CalendarDate));
        uint64 Year = 400 * (RemainingDays / 146097);
        RemainingDays %= 146097;
        auto IsLeapYear = [](uint64 CandidateYear)
        {
            return CandidateYear % 4 == 0 && (CandidateYear % 100 != 0 || CandidateYear % 400 == 0);
        };
        while (RemainingDays >= (IsLeapYear(Year) ? 366u : 365u))
        {
            RemainingDays -= IsLeapYear(Year) ? 366u : 365u;
            ++Year;
        }
        static constexpr uint8 MonthDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        uint32 Month = 0;
        for (; Month < UE_ARRAY_COUNT(MonthDays); ++Month)
        {
            uint32 DaysInMonth = MonthDays[Month];
            if (Month == 1 && IsLeapYear(Year)) ++DaysInMonth;
            if (RemainingDays < DaysInMonth) break;
            RemainingDays -= DaysInMonth;
        }
        return FString::Printf(TEXT("%04llu-%02u-%02u"), static_cast<unsigned long long>(Year),
            Month + 1, static_cast<uint32>(RemainingDays) + 1);
    }

    bool ParseTimetableDate(const FString& Text, int32& OutYear, uint8& OutMonth, uint8& OutDay)
    {
        TArray<FString> Parts;
        if (Text.TrimStartAndEnd().ParseIntoArray(Parts, TEXT("-"), true) != 3) return false;
        if (!Parts[0].IsNumeric() || !Parts[1].IsNumeric() || !Parts[2].IsNumeric()) return false;
        const int32 Year = FCString::Atoi(*Parts[0]);
        const int32 Month = FCString::Atoi(*Parts[1]);
        const int32 Day = FCString::Atoi(*Parts[2]);
        if (Year < 0 || Year > 5000000 || Month < 1 || Month > 12 || Day < 1 || Day > 31) return false;
        OutYear = Year;
        OutMonth = static_cast<uint8>(Month - 1);
        OutDay = static_cast<uint8>(Day);
        return true;
    }
}

FLinearColor GetNativeIndustryMinimapColor(uint8 IndustryType)
{
    switch (IndustryType)
    {
        case 0:  return FLinearColor(0.48f, 0.52f, 0.68f); // Coal Mine (Slate-Violet)
        case 1:  return FLinearColor(0.95f, 0.22f, 0.18f); // Power Station (Signal Red)
        case 2:  return FLinearColor(0.82f, 0.48f, 0.18f); // Sawmill (Saddle Amber)
        case 3:  return FLinearColor(0.18f, 0.85f, 0.32f); // Forest (Emerald Green)
        case 4:  return FLinearColor(0.88f, 0.24f, 0.82f); // Oil Refinery (Vivid Magenta)
        case 5:  return FLinearColor(0.16f, 0.86f, 0.94f); // Oil Rig (Bright Cyan)
        case 6:  return FLinearColor(0.98f, 0.52f, 0.12f); // Factory (Tangerine Orange)
        case 7:  return FLinearColor(0.96f, 0.38f, 0.64f); // Printing Works (Hot Pink)
        case 8:  return FLinearColor(0.76f, 0.88f, 0.98f); // Steel Mill (Ice Silver-Blue)
        case 9:  return FLinearColor(0.96f, 0.86f, 0.18f); // Farm (Golden Yellow)
        case 10: return FLinearColor(0.86f, 0.42f, 0.26f); // Copper Ore Mine (Terracotta)
        case 11: return FLinearColor(0.18f, 0.68f, 0.92f); // Oil Wells (Sky Teal)
        case 12: return FLinearColor(1.00f, 0.78f, 0.22f); // Bank Temperate (Rich Gold)
        case 13: return FLinearColor(0.64f, 0.92f, 0.20f); // Food Processing Plant (Lime)
        case 14: return FLinearColor(0.94f, 0.90f, 0.76f); // Paper Mill (Cream Ivory)
        case 15: return FLinearColor(1.00f, 0.84f, 0.08f); // Gold Mine (Sunburst Gold)
        case 16: return FLinearColor(0.84f, 0.94f, 0.46f); // Bank Sub-Arctic/Tropical (Mint-Gold)
        case 17: return FLinearColor(0.82f, 0.98f, 1.00f); // Diamond Mine (Electric Ice)
        case 18: return FLinearColor(0.82f, 0.26f, 0.28f); // Iron Ore Mine (Crimson Rust)
        case 19: return FLinearColor(1.00f, 0.46f, 0.38f); // Fruit Plantation (Coral)
        case 20: return FLinearColor(0.54f, 0.78f, 0.28f); // Rubber Plantation (Olive)
        case 21: return FLinearColor(0.24f, 0.58f, 1.00f); // Water Supply (Azure)
        case 22: return FLinearColor(0.56f, 0.68f, 1.00f); // Water Tower (Periwinkle)
        case 23: return FLinearColor(0.74f, 0.56f, 0.24f); // Lumber Mill (Teak Ochre)
        // Toyland (24..36)
        case 24: return FLinearColor(1.00f, 0.56f, 0.80f); // Candyfloss Forest
        case 25: return FLinearColor(0.96f, 0.34f, 0.48f); // Sweet Factory
        case 26: return FLinearColor(0.50f, 0.92f, 0.68f); // Battery Farm
        case 27: return FLinearColor(0.28f, 0.76f, 0.96f); // Cola Wells
        case 28: return FLinearColor(0.98f, 0.72f, 0.22f); // Toy Shop
        case 29: return FLinearColor(0.88f, 0.46f, 0.96f); // Toy Factory
        case 30: return FLinearColor(0.32f, 0.88f, 0.86f); // Plastic Fountains
        case 31: return FLinearColor(0.64f, 0.68f, 1.00f); // Fizzy Drink Factory
        case 32: return FLinearColor(0.78f, 0.94f, 0.98f); // Bubble Generator
        case 33: return FLinearColor(0.86f, 0.62f, 0.34f); // Toffee Quarry
        case 34: return FLinearColor(0.96f, 0.96f, 0.88f); // Sugar Mine
        case 35: return FLinearColor(0.94f, 0.64f, 0.54f);
        case 36: return FLinearColor(0.58f, 0.96f, 0.42f);
        default: return FLinearColor::MakeFromHSV8(static_cast<uint8>((IndustryType * 47) & 0xFF), 210, 245);
    }
}

class STtdNativeMapOverview final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(STtdNativeMapOverview)
    {
        _Clipping = EWidgetClipping::ClipToBounds;
    }
        SLATE_ARGUMENT(ATtdPlayerController*, OwnerController)
        SLATE_ARGUMENT(TFunction<uint64()>, GetHiddenIndustryMask)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        OwnerController = Args._OwnerController;
        GetHiddenIndustryMask = Args._GetHiddenIndustryMask;
    }

    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(300.0f, 300.0f); }

    virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullRect,
        FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& WidgetStyle,
        bool bParentEnabled) const override
    {
        const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
        const FVector2D Size = Geometry.GetLocalSize();
        FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), WhiteBrush,
            ESlateDrawEffect::None, FLinearColor(0.035f, 0.055f, 0.075f, 1.0f));
        const ATtdPlayerController* PC = OwnerController.Get();
        const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return LayerId + 1;
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        constexpr int32 Side = static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE);
        if (Snapshot.MapOverview.Num() != Ttd3dBridge::MAP_OVERVIEW_CELLS) return LayerId + 1;
        if (!WhiteBrush) return LayerId + 1;
        const auto BaseColor = [](uint8 TileType)
        {
            switch (TileType)
            {
                case 0: return FLinearColor(0.27f, 0.46f, 0.20f);
                case 1: return FLinearColor(0.82f, 0.82f, 0.78f);
                case 2: return FLinearColor(0.54f, 0.50f, 0.40f);
                case 3: return FLinearColor(0.62f, 0.51f, 0.38f);
                case 4: return FLinearColor(0.10f, 0.31f, 0.14f);
                case 5: return FLinearColor(0.92f, 0.76f, 0.22f);
                case 6: return FLinearColor(0.10f, 0.34f, 0.60f);
                case 8: return FLinearColor(0.76f, 0.38f, 0.16f);
                case 9: return FLinearColor(0.76f, 0.76f, 0.73f);
                case 10: return FLinearColor(0.48f, 0.53f, 0.43f);
                default: return FLinearColor(0.20f, 0.22f, 0.20f);
            }
        };
        const float CellW = Size.X / Side;
        const float CellH = Size.Y / Side;
        const FPaintGeometry PaintGeometry = Geometry.ToPaintGeometry();
        const FVector2D AbsoluteOrigin = Geometry.LocalToAbsolute(FVector2D::ZeroVector);
        const FVector2D AbsoluteX = Geometry.LocalToAbsolute(FVector2D(1.0, 0.0));
        const FVector2D AbsoluteY = Geometry.LocalToAbsolute(FVector2D(0.0, 1.0));
        const uint32 OverviewHash = FCrc::MemCrc32(Snapshot.MapOverview.GetData(),
            Snapshot.MapOverview.Num() * sizeof(Ttd3dBridge::MapOverviewRecord));
        const auto IsDifferent = [](const FVector2f& A, const FVector2f& B)
        {
            return !FMath::IsNearlyEqual(A.X, B.X, 0.001f) || !FMath::IsNearlyEqual(A.Y, B.Y, 0.001f);
        };
        const FVector2f LocalSize(Size);
        const FVector2f Origin(AbsoluteOrigin);
        const FVector2f AxisX(AbsoluteX);
        const FVector2f AxisY(AbsoluteY);
        const uint64 HiddenMask = GetHiddenIndustryMask ? GetHiddenIndustryMask() : 0ULL;
        if (!bCachedOverviewValid || CachedOverviewHash != OverviewHash || CachedOverlayMode != PC->NativeMapOverlayMode ||
            CachedHiddenIndustryMask != HiddenMask ||
            IsDifferent(CachedOverviewSize, LocalSize) || IsDifferent(CachedOverviewOrigin, Origin) ||
            IsDifferent(CachedOverviewAxisX, AxisX) || IsDifferent(CachedOverviewAxisY, AxisY))
        {
            TArray<uint8> IndustryGrid;
            if (PC->NativeMapOverlayMode == 2)
            {
                IndustryGrid.Init(0xFF, Side * Side);
                for (int32 Idx = 0; Idx < Side * Side; ++Idx)
                {
                    const auto& T = Snapshot.MapOverview[Idx];
                    if ((T.feature_flags & (1u << 8)) != 0)
                    {
                        const uint8 IndType = static_cast<uint8>(((T.feature_flags >> 11) & 0x1Fu) | (((T.slope >> 7) & 0x01u) << 5));
                        if ((HiddenMask & (1ULL << (IndType & 63u))) == 0)
                        {
                            IndustryGrid[Idx] = IndType;
                        }
                    }
                }
                if (Snapshot.MapWidth > 0 && Snapshot.MapHeight > 0)
                {
                    for (const auto& Ent : Snapshot.Entities)
                    {
                        if (Ent.kind != static_cast<uint8>(Ttd3dBridge::EntityKind::Industry)) continue;
                        const uint8 IndType = static_cast<uint8>(Ent.metric_d & 0x3Fu);
                        if ((HiddenMask & (1ULL << (IndType & 63u))) != 0) continue;
                        if (Ent.tile_x < 0 || Ent.tile_y < 0) continue;
                        const int32 CX = FMath::Clamp(static_cast<int32>(static_cast<int64>(Ent.tile_x) * Side / Snapshot.MapWidth), 0, Side - 1);
                        const int32 CY = FMath::Clamp(static_cast<int32>(static_cast<int64>(Ent.tile_y) * Side / Snapshot.MapHeight), 0, Side - 1);
                        IndustryGrid[CY * Side + CX] = IndType;
                    }
                }
            }
            constexpr int32 RowsPerBatch = 16;
            const int32 BatchCount = (Side + RowsPerBatch - 1) / RowsPerBatch;
            CachedOverviewVertexBatches.SetNum(BatchCount);
            CachedOverviewIndexBatches.SetNum(BatchCount);
            const FSlateRenderTransform& RenderTransform = PaintGeometry.GetAccumulatedRenderTransform();
            for (int32 Batch = 0; Batch < BatchCount; ++Batch)
            {
                TArray<FSlateVertex>& Vertices = CachedOverviewVertexBatches[Batch];
                TArray<SlateIndex>& Indices = CachedOverviewIndexBatches[Batch];
                const int32 FirstY = Batch * RowsPerBatch;
                const int32 LastY = FMath::Min(FirstY + RowsPerBatch, Side);
                const int32 CellsInBatch = (LastY - FirstY) * Side;
                Vertices.Reset(CellsInBatch * 4);
                Indices.Reset(CellsInBatch * 6);
                for (int32 Y = FirstY; Y < LastY; ++Y)
                {
                    for (int32 X = 0; X < Side; ++X)
                    {
                        const auto& Tile = Snapshot.MapOverview[Y * Side + X];
                        FLinearColor Color = BaseColor(Tile.tile_type);
                        const uint16 Features = Tile.feature_flags;
                        switch (PC->NativeMapOverlayMode)
                        {
                            case 1: // Transport
                                if (Features & (1u << 5)) Color = FLinearColor(1.0f, 0.78f, 0.18f);
                                else if (Features & (1u << 1)) Color = FLinearColor(0.90f, 0.90f, 0.86f);
                                else if (Features & (1u << 2)) Color = FLinearColor(0.84f, 0.37f, 0.20f);
                                else if (Features & (1u << 9)) Color = FLinearColor(0.66f, 0.70f, 0.73f);
                                else Color = Tile.tile_type == 6 ? FLinearColor(0.10f, 0.28f, 0.46f) : FLinearColor(0.20f, 0.27f, 0.20f);
                                break;
                            case 2: // Industries (per-industry distinct colors + 4-neighbor expansion)
                            {
                                uint8 IndType = IndustryGrid[Y * Side + X];
                                if (IndType == 0xFF)
                                {
                                    if (X > 0 && IndustryGrid[Y * Side + (X - 1)] != 0xFF) IndType = IndustryGrid[Y * Side + (X - 1)];
                                    else if (X + 1 < Side && IndustryGrid[Y * Side + (X + 1)] != 0xFF) IndType = IndustryGrid[Y * Side + (X + 1)];
                                    else if (Y > 0 && IndustryGrid[(Y - 1) * Side + X] != 0xFF) IndType = IndustryGrid[(Y - 1) * Side + X];
                                    else if (Y + 1 < Side && IndustryGrid[(Y + 1) * Side + X] != 0xFF) IndType = IndustryGrid[(Y + 1) * Side + X];
                                }
                                Color = IndType != 0xFF ? GetNativeIndustryMinimapColor(IndType)
                                    : (Tile.tile_type == 6 ? FLinearColor(0.08f, 0.20f, 0.31f) : FLinearColor(0.11f, 0.15f, 0.12f));
                                break;
                            }
                            case 3: // Towns
                                Color = (Features & (1u << 3)) ? FLinearColor(0.96f, 0.70f, 0.25f)
                                    : (Tile.tile_type == 6 ? FLinearColor(0.08f, 0.20f, 0.31f) : FLinearColor(0.17f, 0.23f, 0.17f));
                                break;
                            case 4: // Ownership at the representative tile
                                Color = Tile.owner == 0xFF ? FLinearColor(0.14f, 0.17f, 0.15f)
                                    : FLinearColor::MakeFromHSV8(static_cast<uint8>(Tile.owner * 37), 190, 220);
                                break;
                            default: break;
                        }
                        if ((Tile.slope & 0x1Fu) != 0 && PC->NativeMapOverlayMode != 2) Color *= 1.15f;
                        const uint32 BaseVertex = static_cast<uint32>(Vertices.Num());
                        const float X0 = static_cast<float>(X) * CellW;
                        const float X1 = static_cast<float>(X + 1) * CellW;
                        const float Y0 = static_cast<float>(Y) * CellH;
                        const float Y1 = static_cast<float>(Y + 1) * CellH;
                        const FColor PackedColor = Color.ToFColor(true);
                        Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RenderTransform, FVector2f(X0, Y0), FVector2f::ZeroVector, PackedColor));
                        Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RenderTransform, FVector2f(X1, Y0), FVector2f::ZeroVector, PackedColor));
                        Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RenderTransform, FVector2f(X1, Y1), FVector2f::ZeroVector, PackedColor));
                        Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RenderTransform, FVector2f(X0, Y1), FVector2f::ZeroVector, PackedColor));
                        Indices.Add(static_cast<SlateIndex>(BaseVertex));
                        Indices.Add(static_cast<SlateIndex>(BaseVertex + 1u));
                        Indices.Add(static_cast<SlateIndex>(BaseVertex + 2u));
                        Indices.Add(static_cast<SlateIndex>(BaseVertex));
                        Indices.Add(static_cast<SlateIndex>(BaseVertex + 2u));
                        Indices.Add(static_cast<SlateIndex>(BaseVertex + 3u));
                    }
                }
            }
            CachedOverviewHash = OverviewHash;
            CachedOverlayMode = PC->NativeMapOverlayMode;
            CachedHiddenIndustryMask = HiddenMask;
            CachedOverviewSize = LocalSize;
            CachedOverviewOrigin = Origin;
            CachedOverviewAxisX = AxisX;
            CachedOverviewAxisY = AxisY;
            bCachedOverviewValid = true;
        }
        FSlateRenderer* SlateRenderer = FSlateApplication::Get().GetRenderer();
        if (SlateRenderer)
        {
            const FSlateResourceHandle ResourceHandle = SlateRenderer->GetResourceHandle(*WhiteBrush);
            for (int32 Batch = 0; Batch < CachedOverviewVertexBatches.Num(); ++Batch)
            {
                FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId + 1, ResourceHandle,
                    CachedOverviewVertexBatches[Batch], CachedOverviewIndexBatches[Batch], nullptr, 0, 0);
            }
        }
        if (PC->bShowNativeMapVehicles && Snapshot.MapWidth > 0 && Snapshot.MapHeight > 0)
        {
            TSet<uint32> PrimaryVehicleIds;
            PrimaryVehicleIds.Reserve(Snapshot.VehicleDetails.Num());
            for (const auto& Detail : Snapshot.VehicleDetails) PrimaryVehicleIds.Add(Detail.id);
            for (const auto& Vehicle : Snapshot.Vehicles)
            {
                if (!PrimaryVehicleIds.Contains(Vehicle.id)) continue;
                const float MapX = (static_cast<float>(Vehicle.x) / Ttd3dBridge::WORLD_UNITS_PER_TILE) / Snapshot.MapWidth * Size.X;
                const float MapY = (static_cast<float>(Vehicle.y) / Ttd3dBridge::WORLD_UNITS_PER_TILE) / Snapshot.MapHeight * Size.Y;
                if (MapX < 0.0f || MapY < 0.0f || MapX >= Size.X || MapY >= Size.Y) continue;
                const FGeometry Marker = Geometry.MakeChild(FVector2D(4.0f, 4.0f), FSlateLayoutTransform(FVector2D(MapX - 2.0f, MapY - 2.0f)));
                const FLinearColor MarkerColor = Vehicle.vehicle_type == 0 ? FLinearColor(0.15f, 0.95f, 0.92f)
                    : Vehicle.vehicle_type == 1 ? FLinearColor(1.0f, 0.52f, 0.18f) : FLinearColor(0.96f, 0.88f, 0.26f);
                FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, Marker.ToPaintGeometry(), WhiteBrush,
                    ESlateDrawEffect::None, MarkerColor);
            }
        }
        TArray<FVector2D> ViewportOutlineTiles;
        if (Snapshot.MapWidth > 0 && Snapshot.MapHeight > 0 && PC->GetNativeMapViewportOutline(ViewportOutlineTiles))
        {
            TArray<FVector2D> OutlinePoints;
            OutlinePoints.Reserve(ViewportOutlineTiles.Num() + 1);
            for (const FVector2D& TilePoint : ViewportOutlineTiles)
            {
                OutlinePoints.Emplace(TilePoint.X / Snapshot.MapWidth * Size.X,
                    TilePoint.Y / Snapshot.MapHeight * Size.Y);
            }
            const FVector2D FirstOutlinePoint = OutlinePoints[0];
            OutlinePoints.Add(FirstOutlinePoint);
            FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, Geometry.ToPaintGeometry(), OutlinePoints,
                ESlateDrawEffect::None, FLinearColor(0.10f, 1.0f, 0.90f, 1.0f), true, 1.5f);
        }
        return LayerId + 4;
    }

private:
    mutable bool bCachedOverviewValid = false;
    mutable uint32 CachedOverviewHash = 0;
    mutable int32 CachedOverlayMode = INDEX_NONE;
    mutable uint64 CachedHiddenIndustryMask = 0;
    mutable FVector2f CachedOverviewSize = FVector2f::ZeroVector;
    mutable FVector2f CachedOverviewOrigin = FVector2f::ZeroVector;
    mutable FVector2f CachedOverviewAxisX = FVector2f::ZeroVector;
    mutable FVector2f CachedOverviewAxisY = FVector2f::ZeroVector;
    mutable TArray<TArray<FSlateVertex>> CachedOverviewVertexBatches;
    mutable TArray<TArray<SlateIndex>> CachedOverviewIndexBatches;

    virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
    {
        if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        ATtdPlayerController* PC = OwnerController.Get();
        ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!PC || !WA) return FReply::Unhandled();
        const FVector2D Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
        const FVector2D Size = Geometry.GetLocalSize();
        const int32 X = FMath::Clamp(FMath::FloorToInt(Local.X / Size.X * WA->GetNativeOpenTTDMapWidth()), 0,
            static_cast<int32>(WA->GetNativeOpenTTDMapWidth()) - 1);
        const int32 Y = FMath::Clamp(FMath::FloorToInt(Local.Y / Size.Y * WA->GetNativeOpenTTDMapHeight()), 0,
            static_cast<int32>(WA->GetNativeOpenTTDMapHeight()) - 1);
        PC->JumpCameraToTile({X, Y, 0});
        return FReply::Handled();
    }

private:
    TWeakObjectPtr<ATtdPlayerController> OwnerController;
    TFunction<uint64()> GetHiddenIndustryMask;
};

TSharedRef<SVerticalBox> STtdHudWidget::BuildNativeFileRows()
{
    TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    for (int32 RowIndex = 0; RowIndex < 128; ++RowIndex)
    {
        Rows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this, RowIndex]()
            {
                const ATtdPlayerController* PC = OwnerController.Get();
                const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
                return PC && WA && WA->GetNativeFiles(PC->NativeFileDialogKind).IsValidIndex(RowIndex) ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .HAlign(HAlign_Left)
            .OnClicked_Lambda([this, RowIndex]() -> FReply
            {
                ATtdPlayerController* PC = OwnerController.Get();
                ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
                const uint8 FileType = PC ? PC->NativeFileDialogKind : 0;
                if (PC && WA && WA->GetNativeFiles(FileType).IsValidIndex(RowIndex))
                {
                    if (WA->GetNativeFiles(FileType)[RowIndex].ModifiedTime == Ttd3dBridge::FIOS_DIRECTORY_MTIME)
                    {
                        PC->NativeSelectedScenarioIndex = INDEX_NONE;
                        PC->NativeSelectedSavegameIndex = INDEX_NONE;
                        WA->InvalidateFileLoadCheck(); WA->BrowseNativeFileDirectory(FileType, RowIndex);
                    }
                    else if (PC->bNativeSaveLoadDialogForSaving && FileType <= 2)
                    {
                        const FString ListedName = FPaths::GetCleanFilename(WA->GetNativeFiles(FileType)[RowIndex].Name);
                        if (NativeSaveNameBox.IsValid()) NativeSaveNameBox->SetText(FText::FromString(FileType == 2 ? FPaths::GetBaseFilename(ListedName) : ListedName));
                    }
                    else if (FileType <= 1)
                    {
                        if (FileType == 1) PC->NativeSelectedScenarioIndex = RowIndex;
                        else PC->NativeSelectedSavegameIndex = RowIndex;
                        WA->RequestNativeFileLoadCheck(FileType, RowIndex);
                    }
                    else if (FileType == 2)
                    {
                        PC->NativeSelectedSavegameIndex = RowIndex;
                    }
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this, RowIndex]()
                {
                    const ATtdPlayerController* PC = OwnerController.Get();
                    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
                    const uint8 FileType = PC ? PC->NativeFileDialogKind : 0;
                    if (!PC || !WA || !WA->GetNativeFiles(FileType).IsValidIndex(RowIndex)) return FText::GetEmpty();
                    const FTtdOpenTTDSavegame& Entry = WA->GetNativeFiles(FileType)[RowIndex];
                    const FString FileName = FPaths::GetCleanFilename(Entry.Name);
                    const FString ParentName = FPaths::GetCleanFilename(FPaths::GetPath(Entry.Name));
                    const FString ShortPath = ParentName.IsEmpty() || ParentName == TEXT(".")
                        ? FileName : FString::Printf(TEXT("%s / %s"), *ParentName, *FileName);
                    const bool bSelectedScenario = FileType == 1 && PC->NativeSelectedScenarioIndex == RowIndex;
                    const bool bSelectedSavegame = FileType == 0 && PC->NativeSelectedSavegameIndex == RowIndex;
                    const bool bSelectedHeightmap = FileType == 2 && PC->NativeSelectedSavegameIndex == RowIndex;
                    return FText::FromString(Entry.ModifiedTime == Ttd3dBridge::FIOS_DIRECTORY_MTIME
                        ? FString::Printf(TEXT("[Folder] %s"), *ShortPath)
                        : (bSelectedScenario || bSelectedSavegame || bSelectedHeightmap) ? FString::Printf(TEXT("[Selected] %s"), *ShortPath) : ShortPath);
                }) ]
        ];
    }
    return Rows;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeFileDialog()
{
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeSaveLoadVisibility)
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.02f, 0.03f, 0.05f, 0.72f))
        .HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(18.0f))
        [ SNew(SBox).WidthOverride(560.0f).HeightOverride(600.0f)
            [ SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                .BorderBackgroundColor(FLinearColor(0.07f, 0.10f, 0.13f, 0.98f)).Padding(FMargin(18.0f))
                [ SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); if (!PC) return FText::GetEmpty(); if (PC->NativeFileDialogKind == 1) return FText::FromString(PC->bNativeScenarioEditDialog ? TEXT("Edit OpenTTD Scenario") : PC->bNativeSaveLoadDialogForSaving ? TEXT("Save OpenTTD Scenario") : TEXT("Load OpenTTD Scenario")); if (PC->NativeFileDialogKind == 2) return FText::FromString(PC->bNativeSaveLoadDialogForSaving ? TEXT("Export OpenTTD Heightmap") : TEXT("Load OpenTTD Heightmap")); return FText::FromString(PC->bNativeSaveLoadDialogForSaving ? TEXT("Save OpenTTD Game") : TEXT("Load OpenTTD Game")); }).Font(FCoreStyle::GetDefaultFontStyle("Bold", 18)) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 5.0f)
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeFileDialogKind == 1 ? TEXT("OpenTTD scenarios") : PC && PC->NativeFileDialogKind == 2 ? TEXT("OpenTTD heightmaps") : TEXT("OpenTTD savegames")); }) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 5.0f)
                    [ SNew(SHorizontalBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeFileDialogKind == 2 && !PC->bNativeSaveLoadDialogForSaving ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC ? FText::FromString(FString::Printf(TEXT("Map X: %d (%d tiles)"), PC->NativeHeightmapSizeXBits, 1 << PC->NativeHeightmapSizeXBits)) : FText::GetEmpty(); }) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapSizeXBits = ttd3d::presentation::ClampNativeHeightmapMapSizeBits(PC->NativeHeightmapSizeXBits - 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("−"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapSizeXBits = ttd3d::presentation::ClampNativeHeightmapMapSizeBits(PC->NativeHeightmapSizeXBits + 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("+"))) ] ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC ? FText::FromString(FString::Printf(TEXT("Map Y: %d (%d tiles)"), PC->NativeHeightmapSizeYBits, 1 << PC->NativeHeightmapSizeYBits)) : FText::GetEmpty(); }) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapSizeYBits = ttd3d::presentation::ClampNativeHeightmapMapSizeBits(PC->NativeHeightmapSizeYBits - 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("−"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapSizeYBits = ttd3d::presentation::ClampNativeHeightmapMapSizeBits(PC->NativeHeightmapSizeYBits + 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("+"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 5.0f)
                    [ SNew(SHorizontalBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeFileDialogKind == 2 && !PC->bNativeSaveLoadDialogForSaving ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC ? FText::FromString(FString::Printf(TEXT("Peak height: %d"), PC->NativeHeightmapPeak)) : FText::GetEmpty(); }) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapPeak = ttd3d::presentation::ClampNativeHeightmapPeak(PC->NativeHeightmapPeak - 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("−"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapPeak = ttd3d::presentation::ClampNativeHeightmapPeak(PC->NativeHeightmapPeak + 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("+"))) ] ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC ? FText::FromString(PC->NativeHeightmapRotation == 0 ? TEXT("Rotation: counter-clockwise 45°") : TEXT("Rotation: clockwise 45°")) : FText::GetEmpty(); }) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeHeightmapRotation = PC->NativeHeightmapRotation == 0 ? 1 : 0; return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Rotate"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 5.0f)
                    [ SAssignNew(NativeSaveNameBox, SEditableTextBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeFileDialogKind <= 2 && PC->bNativeSaveLoadDialogForSaving ? EVisibility::Visible : EVisibility::Collapsed; }).Text(FText::FromString(TEXT("ttd3d_quick"))).HintText(FText::FromString(TEXT("Save or heightmap name"))) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                    [ SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { const auto* PC = OwnerController.Get(); if (PC) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeFileList(PC->NativeFileDialogKind, WA->GetNativeFileOffset(PC->NativeFileDialogKind)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh list"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && PC->NativeFileDialogKind == 1 && !PC->bNativeSaveLoadDialogForSaving && WA->GetNativeFiles(1).IsValidIndex(PC->NativeSelectedScenarioIndex) ? EVisibility::Visible : EVisibility::Collapsed; })
                            .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || !WA->GetNativeFiles(1).IsValidIndex(PC->NativeSelectedScenarioIndex)) return false; const auto& Entry = WA->GetNativeFiles(1)[PC->NativeSelectedScenarioIndex]; const auto& Check = WA->GetNativeFileLoadCheck(); return Check.FileType == 1 && Check.Name == Entry.Name && Check.Directory == Entry.Directory && Check.bAllowed; })
                            .OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA && WA->LoadNativeFile(1, PC->NativeSelectedScenarioIndex, PC->bNativeScenarioEditDialog)) PC->bShowNativeSaveLoadWindow = false; return FReply::Handled(); })
                            [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->bNativeScenarioEditDialog ? TEXT("Edit selected scenario") : TEXT("Play selected scenario")); }) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && PC->NativeFileDialogKind == 0 && !PC->bNativeSaveLoadDialogForSaving && WA->GetNativeFiles(0).IsValidIndex(PC->NativeSelectedSavegameIndex) ? EVisibility::Visible : EVisibility::Collapsed; })
                            .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || !WA->GetNativeFiles(0).IsValidIndex(PC->NativeSelectedSavegameIndex)) return false; const auto& Entry = WA->GetNativeFiles(0)[PC->NativeSelectedSavegameIndex]; const auto& Check = WA->GetNativeFileLoadCheck(); return Check.FileType == 0 && Check.Name == Entry.Name && Check.Directory == Entry.Directory && Check.bAllowed; })
                            .OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA && WA->LoadNativeFile(0, PC->NativeSelectedSavegameIndex)) PC->bShowNativeSaveLoadWindow = false; return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Load selected save"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && !PC->bNativeSaveLoadDialogForSaving && PC->NativeFileDialogKind == 2 && WA->GetNativeFiles(2).IsValidIndex(PC->NativeSelectedSavegameIndex) ? EVisibility::Visible : EVisibility::Collapsed; })
                            .OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA && WA->LoadNativeFile(2, PC->NativeSelectedSavegameIndex, false, PC->NativeHeightmapSizeXBits, PC->NativeHeightmapSizeYBits, PC->NativeHeightmapPeak, PC->NativeHeightmapRotation)) PC->bShowNativeSaveLoadWindow = false; return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Load heightmap"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeFileDialogKind <= 2 && PC->bNativeSaveLoadDialogForSaving ? EVisibility::Visible : EVisibility::Collapsed; }).OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA && NativeSaveNameBox.IsValid()) { if (PC->NativeFileDialogKind == 2) WA->SaveNativeHeightmap(NativeSaveNameBox->GetText().ToString()); else WA->SaveNativeSavegame(NativeSaveNameBox->GetText().ToString()); } return FReply::Handled(); }) [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const FString Name = NativeSaveNameBox.IsValid() ? NativeSaveNameBox->GetText().ToString().TrimStartAndEnd() : FString(); const uint8 FileType = PC ? PC->NativeFileDialogKind : UINT8_MAX; const bool bSameTarget = WA && WA->GetPendingOverwriteSavegameFileType() == FileType && (FileType != 2 || WA->GetPendingOverwriteSavegameDirectory() == WA->GetNativeFileDirectory(2)); return bSameTarget && !WA->GetPendingOverwriteSavegameName().IsEmpty() && WA->GetPendingOverwriteSavegameName().Equals(Name, ESearchCase::IgnoreCase) ? FText::FromString(TEXT("Confirm overwrite")) : FText::FromString(FileType == 2 ? TEXT("Export heightmap") : TEXT("Save as")); }) ] ]
                        + SHorizontalBox::Slot().FillWidth(1.0f)[ SNew(SSpacer) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { if (auto* WA = PC->GetWorldActor()) WA->InvalidateFileLoadCheck(); PC->bShowNativeSaveLoadWindow = false; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Close"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton)
                            .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeFileOffset(PC->NativeFileDialogKind) > 0; })
                            .OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA) { PC->NativeSelectedScenarioIndex = INDEX_NONE; PC->NativeSelectedSavegameIndex = INDEX_NONE; WA->InvalidateFileLoadCheck(); const uint32 Offset = WA->GetNativeFileOffset(PC->NativeFileDialogKind); WA->RequestNativeFileList(PC->NativeFileDialogKind, Offset >= Ttd3dBridge::MAX_SAVEGAMES ? Offset - Ttd3dBridge::MAX_SAVEGAMES : 0); } return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Previous"))) ] ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA) return FText::GetEmpty(); const uint32 Offset = WA->GetNativeFileOffset(PC->NativeFileDialogKind); const uint32 Total = WA->GetNativeFileTotalCount(PC->NativeFileDialogKind); const uint32 First = Total == 0 ? 0 : Offset + 1; const uint32 Last = Offset + static_cast<uint32>(WA->GetNativeFiles(PC->NativeFileDialogKind).Num()); return FText::FromString(FString::Printf(TEXT("%u-%u of %u"), First, Last, Total)); }) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                        [ SNew(SButton)
                            .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeFileOffset(PC->NativeFileDialogKind) + Ttd3dBridge::MAX_SAVEGAMES < WA->GetNativeFileTotalCount(PC->NativeFileDialogKind); })
                            .OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA) { PC->NativeSelectedScenarioIndex = INDEX_NONE; PC->NativeSelectedSavegameIndex = INDEX_NONE; WA->InvalidateFileLoadCheck(); WA->RequestNativeFileList(PC->NativeFileDialogKind, WA->GetNativeFileOffset(PC->NativeFileDialogKind) + Ttd3dBridge::MAX_SAVEGAMES); } return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(3.0f, 4.0f)
                    [ BuildNativeScenarioPreviewPanel() ]
                    + SVerticalBox::Slot().FillHeight(1.0f)[ SNew(SScrollBox) + SScrollBox::Slot()[ BuildNativeFileRows() ] ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeScenarioPreviewPanel()
{
    return SNew(STextBlock)
        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeFileDialogKind <= 1 && !PC->bNativeSaveLoadDialogForSaving ? EVisibility::Visible : EVisibility::Collapsed; })
        .AutoWrapText(true)
        .Text_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (!PC || !WA) return FText::GetEmpty();
            const uint8 FileType = PC->NativeFileDialogKind;
            const int32 SelectedIndex = FileType == 1 ? PC->NativeSelectedScenarioIndex : PC->NativeSelectedSavegameIndex;
            if (!WA->GetNativeFiles(FileType).IsValidIndex(SelectedIndex))
                return FText::FromString(FileType == 1 ? TEXT("Select a scenario to inspect it with OpenTTD.") : TEXT("Select a savegame to inspect it with OpenTTD."));
            const FTtdOpenTTDSavegame& Entry = WA->GetNativeFiles(FileType)[SelectedIndex];
            const FTtdOpenTTDLoadCheck& Check = WA->GetNativeFileLoadCheck();
            if (Check.FileType != FileType || Check.Name != Entry.Name || Check.Directory != Entry.Directory)
                return FText::FromString(TEXT("OpenTTD file check is pending. Load stays disabled until this exact selection is checked."));
            if (!Check.bValid)
                return FText::FromString(Check.Error.IsEmpty() ? TEXT("OpenTTD could not inspect this file.") : Check.Error);
            static const TCHAR* Landscapes[] = { TEXT("Temperate"), TEXT("Arctic"), TEXT("Tropical"), TEXT("Toyland") };
            static const TCHAR* Compatibility[] = { TEXT("all required NewGRFs found"), TEXT("compatible NewGRF substitutions"), TEXT("one or more NewGRFs missing") };
            const TCHAR* Landscape = Check.Landscape < UE_ARRAY_COUNT(Landscapes) ? Landscapes[Check.Landscape] : TEXT("Unknown landscape");
            const TCHAR* GrfStatus = Check.GrfCount == 0 ? TEXT("no NewGRFs") : Check.GrfCompatibility < UE_ARRAY_COUNT(Compatibility) ? Compatibility[Check.GrfCompatibility] : TEXT("NewGRF status unavailable");
            FString Details = FString::Printf(TEXT("OpenTTD check: %s | %ux%u | starts %d | %u NewGRFs: %s"),
                Landscape, Check.MapWidth, Check.MapHeight, Check.StartingYear, Check.GrfCount, GrfStatus);
            if (!Check.bAllowed && !Check.Error.IsEmpty()) Details += TEXT(". ") + Check.Error;
            else if (!Check.bCheckable) Details += TEXT(". This legacy file cannot be fully prechecked.");
            return FText::FromString(Details);
        });
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeScenarioSetupWidget()
{
    return SNew(SVerticalBox)
+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SHorizontalBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeNewGameMapX = NativeNewGameMapX >= 12 ? 6 : NativeNewGameMapX + 1; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::FromString(FString::Printf(TEXT("Map X: %u"), 1u << NativeNewGameMapX)); }) ] ]
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeNewGameMapY = NativeNewGameMapY >= 12 ? 6 : NativeNewGameMapY + 1; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::FromString(FString::Printf(TEXT("Map Y: %u"), 1u << NativeNewGameMapY)); }) ] ]
                            + SHorizontalBox::Slot().FillWidth(1.15f).Padding(1.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeNewGameLandscape = (NativeNewGameLandscape + 1) % 4; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); static const TCHAR* Names[] = { TEXT("Temperate"), TEXT("Arctic"), TEXT("Tropic"), TEXT("Toyland") }; return FText::FromString(FString::Printf(TEXT("Climate: %s"), Names[NativeNewGameLandscape])); }) ] ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 1.0f)
                        [ SNew(SHorizontalBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { bNativeScenarioRandomTerrain = !bNativeScenarioRandomTerrain; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { return FText::FromString(bNativeScenarioRandomTerrain ? TEXT("Terrain: Random") : TEXT("Terrain: Flat")); }) ] ]
                            + SHorizontalBox::Slot().FillWidth(0.8f).Padding(1.0f)
                            [ SNew(SEditableTextBox).IsEnabled_Lambda([this]() { return !bNativeScenarioRandomTerrain; }).MinDesiredWidth(70.0f)
                                .Text_Lambda([this]() { return FText::AsNumber(NativeScenarioFlatHeight); }).HintText(FText::FromString(TEXT("Flat height")))
                                .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString(); if (Value.IsNumeric()) NativeScenarioFlatHeight = static_cast<uint8>(FMath::Clamp(FCString::Atoi(*Value), 0, 255)); }) ]
                            + SHorizontalBox::Slot().FillWidth(0.8f).Padding(1.0f)
                            [ SNew(SEditableTextBox).MinDesiredWidth(70.0f)
                                .Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::AsNumber(NativeNewGameStartingYear); }).HintText(FText::FromString(TEXT("Starting year")))
                                .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString(); if (Value.IsNumeric()) NativeNewGameStartingYear = FMath::Clamp(FCString::Atoi(*Value), 0, 5000000); }) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 1.0f)
                        [ SNew(SHorizontalBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                            [ SNew(SButton).IsEnabled_Lambda([this]() { return bNativeScenarioRandomTerrain; })
                                .OnClicked_Lambda([this]() -> FReply { NativeScenarioLandGenerator = (NativeScenarioLandGenerator + 1) % 2; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { return FText::FromString(NativeScenarioLandGenerator == 1 ? TEXT("Generator: TerraGenesis") : TEXT("Generator: Original")); }) ] ]
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                            [ SNew(SButton).IsEnabled_Lambda([this]() { return bNativeScenarioRandomTerrain && NativeScenarioLandGenerator == 1; })
                                .OnClicked_Lambda([this]() -> FReply { NativeScenarioSmoothness = (NativeScenarioSmoothness + 1) % 4; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Very smooth"), TEXT("Smooth"), TEXT("Rough"), TEXT("Very rough") }; return FText::FromString(FString::Printf(TEXT("Smoothness: %s"), Names[NativeScenarioSmoothness])); }) ] ]
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                            [ SNew(SButton).IsEnabled_Lambda([this]() { return bNativeScenarioRandomTerrain && NativeScenarioLandGenerator == 1; })
                                .OnClicked_Lambda([this]() -> FReply { NativeScenarioVariety = (NativeScenarioVariety + 1) % 6; return FReply::Handled(); })
                                [ SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("None"), TEXT("Very low"), TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Very high") }; return FText::FromString(FString::Printf(TEXT("Variety: %s"), Names[NativeScenarioVariety])); }) ] ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [ SNew(SButton).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f)).HAlign(HAlign_Center)
                            .ToolTipText(FText::FromString(TEXT("Create a native OpenTTD scenario with the selected map size, climate, date, terrain generator, smoothness and variety.")))
                            .OnClicked_Lambda([this]() -> FReply { if (ATtdPlayerController* PC = OwnerController.Get()) { InitializeNativeNewGameWorldOptions(); FTtdOpenTTDScenarioEditorOptions Options; Options.MapX = NativeNewGameMapX; Options.MapY = NativeNewGameMapY; Options.Landscape = NativeNewGameLandscape; Options.LandGenerator = NativeScenarioLandGenerator; Options.Smoothness = NativeScenarioSmoothness; Options.Variety = NativeScenarioVariety; Options.StartingYear = NativeNewGameStartingYear; Options.FlatHeight = NativeScenarioFlatHeight; Options.bRandomTerrain = bNativeScenarioRandomTerrain; if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && WA->StartNativeScenarioEditor(Options)) { PC->bShowGameMenu = false; NativeTitlePage = ENativeTitlePage::Home; } } return FReply::Handled(); })
                            [ SNew(STextBlock).Justification(ETextJustify::Center).Text(FText::FromString(TEXT("Create Scenario World"))) ] ]
                        ;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeScenarioHeightmapButtons()
{
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
        [ SNew(SButton).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->OpenNativeFileDialog(1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Play Scenario..."))) ] ]
        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
        [ SNew(SButton).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->OpenNativeFileDialog(2); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Play Heightmap..."))) ] ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeVehicleBreakdownsOption()
{
    return SNew(SButton)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .OnClicked_Lambda([this]() -> FReply
        {
            const auto* PC = OwnerController.Get();
            auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (WA)
            {
                const uint8 Current = FMath::Min<uint8>(WA->GetNativeOpenTTDSnapshot().VehicleBreakdowns, 2);
                WA->SetNativeVehicleBreakdowns((Current + 1) % 3);
            }
            return FReply::Handled();
        })
        [ SNew(STextBlock).Text_Lambda([this]()
        {
            static const TCHAR* Names[] = { TEXT("None"), TEXT("Reduced"), TEXT("Normal") };
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            const uint8 Value = WA ? FMath::Min<uint8>(WA->GetNativeOpenTTDSnapshot().VehicleBreakdowns, 2) : 1;
            return FText::FromString(FString::Printf(TEXT("Vehicle Breakdowns: %s (cycle)"), Names[Value]));
        }) ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeEconomyInflationOption()
{
    return SNew(SButton)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .OnClicked_Lambda([this]() -> FReply
        {
            const auto* PC = OwnerController.Get();
            auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (WA) WA->SetNativeEconomyInflation(!WA->GetNativeOpenTTDSnapshot().bEconomyInflation);
            return FReply::Handled();
        })
        [ SNew(STextBlock).Text_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            const bool bEnabled = WA && WA->GetNativeOpenTTDSnapshot().bEconomyInflation;
            return FText::FromString(FString::Printf(TEXT("Economy Inflation: %s"), bEnabled ? TEXT("On") : TEXT("Off")));
        }) ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeDisastersOption()
{
    return SNew(SButton)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .OnClicked_Lambda([this]() -> FReply
        {
            const auto* PC = OwnerController.Get();
            auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (WA) WA->SetNativeDisastersEnabled(!WA->GetNativeOpenTTDSnapshot().bDisastersEnabled);
            return FReply::Handled();
        })
        [ SNew(STextBlock).Text_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            const bool bEnabled = WA && WA->GetNativeOpenTTDSnapshot().bDisastersEnabled;
            return FText::FromString(FString::Printf(TEXT("Disasters: %s"), bEnabled ? TEXT("On") : TEXT("Off")));
        }) ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeStringGameOptionsCatalog()
{
    const auto FindClientName = [this]() -> const Ttd3dBridge::SharedState::GameOptionStringRecord*
    {
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return nullptr;
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        for (const auto& Option : Snapshot.GameOptionStrings)
            if (FCStringAnsi::Strcmp(Option.name, "network.client_name") == 0) return &Option;
        return nullptr;
    };
    const auto* Initial = FindClientName();
    if (!Initial) return SNew(STextBlock).Text(FText::FromString(TEXT("No editable native string settings are available.")));
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%s (OpenTTD client setting; maximum %u UTF-8 bytes)"), UTF8_TO_TCHAR(Initial->title), Initial->max_length - 1))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f)
            [
                SNew(SEditableTextBox)
                .Text_Lambda([FindClientName]()
                {
                    const auto* Option = FindClientName();
                    return FText::FromString(Option ? FString(UTF8_TO_TCHAR(Option->value)) : FString());
                })
                .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType)
                {
                    if (CommitType != ETextCommit::OnEnter) return;
                    if (auto* PC = OwnerController.Get())
                        if (auto* WA = PC->GetWorldActor()) WA->SetNativeStringGameOption(TEXT("network.client_name"), Text.ToString());
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f)
            [ SNew(SButton)
                .IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && !WA->GetNativeOpenTTDSnapshot().bNativeNetworking;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get())
                        if (auto* WA = PC->GetWorldActor()) WA->SetNativeStringGameOption(TEXT("network.client_name"), FString(), true);
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [
            SNew(STextBlock)
            .Text_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return FText::FromString(WA ? WA->GetNativeClientNameFeedback() : FString());
            })
            .ColorAndOpacity_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && WA->WasNativeClientNameUpdateSuccessful()
                    ? FSlateColor(FLinearColor(0.40f, 0.90f, 0.52f, 1.0f))
                    : FSlateColor(FLinearColor(1.0f, 0.68f, 0.36f, 1.0f));
            })
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && !WA->GetNativeClientNameFeedback().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
            })
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeGameOptionsCatalog()
{
    constexpr int32 PageSize = 12;
    const auto GetVisibleOptionIndices = [this]()
    {
        TArray<int32> Indices;
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return Indices;
        const auto& Options = WA->GetNativeOpenTTDSnapshot().GameOptions;
        for (int32 Index = 0; Index < Options.Num(); ++Index)
        {
            const auto& Option = Options[Index];
            const bool bClient = (Option.flags & (1u << 8)) != 0;
            const bool bCompany = (Option.flags & (1u << 9)) != 0;
            const bool bScopeMatches = NativeGameOptionsScopeFilter == 0 ||
                (NativeGameOptionsScopeFilter == 1 && !bClient && !bCompany) ||
                (NativeGameOptionsScopeFilter == 2 && bCompany) ||
                (NativeGameOptionsScopeFilter == 3 && bClient);
            const FString Search = NativeGameOptionsSearch.TrimStartAndEnd();
            const FString Searchable = FString(UTF8_TO_TCHAR(Option.name)) + TEXT(" ") +
                FString(UTF8_TO_TCHAR(Option.title)) + TEXT(" ") + FString(UTF8_TO_TCHAR(Option.help));
            const bool bSearchMatches = Search.IsEmpty() || Searchable.Contains(Search, ESearchCase::IgnoreCase);
            const bool bCategoryMatches = NativeGameOptionsCategoryFilter <= 4
                ? (Option.category & NativeGameOptionsCategoryFilter) != 0
                : NativeGameOptionsCategoryFilter == 8 ? (Option.flags & (1u << 10)) != 0
                : (Option.flags & (1u << 11)) != 0;
            if (bCategoryMatches && bScopeMatches && bSearchMatches) Indices.Add(Index);
        }
        return Indices;
    };
    const auto GetOption = [this, GetVisibleOptionIndices](int32 RowIndex) -> const Ttd3dBridge::SharedState::GameOptionRecord*
    {
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return nullptr;
        const auto& Options = WA->GetNativeOpenTTDSnapshot().GameOptions;
        const TArray<int32> VisibleIndices = GetVisibleOptionIndices();
        const int32 VisibleIndex = NativeGameOptionsPage * PageSize + RowIndex;
        return VisibleIndices.IsValidIndex(VisibleIndex) && Options.IsValidIndex(VisibleIndices[VisibleIndex])
            ? &Options[VisibleIndices[VisibleIndex]] : nullptr;
    };

    TSharedRef<SScrollBox> Rows = SNew(SScrollBox);
    for (int32 RowIndex = 0; RowIndex < PageSize; ++RowIndex)
    {
        const auto ChangeOption = [this, GetOption, RowIndex](int32 Direction) -> FReply
        {
            const auto* Option = GetOption(RowIndex);
            if (!Option || (Option->flags & (1u << 0)) == 0) return FReply::Handled();
            const FString Name = UTF8_TO_TCHAR(Option->name);
            int32 NextValue = Option->value;
            if ((Option->flags & (1u << 1)) != 0)
            {
                NextValue = Option->value == 0 ? 1 : 0;
            }
            else
            {
                const int64 Step = ((Option->flags & (1u << 2)) != 0) ? 1 : FMath::Max(Option->step, 1);
                const int64 Candidate = static_cast<int64>(Option->value) + Direction * Step;
                NextValue = static_cast<int32>(FMath::Clamp<int64>(Candidate, Option->minimum, Option->maximum));
            }
            if (NextValue != Option->value)
            {
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor()) WA->SetNativeGameOption(Name, NextValue);
            }
            return FReply::Handled();
        };

        TSharedPtr<SComboButton> EnumChoiceButton;
        TSharedRef<TWeakPtr<SComboButton>> EnumChoiceButtonWeak = MakeShared<TWeakPtr<SComboButton>>();
        Rows->AddSlot()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(1.0f, 2.0f)
            [
                SNew(SButton)
                .Visibility_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && (Option->flags & (1u << 1)) == 0 && Option->choice_count == 0 ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .IsEnabled_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && (Option->flags & (1u << 0)) != 0 && Option->value > Option->minimum;
                })
                .OnClicked_Lambda([ChangeOption]() { return ChangeOption(-1); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("−"))) ]
            ]
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(4.0f, 2.0f)
            [
                SNew(STextBlock).AutoWrapText(true)
                .ToolTipText_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option ? FText::FromString(UTF8_TO_TCHAR(Option->help)) : FText::GetEmpty();
                })
                .Text_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    if (!Option) return FText::GetEmpty();
                    const FString Name = UTF8_TO_TCHAR(Option->name);
                    const FString LocalizedTitle = UTF8_TO_TCHAR(Option->title);
                    const FString DisplayTitle = LocalizedTitle.IsEmpty() ? Name : LocalizedTitle;
                    const TCHAR* Access = (Option->flags & (1u << 0)) != 0 ? TEXT("editable") : TEXT("read only here");
					FString Scope = (Option->flags & (1u << 9)) != 0 ? TEXT("company setting/default")
						: ((Option->flags & (1u << 8)) != 0 ? TEXT("client setting")
						: ((Option->flags & (1u << 3)) != 0 ? TEXT("new-game only") : TEXT("game setting")));
                    if ((Option->flags & (1u << 4)) != 0) Scope += TEXT("; editor allowed");
                    if ((Option->flags & (1u << 5)) != 0) Scope += TEXT("; unavailable in network games");
                    if ((Option->flags & (1u << 6)) != 0) Scope += TEXT("; network only");
                    if ((Option->flags & (1u << 7)) != 0) Scope += TEXT("; not network-synchronized");
                    return FText::FromString(FString::Printf(TEXT("%s  (%s)  [%d..%d], default %d, new game %d, step %d (%s; %s)"),
                        *DisplayTitle, *Name, Option->minimum, Option->maximum, Option->default_value, Option->newgame_value,
                        FMath::Max(Option->step, 1), Access, *Scope));
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 1.0f)
            [
                SAssignNew(EnumChoiceButton, SComboButton)
                .Visibility_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && Option->choice_count > 0 ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .IsEnabled_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && (Option->flags & (1u << 0)) != 0;
                })
                .OnGetMenuContent_Lambda([this, GetOption, RowIndex, EnumChoiceButtonWeak]() -> TSharedRef<SWidget>
                {
                    const auto* Option = GetOption(RowIndex);
                    TSharedRef<SVerticalBox> Choices = SNew(SVerticalBox);
                    if (!Option) return Choices;
                    for (uint8 ChoiceIndex = 0; ChoiceIndex < Option->choice_count; ++ChoiceIndex)
                    {
                        const int32 ChoiceValue = Option->minimum + ChoiceIndex;
                        const FString ChoiceLabel = UTF8_TO_TCHAR(Option->choice_labels[ChoiceIndex]);
                        Choices->AddSlot().AutoHeight()
                        [
                            SNew(SButton)
                            .HAlign(HAlign_Left)
                            .OnClicked_Lambda([this, GetOption, RowIndex, ChoiceValue, EnumChoiceButtonWeak]() -> FReply
                            {
                                const auto* Current = GetOption(RowIndex);
                                if (!Current || (Current->flags & (1u << 0)) == 0) return FReply::Handled();
                                if (auto* PC = OwnerController.Get())
                                    if (auto* WA = PC->GetWorldActor())
                                        WA->SetNativeGameOption(UTF8_TO_TCHAR(Current->name), ChoiceValue);
                                if (const auto Dropdown = EnumChoiceButtonWeak->Pin()) Dropdown->SetIsOpen(false);
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(ChoiceLabel)) ]
                        ];
                    }
                    return Choices;
                })
                .ButtonContent()
                [
                    SNew(STextBlock).Text_Lambda([GetOption, RowIndex]()
                    {
                        const auto* Option = GetOption(RowIndex);
                        if (!Option || Option->choice_count == 0) return FText::GetEmpty();
                        const int32 ChoiceIndex = Option->value - Option->minimum;
                        if (ChoiceIndex < 0 || ChoiceIndex >= Option->choice_count) return FText::GetEmpty();
                        return FText::FromString(UTF8_TO_TCHAR(Option->choice_labels[ChoiceIndex]));
                    })
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.0f, 2.0f)
            [
                SNew(SButton)
                .Visibility_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && Option->choice_count == 0 ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .IsEnabled_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && (Option->flags & (1u << 0)) != 0 &&
                        ((Option->flags & (1u << 1)) != 0 || Option->value < Option->maximum);
                })
                .OnClicked_Lambda([ChangeOption]() { return ChangeOption(1); })
                [ SNew(STextBlock).Text_Lambda([GetOption, RowIndex]()
                    {
                        const auto* Option = GetOption(RowIndex);
                        return FText::FromString(Option && (Option->flags & (1u << 1)) != 0 ? TEXT("Toggle") : TEXT("+"));
                    }) ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.0f, 2.0f)
            [
                SNew(SButton)
                .ToolTipText(FText::FromString(TEXT("Restore the OpenTTD default for this setting")))
                .IsEnabled_Lambda([GetOption, RowIndex]()
                {
                    const auto* Option = GetOption(RowIndex);
                    return Option && (Option->flags & (1u << 0)) != 0 &&
                        Option->default_value >= Option->minimum && Option->default_value <= Option->maximum &&
                        Option->value != Option->default_value;
                })
                .OnClicked_Lambda([this, GetOption, RowIndex]() -> FReply
                {
                    const auto* Option = GetOption(RowIndex);
                    if (!Option || (Option->flags & (1u << 0)) == 0 ||
                        Option->default_value < Option->minimum || Option->default_value > Option->maximum)
                        return FReply::Handled();
                    const FString Name = UTF8_TO_TCHAR(Option->name);
                    if (auto* PC = OwnerController.Get())
                        if (auto* WA = PC->GetWorldActor()) WA->SetNativeGameOption(Name, Option->default_value);
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("D"))) ]
            ]
        ];
        *EnumChoiceButtonWeak = EnumChoiceButton;
    }

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f)
            [
                SNew(STextBlock).Text_Lambda([this, GetVisibleOptionIndices]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const auto* Snapshot = WA ? &WA->GetNativeOpenTTDSnapshot() : nullptr;
                    if (!Snapshot) return FText::FromString(TEXT("OpenTTD settings: waiting for native snapshot"));
                    const TCHAR* Category = NativeGameOptionsCategoryFilter == 1 ? TEXT("Basic") :
                        NativeGameOptionsCategoryFilter == 2 ? TEXT("Advanced") :
                        NativeGameOptionsCategoryFilter == 8 ? TEXT("Changed vs default") :
                        NativeGameOptionsCategoryFilter == 16 ? TEXT("Changed vs new game") : TEXT("All");
                    const TCHAR* Scope = NativeGameOptionsScopeFilter == 1 ? TEXT("game") :
                        NativeGameOptionsScopeFilter == 2 ? TEXT("company") :
                        NativeGameOptionsScopeFilter == 3 ? TEXT("client") : TEXT("all scopes");
                    return FText::FromString(FString::Printf(TEXT("OpenTTD Settings - %s / %s (%d entries)"),
                        Category, Scope, GetVisibleOptionIndices().Num()));
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsPage > 0; })
                .OnClicked_Lambda([this, GetVisibleOptionIndices]() -> FReply
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (WA)
                    {
                        const int32 Total = GetVisibleOptionIndices().Num();
                        const int32 LastPage = FMath::Max(0, (Total + PageSize - 1) / PageSize - 1);
                        NativeGameOptionsPage = FMath::Max(0, NativeGameOptionsPage - 1);
                        NativeGameOptionsPage = FMath::Min(NativeGameOptionsPage, LastPage);
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev"))) ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SNew(SButton).IsEnabled_Lambda([this, GetVisibleOptionIndices]()
                {
                    const int32 LastPage = FMath::Max(0, (GetVisibleOptionIndices().Num() + PageSize - 1) / PageSize - 1);
                    return NativeGameOptionsPage < LastPage;
                })
                .OnClicked_Lambda([this, GetVisibleOptionIndices]() -> FReply
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (WA)
                    {
                        const int32 Total = GetVisibleOptionIndices().Num();
                        const int32 LastPage = FMath::Max(0, (Total + PageSize - 1) / PageSize - 1);
                        NativeGameOptionsPage = FMath::Clamp(NativeGameOptionsPage + 1, 0, LastPage);
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ]
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(2.0f, 2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsCategoryFilter != 1; })
                .OnClicked_Lambda([this]() { NativeGameOptionsCategoryFilter = 1; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Basic"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsCategoryFilter != 2; })
                .OnClicked_Lambda([this]() { NativeGameOptionsCategoryFilter = 2; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Advanced"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsCategoryFilter != 4; })
                .OnClicked_Lambda([this]() { NativeGameOptionsCategoryFilter = 4; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("All"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsCategoryFilter != 8; })
                .OnClicked_Lambda([this]() { NativeGameOptionsCategoryFilter = 8; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Changed vs default"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsCategoryFilter != 16; })
                .OnClicked_Lambda([this]() { NativeGameOptionsCategoryFilter = 16; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Changed vs new game"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(2.0f, 2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsScopeFilter != 0; })
                .OnClicked_Lambda([this]() { NativeGameOptionsScopeFilter = 0; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("All scopes"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsScopeFilter != 1; })
                .OnClicked_Lambda([this]() { NativeGameOptionsScopeFilter = 1; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Game"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsScopeFilter != 2; })
                .OnClicked_Lambda([this]() { NativeGameOptionsScopeFilter = 2; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Company"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeGameOptionsScopeFilter != 3; })
                .OnClicked_Lambda([this]() { NativeGameOptionsScopeFilter = 3; NativeGameOptionsPage = 0; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Client"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(3.0f, 2.0f)
        [
            SNew(SEditableTextBox)
            .HintText(FText::FromString(TEXT("Search setting names, titles, or help")))
            .Text_Lambda([this]() { return FText::FromString(NativeGameOptionsSearch); })
            .OnTextChanged_Lambda([this](const FText& Text)
            {
                NativeGameOptionsSearch = Text.ToString();
                NativeGameOptionsPage = 0;
            })
        ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SBox).HeightOverride(440.0f) [ Rows ] ];
}

TSharedRef<SWidget> STtdHudWidget::BuildOptionsPanel()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetOptionsVisibility)
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.09f, 0.13f, 0.16f, 0.96f))
        .Padding(FMargin(10.0f, 8.0f))
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== OpenTTD Settings ==="))) ]
                + SHorizontalBox::Slot().AutoWidth()
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowOptionsWindow = false; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[BuildNativeStringGameOptionsCatalog()]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)[BuildNativeGameOptionsCatalog()]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->SetSunTimePreset(0); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Morning"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->SetSunTimePreset(1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Midday"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->SetSunTimePreset(2); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Golden Hr"))) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* Cam = Cast<ATtdCameraPawn>(PC->GetPawn())) Cam->PanSpeed = 9000.0f; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Cam Slow"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* Cam = Cast<ATtdCameraPawn>(PC->GetPawn())) Cam->PanSpeed = 14000.0f; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Cam Norm"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* Cam = Cast<ATtdCameraPawn>(PC->GetPawn())) Cam->PanSpeed = 22000.0f; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Cam Fast"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->bShowFloatingSigns = !WA->bShowFloatingSigns; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Toggle Signs"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->bRightHandTraffic = !WA->bRightHandTraffic; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Drive R/L"))) ] ]
            ]
        ];
}

void STtdHudWidget::InitializeNativeNewGameWorldOptions()
{
    if (bNativeNewGameWorldOptionsInitialized) return;
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return;
    const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
    NativeNewGameMapX = FMath::Clamp<uint8>(Snapshot.NewGameMapX, 6, 12);
    NativeNewGameMapY = FMath::Clamp<uint8>(Snapshot.NewGameMapY, 6, 12);
    NativeNewGameLandscape = FMath::Min<uint8>(Snapshot.Landscape, 3);
    NativeNewGameGenerator = FMath::Min<uint8>(Snapshot.LandGenerator, 1);
    NativeNewGameSmoothness = FMath::Min<uint8>(Snapshot.TerrainSmoothness, 3);
    NativeNewGameVariety = FMath::Min<uint8>(Snapshot.TerrainVariety, 3);
    NativeScenarioLandGenerator = NativeNewGameGenerator;
    NativeScenarioSmoothness = NativeNewGameSmoothness;
    NativeScenarioVariety = FMath::Min<uint8>(Snapshot.TerrainVariety, 5);
    NativeNewGameTowns = FMath::Min<uint8>(Snapshot.NumberTowns, 4);
    NativeNewGameIndustries = FMath::Min<uint8>(Snapshot.IndustryDensity, 6);
    NativeNewGameAverageHeight = FMath::Min<uint8>(Snapshot.AverageHeight, 3);
    NativeNewGameRivers = FMath::Min<uint8>(Snapshot.AmountOfRivers, 3);
    NativeNewGameTerrainType = FMath::Min<uint8>(Snapshot.TerrainType, 5);
    NativeNewGameSeaLakes = FMath::Min<uint8>(Snapshot.SeaLakes, 4);
    NativeNewGameCustomTerrain = FMath::Clamp<uint8>(Snapshot.CustomTerrainType, 1, 255);
    NativeNewGameCustomSeaLevel = FMath::Clamp<uint8>(Snapshot.CustomSeaLevel, 1, 90);
    NativeNewGameCustomTowns = FMath::Clamp<uint16>(Snapshot.CustomTownNumber, 1, 5000);
    NativeNewGameCustomIndustries = FMath::Clamp<uint16>(Snapshot.CustomIndustryNumber, 1, 64000);
    NativeNewGameSeed = Snapshot.GenerationSeed;
    NativeNewGameSnowCoverage = FMath::Min<uint8>(Snapshot.SnowCoverage, 100);
    NativeNewGameDesertCoverage = FMath::Min<uint8>(Snapshot.DesertCoverage, 100);
    NativeNewGameWaterBorders = Snapshot.WaterBorders;
    NativeNewGameWaterBorderPreset = FMath::Min<uint8>(Snapshot.WaterBorderPreset, 2);
    bNativeNewGameFreeformEdges = Snapshot.bFreeformEdges;
    NativeNewGameStartingYear = FMath::Clamp(Snapshot.StartingYear, 0, 5000000);
    bNativeNewGameStartingYearInitialized = true;
    bNativeNewGameWorldOptionsInitialized = true;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeNewsPanel()
{
    TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    for (int32 Index = 0; Index < static_cast<int32>(Ttd3dBridge::MAX_NEWS_ITEMS); ++Index)
    {
        Rows->AddSlot().AutoHeight().Padding(3.0f, 2.0f)
        [
            SNew(SButton)
            .HAlign(HAlign_Left)
            .IsEnabled_Lambda([this, Index]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!WA) return false;
                const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
                return Snapshot.News.IsValidIndex(Index) && Snapshot.News[Index].ref1_tile < Snapshot.MapWidth * Snapshot.MapHeight;
            })
            .OnClicked_Lambda([this, Index]() -> FReply
            {
                auto* PC = OwnerController.Get();
                auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (PC && WA)
                {
                    const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
                    if (Snapshot.News.IsValidIndex(Index) && Snapshot.MapWidth > 0)
                    {
                        const uint32 Tile = Snapshot.News[Index].ref1_tile;
                        if (Tile < Snapshot.MapWidth * Snapshot.MapHeight)
                            PC->JumpCameraToTile({static_cast<int32>(Tile % Snapshot.MapWidth), static_cast<int32>(Tile / Snapshot.MapWidth), 0});
                    }
                }
                return FReply::Handled();
            })
            .Visibility_Lambda([this, Index]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && WA->GetNativeOpenTTDSnapshot().News.IsValidIndex(Index) ? EVisibility::Visible : EVisibility::Collapsed;
            })
            [ SNew(STextBlock).AutoWrapText(true).Text_Lambda([this, Index]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!WA) return FText::GetEmpty();
                const auto& News = WA->GetNativeOpenTTDSnapshot().News;
                if (!News.IsValidIndex(Index)) return FText::GetEmpty();
                const auto& Item = News[Index];
                static const TCHAR* NewsTypeNames[] = {
                    TEXT("Vehicle arrival"), TEXT("Competitor arrival"), TEXT("Accident"), TEXT("Competitor accident"),
                    TEXT("Company news"), TEXT("Industry opened"), TEXT("Industry closed"), TEXT("Economy"),
                    TEXT("Company industry"), TEXT("Competitor industry"), TEXT("Industry production"), TEXT("Advice"),
                    TEXT("New vehicles"), TEXT("Cargo acceptance"), TEXT("Subsidy"), TEXT("Town news")
                };
                const TCHAR* TypeName = Item.type < UE_ARRAY_COUNT(NewsTypeNames) ? NewsTypeNames[Item.type] : TEXT("News");
                const int32 HeadlineLength = static_cast<int32>(std::strlen(Item.headline));
                FUTF8ToTCHAR Headline(Item.headline, HeadlineLength);
                return FText::FromString(FString::Printf(TEXT("%04d-%02d-%02d  [%s] %s"),
                    Item.year, static_cast<uint32>(Item.month) + 1, Item.day, TypeName,
                    *FString(Headline.Length(), Headline.Get())));
            }) ]
        ];
    }

    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            return WA && WA->IsNativeOpenTTDViewActive() && PC->bShowNativeNewsWindow ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
        .Padding(1.0f)
        [
            SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
            .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f))
            .Padding(10.0f)
            [
                SNew(SBox).WidthOverride(460.0f).HeightOverride(420.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [ MakeTtdFramedHeader(ETtdHudIcon::News, TEXT("NEWS HISTORY"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeNewsWindow = false; return FReply::Handled(); })) ]
                    + SVerticalBox::Slot().FillHeight(1.0f)
                    [
                        SNew(SBorder)
                        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                        .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                        .Padding(FMargin(6.0f, 4.0f))
                        [ SNew(SScrollBox) + SScrollBox::Slot()[ Rows ] ]
                    ]
                ]
            ]
        ];
}

const TArray<int32>& STtdHudWidget::GetNativeMultiplayerServerRows(const FTtdOpenTTDRegionSnapshot& Snapshot, const FString& Filter) const
{
    const uint32 Crc = Snapshot.MultiplayerServers.IsEmpty() ? 0 : FCrc::MemCrc32(
        Snapshot.MultiplayerServers.GetData(), Snapshot.MultiplayerServers.Num() * sizeof(Ttd3dBridge::MultiplayerServerRecord));
    if (Crc == NativeMultiplayerServerRowsCrc && Snapshot.MultiplayerServerOffset == NativeMultiplayerServerRowsOffset &&
        NativeMultiplayerServerSortMode == NativeMultiplayerServerRowsSortMode && Filter == NativeMultiplayerServerRowsFilter)
        return NativeMultiplayerServerRowIndices;

    NativeMultiplayerServerRowsCrc = Crc;
    NativeMultiplayerServerRowsOffset = Snapshot.MultiplayerServerOffset;
    NativeMultiplayerServerRowsSortMode = NativeMultiplayerServerSortMode;
    NativeMultiplayerServerRowsFilter = Filter;
    NativeMultiplayerServerRowIndices.Reset();
    for (int32 Index = 0; Index < Snapshot.MultiplayerServers.Num(); ++Index)
    {
        const auto& Server = Snapshot.MultiplayerServers[Index];
        const FString Searchable = FString::Printf(TEXT("%s %s %s"),
            *NativeMultiplayerRecordString(Server.server_name, sizeof(Server.server_name)),
            *NativeMultiplayerRecordString(Server.address, sizeof(Server.address)),
            *NativeMultiplayerRecordString(Server.revision, sizeof(Server.revision)));
        if (Filter.IsEmpty() || Searchable.Contains(Filter, ESearchCase::IgnoreCase))
            NativeMultiplayerServerRowIndices.Add(Index);
    }

    const int32 SortField = NativeMultiplayerServerSortMode % 6;
    const bool bDescending = NativeMultiplayerServerSortMode >= 6;
    NativeMultiplayerServerRowIndices.Sort([&Snapshot, SortField, bDescending](int32 LeftIndex, int32 RightIndex)
    {
        const auto& A = Snapshot.MultiplayerServers[LeftIndex];
        const auto& B = Snapshot.MultiplayerServers[RightIndex];
        int32 Order = 0;
        switch (SortField)
        {
        case 0:
            Order = NativeMultiplayerRecordString(A.server_name, sizeof(A.server_name)).Compare(
                NativeMultiplayerRecordString(B.server_name, sizeof(B.server_name)), ESearchCase::IgnoreCase);
            break;
        case 1: Order = A.clients_on == B.clients_on ? 0 : (A.clients_on < B.clients_on ? -1 : 1); break;
        case 2:
        {
            const uint32 AreaA = static_cast<uint32>(A.map_width) * A.map_height;
            const uint32 AreaB = static_cast<uint32>(B.map_width) * B.map_height;
            Order = AreaA == AreaB ? 0 : (AreaA < AreaB ? -1 : 1);
            break;
        }
        case 3: Order = A.calendar_date == B.calendar_date ? 0 : (A.calendar_date < B.calendar_date ? -1 : 1); break;
        case 4: Order = A.ticks_playing == B.ticks_playing ? 0 : (A.ticks_playing < B.ticks_playing ? -1 : 1); break;
        case 5:
        {
            const bool bUnknownA = NativeMultiplayerRecordString(A.revision, sizeof(A.revision)).IsEmpty();
            const bool bUnknownB = NativeMultiplayerRecordString(B.revision, sizeof(B.revision)).IsEmpty();
            Order = static_cast<int32>(bUnknownA) - static_cast<int32>(bUnknownB);
            if (Order == 0)
            {
                const bool bVersionCompatibleA = (A.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_VERSION_COMPATIBLE) != 0;
                const bool bVersionCompatibleB = (B.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_VERSION_COMPATIBLE) != 0;
                Order = static_cast<int32>(bVersionCompatibleB) - static_cast<int32>(bVersionCompatibleA);
            }
            if (Order == 0)
            {
                const bool bContentCompatibleA = (A.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_CONTENT_COMPATIBLE) != 0;
                const bool bContentCompatibleB = (B.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_CONTENT_COMPATIBLE) != 0;
                Order = static_cast<int32>(bContentCompatibleB) - static_cast<int32>(bContentCompatibleA);
            }
            if (Order == 0)
            {
                const bool bPasswordA = (A.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_PASSWORD) != 0;
                const bool bPasswordB = (B.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_PASSWORD) != 0;
                Order = static_cast<int32>(bPasswordA) - static_cast<int32>(bPasswordB);
            }
            if (Order == 0) Order = static_cast<int32>(B.clients_on) - static_cast<int32>(A.clients_on);
            if (Order == 0) Order = static_cast<int32>(B.clients_max) - static_cast<int32>(A.clients_max);
            if (Order == 0)
                Order = NativeMultiplayerRecordString(B.server_name, sizeof(B.server_name)).Compare(
                    NativeMultiplayerRecordString(A.server_name, sizeof(A.server_name)), ESearchCase::IgnoreCase);
            break;
        }
        }
        if (Order == 0)
            Order = NativeMultiplayerRecordString(A.address, sizeof(A.address)).Compare(
                NativeMultiplayerRecordString(B.address, sizeof(B.address)), ESearchCase::IgnoreCase);
        return bDescending ? Order > 0 : Order < 0;
    });
    return NativeMultiplayerServerRowIndices;
}

void STtdHudWidget::CycleNativeMultiplayerServerSort()
{
    NativeMultiplayerServerSortMode = (NativeMultiplayerServerSortMode + 1) % 12;
    NativeMultiplayerServerRowsSortMode = INDEX_NONE;
}

FText STtdHudWidget::GetNativeMultiplayerServerSortLabel() const
{
    static const TCHAR* Names[] = { TEXT("Name"), TEXT("Players"), TEXT("Map size"), TEXT("Date"), TEXT("Play time"), TEXT("Joinability") };
    const int32 Field = NativeMultiplayerServerSortMode % UE_ARRAY_COUNT(Names);
    return FText::FromString(FString::Printf(TEXT("Sort: %s (%s)"), Names[Field],
        NativeMultiplayerServerSortMode >= UE_ARRAY_COUNT(Names) ? TEXT("descending") : TEXT("ascending")));
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeMultiplayerWidget()
{
    const TSharedRef<FNativeMultiplayerWidgetControls> Controls = MakeShared<FNativeMultiplayerWidgetControls>();
    TSharedPtr<SEditableTextBox> AddressBox;
    TSharedPtr<SEditableTextBox> ClientNameBox;
    TSharedPtr<SEditableTextBox> PasswordBox;
    TSharedPtr<SEditableTextBox> ChallengePasswordBox;
    TSharedPtr<SEditableTextBox> HostNameBox;
    TSharedPtr<SEditableTextBox> HostPasswordBox;
    TSharedPtr<SEditableTextBox> FilterBox;
    TSharedPtr<SEditableTextBox> ChatBox;
    TSharedPtr<SEditableTextBox> ChatRecipientBox;
    const auto GetSnapshot = [this, Controls]() -> const FTtdOpenTTDRegionSnapshot*
    {
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        return WA && PC->IsNativeOpenTTDViewportMode() ? &WA->GetNativeOpenTTDSnapshot() : nullptr;
    };
    const auto BuildNewGameOptions = [this, Controls]()
    {
        FTtdOpenTTDNewGameOptions Options;
        Options.MapX = NativeNewGameMapX;
        Options.MapY = NativeNewGameMapY;
        Options.Landscape = NativeNewGameLandscape;
        Options.LandGenerator = NativeNewGameGenerator;
        Options.Smoothness = NativeNewGameSmoothness;
        Options.Variety = NativeNewGameVariety;
        Options.NumberTowns = NativeNewGameTowns;
        Options.IndustryDensity = NativeNewGameIndustries;
        Options.AverageHeight = NativeNewGameAverageHeight;
        Options.AmountOfRivers = NativeNewGameRivers;
        Options.TerrainType = NativeNewGameTerrainType;
        Options.SeaLakes = NativeNewGameSeaLakes;
        Options.CustomTerrainType = NativeNewGameCustomTerrain;
        Options.CustomSeaLevel = NativeNewGameCustomSeaLevel;
        Options.CustomTownNumber = NativeNewGameCustomTowns;
        Options.CustomIndustryNumber = NativeNewGameCustomIndustries;
        Options.GenerationSeed = NativeNewGameSeed;
        Options.StartingYear = NativeNewGameStartingYear;
        Options.SnowCoverage = NativeNewGameSnowCoverage;
        Options.DesertCoverage = NativeNewGameDesertCoverage;
        Options.WaterBorders = NativeNewGameWaterBorders;
        Options.WaterBorderPreset = NativeNewGameWaterBorderPreset;
        Options.FreeformEdges = bNativeNewGameFreeformEdges ? 1 : 0;
        return Options;
    };
    const auto IsJoinInProgress = [Controls](Ttd3dBridge::MultiplayerJoinState State)
    {
        return State >= Ttd3dBridge::MultiplayerJoinState::Connecting &&
            State <= Ttd3dBridge::MultiplayerJoinState::RegisteringCompany;
    };
    const auto IsNativeClientDisconnected = [this, GetSnapshot, IsJoinInProgress, Controls]()
    {
        const auto* Snapshot = GetSnapshot();
        if (!Snapshot) return EVisibility::Collapsed;
        const auto State = static_cast<Ttd3dBridge::MultiplayerJoinState>(Snapshot->Multiplayer.state);
        const bool bCanRetry = State == Ttd3dBridge::MultiplayerJoinState::Disconnected ||
            State == Ttd3dBridge::MultiplayerJoinState::Failed;
        return !Snapshot->bNativeNetworking && bCanRetry && !IsJoinInProgress(State)
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    const auto IsNativeHostedServer = [GetSnapshot, Controls]()
    {
        const auto* Snapshot = GetSnapshot();
        return Snapshot && Snapshot->bNativeNetworking && Snapshot->bNativeNetworkServer
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    const auto IsNativeHostStartAvailable = [GetSnapshot, IsNativeClientDisconnected, Controls]()
    {
        const auto* Snapshot = GetSnapshot();
        return Snapshot && Snapshot->NativeGameMode == 0 && IsNativeClientDisconnected() == EVisibility::Visible
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    const auto IsNativeHostSetupVisible = [this, IsNativeHostStartAvailable, Controls]()
    {
        return IsNativeHostStartAvailable() == EVisibility::Visible && bShowNativeHostSetup
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    const auto GetStatusText = [this, GetSnapshot, Controls]() -> FText
    {
        const auto* Snapshot = GetSnapshot();
        if (!Snapshot) return FText::GetEmpty();
        const auto& M = Snapshot->Multiplayer;
        const auto State = static_cast<Ttd3dBridge::MultiplayerJoinState>(M.state);
        if (bNativeMultiplayerJoinQueued && M.attempt_id != NativeMultiplayerPendingAttemptId)
            bNativeMultiplayerJoinQueued = false;
        if (State != Ttd3dBridge::MultiplayerJoinState::PasswordRequired)
            bNativeMultiplayerPasswordSubmitQueued = false;
        if (bNativeMultiplayerJoinQueued)
            return FText::FromString(TEXT("Submitting multiplayer connection request…"));
        if (State == Ttd3dBridge::MultiplayerJoinState::PasswordRequired && bNativeMultiplayerPasswordSubmitQueued)
            return FText::FromString(TEXT("Submitting server password…"));
        switch (State)
        {
        case Ttd3dBridge::MultiplayerJoinState::Connecting:
            return FText::FromString(TEXT("Resolving address and connecting to server…"));
        case Ttd3dBridge::MultiplayerJoinState::Authorizing:
            return FText::FromString(TEXT("Authenticating with the server…"));
        case Ttd3dBridge::MultiplayerJoinState::WaitingForClients:
            return FText::Format(FText::FromString(TEXT("Waiting for {0} client(s) to finish downloading the map…")),
                FText::AsNumber(M.waiting_clients));
        case Ttd3dBridge::MultiplayerJoinState::DownloadingMap:
            if (M.bytes_total == 0) return FText::FromString(TEXT("Downloading map…"));
            return FText::Format(FText::FromString(TEXT("Downloading map: {0} / {1} bytes")),
                FText::AsNumber(M.bytes_received), FText::AsNumber(M.bytes_total));
        case Ttd3dBridge::MultiplayerJoinState::ProcessingMap:
            return FText::FromString(TEXT("Loading the server map…"));
        case Ttd3dBridge::MultiplayerJoinState::RegisteringCompany:
            return FText::FromString(TEXT("Registering your company…"));
        case Ttd3dBridge::MultiplayerJoinState::PasswordRequired:
            return FText::FromString(TEXT("This server requires a password. Enter it below and submit to continue."));
        case Ttd3dBridge::MultiplayerJoinState::Connected:
            return FText::FromString(TEXT("Connected to the OpenTTD multiplayer game."));
        case Ttd3dBridge::MultiplayerJoinState::Failed:
            switch (static_cast<Ttd3dBridge::MultiplayerError>(M.error))
            {
            case Ttd3dBridge::MultiplayerError::ConnectionFailed:
                return FText::FromString(TEXT("Could not connect to that server. Check the address and try again."));
            case Ttd3dBridge::MultiplayerError::ServerFull:
                return FText::FromString(TEXT("The server is full."));
            case Ttd3dBridge::MultiplayerError::ServerBanned:
                return FText::FromString(TEXT("You are banned from this server."));
            case Ttd3dBridge::MultiplayerError::ServerRejected:
                return FText::FromString(TEXT("The server rejected the connection. Check its password and requirements."));
            case Ttd3dBridge::MultiplayerError::ConnectionLost:
                return FText::FromString(TEXT("The connection to the server was lost."));
            case Ttd3dBridge::MultiplayerError::Desync:
                return FText::FromString(TEXT("The connection ended because the game desynchronized."));
            case Ttd3dBridge::MultiplayerError::Savegame:
                return FText::FromString(TEXT("The server map could not be loaded."));
            case Ttd3dBridge::MultiplayerError::NewGRFMismatch:
                return FText::FromString(TEXT("The server's content does not match this client."));
            case Ttd3dBridge::MultiplayerError::MalformedPacket:
                return FText::FromString(TEXT("The server sent invalid data."));
            default:
                return FText::FromString(TEXT("Could not join the server. Try again."));
            }
        case Ttd3dBridge::MultiplayerJoinState::Disconnected:
        default:
            return bNativeMultiplayerJoinQueued
                ? FText::FromString(TEXT("Submitting the join request…"))
                : FText::GetEmpty();
        }
    };
    const auto GetSelectedServer = [this, GetSnapshot, Controls]() -> const Ttd3dBridge::MultiplayerServerRecord*
    {
        const auto* Snapshot = GetSnapshot();
        if (!Snapshot || Controls->SelectedServerAddress.IsEmpty()) return nullptr;
        for (const auto& Server : Snapshot->MultiplayerServers)
        {
            if (NativeMultiplayerRecordString(Server.address, sizeof(Server.address)) == Controls->SelectedServerAddress)
                return &Server;
        }
        return nullptr;
    };
    const auto GetVisibleServerRows = [this, GetSnapshot, Controls]() -> const TArray<int32>*
    {
        const auto* Snapshot = GetSnapshot();
        return Snapshot ? &GetNativeMultiplayerServerRows(*Snapshot, Controls->FilterBox != nullptr ? Controls->FilterBox->GetText().ToString().TrimStartAndEnd() : FString()) : nullptr;
    };
    const auto GetJoinEnabled = [this, GetSnapshot, GetSelectedServer, Controls]()
    {
        const auto* Snapshot = GetSnapshot();
        if (!Snapshot || Snapshot->bNativeNetworking || bNativeMultiplayerJoinQueued) return false;
        const auto State = static_cast<Ttd3dBridge::MultiplayerJoinState>(Snapshot->Multiplayer.state);
        if (State >= Ttd3dBridge::MultiplayerJoinState::Connecting &&
            State <= Ttd3dBridge::MultiplayerJoinState::RegisteringCompany) return false;
        if (!Controls->SelectedServerAddress.IsEmpty())
        {
            const auto* Server = GetSelectedServer();
            if (!Server || Server->status != static_cast<uint32>(Ttd3dBridge::MultiplayerServerStatus::Online) ||
                (Server->flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_VERSION_COMPATIBLE) == 0 ||
                (Server->flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_CONTENT_COMPATIBLE) == 0 ||
                (Server->clients_max != 0 && Server->clients_on >= Server->clients_max)) return false;
        }
        return Controls->AddressBox != nullptr && !Controls->AddressBox->GetText().IsEmpty() &&
            Controls->ClientNameBox != nullptr && !Controls->ClientNameBox->GetText().IsEmpty();
    };
    const auto GetFilteredServerCount = [GetVisibleServerRows, Controls]()
    {
        const auto* Rows = GetVisibleServerRows();
        return Rows ? Rows->Num() : 0;
    };
    const auto ClearServerSelection = [this, Controls]()
    {
        if (Controls->AddressBox != nullptr &&
            Controls->AddressBox->GetText().ToString() == Controls->SelectedServerAddress)
            Controls->AddressBox->SetText(FText::GetEmpty());
        Controls->SelectedServerAddress.Reset();
    };
    const auto GetServerRowText = [this, GetSnapshot, Controls](int32 Index, bool bDetails)
    {
        const auto* Snapshot = GetSnapshot();
        if (!Snapshot || !Snapshot->MultiplayerServers.IsValidIndex(Index)) return FText::GetEmpty();
        const auto& Server = Snapshot->MultiplayerServers[Index];
        const FString Name = NativeMultiplayerRecordString(Server.server_name, sizeof(Server.server_name));
        const FString Address = NativeMultiplayerRecordString(Server.address, sizeof(Server.address));
        const FString Revision = NativeMultiplayerRecordString(Server.revision, sizeof(Server.revision));
        const FString Status = NativeMultiplayerStatusLabel(Server.status);
        FString Compatibility;
        if ((Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_VERSION_COMPATIBLE) == 0)
            Compatibility += TEXT("version mismatch");
        if ((Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_CONTENT_COMPATIBLE) == 0)
        {
            if (!Compatibility.IsEmpty()) Compatibility += TEXT(", ");
            Compatibility += TEXT("content mismatch");
        }
        if (Compatibility.IsEmpty()) Compatibility = TEXT("compatible");
        const TCHAR* Landscape = Server.landscape == 0 ? TEXT("Temperate") :
            Server.landscape == 1 ? TEXT("Arctic") : Server.landscape == 2 ? TEXT("Tropical") :
            Server.landscape == 3 ? TEXT("Toyland") : TEXT("Unknown landscape");
        if (bDetails)
        {
            const uint64 PlaytimeSeconds = Server.ticks_playing / 37u; // OpenTTD uses 37 simulation ticks per second.
            const FString TickText = FString::Printf(TEXT("%llu:%02llu"),
                static_cast<unsigned long long>(PlaytimeSeconds / 3600u),
                static_cast<unsigned long long>((PlaytimeSeconds / 60u) % 60u));
            const FString DateText = NativeMultiplayerCalendarDate(Server.calendar_date);
            return FText::FromString(FString::Printf(TEXT("%s\n%s\n%s | %s\n%ux%u map, %s\n%u/%u clients, %u/%u companies, %u spectators%s\nDate %s | Play time %s | %s"),
                *Name, *Address, *Revision, *Status, Server.map_width, Server.map_height, Landscape,
                Server.clients_on, Server.clients_max, Server.companies_on, Server.companies_max, Server.spectators_on,
                (Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_PASSWORD) != 0 ? TEXT(" | password required") : TEXT(""),
                *DateText, *TickText, *Compatibility));
        }
        const FString SelectedPrefix = Address == Controls->SelectedServerAddress ? TEXT("Selected  ") : TEXT("");
        const FString Password = (Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_PASSWORD) != 0 ? TEXT(" | password") : TEXT("");
        const FString Dedicated = (Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_DEDICATED) != 0 ? TEXT(" | dedicated") : TEXT("");
        const FString Refreshing = (Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_REFRESHING) != 0 ? TEXT(" | checking") : TEXT("");
        return FText::FromString(FString::Printf(TEXT("%s%s\n%s | %s | %s | %ux%u | %u/%u players | %s%s%s%s"),
            *SelectedPrefix, *Name, *Address, *Status, *Revision, Server.map_width, Server.map_height,
            Server.clients_on, Server.clients_max, *Compatibility, *Password, *Dedicated, *Refreshing));
    };
    TSharedRef<SVerticalBox> ServerRows = SNew(SVerticalBox);
    for (int32 RowIndex = 0; RowIndex < static_cast<int32>(Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS); ++RowIndex)
    {
        ServerRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([GetVisibleServerRows, RowIndex, Controls]()
            {
                const auto* Rows = GetVisibleServerRows();
                return Rows && Rows->IsValidIndex(RowIndex)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .OnClicked_Lambda([this, GetSnapshot, GetVisibleServerRows, RowIndex, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                const auto* Rows = GetVisibleServerRows();
                if (Snapshot && Rows && Rows->IsValidIndex(RowIndex) &&
                    Snapshot->MultiplayerServers.IsValidIndex((*Rows)[RowIndex]) && Controls->AddressBox != nullptr)
                {
                    const FString Address = NativeMultiplayerRecordString(
                        Snapshot->MultiplayerServers[(*Rows)[RowIndex]].address,
                        sizeof(Snapshot->MultiplayerServers[(*Rows)[RowIndex]].address));
                    Controls->AddressBox->SetText(FText::FromString(Address));
                    Controls->SelectedServerAddress = Address;
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).AutoWrapText(true).Text_Lambda([GetServerRowText, GetVisibleServerRows, RowIndex, Controls]()
                {
                    const auto* Rows = GetVisibleServerRows();
                    return Rows && Rows->IsValidIndex(RowIndex) ? GetServerRowText((*Rows)[RowIndex], false) : FText::GetEmpty();
                }) ]
        ];
    }
    const auto IsNativeLobbyConnected = [GetSnapshot, Controls]()
    {
        const auto* Snapshot = GetSnapshot();
        return Snapshot && Snapshot->Multiplayer.state == static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::Connected)
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    TSharedRef<SVerticalBox> LobbyCompanyRows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < static_cast<int32>(Ttd3dBridge::MAX_MULTIPLAYER_COMPANIES); ++Row)
    {
        LobbyCompanyRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f)
            [ SNew(STextBlock).Text_Lambda([GetSnapshot, Row, Controls]()
                {
                    const auto* S = GetSnapshot();
                    if (!S || !S->MultiplayerCompanies.IsValidIndex(Row)) return FText::GetEmpty();
                    const auto& C = S->MultiplayerCompanies[Row];
                    return FText::FromString(FString::Printf(TEXT("Company %u: %s%s | %u clients%s"), C.company_id,
                        *NativeMultiplayerRecordString(C.name, sizeof(C.name)), (C.flags & Ttd3dBridge::MULTIPLAYER_COMPANY_FLAG_AI) ? TEXT(" (AI)") : TEXT(""), C.client_count,
                        (C.flags & Ttd3dBridge::MULTIPLAYER_COMPANY_FLAG_CAN_JOIN) ? TEXT("") : TEXT(" | unavailable")));
                }) ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton)
                .Visibility_Lambda([GetSnapshot, Row, IsNativeLobbyConnected, Controls]()
                {
                    const auto* S = GetSnapshot();
                    return IsNativeLobbyConnected() == EVisibility::Visible && S && S->MultiplayerCompanies.IsValidIndex(Row)
                        ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .IsEnabled_Lambda([GetSnapshot, Row, Controls]()
                {
                    const auto* S = GetSnapshot();
                    return S && S->MultiplayerCompanies.IsValidIndex(Row) && (S->MultiplayerCompanies[Row].flags & Ttd3dBridge::MULTIPLAYER_COMPANY_FLAG_CAN_JOIN) != 0;
                })
                .OnClicked_Lambda([this, GetSnapshot, Row, Controls]()
                {
                    const auto* S = GetSnapshot();
                    if (S && S->MultiplayerCompanies.IsValidIndex(Row))
                        if (ATtdPlayerController* PC = OwnerController.Get())
                            if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->RequestMoveNativeMultiplayerCompany(S->MultiplayerCompanies[Row].company_id);
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Join"))) ] ] ];
    }
    TSharedRef<SVerticalBox> LobbyClientRows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < static_cast<int32>(Ttd3dBridge::MAX_MULTIPLAYER_CLIENTS); ++Row)
    {
        LobbyClientRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(STextBlock).Visibility_Lambda([GetSnapshot, Row, IsNativeLobbyConnected, Controls]()
            {
                const auto* S = GetSnapshot();
                return IsNativeLobbyConnected() == EVisibility::Visible && S && S->MultiplayerClients.IsValidIndex(Row)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .Text_Lambda([GetSnapshot, Row, Controls]()
            {
                const auto* S = GetSnapshot();
                if (!S || !S->MultiplayerClients.IsValidIndex(Row)) return FText::GetEmpty();
                const auto& C = S->MultiplayerClients[Row];
                const FString Name = NativeMultiplayerRecordString(C.client_name, sizeof(C.client_name));
                const FString Place = (C.flags & Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_SPECTATOR) ? TEXT("Spectating") : FString::Printf(TEXT("Company %u"), C.company_id);
                return FText::FromString(FString::Printf(TEXT("#%u  %s%s — %s"), C.client_id, *Name,
                    (C.flags & Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_LOCAL) ? TEXT(" (you)") : TEXT(""), *Place));
            }) ];
    }
    TSharedRef<SVerticalBox> LobbyChatRows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < static_cast<int32>(Ttd3dBridge::MAX_MULTIPLAYER_CHAT_MESSAGES); ++Row)
    {
        LobbyChatRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(STextBlock).AutoWrapText(true).Visibility_Lambda([GetSnapshot, Row, IsNativeLobbyConnected, Controls]()
            {
                const auto* S = GetSnapshot();
                return IsNativeLobbyConnected() == EVisibility::Visible && S && S->MultiplayerChat.IsValidIndex(Row)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ColorAndOpacity_Lambda([GetSnapshot, Row, Controls]()
            {
                const auto* S = GetSnapshot();
                if (!S || !S->MultiplayerChat.IsValidIndex(Row)) return FLinearColor::White;
                static const FLinearColor Colors[] = {
                    FLinearColor(0.35f,0.58f,1.0f), FLinearColor(0.76f,0.79f,0.82f), FLinearColor(1.0f,0.78f,0.2f),
                    FLinearColor(1.0f,0.22f,0.18f), FLinearColor(0.76f,0.42f,0.92f), FLinearColor(0.64f,0.43f,0.25f),
                    FLinearColor(1.0f,0.48f,0.08f), FLinearColor(0.25f,0.75f,0.32f), FLinearColor(1.0f,0.9f,0.22f),
                    FLinearColor(0.08f,0.48f,0.18f), FLinearColor(1.0f,0.9f,0.72f), FLinearColor(0.5f,0.3f,0.15f),
                    FLinearColor(1.0f,1.0f,1.0f), FLinearColor(0.35f,0.78f,1.0f), FLinearColor(0.52f,0.55f,0.6f),
                    FLinearColor(0.12f,0.25f,0.65f), FLinearColor(0.05f,0.05f,0.05f)
                };
                const uint32 NativeColour = S->MultiplayerChat[Row].colour & 0xFFu;
                return NativeColour < UE_ARRAY_COUNT(Colors) ? Colors[NativeColour] : FLinearColor::White;
            })
            .Text_Lambda([GetSnapshot, Row, Controls]()
            {
                const auto* S = GetSnapshot();
                return S && S->MultiplayerChat.IsValidIndex(Row)
                    ? FText::FromString(NativeMultiplayerRecordString(S->MultiplayerChat[Row].message, sizeof(S->MultiplayerChat[Row].message))) : FText::GetEmpty();
            }) ];
    }
    TSharedRef<SWidget> Widget = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock).Visibility_Lambda([GetSnapshot, Controls]()
            { const auto* S = GetSnapshot(); return S && S->NativeHostState == 3 ? EVisibility::Visible : EVisibility::Collapsed; })
            .AutoWrapText(true)
            .ColorAndOpacity(FLinearColor(1.0f, 0.35f, 0.25f, 1.0f))
            .Text_Lambda([GetSnapshot, Controls]()
            { const auto* S = GetSnapshot(); return FText::FromString(S && !S->NativeHostError.IsEmpty() ? S->NativeHostError : TEXT("OpenTTD could not start hosting.")); }) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock).AutoWrapText(true)
            .Visibility_Lambda(IsNativeHostedServer)
            .Text(FText::FromString(TEXT("Hosting an OpenTTD multiplayer game. Open this menu to stop hosting."))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda([GetSnapshot, IsNativeHostedServer, Controls]()
            { const auto* S = GetSnapshot(); return IsNativeHostedServer() == EVisibility::Visible && S && S->NativeHostVisibility == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [ SNew(STextBlock).AutoWrapText(true).Text_Lambda([GetSnapshot, Controls]()
                { const auto* S = GetSnapshot(); return Ttd3dNativeHostInviteCodeStatusText(S ? S->NativeHostInviteCodeState : 0, S ? S->NativeHostInviteCode : FString()); }) ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).Visibility_Lambda([GetSnapshot, Controls]()
                { const auto* S = GetSnapshot(); return S && S->NativeHostInviteCodeState == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                .OnClicked_Lambda([GetSnapshot, Controls]()
                { if (const auto* S = GetSnapshot(); S && S->NativeHostInviteCodeState == 2) FPlatformApplicationMisc::ClipboardCopy(*S->NativeHostInviteCode); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Copy invite code"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeHostedServer)
            + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 5.0f, 0.0f)
            [ SNew(SButton).OnClicked_Lambda([this, Controls]() { bConfirmStopNativeHost = !bConfirmStopNativeHost; return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this, Controls]() { return FText::FromString(bConfirmStopNativeHost ? TEXT("Cancel Stop") : TEXT("Stop Hosting")); }) ] ]
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [ SNew(STextBlock).Visibility_Lambda([this, IsNativeHostedServer, Controls]()
                { return IsNativeHostedServer() == EVisibility::Visible && bConfirmStopNativeHost ? EVisibility::Visible : EVisibility::Collapsed; })
                .AutoWrapText(true)
                .Text(FText::FromString(TEXT("Stopping returns to the menu and discards unsaved changes. Save first if you need this world."))) ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).Visibility_Lambda([this, IsNativeHostedServer, Controls]()
                { return IsNativeHostedServer() == EVisibility::Visible && bConfirmStopNativeHost ? EVisibility::Visible : EVisibility::Collapsed; })
                .OnClicked_Lambda([this, Controls]()
                {
                    if (ATtdPlayerController* PC = OwnerController.Get())
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && WA->StopNativeMultiplayerHost())
                        {
                            bConfirmStopNativeHost = false;
                            PC->bShowGameMenu = false;
                        }
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Stop and Discard"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeClientDisconnected)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 6.0f, 0.0f)
            [ SAssignNew(AddressBox, SEditableTextBox)
                .Text(FText::FromString(TEXT("localhost:3979")))
                .OnTextChanged_Lambda([this, Controls](const FText&) { Controls->SelectedServerAddress.Reset(); })
                .HintText(FText::FromString(TEXT("Server address or host:port"))) ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton)
                .ButtonColorAndOpacity(FLinearColor(0.15f, 0.38f, 0.52f, 1.0f))
                .IsEnabled_Lambda(GetJoinEnabled)
                .OnClicked_Lambda([this, GetSnapshot, Controls]() -> FReply
                {
                    if (ATtdPlayerController* PC = OwnerController.Get())
                    {
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && Controls->AddressBox != nullptr)
                        {
                            const auto* Snapshot = GetSnapshot();
                            NativeMultiplayerPendingAttemptId = Snapshot ? Snapshot->Multiplayer.attempt_id : 0;
                            bNativeMultiplayerJoinQueued = WA->ConnectNativeMultiplayer(
                                Controls->AddressBox->GetText().ToString(),
                                Controls->ClientNameBox != nullptr ? Controls->ClientNameBox->GetText().ToString() : FString(),
                                Controls->PasswordBox != nullptr ? Controls->PasswordBox->GetText().ToString() : FString(),
                                bNativeJoinAsSpectator);
                        }
                    }
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Join Multiplayer"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SNew(SButton).Visibility_Lambda(IsNativeHostStartAvailable)
            .OnClicked_Lambda([this, Controls]()
            {
                bShowNativeHostSetup = !bShowNativeHostSetup;
                bConfirmStopNativeHost = false;
                if (!bShowNativeHostSetup && Controls->HostPasswordBox != nullptr)
                    Controls->HostPasswordBox->SetText(FText::GetEmpty());
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this, Controls]() { return FText::FromString(bShowNativeHostSetup ? TEXT("Cancel Host Setup") : TEXT("Host a New Multiplayer World")); }) ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock).AutoWrapText(true)
            .Visibility_Lambda(IsNativeHostSetupVisible)
            .Text(FText::FromString(TEXT("Hosting generates a new world using the settings above. Save-game, scenario, and heightmap hosting are not available here yet."))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SAssignNew(HostNameBox, SEditableTextBox)
            .Visibility_Lambda(IsNativeHostSetupVisible)
            .Text(FText::FromString(TEXT("TTD3D OpenTTD Server")))
            .OnTextChanged_Lambda([this, Controls](const FText&) { NativeMultiplayerHostValidationError.Reset(); })
            .HintText(FText::FromString(TEXT("Server name (up to 79 UTF-8 bytes)"))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeHostSetupVisible)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Visibility"))) ]
            + SHorizontalBox::Slot().FillWidth(1.0f)
            [ SNew(SButton).OnClicked_Lambda([this, Controls]() { NativeMultiplayerHostVisibility = (NativeMultiplayerHostVisibility + 1) % 3; return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this, Controls]()
                    {
                        static const TCHAR* Names[] = { TEXT("Local (LAN only)"), TEXT("Public"), TEXT("Invite only") };
                        return FText::FromString(Names[FMath::Min<uint8>(NativeMultiplayerHostVisibility, 2)]);
                    }) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeHostSetupVisible)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
            [ SNew(STextBlock).Text_Lambda([this, Controls]() { return FText::FromString(FString::Printf(TEXT("Maximum clients: %u"), NativeMultiplayerHostMaxClients)); }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
            [ SNew(SButton).IsEnabled_Lambda([this, Controls]() { return NativeMultiplayerHostMaxClients > 2; })
                .OnClicked_Lambda([this, Controls]() { NativeMultiplayerHostMaxClients = FMath::Max<uint32>(2, NativeMultiplayerHostMaxClients - 1); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("-"))) ] ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).IsEnabled_Lambda([this, Controls]() { return NativeMultiplayerHostMaxClients < 255; })
                .OnClicked_Lambda([this, Controls]() { NativeMultiplayerHostMaxClients = FMath::Min<uint32>(255, NativeMultiplayerHostMaxClients + 1); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("+"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeHostSetupVisible)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
            [ SNew(STextBlock).Text_Lambda([this, Controls]() { return FText::FromString(FString::Printf(TEXT("Maximum companies: %u"), NativeMultiplayerHostMaxCompanies)); }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
            [ SNew(SButton).IsEnabled_Lambda([this, Controls]() { return NativeMultiplayerHostMaxCompanies > 1; })
                .OnClicked_Lambda([this, Controls]() { NativeMultiplayerHostMaxCompanies = FMath::Max<uint32>(1, NativeMultiplayerHostMaxCompanies - 1); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("-"))) ] ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).IsEnabled_Lambda([this, Controls]() { return NativeMultiplayerHostMaxCompanies < 15; })
                .OnClicked_Lambda([this, Controls]() { NativeMultiplayerHostMaxCompanies = FMath::Min<uint32>(15, NativeMultiplayerHostMaxCompanies + 1); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("+"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SAssignNew(HostPasswordBox, SEditableTextBox)
            .Visibility_Lambda(IsNativeHostSetupVisible)
            .IsPassword(true)
            .OnTextChanged_Lambda([this, Controls](const FText&) { NativeMultiplayerHostValidationError.Reset(); })
            .HintText(FText::FromString(TEXT("Optional alphanumeric server password (up to 32 characters)"))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(STextBlock).AutoWrapText(true)
            .Visibility_Lambda([this, IsNativeHostSetupVisible, Controls]()
            { return IsNativeHostSetupVisible() == EVisibility::Visible && !NativeMultiplayerHostValidationError.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
            .ColorAndOpacity(FLinearColor(1.0f, 0.42f, 0.36f))
            .Text_Lambda([this, Controls]() { return FText::FromString(NativeMultiplayerHostValidationError); }) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SButton).Visibility_Lambda(IsNativeHostSetupVisible)
            .OnClicked_Lambda([this, BuildNewGameOptions, Controls]()
            {
                NativeMultiplayerHostValidationError.Reset();
                if (Controls->HostNameBox == nullptr || Controls->HostPasswordBox == nullptr) return FReply::Handled();
                const FString ServerName = Controls->HostNameBox->GetText().ToString().TrimStartAndEnd();
                FTCHARToUTF8 ServerNameUtf8(*ServerName);
                if (ServerNameUtf8.Length() <= 0)
                {
                    NativeMultiplayerHostValidationError = TEXT("Enter a server name.");
                    return FReply::Handled();
                }
                if (ServerNameUtf8.Length() >= Ttd3dBridge::MAX_MULTIPLAYER_HOST_NAME_BYTES)
                {
                    NativeMultiplayerHostValidationError = TEXT("Server name must be 79 UTF-8 bytes or fewer.");
                    return FReply::Handled();
                }
                Ttd3dBridge::MultiplayerHostConfigRecord HostConfig{};
                HostConfig.visibility = NativeMultiplayerHostVisibility;
                HostConfig.max_clients = NativeMultiplayerHostMaxClients;
                HostConfig.max_companies = NativeMultiplayerHostMaxCompanies;
                FMemory::Memcpy(HostConfig.server_name, ServerNameUtf8.Get(), ServerNameUtf8.Length());
                const FString Password = Controls->HostPasswordBox->GetText().ToString();
                FTCHARToUTF8 PasswordUtf8(*Password);
                if (PasswordUtf8.Length() >= Ttd3dBridge::MAX_MULTIPLAYER_HOST_PASSWORD_BYTES)
                {
                    NativeMultiplayerHostValidationError = TEXT("Server password must be 32 characters or fewer.");
                    return FReply::Handled();
                }
                for (const TCHAR Character : Password)
                {
                    const bool bAlphanumeric = (Character >= TEXT('A') && Character <= TEXT('Z')) ||
                        (Character >= TEXT('a') && Character <= TEXT('z')) ||
                        (Character >= TEXT('0') && Character <= TEXT('9'));
                    if (!bAlphanumeric)
                    {
                        NativeMultiplayerHostValidationError = TEXT("OpenTTD server passwords can contain letters and digits only.");
                        return FReply::Handled();
                    }
                }
                if (ATtdPlayerController* PC = OwnerController.Get())
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA &&
                        WA->StartNativeMultiplayerHost(BuildNewGameOptions(), HostConfig, Password))
                    {
                        Controls->HostPasswordBox->SetText(FText::GetEmpty());
                        bShowNativeHostSetup = false;
                        PC->bShowGameMenu = false;
                    }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Generate World and Host"))) ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SNew(STextBlock).Text(FText::FromString(TEXT("Server Browser"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
            .Visibility_Lambda(IsNativeClientDisconnected) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox)
            .Visibility_Lambda(IsNativeClientDisconnected)
            + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
            [ SNew(SButton).IsEnabled_Lambda([GetSnapshot, Controls]()
                {
                    const auto* S = GetSnapshot();
                    return S && S->MultiplayerServerSearchState != static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching);
                }).OnClicked_Lambda([this, ClearServerSelection, Controls]()
                {
                    ClearServerSelection();
                    if (ATtdPlayerController* PC = OwnerController.Get())
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->RequestNativeMultiplayerServerSearch(true);
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh Internet"))) ] ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).IsEnabled_Lambda([GetSnapshot, Controls]()
                {
                    const auto* S = GetSnapshot();
                    return S && S->MultiplayerServerSearchState != static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching);
                }).OnClicked_Lambda([this, ClearServerSelection, Controls]()
                {
                    ClearServerSelection();
                    if (ATtdPlayerController* PC = OwnerController.Get())
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->RequestNativeMultiplayerServerSearch(false);
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Search LAN"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock)
            .Visibility_Lambda(IsNativeClientDisconnected)
            .Text_Lambda([GetSnapshot, GetFilteredServerCount, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                if (!Snapshot) return FText::GetEmpty();
                const auto SearchState = static_cast<Ttd3dBridge::MultiplayerServerSearchState>(Snapshot->MultiplayerServerSearchState);
                const TCHAR* Source = Snapshot->MultiplayerServerSource == static_cast<uint32>(Ttd3dBridge::MultiplayerServerSource::LAN)
                    ? TEXT("LAN") : TEXT("Internet");
                if (SearchState == Ttd3dBridge::MultiplayerServerSearchState::Searching)
                    return FText::FromString(FString::Printf(TEXT("Searching %s servers..."), Source));
                if (SearchState == Ttd3dBridge::MultiplayerServerSearchState::Failed)
                    return FText::FromString(TEXT("The server search or metadata refresh failed. Check the connection and try again."));
                if (SearchState == Ttd3dBridge::MultiplayerServerSearchState::Idle)
                    return FText::FromString(TEXT("Choose Internet or LAN to find multiplayer games."));
                const uint32 First = Snapshot->MultiplayerServerTotalCount == 0 ? 0 : Snapshot->MultiplayerServerOffset + 1;
                const uint32 Last = Snapshot->MultiplayerServerOffset + Snapshot->MultiplayerServers.Num();
                return FText::FromString(FString::Printf(TEXT("%u servers | page %u-%u | %d matches on this page%s"),
                    Snapshot->MultiplayerServerTotalCount, First, Last, GetFilteredServerCount(),
                    Snapshot->bMultiplayerServersTruncated ? TEXT(" | list capped") : TEXT("")));
            }) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox)
            .Visibility_Lambda(IsNativeClientDisconnected)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 4.0f, 0.0f)
            [ SAssignNew(FilterBox, SEditableTextBox)
                .HintText(FText::FromString(TEXT("Filter this page by server name, address or version"))) ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).OnClicked_Lambda([this, Controls]() { CycleNativeMultiplayerServerSort(); return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this, Controls]() { return GetNativeMultiplayerServerSortLabel(); }) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SBox).HeightOverride(170.0f)
            .Visibility_Lambda(IsNativeClientDisconnected)
            [ SNew(SScrollBox) + SScrollBox::Slot()[ ServerRows ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock)
            .AutoWrapText(true)
            .Visibility_Lambda([GetSnapshot, IsNativeClientDisconnected, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                return IsNativeClientDisconnected() == EVisibility::Visible && Snapshot &&
                    Snapshot->MultiplayerServers.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .Text_Lambda([GetSnapshot, GetSelectedServer, GetServerRowText, Controls]()
            {
                const auto* Selected = GetSelectedServer();
                if (!Selected) return FText::FromString(TEXT("Select a server to see its details."));
                const auto* Snapshot = GetSnapshot();
                if (!Snapshot) return FText::GetEmpty();
                for (int32 Index = 0; Index < Snapshot->MultiplayerServers.Num(); ++Index)
                    if (&Snapshot->MultiplayerServers[Index] == Selected) return GetServerRowText(Index, true);
                return FText::GetEmpty();
            }) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SButton)
            .Visibility_Lambda([GetSelectedServer, IsNativeClientDisconnected, Controls]()
            {
                return IsNativeClientDisconnected() == EVisibility::Visible && GetSelectedServer()
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .IsEnabled_Lambda([GetSelectedServer, Controls]()
            {
                const auto* Server = GetSelectedServer();
                return Server && (Server->flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_REFRESHING) == 0;
            })
            .OnClicked_Lambda([this, GetSelectedServer, Controls]()
            {
                const auto* Server = GetSelectedServer();
                if (!Server) return FReply::Handled();
                const FString Address = NativeMultiplayerRecordString(Server->address, sizeof(Server->address));
                if (ATtdPlayerController* PC = OwnerController.Get())
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->RequestNativeMultiplayerServerRefresh(Address);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([GetSelectedServer, Controls]()
                {
                    const auto* Server = GetSelectedServer();
                    return FText::FromString(Server && (Server->flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_REFRESHING) != 0
                        ? TEXT("Checking server…") : TEXT("Refresh Server Details"));
                }) ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox)
            .Visibility_Lambda(IsNativeClientDisconnected)
            + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
            [ SNew(SButton)
                .IsEnabled_Lambda([GetSnapshot, Controls]()
                {
                    const auto* S = GetSnapshot();
                    return S && S->MultiplayerServerSearchState != static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching) &&
                        S->MultiplayerServerOffset >= Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS;
                })
                .OnClicked_Lambda([this, GetSnapshot, ClearServerSelection, Controls]()
                {
                    const auto* Snapshot = GetSnapshot();
                    if (Snapshot && Snapshot->MultiplayerServerOffset >= Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS)
                    {
                        ClearServerSelection();
                        if (ATtdPlayerController* PC = OwnerController.Get())
                            if (ATtdGameWorldActor* WA = PC->GetWorldActor())
                                WA->RequestNativeMultiplayerServerPage(Snapshot->MultiplayerServerOffset - Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
                    }
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Previous page"))) ] ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton)
                .IsEnabled_Lambda([GetSnapshot, Controls]()
                {
                    const auto* S = GetSnapshot();
                    return S && S->MultiplayerServerSearchState != static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching) &&
                        S->MultiplayerServerOffset + S->MultiplayerServers.Num() < S->MultiplayerServerTotalCount;
                })
                .OnClicked_Lambda([this, GetSnapshot, ClearServerSelection, Controls]()
                {
                    const auto* Snapshot = GetSnapshot();
                    if (Snapshot && Snapshot->MultiplayerServerOffset + Snapshot->MultiplayerServers.Num() < Snapshot->MultiplayerServerTotalCount)
                    {
                        ClearServerSelection();
                        if (ATtdPlayerController* PC = OwnerController.Get())
                            if (ATtdGameWorldActor* WA = PC->GetWorldActor())
                                WA->RequestNativeMultiplayerServerPage(Snapshot->MultiplayerServerOffset + Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
                    }
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Next page"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SAssignNew(ClientNameBox, SEditableTextBox)
            .Visibility_Lambda(IsNativeClientDisconnected)
            .Text(FText::FromString(FPlatformProcess::UserName()))
            .HintText(FText::FromString(TEXT("Player name for multiplayer"))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [
            SNew(SHorizontalBox)
            .Visibility_Lambda(IsNativeClientDisconnected)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [ SAssignNew(PasswordBox, SEditableTextBox)
                .IsPassword(true)
                .HintText(FText::FromString(TEXT("Server password (optional)"))) ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [ SNew(SCheckBox)
                .IsChecked_Lambda([this, Controls]() { return bNativeJoinAsSpectator ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([this, Controls](ECheckBoxState State) { bNativeJoinAsSpectator = State == ECheckBoxState::Checked; })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Join as spectator"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
        [ SNew(STextBlock).Text(FText::FromString(TEXT("Connected lobby"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
            .Visibility_Lambda(IsNativeLobbyConnected) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeLobbyConnected)
            + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 6.0f, 0.0f)
            [ SNew(SButton).Visibility_Lambda(IsNativeLobbyConnected)
                .IsEnabled_Lambda([GetSnapshot, Controls]() { const auto* S = GetSnapshot(); return S && S->bMultiplayerCanCreateCompany; })
                .OnClicked_Lambda([this, Controls]()
                {
                    if (ATtdPlayerController* PC = OwnerController.Get())
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->RequestCreateNativeMultiplayerCompany();
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("New Company"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(5.0f, 0.0f)
            [ SNew(SButton).OnClicked_Lambda([this, Controls]()
                {
                    if (ATtdPlayerController* PC = OwnerController.Get())
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->RequestMoveNativeMultiplayerCompany(0xFF);
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Spectate"))) ] ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).OnClicked_Lambda([this, Controls]() { Controls->ChatDestination = (Controls->ChatDestination + 1) % 3; return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this, Controls]()
                    {
                        const TCHAR* Labels[] = { TEXT("All"), TEXT("Team"), TEXT("Direct") };
                return FText::FromString(FString::Printf(TEXT("Chat: %s"), Labels[FMath::Min<uint8>(Controls->ChatDestination, 2)]));
                    }) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(6.0f, 0.0f)
            [ SAssignNew(ChatRecipientBox, SEditableTextBox)
                .Visibility_Lambda([this, IsNativeLobbyConnected, Controls]() { return IsNativeLobbyConnected() == EVisibility::Visible && Controls->ChatDestination == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                .HintText(FText::FromString(TEXT("Client ID"))) ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox).Visibility_Lambda(IsNativeLobbyConnected)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 5.0f, 0.0f)
            [ SAssignNew(ChatBox, SEditableTextBox).HintText(FText::FromString(TEXT("Type a message"))) ]
            + SHorizontalBox::Slot().AutoWidth()
            [ SNew(SButton).IsEnabled_Lambda([this, Controls]() { return Controls->ChatBox != nullptr && !Controls->ChatBox->GetText().IsEmpty(); })
                .OnClicked_Lambda([this, GetSnapshot, Controls]()
                {
                    uint32 Recipient = 0;
                    if (Controls->ChatDestination == Ttd3dBridge::MULTIPLAYER_CHAT_DESTINATION_TEAM)
                    {
                        const auto* S = GetSnapshot();
                        const Ttd3dBridge::MultiplayerClientRecord* Local = nullptr;
                        if (S) for (const auto& Client : S->MultiplayerClients)
                            if ((Client.flags & Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_LOCAL) != 0) { Local = &Client; break; }
                        if (!Local || Local->company_id == 0xFF ||
                            (Local->flags & Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_SPECTATOR) != 0) return FReply::Handled();
                        Recipient = Local->company_id;
                    }
                    else if (Controls->ChatDestination == Ttd3dBridge::MULTIPLAYER_CHAT_DESTINATION_CLIENT)
                    {
                        if (Controls->ChatRecipientBox == nullptr) return FReply::Handled();
                        const FString RecipientText = Controls->ChatRecipientBox->GetText().ToString();
                        if (!RecipientText.IsNumeric()) return FReply::Handled();
                        const uint64 ParsedRecipient = FCString::Strtoui64(*RecipientText, nullptr, 10);
                        if (ParsedRecipient > MAX_uint32) return FReply::Handled();
                        Recipient = static_cast<uint32>(ParsedRecipient);
                        const auto* S = GetSnapshot();
                        bool bKnownClient = false;
                        if (S) for (const auto& Client : S->MultiplayerClients) if (Client.client_id == Recipient) { bKnownClient = true; break; }
                        if (!bKnownClient) return FReply::Handled();
                    }
                    if (ATtdPlayerController* PC = OwnerController.Get())
                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && Controls->ChatBox != nullptr)
                        {
                            const bool bAccepted = WA->RequestSendNativeMultiplayerChat(Controls->ChatDestination, Recipient, Controls->ChatBox->GetText().ToString());
                            if (bAccepted && Controls->ChatBox != nullptr) Controls->ChatBox->SetText(FText::GetEmpty());
                        }
                    return FReply::Handled();
                })[ SNew(STextBlock).Text(FText::FromString(TEXT("Send"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SBox).HeightOverride(120.0f).Visibility_Lambda(IsNativeLobbyConnected)
            [ SNew(SScrollBox) + SScrollBox::Slot()[ LobbyChatRows ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock).Text(FText::FromString(TEXT("Companies"))).Visibility_Lambda(IsNativeLobbyConnected) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SBox).HeightOverride(100.0f).Visibility_Lambda(IsNativeLobbyConnected)
            [ SNew(SScrollBox) + SScrollBox::Slot()[ LobbyCompanyRows ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(STextBlock).Text(FText::FromString(TEXT("Players"))).Visibility_Lambda(IsNativeLobbyConnected) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SBox).HeightOverride(100.0f).Visibility_Lambda(IsNativeLobbyConnected)
            [ SNew(SScrollBox) + SScrollBox::Slot()[ LobbyClientRows ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SAssignNew(ChallengePasswordBox, SEditableTextBox)
            .IsPassword(true)
            .Visibility_Lambda([GetSnapshot, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                return Snapshot && Snapshot->Multiplayer.state == static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::PasswordRequired)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .HintText(FText::FromString(TEXT("Server password"))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SButton)
            .Visibility_Lambda([GetSnapshot, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                return Snapshot && Snapshot->Multiplayer.state == static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::PasswordRequired)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .IsEnabled_Lambda([this, GetSnapshot, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                return Snapshot && Snapshot->Multiplayer.state == static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::PasswordRequired) &&
                    !bNativeMultiplayerPasswordSubmitQueued && Controls->ChallengePasswordBox != nullptr &&
                    !Controls->ChallengePasswordBox->GetText().IsEmpty();
            })
            .OnClicked_Lambda([this, Controls]() -> FReply
            {
                if (ATtdPlayerController* PC = OwnerController.Get())
                {
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && Controls->ChallengePasswordBox != nullptr)
                    {
                        const FString Password = Controls->ChallengePasswordBox->GetText().ToString();
                        bNativeMultiplayerPasswordSubmitQueued = WA->SubmitNativeMultiplayerPassword(Password);
                        if (bNativeMultiplayerPasswordSubmitQueued) Controls->ChallengePasswordBox->SetText(FText::GetEmpty());
                    }
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Submit Password"))) ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
        [ SNew(STextBlock)
            .AutoWrapText(true)
            .Visibility_Lambda([this, GetSnapshot, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                if (!Snapshot) return EVisibility::Collapsed;
                const auto State = static_cast<Ttd3dBridge::MultiplayerJoinState>(Snapshot->Multiplayer.state);
                return State == Ttd3dBridge::MultiplayerJoinState::Disconnected && !bNativeMultiplayerJoinQueued
                    ? EVisibility::Collapsed : EVisibility::Visible;
            })
            .Text_Lambda(GetStatusText) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SProgressBar)
            .Visibility_Lambda([GetSnapshot, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                return Snapshot && Snapshot->Multiplayer.state == static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::DownloadingMap)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .Percent_Lambda([GetSnapshot, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                if (!Snapshot || Snapshot->Multiplayer.bytes_total == 0) return 0.0f;
                return FMath::Clamp(static_cast<float>(Snapshot->Multiplayer.bytes_received) /
                    static_cast<float>(Snapshot->Multiplayer.bytes_total), 0.0f, 1.0f);
            }) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SNew(SButton)
            .Visibility_Lambda([this, GetSnapshot, IsJoinInProgress, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                if (!Snapshot) return EVisibility::Collapsed;
                const auto State = static_cast<Ttd3dBridge::MultiplayerJoinState>(Snapshot->Multiplayer.state);
                const bool bJoinCanBeCancelled = IsJoinInProgress(State) ||
                    State == Ttd3dBridge::MultiplayerJoinState::PasswordRequired;
                return bJoinCanBeCancelled || State == Ttd3dBridge::MultiplayerJoinState::Connected
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .OnClicked_Lambda([this, Controls]() -> FReply
            {
                if (ATtdPlayerController* PC = OwnerController.Get())
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->DisconnectNativeMultiplayer();
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this, GetSnapshot, IsJoinInProgress, Controls]()
            {
                const auto* Snapshot = GetSnapshot();
                if (!Snapshot) return FText::FromString(TEXT("Disconnect Multiplayer"));
                const auto State = static_cast<Ttd3dBridge::MultiplayerJoinState>(Snapshot->Multiplayer.state);
                return IsJoinInProgress(State) || State == Ttd3dBridge::MultiplayerJoinState::PasswordRequired
                    ? FText::FromString(TEXT("Cancel Connection"))
                    : FText::FromString(TEXT("Disconnect Multiplayer"));
            }) ] ];
    Controls->AddressBox = AddressBox.Get();
    Controls->ClientNameBox = ClientNameBox.Get();
    Controls->PasswordBox = PasswordBox.Get();
    Controls->ChallengePasswordBox = ChallengePasswordBox.Get();
    Controls->HostNameBox = HostNameBox.Get();
    Controls->HostPasswordBox = HostPasswordBox.Get();
    Controls->FilterBox = FilterBox.Get();
    Controls->ChatBox = ChatBox.Get();
    Controls->ChatRecipientBox = ChatRecipientBox.Get();
    return Widget;

}

TSharedRef<SWidget> STtdHudWidget::BuildNativeSubsidyWindow()
{
    TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < Ttd3dBridge::MAX_SUBSIDIES; ++Row)
    {
        Rows->AddSlot().AutoHeight().Padding(2.0f, 2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [
                SNew(STextBlock)
                .AutoWrapText(true)
                .Visibility_Lambda([this, Row]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && WA->GetNativeOpenTTDSnapshot().Subsidies.IsValidIndex(Row)
                        ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .Text_Lambda([this, Row]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA) return FText::GetEmpty();
                    const auto& Subsidies = WA->GetNativeOpenTTDSnapshot().Subsidies;
                    if (!Subsidies.IsValidIndex(Row)) return FText::GetEmpty();
                    const auto& S = Subsidies[Row];
                    const FString Cargo = UTF8_TO_TCHAR(S.cargo_name);
                    const FString Source = UTF8_TO_TCHAR(S.source_name);
                    const FString Destination = UTF8_TO_TCHAR(S.destination_name);
                    const TCHAR* SourceKind = S.source_type == 1 ? TEXT("Town") : TEXT("Industry");
                    const TCHAR* DestinationKind = S.destination_type == 1 ? TEXT("Town") : TEXT("Industry");
                    const bool bAwarded = S.awarded_company != 0xFF;
                    const FString State = bAwarded
                        ? FString::Printf(TEXT("Awarded to %s"), UTF8_TO_TCHAR(S.company_name))
                        : TEXT("Offered");
                    return FText::FromString(FString::Printf(TEXT("%s  |  %s from %s %s to %s %s  |  %u months remaining"),
                        *State, *Cargo, SourceKind, *Source, DestinationKind, *Destination,
                        static_cast<uint32>(S.remaining_months) + 1));
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
            [
                SNew(SButton)
                .ToolTipText(FText::FromString(TEXT("Center the 3D view on the subsidy source")))
                .IsEnabled_Lambda([this, Row]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && WA->GetNativeOpenTTDSnapshot().Subsidies.IsValidIndex(Row) &&
                        WA->GetNativeOpenTTDSnapshot().Subsidies[Row].source_tile != UINT32_MAX;
                })
                .OnClicked_Lambda([this, Row]() -> FReply
                {
                    auto* PC = OwnerController.Get();
                    auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (WA && WA->GetNativeOpenTTDSnapshot().Subsidies.IsValidIndex(Row))
                    {
                        const auto& Native = WA->GetNativeOpenTTDSnapshot();
                        const uint32 Tile = Native.Subsidies[Row].source_tile;
                        if (Native.MapWidth > 0) PC->JumpCameraToTile({static_cast<int32>(Tile % Native.MapWidth), static_cast<int32>(Tile / Native.MapWidth)});
                    }
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("From"))) ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.0f, 0.0f)
            [
                SNew(SButton)
                .ToolTipText(FText::FromString(TEXT("Center the 3D view on the subsidy destination")))
                .IsEnabled_Lambda([this, Row]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && WA->GetNativeOpenTTDSnapshot().Subsidies.IsValidIndex(Row) &&
                        WA->GetNativeOpenTTDSnapshot().Subsidies[Row].destination_tile != UINT32_MAX;
                })
                .OnClicked_Lambda([this, Row]() -> FReply
                {
                    auto* PC = OwnerController.Get();
                    auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (WA && WA->GetNativeOpenTTDSnapshot().Subsidies.IsValidIndex(Row))
                    {
                        const auto& Native = WA->GetNativeOpenTTDSnapshot();
                        const uint32 Tile = Native.Subsidies[Row].destination_tile;
                        if (Native.MapWidth > 0) PC->JumpCameraToTile({static_cast<int32>(Tile % Native.MapWidth), static_cast<int32>(Tile / Native.MapWidth)});
                    }
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("To"))) ]
            ]
        ];
    }

    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            return PC && PC->IsNativeOpenTTDViewportMode() && PC->bShowNativeSubsidyWindow && !PC->bShowGameMenu
                ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.055f, 0.075f, 0.09f, 0.98f))
        .Padding(FMargin(14.0f, 10.0f))
        [
            SNew(SBox).WidthOverride(760.0f).HeightOverride(490.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(2.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f)
                    [
                        SNew(STextBlock).Text_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!WA) return FText::FromString(TEXT("OpenTTD Subsidies"));
                            const auto& Native = WA->GetNativeOpenTTDSnapshot();
                            return FText::FromString(FString::Printf(TEXT("OpenTTD Subsidies (%u offered/awarded)"),
                                Native.SubsidiesTotalCount));
                        }).Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).OnClicked_Lambda([this]()
                        {
                            if (auto* PC = OwnerController.Get()) PC->bShowNativeSubsidyWindow = false;
                            return FReply::Handled();
                        }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Close"))) ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(2.0f, 4.0f)
                [
                    SNew(STextBlock).Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const auto* Native = WA ? &WA->GetNativeOpenTTDSnapshot() : nullptr;
                        if (!Native) return FText::FromString(TEXT("Connecting to OpenTTD..."));
                        return FText::FromString(Native->bSubsidiesTruncated
                            ? TEXT("The native subsidy list is truncated.")
                            : TEXT("Click From or To to center the 3D world on either endpoint."));
                    })
                ]
                + SVerticalBox::Slot().FillHeight(1.0f).Padding(2.0f)
                [
                    SNew(SScrollBox)
                    + SScrollBox::Slot()
                    [ Rows ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeGroupWindow()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    TSharedRef<SVerticalBox> GroupRows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < 64; ++Row)
    {
        GroupRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)[ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f)[ SNew(SButton)
                .Visibility_Lambda([this, Row]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && PC && WA->GetNativeOpenTTDSnapshot().Groups.IsValidIndex(PC->NativeGroupPage * 64 + Row) ? EVisibility::Visible : EVisibility::Collapsed; })
                .OnClicked_Lambda([this, Row]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && WA->GetNativeOpenTTDSnapshot().Groups.IsValidIndex(PC->NativeGroupPage * 64 + Row)) { PC->SelectedNativeGroupId = WA->GetNativeOpenTTDSnapshot().Groups[PC->NativeGroupPage * 64 + Row].id; PC->NativeAutoReplaceFromEngineId = -1; PC->NativeAutoReplaceToEngineId = -1; TrainFleetPage = RoadFleetPage = ShipFleetPage = AircraftFleetPage = 0; } return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this, Row]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Index = PC ? PC->NativeGroupPage * 64 + Row : -1; if (!WA || !WA->GetNativeOpenTTDSnapshot().Groups.IsValidIndex(Index)) return FText::GetEmpty(); const auto& G = WA->GetNativeOpenTTDSnapshot().Groups[Index]; const FString Name = G.name[0] ? UTF8_TO_TCHAR(G.name) : FString::Printf(TEXT("Group %u"), G.id); return FText::FromString(FString::Printf(TEXT("%s%s%s | %u vehicles | type %u"), PC->SelectedNativeGroupId == G.id ? TEXT("[Selected] ") : TEXT(""), G.parent_id != UINT16_MAX ? TEXT("  > ") : TEXT(""), *Name, G.vehicle_count, G.vehicle_type)); }) ] ]
            + SHorizontalBox::Slot().AutoWidth()[ SNew(SButton)
                .Visibility_Lambda([this, Row]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && PC && WA->GetNativeOpenTTDSnapshot().Groups.IsValidIndex(PC->NativeGroupPage * 64 + Row) ? EVisibility::Visible : EVisibility::Collapsed; })
                .OnClicked_Lambda([this, Row]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && WA->GetNativeOpenTTDSnapshot().Groups.IsValidIndex(PC->NativeGroupPage * 64 + Row)) PC->SelectedNativeGroupParentId = WA->GetNativeOpenTTDSnapshot().Groups[PC->NativeGroupPage * 64 + Row].id; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Set parent"))) ] ] ];
    }
    return SNew(SBorder)
        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && WA->IsNativeOpenTTDViewActive() && TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode, WA->GetNativeOpenTTDSnapshot().bCompanyValid) && PC->bShowNativeGroupWindow ? EVisibility::Visible : EVisibility::Collapsed; })
        .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.08f, 0.12f, 0.18f, 0.96f)).Padding(8.0f)
        [ SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Vehicle Groups"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)) ]
                + SHorizontalBox::Slot().AutoWidth()[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeGroupWindow = false; return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Close"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight()[ BuildNativeAutoReplaceControls() ]
            + SVerticalBox::Slot().AutoHeight()[ SNew(SWrapBox).UseAllottedSize(true)
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA) { const auto* G = WA->GetNativeOpenTTDSnapshot().Groups.FindByPredicate([PC](const auto& E) { return E.id == PC->SelectedNativeGroupId; }); if (G) WA->RequestNativeSetVehicleGroupFlag(G->id, 0, !(G->flags & 0x01), PC->bNativeGroupFlagRecursive); } return FReply::Handled(); })[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const auto* G = WA && PC ? WA->GetNativeOpenTTDSnapshot().Groups.FindByPredicate([PC](const auto& E) { return E.id == PC->SelectedNativeGroupId; }) : nullptr; return FText::FromString(G && (G->flags & 0x01) ? TEXT("Autoreplace protection: On") : TEXT("Autoreplace protection: Off")); }) ] ]
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA) { const auto* G = WA->GetNativeOpenTTDSnapshot().Groups.FindByPredicate([PC](const auto& E) { return E.id == PC->SelectedNativeGroupId; }); if (G) WA->RequestNativeSetVehicleGroupFlag(G->id, 1, !(G->flags & 0x02), PC->bNativeGroupFlagRecursive); } return FReply::Handled(); })[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const auto* G = WA && PC ? WA->GetNativeOpenTTDSnapshot().Groups.FindByPredicate([PC](const auto& E) { return E.id == PC->SelectedNativeGroupId; }) : nullptr; return FText::FromString(G && (G->flags & 0x02) ? TEXT("Remove wagons on replace: On") : TEXT("Remove wagons on replace: Off")); }) ] ]
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bNativeGroupFlagRecursive = !PC->bNativeGroupFlagRecursive; return FReply::Handled(); })[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->bNativeGroupFlagRecursive ? TEXT("Apply to subgroups: Yes") : TEXT("Apply to subgroups: No")); }) ] ] ]
            + SVerticalBox::Slot().AutoHeight().MaxHeight(220.0f)[ SNew(SScrollBox)+SScrollBox::Slot()[ GroupRows ] ]
            + SVerticalBox::Slot().AutoHeight()[ SNew(SWrapBox).UseAllottedSize(true)
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->SelectedNativeGroupId != UINT16_MAX && NativeGroupNameBox.IsValid(); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && NativeGroupNameBox.IsValid()) WA->RequestNativeRenameVehicleGroup(PC->SelectedNativeGroupId, NativeGroupNameBox->GetText().ToString()); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->SelectedNativeGroupId != UINT16_MAX; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeDeleteVehicleGroup(PC->SelectedNativeGroupId); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Delete"))) ] ]
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->SelectedNativeGroupId != UINT16_MAX && (PC->OpenTrainId >= 0 || PC->OpenRoadVehId >= 0 || PC->OpenShipId >= 0 || PC->OpenAircraftId >= 0); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const int32 Id = PC->OpenTrainId >= 0 ? PC->OpenTrainId : PC->OpenRoadVehId >= 0 ? PC->OpenRoadVehId : PC->OpenShipId >= 0 ? PC->OpenShipId : PC->OpenAircraftId; WA->RequestNativeAssignVehicleGroup(Id, PC->SelectedNativeGroupId); } return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Assign selected vehicle"))) ] ]
                + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && (PC->OpenTrainId >= 0 || PC->OpenRoadVehId >= 0 || PC->OpenShipId >= 0 || PC->OpenAircraftId >= 0); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const int32 Id = PC->OpenTrainId >= 0 ? PC->OpenTrainId : PC->OpenRoadVehId >= 0 ? PC->OpenRoadVehId : PC->OpenShipId >= 0 ? PC->OpenShipId : PC->OpenAircraftId; WA->RequestNativeAssignVehicleGroup(Id, 0xFFFE); } return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Ungroup"))) ] ] ] ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeAutoReplaceControls()
{
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
            [
                SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply
                {
                    auto* PC = OwnerController.Get();
                    auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (PC && WA)
                    {
                        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
                        const auto* Group = Snapshot.Groups.FindByPredicate([PC](const auto& Item) { return Item.id == PC->SelectedNativeGroupId; });
                        if (Group || PC->NativeAutoReplaceScope != 0)
                        {
                            TArray<uint16> Sources;
                            for (const auto& Engine : Snapshot.Engines)
                                if (Engine.vehicle_type == GetNativeAutoReplaceVehicleType()) Sources.AddUnique(Engine.id);
                            if (Snapshot.bCompanyValid)
                                for (const auto& Vehicle : Snapshot.Vehicles)
                                    if (Vehicle.owner == Snapshot.LocalCompany && Vehicle.vehicle_type == GetNativeAutoReplaceVehicleType() && (Vehicle.role_flags & 0x02) == 0)
                                        Sources.AddUnique(Vehicle.engine_id);
                            const uint16 RuleScope = GetNativeAutoReplaceGroupId();
                            for (const auto& Rule : Snapshot.AutoReplaceRules)
                                if (Rule.group_id == RuleScope) Sources.AddUnique(Rule.from_engine);
                            if (!Sources.IsEmpty())
                            {
                                const int32 Current = Sources.IndexOfByKey(static_cast<uint16>(PC->NativeAutoReplaceFromEngineId));
                                PC->NativeAutoReplaceFromEngineId = Sources[(Current + 1) % Sources.Num()];
                                PC->NativeAutoReplaceToEngineId = -1;
                                WA->RequestNativeAutoReplaceCandidates(static_cast<uint16>(PC->NativeAutoReplaceFromEngineId));
                            }
                        }
                    }
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock).Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!PC || !WA) return FText::FromString(TEXT("Choose source engine"));
                        const auto* Engine = WA->GetNativeOpenTTDSnapshot().Engines.FindByPredicate([PC](const auto& Item) { return Item.id == PC->NativeAutoReplaceFromEngineId; });
                        if (Engine) return FText::FromString(FString::Printf(TEXT("From: %s"), UTF8_TO_TCHAR(Engine->name)));
                        const FString NativeName = WA->GetNativeAutoReplaceSourceName(static_cast<uint16>(PC->NativeAutoReplaceFromEngineId));
                        return NativeName.IsEmpty()
                            ? FText::FromString(FString::Printf(TEXT("From: Engine #%d (checking...)"), PC->NativeAutoReplaceFromEngineId))
                            : FText::FromString(FString::Printf(TEXT("From: %s"), *NativeName));
                    })
                ]
            ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
            [
                SNew(SButton)
                .IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return PC && WA && PC->NativeAutoReplaceFromEngineId >= 0 &&
                        WA->IsNativeAutoReplaceCandidatesReady(static_cast<uint16>(PC->NativeAutoReplaceFromEngineId)) &&
                        !WA->GetNativeAutoReplaceCandidates(static_cast<uint16>(PC->NativeAutoReplaceFromEngineId)).IsEmpty();
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    auto* PC = OwnerController.Get();
                    auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (PC && WA && PC->NativeAutoReplaceFromEngineId >= 0)
                    {
                        const auto& Candidates = WA->GetNativeAutoReplaceCandidates(static_cast<uint16>(PC->NativeAutoReplaceFromEngineId));
                        if (!Candidates.IsEmpty())
                        {
                            const int32 Current = Candidates.IndexOfByPredicate([PC](uint16 Id) { return Id == PC->NativeAutoReplaceToEngineId; });
                            PC->NativeAutoReplaceToEngineId = Candidates[(Current + 1) % Candidates.Num()];
                        }
                    }
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock).Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!PC || !WA || PC->NativeAutoReplaceFromEngineId < 0) return FText::FromString(TEXT("Choose source first"));
                        const uint16 FromId = static_cast<uint16>(PC->NativeAutoReplaceFromEngineId);
                        if (!WA->IsNativeAutoReplaceCandidatesReady(FromId)) return FText::FromString(TEXT("Checking compatibility with OpenTTD..."));
                        const auto& Candidates = WA->GetNativeAutoReplaceCandidates(FromId);
                        const auto* Engine = WA->GetNativeOpenTTDSnapshot().Engines.FindByPredicate([PC](const auto& Item) { return Item.id == PC->NativeAutoReplaceToEngineId; });
                        if (!Candidates.IsEmpty() && Engine && Candidates.Contains(Engine->id))
                            return FText::FromString(FString::Printf(TEXT("To: %s (%d valid targets)"), UTF8_TO_TCHAR(Engine->name), Candidates.Num()));
                        return FText::FromString(FString::Printf(TEXT("Choose target (%d valid)"), Candidates.Num()));
                    })
                ]
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bNativeAutoReplaceWhenOld = !PC->bNativeAutoReplaceWhenOld; return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->bNativeAutoReplaceWhenOld ? TEXT("When old: Yes") : TEXT("When old: No")); }) ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeAutoReplaceScope = (PC->NativeAutoReplaceScope + 1) % 3; PC->NativeAutoReplaceFromEngineId = -1; PC->NativeAutoReplaceToEngineId = -1; } return FReply::Handled(); })
                [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); static const TCHAR* Labels[] = { TEXT("Scope: Group"), TEXT("Scope: All"), TEXT("Scope: Ungrouped") }; return FText::FromString(Labels[PC ? PC->NativeAutoReplaceScope % 3 : 0]); }) ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SNew(SButton)
                .IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->NativeAutoReplaceFromEngineId < 0 || PC->NativeAutoReplaceToEngineId < 0 || GetNativeAutoReplaceGroupId() == UINT16_MAX) return false;
                    const uint16 FromId = static_cast<uint16>(PC->NativeAutoReplaceFromEngineId);
                    return WA->IsNativeAutoReplaceCandidatesReady(FromId) && WA->GetNativeAutoReplaceCandidates(FromId).Contains(static_cast<uint16>(PC->NativeAutoReplaceToEngineId));
                })
                .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeSetAutoReplace(GetNativeAutoReplaceGroupId(), static_cast<uint16>(PC->NativeAutoReplaceFromEngineId), static_cast<uint16>(PC->NativeAutoReplaceToEngineId), PC->bNativeAutoReplaceWhenOld); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Set rule"))) ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SNew(SButton)
                .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && GetNativeAutoReplaceGroupId() != UINT16_MAX && PC->NativeAutoReplaceFromEngineId >= 0; })
                .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeSetAutoReplace(GetNativeAutoReplaceGroupId(), static_cast<uint16>(PC->NativeAutoReplaceFromEngineId), UINT16_MAX, false); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Remove source rule"))) ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeNewsAlert()
{
    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            return PC && WA && PC->bShowNativeNewsAlert && WA->IsNativeOpenTTDViewActive() && !PC->bShowNativeNewsWindow
                ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.07f, 0.10f, 0.15f, 0.96f))
        .Padding(10.0f)
        [
            SNew(SBox).WidthOverride(520.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
                    .Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        if (!PC) return FText::GetEmpty();
                        return FText::FromString(PC->NativeNewsAlertDisplayMode == 2 ? TEXT("OpenTTD News") : TEXT("OpenTTD News Summary"));
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                [
                    SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!PC || !WA) return FText::GetEmpty();
                        const auto& Item = PC->GetActiveNativeNewsAlert();
                        const int32 Length = static_cast<int32>(std::strlen(Item.headline));
                        FUTF8ToTCHAR Headline(Item.headline, Length);
                        return FText::FromString(FString::Printf(TEXT("%04d-%02d-%02d  %s"), Item.year,
                            static_cast<uint32>(Item.month) + 1, Item.day, *FString(Headline.Length(), Headline.Get())));
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                    [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (PC && WA)
                            {
                                const auto& Item = PC->GetActiveNativeNewsAlert();
                                const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
                                if (Item.ref1_tile < Snapshot.MapWidth * Snapshot.MapHeight)
                                    PC->JumpCameraToTile({static_cast<int32>(Item.ref1_tile % Snapshot.MapWidth), static_cast<int32>(Item.ref1_tile / Snapshot.MapWidth), 0});
                                PC->bShowNativeNewsAlert = false;
                            }
                            return FReply::Handled();
                        })[ SNew(STextBlock).Text(FText::FromString(TEXT("Show on map"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                    [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                PC->bShowNativeNewsAlert = false;
                                PC->bShowNativeNewsWindow = true;
                            }
                            return FReply::Handled();
                        })[ SNew(STextBlock).Text(FText::FromString(TEXT("News history"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                    [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get()) PC->bShowNativeNewsAlert = false;
                            return FReply::Handled();
                        })[ SNew(STextBlock).Text(FText::FromString(TEXT("Dismiss"))) ] ]
                ]
            ]
        ];
}

uint16 STtdHudWidget::GetNativeAutoReplaceGroupId() const
{
    const auto* PC = OwnerController.Get();
    if (!PC) return UINT16_MAX;
    if (PC->NativeAutoReplaceScope == 1) return 0xFFFD; // OpenTTD ALL_GROUP.
    if (PC->NativeAutoReplaceScope == 2) return 0xFFFE; // OpenTTD DEFAULT_GROUP.
    return PC->SelectedNativeGroupId;
}

uint8 STtdHudWidget::GetNativeAutoReplaceVehicleType() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (PC && WA && PC->NativeAutoReplaceScope == 0)
    {
        if (const auto* Group = WA->GetNativeOpenTTDSnapshot().Groups.FindByPredicate([PC](const auto& G) { return G.id == PC->SelectedNativeGroupId; }))
            return Group->vehicle_type;
    }
    return PC ? PC->NativeGroupVehicleType : 0;
}

void STtdHudWidget::RefreshNativeFleetFilterCache() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA) return;
    const uint32 Revision = WA->GetNativeFleetSnapshotSerial();
    const uint16 GroupId = PC->SelectedNativeGroupId;
    const bool bActive = PC->bNativeFleetGroupFilter && GroupId != UINT16_MAX;
    const bool bIncludeSubgroups = bActive && PC->bNativeFleetIncludeSubgroups;
    const bool bSortModesMatch = NativeFleetFilterCacheSortModes[0] == NativeFleetSortModes[0] &&
        NativeFleetFilterCacheSortModes[1] == NativeFleetSortModes[1] &&
        NativeFleetFilterCacheSortModes[2] == NativeFleetSortModes[2] &&
        NativeFleetFilterCacheSortModes[3] == NativeFleetSortModes[3];
    if (NativeFleetFilterCacheRevision == Revision && NativeFleetFilterCacheGroupId == GroupId &&
        bNativeFleetFilterCacheActive == bActive && bNativeFleetFilterCacheIncludeSubgroups == bIncludeSubgroups &&
        bNativeFleetFilterCacheShowCoupledWagons == bShowNativeCoupledWagonsInFleet && bSortModesMatch) return;
    NativeFleetFilterCacheRevision = Revision;
    NativeFleetFilterCacheGroupId = GroupId;
    bNativeFleetFilterCacheActive = bActive;
    bNativeFleetFilterCacheIncludeSubgroups = bIncludeSubgroups;
    bNativeFleetFilterCacheShowCoupledWagons = bShowNativeCoupledWagonsInFleet;
    for (int32 VehicleType = 0; VehicleType < UE_ARRAY_COUNT(NativeFleetSortModes); ++VehicleType)
        NativeFleetFilterCacheSortModes[VehicleType] = NativeFleetSortModes[VehicleType];
    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
    const auto& Groups = Snap.Groups;
    TMap<uint32, const Ttd3dBridge::VehicleDetailRecord*> DetailsById;
    DetailsById.Reserve(Snap.VehicleDetails.Num());
    for (const auto& Detail : Snap.VehicleDetails) DetailsById.Add(Detail.id, &Detail);
    auto MatchesGroup = [&Groups, bActive, bIncludeSubgroups, GroupId](uint16 VehicleGroupId)
    {
        if (!bActive) return true;
        uint16 Cursor = VehicleGroupId;
        for (int32 Depth = 0; Depth <= Groups.Num(); ++Depth)
        {
            if (Cursor == GroupId) return true;
            const auto* Group = Groups.FindByPredicate([Cursor](const auto& Entry) { return Entry.id == Cursor; });
            if (!bIncludeSubgroups || !Group || Group->parent_id == UINT16_MAX) break;
            Cursor = Group->parent_id;
        }
        return false;
    };
    auto CopyFiltered = [&MatchesGroup, &DetailsById, this](uint8 VehicleType, const TArray<Ttd3dBridge::VehicleRecord>& Source, TArray<Ttd3dBridge::VehicleRecord>& Target)
    {
        Target.Reset();
        for (const auto& Vehicle : Source)
        {
            if (VehicleType == 0 && !bShowNativeCoupledWagonsInFleet &&
                (Vehicle.role_flags & 0x01) == 0 && (Vehicle.role_flags & 0x08) == 0)
            {
                continue;
            }
            const auto* Detail = DetailsById.Find(Vehicle.id);
            if (TtdNativeFleetRows::Include(Vehicle, Detail ? *Detail : nullptr) && MatchesGroup(Vehicle.group_id)) Target.Add(Vehicle);
        }
        const int32 SortMode = NativeFleetSortModes[VehicleType];
        constexpr int32 SortFieldCount = static_cast<int32>(ttd3d::presentation::NativeFleetSortField::Count);
        const auto SortField = static_cast<ttd3d::presentation::NativeFleetSortField>(SortMode % SortFieldCount);
        const bool bDescending = SortMode >= SortFieldCount;
        Target.Sort([&DetailsById, SortField, bDescending](const auto& A, const auto& B)
        {
            const auto* DetailA = DetailsById.Find(A.id);
            const auto* DetailB = DetailsById.Find(B.id);
            const int32 Order = ttd3d::presentation::CompareNativeFleetVehicles(
                A, DetailA ? *DetailA : nullptr, B, DetailB ? *DetailB : nullptr, SortField);
            return bDescending ? Order > 0 : Order < 0;
        });
    };
    CopyFiltered(0, Snap.TrainFleetVehicles, NativeFilteredTrainRows);
    CopyFiltered(1, Snap.RoadFleetVehicles, NativeFilteredRoadRows);
    CopyFiltered(2, Snap.ShipFleetVehicles, NativeFilteredShipRows);
    CopyFiltered(3, Snap.AircraftFleetVehicles, NativeFilteredAircraftRows);
}

void STtdHudWidget::CycleNativeFleetSort(uint8 VehicleType)
{
    if (VehicleType >= UE_ARRAY_COUNT(NativeFleetSortModes)) return;
    NativeFleetSortModes[VehicleType] = (NativeFleetSortModes[VehicleType] + 1) % 26;
    if (VehicleType == 0) TrainFleetPage = 0;
    else if (VehicleType == 1) RoadFleetPage = 0;
    else if (VehicleType == 2) ShipFleetPage = 0;
    else AircraftFleetPage = 0;
}

FText STtdHudWidget::GetNativeFleetSortLabel(uint8 VehicleType) const
{
    static const TCHAR* SortNames[] = {
        TEXT("Number"), TEXT("Name"), TEXT("Age"), TEXT("Current profit"), TEXT("Previous profit"),
        TEXT("Cargo capacity"), TEXT("Reliability"), TEXT("Maximum speed"), TEXT("Model"), TEXT("Value"),
        TEXT("Length"), TEXT("Remaining lifetime"), TEXT("Timetable delay")
    };
    const int32 SortMode = VehicleType < UE_ARRAY_COUNT(NativeFleetSortModes) ? NativeFleetSortModes[VehicleType] : 0;
    const int32 SortField = SortMode % UE_ARRAY_COUNT(SortNames);
    return FText::FromString(FString::Printf(TEXT("Sort: %s (%s)"), SortNames[SortField], SortMode >= UE_ARRAY_COUNT(SortNames) ? TEXT("descending") : TEXT("ascending")));
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeFleetSortControl(uint8 VehicleType)
{
    return SNew(SButton)
        .ToolTipText(FText::FromString(TEXT("Cycle through OpenTTD fleet sorting criteria; the second half of the list reverses the selected order.")))
        .OnClicked_Lambda([this, VehicleType]() -> FReply { CycleNativeFleetSort(VehicleType); return FReply::Handled(); })
        [ SNew(STextBlock).Text_Lambda([this, VehicleType]() { return GetNativeFleetSortLabel(VehicleType); }) ];
}

const TArray<Ttd3dBridge::VehicleRecord>& STtdHudWidget::GetNativeFleetFilteredRows(uint8 VehicleType) const
{
    RefreshNativeFleetFilterCache();
    switch (VehicleType)
    {
        case 0: return NativeFilteredTrainRows;
        case 1: return NativeFilteredRoadRows;
        case 2: return NativeFilteredShipRows;
        default: return NativeFilteredAircraftRows;
    }
}

bool STtdHudWidget::HasNativeFleetSelection(uint8 VehicleType) const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || !WA->IsNativeOpenTTDViewActive()) return false;
    const int32 Id = VehicleType == 0 ? PC->OpenTrainId : VehicleType == 1 ? PC->OpenRoadVehId :
        VehicleType == 2 ? PC->OpenShipId : PC->OpenAircraftId;
    const auto& S = WA->GetNativeOpenTTDSnapshot();
    return ttd3d::presentation::HasValidNativeFleetSelection(S.Vehicles.GetData(), S.Vehicles.Num(),
        S.VehicleDetails.GetData(), S.VehicleDetails.Num(), Id, VehicleType, S.LocalCompany, S.bCompanyValid);
}

void STtdHudWidget::Construct(const FArguments& InArgs)
{
    OwnerController = InArgs._OwnerController;
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");

    TSharedRef<SVerticalBox> NativeTrainFleetRows = SNew(SVerticalBox);
    TSharedRef<SVerticalBox> NativeRoadFleetRows = SNew(SVerticalBox);
    TSharedRef<SVerticalBox> NativeShipFleetRows = SNew(SVerticalBox);
    for (int32 RowIndex = 0; RowIndex < 128; ++RowIndex)
    {
        auto AddFleetRow = [this, RowIndex](TSharedRef<SVerticalBox> Rows, uint8 VehicleType)
        {
            Rows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
            [
                SNew(SButton)
                .Visibility_Lambda([this, RowIndex, VehicleType]()
                {
                    auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA || !WA->IsNativeOpenTTDViewActive()) return EVisibility::Collapsed;
                    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                    const auto& Rows = GetNativeFleetFilteredRows(VehicleType);
                    const int32 Page = VehicleType == 0 ? TrainFleetPage : VehicleType == 1 ? RoadFleetPage : ShipFleetPage;
                    return Rows.IsValidIndex(Page * 128 + RowIndex) ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .HAlign(HAlign_Fill)
                .ButtonColorAndOpacity_Lambda([this, RowIndex, VehicleType]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (PC && WA)
                    {
                        const auto& Rows = GetNativeFleetFilteredRows(VehicleType);
                        const int32 Page = VehicleType == 0 ? TrainFleetPage : VehicleType == 1 ? RoadFleetPage : ShipFleetPage;
                        if (Rows.IsValidIndex(Page * 128 + RowIndex))
                        {
                            const auto& V = Rows[Page * 128 + RowIndex];
                            bool bSelected = false;
                            if (VehicleType == 0)
                            {
                                bSelected = ((V.role_flags & 0x01) != 0 && PC->OpenTrainId == static_cast<int32>(V.consist_head_id)) ||
                                    PC->SelectedNativeWagonId == static_cast<int32>(V.id);
                            }
                            else if (VehicleType == 1) bSelected = (PC->OpenRoadVehId == static_cast<int32>(V.id));
                            else if (VehicleType == 2) bSelected = (PC->OpenShipId == static_cast<int32>(V.id));
                            if (bSelected) return FLinearColor(0.18f, 0.42f, 0.66f, 1.0f);
                        }
                    }
                    return FLinearColor(0.12f, 0.16f, 0.22f, 0.96f);
                })
                .OnClicked_Lambda([this, RowIndex, VehicleType]() -> FReply
                {
                    auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (PC && WA)
                    {
                        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                        const auto& Rows = GetNativeFleetFilteredRows(VehicleType);
                        const int32 Page = VehicleType == 0 ? TrainFleetPage : VehicleType == 1 ? RoadFleetPage : ShipFleetPage;
                        if (Rows.IsValidIndex(Page * 128 + RowIndex))
                        {
                            const auto& V = Rows[Page * 128 + RowIndex];
                            PC->InspectedForeignServiceId = -1;
                            if (VehicleType == 0)
                            {
                                PC->OpenShipId = -1;
                                PC->OpenAircraftId = -1;
                                if ((V.role_flags & 0x08) == 0)
                                    PC->OpenTrainId = static_cast<int32>(V.consist_head_id);
                                PC->OpenRoadVehId = -1;
                                if ((V.role_flags & 0x08) != 0)
                                {
                                    PC->SelectedNativeWagonId = static_cast<int32>(V.id);
                                    if (PC->OpenTrainId >= 0)
                                        PC->SelectedNativeDestinationVehicleId = PC->OpenTrainId;
                                }
                                else if (PC->SelectedNativeWagonId >= 0 && (V.role_flags & 0x01) != 0)
                                    PC->SelectedNativeDestinationVehicleId = static_cast<int32>(V.id);
                                else if ((V.role_flags & 0x01) == 0)
                                {
                                    PC->SelectedNativeWagonId = static_cast<int32>(V.id);
                                    PC->SelectedNativeDestinationVehicleId = -1;
                                }
                                else
                                {
                                    PC->SelectedNativeWagonId = -1;
                                    PC->SelectedNativeDestinationVehicleId = static_cast<int32>(V.id);
                                }
                            }
                            else if (VehicleType == 1) { PC->OpenRoadVehId = static_cast<int32>(V.id); PC->OpenTrainId = -1; PC->OpenShipId = -1; PC->OpenAircraftId = -1; }
                            else if (VehicleType == 2) { PC->OpenRoadVehId = -1; PC->OpenTrainId = -1; PC->OpenShipId = static_cast<int32>(V.id); PC->OpenAircraftId = -1; }
                            else { PC->OpenRoadVehId = -1; PC->OpenTrainId = -1; PC->OpenShipId = -1; PC->OpenAircraftId = static_cast<int32>(V.id); PC->SelectedNativeOrderIndex = 0; NativeAircraftOrderPage = 0; }
                            PC->JumpCameraToTile({static_cast<int32>(V.x / Ttd3dBridge::WORLD_UNITS_PER_TILE), static_cast<int32>(V.y / Ttd3dBridge::WORLD_UNITS_PER_TILE), 0});
                        }
                    }
                    return FReply::Handled();
                })
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(STtdIconGlyph).Size(16.0f).Icon_Lambda([this, RowIndex, VehicleType]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!WA) return ETtdHudIcon::TrainFleet;
                            const auto& Rows = GetNativeFleetFilteredRows(VehicleType);
                            const int32 Page = VehicleType == 0 ? TrainFleetPage : VehicleType == 1 ? RoadFleetPage : ShipFleetPage;
                            if (!Rows.IsValidIndex(Page * 128 + RowIndex)) return ETtdHudIcon::TrainFleet;
                            return ResolveNativeFleetRowIcon(WA->GetNativeOpenTTDSnapshot(), Rows[Page * 128 + RowIndex], VehicleType);
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
                        .ColorAndOpacity_Lambda([this, RowIndex, VehicleType]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!WA) return FSlateColor(FLinearColor::White);
                            const auto& Rows = GetNativeFleetFilteredRows(VehicleType);
                            const int32 Page = VehicleType == 0 ? TrainFleetPage : VehicleType == 1 ? RoadFleetPage : ShipFleetPage;
                            if (!Rows.IsValidIndex(Page * 128 + RowIndex)) return FSlateColor(FLinearColor::White);
                            const auto& V = Rows[Page * 128 + RowIndex];
                            const bool bFree = VehicleType == 0 && (V.role_flags & 0x08) != 0;
                            const uint32 PrimaryId = VehicleType == 0 ? V.consist_head_id : V.id;
                            return FSlateColor(ResolveNativeFleetStatusDotColor(WA->GetNativeOpenTTDSnapshot(), PrimaryId, bFree));
                        })
                        .Text(FText::FromString(TEXT("●")))
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
                        .ColorAndOpacity(FLinearColor(0.94f, 0.97f, 1.0f))
                        .Text_Lambda([this, RowIndex, VehicleType]()
                        {
                            const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!WA) return FText::GetEmpty();
                            const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                            const auto& Rows = GetNativeFleetFilteredRows(VehicleType);
                            const int32 Page = VehicleType == 0 ? TrainFleetPage : VehicleType == 1 ? RoadFleetPage : ShipFleetPage;
                            if (!Rows.IsValidIndex(Page * 128 + RowIndex)) return FText::GetEmpty();
                            return FText::FromString(FormatNativeFleetRowText(Snap, Rows[Page * 128 + RowIndex], VehicleType));
                        })
                    ]
                ]
            ];
        };
        AddFleetRow(NativeTrainFleetRows, 0);
        AddFleetRow(NativeRoadFleetRows, 1);
        AddFleetRow(NativeShipFleetRows, 2);
    }

    auto make_speed_btn = [&](const FString& Label, int32 Speed)
    {
        return SNew(SButton)
            .Visibility_Lambda([this, Speed]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return Speed == 8 && WA && WA->IsNativeOpenTTDViewActive()
                    ? EVisibility::Collapsed : EVisibility::Visible;
            })
            .ButtonColorAndOpacity(this, &STtdHudWidget::GetSpeedButtonColor, Speed)
            .OnClicked_Lambda([this, Speed]() -> FReply
            {
                if (ATtdPlayerController* PC = OwnerController.Get())
                {
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->SetSimSpeed(Speed);
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this, Label, Speed]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA || !WA->IsNativeOpenTTDViewActive()) return FText::FromString(Label);
                    if (Speed == 0) return FText::FromString(TEXT("||"));
                    if (Speed == 1) return FText::FromString(TEXT("1x"));
                    return FText::FromString(TEXT(">>"));
                }) ];
    };

    auto make_tool_btn = [&](const FString& Label, ETtdToolMode Mode)
    {
        return SNew(SButton)
            .Visibility_Lambda([this, Mode]()
            {
                if (Mode == ETtdToolMode::BuyLand)
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && WA->IsNativeOpenTTDViewActive()
                        ? EVisibility::Visible : EVisibility::Collapsed;
                }
                const bool bCompanyTool = Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
                    Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft;
                if (!bCompanyTool) return EVisibility::Visible;
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
                    WA->GetNativeOpenTTDSnapshot().bCompanyValid)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ButtonColorAndOpacity(this, &STtdHudWidget::GetToolButtonColor, static_cast<uint8>(Mode))
            .ToolTipText(Mode == ETtdToolMode::Waypoint
                ? FText::FromString(TEXT("Drag across parallel straight rail tiles to place or remove a waypoint. Hold Shift while placing to request an OpenTTD cost quote without building."))
                : Mode == ETtdToolMode::RaiseLand || Mode == ETtdToolMode::LowerLand
                ? FText::FromString(TEXT("Click a tile quadrant to select the corner OpenTTD raises or lowers."))
                : Mode == ETtdToolMode::BuyLand
                    ? FText::FromString(TEXT("Drag to buy land from OpenTTD. Hold Ctrl for a diagonal area; hold Shift to quote without buying."))
                    : Mode == ETtdToolMode::PlantTrees
                        ? FText::FromString(TEXT("Drag to plant the selected OpenTTD tree species (Random by default). Use Tree < and Tree > to cycle climate-available types. Hold Ctrl for a diagonal area; hold Shift to quote without planting."))
                    : FText::GetEmpty())
            .OnClicked_Lambda([this, Mode]() -> FReply
            {
                if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetToolMode(Mode);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ];
    };

    ChildSlot
    [
        SNew(SOverlay)
        + SOverlay::Slot()
        [
            SNew(SOverlay)
            .IsEnabled_Lambda([this]() { return !bShowQuitConfirmation; })
            + SOverlay::Slot()
            [
                SNew(SBox)
                .Visibility(this, &STtdHudWidget::GetClassicHudVisibility)
                [
                SNew(SVerticalBox)

            // 1. Modern-Classic OpenTTD Top Toolbar + 2px Accent Border
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(SBorder)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.08f, 0.11f, 0.14f, 0.95f))
                    .Padding(FMargin(8.0f, 5.0f))
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.17f, 0.36f, 0.26f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowGameMenu = !PC->bShowGameMenu;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("MENU (Esc)"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_speed_btn(TEXT("|| (Spc)"), 0) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_speed_btn(TEXT("> 1x"), 1) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_speed_btn(TEXT(">> 4x"), 4) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_speed_btn(TEXT(">>> 8x"), 8) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->QuickSave();
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Save"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->QuickLoad();
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Load"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetFinancesWindowVisible(!PC->bShowFinancesWindow);
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Finances (F)"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowTrainListWindow = !PC->bShowTrainListWindow;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Trains"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowRoadVehListWindow = !PC->bShowRoadVehListWindow;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Road Vehs"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowTownListWindow = !PC->bShowTownListWindow;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Towns"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.15f, 0.18f, 0.22f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowIndustryListWindow = !PC->bShowIndustryListWindow;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Industries"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(this, &STtdHudWidget::GetToolButtonColor, static_cast<uint8>(ETtdToolMode::BuildHQ))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetToolMode(ETtdToolMode::BuildHQ);
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("HQ (H)"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.12f, 0.28f, 0.18f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowRailToolbar = !PC->bShowRailToolbar;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Rail (A)"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.20f, 0.22f, 0.28f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowRoadToolbar = !PC->bShowRoadToolbar;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Roads (B)"))) ]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.25f, 0.14f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowLandscapeToolbar = !PC->bShowLandscapeToolbar;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Landscape (Q/W/E)"))) ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(12.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text(this, &STtdHudWidget::GetStatusBarText)
                            .ColorAndOpacity(FLinearColor(0.92f, 0.96f, 0.94f))
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.28f, 0.16f, 0.16f, 1.0f))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->CloseAllWindows();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Close All (Del)"))) ]
                        ]
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(SBorder)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.17f, 0.36f, 0.26f, 1.0f))
                    .Padding(FMargin(0.0f, 1.0f))
                ]
            ]

        // 2. Rail Construction Toolbar (OpenTTD DarkGreen)
        + SVerticalBox::Slot()
        .AutoHeight()
        .HAlign(HAlign_Left)
        .Padding(8.0f, 4.0f, 8.0f, 0.0f)
        [
            SNew(SBorder)
            .Visibility(this, &STtdHudWidget::GetRailToolbarVisibility)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.10f, 0.24f, 0.14f, 0.94f))
            .Padding(FMargin(6.0f, 4.0f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("1:|"), ETtdToolMode::RailNS) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("2:/"), ETtdToolMode::RailNE) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("3:-"), ETtdToolMode::RailEW) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("4:\\"), ETtdToolMode::RailNW) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("5/A:AutoRail"), ETtdToolMode::AutoRail) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("6/D:Dynamite"), ETtdToolMode::Dynamite) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("7:Depot"), ETtdToolMode::Depot) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("8:Waypoint"), ETtdToolMode::Waypoint) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("T:Bridge / Train"), ETtdToolMode::BuyTrain) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("9:Station"), ETtdToolMode::Station) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("S:Signal"), ETtdToolMode::Signal) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Rail Tunnel"), ETtdToolMode::TunnelRail) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 2.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(FLinearColor(0.24f, 0.36f, 0.46f, 1.0f))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->RotatePlacementFacing();
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(this, &STtdHudWidget::GetRotateButtonText) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(this, &STtdHudWidget::GetRemoveButtonColor)
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->ToggleRemoveMode();
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("R:Remove"))) ]
                ]
            ]
        ]
        // 2b. Road Construction Toolbar
        + SVerticalBox::Slot()
        .AutoHeight()
        .HAlign(HAlign_Left)
        .Padding(8.0f, 4.0f, 8.0f, 0.0f)
        [
            SNew(SBorder)
            .Visibility(this, &STtdHudWidget::GetRoadToolbarVisibility)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.18f, 0.18f, 0.22f, 0.94f))
            .Padding(FMargin(6.0f, 4.0f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Road (Drag)"), ETtdToolMode::BuildRoad) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Road Depot"), ETtdToolMode::RoadDepot) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Road Tunnel"), ETtdToolMode::TunnelRoad) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Buy Road Vehicle"), ETtdToolMode::BuyRoadVehicle) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Bus Station ($1.2k)"), ETtdToolMode::BusStop) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Truck Bay ($1.5k)"), ETtdToolMode::TruckStop) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Dock"), ETtdToolMode::Dock) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Ship Depot"), ETtdToolMode::ShipDepot) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Buy Ship"), ETtdToolMode::BuyShip) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Airport"), ETtdToolMode::BuildAirport) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Buy Aircraft"), ETtdToolMode::BuyAircraft) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 2.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(FLinearColor(0.24f, 0.36f, 0.46f, 1.0f))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->RotatePlacementFacing();
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(this, &STtdHudWidget::GetRotateButtonText) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(this, &STtdHudWidget::GetRemoveButtonColor)
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->ToggleRemoveMode();
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("R:Remove"))) ]
                ]
            ]
        ]

        // 3. Landscaping Toolbar
        + SVerticalBox::Slot()
        .AutoHeight()
        .HAlign(HAlign_Left)
        .Padding(8.0f, 4.0f, 8.0f, 0.0f)
        [
            SNew(SBorder)
            .Visibility(this, &STtdHudWidget::GetLandscapeToolbarVisibility)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.16f, 0.22f, 0.10f, 0.94f))
            .Padding(FMargin(6.0f, 4.0f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("Q:Lower"), ETtdToolMode::LowerLand) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("W:Raise"), ETtdToolMode::RaiseLand) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("E:Level (Drag)"), ETtdToolMode::LevelLand) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("U:Buy Land"), ETtdToolMode::BuyLand) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("D:Dynamite"), ETtdToolMode::Dynamite) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ make_tool_btn(TEXT("I:Plant Trees"), ETtdToolMode::PlantTrees) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                [
                    SNew(SButton)
                    .Visibility_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        return WA && WA->IsNativeOpenTTDViewActive() ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .ToolTipText(FText::FromString(TEXT("Previous native tree species. Random is available at either end.")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->CycleNativeTreeType(-1);
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Tree <"))) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                [
                    SNew(SButton)
                    .Visibility_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        return WA && WA->IsNativeOpenTTDViewActive() ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .ToolTipText(FText::FromString(TEXT("Currently selected native tree species. Random is selected by default.")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get())
                            PC->SetToolMode(ETtdToolMode::PlantTrees);
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text_Lambda([this]()
                    {
                        const ATtdPlayerController* PC = OwnerController.Get();
                        return FText::FromString(PC ? PC->GetNativeTreeTypeLabel() : TEXT("Random tree type"));
                    }) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                [
                    SNew(SButton)
                    .Visibility_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        return WA && WA->IsNativeOpenTTDViewActive() ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .ToolTipText(FText::FromString(TEXT("Next native tree species. Random is available at either end.")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->CycleNativeTreeType(1);
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Tree >"))) ]
                ]
            ]
        ]

        // 4. Middle Area: Floating Windows on Left/Right + Open 3D Viewport in Center
        + SVerticalBox::Slot()
        .FillHeight(1.0f)
        .Padding(8.0f)
        [
            SNew(SHorizontalBox)

            // Left floating windows (Finances / Train List)
            + SHorizontalBox::Slot()
            .AutoWidth()
            .VAlign(VAlign_Top)
            [
                SNew(SVerticalBox)

                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetFinancesVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.08f, 0.12f, 0.18f, 0.94f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Company Finances ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowFinancesWindow = false;
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetFinancesText)
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->BorrowOrRepayLoan(10000);
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Borrow +$10k"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->BorrowOrRepayLoan(-10000);
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Repay -$10k"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetToolMode(ETtdToolMode::BuildHQ);
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Build HQ"))) ]
                            ]
                        ]
                    ]
                ]

                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetTrainListVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.10f, 0.12f, 0.16f, 0.94f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Trains List ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowTrainListWindow = false;
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetTrainListText)
                        ]
                    ]
                ]

                // Town Directory Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetTownListVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.10f, 0.14f, 0.13f, 0.95f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Town Directory ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply { if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowTownListWindow = false; return FReply::Handled(); })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetTownListText)
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().towns.size() > 0) PC->JumpCameraToTile(WA->GetSnapshot().towns[0].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Go #1"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().towns.size() > 1) PC->JumpCameraToTile(WA->GetSnapshot().towns[1].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Go #2"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().towns.size() > 2) PC->JumpCameraToTile(WA->GetSnapshot().towns[2].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Go #3"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().towns.size() > 3) PC->JumpCameraToTile(WA->GetSnapshot().towns[3].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Go #4"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().towns.size() > 4) PC->JumpCameraToTile(WA->GetSnapshot().towns[4].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Go #5"))) ] ]
                        ]
                    ]
                ]

                // Industry Directory Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetIndustryListVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.16f, 0.12f, 0.09f, 0.95f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Industry Directory ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply { if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowIndustryListWindow = false; return FReply::Handled(); })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetIndustryListText)
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().industries.size() > 0) PC->JumpCameraToTile(WA->GetSnapshot().industries[0].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("#1"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().industries.size() > 1) PC->JumpCameraToTile(WA->GetSnapshot().industries[1].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("#2"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().industries.size() > 2) PC->JumpCameraToTile(WA->GetSnapshot().industries[2].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("#3"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().industries.size() > 3) PC->JumpCameraToTile(WA->GetSnapshot().industries[3].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("#4"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().industries.size() > 4) PC->JumpCameraToTile(WA->GetSnapshot().industries[4].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("#5"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) if (WA->GetSnapshot().industries.size() > 5) PC->JumpCameraToTile(WA->GetSnapshot().industries[5].tile); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("#6"))) ] ]
                        ]
                    ]
                ]

                // Road Vehicles Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetRoadVehListVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.14f, 0.14f, 0.18f, 0.95f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Road Vehicles ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply { if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowRoadVehListWindow = false; return FReply::Handled(); })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetRoadVehListText)
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const auto& R = WA->GetSnapshot().road_vehicles; if (R.size() > 0) { PC->JumpCameraToTile({R[0].sub_tile.x / 16, R[0].sub_tile.y / 16, 0}); PC->OpenRoadVehId = static_cast<int32>(R[0].id); } } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Follow #1"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const auto& R = WA->GetSnapshot().road_vehicles; if (R.size() > 1) { PC->JumpCameraToTile({R[1].sub_tile.x / 16, R[1].sub_tile.y / 16, 0}); PC->OpenRoadVehId = static_cast<int32>(R[1].id); } } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Follow #2"))) ] ]
                        ]
                    ]
                ]

                // Options & Settings Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)[ BuildOptionsPanel() ]
            ]

            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(SSpacer) ]

            // Right floating windows (Depot / Train / Station)
            + SHorizontalBox::Slot()
            .AutoWidth()
            .VAlign(VAlign_Top)
            [
                SNew(SVerticalBox)

                // Road Depot Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetRoadDepotWindowVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.14f, 0.16f, 0.20f, 0.95f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(this, &STtdHudWidget::GetRoadDepotTitleText) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenRoadDepotId = -1;
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (auto* PC = OwnerController.Get())
                                        if (auto* WA = PC->GetWorldActor())
                                        {
                                            const auto& RDs = WA->GetSnapshot().road_depots;
                                            if (PC->OpenRoadDepotId >= 0 && static_cast<size_t>(PC->OpenRoadDepotId) < RDs.size())
                                            {
                                                if (WA->BuyRoadVehicleAtTile(RDs[PC->OpenRoadDepotId].tile, true, 0))
                                                    PC->OpenRoadVehId = WA->GetNewestRoadVehicleId();
                                            }
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Buy City Bus ($7,500)"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (auto* PC = OwnerController.Get())
                                        if (auto* WA = PC->GetWorldActor())
                                        {
                                            const auto& RDs = WA->GetSnapshot().road_depots;
                                            if (PC->OpenRoadDepotId >= 0 && static_cast<size_t>(PC->OpenRoadDepotId) < RDs.size())
                                            {
                                                if (WA->BuyRoadVehicleAtTile(RDs[PC->OpenRoadDepotId].tile, false, PC->GetSelectedCargoSlot()))
                                                    PC->OpenRoadVehId = WA->GetNewestRoadVehicleId();
                                            }
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Buy Truck ($8,500)"))) ]
                            ]
                        ]
                    ]
                ]

                // Depot Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetDepotWindowVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.14f, 0.16f, 0.12f, 0.95f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(this, &STtdHudWidget::GetDepotTitleText) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenDepotId = -1;
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->CycleTrainCargo();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(this, &STtdHudWidget::GetCargoButtonText) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenDepotId >= 0)
                                        if (WA->BuyLocomotiveAtDepot(static_cast<uint32>(PC->OpenDepotId), 0, PC->GetSelectedCargoSlot()))
                                            PC->OpenTrainId = WA->GetNewestTrainId();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Buy Iron Horse 0-6-0 ($19.5k)"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenDepotId >= 0)
                                        if (WA->BuyLocomotiveAtDepot(static_cast<uint32>(PC->OpenDepotId), 1, PC->GetSelectedCargoSlot()))
                                            PC->OpenTrainId = WA->GetNewestTrainId();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Buy Pacific 4-6-2 ($24k)"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenDepotId >= 0)
                                        if (WA->BuyLocomotiveAtDepot(static_cast<uint32>(PC->OpenDepotId), 2, PC->GetSelectedCargoSlot()))
                                            PC->OpenTrainId = WA->GetNewestTrainId();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Buy Centennial Diesel ($34k)"))) ]
                        ]
                    ]
                ]

                // Train Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetTrainWindowVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.14f, 0.11f, 0.11f, 0.95f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Train Control ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenTrainId = -1;
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetTrainWindowText)
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0)
                                        {
                                            if (WA->IsNativeOpenTTDViewActive()) WA->RequestNativeVehicleStartStop(static_cast<uint32>(PC->OpenTrainId));
                                            else WA->ToggleTrainStartStop(static_cast<uint32>(PC->OpenTrainId));
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Start/Stop"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .IsEnabled_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    if (!PC || !WA) return false;
                                    if (!WA->IsNativeOpenTTDViewActive()) return true;
                                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const Ttd3dBridge::VehicleDetailRecord& Entry)
                                    {
                                        return Entry.id == static_cast<uint32>(PC->OpenTrainId);
                                    });
                                    return Detail && (Detail->state_flags & 0x10) == 0;
                                })
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0)
                                        {
                                            if (WA->IsNativeOpenTTDViewActive()) WA->RequestNativeTrainReverse(static_cast<uint32>(PC->OpenTrainId));
                                            else WA->ReverseTrain(static_cast<uint32>(PC->OpenTrainId));
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Reverse"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .IsEnabled_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    if (!WA) return false;
                                    if (!WA->IsNativeOpenTTDViewActive()) return true;
                                    if (!PC || PC->OpenRoadVehId < 0) return false;
                                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const Ttd3dBridge::VehicleDetailRecord& Entry)
                                    {
                                        return Entry.id == static_cast<uint32>(PC->OpenRoadVehId);
                                    });
                                    return Detail && (Detail->state_flags & 0x10) != 0;
                                })
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && !WA->IsNativeOpenTTDViewActive() && PC->OpenTrainId >= 0)
                                            WA->AttachWagonToTrain(static_cast<uint32>(PC->OpenTrainId), PC->GetSelectedCargoSlot());
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("+Wagon"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        PC->SetToolMode(ETtdToolMode::PickOrderStation);
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("+Go To"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0)
                                        {
                                            if (WA->IsNativeOpenTTDViewActive()) WA->RequestNativeVehicleClearOrders(static_cast<uint32>(PC->OpenTrainId));
                                            else WA->ClearTrainOrders(static_cast<uint32>(PC->OpenTrainId));
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear Orders"))) ]
                            ]
                        ]
                    ]
                ]

                // Road Vehicle Control Window
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SBorder)
                    .Visibility(this, &STtdHudWidget::GetRoadVehWindowVisibility)
                    .BorderImage(WhiteBrush)
                    .BorderBackgroundColor(FLinearColor(0.12f, 0.14f, 0.18f, 0.96f))
                    .Padding(FMargin(10.0f, 8.0f))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(STextBlock).Text(FText::FromString(TEXT("=== Road Vehicle Orders ==="))) ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenRoadVehId = -1;
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(STextBlock).Text(this, &STtdHudWidget::GetRoadVehWindowText)
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .ButtonColorAndOpacity(FLinearColor(0.18f, 0.55f, 0.34f, 1.0f))
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0)
                                        {
                                            if (WA->IsNativeOpenTTDViewActive()) WA->RequestNativeVehicleStartStop(static_cast<uint32>(PC->OpenRoadVehId));
                                            else WA->ToggleRoadVehicleStartStop(static_cast<uint32>(PC->OpenRoadVehId));
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Start / Stop"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .ButtonColorAndOpacity(FLinearColor(0.18f, 0.42f, 0.72f, 1.0f))
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        PC->SetToolMode(ETtdToolMode::PickRoadOrder);
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("+Go To (Pick Dest)"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0)
                                        {
                                            if (WA->IsNativeOpenTTDViewActive()) WA->RequestNativeVehicleClearOrders(static_cast<uint32>(PC->OpenRoadVehId));
                                            else WA->ClearRoadVehicleOrders(static_cast<uint32>(PC->OpenRoadVehId));
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear"))) ]
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [
                                SNew(SButton)
                                .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && !WA->IsNativeOpenTTDViewActive(); })
                                .ButtonColorAndOpacity(FLinearColor(0.58f, 0.18f, 0.18f, 1.0f))
                                .OnClicked_Lambda([this]() -> FReply
                                {
                                    if (ATtdPlayerController* PC = OwnerController.Get())
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0)
                                        {
                                            if (WA->IsNativeOpenTTDViewActive())
                                            {
                                                if (WA->RequestNativeSellRoadVehicle(static_cast<uint32>(PC->OpenRoadVehId))) PC->OpenRoadVehId = -1;
                                            }
                                            else
                                            {
                                                WA->SellRoadVehicle(static_cast<uint32>(PC->OpenRoadVehId));
                                                PC->OpenRoadVehId = -1;
                                            }
                                        }
                                    return FReply::Handled();
                                })
                                [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell"))) ]
                            ]
                        ]
                    ]
                ]

                // Station Window
                + SVerticalBox::Slot().AutoHeight() [ BuildStationWindow(false) ]
            ]
        ]

        // 5. Classic OpenTTD 3-Column Bottom Status Bar
        + SVerticalBox::Slot()
        .AutoHeight()
        [
            SNew(SBorder)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.08f, 0.11f, 0.14f, 0.95f))
            .Padding(FMargin(12.0f, 6.0f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 18.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(this, &STtdHudWidget::GetBottomDateText)
                    .ColorAndOpacity(FLinearColor(0.98f, 0.85f, 0.40f))
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Text(this, &STtdHudWidget::GetBottomStatusText)
                    .ColorAndOpacity(FLinearColor(0.90f, 0.94f, 0.98f))
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(18.0f, 0.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(this, &STtdHudWidget::GetBottomCashText)
                    .ColorAndOpacity(FLinearColor(0.32f, 0.94f, 0.52f))
                ]
            ]
        ]
        ]
        ]

        + SOverlay::Slot()
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        [ BuildNativeNewGRFManagerPanel() ]
        + SOverlay::Slot()
        [ BuildNativeAircraftOverlay() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Right)
        .VAlign(VAlign_Center)
        .Padding(FMargin(12.0f, 0.0f, 18.0f, 0.0f))
        [ BuildStationWindow(true) ]
        + SOverlay::Slot()
        .HAlign(HAlign_Right)
        .VAlign(VAlign_Center)
        .Padding(FMargin(12.0f, 0.0f, 18.0f, 0.0f))
        [ BuildNativeTownDetailWindow() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Right)
        .VAlign(VAlign_Center)
        .Padding(FMargin(12.0f, 0.0f, 18.0f, 0.0f))
        [ BuildNativeIndustryDetailWindow() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Right)
        .VAlign(VAlign_Top)
        .Padding(12.0f, 66.0f, 12.0f, 0.0f)
        [ BuildNativeNewsPanel() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        [ BuildNativeSubsidyWindow() ]
        + SOverlay::Slot()
        [ BuildNativeTransparencyAndSignPanels() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Top)
        .Padding(0.0f, 96.0f, 0.0f, 0.0f)
        [ BuildNativeNewsAlert() ]
        + SOverlay::Slot()
        .VAlign(VAlign_Bottom)
        .Padding(12.0f, 0.0f, 12.0f, 10.0f)
        [
            SNew(SBorder)
            .Visibility(this, &STtdHudWidget::GetNativeHudVisibility)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
            .Padding(1.0f)
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush)
                .BorderBackgroundColor(FLinearColor(0.04f, 0.065f, 0.10f, 0.96f))
                .Padding(FMargin(10.0f, 5.0f))
                [
                    SNew(SHorizontalBox)
                    // Left: Date & Simulation State pill (click toggles pause)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Click to Pause / Resume simulation (F1)")))
                        .ButtonColorAndOpacity_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (WA && WA->GetNativeOpenTTDSnapshot().bPaused) return FLinearColor(0.55f, 0.36f, 0.10f, 1.0f);
                            if (WA && WA->GetNativeOpenTTDSnapshot().bFastForward) return FLinearColor(0.14f, 0.44f, 0.28f, 1.0f);
                            return FLinearColor(0.10f, 0.16f, 0.24f, 1.0f);
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                                if (auto* WA = PC->GetWorldActor())
                                    WA->RequestNativePause(!WA->GetNativeOpenTTDSnapshot().bPaused);
                            return FReply::Handled();
                        })
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                            [
                                SNew(STtdIconGlyph).Size(16.0f).Icon_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    if (WA && WA->GetNativeOpenTTDSnapshot().bPaused) return ETtdHudIcon::Pause;
                                    if (WA && WA->GetNativeOpenTTDSnapshot().bFastForward) return ETtdHudIcon::FastForward;
                                    return ETtdHudIcon::Play;
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                            [
                                SNew(STextBlock)
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
                                .ColorAndOpacity(FLinearColor(0.98f, 0.86f, 0.44f))
                                .Text_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    if (!WA) return FText::FromString(TEXT("1950-01-01"));
                                    const auto& N = WA->GetNativeOpenTTDSnapshot();
                                    return FText::FromString(FString::Printf(TEXT("%04d-%02u-%02u%s"),
                                        N.CalendarYear, static_cast<uint32>(N.CalendarMonth) + 1, static_cast<uint32>(N.CalendarDay),
                                        N.bPaused ? TEXT(" [PAUSED]") : (N.bFastForward ? TEXT(" [FF]") : TEXT(""))));
                                })
                            ]
                        ]
                    ]
                    // Center: Clean single-line Active Tool / Tile / Live News Ticker
                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(10.0f, 0.0f)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
                        .ColorAndOpacity(FLinearColor(0.86f, 0.92f, 0.98f))
                        .Text_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!PC || !WA) return FText::GetEmpty();
                            const FString Toast = WA->GetLastToastMessage();
                            const FString Mode = PC->GetActiveModeStatusText();
                            const auto Tile = PC->GetHoveredTile();
                            if (!Toast.IsEmpty())
                            {
                                return FText::FromString(FString::Printf(TEXT("%s  •  (%d, %d)  •  %s"), *Mode, Tile.x, Tile.y, *Toast));
                            }
                            return FText::FromString(FString::Printf(TEXT("%s  •  Tile (%d, %d)"), *Mode, Tile.x, Tile.y));
                        })
                    ]
                    // Right: Company Cash & Loan badge (click opens Finances & HQ)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Click to open Company Finances & Build HQ (F8)")))
                        .ButtonColorAndOpacity(FLinearColor(0.10f, 0.19f, 0.16f, 1.0f))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get()) PC->bShowFinancesWindow = !PC->bShowFinancesWindow;
                            return FReply::Handled();
                        })
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                            [ SNew(STtdIconGlyph).Icon(ETtdHudIcon::Finances).Size(18.0f) ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                            [
                                SNew(STextBlock)
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
                                .ColorAndOpacity(FLinearColor(0.36f, 0.95f, 0.56f))
                                .Text_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    if (!WA) return FText::FromString(TEXT("$0"));
                                    const auto& N = WA->GetNativeOpenTTDSnapshot();
                                    return FText::FromString(FString::Printf(TEXT("$%lld  (Loan $%lld)"),
                                        static_cast<long long>(N.CompanyMoney), static_cast<long long>(N.CompanyLoan)));
                                })
                            ]
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Show Controls & Hotkeys Quick Reference (?)")))
                        .ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(bShowNativeHelpWindow); })
                        .OnClicked_Lambda([this]() -> FReply { bShowNativeHelpWindow = !bShowNativeHelpWindow; return FReply::Handled(); })
                        [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11)).Text(FText::FromString(TEXT("?"))) ]
                    ]
                ]
            ]
        ]

        + SOverlay::Slot()
        .HAlign(HAlign_Left)
        .VAlign(VAlign_Top)
        .Padding(8.0f, 8.0f, 8.0f, 0.0f)
        [ BuildNativeQuickAccessBar() ]

        + SOverlay::Slot()
        .HAlign(HAlign_Right)
        .VAlign(VAlign_Top)
        .Padding(TAttribute<FMargin>::CreateLambda([this]() { const auto M = ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y); return FMargin(M.margin, M.right_dock_top, M.margin, 0.0f); }))
        [
            SNew(SBox)
            .WidthOverride_Lambda([this]() { return FMath::Max(0.0f, ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_width - 2.0f); })
            .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_height; })
            [
                SNew(SScrollBox)
                + SScrollBox::Slot()
                [
                    SNew(SVerticalBox)
                    // Redundant right-hand text stack removed — all management actions live in the 3D icon Top Toolbar.
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SHorizontalBox)
                        .Visibility_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            return PC && PC->InspectedForeignServiceId >= 0 ? GetNativeHudVisibility() : EVisibility::Collapsed;
                        })
                        + SHorizontalBox::Slot().FillWidth(1.0f)
                        [
                            SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                const auto* State = WA ? WA->GetNativeVehicleService(PC->InspectedForeignServiceId) : nullptr;
                                if (State && State->Record.valid)
                                    return FText::FromString(UTF8_TO_TCHAR(State->Record.display_label));
                                return State && State->RefreshAt > 0.0
                                    ? NSLOCTEXT("TtdService", "Unavailable", "Service details unavailable")
                                    : NSLOCTEXT("TtdService", "Loading", "Reading service details...");
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SButton).OnClicked_Lambda([this]()
                            {
                                if (auto* PC = OwnerController.Get()) PC->InspectedForeignServiceId = -1;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(NSLOCTEXT("TtdService", "Close", "Close")) ]
                        ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                    [ BuildNativeDepotInspectionPanel() ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 3.0f)
                    [ BuildNativeMapOverviewPanel() ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 2.0f)
                    [
                        SNew(SBox)
                        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && !PC->bShowNativeConstructionWindow ? EVisibility::Visible : EVisibility::Collapsed; })
                        [ BuildNativeAirportPicker() ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 2.0f)
                    [
                        SNew(SBox)
                        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && !PC->bShowNativeConstructionWindow ? EVisibility::Visible : EVisibility::Collapsed; })
                        [ BuildNativeRailTypePicker() ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 2.0f)
                    [
                        SNew(SBox)
                        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && !PC->bShowNativeConstructionWindow ? EVisibility::Visible : EVisibility::Collapsed; })
                        [ BuildNativeRoadTypePicker() ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                    [
                        SNew(SBorder)
                        .Visibility(this, &STtdHudWidget::GetNativeFinancesVisibility)
                        .BorderImage(WhiteBrush)
                        .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
                        .Padding(1.0f)
                        [
                            SNew(SBorder)
                            .BorderImage(WhiteBrush)
                            .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f))
                            .Padding(FMargin(10.0f, 8.0f))
                            [
                                SNew(SVerticalBox)
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                                [
                                    SNew(SHorizontalBox)
                                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                                    [ SNew(STtdIconGlyph).Icon(ETtdHudIcon::Finances).Size(18.0f) ]
                                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                                    [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11)).ColorAndOpacity(FLinearColor(0.84f, 0.92f, 1.0f)).Text(FText::FromString(TEXT("COMPANY FINANCES & HQ"))) ]
                                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                                    [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.45f, 0.18f, 0.20f, 1.0f)).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->SetFinancesWindowVisible(false); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("×"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                                [
                                    SNew(SHorizontalBox)
                                    + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                                    [ SNew(SButton).HAlign(HAlign_Center).ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(NativeEconomyTab == 0); }).OnClicked_Lambda([this]() -> FReply { NativeEconomyTab = 0; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Finances"))) ] ]
                                    + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                                    [ SNew(SButton).HAlign(HAlign_Center).ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(NativeEconomyTab == 1); }).OnClicked_Lambda([this]() -> FReply { NativeEconomyTab = 1; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("League"))) ] ]
                                    + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                                    [ SNew(SButton).HAlign(HAlign_Center).ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(NativeEconomyTab == 2); }).OnClicked_Lambda([this]() -> FReply { NativeEconomyTab = 2; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Subsidies"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                                [
                                    SNew(SBorder)
                                    .Visibility_Lambda([this]() { return NativeEconomyTab == 1 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    .BorderImage(WhiteBrush)
                                    .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                                    .Padding(FMargin(8.0f, 6.0f))
                                    [
                                        SNew(STextBlock)
                                        .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                                        .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                        .AutoWrapText(true)
                                        .Text_Lambda([this]()
                                        {
                                            const auto* PC = OwnerController.Get();
                                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                            if (!WA || !WA->GetNativeOpenTTDSnapshot().bCompanyValid) return FText::FromString(TEXT("No active company."));
                                            const auto& S = WA->GetNativeOpenTTDSnapshot();
                                            int32 OwnedVehs = 0;
                                            for (const auto& V : S.Vehicles)
                                                if (V.owner == S.LocalCompany && (V.vehicle_type != 0 || (V.role_flags & 0x01) != 0)) ++OwnedVehs;
                                            const int64 NetWorth = S.CompanyMoney - S.CompanyLoan;
                                            return FText::FromString(FString::Printf(
                                                TEXT("COMPANY PERFORMANCE LEAGUE\n"
                                                     "Company     : %s\n"
                                                     "President   : %s\n"
                                                     "Year        : %04d\n"
                                                     "Cash        : $%lld\n"
                                                     "Loan        : $%lld\n"
                                                     "Net Worth   : $%lld\n"
                                                     "Active Fleet: %d vehicles"),
                                                *S.NativeCompanyName, *S.NativePresidentName, S.CalendarYear,
                                                S.CompanyMoney, S.CompanyLoan, NetWorth, OwnedVehs));
                                        })
                                    ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                                [
                                    SNew(SBorder)
                                    .Visibility_Lambda([this]() { return NativeEconomyTab == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    .BorderImage(WhiteBrush)
                                    .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                                    .Padding(FMargin(8.0f, 6.0f))
                                    [
                                        SNew(STextBlock)
                                        .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                                        .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                        .AutoWrapText(true)
                                        .Text_Lambda([this]()
                                        {
                                            const auto* PC = OwnerController.Get();
                                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                            if (!WA) return FText::FromString(TEXT("No subsidy data."));
                                            const auto& Subs = WA->GetNativeOpenTTDSnapshot().Subsidies;
                                            if (Subs.IsEmpty()) return FText::FromString(TEXT("SUBSIDIES\nNo active or awarded subsidies yet.\nNew subsidy offers appear periodically in News."));
                                            FString Out = FString::Printf(TEXT("SUBSIDIES (%d active/awarded)\n"), Subs.Num());
                                            const int32 Show = FMath::Min(Subs.Num(), 8);
                                            for (int32 i = 0; i < Show; ++i)
                                            {
                                                const auto& Sub = Subs[i];
                                                Out += FString::Printf(TEXT("  #%u  %s: %s -> %s  (%s, %um)\n"),
                                                    Sub.id, UTF8_TO_TCHAR(Sub.cargo_name), UTF8_TO_TCHAR(Sub.source_name), UTF8_TO_TCHAR(Sub.destination_name),
                                                    Sub.awarded_company != 0xFF ? TEXT("Awarded") : TEXT("Open offer"), Sub.remaining_months);
                                            }
                                            return FText::FromString(Out);
                                        })
                                    ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                                [
                                    SNew(SBorder)
                                    .Visibility_Lambda([this]() { return NativeEconomyTab == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    .BorderImage(WhiteBrush)
                                    .BorderBackgroundColor(FLinearColor(0.03f, 0.05f, 0.08f, 0.94f))
                                    .Padding(FMargin(8.0f, 6.0f))
                                    [
                                        SNew(STextBlock)
                                        .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                                        .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                        .Text(this, &STtdHudWidget::GetNativeFinancesText)
                                    ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                                [
                                    SNew(STtdFinanceChart)
                                    .Visibility_Lambda([this]() { return NativeEconomyTab == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    .OwnerController(OwnerController)
                                ]
                                + SVerticalBox::Slot().AutoHeight()
                                [ BuildNativeCompanyIdentityEditor() ]
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SHorizontalBox)
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().bCompanyValid; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeLoan(true, false); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Borrow interval"))) ] ]
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().bCompanyValid; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeLoan(false, false); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Repay interval"))) ] ]
                            ]
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SHorizontalBox)
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().bCompanyValid; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeLoan(true, true); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Borrow max"))) ] ]
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().bCompanyValid; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeLoan(false, true); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Repay max"))) ] ]
                            ]
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
                            [
                                SNew(SHorizontalBox)
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [
                                    SNew(SButton)
                                    .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().bCompanyValid; })
                                    .ToolTipText(FText::FromString(TEXT("Build or relocate your Company Headquarters (click a clear 2x2 site on the map)")))
                                    .ButtonColorAndOpacity(this, &STtdHudWidget::GetToolButtonColor, static_cast<uint8>(ETtdToolMode::BuildHQ))
                                    .OnClicked_Lambda([this]() -> FReply
                                    {
                                        if (auto* PC = OwnerController.Get()) PC->SetToolMode(ETtdToolMode::BuildHQ);
                                        return FReply::Handled();
                                    })
                                    [
                                        SNew(SHorizontalBox)
                                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                                        [ SNew(STtdIconGlyph).Icon(ETtdHudIcon::Headquarters).Size(16.0f) ]
                                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Build HQ"))) ]
                                    ]
                                ]
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [
                                    SNew(SButton)
                                    .IsEnabled_Lambda([this]()
                                    {
                                        const auto* PC = OwnerController.Get();
                                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                        if (!WA || !WA->GetNativeOpenTTDSnapshot().bCompanyValid) return false;
                                        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                        return Snap.Tiles.ContainsByPredicate([&Snap](const Ttd3dBridge::TileRecord& T)
                                        {
                                            return T.tile_type == 10 && T.owner == Snap.LocalCompany;
                                        });
                                    })
                                    .ToolTipText(FText::FromString(TEXT("Center camera on your Company Headquarters")))
                                    .OnClicked_Lambda([this]() -> FReply
                                    {
                                        if (auto* PC = OwnerController.Get())
                                            if (const auto* WA = PC->GetWorldActor())
                                            {
                                                const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                                if (const auto* HqTile = Snap.Tiles.FindByPredicate([&Snap](const Ttd3dBridge::TileRecord& T)
                                                {
                                                    return T.tile_type == 10 && T.owner == Snap.LocalCompany;
                                                }))
                                                {
                                                    PC->JumpCameraToTile({ static_cast<int32>(HqTile->x), static_cast<int32>(HqTile->y), 0 });
                                                }
                                            }
                                        return FReply::Handled();
                                    })
                                    [
                                        SNew(SHorizontalBox)
                                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                                        [ SNew(STtdIconGlyph).Icon(ETtdHudIcon::Locate).Size(16.0f) ]
                                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Locate HQ"))) ]
                                    ]
                                ]
                            ]
                            ]
                        ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 3.0f)
                    [ BuildNativeGroupWindow() ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                    [ BuildNativeTrainFleetPanel(NativeTrainFleetRows) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                    [ BuildNativeShipFleetPanel(NativeShipFleetRows) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                    [ BuildNativeRoadFleetPanel(NativeRoadFleetRows) ]
                ]
            ]
        ]

        // 6. Modern-Classic OpenTTD Game Menu Overlay
        + SOverlay::Slot()
        [ BuildNativeTitleLauncher() ]
        + SOverlay::Slot()
        [ BuildGameMenu() ]

        + SOverlay::Slot()
        [ BuildNativeFileDialog() ]

        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center).Padding(FMargin(18.0f, 0.0f, 0.0f, 0.0f))
        [ BuildNativeEntityDirectoryWidget() ]
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this]() { const auto M = ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y); return FMargin(M.margin, M.left_panel_top, 0.0f, 0.0f); }))
        [ BuildNativeConstructionPalette() ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0.0f, 56.0f, 0.0f, 0.0f)
        [ BuildNativeErrorBanner() ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
        [ BuildNativeHelpOverlay() ]
        ]
        + SOverlay::Slot()
        [ BuildQuitConfirmationWidget() ]
    ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeTrainFleetPanel(TSharedRef<SVerticalBox> NativeTrainFleetRows)
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    auto make_tool_btn = [&](const FString& Label, ETtdToolMode Mode)
    {
        return SNew(SButton)
            .Visibility_Lambda([this, Mode]()
            {
                if (Mode == ETtdToolMode::BuyLand)
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && WA->IsNativeOpenTTDViewActive()
                        ? EVisibility::Visible : EVisibility::Collapsed;
                }
                const bool bCompanyTool = Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
                    Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft;
                if (!bCompanyTool) return EVisibility::Visible;
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
                    WA->GetNativeOpenTTDSnapshot().bCompanyValid)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ButtonColorAndOpacity(this, &STtdHudWidget::GetToolButtonColor, static_cast<uint8>(Mode))
            .ToolTipText(Mode == ETtdToolMode::Waypoint
                ? FText::FromString(TEXT("Drag across parallel straight rail tiles to place or remove a waypoint. Hold Shift while placing to request an OpenTTD cost quote without building."))
                : Mode == ETtdToolMode::RaiseLand || Mode == ETtdToolMode::LowerLand
                ? FText::FromString(TEXT("Click a tile quadrant to select the corner OpenTTD raises or lowers."))
                : Mode == ETtdToolMode::BuyLand
                    ? FText::FromString(TEXT("Drag to buy land from OpenTTD. Hold Ctrl for a diagonal area; hold Shift to quote without buying."))
                    : Mode == ETtdToolMode::PlantTrees
                        ? FText::FromString(TEXT("Drag to plant the selected OpenTTD tree species (Random by default). Use Tree < and Tree > to cycle climate-available types. Hold Ctrl for a diagonal area; hold Shift to quote without planting."))
                    : FText::GetEmpty())
            .OnClicked_Lambda([this, Mode]() -> FReply
            {
                if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetToolMode(Mode);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ];
    };
    auto MakeFleetTabBar = [this]()
    {
        auto MakeTabBtn = [this](const TCHAR* Label, int32 TabIndex)
        {
            return SNew(SButton)
                .ButtonColorAndOpacity_Lambda([this, TabIndex]() { return GetToggleColor(NativeFleetDetailTab == TabIndex); })
                .OnClicked_Lambda([this, TabIndex]() -> FReply { NativeFleetDetailTab = TabIndex; return FReply::Handled(); })
                .HAlign(HAlign_Center)
                [ SNew(STextBlock).Justification(ETextJustify::Center).AutoWrapText(true).Text(FText::FromString(Label)) ];
        };
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Orders"), 0) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Cargo &\nService"), 1) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Clone &\nReplace"), 2) ];
    };
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeTrainListVisibility)
        .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f)).Padding(1.0f)
        [
            SNew(SBox)
            .WidthOverride_Lambda([this]() { return FMath::Max(0.0f, ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_width - 2.0f); })
            .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_height; })
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f)).Padding(FMargin(10.0f, 8.0f))
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [ MakeTtdFramedHeader(ETtdHudIcon::TrainFleet, TEXT("TRAIN FLEET"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowTrainListWindow = false; return FReply::Handled(); })) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [ MakeTtdVehicleStatusBadge(OwnerController, [this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenTrainId : -1; }) ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->bHasSelectedNativeDepot ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ToolTipText(FText::FromString(TEXT("Return to the selected depot and buy catalog")))
                            .OnClicked_Lambda([this]() -> FReply { NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot); return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("< Back to Depot"))) ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                            .ColorAndOpacity(FLinearColor(0.76f, 0.84f, 0.94f))
                            .Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!WA) return FText::GetEmpty(); const int32 Count = GetNativeFleetFilteredRows(0).Num(); const int32 Start = TrainFleetPage * 128; const int32 End = FMath::Min(Start + 128, Count); return FText::FromString(FString::Printf(TEXT("Trains & free wagons: %d-%d of %d%s%s"), Count == 0 ? 0 : Start + 1, End, Count, PC && PC->bNativeFleetGroupFilter ? (PC->bNativeFleetIncludeSubgroups ? TEXT(" [group+]") : TEXT(" [group]")) : TEXT(""), WA->GetNativeOpenTTDSnapshot().bVehiclesTruncated ? TEXT(" [truncated]") : TEXT(""))); })
                        ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)[ BuildNativeFleetSortControl(0) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SNew(SWrapBox).UseAllottedSize(true)
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return TrainFleetPage > 0; }).OnClicked_Lambda([this]() -> FReply { TrainFleetPage = FMath::Max(0, TrainFleetPage - 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return (TrainFleetPage + 1) * 128 < GetNativeFleetFilteredRows(0).Num(); }).OnClicked_Lambda([this]() -> FReply { ++TrainFleetPage; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return !GetNativeFleetFilteredRows(0).IsEmpty(); }).ButtonColorAndOpacity(FLinearColor(0.18f, 0.48f, 0.28f, 1.0f)).ToolTipText(FText::FromString(TEXT("Start all trains in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, true, true, 0); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Start All"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return !GetNativeFleetFilteredRows(0).IsEmpty(); }).ButtonColorAndOpacity(FLinearColor(0.55f, 0.25f, 0.22f, 1.0f)).ToolTipText(FText::FromString(TEXT("Stop all trains in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, false, true, 0); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Stop All"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SNew(SBox).MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).fleet_list_max_height; })
                      [ SNew(SScrollBox) + SScrollBox::Slot() [ NativeTrainFleetRows ] ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 4.0f)
                    [ MakeFleetTabBar() ]
                    + SVerticalBox::Slot().AutoHeight()
                    [ SNew(STextBlock).AutoWrapText(true)
                        .Visibility_Lambda([this]() { return GetNativeFleetFilteredRows(0).IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                        .Text(FText::FromString(TEXT("No vehicles shown. Clear the group filter, or build or select a depot or hangar to buy one."))) ]
                    + SVerticalBox::Slot().FillHeight(1.0f)
                    [
                        SNew(SScrollBox)
                        + SScrollBox::Slot()
                        [
                            SNew(SVerticalBox)
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 6.0f)
                            [
                                SNew(SBorder)
                                .Visibility_Lambda([this]() { return HasNativeFleetSelection(0) ? EVisibility::Visible : EVisibility::Collapsed; })
                                .BorderImage(WhiteBrush)
                                .BorderBackgroundColor(FLinearColor(0.03f, 0.05f, 0.08f, 0.94f))
                                .Padding(FMargin(8.0f, 6.0f))
                                [
                                    SNew(STextBlock)
                                    .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                                    .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                    .Text(this, &STtdHudWidget::GetTrainWindowText)
                                    .AutoWrapText(true)
                                ]
                            ]
                            // Tab 0: Orders & Primary Actions
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true).IsEnabled_Lambda([this]() { return HasNativeFleetSelection(0); })
                                                            + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ToolTipText(FText::FromString(TEXT("Sell the selected train locomotive (must be stopped in depot)"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenTrainId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenTrainId); }); return D && (D->state_flags & 0x10); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeSellTrainPart(static_cast<uint32>(PC->OpenTrainId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell train in depot"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.50f, 0.30f, 1.0f)).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeVehicleStartStop(static_cast<uint32>(PC->OpenTrainId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Start / Stop"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ make_tool_btn(TEXT("+ Station Order"), ETtdToolMode::PickOrderStation) ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeTrainReverse(static_cast<uint32>(PC->OpenTrainId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Reverse"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ToolTipText(FText::FromString(TEXT("Ignore the red signal ahead (Force Train Proceed)"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenTrainId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeForceTrainProceed(static_cast<uint32>(PC->OpenTrainId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Force Proceed"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenTrainId), false); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Send to Depot"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenTrainId), true); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Service"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeVehicleClearOrders(static_cast<uint32>(PC->OpenTrainId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear Orders"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 2.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return OwnerController.IsValid() && OwnerController->SelectedNativeOrderIndex > 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->SelectedNativeOrderIndex = FMath::Max(0, PC->SelectedNativeOrderIndex - 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev Order"))) ] ]
                                    + SWrapBox::Slot().Padding(4.0f, 4.0f) [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(FString::Printf(TEXT("Order #%d"), PC ? PC->SelectedNativeOrderIndex + 1 : 1)); }) ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenTrainId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenTrainId); }); return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) ++PC->SelectedNativeOrderIndex; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next Order"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenTrainId < 0 || PC->SelectedNativeOrderIndex <= 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenTrainId); }); return D && PC->SelectedNativeOrderIndex < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0 && PC->SelectedNativeOrderIndex > 0) { WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenTrainId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex - 1); --PC->SelectedNativeOrderIndex; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Up"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenTrainId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenTrainId); }); return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) { WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenTrainId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex + 1); ++PC->SelectedNativeOrderIndex; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Down"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenTrainId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenTrainId); }); return D && PC->SelectedNativeOrderIndex < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeDeleteVehicleOrder(static_cast<uint32>(PC->OpenTrainId), PC->SelectedNativeOrderIndex); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Delete"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ SNew(SBox).IsEnabled_Lambda([this]() { return HasNativeFleetSelection(0); }) [ BuildNativeSkipOrderControls(0) ] ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 2.0f)
                                [
                                    SNew(SBorder)
                                    .Visibility_Lambda([this]() { return HasNativeFleetSelection(0) ? EVisibility::Visible : EVisibility::Collapsed; })
                                    .BorderImage(WhiteBrush)
                                    .BorderBackgroundColor(FLinearColor(0.04f, 0.06f, 0.10f, 0.90f))
                                    .Padding(FMargin(6.0f, 5.0f))
                                    [
                                        SNew(SVerticalBox)
                                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 3.0f)
                                        [
                                            SNew(SHorizontalBox)
                                            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                                            [
                                                SNew(STextBlock)
                                                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                                                .ColorAndOpacity(FLinearColor(0.75f, 0.84f, 0.94f))
                                                .Text_Lambda([this]()
                                                {
                                                    const auto* PC = OwnerController.Get();
                                                    if (!PC) return FText::GetEmpty();
                                                    if (PC->SelectedNativeWagonId < 0) return FText::FromString(TEXT("Consist cars (click a car in depot to move / detach / sell):"));
                                                    return FText::FromString(FString::Printf(TEXT("Consist: car #%d selected (click target car for Move)"), PC->SelectedNativeWagonId));
                                                })
                                            ]
                                            + SHorizontalBox::Slot().AutoWidth()
                                            [
                                                SNew(SButton)
                                                .ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(bShowNativeCoupledWagonsInFleet); })
                                                .ToolTipText(FText::FromString(TEXT("Show or hide individual coupled wagons inside the main fleet list above")))
                                                .OnClicked_Lambda([this]() -> FReply { bShowNativeCoupledWagonsInFleet = !bShowNativeCoupledWagonsInFleet; TrainFleetPage = 0; return FReply::Handled(); })
                                                [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).Text_Lambda([this]() { return FText::FromString(bShowNativeCoupledWagonsInFleet ? TEXT("Hide list cars") : TEXT("List cars")); }) ]
                                            ]
                                        ]
                                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                        [
                                            ([this]() -> TSharedRef<SWidget>
                                            {
                                                auto GetOrderedConsistCars = [this]() -> TArray<Ttd3dBridge::VehicleRecord>
                                                {
                                                    TArray<Ttd3dBridge::VehicleRecord> Ordered;
                                                    const auto* PC = OwnerController.Get();
                                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                                    if (!PC || !WA || PC->OpenTrainId < 0) return Ordered;
                                                    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                                    const uint32 HeadId = static_cast<uint32>(PC->OpenTrainId);
                                                    uint32 Cursor = HeadId;
                                                    for (int32 Step = 0; Step < 24 && Cursor != UINT32_MAX; ++Step)
                                                    {
                                                        const auto* Part = Snap.TrainFleetVehicles.FindByPredicate([Cursor](const auto& X) { return X.id == Cursor; });
                                                        if (!Part) break;
                                                        Ordered.Add(*Part);
                                                        Cursor = Part->next_vehicle_id;
                                                    }
                                                    if (Ordered.IsEmpty())
                                                    {
                                                        for (const auto& Part : Snap.TrainFleetVehicles)
                                                            if (Part.consist_head_id == HeadId) Ordered.Add(Part);
                                                    }
                                                    return Ordered;
                                                };
                                                TSharedRef<SWrapBox> Strip = SNew(SWrapBox).UseAllottedSize(true);
                                                for (int32 CarSlot = 0; CarSlot < 16; ++CarSlot)
                                                {
                                                    Strip->AddSlot().Padding(1.5f)
                                                    [
                                                        SNew(SButton)
                                                        .Visibility_Lambda([GetOrderedConsistCars, CarSlot]()
                                                        {
                                                            return GetOrderedConsistCars().IsValidIndex(CarSlot) ? EVisibility::Visible : EVisibility::Collapsed;
                                                        })
                                                        .ButtonColorAndOpacity_Lambda([this, GetOrderedConsistCars, CarSlot]()
                                                        {
                                                            const auto* PC = OwnerController.Get();
                                                            const auto Cars = GetOrderedConsistCars();
                                                            if (PC && Cars.IsValidIndex(CarSlot))
                                                            {
                                                                const int32 CarId = static_cast<int32>(Cars[CarSlot].id);
                                                                if (PC->SelectedNativeWagonId == CarId) return FLinearColor(0.68f, 0.46f, 0.14f, 1.0f);
                                                                if (PC->SelectedNativeDestinationVehicleId == CarId) return FLinearColor(0.18f, 0.44f, 0.68f, 1.0f);
                                                            }
                                                            return FLinearColor(0.14f, 0.19f, 0.26f, 0.96f);
                                                        })
                                                        .ToolTipText_Lambda([this, GetOrderedConsistCars, CarSlot]()
                                                        {
                                                            const auto* PC = OwnerController.Get();
                                                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                                            const auto Cars = GetOrderedConsistCars();
                                                            if (!WA || !Cars.IsValidIndex(CarSlot)) return FText::GetEmpty();
                                                            const auto& C = Cars[CarSlot];
                                                            return FText::FromString(FString::Printf(TEXT("Car #%u — %s"), C.id, *LookupNativeEngineDisplayName(WA->GetNativeOpenTTDSnapshot(), C.engine_id)));
                                                        })
                                                        .OnClicked_Lambda([this, GetOrderedConsistCars, CarSlot]() -> FReply
                                                        {
                                                            auto* PC = OwnerController.Get();
                                                            const auto Cars = GetOrderedConsistCars();
                                                            if (PC && Cars.IsValidIndex(CarSlot))
                                                            {
                                                                const int32 CarId = static_cast<int32>(Cars[CarSlot].id);
                                                                const bool bHead = (Cars[CarSlot].role_flags & 0x01) != 0;
                                                                if (PC->SelectedNativeWagonId == CarId)
                                                                {
                                                                    PC->SelectedNativeWagonId = -1;
                                                                }
                                                                else if (PC->SelectedNativeWagonId >= 0 && PC->SelectedNativeWagonId != CarId)
                                                                {
                                                                    PC->SelectedNativeDestinationVehicleId = CarId;
                                                                }
                                                                else if (!bHead)
                                                                {
                                                                    PC->SelectedNativeWagonId = CarId;
                                                                    PC->SelectedNativeDestinationVehicleId = -1;
                                                                }
                                                            }
                                                            return FReply::Handled();
                                                        })
                                                        [
                                                            SNew(SHorizontalBox)
                                                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 3.0f, 0.0f)
                                                            [
                                                                SNew(STtdIconGlyph).Size(14.0f).Icon_Lambda([this, GetOrderedConsistCars, CarSlot]()
                                                                {
                                                                    const auto* PC = OwnerController.Get();
                                                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                                                    const auto Cars = GetOrderedConsistCars();
                                                                    if (!WA || !Cars.IsValidIndex(CarSlot)) return ETtdHudIcon::VehFreight;
                                                                    return ResolveNativeFleetRowIcon(WA->GetNativeOpenTTDSnapshot(), Cars[CarSlot], 0);
                                                                })
                                                            ]
                                                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                                                            [
                                                                SNew(STextBlock)
                                                                .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8))
                                                                .Text_Lambda([GetOrderedConsistCars, CarSlot]()
                                                                {
                                                                    const auto Cars = GetOrderedConsistCars();
                                                                    if (!Cars.IsValidIndex(CarSlot)) return FText::GetEmpty();
                                                                    return FText::FromString(FString::Printf(TEXT("#%u"), Cars[CarSlot].id));
                                                                })
                                                            ]
                                                        ]
                                                    ];
                                                }
                                                return Strip;
                                            }())
                                        ]
                                        + SVerticalBox::Slot().AutoHeight()
                                        [ SNew(SWrapBox).UseAllottedSize(true)
                                            + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->SelectedNativeWagonId < 0 || PC->SelectedNativeDestinationVehicleId < 0 || PC->SelectedNativeWagonId == PC->SelectedNativeDestinationVehicleId || PC->OpenTrainId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenTrainId); }); const auto& S = WA->GetNativeOpenTTDSnapshot(); const auto* Source = S.Vehicles.FindByPredicate([PC](const auto& V) { return V.id == static_cast<uint32>(PC->SelectedNativeWagonId); }); const auto* Destination = S.Vehicles.FindByPredicate([PC](const auto& V) { return V.id == static_cast<uint32>(PC->SelectedNativeDestinationVehicleId); }); const auto* SourceHead = Source ? S.VehicleDetails.FindByPredicate([Source](const auto& X) { return X.id == Source->consist_head_id; }) : nullptr; return HasNativeFleetSelection(0) && D && (D->state_flags & 0x10) && Destination && S.bCompanyValid && Destination->owner == S.LocalCompany && Destination->vehicle_type == 0 && Destination->consist_head_id == static_cast<uint32>(PC->OpenTrainId) && ttd3d::presentation::CanSellNativeTrainPart(Source, SourceHead, S.LocalCompany, S.bCompanyValid); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->SelectedNativeWagonId >= 0 && PC->SelectedNativeDestinationVehicleId >= 0) WA->RequestNativeMoveTrainPart(static_cast<uint32>(PC->SelectedNativeWagonId), static_cast<uint32>(PC->SelectedNativeDestinationVehicleId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Move Part"))) ] ]
                                            + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->SelectedNativeWagonId < 0) return false; const auto* V = WA->GetNativeOpenTTDSnapshot().Vehicles.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->SelectedNativeWagonId); }); if (!V || !HasNativeFleetSelection(0) || (V->role_flags & 0x08) != 0) return false; const auto& S = WA->GetNativeOpenTTDSnapshot(); const auto* D = S.VehicleDetails.FindByPredicate([V](const auto& X) { return X.id == V->consist_head_id; }); return ttd3d::presentation::CanSellNativeTrainPart(V, D, S.LocalCompany, S.bCompanyValid); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->SelectedNativeWagonId >= 0) WA->RequestNativeDetachTrainPart(static_cast<uint32>(PC->SelectedNativeWagonId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Detach Part"))) ] ]
                                            + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->SelectedNativeWagonId < 0) return false; const auto& S = WA->GetNativeOpenTTDSnapshot(); const auto* V = S.Vehicles.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->SelectedNativeWagonId); }); if (!V) return false; const auto* D = S.VehicleDetails.FindByPredicate([V](const auto& X) { return X.id == V->consist_head_id; }); return ttd3d::presentation::CanSellNativeTrainPart(V, D, S.LocalCompany, S.bCompanyValid); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->SelectedNativeWagonId >= 0) WA->RequestNativeSellTrainPart(static_cast<uint32>(PC->SelectedNativeWagonId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell Part"))) ] ]
                                        ]
                                    ]
                                ]
                            ]
                            // Tab 1: Cargo, Rename, Service & Timetable
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 1 ? EVisibility::Visible : EVisibility::Collapsed; })
                                .IsEnabled_Lambda([this]() { return HasNativeFleetSelection(0); })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeRefitWidget(0) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SBox).WidthOverride(180.0f) [ SAssignNew(NativeTrainNameBox, SEditableTextBox).HintText(FText::FromString(TEXT("Vehicle name (empty restores default)"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0 && NativeTrainNameBox.IsValid()) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenTrainId), NativeTrainNameBox->GetText().ToString()); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenTrainId >= 0) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenTrainId), FString()); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeVehicleServiceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenTrainId : -1; }) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeBulkTimetableControls(0) ]
                            ]
                            // Tab 2: Clone & Replace
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                                .IsEnabled_Lambda([this]() { return HasNativeFleetSelection(0); })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeCloneControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenTrainId : -1; }) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                [ BuildNativeReplaceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenTrainId : -1; }) ]
                            ]
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeShipFleetPanel(TSharedRef<SVerticalBox> NativeShipFleetRows)
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    auto MakeFleetTabBar = [this]()
    {
        auto MakeTabBtn = [this](const TCHAR* Label, int32 TabIndex)
        {
            return SNew(SButton)
                .ButtonColorAndOpacity_Lambda([this, TabIndex]() { return GetToggleColor(NativeFleetDetailTab == TabIndex); })
                .OnClicked_Lambda([this, TabIndex]() -> FReply { NativeFleetDetailTab = TabIndex; return FReply::Handled(); })
                .HAlign(HAlign_Center)
                [ SNew(STextBlock).Justification(ETextJustify::Center).AutoWrapText(true).Text(FText::FromString(Label)) ];
        };
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Orders"), 0) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Cargo &\nService"), 1) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Clone &\nReplace"), 2) ];
    };
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeShipListVisibility)
        .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f)).Padding(1.0f)
        [
            SNew(SBox)
            .WidthOverride_Lambda([this]() { return FMath::Max(0.0f, ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_width - 2.0f); })
            .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_height; })
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f)).Padding(FMargin(10.0f, 8.0f))
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [ MakeTtdFramedHeader(ETtdHudIcon::ShipFleet, TEXT("SHIP FLEET"), FOnClicked::CreateLambda([this]() -> FReply { bShowNativeShipListWindow = false; return FReply::Handled(); })) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [ MakeTtdVehicleStatusBadge(OwnerController, [this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenShipId : -1; }) ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->bHasSelectedNativeDepot ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ToolTipText(FText::FromString(TEXT("Return to the selected depot and buy catalog")))
                            .OnClicked_Lambda([this]() -> FReply { NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot); return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("< Back to Depot"))) ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f)).ColorAndOpacity(FLinearColor(0.76f, 0.84f, 0.94f)).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); if (!PC || !PC->GetWorldActor()) return FText::GetEmpty(); const int32 Count = GetNativeFleetFilteredRows(2).Num(); return FText::FromString(FString::Printf(TEXT("Ships: %d-%d of %d%s"), Count == 0 ? 0 : ShipFleetPage * 128 + 1, FMath::Min((ShipFleetPage + 1) * 128, Count), Count, PC->bNativeFleetGroupFilter ? (PC->bNativeFleetIncludeSubgroups ? TEXT(" [group+]") : TEXT(" [group]")) : TEXT(""))); }) ]
                    ]
                    + SVerticalBox::Slot().AutoHeight()[ BuildNativeFleetSortControl(2) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SNew(SWrapBox).UseAllottedSize(true)
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return ShipFleetPage > 0; }).OnClicked_Lambda([this]() -> FReply { ShipFleetPage = FMath::Max(0, ShipFleetPage - 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return (ShipFleetPage + 1) * 128 < GetNativeFleetFilteredRows(2).Num(); }).OnClicked_Lambda([this]() -> FReply { ++ShipFleetPage; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.48f, 0.28f, 1.0f)).ToolTipText(FText::FromString(TEXT("Start all ships in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, true, true, 2); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Start All"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.55f, 0.25f, 0.22f, 1.0f)).ToolTipText(FText::FromString(TEXT("Stop all ships in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, false, true, 2); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Stop All"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SNew(SBox).MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).fleet_list_max_height; })
                      [ SNew(SScrollBox) + SScrollBox::Slot() [ NativeShipFleetRows ] ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 4.0f)
                    [ MakeFleetTabBar() ]
                    + SVerticalBox::Slot().AutoHeight()
                    [ SNew(STextBlock).AutoWrapText(true)
                        .Visibility_Lambda([this]() { return GetNativeFleetFilteredRows(2).IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                        .Text(FText::FromString(TEXT("No vehicles shown. Clear the group filter, or build or select a depot or hangar to buy one."))) ]
                    + SVerticalBox::Slot().FillHeight(1.0f)
                    [
                        SNew(SScrollBox)
                        + SScrollBox::Slot()
                        [
                            SNew(SVerticalBox)
                            .IsEnabled_Lambda([this]() { return HasNativeFleetSelection(2); })
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                                                            + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ToolTipText(FText::FromString(TEXT("Send the selected ship to the nearest ship depot for servicing"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenShipId), true); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Send for service"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.50f, 0.30f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) WA->RequestNativeVehicleStartStop(static_cast<uint32>(PC->OpenShipId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Start / Stop"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.44f, 0.68f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) PC->SetToolMode(ETtdToolMode::PickOrderStation); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("+ Dock Order"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenShipId), false); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Send to Depot"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) WA->RequestNativeVehicleClearOrders(static_cast<uint32>(PC->OpenShipId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear Orders"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenShipId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenShipId); }); return D && (D->state_flags & 0x10); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) WA->RequestNativeSellShip(static_cast<uint32>(PC->OpenShipId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell in Depot"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                [ BuildNativeShipOrdersWidget() ]
                            ]
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 1 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SBox).WidthOverride(180.0f) [ SAssignNew(NativeShipNameBox, SEditableTextBox).HintText(FText::FromString(TEXT("Ship name (empty restores default)"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0 && NativeShipNameBox.IsValid(); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0 && NativeShipNameBox.IsValid()) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenShipId), NativeShipNameBox->GetText().ToString()); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenShipId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenShipId), FString()); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight() [ BuildNativeRefitWidget(2) ]
                                + SVerticalBox::Slot().AutoHeight() [ BuildNativeVehicleServiceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenShipId : -1; }) ]
                            ]
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeCloneControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenShipId : -1; }) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                [ BuildNativeReplaceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenShipId : -1; }) ]
                            ]
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeRoadFleetPanel(TSharedRef<SVerticalBox> NativeRoadFleetRows)
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    auto make_tool_btn = [&](const FString& Label, ETtdToolMode Mode)
    {
        return SNew(SButton)
            .Visibility_Lambda([this, Mode]()
            {
                if (Mode == ETtdToolMode::BuyLand)
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && WA->IsNativeOpenTTDViewActive()
                        ? EVisibility::Visible : EVisibility::Collapsed;
                }
                const bool bCompanyTool = Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
                    Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft;
                if (!bCompanyTool) return EVisibility::Visible;
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
                    WA->GetNativeOpenTTDSnapshot().bCompanyValid)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ButtonColorAndOpacity(this, &STtdHudWidget::GetToolButtonColor, static_cast<uint8>(Mode))
            .ToolTipText(Mode == ETtdToolMode::Waypoint
                ? FText::FromString(TEXT("Drag across parallel straight rail tiles to place or remove a waypoint. Hold Shift while placing to request an OpenTTD cost quote without building."))
                : Mode == ETtdToolMode::RaiseLand || Mode == ETtdToolMode::LowerLand
                ? FText::FromString(TEXT("Click a tile quadrant to select the corner OpenTTD raises or lowers."))
                : Mode == ETtdToolMode::BuyLand
                    ? FText::FromString(TEXT("Drag to buy land from OpenTTD. Hold Ctrl for a diagonal area; hold Shift to quote without buying."))
                    : Mode == ETtdToolMode::PlantTrees
                        ? FText::FromString(TEXT("Drag to plant the selected OpenTTD tree species (Random by default). Use Tree < and Tree > to cycle climate-available types. Hold Ctrl for a diagonal area; hold Shift to quote without planting."))
                    : FText::GetEmpty())
            .OnClicked_Lambda([this, Mode]() -> FReply
            {
                if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetToolMode(Mode);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ];
    };
    auto MakeFleetTabBar = [this]()
    {
        auto MakeTabBtn = [this](const TCHAR* Label, int32 TabIndex)
        {
            return SNew(SButton)
                .ButtonColorAndOpacity_Lambda([this, TabIndex]() { return GetToggleColor(NativeFleetDetailTab == TabIndex); })
                .OnClicked_Lambda([this, TabIndex]() -> FReply { NativeFleetDetailTab = TabIndex; return FReply::Handled(); })
                .HAlign(HAlign_Center)
                [ SNew(STextBlock).Justification(ETextJustify::Center).AutoWrapText(true).Text(FText::FromString(Label)) ];
        };
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Orders"), 0) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Cargo &\nService"), 1) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Clone &\nReplace"), 2) ];
    };
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeRoadVehListVisibility)
        .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f)).Padding(1.0f)
        [
            SNew(SBox)
            .WidthOverride_Lambda([this]() { return FMath::Max(0.0f, ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_width - 2.0f); })
            .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).right_dock_max_height; })
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush).BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f)).Padding(FMargin(10.0f, 8.0f))
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [ MakeTtdFramedHeader(ETtdHudIcon::RoadFleet, TEXT("ROAD & TRAM FLEET"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowRoadVehListWindow = false; return FReply::Handled(); })) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [ MakeTtdVehicleStatusBadge(OwnerController, [this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenRoadVehId : -1; }) ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->bHasSelectedNativeDepot ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ToolTipText(FText::FromString(TEXT("Return to the selected depot and buy catalog")))
                            .OnClicked_Lambda([this]() -> FReply { NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot); return FReply::Handled(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("< Back to Depot"))) ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f)).ColorAndOpacity(FLinearColor(0.76f, 0.84f, 0.94f)).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!WA) return FText::GetEmpty(); const int32 Count = GetNativeFleetFilteredRows(1).Num(); const int32 Start = RoadFleetPage * 128; const int32 End = FMath::Min(Start + 128, Count); return FText::FromString(FString::Printf(TEXT("Road & tram vehicles: %d-%d of %d%s%s"), Count == 0 ? 0 : Start + 1, End, Count, PC && PC->bNativeFleetGroupFilter ? (PC->bNativeFleetIncludeSubgroups ? TEXT(" [group+]") : TEXT(" [group]")) : TEXT(""), WA->GetNativeOpenTTDSnapshot().bVehiclesTruncated ? TEXT(" [truncated]") : TEXT(""))); }) ]
                    ]
                    + SVerticalBox::Slot().AutoHeight()[ BuildNativeFleetSortControl(1) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SNew(SWrapBox).UseAllottedSize(true)
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return RoadFleetPage > 0; }).OnClicked_Lambda([this]() -> FReply { RoadFleetPage = FMath::Max(0, RoadFleetPage - 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return (RoadFleetPage + 1) * 128 < GetNativeFleetFilteredRows(1).Num(); }).OnClicked_Lambda([this]() -> FReply { ++RoadFleetPage; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.48f, 0.28f, 1.0f)).ToolTipText(FText::FromString(TEXT("Start all road/tram vehicles in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, true, true, 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Start All"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.55f, 0.25f, 0.22f, 1.0f)).ToolTipText(FText::FromString(TEXT("Stop all road/tram vehicles in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, false, true, 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Stop All"))) ] ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SNew(SBox).MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).fleet_list_max_height; })
                      [ SNew(SScrollBox) + SScrollBox::Slot() [ NativeRoadFleetRows ] ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 4.0f)
                    [ MakeFleetTabBar() ]
                    + SVerticalBox::Slot().AutoHeight()
                    [ SNew(STextBlock).AutoWrapText(true)
                        .Visibility_Lambda([this]() { return GetNativeFleetFilteredRows(1).IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                        .Text(FText::FromString(TEXT("No vehicles shown. Clear the group filter, or build or select a depot or hangar to buy one."))) ]
                    + SVerticalBox::Slot().FillHeight(1.0f)
                    [
                        SNew(SScrollBox)
                        + SScrollBox::Slot()
                        [
                            SNew(SVerticalBox)
                            .IsEnabled_Lambda([this]() { return HasNativeFleetSelection(1); })
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 6.0f)
                            [
                                SNew(SBorder)
                                .Visibility_Lambda([this]() { return HasNativeFleetSelection(1) ? EVisibility::Visible : EVisibility::Collapsed; })
                                .BorderImage(WhiteBrush)
                                .BorderBackgroundColor(FLinearColor(0.03f, 0.05f, 0.08f, 0.94f))
                                .Padding(FMargin(8.0f, 6.0f))
                                [
                                    SNew(STextBlock)
                                    .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                                    .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                    .Text(this, &STtdHudWidget::GetRoadVehWindowText)
                                    .AutoWrapText(true)
                                ]
                            ]
                            // Tab 0: Orders & Primary Actions
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ToolTipText(FText::FromString(TEXT("Send the selected road or tram vehicle to the nearest depot and stop"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenRoadVehId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenRoadVehId), false); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Send to depot"))) ] ]
                        + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ToolTipText(FText::FromString(TEXT("Send the selected road or tram vehicle to the nearest depot for servicing"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenRoadVehId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenRoadVehId), true); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Send for service"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.50f, 0.30f, 1.0f)).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeVehicleStartStop(static_cast<uint32>(PC->OpenRoadVehId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Start / Stop"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ make_tool_btn(TEXT("+ Stop Order"), ETtdToolMode::PickRoadOrder) ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ToolTipText(FText::FromString(TEXT("Turn around / reverse the selected road or tram vehicle"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenRoadVehId >= 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeTurnRoadVehicle(static_cast<uint32>(PC->OpenRoadVehId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Turn Around"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeVehicleClearOrders(static_cast<uint32>(PC->OpenRoadVehId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear Orders"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenRoadVehId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenRoadVehId); }); return D && (D->state_flags & 0x10); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeSellRoadVehicle(static_cast<uint32>(PC->OpenRoadVehId)); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell in Depot"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 2.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { return OwnerController.IsValid() && OwnerController->SelectedNativeOrderIndex > 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->SelectedNativeOrderIndex = FMath::Max(0, PC->SelectedNativeOrderIndex - 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev Order"))) ] ]
                                    + SWrapBox::Slot().Padding(4.0f, 4.0f) [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(FString::Printf(TEXT("Order #%d"), PC ? PC->SelectedNativeOrderIndex + 1 : 1)); }) ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenRoadVehId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenRoadVehId); }); return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) ++PC->SelectedNativeOrderIndex; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next Order"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenRoadVehId < 0 || PC->SelectedNativeOrderIndex <= 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenRoadVehId); }); return D && PC->SelectedNativeOrderIndex < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0 && PC->SelectedNativeOrderIndex > 0) { WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenRoadVehId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex - 1); --PC->SelectedNativeOrderIndex; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Up"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenRoadVehId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenRoadVehId); }); return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) { WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenRoadVehId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex + 1); ++PC->SelectedNativeOrderIndex; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Down"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenRoadVehId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenRoadVehId); }); return D && PC->SelectedNativeOrderIndex < D->manual_order_count; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeDeleteVehicleOrder(static_cast<uint32>(PC->OpenRoadVehId), PC->SelectedNativeOrderIndex); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Delete"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeSkipOrderControls(1) ]
                            ]
                            // Tab 1: Cargo, Rename, Service & Timetable
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 1 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeRefitWidget(1) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                [ SNew(SWrapBox).UseAllottedSize(true)
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SBox).WidthOverride(180.0f) [ SAssignNew(NativeRoadVehicleNameBox, SEditableTextBox).HintText(FText::FromString(TEXT("Vehicle name (empty restores default)"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0 && NativeRoadVehicleNameBox.IsValid()) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenRoadVehId), NativeRoadVehicleNameBox->GetText().ToString()); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
                                    + SWrapBox::Slot().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenRoadVehId >= 0) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenRoadVehId), FString()); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
                                ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeVehicleServiceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenRoadVehId : -1; }) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeBulkTimetableControls(1) ]
                            ]
                            // Tab 2: Clone & Replace
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SVerticalBox)
                                .Visibility_Lambda([this]() { return NativeFleetDetailTab == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                [ BuildNativeCloneControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenRoadVehId : -1; }) ]
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                [ BuildNativeReplaceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenRoadVehId : -1; }) ]
                            ]
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeAircraftOverlay()
{
    TSharedRef<SVerticalBox> FleetRows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < 128; ++Row)
    {
        FleetRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(SButton)
            .HAlign(HAlign_Fill)
            .Visibility_Lambda([this, Row]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && PC->bShowAircraftListWindow && GetNativeFleetFilteredRows(3).IsValidIndex(AircraftFleetPage * 128 + Row) ? EVisibility::Visible : EVisibility::Collapsed; })
            .ButtonColorAndOpacity_Lambda([this, Row]()
            {
                const auto* PC = OwnerController.Get();
                const auto& Rows = GetNativeFleetFilteredRows(3);
                const int32 Index = AircraftFleetPage * 128 + Row;
                if (PC && Rows.IsValidIndex(Index) && PC->OpenAircraftId == static_cast<int32>(Rows[Index].id))
                    return FLinearColor(0.18f, 0.42f, 0.66f, 1.0f);
                return FLinearColor(0.12f, 0.16f, 0.22f, 0.96f);
            })
            .OnClicked_Lambda([this, Row]() -> FReply { auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; if (PC && WA) { const auto& Rows = GetNativeFleetFilteredRows(3); const int32 Index = AircraftFleetPage * 128 + Row; if (Rows.IsValidIndex(Index)) { const auto& V = Rows[Index]; PC->OpenNativeVehicleDetails(V.id, 3, V.owner); PC->SelectedNativeOrderIndex = 0; NativeAircraftOrderPage = 0; PC->JumpCameraToTile({static_cast<int32>(V.x / Ttd3dBridge::WORLD_UNITS_PER_TILE), static_cast<int32>(V.y / Ttd3dBridge::WORLD_UNITS_PER_TILE), 0}); } } return FReply::Handled(); })
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                [
                    SNew(STtdIconGlyph).Size(16.0f).Icon_Lambda([this, Row]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const auto& Rows = GetNativeFleetFilteredRows(3);
                        const int32 Index = AircraftFleetPage * 128 + Row;
                        if (!WA || !Rows.IsValidIndex(Index)) return ETtdHudIcon::VehPropPlane;
                        return ResolveNativeFleetRowIcon(WA->GetNativeOpenTTDSnapshot(), Rows[Index], 3);
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
                    .ColorAndOpacity_Lambda([this, Row]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const auto& Rows = GetNativeFleetFilteredRows(3);
                        const int32 Index = AircraftFleetPage * 128 + Row;
                        if (!WA || !Rows.IsValidIndex(Index)) return FSlateColor(FLinearColor::White);
                        return FSlateColor(ResolveNativeFleetStatusDotColor(WA->GetNativeOpenTTDSnapshot(), Rows[Index].id, false));
                    })
                    .Text(FText::FromString(TEXT("●")))
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
                    .ColorAndOpacity(FLinearColor(0.94f, 0.97f, 1.0f))
                    .Text_Lambda([this, Row]()
                    {
                        const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!WA) return FText::GetEmpty();
                        const auto& Rows = GetNativeFleetFilteredRows(3);
                        const int32 Index = AircraftFleetPage * 128 + Row;
                        if (!Rows.IsValidIndex(Index)) return FText::GetEmpty();
                        return FText::FromString(FormatNativeFleetRowText(WA->GetNativeOpenTTDSnapshot(), Rows[Index], 3));
                    })
                ]
            ]
        ];
    }
    auto MakeFleetTabBar = [this]()
    {
        auto MakeTabBtn = [this](const TCHAR* Label, int32 TabIndex)
        {
            return SNew(SButton)
                .ButtonColorAndOpacity_Lambda([this, TabIndex]() { return GetToggleColor(NativeFleetDetailTab == TabIndex); })
                .OnClicked_Lambda([this, TabIndex]() -> FReply { NativeFleetDetailTab = TabIndex; return FReply::Handled(); })
                .HAlign(HAlign_Center)
                [ SNew(STextBlock).Justification(ETextJustify::Center).AutoWrapText(true).Text(FText::FromString(Label)) ];
        };
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Orders"), 0) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Cargo &\nService"), 1) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f) [ MakeTabBtn(TEXT("Clone &\nReplace"), 2) ];
    };
    return SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this]() { const auto M = ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y); return FMargin(M.margin, M.left_panel_top, M.margin, 0.0f); }))
        [
            SNew(SBorder)
            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->IsNativeOpenTTDViewActive() && TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode, WA->GetNativeOpenTTDSnapshot().bCompanyValid) && PC->bShowAircraftListWindow ? EVisibility::Visible : EVisibility::Collapsed; })
            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox")).BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f)).Padding(1.0f)
            [
                SNew(SBox)
                .WidthOverride_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).aircraft_panel_max_width; })
                .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).left_panel_max_height; })
                [
                    SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox")).BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f)).Padding(10.0f)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                        [ MakeTtdFramedHeader(ETtdHudIcon::AirFleet, TEXT("AIRCRAFT FLEET"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowAircraftListWindow = false; return FReply::Handled(); })) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                        [ MakeTtdVehicleStatusBadge(OwnerController, [this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenAircraftId : -1; }) ]
                        + SVerticalBox::Slot().AutoHeight()
                        [ SNew(SButton).Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->bHasSelectedNativeDepot ? EVisibility::Visible : EVisibility::Collapsed; }).OnClicked_Lambda([this]() -> FReply { NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("< Back to Depot"))) ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                            [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f)).ColorAndOpacity(FLinearColor(0.76f, 0.84f, 0.94f)).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!WA) return FText::FromString(TEXT("Aircraft")); const int32 Count = GetNativeFleetFilteredRows(3).Num(); return FText::FromString(FString::Printf(TEXT("Aircraft: %d-%d of %d%s%s"), Count == 0 ? 0 : AircraftFleetPage * 128 + 1, FMath::Min((AircraftFleetPage + 1) * 128, Count), Count, PC && PC->bNativeFleetGroupFilter ? (PC->bNativeFleetIncludeSubgroups ? TEXT(" [group+]") : TEXT(" [group]")) : TEXT(""), (WA->GetNativeOpenTTDSnapshot().bVehiclesTruncated || WA->GetNativeOpenTTDSnapshot().bVehicleDetailsTruncated) ? TEXT(" [truncated]") : TEXT(""))); }) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight()[ BuildNativeFleetSortControl(3) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                        [ SNew(SWrapBox).UseAllottedSize(true)
                    + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ToolTipText(FText::FromString(TEXT("Send the selected aircraft to the nearest hangar and stop"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && HasNativeFleetSelection(3); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenAircraftId), false); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Send to hangar"))) ] ]
                    + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ToolTipText(FText::FromString(TEXT("Send the selected aircraft to the nearest hangar for servicing"))).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && HasNativeFleetSelection(3); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0) WA->RequestNativeSendTrainToDepot(static_cast<uint32>(PC->OpenAircraftId), true); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Send for service"))) ] ]
                            + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { return AircraftFleetPage > 0; }).OnClicked_Lambda([this]() -> FReply { AircraftFleetPage = FMath::Max(0, AircraftFleetPage - 1); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Prev"))) ] ]
                            + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { return (AircraftFleetPage + 1) * 128 < GetNativeFleetFilteredRows(3).Num(); }).OnClicked_Lambda([this]() -> FReply { ++AircraftFleetPage; return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                            + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.48f, 0.28f, 1.0f)).ToolTipText(FText::FromString(TEXT("Start all aircraft in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, true, true, 3); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Start All"))) ] ]
                            + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.55f, 0.25f, 0.22f, 1.0f)).ToolTipText(FText::FromString(TEXT("Stop all aircraft in your company"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeMassStartStop({0, 0, 0}, false, true, 3); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Stop All"))) ] ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().MaxHeight(150.0f).Padding(0.0f, 2.0f)[ SNew(SScrollBox) + SScrollBox::Slot()[ FleetRows ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 4.0f)
                        [ MakeFleetTabBar() ]
                    + SVerticalBox::Slot().AutoHeight()
                    [ SNew(STextBlock).AutoWrapText(true)
                        .Visibility_Lambda([this]() { return GetNativeFleetFilteredRows(3).IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                        .Text(FText::FromString(TEXT("No vehicles shown. Clear the group filter, or build or select a depot or hangar to buy one."))) ]
                        + SVerticalBox::Slot().FillHeight(1.0f)
                        [
                            SNew(SScrollBox)
                            + SScrollBox::Slot()
                            [
                                SNew(SVerticalBox)
                            .IsEnabled_Lambda([this]() { return HasNativeFleetSelection(3); })
                                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 6.0f)
                                [
                                    SNew(SBorder)
                                    .Visibility_Lambda([this]() { return HasNativeFleetSelection(3) ? EVisibility::Visible : EVisibility::Collapsed; })
                                    .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                                    .BorderBackgroundColor(FLinearColor(0.03f, 0.05f, 0.08f, 0.94f))
                                    .Padding(FMargin(8.0f, 6.0f))
                                    [
                                        SNew(STextBlock)
                                        .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                                        .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                        .AutoWrapText(true)
                                        .Text_Lambda([this]()
                                        {
                                            const auto* PC = OwnerController.Get();
                                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                            if (!PC || !WA || PC->OpenAircraftId < 0) return FText::GetEmpty();
                                            const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                            const uint32 Id = static_cast<uint32>(PC->OpenAircraftId);
                                            const auto* V = Snap.Vehicles.FindByPredicate([Id](const auto& X) { return X.id == Id && X.vehicle_type == 3; });
                                            const auto* D = Snap.VehicleDetails.FindByPredicate([Id](const auto& X) { return X.id == Id; });
                                            if (!V) return FText::FromString(TEXT("Aircraft details unavailable."));
                                            const FString Name = LookupNativeVehicleDisplayName(Snap, Id, TEXT("Aircraft"));
                                            const FString Model = LookupNativeEngineDisplayName(Snap, V->engine_id);
                                            const uint32 RelPct = D ? ttd3d::presentation::NativeReliabilityToPercent(D->reliability) : 0u;
                                            const uint32 AgeYr = D ? (D->age_days / 365u) : 0u;
                                            const int64 Profit = D ? D->profit_this_year : 0;
                                            return FText::FromString(FString::Printf(
                                                TEXT("%s — %s\nSpeed: %s (max %s) · Rel: %u%% · Age: %uy · Profit: $%lld"),
                                                *Name, *Model, *TtdNativeSpeedText(V->display_speed_text),
                                                D ? *TtdNativeSpeedText(D->display_max_speed_text) : TEXT("--"),
                                                RelPct, AgeYr, Profit));
                                        })
                                    ]
                                ]
                                + SVerticalBox::Slot().AutoHeight()
                                [
                                    SNew(SVerticalBox)
                                    .Visibility_Lambda([this]() { return NativeFleetDetailTab == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                    [ SNew(SWrapBox).UseAllottedSize(true)
                                        + SWrapBox::Slot().Padding(4.0f)[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->OpenAircraftId >= 0 ? FString::Printf(TEXT("Selected #%d"), PC->OpenAircraftId) : TEXT("No aircraft selected")); }) ]
                                        + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.50f, 0.30f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenAircraftId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); }); return D && (D->state_flags & 0x04) == 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0) WA->RequestNativeVehicleStartStop(static_cast<uint32>(PC->OpenAircraftId)); return FReply::Handled(); })[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenAircraftId < 0) return FText::FromString(TEXT("Start")); const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); }); return FText::FromString(D && (D->state_flags & 0x01) ? TEXT("Start") : TEXT("Stop")); }) ] ]
                                        + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.18f, 0.44f, 0.68f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && HasNativeFleetSelection(3); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->SetToolMode(ETtdToolMode::PickOrderStation); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("+ Airport Order"))) ] ]
                                        + SWrapBox::Slot().Padding(2.0f)[ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f)).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA || PC->OpenAircraftId < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); }); return D && (D->state_flags & 0x10); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0) WA->RequestNativeSellAircraft(static_cast<uint32>(PC->OpenAircraftId)); return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Sell in Hangar"))) ] ]
                                    ]
                                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)[ BuildNativeAircraftOrdersWidget() ]
                                ]
                                + SVerticalBox::Slot().AutoHeight()
                                [
                                    SNew(SVerticalBox)
                                    .Visibility_Lambda([this]() { return NativeFleetDetailTab == 1 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    + SVerticalBox::Slot().AutoHeight()[ BuildNativeRefitWidget(3) ]
                                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                    [ SNew(SWrapBox).UseAllottedSize(true)
                                        + SWrapBox::Slot().Padding(2.0f)
                                        [ SNew(SBox).WidthOverride(180.0f) [ SAssignNew(NativeAircraftNameBox, SEditableTextBox).HintText(FText::FromString(TEXT("Aircraft name (empty restores default)"))) ] ]
                                        + SWrapBox::Slot().Padding(2.0f)
                                        [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenAircraftId >= 0 && NativeAircraftNameBox.IsValid(); })
                                            .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0 && NativeAircraftNameBox.IsValid()) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenAircraftId), NativeAircraftNameBox->GetText().ToString()); return FReply::Handled(); })
                                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
                                        + SWrapBox::Slot().Padding(2.0f)
                                        [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->OpenAircraftId >= 0; })
                                            .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0) WA->RequestNativeRenameVehicle(static_cast<uint32>(PC->OpenAircraftId), FString()); return FReply::Handled(); })
                                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
                                    ]
                                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                    [ BuildNativeVehicleServiceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenAircraftId : -1; }) ]
                                ]
                                + SVerticalBox::Slot().AutoHeight()
                                [
                                    SNew(SVerticalBox)
                                    .Visibility_Lambda([this]() { return NativeFleetDetailTab == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                                    [ BuildNativeCloneControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenAircraftId : -1; }) ]
                                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                                    [ BuildNativeReplaceControls([this]() { const auto* PC = OwnerController.Get(); return PC ? PC->OpenAircraftId : -1; }) ]
                                ]
                            ]
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeVehicleServiceControls(TFunction<int32()> SelectedVehicleId)
{
    using namespace TtdNativeVehicleService;
    const auto GetId = MakeShared<TFunction<int32()>>(MoveTemp(SelectedVehicleId));
    const auto GetState = [this, GetId]() -> const TtdNativeVehicleService::FState*
    {
        const int32 Id = (*GetId)();
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        return WA && Id >= 0 ? WA->GetNativeVehicleService(static_cast<uint32>(Id)) : nullptr;
    };
    const auto CanChange = [GetState](EAction Action)
    {
        const auto* State = GetState();
        TtdNativeVehicleService::FChange Proposal;
        return State && !State->Busy() && MakeChange(State->Record, Action, false, Proposal);
    };
    const auto MakeStepButton = [this, GetState, CanChange](EAction Action, const TCHAR* Label)
    {
        return SNew(SButton)
            .IsEnabled_Lambda([CanChange, Action]() { return CanChange(Action); })
            .ToolTipText(NSLOCTEXT("TtdService", "Step", "Hold Ctrl for a smaller step"))
            .OnClicked_Lambda([this, GetState, Action]()
            {
                const auto* State = GetState();
                auto* PC = OwnerController.Get();
                if (auto* WA = PC ? PC->GetWorldActor() : nullptr; WA && State)
                    WA->RequestNativeVehicleServiceChange(State->Selected, Action,
                        FSlateApplication::Get().GetModifierKeys().IsControlDown());
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ];
    };

    TSharedPtr<SComboButton> Combo;
    const auto WeakCombo = MakeShared<TWeakPtr<SComboButton>>();
    const auto Controls = SNew(SVerticalBox)
        .Visibility_Lambda([GetState]() { return GetState() ? EVisibility::Visible : EVisibility::Collapsed; })
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(STextBlock).AutoWrapText(true).Text_Lambda([GetState]()
            {
                const auto* State = GetState();
                if (!State) return FText::GetEmpty();
                if (!State->Record.valid) return State->RefreshAt > 0.0
                    ? NSLOCTEXT("TtdService", "Unavailable", "Service details unavailable")
                    : NSLOCTEXT("TtdService", "Loading", "Reading service details...");
                return State->Record.display_label[0] ? FText::FromString(UTF8_TO_TCHAR(State->Record.display_label))
                    : FText::Format(NSLOCTEXT("TtdService", "Interval", "Service interval {0}"), FText::AsNumber(State->Record.interval));
            })
        ]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ MakeStepButton(EAction::Decrease, TEXT("-")) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ MakeStepButton(EAction::Increase, TEXT("+")) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [
                SAssignNew(Combo, SComboButton)
                .IsEnabled_Lambda([CanChange]() { return CanChange(EAction::Default); })
                .ButtonContent()
                [
                    SNew(STextBlock).Text_Lambda([GetState]()
                    {
                        const auto* State = GetState();
                        return State && State->Record.valid
                            ? FText::FromString(UTF8_TO_TCHAR(State->Record.mode_labels[ModeIndex(State->Record)]))
                            : FText::GetEmpty();
                    })
                ]
                .OnGetMenuContent_Lambda([this, GetState, WeakCombo]() -> TSharedRef<SWidget>
                {
                    const auto* State = GetState();
                    TSharedRef<SVerticalBox> Choices = SNew(SVerticalBox);
                    if (!State || !State->Record.valid) return Choices;
                    const TtdNativeVehicleService::FSelection Selection = State->Selected;
                    for (uint8 Index = 0; Index < 3; ++Index)
                    {
                        const auto Action = static_cast<EAction>(Index);
                        Choices->AddSlot().AutoHeight()
                        [
                            SNew(SButton).HAlign(HAlign_Left)
                            .OnClicked_Lambda([this, Selection, Action, WeakCombo]()
                            {
                                if (auto* PC = OwnerController.Get())
                                    if (auto* WA = PC->GetWorldActor())
                                        WA->RequestNativeVehicleServiceChange(Selection, Action, false);
                                if (const auto Dropdown = WeakCombo->Pin()) Dropdown->SetIsOpen(false);
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(UTF8_TO_TCHAR(State->Record.mode_labels[Index]))) ]
                        ];
                    }
                    return Choices;
                })
            ]
        ];
    *WeakCombo = Combo;
    return Controls;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeCloneControls(TFunction<int32()> SelectedVehicleId)
{
    TSharedRef<TFunction<int32()>> GetSelectedVehicleId = MakeShared<TFunction<int32()>>(MoveTemp(SelectedVehicleId));
    auto IsCloneAvailable = [this, GetSelectedVehicleId]()
    {
        const int32 VehicleId = (*GetSelectedVehicleId)();
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (VehicleId < 0 || !WA || !WA->IsNativeOpenTTDViewActive()) return false;
        const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([VehicleId](const auto& Entry)
        {
            return Entry.id == static_cast<uint32>(VehicleId);
        });
        return Detail && (Detail->state_flags & 0x10) != 0;
    };
    auto MakeCloneButton = [this, GetSelectedVehicleId, IsCloneAvailable](bool bShareOrders, const TCHAR* Label)
    {
        return SNew(SButton)
            .ToolTipText(FText::FromString(bShareOrders
                ? TEXT("Clone this vehicle in its depot and share its order list (vehicle must be stopped in depot)")
                : TEXT("Clone this vehicle in its depot with an independent copy of its orders (vehicle must be stopped in depot)")))
            .IsEnabled_Lambda(IsCloneAvailable)
            .OnClicked_Lambda([this, GetSelectedVehicleId, bShareOrders]() -> FReply
            {
                const int32 VehicleId = (*GetSelectedVehicleId)();
                if (auto* PC = OwnerController.Get())
                {
                    if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0)
                    {
                        WA->RequestNativeCloneVehicle(static_cast<uint32>(VehicleId), bShareOrders);
                    }
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ];
    };

    return SNew(SWrapBox)
        .UseAllottedSize(true)
        + SWrapBox::Slot().Padding(2.0f)[ MakeCloneButton(false, TEXT("Clone (copy orders)")) ]
        + SWrapBox::Slot().Padding(2.0f)[ MakeCloneButton(true, TEXT("Clone (share orders)")) ]
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .ToolTipText(FText::FromString(TEXT("Mark this vehicle as the source for Share/Copy Orders")))
            .IsEnabled_Lambda([GetSelectedVehicleId]() { return (*GetSelectedVehicleId)() >= 0; })
            .OnClicked_Lambda([this, GetSelectedVehicleId]() -> FReply
            {
                const int32 VehicleId = (*GetSelectedVehicleId)();
                if (VehicleId >= 0) NativeOrderSourceVehicleId = VehicleId;
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this, GetSelectedVehicleId]()
                {
                    const int32 VehicleId = (*GetSelectedVehicleId)();
                    if (NativeOrderSourceVehicleId >= 0 && NativeOrderSourceVehicleId == VehicleId)
                        return FText::FromString(FString::Printf(TEXT("Order Source: #%d"), NativeOrderSourceVehicleId));
                    return FText::FromString(NativeOrderSourceVehicleId >= 0
                        ? FString::Printf(TEXT("Set Source (cur #%d)"), NativeOrderSourceVehicleId)
                        : TEXT("Set Order Source"));
                }) ]
        ]
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .ToolTipText(FText::FromString(TEXT("Share orders from the marked source vehicle to this vehicle")))
            .IsEnabled_Lambda([this, GetSelectedVehicleId]() { return ttd3d::presentation::CanCloneOrShareOrders((*GetSelectedVehicleId)(), NativeOrderSourceVehicleId, 0); })
            .OnClicked_Lambda([this, GetSelectedVehicleId]() -> FReply
            {
                const int32 DestId = (*GetSelectedVehicleId)();
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor(); WA && ttd3d::presentation::CanCloneOrShareOrders(DestId, NativeOrderSourceVehicleId, 0))
                        WA->RequestNativeCloneOrder(static_cast<uint32>(DestId), static_cast<uint32>(NativeOrderSourceVehicleId), 0);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Share Orders"))) ]
        ]
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .ToolTipText(FText::FromString(TEXT("Copy orders from the marked source vehicle to this vehicle")))
            .IsEnabled_Lambda([this, GetSelectedVehicleId]() { return ttd3d::presentation::CanCloneOrShareOrders((*GetSelectedVehicleId)(), NativeOrderSourceVehicleId, 1); })
            .OnClicked_Lambda([this, GetSelectedVehicleId]() -> FReply
            {
                const int32 DestId = (*GetSelectedVehicleId)();
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor(); WA && ttd3d::presentation::CanCloneOrShareOrders(DestId, NativeOrderSourceVehicleId, 1))
                        WA->RequestNativeCloneOrder(static_cast<uint32>(DestId), static_cast<uint32>(NativeOrderSourceVehicleId), 1);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Copy Orders"))) ]
        ]
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .ToolTipText(FText::FromString(TEXT("Unshare this vehicle's shared order list")))
            .IsEnabled_Lambda([this, GetSelectedVehicleId]() { return ttd3d::presentation::CanCloneOrShareOrders((*GetSelectedVehicleId)(), NativeOrderSourceVehicleId, 2); })
            .OnClicked_Lambda([this, GetSelectedVehicleId]() -> FReply
            {
                const int32 DestId = (*GetSelectedVehicleId)();
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor(); WA && DestId >= 0)
                        WA->RequestNativeCloneOrder(static_cast<uint32>(DestId), static_cast<uint32>(DestId), 2);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Unshare Orders"))) ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeReplaceControls(TFunction<int32()> SelectedVehicleId)
{
    TSharedRef<TFunction<int32()>> GetSelectedVehicleId = MakeShared<TFunction<int32()>>(MoveTemp(SelectedVehicleId));
    auto IsReplaceAvailable = [this, GetSelectedVehicleId]()
    {
        const int32 VehicleId = (*GetSelectedVehicleId)();
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (VehicleId < 0 || !WA || !WA->IsNativeOpenTTDViewActive()) return false;
        const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([VehicleId](const auto& Entry)
        {
            return Entry.id == static_cast<uint32>(VehicleId);
        });
        return Detail && (Detail->state_flags & 0x10) != 0;
    };
    auto MakeButton = [this, GetSelectedVehicleId, IsReplaceAvailable](bool bDepotMass, bool bQuoteOnly, const TCHAR* Label)
    {
        return SNew(SButton)
            .IsEnabled_Lambda(IsReplaceAvailable)
            .OnClicked_Lambda([this, GetSelectedVehicleId, bDepotMass, bQuoteOnly]() -> FReply
            {
                const int32 VehicleId = (*GetSelectedVehicleId)();
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0)
                    {
                        if (bDepotMass) WA->RequestNativeReplaceDepotVehicles(static_cast<uint32>(VehicleId), bQuoteOnly);
                        else WA->RequestNativeReplaceVehicle(static_cast<uint32>(VehicleId), bQuoteOnly);
                    }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ];
    };
    auto QuoteLabel = [this, GetSelectedVehicleId](bool bDepotMass)
    {
        const int32 VehicleId = (*GetSelectedVehicleId)();
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        int64 Cost = 0;
        if (VehicleId >= 0 && WA && WA->GetNativeReplaceQuote(static_cast<uint32>(VehicleId), bDepotMass, Cost))
            return FText::FromString(FString::Printf(TEXT("Quoted: %lld"), Cost));
        return FText::FromString(TEXT("No current quote"));
    };
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)[ MakeButton(false, true, TEXT("Quote replacement")) ]
            + SWrapBox::Slot().Padding(2.0f)[ MakeButton(false, false, TEXT("Replace now")) ]
            + SWrapBox::Slot().VAlign(VAlign_Center).Padding(4.0f)[ SNew(STextBlock).AutoWrapText(true).Text_Lambda([QuoteLabel]() { return QuoteLabel(false); }) ]
        ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)[ MakeButton(true, true, TEXT("Quote all in depot")) ]
            + SWrapBox::Slot().Padding(2.0f)[ MakeButton(true, false, TEXT("Replace all in depot")) ]
            + SWrapBox::Slot().VAlign(VAlign_Center).Padding(4.0f)[ SNew(STextBlock).AutoWrapText(true).Text_Lambda([QuoteLabel]() { return QuoteLabel(true); }) ]
        ];
}

void STtdHudWidget::OpenNativeConstructionCategory(int32 CategoryIndex, bool bPreferTram)
{
    ATtdPlayerController* PC = OwnerController.Get();
    if (!PC) return;
    NativeConstructionCategory = FMath::Clamp(CategoryIndex, 0, 5);
    PC->bShowNativeConstructionWindow = true;
    PC->bShowAircraftListWindow = false;

    if (CategoryIndex == 1 || CategoryIndex == 2)
    {
        if (ATtdGameWorldActor* WA = PC->GetWorldActor())
        {
            const auto& RoadTypes = WA->GetNativeOpenTTDSnapshot().RoadTypes;
            const bool bWantTram = (CategoryIndex == 2) || bPreferTram;
            const auto* Match = RoadTypes.FindByPredicate([bWantTram](const auto& Entry)
            {
                const bool bAvail = (Entry.flags & 0x02) != 0;
                const bool bIsTram = (Entry.flags & 0x04) != 0;
                return bAvail && bIsTram == bWantTram;
            });
            if (Match)
            {
                PC->SelectedNativeRoadType = Match->type;
            }
            else if (bWantTram)
            {
                WA->SetToast(TEXT("Trams are not yet available in this game year or NewGRF set."));
            }
        }
    }
}

void STtdHudWidget::OpenNativeFleetPanel(uint8 VehicleType)
{
    ShowNativeFleetPanel(VehicleType, true);
}

void STtdHudWidget::ShowNativeFleetPanel(uint8 VehicleType, bool bToggleIfOpen)
{
    ATtdPlayerController* PC = OwnerController.Get();
    if (!PC) return;
    const bool bWasOpen =
        (VehicleType == 0 && PC->bShowTrainListWindow) ||
        (VehicleType == 1 && PC->bShowRoadVehListWindow) ||
        (VehicleType == 2 && bShowNativeShipListWindow) ||
        (VehicleType == 3 && PC->bShowAircraftListWindow);
    const auto Focus = static_cast<ttd3d::presentation::NativeDepotDockFocus>(NativeDepotDockFocusState);
    const bool bVisibleInDock = VehicleType > 2 ||
        ttd3d::presentation::ShouldShowRightDockFleet(GetActiveNativeDepotVehicleType() >= 0, true, Focus);
    const bool bShouldOpen = (bToggleIfOpen && bWasOpen && bVisibleInDock) ? false : true;
    PC->bShowTrainListWindow = (VehicleType == 0) ? bShouldOpen : false;
    PC->bShowRoadVehListWindow = (VehicleType == 1) ? bShouldOpen : false;
    bShowNativeShipListWindow = (VehicleType == 2) ? bShouldOpen : false;
    PC->bShowAircraftListWindow = (VehicleType == 3) ? bShouldOpen : false;
    if (bShouldOpen && VehicleType <= 2)
    {
        NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Fleet);
    }
    if (PC->bShowAircraftListWindow)
    {
        PC->bShowNativeConstructionWindow = false;
    }
}

bool STtdHudWidget::HasOpenRightDockFleetPanel() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return PC && (PC->bShowTrainListWindow || PC->bShowRoadVehListWindow || bShowNativeShipListWindow);
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeOrderModifierControls(uint8 VehicleType)
{
    auto GetSelectedVehicleId = [this, VehicleType]() -> int32
    {
        const ATtdPlayerController* PC = OwnerController.Get();
        if (!PC) return -1;
        if (VehicleType == 0) return PC->OpenTrainId;
        if (VehicleType == 1) return PC->OpenRoadVehId;
        if (VehicleType == 2) return PC->OpenShipId;
        return PC->OpenAircraftId;
    };
    auto FindSelectedOrder = [this, GetSelectedVehicleId]() -> const Ttd3dBridge::VehicleOrderRecord*
    {
        const ATtdPlayerController* PC = OwnerController.Get();
        const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
        const int32 VehId = GetSelectedVehicleId();
        if (!PC || !WA || VehId < 0) return nullptr;
        return WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC, VehId](const auto& X)
        {
            return X.vehicle_id == static_cast<uint32>(VehId) && X.order_index == PC->SelectedNativeOrderIndex;
        });
    };
    return SNew(SWrapBox)
        .UseAllottedSize(true)
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .ToolTipText(FText::FromString(TEXT("Cycle load rule on the selected station order (Default / Full Load Any / Full Load All / No Loading)")))
            .IsEnabled_Lambda([FindSelectedOrder]() { const auto* O = FindSelectedOrder(); return O && O->order_type == 1; })
            .OnClicked_Lambda([this, GetSelectedVehicleId, FindSelectedOrder]() -> FReply
            {
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor())
                        if (const auto* O = FindSelectedOrder())
                        {
                            // OpenTTD OrderLoadType: LoadIfPossible=0, FullLoad=2, FullLoadAny=3, NoLoad=4.
                            static constexpr uint16 LoadTypes[4] = {0, 2, 3, 4};
                            int32 Idx = 0;
                            for (int32 i = 0; i < 4; ++i) if (LoadTypes[i] == O->load_type) Idx = i;
                            WA->RequestNativeModifyVehicleOrder(static_cast<uint32>(GetSelectedVehicleId()), PC->SelectedNativeOrderIndex, 3, LoadTypes[(Idx + 1) % 4]);
                        }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([FindSelectedOrder]()
            {
                const auto* O = FindSelectedOrder();
                if (!O || O->order_type != 1) return FText::FromString(TEXT("Load: --"));
                const TCHAR* Name = O->load_type == 2 ? TEXT("Full All") : O->load_type == 3 ? TEXT("Full Any") : O->load_type == 4 ? TEXT("No Load") : TEXT("Default");
                return FText::FromString(FString::Printf(TEXT("Load: %s"), Name));
            }) ]
        ]
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .ToolTipText(FText::FromString(TEXT("Cycle unload rule on the selected station order (Default / Unload / Transfer / No Unload)")))
            .IsEnabled_Lambda([FindSelectedOrder]() { const auto* O = FindSelectedOrder(); return O && O->order_type == 1; })
            .OnClicked_Lambda([this, GetSelectedVehicleId, FindSelectedOrder]() -> FReply
            {
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor())
                        if (const auto* O = FindSelectedOrder())
                        {
                            // OpenTTD OrderUnloadType: UnloadIfPossible=0, Unload=1, Transfer=2, NoUnload=4.
                            static constexpr uint16 UnloadTypes[4] = {0, 1, 2, 4};
                            int32 Idx = 0;
                            for (int32 i = 0; i < 4; ++i) if (UnloadTypes[i] == O->unload_type) Idx = i;
                            WA->RequestNativeModifyVehicleOrder(static_cast<uint32>(GetSelectedVehicleId()), PC->SelectedNativeOrderIndex, 2, UnloadTypes[(Idx + 1) % 4]);
                        }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([FindSelectedOrder]()
            {
                const auto* O = FindSelectedOrder();
                if (!O || O->order_type != 1) return FText::FromString(TEXT("Unload: --"));
                const TCHAR* Name = O->unload_type == 1 ? TEXT("Unload") : O->unload_type == 2 ? TEXT("Transfer") : O->unload_type == 4 ? TEXT("No Unload") : TEXT("Default");
                return FText::FromString(FString::Printf(TEXT("Unload: %s"), Name));
            }) ]
        ]
        + SWrapBox::Slot().Padding(2.0f)
        [
            SNew(SButton)
            .Visibility(VehicleType == 0 || VehicleType == 1 ? EVisibility::Visible : EVisibility::Collapsed)
            .ToolTipText(FText::FromString(TEXT("Toggle Non-Stop on the selected station order (trains and road vehicles)")))
            .IsEnabled_Lambda([FindSelectedOrder]() { const auto* O = FindSelectedOrder(); return O && O->order_type == 1; })
            .OnClicked_Lambda([this, GetSelectedVehicleId, FindSelectedOrder]() -> FReply
            {
                if (auto* PC = OwnerController.Get())
                    if (auto* WA = PC->GetWorldActor())
                        if (const auto* O = FindSelectedOrder())
                        {
                            const uint16 NextFlags = (O->non_stop_flags & 0x01u) ? 0u : 1u;
                            WA->RequestNativeModifyVehicleOrder(static_cast<uint32>(GetSelectedVehicleId()), PC->SelectedNativeOrderIndex, 0, NextFlags);
                        }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([FindSelectedOrder]()
            {
                const auto* O = FindSelectedOrder();
                if (!O || O->order_type != 1) return FText::FromString(TEXT("Non-Stop: --"));
                return FText::FromString((O->non_stop_flags & 0x01u) ? TEXT("Non-Stop: On") : TEXT("Non-Stop: Off"));
            }) ]
        ];
}

bool STtdHudWidget::IsSelectedNativeDepotTram() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || !PC->bHasSelectedNativeDepot || PC->SelectedNativeDepotVehicleType != 1) return false;
    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
    const auto* Tile = Snap.Tiles.FindByPredicate([PC](const Ttd3dBridge::TileRecord& Record)
    {
        return Record.x == PC->SelectedNativeDepotTile.x && Record.y == PC->SelectedNativeDepotTile.y;
    });
    if (!Tile) return false;
    return ttd3d::presentation::IsRoadTypeTram(Snap.RoadTypes.GetData(), static_cast<size_t>(Snap.RoadTypes.Num()), Tile->road_type);
}

int32 STtdHudWidget::GetActiveNativeDepotVehicleType() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || !WA->IsNativeOpenTTDViewActive()) return -1;
    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
    if (!TtdNativeHudVisibility::HasCompanyPresentation(Snap.NativeGameMode, Snap.bCompanyValid)) return -1;
    if (PC->bHasSelectedNativeDepot && PC->SelectedNativeDepotVehicleType <= 3)
        return static_cast<int32>(PC->SelectedNativeDepotVehicleType);
    switch (PC->GetToolMode())
    {
        case ETtdToolMode::BuyTrain: return 0;
        case ETtdToolMode::BuyRoadVehicle: return 1;
        case ETtdToolMode::BuyShip: return 2;
        case ETtdToolMode::BuyAircraft: return 3;
        default: return -1;
    }
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeQuickAccessBar()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");

    auto MakeDivider = [WhiteBrush]()
    {
        return SNew(SBox)
            .WidthOverride(2.0f)
            .HeightOverride(22.0f)
            .Padding(FMargin(0.0f, 3.0f))
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush)
                .BorderBackgroundColor(FLinearColor(0.32f, 0.42f, 0.52f, 0.65f))
            ];
    };

    static const FButtonStyle IconButtonStyle = []()
    {
        FButtonStyle Style = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
        Style.SetNormalPadding(FMargin(0.0f));
        Style.SetPressedPadding(FMargin(0.0f, 1.0f, 0.0f, 0.0f));
        return Style;
    }();

    auto MakeIconBtn = [](ETtdHudIcon Icon, const TCHAR* Tip, TAttribute<FSlateColor> BgColor, FOnClicked OnClicked, TAttribute<EVisibility> Vis = EVisibility::Visible)
    {
        return SNew(SBox)
            .WidthOverride(38.0f)
            .HeightOverride(38.0f)
            .Visibility(Vis)
            [
                SNew(SButton)
                .ButtonStyle(&IconButtonStyle)
                .ContentPadding(FMargin(2.0f))
                .HAlign(HAlign_Center)
                .VAlign(VAlign_Center)
                .ToolTipText(FText::FromString(Tip))
                .ButtonColorAndOpacity(BgColor)
                .OnClicked(OnClicked)
                [ SNew(STtdIconGlyph).Icon(Icon).Size(32.0f) ]
            ];
    };

    auto MakeCategoryBtn = [this, MakeIconBtn](ETtdHudIcon Icon, const TCHAR* Tip, int32 CategoryIndex, bool bPreferTram = false)
    {
        return MakeIconBtn(
            Icon,
            Tip,
            TAttribute<FSlateColor>::Create([this, CategoryIndex]()
            {
                const auto* PC = OwnerController.Get();
                return GetToggleColor(PC && PC->bShowNativeConstructionWindow && NativeConstructionCategory == CategoryIndex);
            }),
            FOnClicked::CreateLambda([this, CategoryIndex, bPreferTram]() -> FReply
            {
                ATtdPlayerController* PC = OwnerController.Get();
                if (PC && PC->bShowNativeConstructionWindow && NativeConstructionCategory == CategoryIndex)
                {
                    PC->bShowNativeConstructionWindow = false;
                }
                else
                {
                    OpenNativeConstructionCategory(CategoryIndex, bPreferTram);
                }
                return FReply::Handled();
            }));
    };

    auto MakeFleetBtn = [this, MakeIconBtn](ETtdHudIcon Icon, const TCHAR* Tip, uint8 VehicleType)
    {
        return MakeIconBtn(
            Icon,
            Tip,
            TAttribute<FSlateColor>::Create([this, VehicleType]()
            {
                const auto* PC = OwnerController.Get();
                const bool bActive = PC && (
                    (VehicleType == 0 && PC->bShowTrainListWindow) ||
                    (VehicleType == 1 && PC->bShowRoadVehListWindow) ||
                    (VehicleType == 2 && bShowNativeShipListWindow) ||
                    (VehicleType == 3 && PC->bShowAircraftListWindow));
                return GetToggleColor(bActive);
            }),
            FOnClicked::CreateLambda([this, VehicleType]() -> FReply
            {
                OpenNativeFleetPanel(VehicleType);
                return FReply::Handled();
            }),
            TAttribute<EVisibility>::Create(TAttribute<EVisibility>::FGetter::CreateSP(this, &STtdHudWidget::GetNativeCompanyHudVisibility)));
    };

    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeHudVisibility)
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.035f, 0.055f, 0.075f, 0.95f))
        .Padding(FMargin(6.0f, 4.0f))
        [
            SNew(SHorizontalBox)
            // --- Time controls ---
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                SNew(SBox).WidthOverride(38.0f).HeightOverride(38.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(&IconButtonStyle)
                    .ContentPadding(FMargin(2.0f))
                    .HAlign(HAlign_Center).VAlign(VAlign_Center)
                    .ToolTipText(FText::FromString(TEXT("Pause / Play simulation (F1)")))
                    .ButtonColorAndOpacity_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const bool bPaused = WA && WA->GetNativeOpenTTDSnapshot().bPaused;
                        return bPaused ? FLinearColor(0.75f, 0.50f, 0.14f, 1.0f) : FLinearColor(0.18f, 0.24f, 0.32f, 1.0f);
                    })
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                            if (auto* WA = PC->GetWorldActor())
                                WA->RequestNativePause(!WA->GetNativeOpenTTDSnapshot().bPaused);
                        return FReply::Handled();
                    })
                    [
                        SNew(STtdIconGlyph).Size(32.0f).Icon_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            return (WA && WA->GetNativeOpenTTDSnapshot().bPaused) ? ETtdHudIcon::Play : ETtdHudIcon::Pause;
                        })
                    ]
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::FastForward,
                    TEXT("Toggle Fast Forward simulation speed"),
                    TAttribute<FSlateColor>::Create([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const bool bFF = WA && WA->GetNativeOpenTTDSnapshot().bFastForward;
                        return bFF ? FLinearColor(0.16f, 0.54f, 0.34f, 1.0f) : FLinearColor(0.18f, 0.24f, 0.32f, 1.0f);
                    }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                            if (auto* WA = PC->GetWorldActor())
                                WA->RequestNativeFastForward(!WA->GetNativeOpenTTDSnapshot().bFastForward);
                        return FReply::Handled();
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f) [ MakeDivider() ]
            // --- Construction categories ---
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeCategoryBtn(ETtdHudIcon::Rail, TEXT("Rail Construction (tracks, signals, stations, depots, trains)"), 0) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeCategoryBtn(ETtdHudIcon::Road, TEXT("Road Construction (roads, bay & drive-through stops, depots, vehicles)"), 1, false) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeCategoryBtn(ETtdHudIcon::Tram, TEXT("Tram Construction (tramways, stops, depots, trams)"), 2, true) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeCategoryBtn(ETtdHudIcon::Ship, TEXT("Waterways & Ship Construction (docks, ship depots, canals, locks, ships)"), 3) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeCategoryBtn(ETtdHudIcon::Air, TEXT("Airports & Aircraft (airports, hangars, aircraft)"), 4) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeCategoryBtn(ETtdHudIcon::Terrain, TEXT("Landscaping & Terrain (raise, lower, level, trees, signs)"), 5) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Demolish,
                    TEXT("Demolish tiles or structures (drag area; Shift quotes cost)"),
                    TAttribute<FSlateColor>::Create([this]() { return GetToolButtonColor(static_cast<uint8>(ETtdToolMode::Dynamite)); }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->SetToolMode(ETtdToolMode::Dynamite);
                        return FReply::Handled();
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Cancel,
                    TEXT("Cancel active tool and return to Inspect mode (Esc / Right-Click)"),
                    FLinearColor(0.65f, 0.20f, 0.20f, 1.0f),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get())
                        {
                            PC->ClearSelectedNativeDepot();
                            PC->SetToolMode(ETtdToolMode::Inspect);
                        }
                        return FReply::Handled();
                    }),
                    TAttribute<EVisibility>::Create([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        return PC && (PC->GetToolMode() != ETtdToolMode::Inspect || PC->bHasSelectedNativeDepot)
                            ? EVisibility::Visible : EVisibility::Collapsed;
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f) [ MakeDivider() ]
            // --- Fleets ---
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeFleetBtn(ETtdHudIcon::TrainFleet, TEXT("Train Fleet (orders, refit, timetables, start/stop)"), 0) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeFleetBtn(ETtdHudIcon::RoadFleet, TEXT("Road & Tram Fleet (orders, refit, timetables, start/stop)"), 1) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeFleetBtn(ETtdHudIcon::ShipFleet, TEXT("Ship Fleet (orders, refit, timetables, start/stop)"), 2) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [ MakeFleetBtn(ETtdHudIcon::AirFleet, TEXT("Aircraft Fleet (orders, refit, timetables, start/stop)"), 3) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Groups,
                    TEXT("Vehicle Groups & Autoreplace"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowNativeGroupWindow); }),
                    FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeGroupWindow = !PC->bShowNativeGroupWindow; return FReply::Handled(); }),
                    TAttribute<EVisibility>::Create(TAttribute<EVisibility>::FGetter::CreateSP(this, &STtdHudWidget::GetNativeCompanyHudVisibility)))
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f) [ MakeDivider() ]
            // --- Management ---
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Finances,
                    TEXT("Company Finances, Loans & Headquarters (F8)"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowFinancesWindow); }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                        {
                            const bool bNext = !PC->bShowFinancesWindow;
                            PC->SetFinancesWindowVisible(bNext);
                            if (bNext)
                            {
                                PC->bShowTrainListWindow = false;
                                PC->bShowRoadVehListWindow = false;
                                bShowNativeShipListWindow = false;
                                PC->bShowAircraftListWindow = false;
                                PC->bShowNativeGroupWindow = false;
                                PC->bShowNativeNewsWindow = false;
                                PC->bShowNativeEntityDirectory = false;
                                PC->bShowNativeTransparencyToolbar = false;
                            }
                        }
                        return FReply::Handled();
                    }),
                    TAttribute<EVisibility>::Create(TAttribute<EVisibility>::FGetter::CreateSP(this, &STtdHudWidget::GetNativeCompanyHudVisibility)))
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Map,
                    TEXT("Small Overview Map (M / F4)"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowNativeMapWindow); }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                        {
                            const bool bNext = !PC->bShowNativeMapWindow;
                            PC->SetNativeMapWindowVisible(bNext);
                            if (bNext)
                            {
                                PC->bShowTrainListWindow = false;
                                PC->bShowRoadVehListWindow = false;
                                bShowNativeShipListWindow = false;
                                PC->bShowAircraftListWindow = false;
                                PC->bShowNativeGroupWindow = false;
                                PC->bShowNativeNewsWindow = false;
                                PC->bShowNativeEntityDirectory = false;
                                PC->bShowNativeTransparencyToolbar = false;
                                if (auto* WA = PC->GetWorldActor(); WA && WA->GetNativeOpenTTDSnapshot().MapOverview.IsEmpty())
                                    WA->RequestNativeMapOverview();
                            }
                        }
                        return FReply::Handled();
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Directory,
                    TEXT("Towns, Industries & Stations Directory"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowNativeEntityDirectory); }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                        {
                            const bool bNext = !PC->bShowNativeEntityDirectory;
                            PC->bShowNativeEntityDirectory = bNext;
                            if (bNext)
                            {
                                PC->SetFinancesWindowVisible(false);
                                PC->SetNativeMapWindowVisible(false);
                                PC->bShowNativeNewsWindow = false;
                                PC->bShowNativeTransparencyToolbar = false;
                                if (auto* WA = PC->GetWorldActor(); WA && !WA->IsNativeEntityDirectoryComplete()) WA->RequestNativeEntityDirectory();
                            }
                        }
                        return FReply::Handled();
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::News,
                    TEXT("Company News & Alerts (N)"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowNativeNewsWindow); }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                        {
                            const bool bNext = !PC->bShowNativeNewsWindow;
                            PC->bShowNativeNewsWindow = bNext;
                            if (bNext)
                            {
                                PC->SetFinancesWindowVisible(false);
                                PC->SetNativeMapWindowVisible(false);
                                PC->bShowNativeEntityDirectory = false;
                                PC->bShowNativeTransparencyToolbar = false;
                            }
                        }
                        return FReply::Handled();
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Transparency,
                    TEXT("Transparency Toolbar (Ctrl+X)"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowNativeTransparencyToolbar); }),
                    FOnClicked::CreateLambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                        {
                            const bool bNext = !PC->bShowNativeTransparencyToolbar;
                            PC->bShowNativeTransparencyToolbar = bNext;
                            if (bNext)
                            {
                                PC->SetFinancesWindowVisible(false);
                                PC->SetNativeMapWindowVisible(false);
                                PC->bShowNativeEntityDirectory = false;
                                PC->bShowNativeNewsWindow = false;
                            }
                        }
                        return FReply::Handled();
                    }))
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.5f)
            [
                MakeIconBtn(
                    ETtdHudIcon::Menu,
                    TEXT("Game Menu — Save, Load, Options, Quit (Esc)"),
                    TAttribute<FSlateColor>::Create([this]() { const auto* PC = OwnerController.Get(); return GetToggleColor(PC && PC->bShowGameMenu); }),
                    FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowGameMenu = !PC->bShowGameMenu; return FReply::Handled(); }))
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeErrorBanner()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBox)
        .MaxDesiredWidth_Lambda([this]() { return FMath::Clamp(CachedViewportSize.X - 48.0f, 320.0f, 680.0f); })
        [
            SNew(SBorder)
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return PC && WA && PC->IsNativeOpenTTDViewportMode() && WA->HasActiveNativeErrorPresentation()
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.58f, 0.08f, 0.08f, 0.96f))
            .Padding(FMargin(12.0f, 8.0f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))
                    .ColorAndOpacity(FLinearColor(1.0f, 0.96f, 0.96f))
                    .Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!WA || !WA->HasActiveNativeErrorPresentation()) return FText::GetEmpty();
                        const FString Msg = WA->GetNativeErrorMessage();
                        return FText::FromString(FString::Printf(TEXT("Action failed: %s"), Msg.IsEmpty() ? *WA->GetLastToastMessage() : *Msg));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Dismiss error message (Space)")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                            if (auto* WA = PC->GetWorldActor())
                                WA->DismissNativeErrorPresentation();
                        LastObservedNativeErrorText.Empty();
                        NativeErrorBannerDismissAt = 0.0;
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("×"))) ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeHelpOverlay()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            return PC && PC->IsNativeOpenTTDViewportMode() && bShowNativeHelpWindow
                ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
        .Padding(1.0f)
        [
            SNew(SBorder)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.97f))
            .Padding(FMargin(12.0f, 10.0f))
            [
                SNew(SBox).WidthOverride(460.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [ MakeTtdFramedHeader(ETtdHudIcon::Menu, TEXT("HELP & CONTROLS"), FOnClicked::CreateLambda([this]() -> FReply { bShowNativeHelpWindow = false; return FReply::Handled(); })) ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SBorder)
                        .BorderImage(WhiteBrush)
                        .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                        .Padding(FMargin(10.0f, 8.0f))
                        [
                            SNew(STextBlock)
                            .Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
                            .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                            .Text(FText::FromString(TEXT(
                                "WASD / Arrows  : Pan camera\n"
                                "Right-Drag     : Pan / Orbit camera\n"
                                "Mouse Wheel    : Zoom in / out\n"
                                "Shift + Click  : Estimate construction cost\n"
                                "Shift + X      : Rotate track / road / depot / station\n"
                                "R              : Toggle Remove mode\n"
                                "F1             : Pause / Resume simulation\n"
                                "F5 / F9        : Quick Save / Quick Load\n"
                                "F8             : Company Finances, League & HQ\n"
                                "M / F4         : Toggle World Map\n"
                                "Space          : Dismiss News / Error banner\n"
                                "Esc            : Cancel tool / Game Menu")))
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeDepotInspectionPanel()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");

    auto CollectCompatibleEngines = [this](int32 VehicleType, TArray<const Ttd3dBridge::EngineRecord*>& OutEngines)
    {
        OutEngines.Reset();
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!PC || !WA || VehicleType < 0 || VehicleType > 3) return;
        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
        const TArray<Ttd3dBridge::EngineRecord>& Source =
            VehicleType == 0 ? Snap.TrainEngines :
            VehicleType == 1 ? Snap.RoadEngines :
            VehicleType == 2 ? Snap.ShipEngines : Snap.AircraftEngines;
        const bool bDepotSelected = PC->bHasSelectedNativeDepot && PC->SelectedNativeDepotVehicleType == static_cast<uint8>(VehicleType);
        const bool bDepotTram = bDepotSelected && IsSelectedNativeDepotTram();
        for (const auto& Engine : Source)
        {
            if (ttd3d::presentation::IsEngineCompatibleWithDepot(
                Engine,
                static_cast<uint8>(VehicleType),
                bDepotSelected,
                bDepotTram,
                Snap.RoadTypes.GetData(),
                static_cast<size_t>(Snap.RoadTypes.Num()),
                NativeTrainEngineSubFilter))
            {
                OutEngines.Add(&Engine);
            }
        }
    };

    auto CollectDepotVehicles = [this](int32 VehicleType, TArray<const Ttd3dBridge::VehicleRecord*>& OutVehicles)
    {
        OutVehicles.Reset();
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!PC || !WA || !PC->bHasSelectedNativeDepot || VehicleType < 0 || VehicleType > 3) return;
        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
        for (const auto& Veh : Snap.Vehicles)
        {
            const auto* Detail = Snap.VehicleDetails.FindByPredicate([&Veh](const auto& D) { return D.id == Veh.id; });
            if (ttd3d::presentation::IsVehicleInSelectedDepot(
                Veh,
                Detail,
                static_cast<uint8>(VehicleType),
                PC->SelectedNativeDepotTile.x,
                PC->SelectedNativeDepotTile.y,
                Snap.LocalCompany,
                Snap.bCompanyValid))
            {
                OutVehicles.Add(&Veh);
            }
        }
    };

    TSharedRef<SVerticalBox> DepotVehicleRows = SNew(SVerticalBox);
    constexpr int32 DepotVehiclesPerPage = 16;
    auto ClampedDepotVehiclePage = [this, DepotVehiclesPerPage](int32 TotalCount) -> int32
    {
        const int32 MaxPage = FMath::Max(0, (TotalCount - 1) / DepotVehiclesPerPage);
        return FMath::Clamp(NativeDepotVehiclePage, 0, MaxPage);
    };
    for (int32 Row = 0; Row < DepotVehiclesPerPage; ++Row)
    {
        DepotVehicleRows->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
        [
            SNew(SVerticalBox)
            .Visibility_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]()
            {
                const int32 VType = GetActiveNativeDepotVehicleType();
                TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                CollectDepotVehicles(VType, Vehicles);
                const int32 Page = ClampedDepotVehiclePage(Vehicles.Num());
                return Vehicles.IsValidIndex(Page * DepotVehiclesPerPage + Row) ? EVisibility::Visible : EVisibility::Collapsed;
            })
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f, 1.0f)
            [
                SNew(STextBlock).AutoWrapText(true).Text_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]()
                {
                    const int32 VType = GetActiveNativeDepotVehicleType();
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                    CollectDepotVehicles(VType, Vehicles);
                    const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                    if (!WA || !Vehicles.IsValidIndex(Index)) return FText::GetEmpty();
                    const auto* V = Vehicles[Index];
                    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                    const auto* D = Snap.VehicleDetails.FindByPredicate([V](const auto& X) { return X.id == V->id; });
                    const uint16 OrderCount = D ? D->manual_order_count : 0;
                    if (VType == 0)
                    {
                        if (V->role_flags & 0x08)
                        {
                            return FText::FromString(FString::Printf(TEXT("Free wagon #%u (%u cap)"), V->id, V->cargo_capacity));
                        }
                        int32 WagonCount = 0;
                        uint32 TotalCapacity = V->cargo_capacity;
                        for (const auto& Part : Snap.Vehicles)
                        {
                            if (Part.vehicle_type == 0 && Part.id != V->id && Part.consist_head_id == V->id && (Part.role_flags & 0x08) == 0)
                            {
                                ++WagonCount;
                                TotalCapacity += Part.cargo_capacity;
                            }
                        }
                        return FText::FromString(FString::Printf(TEXT("Train #%u (%d %s, %u cap, %u orders)"),
                            V->id, WagonCount, WagonCount == 1 ? TEXT("wagon") : TEXT("wagons"), TotalCapacity, OrderCount));
                    }
                    const TCHAR* Kind = VType == 1 ? TEXT("Road/Tram") : VType == 2 ? TEXT("Ship") : TEXT("Aircraft");
                    return FText::FromString(FString::Printf(TEXT("%s #%u (%u cap, %u orders)"), Kind, V->id, V->cargo_capacity, OrderCount));
                })
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SWrapBox).UseAllottedSize(true)
                + SWrapBox::Slot().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Select this vehicle, open its fleet/refit/orders panel, and locate it")))
                    .OnClicked_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (PC && Vehicles.IsValidIndex(Index))
                        {
                            const auto* V = Vehicles[Index];
                            PC->OpenNativeVehicleDetails(V->id, static_cast<uint8>(VType), V->owner);
                            PC->SelectedNativeOrderIndex = 0;
                            ShowNativeFleetPanel(static_cast<uint8>(VType), false);
                            PC->JumpCameraToTile({static_cast<int32>(V->x / Ttd3dBridge::WORLD_UNITS_PER_TILE), static_cast<int32>(V->y / Ttd3dBridge::WORLD_UNITS_PER_TILE), 0});
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Select / Refit"))) ]
                ]
                + SWrapBox::Slot().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Select this vehicle and click 2+ stations/stops on the map to add orders")))
                    .OnClicked_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (PC && Vehicles.IsValidIndex(Index))
                        {
                            const auto* V = Vehicles[Index];
                            PC->OpenNativeVehicleDetails(V->id, static_cast<uint8>(VType), V->owner);
                            PC->SelectedNativeOrderIndex = 0;
                            ShowNativeFleetPanel(static_cast<uint8>(VType), false);
                            PC->SetToolMode(VType == 1 ? ETtdToolMode::PickRoadOrder : ETtdToolMode::PickOrderStation);
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Add Stops"))) ]
                ]
                + SWrapBox::Slot().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Clone this vehicle directly into this depot (with shared orders)")))
                    .OnClicked_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (PC && WA && PC->bHasSelectedNativeDepot && Vehicles.IsValidIndex(Index))
                        {
                            WA->RequestNativeCloneVehicleToDepot(Vehicles[Index]->id, PC->SelectedNativeDepotTile, true);
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Clone"))) ]
                ]
                + SWrapBox::Slot().Padding(1.0f)
                [
                    SNew(SButton)
                    .Visibility_Lambda([this]() { return GetActiveNativeDepotVehicleType() == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                    .ToolTipText(FText::FromString(TEXT("Sell this entire train consist chain in depot")))
                    .OnClicked_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (PC && WA && Vehicles.IsValidIndex(Index))
                        {
                            WA->RequestNativeSellTrainChain(Vehicles[Index]->id);
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell Chain"))) ]
                ]
                + SWrapBox::Slot().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Start or stop this vehicle")))
                    .OnClicked_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (PC && WA && Vehicles.IsValidIndex(Index))
                        {
                            WA->RequestNativeVehicleStartStop(Vehicles[Index]->id);
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (!WA || !Vehicles.IsValidIndex(Index)) return FText::FromString(TEXT("Start"));
                        const auto* V = Vehicles[Index];
                        const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([V](const auto& X) { return X.id == V->id; });
                        return FText::FromString(!D || (D->state_flags & 0x01) ? TEXT("Start") : TEXT("Stop"));
                    }) ]
                ]
                + SWrapBox::Slot().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Sell this stopped vehicle or free wagon in the depot")))
                    .OnClicked_Lambda([this, Row, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        const int32 Index = ClampedDepotVehiclePage(Vehicles.Num()) * DepotVehiclesPerPage + Row;
                        if (PC && WA && Vehicles.IsValidIndex(Index))
                        {
                            const uint32 VehId = Vehicles[Index]->id;
                            if (VType == 0) WA->RequestNativeSellTrainPart(VehId);
                            else if (VType == 1) WA->RequestNativeSellRoadVehicle(VehId);
                            else if (VType == 2) WA->RequestNativeSellShip(VehId);
                            else if (VType == 3) WA->RequestNativeSellAircraft(VehId);
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell"))) ]
                ]
            ]
        ];
    }

    TSharedRef<SVerticalBox> EngineRows = SNew(SVerticalBox);
    for (int32 RowIndex = 0; RowIndex < 64; ++RowIndex)
    {
        EngineRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this, RowIndex, CollectCompatibleEngines]()
            {
                const int32 VType = GetActiveNativeDepotVehicleType();
                if (VType < 0) return EVisibility::Collapsed;
                TArray<const Ttd3dBridge::EngineRecord*> Engines;
                CollectCompatibleEngines(VType, Engines);
                const int32 Page = VType == 0 ? NativeTrainEnginePage : VType == 1 ? NativeRoadEnginePage : VType == 2 ? NativeShipEnginePage : NativeAircraftEnginePage;
                return Engines.IsValidIndex(Page * 64 + RowIndex) ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .HAlign(HAlign_Left)
            .OnClicked_Lambda([this, RowIndex, CollectCompatibleEngines]() -> FReply
            {
                auto* PC = OwnerController.Get();
                auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VType = GetActiveNativeDepotVehicleType();
                if (!PC || !WA || VType < 0) return FReply::Handled();
                TArray<const Ttd3dBridge::EngineRecord*> Engines;
                CollectCompatibleEngines(VType, Engines);
                const int32 Page = VType == 0 ? NativeTrainEnginePage : VType == 1 ? NativeRoadEnginePage : VType == 2 ? NativeShipEnginePage : NativeAircraftEnginePage;
                if (!Engines.IsValidIndex(Page * 64 + RowIndex)) return FReply::Handled();

                const uint16 EngineId = Engines[Page * 64 + RowIndex]->id;
                const bool bWasDepotSelected = PC->bHasSelectedNativeDepot && PC->SelectedNativeDepotVehicleType == static_cast<uint8>(VType);
                const ttd3d::sim::TileCoord DepotTile = PC->SelectedNativeDepotTile;

                if (VType == 0) PC->SelectedNativeTrainEngineId = EngineId;
                else if (VType == 1) PC->SelectedNativeRoadEngineId = EngineId;
                else if (VType == 2) PC->SelectedNativeShipEngineId = EngineId;
                else PC->SelectedNativeAircraftEngineId = EngineId;

                if (bWasDepotSelected)
                {
                    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                    const auto* Tile = Snap.Tiles.FindByPredicate([DepotTile](const Ttd3dBridge::TileRecord& Record)
                    {
                        return Record.x == DepotTile.x && Record.y == DepotTile.y;
                    });
                    const bool bMatchesDepot = Tile && ttd3d::presentation::IsTileMatchingSelectedDepot(*Tile, static_cast<uint8>(VType));
                    if (bMatchesDepot && Snap.bCompanyValid && Tile->owner == Snap.LocalCompany)
                    {
                        if (VType == 0) WA->RequestNativeBuyTrain(DepotTile, EngineId);
                        else if (VType == 1) WA->RequestNativeBuyRoadVehicle(DepotTile, EngineId);
                        else if (VType == 2) WA->RequestNativeBuyShip(DepotTile, EngineId);
                        else WA->RequestNativeBuyAircraft(DepotTile, EngineId);
                        // Keep depot selected so the player can buy wagons or additional vehicles, then select/order/start them.
                    }
                    else
                    {
                        WA->SetToast(TEXT("The selected depot is no longer available. Select your depot again."));
                        PC->ClearSelectedNativeDepot();
                    }
                }
                else
                {
                    const ETtdToolMode BuyMode =
                        VType == 0 ? ETtdToolMode::BuyTrain :
                        VType == 1 ? ETtdToolMode::BuyRoadVehicle :
                        VType == 2 ? ETtdToolMode::BuyShip : ETtdToolMode::BuyAircraft;
                    PC->SetToolMode(BuyMode);
                }
                return FReply::Handled();
            })
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                [
                    SNew(STtdIconGlyph)
                    .Size(34.0f)
                    .Icon_Lambda([this, RowIndex, CollectCompatibleEngines]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        if (!PC || !WA || VType < 0) return ETtdHudIcon::VehBus;
                        TArray<const Ttd3dBridge::EngineRecord*> Engines;
                        CollectCompatibleEngines(VType, Engines);
                        const int32 Page = VType == 0 ? NativeTrainEnginePage : VType == 1 ? NativeRoadEnginePage : VType == 2 ? NativeShipEnginePage : NativeAircraftEnginePage;
                        if (!Engines.IsValidIndex(Page * 64 + RowIndex)) return ETtdHudIcon::VehBus;
                        const auto& E = *Engines[Page * 64 + RowIndex];
                        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                        if (VType == 0)
                        {
                            if ((E.flags & 0x01) != 0)
                            {
                                const auto* Cargo = Snap.Cargos.FindByPredicate([&E](const auto& C) { return C.cargo_type == E.cargo_type; });
                                const uint16 CargoClasses = Cargo ? static_cast<uint16>(Cargo->reserved[0] | (static_cast<uint16>(Cargo->reserved[1]) << 8)) : 0;
                                if ((CargoClasses & (1u << 0)) != 0) return ETtdHudIcon::VehCoach;
                                if ((CargoClasses & (1u << 6)) != 0) return ETtdHudIcon::VehTanker;
                                return ETtdHudIcon::VehFreight;
                            }
                            if (E.reserved[0] == 0) return ETtdHudIcon::VehSteam;
                            if (E.reserved[0] == 1) return ETtdHudIcon::VehDiesel;
                            return ETtdHudIcon::VehElectric;
                        }
                        if (VType == 1)
                        {
                            const bool bIsTram = ttd3d::presentation::IsRoadTypeTram(Snap.RoadTypes.GetData(), static_cast<size_t>(Snap.RoadTypes.Num()), E.reserved[1]);
                            if (bIsTram) return ETtdHudIcon::VehTram;
                            const auto* Cargo = Snap.Cargos.FindByPredicate([&E](const auto& C) { return C.cargo_type == E.cargo_type; });
                            const uint16 CargoClasses = Cargo ? static_cast<uint16>(Cargo->reserved[0] | (static_cast<uint16>(Cargo->reserved[1]) << 8)) : 0;
                            if ((CargoClasses & (1u << 0)) != 0) return ETtdHudIcon::VehBus;
                            return ETtdHudIcon::VehTruck;
                        }
                        if (VType == 2) return ETtdHudIcon::VehShip;
                        return E.max_speed >= 400 ? ETtdHudIcon::VehJet : ETtdHudIcon::VehPropPlane;
                    })
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).AutoWrapText(true).Text_Lambda([this, RowIndex, CollectCompatibleEngines]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        if (!PC || !WA || VType < 0) return FText::GetEmpty();
                        TArray<const Ttd3dBridge::EngineRecord*> Engines;
                        CollectCompatibleEngines(VType, Engines);
                        const int32 Page = VType == 0 ? NativeTrainEnginePage : VType == 1 ? NativeRoadEnginePage : VType == 2 ? NativeShipEnginePage : NativeAircraftEnginePage;
                        if (!Engines.IsValidIndex(Page * 64 + RowIndex)) return FText::GetEmpty();
                        const auto& E = *Engines[Page * 64 + RowIndex];
                        const int32 NameLength = static_cast<int32>(std::strlen(E.name));
                        FUTF8ToTCHAR Name(E.name, NameLength);
                        const int32 SelectedEngineId =
                            VType == 0 ? PC->SelectedNativeTrainEngineId :
                            VType == 1 ? PC->SelectedNativeRoadEngineId :
                            VType == 2 ? PC->SelectedNativeShipEngineId : PC->SelectedNativeAircraftEngineId;
                        const bool bSelected = SelectedEngineId == E.id;
                        return FText::FromString(FString::Printf(TEXT("%s%s\n%s  |  %u cap  |  $%lld"),
                            bSelected ? TEXT("★ ") : TEXT(""), *FString(Name.Length(), Name.Get()),
                            *TtdNativeSpeedText(E.display_max_speed_text), E.capacity, static_cast<long long>(E.purchase_cost)));
                    })
                ]
            ]
        ];
    }

    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const bool bHasDepot = GetActiveNativeDepotVehicleType() >= 0;
            const auto Focus = static_cast<ttd3d::presentation::NativeDepotDockFocus>(NativeDepotDockFocusState);
            return ttd3d::presentation::ShouldShowRightDockDepot(bHasDepot, HasOpenRightDockFleetPanel(), Focus)
                ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
        .Padding(1.0f)
        [
            SNew(SBorder)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f))
            .Padding(FMargin(10.0f, 8.0f))
            [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(FLinearColor(0.82f, 0.91f, 1.0f)).AutoWrapText(true).Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        if (!PC || VType < 0) return FText::GetEmpty();
                        const FString KindLabel = UTF8_TO_TCHAR(ttd3d::presentation::FormatDepotKindLabel(static_cast<uint8>(VType), IsSelectedNativeDepotTram()));
                        if (PC->bHasSelectedNativeDepot && PC->SelectedNativeDepotVehicleType == static_cast<uint8>(VType))
                        {
                            if (const auto* WA = PC->GetWorldActor())
                            {
                                const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                const auto* DepotEntity = Snap.Entities.FindByPredicate([PC](const Ttd3dBridge::NativeEntityRecord& E)
                                {
                                    return E.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Depot) &&
                                        E.tile_x == PC->SelectedNativeDepotTile.x &&
                                        E.tile_y == PC->SelectedNativeDepotTile.y;
                                });
                                if (DepotEntity && DepotEntity->name[0] != '\0')
                                {
                                    const FUTF8ToTCHAR Conv(DepotEntity->name, static_cast<int32>(std::strlen(DepotEntity->name)));
                                    return FText::FromString(FString::Printf(TEXT("%s (%d, %d)"),
                                        *FString(Conv.Length(), Conv.Get()), PC->SelectedNativeDepotTile.x, PC->SelectedNativeDepotTile.y));
                                }
                            }
                            return FText::FromString(FString::Printf(TEXT("%s (%d, %d)"), *KindLabel, PC->SelectedNativeDepotTile.x, PC->SelectedNativeDepotTile.y));
                        }
                        return FText::FromString(FString::Printf(TEXT("Buy Vehicle — %s"), *KindLabel));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                [
                    SNew(SButton)
                    .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->bHasSelectedNativeDepot ? EVisibility::Visible : EVisibility::Collapsed; })
                    .ToolTipText(FText::FromString(TEXT("Center camera on the inspected depot")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get(); PC && PC->bHasSelectedNativeDepot)
                            PC->JumpCameraToTile(PC->SelectedNativeDepotTile);
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Locate"))) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Open the full fleet window for refit, orders, and timetables")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        if (VType >= 0) ShowNativeFleetPanel(static_cast<uint8>(VType), false);
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Fleet"))) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(FLinearColor(0.45f, 0.18f, 0.20f, 1.0f))
                    .ToolTipText(FText::FromString(TEXT("Close depot panel and return to Inspect mode")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                        {
                            PC->ClearSelectedNativeDepot();
                            PC->SetToolMode(ETtdToolMode::Inspect);
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("×"))) ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
            [
                SNew(STextBlock).AutoWrapText(true)
                .ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.65f, 0.18f)))
                .Text_Lambda([this]() -> FText
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || !PC->bHasSelectedNativeDepot || PC->SelectedNativeDepotVehicleType != 1) return FText::GetEmpty();
                    const auto& Tiles = WA->GetNativeOpenTTDSnapshot().Tiles;
                    const auto* Depot = Tiles.FindByPredicate([PC](const Ttd3dBridge::TileRecord& T) {
                        return T.x == PC->SelectedNativeDepotTile.x && T.y == PC->SelectedNativeDepotTile.y;
                    });
                    if (!Depot || (Depot->feature_flags & 0x10u) == 0 || Depot->reserved >= 4) return FText::GetEmpty();
                    static constexpr int32 Dx[] = {-1, 0, 1, 0};
                    static constexpr int32 Dy[] = {0, 1, 0, -1};
                    const uint8 Direction = Depot->reserved;
                    const auto* Exit = Tiles.FindByPredicate([&](const Ttd3dBridge::TileRecord& T) {
                        return T.x == Depot->x + Dx[Direction] && T.y == Depot->y + Dy[Direction];
                    });
                    // Only normal road tiles have the combined road/tram edge bits here.
                    // An absent snapshot tile or a special tile cannot prove disconnection.
                    if (!Exit || Exit->tile_type != 2 || (Exit->feature_flags & 0x14u) != 0) return FText::GetEmpty();
                    const uint8 EntranceBit = static_cast<uint8>(1u << (3u ^ ((Direction + 2u) & 3u)));
                    if ((Exit->road_bits & EntranceBit) != 0) return FText::GetEmpty();
                    return FText::FromString(TEXT("Depot entrance is not connected to the adjacent road. Build a connection before starting service."));
                })
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
            [
                SNew(STextBlock).AutoWrapText(true).Text_Lambda([this, CollectCompatibleEngines]()
                {
                    const auto* PC = OwnerController.Get();
                    const int32 VType = GetActiveNativeDepotVehicleType();
                    if (!PC || VType < 0) return FText::GetEmpty();
                    TArray<const Ttd3dBridge::EngineRecord*> Engines;
                    CollectCompatibleEngines(VType, Engines);
                    if (PC->bHasSelectedNativeDepot && PC->SelectedNativeDepotVehicleType == static_cast<uint8>(VType))
                    {
                        return FText::FromString(VType == 0
                            ? FString::Printf(TEXT("%d compatible engines/wagons. Buy a locomotive first, then click wagons to attach them automatically."), Engines.Num())
                            : FString::Printf(TEXT("%d compatible vehicles. Click one to buy directly into this depot."), Engines.Num()));
                    }
                    return FText::FromString(FString::Printf(
                        TEXT("%d available. Select a vehicle below, then click your depot on the map (or click a depot first)."),
                        Engines.Num()));
                })
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
            [
                SNew(SVerticalBox)
                .Visibility_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    return PC && PC->bHasSelectedNativeDepot ? EVisibility::Visible : EVisibility::Collapsed;
                })
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock).Text_Lambda([this, CollectDepotVehicles]()
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                        CollectDepotVehicles(VType, Vehicles);
                        return FText::FromString(Vehicles.IsEmpty()
                            ? TEXT("Vehicles in this depot: none yet (buy below)")
                            : FString::Printf(TEXT("Vehicles in this depot (%d):"), Vehicles.Num()));
                    })
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox)
                    .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).depot_vehicles_max_height; })
                    [ SNew(SScrollBox) + SScrollBox::Slot()[ DepotVehicleRows ] ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                [
                    SNew(SWrapBox).UseAllottedSize(true)
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .Visibility_Lambda([this, DepotVehiclesPerPage, CollectDepotVehicles]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return (NativeDepotVehiclePage > 0 || Vehicles.Num() > DepotVehiclesPerPage) ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                        .IsEnabled_Lambda([this, CollectDepotVehicles, ClampedDepotVehiclePage]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return ClampedDepotVehiclePage(Vehicles.Num()) > 0;
                        })
                        .OnClicked_Lambda([this, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            NativeDepotVehiclePage = FMath::Max(0, ClampedDepotVehiclePage(Vehicles.Num()) - 1);
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Prev"))) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .Visibility_Lambda([this, DepotVehiclesPerPage, CollectDepotVehicles]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return (NativeDepotVehiclePage > 0 || Vehicles.Num() > DepotVehiclesPerPage) ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                        .IsEnabled_Lambda([this, DepotVehiclesPerPage, CollectDepotVehicles, ClampedDepotVehiclePage]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return (ClampedDepotVehiclePage(Vehicles.Num()) + 1) * DepotVehiclesPerPage < Vehicles.Num();
                        })
                        .OnClicked_Lambda([this, CollectDepotVehicles, ClampedDepotVehiclePage]() -> FReply
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            NativeDepotVehiclePage = ClampedDepotVehiclePage(Vehicles.Num()) + 1;
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .ButtonColorAndOpacity(FLinearColor(0.18f, 0.48f, 0.28f, 1.0f))
                        .IsEnabled_Lambda([this, CollectDepotVehicles]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return !Vehicles.IsEmpty();
                        })
                        .ToolTipText(FText::FromString(TEXT("Start all vehicles currently stopped in this depot")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const int32 VType = GetActiveNativeDepotVehicleType();
                            if (PC && WA && PC->bHasSelectedNativeDepot && VType >= 0)
                                WA->RequestNativeMassStartStop(PC->SelectedNativeDepotTile, true, false, static_cast<uint8>(VType));
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Start All"))) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this, CollectDepotVehicles]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return !Vehicles.IsEmpty();
                        })
                        .ToolTipText(FText::FromString(TEXT("Stop all vehicles currently in this depot")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const int32 VType = GetActiveNativeDepotVehicleType();
                            if (PC && WA && PC->bHasSelectedNativeDepot && VType >= 0)
                                WA->RequestNativeMassStartStop(PC->SelectedNativeDepotTile, false, false, static_cast<uint8>(VType));
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Stop All"))) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .ButtonColorAndOpacity(FLinearColor(0.52f, 0.22f, 0.22f, 1.0f))
                        .IsEnabled_Lambda([this, CollectDepotVehicles]()
                        {
                            TArray<const Ttd3dBridge::VehicleRecord*> Vehicles;
                            CollectDepotVehicles(GetActiveNativeDepotVehicleType(), Vehicles);
                            return !Vehicles.IsEmpty();
                        })
                        .ToolTipText(FText::FromString(TEXT("Sell all stopped vehicles inside this depot")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const int32 VType = GetActiveNativeDepotVehicleType();
                            if (PC && WA && PC->bHasSelectedNativeDepot && VType >= 0)
                                WA->RequestNativeDepotMassSell(PC->SelectedNativeDepotTile, static_cast<uint8>(VType));
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Sell All in Depot"))) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Send all company vehicles of this type to their nearest depot")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const int32 VType = GetActiveNativeDepotVehicleType();
                            if (PC && WA && VType >= 0)
                                WA->RequestNativeMassSendToDepot(static_cast<uint8>(VType), false);
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Send All to Depot"))) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .Visibility_Lambda([this]() { return GetActiveNativeDepotVehicleType() == 3 ? EVisibility::Visible : EVisibility::Collapsed; })
                        .ToolTipText(FText::FromString(TEXT("Close or reopen this airport to incoming landings")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (PC && WA && PC->bHasSelectedNativeDepot)
                            {
                                const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                if (const auto* Tile = Snap.Tiles.FindByPredicate([PC](const Ttd3dBridge::TileRecord& T)
                                {
                                    return T.x == PC->SelectedNativeDepotTile.x && T.y == PC->SelectedNativeDepotTile.y &&
                                        ttd3d::presentation::IsTileMatchingSelectedDepot(T, 3);
                                }))
                                {
                                    WA->RequestNativeOpenCloseAirport(Tile->entity_id);
                                }
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Open / Close Airport"))) ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                [
                    SNew(SHorizontalBox)
                    .Visibility_Lambda([this]()
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        return VType >= 0 && VType <= 2 ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                    [ SAssignNew(NativeDepotNameBox, SEditableTextBox).HintText(FText::FromString(TEXT("Depot name (empty resets)"))) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Rename this depot (requires native DepotID)")))
                        .IsEnabled_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const int32 VType = GetActiveNativeDepotVehicleType();
                            if (!PC || !WA || !PC->bHasSelectedNativeDepot || VType < 0 || VType > 2) return false;
                            const auto* Tile = WA->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate([PC](const Ttd3dBridge::TileRecord& T)
                            {
                                return T.x == PC->SelectedNativeDepotTile.x && T.y == PC->SelectedNativeDepotTile.y;
                            });
                            return Tile && ttd3d::presentation::IsDepotRenameSupported(static_cast<uint8>(VType), Tile->entity_id);
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            auto* PC = OwnerController.Get();
                            auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const int32 VType = GetActiveNativeDepotVehicleType();
                            if (PC && WA && PC->bHasSelectedNativeDepot && NativeDepotNameBox.IsValid() && VType >= 0 && VType <= 2)
                            {
                                if (const auto* Tile = WA->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate([PC](const Ttd3dBridge::TileRecord& T)
                                {
                                    return T.x == PC->SelectedNativeDepotTile.x && T.y == PC->SelectedNativeDepotTile.y;
                                }); Tile && ttd3d::presentation::IsDepotRenameSupported(static_cast<uint8>(VType), Tile->entity_id))
                                {
                                    WA->RequestNativeRenameDepot(Tile->entity_id, NativeDepotNameBox->GetText().ToString());
                                }
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename Depot"))) ]
                    ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
            [
                SNew(SHorizontalBox)
                .Visibility_Lambda([this]() { return GetActiveNativeDepotVehicleType() == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(NativeTrainEngineSubFilter == 0); }).OnClicked_Lambda([this]() -> FReply { NativeTrainEngineSubFilter = 0; NativeTrainEnginePage = 0; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("All"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(NativeTrainEngineSubFilter == 1); }).OnClicked_Lambda([this]() -> FReply { NativeTrainEngineSubFilter = 1; NativeTrainEnginePage = 0; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Engines"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(NativeTrainEngineSubFilter == 2); }).OnClicked_Lambda([this]() -> FReply { NativeTrainEngineSubFilter = 2; NativeTrainEnginePage = 0; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Wagons"))) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                [
                    SNew(SButton)
                    .IsEnabled_Lambda([this]()
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        const int32 Page = VType == 0 ? NativeTrainEnginePage : VType == 1 ? NativeRoadEnginePage : VType == 2 ? NativeShipEnginePage : NativeAircraftEnginePage;
                        return Page > 0;
                    })
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        if (VType == 0) NativeTrainEnginePage = FMath::Max(0, NativeTrainEnginePage - 1);
                        else if (VType == 1) NativeRoadEnginePage = FMath::Max(0, NativeRoadEnginePage - 1);
                        else if (VType == 2) NativeShipEnginePage = FMath::Max(0, NativeShipEnginePage - 1);
                        else if (VType == 3) NativeAircraftEnginePage = FMath::Max(0, NativeAircraftEnginePage - 1);
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Previous"))) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                [
                    SNew(SButton)
                    .IsEnabled_Lambda([this, CollectCompatibleEngines]()
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        TArray<const Ttd3dBridge::EngineRecord*> Engines;
                        CollectCompatibleEngines(VType, Engines);
                        const int32 Page = VType == 0 ? NativeTrainEnginePage : VType == 1 ? NativeRoadEnginePage : VType == 2 ? NativeShipEnginePage : NativeAircraftEnginePage;
                        return (Page + 1) * 64 < Engines.Num();
                    })
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        const int32 VType = GetActiveNativeDepotVehicleType();
                        if (VType == 0) ++NativeTrainEnginePage;
                        else if (VType == 1) ++NativeRoadEnginePage;
                        else if (VType == 2) ++NativeShipEnginePage;
                        else if (VType == 3) ++NativeAircraftEnginePage;
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox)
                .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).depot_engines_max_height; })
                [ SNew(SScrollBox) + SScrollBox::Slot()[ EngineRows ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
            [
                SNew(STextBlock)
                .AutoWrapText(true)
                .ColorAndOpacity(FLinearColor(1.0f, 0.88f, 0.55f))
                .Visibility_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA && !WA->GetLastToastMessage().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
                })
                .Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA ? FText::FromString(WA->GetLastToastMessage()) : FText::GetEmpty();
                })
            ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeConstructionPalette()
{
    TArray<TSharedRef<SVerticalBox>, TInlineAllocator<6>> Categories;
    TArray<TSharedRef<SWrapBox>, TInlineAllocator<6>> IconGrids;
    for (int32 Index = 0; Index < 6; ++Index)
    {
        Categories.Add(SNew(SVerticalBox));
        IconGrids.Add(SNew(SWrapBox).UseAllottedSize(true));
    }

    auto AddIconTool = [this](TSharedRef<SWrapBox>& Grid, ETtdHudIcon Icon, const TCHAR* Tip, ETtdToolMode Mode, bool bEditorOnly = false, int8 DriveThroughOverride = -1)
    {
        Grid->AddSlot().Padding(2.0f)
        [
            SNew(SBox)
            .WidthOverride(36.0f)
            .HeightOverride(36.0f)
            .Visibility_Lambda([this, Mode, bEditorOnly]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (bEditorOnly && (!WA || WA->GetNativeOpenTTDSnapshot().NativeGameMode != 2)) return EVisibility::Collapsed;
                const bool bCompanyTool = Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
                    Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft;
                if (!bCompanyTool) return EVisibility::Visible;
                return WA && TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
                    WA->GetNativeOpenTTDSnapshot().bCompanyValid)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            [
                SNew(SButton)
                .ButtonStyle([]() -> const FButtonStyle*
                {
                    static const FButtonStyle PaletteIconStyle = []()
                    {
                        FButtonStyle Style = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
                        Style.SetNormalPadding(FMargin(0.0f));
                        Style.SetPressedPadding(FMargin(0.0f, 1.0f, 0.0f, 0.0f));
                        return Style;
                    }();
                    return &PaletteIconStyle;
                }())
                .ContentPadding(FMargin(3.0f))
                .HAlign(HAlign_Center)
                .VAlign(VAlign_Center)
                .ToolTipText(FText::FromString(Tip))
                .ButtonColorAndOpacity_Lambda([this, Mode, DriveThroughOverride]()
                {
                    const auto* PC = OwnerController.Get();
                    if (!PC) return FSlateColor(FLinearColor(0.18f, 0.24f, 0.32f, 1.0f));
                    if (DriveThroughOverride >= 0 && PC->GetToolMode() == Mode)
                    {
                        const bool bWantDT = DriveThroughOverride != 0;
                        return GetToggleColor(PC->bNativeDriveThroughRoadStop == bWantDT);
                    }
                    return GetToolButtonColor(static_cast<uint8>(Mode));
                })
                .OnClicked_Lambda([this, Mode, DriveThroughOverride]() -> FReply
                {
                    if (ATtdPlayerController* PC = OwnerController.Get())
                    {
                        if (Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
                            Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft)
                        {
                            PC->ClearSelectedNativeDepot();
                            NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot);
                        }
                        if (DriveThroughOverride >= 0)
                        {
                            PC->bNativeDriveThroughRoadStop = (DriveThroughOverride != 0);
                        }
                        PC->SetToolMode(Mode);
                    }
                    return FReply::Handled();
                })
                [ SNew(STtdIconGlyph).Icon(Icon).Size(24.0f) ]
            ]
        ];
    };

    // Category 0: Rail
    {
        auto& Tools = Categories[0];
        auto& Grid = IconGrids[0];
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ BuildNativeRailTypePicker() ];
        AddIconTool(Grid, ETtdHudIcon::AutoRail, TEXT("Autorail (drag straight & 45-deg diagonal tracks; Shift quotes)"), ETtdToolMode::AutoRail);
        AddIconTool(Grid, ETtdHudIcon::RailNS, TEXT("Rail: X / NE-SW (click or drag)"), ETtdToolMode::RailNS);
        AddIconTool(Grid, ETtdHudIcon::RailEW, TEXT("Rail: Y / NW-SE (click or drag)"), ETtdToolMode::RailEW);
        AddIconTool(Grid, ETtdHudIcon::RailNE, TEXT("Rail: N-S Upper diagonal"), ETtdToolMode::RailNE);
        AddIconTool(Grid, ETtdHudIcon::RailNW, TEXT("Rail: N-S Lower diagonal"), ETtdToolMode::RailNW);
        AddIconTool(Grid, ETtdHudIcon::RailLeft, TEXT("Rail: E-W Left diagonal"), ETtdToolMode::RailLeft);
        AddIconTool(Grid, ETtdHudIcon::RailRight, TEXT("Rail: E-W Right diagonal"), ETtdToolMode::RailRight);
        AddIconTool(Grid, ETtdHudIcon::Station, TEXT("Rail Station (drag; Shift+X rotates platforms; Shift quotes)"), ETtdToolMode::Station);
        AddIconTool(Grid, ETtdHudIcon::Depot, TEXT("Rail Depot (Shift+X rotates entrance; Shift quotes)"), ETtdToolMode::Depot);
        AddIconTool(Grid, ETtdHudIcon::Signal, TEXT("Rail Signal / cycle type (R toggles remove)"), ETtdToolMode::Signal);
        AddIconTool(Grid, ETtdHudIcon::Waypoint, TEXT("Rail Waypoint (drag parallel tracks; Shift quotes)"), ETtdToolMode::Waypoint);
        AddIconTool(Grid, ETtdHudIcon::Tunnel, TEXT("Rail Tunnel"), ETtdToolMode::TunnelRail);
        AddIconTool(Grid, ETtdHudIcon::Bridge, TEXT("Rail Bridge (drag between banks)"), ETtdToolMode::BridgeRail);
        AddIconTool(Grid, ETtdHudIcon::Convert, TEXT("Convert Rail Type (drag)"), ETtdToolMode::ConvertRail);
        AddIconTool(Grid, ETtdHudIcon::BuyVehicle, TEXT("Buy Train / Wagon (choose engine, click depot)"), ETtdToolMode::BuyTrain);
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ Grid ];
    }
    // Category 1: Road
    {
        auto& Tools = Categories[1];
        auto& Grid = IconGrids[1];
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ BuildNativeRoadTypePicker() ];
        AddIconTool(Grid, ETtdHudIcon::Road, TEXT("Build Road (click or drag; Shift+X rotates axis; R removes)"), ETtdToolMode::BuildRoad);
        AddIconTool(Grid, ETtdHudIcon::Depot, TEXT("Road Depot (Shift+X rotates entrance; auto-connects to adjacent road)"), ETtdToolMode::RoadDepot);
        AddIconTool(Grid, ETtdHudIcon::BusStopBay, TEXT("Bus Stop — Bay (click grass beside road; auto-faces road)"), ETtdToolMode::BusStop, false, 0);
        AddIconTool(Grid, ETtdHudIcon::BusStopDriveThrough, TEXT("Bus Stop — Drive-Through (click directly on straight road)"), ETtdToolMode::BusStop, false, 1);
        AddIconTool(Grid, ETtdHudIcon::TruckStopBay, TEXT("Truck Loading Bay (click grass beside road; auto-faces road)"), ETtdToolMode::TruckStop, false, 0);
        AddIconTool(Grid, ETtdHudIcon::TruckStopDriveThrough, TEXT("Truck Stop — Drive-Through (click directly on straight road)"), ETtdToolMode::TruckStop, false, 1);
        AddIconTool(Grid, ETtdHudIcon::Tunnel, TEXT("Road Tunnel"), ETtdToolMode::TunnelRoad);
        AddIconTool(Grid, ETtdHudIcon::Bridge, TEXT("Road Bridge (drag between banks)"), ETtdToolMode::BridgeRoad);
        AddIconTool(Grid, ETtdHudIcon::Convert, TEXT("Convert Road Type (drag)"), ETtdToolMode::ConvertRoad);
        AddIconTool(Grid, ETtdHudIcon::Waypoint, TEXT("Road Waypoint (click road tile; R removes)"), ETtdToolMode::BuildRoadWaypoint);
        AddIconTool(Grid, ETtdHudIcon::BuyVehicle, TEXT("Buy Road Vehicle (choose bus/truck, click depot)"), ETtdToolMode::BuyRoadVehicle);
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ Grid ];
    }
    // Category 2: Tram
    {
        auto& Tools = Categories[2];
        auto& Grid = IconGrids[2];
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ BuildNativeRoadTypePicker() ];
        AddIconTool(Grid, ETtdHudIcon::Tram, TEXT("Build Tramway (click or drag; Shift+X rotates axis; R removes)"), ETtdToolMode::BuildRoad);
        AddIconTool(Grid, ETtdHudIcon::Depot, TEXT("Tram Depot (Shift+X rotates entrance)"), ETtdToolMode::RoadDepot);
        AddIconTool(Grid, ETtdHudIcon::BusStopDriveThrough, TEXT("Tram Passenger Stop (drive-through)"), ETtdToolMode::BusStop, false, 1);
        AddIconTool(Grid, ETtdHudIcon::TruckStopDriveThrough, TEXT("Tram Freight Stop (drive-through)"), ETtdToolMode::TruckStop, false, 1);
        AddIconTool(Grid, ETtdHudIcon::Tunnel, TEXT("Tram Tunnel"), ETtdToolMode::TunnelRoad);
        AddIconTool(Grid, ETtdHudIcon::Bridge, TEXT("Tram Bridge (drag between banks)"), ETtdToolMode::BridgeRoad);
        AddIconTool(Grid, ETtdHudIcon::Convert, TEXT("Convert Tram Type (drag)"), ETtdToolMode::ConvertRoad);
        AddIconTool(Grid, ETtdHudIcon::Waypoint, TEXT("Tram Waypoint (click tram tile; R removes)"), ETtdToolMode::BuildRoadWaypoint);
        AddIconTool(Grid, ETtdHudIcon::BuyVehicle, TEXT("Buy Tram (choose tram, click depot)"), ETtdToolMode::BuyRoadVehicle);
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ Grid ];
    }
    // Category 3: Ship
    {
        auto& Tools = Categories[3];
        auto& Grid = IconGrids[3];
        AddIconTool(Grid, ETtdHudIcon::Depot, TEXT("Ship Depot (2-tile on water; Shift+X rotates X/Y axis)"), ETtdToolMode::ShipDepot);
        AddIconTool(Grid, ETtdHudIcon::Dock, TEXT("Dock (click sloped coastal tile adjacent to water)"), ETtdToolMode::Dock);
        AddIconTool(Grid, ETtdHudIcon::Canal, TEXT("Canal (drag; Ctrl diagonal)"), ETtdToolMode::BuildCanal);
        AddIconTool(Grid, ETtdHudIcon::Lock, TEXT("Canal Lock (click sloped tile)"), ETtdToolMode::BuildLock);
        AddIconTool(Grid, ETtdHudIcon::Waypoint, TEXT("Ship Buoy (click water tile; R removes)"), ETtdToolMode::BuildBuoy);
        AddIconTool(Grid, ETtdHudIcon::BuyVehicle, TEXT("Buy Ship (choose ship, click ship depot)"), ETtdToolMode::BuyShip);
        AddIconTool(Grid, ETtdHudIcon::Canal, TEXT("Sea (Scenario Editor; drag)"), ETtdToolMode::BuildSea, true);
        AddIconTool(Grid, ETtdHudIcon::Canal, TEXT("River (Scenario Editor; drag)"), ETtdToolMode::BuildRiver, true);
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ Grid ];
    }
    // Category 4: Air
    {
        auto& Tools = Categories[4];
        auto& Grid = IconGrids[4];
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ BuildNativeAirportPicker() ];
        AddIconTool(Grid, ETtdHudIcon::Airport, TEXT("Place Airport (includes aircraft hangar)"), ETtdToolMode::BuildAirport);
        AddIconTool(Grid, ETtdHudIcon::BuyVehicle, TEXT("Buy Aircraft (choose aircraft, click airport/hangar)"), ETtdToolMode::BuyAircraft);
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ Grid ];
    }
    // Category 5: Terrain
    {
        auto& Tools = Categories[5];
        auto& Grid = IconGrids[5];
        AddIconTool(Grid, ETtdHudIcon::RaiseLand, TEXT("Raise Land (click tile corner)"), ETtdToolMode::RaiseLand);
        AddIconTool(Grid, ETtdHudIcon::LowerLand, TEXT("Lower Land (click tile corner)"), ETtdToolMode::LowerLand);
        AddIconTool(Grid, ETtdHudIcon::LevelLand, TEXT("Level Land (drag area)"), ETtdToolMode::LevelLand);
        AddIconTool(Grid, ETtdHudIcon::PlantTrees, TEXT("Plant Trees (drag area)"), ETtdToolMode::PlantTrees);
        AddIconTool(Grid, ETtdHudIcon::Demolish, TEXT("Demolish (drag area)"), ETtdToolMode::Dynamite);
        AddIconTool(Grid, ETtdHudIcon::BuyLand, TEXT("Buy Land (drag area)"), ETtdToolMode::BuyLand);
        AddIconTool(Grid, ETtdHudIcon::Sign, TEXT("Place Map Sign"), ETtdToolMode::PlaceMapSign);
        AddIconTool(Grid, ETtdHudIcon::Headquarters, TEXT("Build / Relocate Company Headquarters"), ETtdToolMode::BuildHQ);
        AddIconTool(Grid, ETtdHudIcon::Station, TEXT("Place Industry (Scenario Editor; G/L)"), ETtdToolMode::BuildIndustry, true);
        AddIconTool(Grid, ETtdHudIcon::Waypoint, TEXT("Place Map Object (Scenario Editor; O/V)"), ETtdToolMode::BuildEditorObject, true);
        Tools->AddSlot().AutoHeight().Padding(0.0f, 2.0f) [ Grid ];
        Tools->AddSlot().AutoHeight().Padding(1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ToolTipText(FText::FromString(TEXT("Click to cycle the available native industry types; G is the keyboard shortcut.")))
            .OnClicked_Lambda([this]()
            {
                if (ATtdPlayerController* PC = OwnerController.Get())
                {
                    PC->CycleNativeIndustryType(1);
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor())
                        WA->SetToast(FString::Printf(TEXT("Scenario Editor industry: %s"), *PC->GetNativeIndustryLayoutLabel()));
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    return FText::FromString(PC ? FString::Printf(TEXT("Industry type: %s"), *PC->GetNativeIndustryTypeLabel()) : TEXT("Industry type"));
                }) ]
        ];
        Tools->AddSlot().AutoHeight().Padding(1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ToolTipText(FText::FromString(TEXT("Cycle all available native and NewGRF map object types; O is the keyboard shortcut.")))
            .OnClicked_Lambda([this]()
            {
                if (ATtdPlayerController* PC = OwnerController.Get())
                {
                    PC->CycleNativeEditorObject(1);
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor())
                        WA->SetToast(FString::Printf(TEXT("Scenario Editor object: %s"), *PC->GetNativeEditorObjectLabel()));
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    return FText::FromString(PC ? FString::Printf(TEXT("Map object: %s"), *PC->GetNativeEditorObjectLabel()) : TEXT("Map object"));
                }) ]
        ];
        Tools->AddSlot().AutoHeight().Padding(1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ToolTipText(FText::FromString(TEXT("Cycle the selected object's native views; V is the keyboard shortcut when its placement tool is active.")))
            .OnClicked_Lambda([this]()
            {
                if (ATtdPlayerController* PC = OwnerController.Get()) PC->CycleNativeEditorObjectView(1);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Next object view (V)"))) ]
        ];
        Tools->AddSlot().AutoHeight().Padding(1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                return WA && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ToolTipText(FText::FromString(TEXT("Click to cycle layouts for the selected industry; L is the keyboard shortcut.")))
            .OnClicked_Lambda([this]()
            {
                if (ATtdPlayerController* PC = OwnerController.Get())
                {
                    PC->CycleNativeIndustryLayout(1);
                    if (ATtdGameWorldActor* WA = PC->GetWorldActor())
                        WA->SetToast(FString::Printf(TEXT("Scenario Editor industry: %s"), *PC->GetNativeIndustryLayoutLabel()));
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    return FText::FromString(PC ? FString::Printf(TEXT("Industry layout: %s"), *PC->GetNativeIndustryLayoutLabel()) : TEXT("Industry layout"));
                }) ]
        ];
    }

    TSharedRef<SVerticalBox> CategoryItems = SNew(SVerticalBox);
    for (int32 Index = 0; Index < Categories.Num(); ++Index)
    {
        CategoryItems->AddSlot().AutoHeight()
        [
            SNew(SBox)
            .Visibility_Lambda([this, Index]() { return NativeConstructionCategory == Index ? EVisibility::Visible : EVisibility::Collapsed; })
            [ Categories[Index] ]
        ];
    }

    return SNew(SBox)
        .MaxDesiredWidth_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).left_panel_max_width; })
        .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).left_panel_max_height; })
        [
            SNew(SBorder)
            .Visibility_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                return PC && PC->IsNativeOpenTTDViewportMode() && PC->bShowNativeConstructionWindow
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
            .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
            .Padding(1.0f)
            [
                SNew(SBorder)
                .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                .BorderBackgroundColor(FLinearColor(0.04f, 0.065f, 0.10f, 0.96f))
                .Padding(FMargin(8.0f))
                [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .ColorAndOpacity(FLinearColor(0.82f, 0.91f, 1.0f))
                        .Text_Lambda([this]()
                        {
                            static const TCHAR* Names[] = { TEXT("RAIL CONSTRUCTION"), TEXT("ROAD CONSTRUCTION"), TEXT("TRAM CONSTRUCTION"), TEXT("SHIP & WATERWAYS"), TEXT("AIRPORTS & AIRCRAFT"), TEXT("TERRAIN & LANDSCAPE") };
                            const int32 Idx = FMath::Clamp(NativeConstructionCategory, 0, 5);
                            return FText::FromString(Names[Idx]);
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
                    [ SNew(SButton).ButtonColorAndOpacity(FLinearColor(0.45f, 0.18f, 0.20f, 1.0f)).ToolTipText(FText::FromString(TEXT("Close construction palette"))).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeConstructionWindow = false; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("×"))) ] ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(1.0f, 3.0f)
                [
                    SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get();
                        return FText::FromString(PC ? PC->GetActiveModeStatusText() : TEXT("Select a tool, then click the map."));
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(1.0f, 2.0f)
                [
                    SNew(SWrapBox)
                    .UseAllottedSize(true)
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Rotate road/tram axis, rail track piece, ship depot axis, station, or depot/stop entrance (Shift+X)")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get()) PC->RotatePlacementFacing();
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                if (!PC) return FText::FromString(TEXT("Rotate (Shift+X)"));
                                const ETtdToolMode M = PC->GetToolMode();
                                if (M == ETtdToolMode::BuildRoad)
                                {
                                    return FText::FromString(PC->GetNativeRoadAxis() == 0
                                        ? TEXT("Rotate (Shift+X): Axis X (NE-SW)")
                                        : TEXT("Rotate (Shift+X): Axis Y (NW-SE)"));
                                }
                                if (M == ETtdToolMode::Station)
                                {
                                    return FText::FromString(PC->GetNativeShipDepotAxis() == 0
                                        ? TEXT("Rotate (Shift+X): Platforms Axis X (NE-SW)")
                                        : TEXT("Rotate (Shift+X): Platforms Axis Y (NW-SE)"));
                                }
                                if (M == ETtdToolMode::ShipDepot)
                                {
                                    return FText::FromString(PC->GetNativeShipDepotAxis() == 0
                                        ? TEXT("Rotate (Shift+X): Axis X (2-tile)")
                                        : TEXT("Rotate (Shift+X): Axis Y (2-tile)"));
                                }
                                if (M == ETtdToolMode::RailNS || M == ETtdToolMode::RailEW ||
                                    M == ETtdToolMode::RailNE || M == ETtdToolMode::RailNW ||
                                    M == ETtdToolMode::RailLeft || M == ETtdToolMode::RailRight)
                                {
                                    return FText::FromString(FString::Printf(TEXT("Rotate (Shift+X): %s"), *PC->GetToolModeName()));
                                }
                                if ((M == ETtdToolMode::BusStop || M == ETtdToolMode::TruckStop) && PC->bNativeDriveThroughRoadStop)
                                {
                                    return FText::FromString((PC->GetNativeDepotDirection() & 1u) == 0u
                                        ? TEXT("Rotate (Shift+X): Pass-Through Axis X (NE-SW)")
                                        : TEXT("Rotate (Shift+X): Pass-Through Axis Y (NW-SE)"));
                                }
                                return FText::FromString(FString::Printf(TEXT("Rotate (Shift+X): Facing %s"), *PC->GetPlacementFacingName()));
                            }) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            if (!PC) return false;
                            const ETtdToolMode M = PC->GetToolMode();
                            return M != ETtdToolMode::Depot && M != ETtdToolMode::RoadDepot && M != ETtdToolMode::ShipDepot;
                        })
                        .ToolTipText(FText::FromString(TEXT("Toggle Remove mode for tracks, roads, signals, stations, and stops (R)")))
                        .ButtonColorAndOpacity(this, &STtdHudWidget::GetRemoveButtonColor)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get()) PC->ToggleRemoveMode();
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return FText::FromString(PC && PC->IsRemoveMode() ? TEXT("Remove: ON (R)") : TEXT("Remove (R)"));
                            }) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .Visibility_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            if (!PC) return EVisibility::Collapsed;
                            const ETtdToolMode M = PC->GetToolMode();
                            return (M == ETtdToolMode::BusStop || M == ETtdToolMode::TruckStop) ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                        .ToolTipText(FText::FromString(TEXT("Switch between bay stop and drive-through road/tram stop")))
                        .ButtonColorAndOpacity_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            return GetToggleColor(PC && PC->bNativeDriveThroughRoadStop);
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get()) PC->ToggleNativeDriveThroughRoadStop();
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return FText::FromString(PC && PC->bNativeDriveThroughRoadStop ? TEXT("Drive-Through: ON") : TEXT("Bay Stop"));
                            }) ]
                    ]
                    + SWrapBox::Slot().Padding(1.0f)
                    [
                        SNew(SButton)
                        .ToolTipText(FText::FromString(TEXT("Cancel active tool and return to Inspect mode (Esc or Right-Click)")))
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (ATtdPlayerController* PC = OwnerController.Get())
                            {
                                PC->ClearSelectedNativeDepot();
                                PC->SetToolMode(ETtdToolMode::Inspect);
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Cancel (Esc)"))) ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(1.0f, 1.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .ColorAndOpacity(FLinearColor(0.75f, 0.85f, 0.95f))
                    .Text(FText::FromString(TEXT("Tip: Hold Shift while clicking/dragging to quote cost without building.")))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                [
                    SNew(SBox)
                    .MaxDesiredHeight_Lambda([this]() { return ttd3d::presentation::ComputeNativeHudLayout(CachedViewportSize.X, CachedViewportSize.Y).palette_scroll_max_height; })
                    [ SNew(SScrollBox) + SScrollBox::Slot()[ CategoryItems ] ]
                ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeTransparencyAndSignPanels()
{
    return SNew(SOverlay)
        .Visibility(EVisibility::SelfHitTestInvisible)
        + SOverlay::Slot()
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Top)
        .Padding(NativeTransparencyScreenPadding)
        [ BuildNativeTransparencyToolbar() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Left)
        .VAlign(VAlign_Top)
        .Padding(12.0f, 58.0f, 12.0f, 0.0f)
        [ BuildNativeMapSignList() ]
        + SOverlay::Slot()
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        [ BuildNativeMapSignEditor() ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeTransparencyToolbar()
{
    const auto World = [this]() -> ATtdGameWorldActor*
    {
        const ATtdPlayerController* PC = OwnerController.Get();
        return PC ? PC->GetWorldActor() : nullptr;
    };
    const FText CategoryNames[] = {
        NSLOCTEXT("TtdTransparency", "Signs", "Map signs"),
        NSLOCTEXT("TtdTransparency", "Trees", "Trees"),
        NSLOCTEXT("TtdTransparency", "Houses", "Town buildings"),
        NSLOCTEXT("TtdTransparency", "Industries", "Industries"),
        NSLOCTEXT("TtdTransparency", "Buildings", "Stations and depots"),
        NSLOCTEXT("TtdTransparency", "Bridges", "Bridges"),
        NSLOCTEXT("TtdTransparency", "Structures", "Map objects"),
        NSLOCTEXT("TtdTransparency", "Catenary", "Overhead wires"),
    };
    static_assert(UE_ARRAY_COUNT(CategoryNames) == UE_ARRAY_COUNT(TtdTransparencyCategories));

    constexpr float PanelPadding = 7.0f;
    constexpr float MaximumWrapWidth = 720.0f;
    constexpr float ScrollBarWidth = 9.0f;
    constexpr float ScrollBarGutter = 4.0f;
    constexpr float OuterPadding = 2.0f * (NativeTransparencyScreenPadding + PanelPadding);
    const auto WrapWidth = [this]()
    {
        const float HudWidth = GetTickSpaceGeometry().GetLocalSize().X;
        return HudWidth > 0.0f
            ? FMath::Clamp(HudWidth - OuterPadding - ScrollBarWidth - ScrollBarGutter, 1.0f, MaximumWrapWidth)
            : MaximumWrapWidth;
    };
    const TSharedRef<SWrapBox> Categories = SNew(SWrapBox)
        .PreferredSize_Lambda(WrapWidth)
        .InnerSlotPadding(FVector2D(6.0f, 8.0f));
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(TtdTransparencyCategories); ++Index)
    {
        const ETtdTransparencyCategory Category = TtdTransparencyCategories[Index];
        const int32 Shortcut = static_cast<int32>(Category) + 1;
        Categories->AddSlot().VAlign(VAlign_Top)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SButton)
                .ToolTipText(FText::Format(NSLOCTEXT("TtdTransparency", "ModeTip",
                    "Ctrl+{0} toggles transparency. Ctrl+Shift+{0} toggles invisibility. Ctrl-click locks this category against X."),
                    FText::AsNumber(Shortcut)))
                .OnClicked_Lambda([World, Category]()
                {
                    if (ATtdGameWorldActor* WA = World())
                    {
                        const bool bLock = FSlateApplication::Get().GetModifierKeys().IsControlDown();
                        WA->ChangeNativeTransparency(Category, bLock ? ETtdTransparencyAction::ToggleLock
                            : ETtdTransparencyAction::ToggleTransparency);
                    }
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock)
                    .Text_Lambda([World, Category, Name = CategoryNames[Index]]()
                    {
                        const ATtdGameWorldActor* WA = World();
                        const ETtdSceneVisibility Mode = WA ? WA->GetNativeTransparency().GetVisibility(Category)
                            : ETtdSceneVisibility::Solid;
                        FText State = NSLOCTEXT("TtdTransparency", "Solid", "Solid");
                        if (Mode == ETtdSceneVisibility::Translucent)
                            State = NSLOCTEXT("TtdTransparency", "Translucent", "Translucent");
                        else if (Mode == ETtdSceneVisibility::Hidden)
                            State = NSLOCTEXT("TtdTransparency", "Hidden", "Hidden");
                        return FText::Format(NSLOCTEXT("TtdTransparency", "CategoryState", "{0}: {1}"), Name, State);
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([World, Category]()
                {
                    const ATtdGameWorldActor* WA = World();
                    return WA && WA->GetNativeTransparency().IsInvisibilityPreferred(Category)
                        ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([World, Category](ECheckBoxState)
                {
                    if (ATtdGameWorldActor* WA = World())
                        WA->ChangeNativeTransparency(Category, ETtdTransparencyAction::ToggleInvisibilityPreference);
                })
                [ SNew(STextBlock).Text(NSLOCTEXT("TtdTransparency", "PreferHidden", "Hide when toggled")) ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SCheckBox)
                .ToolTipText(NSLOCTEXT("TtdTransparency", "LockTip", "Keep this category unchanged when pressing X"))
                .IsChecked_Lambda([World, Category]()
                {
                    const ATtdGameWorldActor* WA = World();
                    return WA && WA->GetNativeTransparency().IsLocked(Category)
                        ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([World, Category](ECheckBoxState)
                {
                    if (ATtdGameWorldActor* WA = World())
                        WA->ChangeNativeTransparency(Category, ETtdTransparencyAction::ToggleLock);
                })
                [ SNew(STextBlock).Text(NSLOCTEXT("TtdTransparency", "Lock", "Lock")) ]
            ]
        ];
    }

    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const ATtdPlayerController* PC = OwnerController.Get();
            return PC && PC->bShowNativeTransparencyToolbar ? GetNativeHudVisibility() : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.035f, 0.055f, 0.075f, 0.97f))
        .Padding(PanelPadding)
        [
            SNew(SBox)
            .MaxDesiredHeight_Lambda([this]() -> FOptionalSize
            {
                const float HudHeight = GetTickSpaceGeometry().GetLocalSize().Y;
                return HudHeight > 0.0f ? FOptionalSize(FMath::Max(1.0f, HudHeight - OuterPadding)) : FOptionalSize();
            })
            [
                SNew(SScrollBox)
                .ScrollBarThickness(FVector2D(ScrollBarWidth, ScrollBarWidth))
                .ScrollBarPadding(FMargin(ScrollBarGutter, 0.0f, 0.0f, 0.0f))
                .ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
                + SScrollBox::Slot()
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [ MakeTtdFramedHeader(ETtdHudIcon::Transparency, TEXT("TRANSPARENCY"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeTransparencyToolbar = false; return FReply::Handled(); })) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [
                        SNew(SWrapBox)
                        .PreferredSize_Lambda(WrapWidth)
                        .InnerSlotPadding(FVector2D(6.0f, 4.0f))
                        + SWrapBox::Slot()
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([World]()
                            {
                                if (ATtdGameWorldActor* WA = World()) WA->ToggleUnlockedNativeTransparency();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(NSLOCTEXT("TtdTransparency", "ToggleUnlocked", "Toggle unlocked (X)")) ]
                        ]
                        + SWrapBox::Slot()
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]()
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowNativeTransparencyToolbar = false;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(NSLOCTEXT("TtdTransparency", "Close", "Close")) ]
                        ]
                    ]
                    + SVerticalBox::Slot().AutoHeight()
                    [ Categories ]
                    + SVerticalBox::Slot().AutoHeight().Padding(4.0f, 8.0f)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("OpenTTD sign display")))]
                        + SVerticalBox::Slot().AutoHeight()[SNew(SWrapBox)
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_TOWN) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState State) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 D = P.display_options; D = State == ECheckBoxState::Checked ? D | Ttd3dBridge::LABEL_DISPLAY_TOWN : D & ~Ttd3dBridge::LABEL_DISPLAY_TOWN; WA->SetNativeSignPresentation(D, P.facility_display_options); } })
                                [SNew(STextBlock).Text(FText::FromString(TEXT("Towns")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_SIGN) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState State) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 D = P.display_options; D = State == ECheckBoxState::Checked ? D | Ttd3dBridge::LABEL_DISPLAY_SIGN : D & ~Ttd3dBridge::LABEL_DISPLAY_SIGN; WA->SetNativeSignPresentation(D, P.facility_display_options); } })
                                [SNew(STextBlock).Text(FText::FromString(TEXT("Map signs")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_STATION) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState State) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 D = P.display_options; D = State == ECheckBoxState::Checked ? D | Ttd3dBridge::LABEL_DISPLAY_STATION : D & ~Ttd3dBridge::LABEL_DISPLAY_STATION; WA->SetNativeSignPresentation(D, P.facility_display_options); } })
                                [SNew(STextBlock).Text(FText::FromString(TEXT("Stations")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_WAYPOINT) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState State) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 D = P.display_options; D = State == ECheckBoxState::Checked ? D | Ttd3dBridge::LABEL_DISPLAY_WAYPOINT : D & ~Ttd3dBridge::LABEL_DISPLAY_WAYPOINT; WA->SetNativeSignPresentation(D, P.facility_display_options); } })
                                [SNew(STextBlock).Text(FText::FromString(TEXT("Waypoints")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_COMPETITOR) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState State) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 D = P.display_options; D = State == ECheckBoxState::Checked ? D | Ttd3dBridge::LABEL_DISPLAY_COMPETITOR : D & ~Ttd3dBridge::LABEL_DISPLAY_COMPETITOR; WA->SetNativeSignPresentation(D, P.facility_display_options); } })
                                [SNew(STextBlock).Text(FText::FromString(TEXT("Competitors")))]]
                        ]
                        + SVerticalBox::Slot().AutoHeight()[SNew(SWrapBox)
                            + SWrapBox::Slot()[SNew(STextBlock).Text(FText::FromString(TEXT("Station facilities:")))]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.facility_display_options & 1u) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState S) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 F = P.facility_display_options; F = S == ECheckBoxState::Checked ? F | 1u : F & ~1u; WA->SetNativeSignPresentation(P.display_options, F); } }) [SNew(STextBlock).Text(FText::FromString(TEXT("Rail")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.facility_display_options & 2u) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState S) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 F = P.facility_display_options; F = S == ECheckBoxState::Checked ? F | 2u : F & ~2u; WA->SetNativeSignPresentation(P.display_options, F); } }) [SNew(STextBlock).Text(FText::FromString(TEXT("Truck")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.facility_display_options & 4u) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState S) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 F = P.facility_display_options; F = S == ECheckBoxState::Checked ? F | 4u : F & ~4u; WA->SetNativeSignPresentation(P.display_options, F); } }) [SNew(STextBlock).Text(FText::FromString(TEXT("Bus")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.facility_display_options & 8u) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState S) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 F = P.facility_display_options; F = S == ECheckBoxState::Checked ? F | 8u : F & ~8u; WA->SetNativeSignPresentation(P.display_options, F); } }) [SNew(STextBlock).Text(FText::FromString(TEXT("Airport")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.facility_display_options & 16u) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState S) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 F = P.facility_display_options; F = S == ECheckBoxState::Checked ? F | 16u : F & ~16u; WA->SetNativeSignPresentation(P.display_options, F); } }) [SNew(STextBlock).Text(FText::FromString(TEXT("Dock")))]]
                            + SWrapBox::Slot()[SNew(SCheckBox)
                                .IsChecked_Lambda([World]() { const auto* WA = World(); return WA && (WA->GetNativeOpenTTDSnapshot().NativeSignPresentation.facility_display_options & Ttd3dBridge::LABEL_STATION_FACILITY_GHOST) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                                .OnCheckStateChanged_Lambda([World](ECheckBoxState S) { if (auto* WA = World()) { const auto& P = WA->GetNativeOpenTTDSnapshot().NativeSignPresentation; uint8 F = P.facility_display_options; F = S == ECheckBoxState::Checked ? F | Ttd3dBridge::LABEL_STATION_FACILITY_GHOST : F & ~Ttd3dBridge::LABEL_STATION_FACILITY_GHOST; WA->SetNativeSignPresentation(P.display_options, F); } }) [SNew(STextBlock).Text(FText::FromString(TEXT("Ghost")))]]
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeGameMenuButton()
{
    return SNew(SButton)
        .Visibility(this, &STtdHudWidget::GetNativeHudVisibility)
        .OnClicked_Lambda([this]() -> FReply
        {
            if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowGameMenu = !PC->bShowGameMenu;
            return FReply::Handled();
        })
        [ SNew(STextBlock).Text(FText::FromString(TEXT("Game Menu (Esc)"))) ];
}

TSharedRef<SWidget> STtdHudWidget::BuildHighScoreButton()
{
    return SNew(SButton)
        .OnClicked_Lambda([this]() -> FReply
        {
            if (ATtdPlayerController* PC = OwnerController.Get())
            {
                if (!PC->bShowHighScoreTable)
                {
                    PC->bShowHighScoreTable = true;
                    PC->NativeHighScoreProfile = 3;
                }
                else if (PC->NativeHighScoreProfile > 0)
                {
                    --PC->NativeHighScoreProfile;
                }
                else
                {
                    PC->bShowHighScoreTable = false;
                }
            }
            return FReply::Handled();
        })
        [ SNew(STextBlock).Text_Lambda([this]()
            {
                const ATtdPlayerController* PC = OwnerController.Get();
                if (!PC || !PC->bShowHighScoreTable) return FText::FromString(TEXT("Highscore Table"));
                if (PC->NativeHighScoreProfile == 0) return FText::FromString(TEXT("Close Highscore Table"));
                static const TCHAR* ProfileNames[] = { TEXT("Easy"), TEXT("Medium"), TEXT("Hard"), TEXT("Custom") };
                return FText::FromString(FString::Printf(TEXT("Highscores: %s (Next Profile)"), ProfileNames[FMath::Min<uint8>(PC->NativeHighScoreProfile, 3)]));
            }) ];
}

TSharedRef<SWidget> STtdHudWidget::BuildGameMenu()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetGameMenuVisibility)
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.02f, 0.03f, 0.05f, 0.55f))
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        [
            SNew(SBox)
            .WidthOverride(620.0f)
            .MaxDesiredHeight(600.0f)
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush)
                .BorderBackgroundColor(FLinearColor(0.08f, 0.12f, 0.14f, 0.97f))
                .Padding(FMargin(22.0f, 18.0f))
                [
                    SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                        [ MakeTtdFramedHeader(ETtdHudIcon::Menu, TEXT("TTD3D  —  GAME MENU"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowGameMenu = false; return FReply::Handled(); })) ]
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 10.0f)
                        [
                            SNew(STextBlock)
                            .Text(this, &STtdHudWidget::GetMenuSubtitleText)
                            .ColorAndOpacity(FLinearColor(0.75f, 0.82f, 0.86f))
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (auto* PC = OwnerController.Get()) PC->bShowGameMenu = false;
                                bShowNativeHelpWindow = true;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Controls & Hotkeys (?)"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (auto* PC = OwnerController.Get())
                                {
                                    PC->SetAudioMuted(!PC->IsAudioMuted());
                                }
                                return FReply::Handled();
                            })
                            [
                                SNew(STextBlock)
                                .Text_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    return FText::FromString((PC && PC->IsAudioMuted())
                                        ? TEXT("UI Audio Cues: Muted")
                                        : TEXT("UI Audio Cues: On"));
                                })
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                return WA && WA->IsNativeOpenTTDViewActive() && !WA->IsNativeMainMenu()
                                    ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.52f, 0.34f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowGameMenu = false;
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Resume Game"))) ]
                        ]
                        + SVerticalBox::Slot().FillHeight(1.0f)
                        [
                            SNew(SScrollBox)
                            .ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
                            + SScrollBox::Slot()
                            [
                                SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (PC->IsNativeOpenTTDViewportMode())
                                    {
                                        PC->OpenNativeSaveLoadDialog(true);
                                    }
                                    else
                                    {
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->QuickSave();
                                        PC->bShowGameMenu = false;
                                    }
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->IsNativeOpenTTDViewportMode() ? TEXT("Save Game As...") : TEXT("Quick Save (F5)")); }) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (PC->IsNativeOpenTTDViewportMode())
                                    {
                                        PC->OpenNativeSaveLoadDialog(false);
                                    }
                                    else
                                    {
                                        if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->QuickLoad();
                                        PC->bShowGameMenu = false;
                                    }
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->IsNativeOpenTTDViewportMode() ? TEXT("Load Game...") : TEXT("Quick Load (F9)")); }) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && WA->QuickSave()) PC->bShowGameMenu = false;
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Quick Save (F5)"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && WA->QuickLoad()) PC->bShowGameMenu = false;
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Quick Load (F9)"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 4.0f, 0.0f, 8.0f)
                        [ BuildHighScoreButton() ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                        [ BuildNativeNewGameSettingsWidget() ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                        [ SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (auto* PC = OwnerController.Get())
                                {
                                    PC->bShowGameMenu = false;
                                    PC->bShowNativeNewGRFManager = true;
                                    if (auto* WA = PC->GetWorldActor())
                                    {
                                        WA->RequestNativeNewGRFCatalog(0);
                                        WA->RequestNativeNewGRFContentRefresh();
                                    }
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("NewGRF Manager"))) ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                        [ BuildNativeMultiplayerWidget() ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.16f, 0.28f, 0.38f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor())
                                    {
                                        if (PC->IsNativeOpenTTDViewportMode())
                                        {
                                            FTtdOpenTTDNewGameOptions Options;
                                            Options.MapX = NativeNewGameMapX;
                                            Options.MapY = NativeNewGameMapY;
                                            Options.Landscape = NativeNewGameLandscape;
                                            Options.LandGenerator = NativeNewGameGenerator;
                                            Options.Smoothness = NativeNewGameSmoothness;
                                            Options.Variety = NativeNewGameVariety;
                                            Options.NumberTowns = NativeNewGameTowns;
                                            Options.IndustryDensity = NativeNewGameIndustries;
                                            Options.AverageHeight = NativeNewGameAverageHeight;
                                            Options.AmountOfRivers = NativeNewGameRivers;
                                            Options.TerrainType = NativeNewGameTerrainType;
                                            Options.SeaLakes = NativeNewGameSeaLakes;
                                            Options.CustomTerrainType = NativeNewGameCustomTerrain;
                                            Options.CustomSeaLevel = NativeNewGameCustomSeaLevel;
                                            Options.CustomTownNumber = NativeNewGameCustomTowns;
                                            Options.CustomIndustryNumber = NativeNewGameCustomIndustries;
                                            Options.GenerationSeed = NativeNewGameSeed;
                                            Options.StartingYear = NativeNewGameStartingYear;
                                            Options.SnowCoverage = NativeNewGameSnowCoverage;
                                            Options.DesertCoverage = NativeNewGameDesertCoverage;
                                            Options.WaterBorders = NativeNewGameWaterBorders;
                                            Options.WaterBorderPreset = NativeNewGameWaterBorderPreset;
                                            Options.FreeformEdges = bNativeNewGameFreeformEdges ? 1 : 0;
                                            if (WA->StartNativeNewGame(Options)) PC->bShowGameMenu = false;
                                        }
                                        else
                                        {
                                            WA->NewGame(WA->WorldSeed + 1);
                                            PC->bShowGameMenu = false;
                                        }
                                    }
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    return FText::FromString(PC && PC->IsNativeOpenTTDViewportMode()
                                        ? TEXT("New OpenTTD Game") : TEXT("New Landscape (Next Seed)"));
                                }) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [ BuildNativeScenarioHeightmapButtons() ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [ BuildNativeScenarioSetupWidget() ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .ToolTipText(FText::FromString(TEXT("Load an existing scenario into OpenTTD's Scenario Editor.")))
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                    PC->OpenNativeFileDialog(1, true);
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Edit Existing Scenario..."))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && PC->IsNativeOpenTTDViewportMode() && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 ? EVisibility::Visible : EVisibility::Collapsed; })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenNativeHeightmapSaveDialog();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Export Heightmap..."))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    PC->SetFinancesWindowVisible(true);
                                    PC->bShowGameMenu = false;
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Finances & Company"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return PC && PC->IsNativeOpenTTDViewportMode()
                                    ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    PC->bShowNativeSubsidyWindow = true;
                                    PC->bShowGameMenu = false;
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Subsidies"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    PC->bShowOptionsWindow = true;
                                    PC->bShowGameMenu = false;
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Options & Settings"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.16f, 0.28f, 0.38f, 1.0f))
                            .HAlign(HAlign_Center)
                            .ToolTipText(FText::FromString(TEXT("Open the official OpenTTD gameplay manual in your web browser.")))
                            .OnClicked_Lambda([]() -> FReply
                            {
                                FPlatformProcess::LaunchURL(TEXT("https://wiki.openttd.org/en/Manual/"), nullptr, nullptr);
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Help & OpenTTD Manual"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return FText::FromString(PC && PC->IsNativeOpenTTDViewportMode()
                                    ? TEXT("Controls: Right-Drag Pan | Middle-Drag Orbit | Wheel Zoom\nF1: Pause | Space: Dismiss news or error")
                                    : TEXT("Controls: Right-Drag Pan | Middle-Drag Orbit | Wheel Zoom\nX: Rotate Depot/Station | A/B: Rail/Road | Q/W/E: Terrain | Spc: Pause"));
                            })
                            .ColorAndOpacity(FLinearColor(0.68f, 0.74f, 0.78f))
                        ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                        [
                            SNew(SButton)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                return WA && WA->IsNativeOpenTTDViewActive() && !WA->IsNativeMainMenu()
                                    ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            .ButtonColorAndOpacity(FLinearColor(0.18f, 0.22f, 0.26f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                if (ATtdPlayerController* PC = OwnerController.Get())
                                {
                                    if (ATtdGameWorldActor* WA = PC->GetWorldActor(); WA && WA->ReturnNativeToMainMenu())
                                        PC->bShowGameMenu = false;
                                }
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Return to Main Menu..."))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 4.0f)
                        [
                            SNew(SButton)
                            .ButtonColorAndOpacity(FLinearColor(0.55f, 0.16f, 0.16f, 1.0f))
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() -> FReply
                            {
                                ShowQuitConfirmation();
                                return FReply::Handled();
                            })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Quit to Desktop"))) ]
                        ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeNewGameSettingsWidget()
{
    TSharedRef<SHorizontalBox> WorldOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameMapX = NativeNewGameMapX > 6 ? NativeNewGameMapX - 1 : 12; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("Width: %u"), 1u << NativeNewGameMapX)); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameMapX = NativeNewGameMapX < 12 ? NativeNewGameMapX + 1 : 6; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("+"))) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameMapY = NativeNewGameMapY > 6 ? NativeNewGameMapY - 1 : 12; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("Height: %u"), 1u << NativeNewGameMapY)); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameMapY = NativeNewGameMapY < 12 ? NativeNewGameMapY + 1 : 6; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("+"))) ] ]
        ;

    TSharedRef<SHorizontalBox> LandscapeOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameLandscape = (NativeNewGameLandscape + 3) % 4; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Temperate"), TEXT("Arctic"), TEXT("Tropic"), TEXT("Toyland") }; return FText::FromString(FString::Printf(TEXT("Climate: %s"), Names[NativeNewGameLandscape])); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameLandscape = (NativeNewGameLandscape + 1) % 4; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Next climate"))) ] ];

    TSharedRef<SHorizontalBox> ClimateCoverageOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton)
            .IsEnabled_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return NativeNewGameLandscape == 1; })
            .OnClicked_Lambda([this]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeNewGameSnowCoverage = NativeNewGameSnowCoverage >= 100 ? 0 : NativeNewGameSnowCoverage + 10; return FReply::Handled(); })
            [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::FromString(FString::Printf(TEXT("Snow coverage: %u%%"), NativeNewGameSnowCoverage)); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).IsEnabled_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return NativeNewGameLandscape == 1; }).MinDesiredWidth(58.0f)
            .Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::AsNumber(NativeNewGameSnowCoverage); })
            .HintText(FText::FromString(TEXT("0–100%")))
            .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString().TrimStartAndEnd(); if (Value.IsNumeric()) NativeNewGameSnowCoverage = static_cast<uint8>(FMath::Clamp(FCString::Atoi(*Value), 0, 100)); }) ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton)
            .IsEnabled_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return NativeNewGameLandscape == 2; })
            .OnClicked_Lambda([this]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeNewGameDesertCoverage = NativeNewGameDesertCoverage >= 100 ? 0 : NativeNewGameDesertCoverage + 10; return FReply::Handled(); })
            [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::FromString(FString::Printf(TEXT("Desert coverage: %u%%"), NativeNewGameDesertCoverage)); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).IsEnabled_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return NativeNewGameLandscape == 2; }).MinDesiredWidth(58.0f)
            .Text_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return FText::AsNumber(NativeNewGameDesertCoverage); })
            .HintText(FText::FromString(TEXT("0–100%")))
            .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString().TrimStartAndEnd(); if (Value.IsNumeric()) NativeNewGameDesertCoverage = static_cast<uint8>(FMath::Clamp(FCString::Atoi(*Value), 0, 100)); }) ];

    TSharedRef<SHorizontalBox> WaterBorderPresetOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton)
            .OnClicked_Lambda([this]() -> FReply
            {
                InitializeNativeNewGameWorldOptions();
                NativeNewGameWaterBorderPreset = (NativeNewGameWaterBorderPreset + 1) % 3;
                if (NativeNewGameWaterBorderPreset == 0) { NativeNewGameWaterBorders = 16; bNativeNewGameFreeformEdges = true; }
                else if (NativeNewGameWaterBorderPreset == 1) { NativeNewGameWaterBorders = 0; bNativeNewGameFreeformEdges = true; }
                else { NativeNewGameWaterBorders = 15; bNativeNewGameFreeformEdges = false; }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]()
                {
                    InitializeNativeNewGameWorldOptions();
                    static const TCHAR* Names[] = { TEXT("Random borders"), TEXT("Manual borders"), TEXT("Infinite water") };
                    return FText::FromString(Names[NativeNewGameWaterBorderPreset]);
                }) ] ];

    TSharedRef<SHorizontalBox> WaterBorderEdges = SNew(SHorizontalBox);
    auto AddWaterBorderEdge = [this, &WaterBorderEdges](const TCHAR* Name, uint8 Bit)
    {
        WaterBorderEdges->AddSlot().AutoWidth().Padding(2.0f)
        [
            SNew(SButton)
            .IsEnabled_Lambda([this]() { InitializeNativeNewGameWorldOptions(); return NativeNewGameWaterBorderPreset == 1; })
            .OnClicked_Lambda([this, Bit]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeNewGameWaterBorders ^= (1u << Bit); return FReply::Handled(); })
            [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this, Name, Bit]()
                {
                    InitializeNativeNewGameWorldOptions();
                    const bool bWater = (NativeNewGameWaterBorders & (1u << Bit)) != 0;
                    return FText::FromString(FString::Printf(TEXT("%s: %s"), Name, bWater ? TEXT("Water") : TEXT("Freeform")));
                }) ]
        ];
    };
    AddWaterBorderEdge(TEXT("NW"), 3);
    AddWaterBorderEdge(TEXT("NE"), 0);
    AddWaterBorderEdge(TEXT("SE"), 1);
    AddWaterBorderEdge(TEXT("SW"), 2);

    TSharedRef<SHorizontalBox> TerrainOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameGenerator = (NativeNewGameGenerator + 1) % 2; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { return FText::FromString(NativeNewGameGenerator ? TEXT("Generator: TerraGenesis") : TEXT("Generator: Original")); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameSmoothness = (NativeNewGameSmoothness + 1) % 4; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Very smooth"), TEXT("Smooth"), TEXT("Rough"), TEXT("Very rough") }; return FText::FromString(FString::Printf(TEXT("Terrain: %s"), Names[NativeNewGameSmoothness])); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameVariety = (NativeNewGameVariety + 1) % 4; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("Variety: %u"), NativeNewGameVariety)); }) ] ];

    TSharedRef<SHorizontalBox> HeightOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameTerrainType = (NativeNewGameTerrainType + 1) % 6; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Very flat"), TEXT("Flat"), TEXT("Hilly"), TEXT("Mountainous"), TEXT("Alpinist"), TEXT("Custom peak") }; return FText::FromString(FString::Printf(TEXT("Max height: %s%s"), Names[NativeNewGameTerrainType], NativeNewGameTerrainType == 5 ? *FString::Printf(TEXT(" (%u)"), NativeNewGameCustomTerrain) : TEXT(""))); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameSeaLakes = (NativeNewGameSeaLakes + 1) % 5; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Very low sea"), TEXT("Low sea"), TEXT("Medium sea"), TEXT("High sea"), TEXT("Custom sea") }; return FText::FromString(FString::Printf(TEXT("Water: %s%s"), Names[NativeNewGameSeaLakes], NativeNewGameSeaLakes == 4 ? *FString::Printf(TEXT(" (%u%%)"), NativeNewGameCustomSeaLevel) : TEXT(""))); }) ] ];

    TSharedRef<SHorizontalBox> DensityOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameTowns = (NativeNewGameTowns + 1) % 5; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Very few towns"), TEXT("Few towns"), TEXT("Normal towns"), TEXT("Many towns") }; return NativeNewGameTowns == 4 ? FText::FromString(FString::Printf(TEXT("Custom towns: %u"), NativeNewGameCustomTowns)) : FText::FromString(Names[NativeNewGameTowns]); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameIndustries = (NativeNewGameIndustries + 1) % 7; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Funded industries"), TEXT("Minimal industries"), TEXT("Very few industries"), TEXT("Few industries"), TEXT("Normal industries"), TEXT("Many industries") }; return NativeNewGameIndustries == 6 ? FText::FromString(FString::Printf(TEXT("Custom industries: %u"), NativeNewGameCustomIndustries)) : FText::FromString(Names[NativeNewGameIndustries]); }) ] ]
        ;

    TSharedRef<SHorizontalBox> EconomyOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameAverageHeight = (NativeNewGameAverageHeight + 1) % 4; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("Height: Auto"), TEXT("Height: Lowlands"), TEXT("Height: Normal"), TEXT("Height: Plateaus") }; return FText::FromString(Names[NativeNewGameAverageHeight]); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { NativeNewGameRivers = (NativeNewGameRivers + 1) % 4; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { static const TCHAR* Names[] = { TEXT("No rivers"), TEXT("Few rivers"), TEXT("Moderate rivers"), TEXT("Many rivers") }; return FText::FromString(Names[NativeNewGameRivers]); }) ] ]
        ;

    TSharedRef<SHorizontalBox> CustomCountOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Visibility_Lambda([this]() { return NativeNewGameTowns == 4 ? EVisibility::Visible : EVisibility::Collapsed; }).MinDesiredWidth(84.0f).Text_Lambda([this]() { return FText::AsNumber(NativeNewGameCustomTowns); }).HintText(FText::FromString(TEXT("Towns 1-5000"))).OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString(); if (Value.IsNumeric()) NativeNewGameCustomTowns = static_cast<uint16>(FMath::Clamp(FCString::Atoi(*Value), 1, 5000)); }) ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Visibility_Lambda([this]() { return NativeNewGameIndustries == 6 ? EVisibility::Visible : EVisibility::Collapsed; }).MinDesiredWidth(96.0f).Text_Lambda([this]() { return FText::AsNumber(NativeNewGameCustomIndustries); }).HintText(FText::FromString(TEXT("Industries 1-64000"))).OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString(); if (Value.IsNumeric()) NativeNewGameCustomIndustries = static_cast<uint16>(FMath::Clamp(FCString::Atoi(*Value), 1, 64000)); }) ];

    TSharedRef<SHorizontalBox> CustomTerrainOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Visibility_Lambda([this]() { return NativeNewGameTerrainType == 5 ? EVisibility::Visible : EVisibility::Collapsed; }).MinDesiredWidth(80.0f).Text_Lambda([this]() { return FText::AsNumber(NativeNewGameCustomTerrain); }).HintText(FText::FromString(TEXT("Peak height 1–255"))).OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString(); if (Value.IsNumeric()) NativeNewGameCustomTerrain = static_cast<uint8>(FMath::Clamp(FCString::Atoi(*Value), 1, 255)); }) ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Visibility_Lambda([this]() { return NativeNewGameSeaLakes == 4 ? EVisibility::Visible : EVisibility::Collapsed; }).MinDesiredWidth(80.0f).Text_Lambda([this]() { return FText::AsNumber(NativeNewGameCustomSeaLevel); }).HintText(FText::FromString(TEXT("Sea % 1–90"))).OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { const FString Value = Text.ToString(); if (Value.IsNumeric()) NativeNewGameCustomSeaLevel = static_cast<uint8>(FMath::Clamp(FCString::Atoi(*Value), 1, 90)); }) ];
    TSharedRef<SHorizontalBox> SeedOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f)
        [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("World seed:"))) ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).MinDesiredWidth(150.0f)
            .Text_Lambda([this]() { return NativeNewGameSeed == MAX_uint32
                ? FText::FromString(TEXT("Random")) : FText::AsNumber(NativeNewGameSeed); })
            .HintText(FText::FromString(TEXT("Random or 0–4294967295")))
            .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
            {
                const FString Value = Text.ToString().TrimStartAndEnd();
                if (Value.IsEmpty() || Value.Equals(TEXT("Random"), ESearchCase::IgnoreCase))
                {
                    NativeNewGameSeed = MAX_uint32;
                }
                else if (Value.IsNumeric())
                {
                    const int64 Parsed = FCString::Atoi64(*Value);
                    if (Parsed >= 0 && static_cast<uint64>(Parsed) <= MAX_uint32)
                        NativeNewGameSeed = static_cast<uint32>(Parsed);
                }
            }) ];
    TSharedRef<SHorizontalBox> StartingYearOptions = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f)
        [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Starting year:"))) ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).MinDesiredWidth(110.0f)
            .Text_Lambda([this]()
            {
                InitializeNativeNewGameWorldOptions();
                return FText::FromString(FString::FromInt(NativeNewGameStartingYear));
            })
            .HintText(FText::FromString(TEXT("0–5000000")))
            .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
            {
                const FString Value = Text.ToString().TrimStartAndEnd();
                if (Value.IsNumeric()) NativeNewGameStartingYear = FMath::Clamp(FCString::Atoi(*Value), 0, 5000000);
            }) ];

    auto GetScriptTitle = [this](bool bGameScript) -> FText
    {
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return FText::FromString(TEXT("OpenTTD unavailable"));
        const FTtdOpenTTDScriptCatalog& Catalog = WA->GetNativeScriptCatalog(bGameScript);
        for (const auto& Record : Catalog.Records)
        {
            if (!Record.selected) continue;
            const int32 NameLength = static_cast<int32>(std::strlen(Record.name));
            FUTF8ToTCHAR Name(Record.name, NameLength);
            return FText::FromString(FString::Printf(TEXT("%s v%d"), *FString(Name.Length(), Name.Get()), Record.version));
        }
        return FText::FromString(bGameScript ? TEXT("No GameScript") : TEXT("Random AI (OpenTTD default)"));
    };
    auto BuildScriptRow = [this, GetScriptTitle](bool bGameScript) -> TSharedRef<SWidget>
    {
        const uint8 Slot = 1; // The first competitor slot; the human occupies slot zero in OpenTTD's new-game setup.
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(1.0f)
            [ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(2.0f)
                [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).AutoWrapText(true).Text_Lambda([GetScriptTitle, bGameScript]() { return FText::FromString(FString::Printf(
                    TEXT("%s: %s"), bGameScript ? TEXT("GameScript") : TEXT("First AI competitor"), *GetScriptTitle(bGameScript).ToString())); }) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this, bGameScript, Slot]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeScriptCatalog(bGameScript, Slot); return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Refresh"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this, bGameScript, Slot]() -> FReply
                    {
                        auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!WA) return FReply::Handled();
                        const auto& Rows = WA->GetNativeScriptCatalog(bGameScript).Records;
                        if (Rows.IsEmpty()) { WA->RequestNativeScriptCatalog(bGameScript, Slot); return FReply::Handled(); }
                        int32 Selected = INDEX_NONE;
                        for (int32 I = 0; I < Rows.Num(); ++I) if (Rows[I].selected) { Selected = I; break; }
                        const auto& Next = Rows[(Selected + 1) % Rows.Num()];
                        const int32 NameLength = static_cast<int32>(std::strlen(Next.name));
                        FUTF8ToTCHAR Name(Next.name, NameLength);
                        WA->SelectNativeScript(bGameScript, Slot, FString(Name.Length(), Name.Get()), Next.version);
                        return FReply::Handled();
                    }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Next installed"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this, bGameScript, Slot]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->SelectNativeScript(bGameScript, Slot, FString(), -1); return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(bGameScript ? TEXT("Disable") : TEXT("Random AI"))) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(1.0f)
            [ SNew(SButton).OnClicked_Lambda([this, bGameScript, Slot]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeScriptSettings(bGameScript, Slot); return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Load script settings"))) ] ];
    };
    TSharedRef<SVerticalBox> ScriptOptions = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[ BuildScriptRow(false) ]
        + SVerticalBox::Slot().AutoHeight()[ BuildScriptRow(true) ];
    TSharedRef<SVerticalBox> ScriptSettingPagers = SNew(SVerticalBox);
    for (int32 Kind = 0; Kind < 2; ++Kind)
    {
        const bool bGameScript = Kind == 1;
        ScriptSettingPagers->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(1.0f)
            [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this, bGameScript]() {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!WA) return FText::GetEmpty();
                const auto& Settings = WA->GetNativeScriptSettings(bGameScript);
                const uint32 First = Settings.TotalCount == 0 ? 0 : Settings.Offset + 1;
                const uint32 Last = Settings.Offset + Settings.Records.Num();
                return FText::FromString(FString::Printf(TEXT("%s settings %u-%u of %u"), bGameScript ? TEXT("GS") : TEXT("AI"), First, Last, Settings.TotalCount));
            }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
            [ SNew(SButton).IsEnabled_Lambda([this, bGameScript]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeScriptSettings(bGameScript).Offset > 0; }).OnClicked_Lambda([this, bGameScript]() -> FReply {
                auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (WA) { const auto& Settings = WA->GetNativeScriptSettings(bGameScript); if (Settings.Offset > 0) WA->RequestNativeScriptSettings(bGameScript, Settings.CompanySlot, Settings.Offset > 16 ? Settings.Offset - 16 : 0, 16); }
                return FReply::Handled();
            }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Prev"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
            [ SNew(SButton).IsEnabled_Lambda([this, bGameScript]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!WA) return false; const auto& Settings = WA->GetNativeScriptSettings(bGameScript); return Settings.Offset + Settings.Records.Num() < Settings.TotalCount; }).OnClicked_Lambda([this, bGameScript]() -> FReply {
                auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (WA) { const auto& Settings = WA->GetNativeScriptSettings(bGameScript); const uint32 NextOffset = Settings.Offset + Settings.Records.Num(); if (NextOffset < Settings.TotalCount) WA->RequestNativeScriptSettings(bGameScript, Settings.CompanySlot, NextOffset, 16); }
                return FReply::Handled();
            }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Next"))) ] ]
        ];
    }
    TSharedRef<SVerticalBox> ScriptSettingRows = SNew(SVerticalBox);
    constexpr int32 ScriptSettingsPageSize = 16;
    for (int32 RowIndex = 0; RowIndex < ScriptSettingsPageSize; ++RowIndex)
    {
        for (int32 Kind = 0; Kind < 2; ++Kind)
        {
            const bool bGameScript = Kind == 1;
            ScriptSettingRows->AddSlot().AutoHeight().Padding(1.0f)
            [ SNew(SHorizontalBox)
                .Visibility_Lambda([this, bGameScript, RowIndex]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeScriptSettings(bGameScript).Records.IsValidIndex(RowIndex) ? EVisibility::Visible : EVisibility::Collapsed; })
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(2.0f)
                [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this, bGameScript, RowIndex]() {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA || !WA->GetNativeScriptSettings(bGameScript).Records.IsValidIndex(RowIndex)) return FText::GetEmpty();
                    const auto& Setting = WA->GetNativeScriptSettings(bGameScript).Records[RowIndex];
                    const int32 Length = static_cast<int32>(std::strlen(Setting.name)); FUTF8ToTCHAR Name(Setting.name, Length);
                    const TCHAR* Access = (Setting.flags & (1u << 2)) != 0 ? TEXT(" [Developer only]") : TEXT("");
                    return FText::FromString(FString::Printf(TEXT("%s: %d%s"), *FString(Name.Length(), Name.Get()), Setting.value, Access));
                }) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).IsEnabled_Lambda([this, bGameScript, RowIndex]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeScriptSettings(bGameScript).Records.IsValidIndex(RowIndex) && (WA->GetNativeScriptSettings(bGameScript).Records[RowIndex].flags & (1u << 2)) == 0; }).OnClicked_Lambda([this, bGameScript, RowIndex]() -> FReply {
                    auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA || !WA->GetNativeScriptSettings(bGameScript).Records.IsValidIndex(RowIndex)) return FReply::Handled();
                    const auto& Setting = WA->GetNativeScriptSettings(bGameScript).Records[RowIndex];
                    const int32 NameLength = static_cast<int32>(std::strlen(Setting.name)); FUTF8ToTCHAR Name(Setting.name, NameLength);
                    WA->SetNativeScriptSetting(bGameScript, bGameScript ? 1 : WA->GetNativeScriptSettings(bGameScript).CompanySlot, FString(Name.Length(), Name.Get()), FMath::Max(Setting.minimum, Setting.value - FMath::Max(1, Setting.step)));
                    return FReply::Handled();
                }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("−"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).IsEnabled_Lambda([this, bGameScript, RowIndex]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeScriptSettings(bGameScript).Records.IsValidIndex(RowIndex) && (WA->GetNativeScriptSettings(bGameScript).Records[RowIndex].flags & (1u << 2)) == 0; }).OnClicked_Lambda([this, bGameScript, RowIndex]() -> FReply {
                    auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!WA || !WA->GetNativeScriptSettings(bGameScript).Records.IsValidIndex(RowIndex)) return FReply::Handled();
                    const auto& Setting = WA->GetNativeScriptSettings(bGameScript).Records[RowIndex];
                    const int32 NameLength = static_cast<int32>(std::strlen(Setting.name)); FUTF8ToTCHAR Name(Setting.name, NameLength);
                    WA->SetNativeScriptSetting(bGameScript, bGameScript ? 1 : WA->GetNativeScriptSettings(bGameScript).CompanySlot, FString(Name.Length(), Name.Get()), FMath::Min(Setting.maximum, Setting.value + FMath::Max(1, Setting.step)));
                    return FReply::Handled();
                }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("+"))) ] ]
            ];
        }
    }
    return SNew(SVerticalBox)
        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Visible : EVisibility::Collapsed; })
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
        [ WorldOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ LandscapeOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ ClimateCoverageOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ WaterBorderPresetOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ WaterBorderEdges ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ TerrainOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ HeightOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ DensityOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ EconomyOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ SeedOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ StartingYearOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Fill).Padding(0.0f, 4.0f)
        [ SNew(SBorder).Padding(4.0f)[ SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("AI and GameScript (OpenTTD installed content)"))) ]
            + SVerticalBox::Slot().AutoHeight()[ ScriptOptions ]
            + SVerticalBox::Slot().AutoHeight()[ ScriptSettingPagers ]
            + SVerticalBox::Slot().AutoHeight()[ ScriptSettingRows ]
        ] ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 2.0f)
        [ CustomCountOptions ]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
        [ CustomTerrainOptions ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeCompanyIdentityEditor()
{
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f)
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Company"))) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
            [ SAssignNew(NativeCompanyNameBox, SEditableTextBox)
                .HintText_Lambda([this]() {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA ? FText::FromString(WA->GetNativeOpenTTDSnapshot().NativeCompanyName) : FText::GetEmpty();
                }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) {
                        if (auto* WA = PC->GetWorldActor(); WA && NativeCompanyNameBox.IsValid()) {
                            WA->RequestNativeRenameCompany(NativeCompanyNameBox->GetText().ToString());
                        }
                    }
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) {
                        if (auto* WA = PC->GetWorldActor()) WA->RequestNativeRenameCompany(FString());
                    }
                    if (NativeCompanyNameBox.IsValid()) NativeCompanyNameBox->SetText(FText::GetEmpty());
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f)
            [ SNew(STextBlock).Text(FText::FromString(TEXT("President"))) ]
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
            [ SAssignNew(NativePresidentNameBox, SEditableTextBox)
                .HintText_Lambda([this]() {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    return WA ? FText::FromString(WA->GetNativeOpenTTDSnapshot().NativePresidentName) : FText::GetEmpty();
                }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) {
                        if (auto* WA = PC->GetWorldActor(); WA && NativePresidentNameBox.IsValid()) {
                            WA->RequestNativeRenamePresident(NativePresidentNameBox->GetText().ToString());
                        }
                    }
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton)
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) {
                        if (auto* WA = PC->GetWorldActor()) WA->RequestNativeRenamePresident(FString());
                    }
                    if (NativePresidentNameBox.IsValid()) NativePresidentNameBox->SetText(FText::GetEmpty());
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ] ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeNewGRFManagerPanel()
{
    auto GetNameText = [this](uint8 Kind, int32 Selection) -> FText
    {
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return FText::FromString(TEXT("OpenTTD is unavailable"));
        const auto& Rows = WA->GetNativeNewGRFs(Kind);
        if (!Rows.IsValidIndex(Selection)) return FText::FromString(Rows.IsEmpty() ? TEXT("Catalog not loaded") : TEXT("No selection"));
        const auto& Row = Rows[Selection];
        const int32 Length = static_cast<int32>(std::strlen(Row.name));
        FUTF8ToTCHAR Name(Row.name, Length);
        return FText::FromString(FString::Printf(TEXT("%d/%d  %s  [%08X]%s"), Selection + 1, Rows.Num(),
            *FString(Name.Length(), Name.Get()), Row.grfid, (Row.flags & (1u << 1)) ? TEXT("  invalid") : TEXT("")));
    };
    auto GetOnlineContentText = [this]() -> FText
    {
        const auto* PC = OwnerController.Get();
        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA) return FText::FromString(TEXT("OpenTTD is unavailable"));
        const uint32 State = WA->GetNativeNewGRFOnlineContentState();
        const auto& Rows = WA->GetNativeNewGRFOnlineContent();
        if (State == Ttd3dBridge::NewGRFContentLoading && Rows.IsEmpty())
            return FText::FromString(TEXT("Contacting OpenTTD BaNaNaS content service..."));
        if (State == Ttd3dBridge::NewGRFContentFailed)
            return FText::FromString(TEXT("Content service request failed. Check the connection and refresh."));
        if (State == Ttd3dBridge::NewGRFContentDownloading)
            return FText::FromString(FString::Printf(TEXT("Downloading %u/%u files | %llu / %llu bytes"),
                WA->GetNativeNewGRFContentDownloadCompletedFiles(), WA->GetNativeNewGRFContentDownloadTotalFiles(),
                static_cast<unsigned long long>(WA->GetNativeNewGRFContentDownloadedBytes()),
                static_cast<unsigned long long>(WA->GetNativeNewGRFContentDownloadTotalBytes())));
        if (State == Ttd3dBridge::NewGRFContentDownloadComplete)
            return FText::FromString(FString::Printf(TEXT("Download complete. %u files installed; refresh installed GRFs to add them to the new-game set."),
                WA->GetNativeNewGRFContentDownloadCompletedFiles()));
        if (!Rows.IsValidIndex(PC->NativeNewGRFOnlineContentSelection))
            return FText::FromString(FString::Printf(TEXT("%u online NewGRFs available. Refresh to update the catalog."),
                WA->GetNativeNewGRFOnlineContentTotalCount()));
        const auto& Row = Rows[PC->NativeNewGRFOnlineContentSelection];
        const int32 NameLength = static_cast<int32>(std::strlen(Row.name));
        const int32 VersionLength = static_cast<int32>(std::strlen(Row.version));
        const int32 DescriptionLength = static_cast<int32>(std::strlen(Row.description));
        FUTF8ToTCHAR Name(Row.name, NameLength);
        FUTF8ToTCHAR Version(Row.version, VersionLength);
        FUTF8ToTCHAR Description(Row.description, DescriptionLength);
        const TCHAR* Status = Row.state == 3 ? TEXT("installed") :
            (Row.state == 1 ? TEXT("selected") : (Row.state == 2 ? TEXT("dependency") :
            (Row.flags & 1u ? TEXT("update available") : TEXT("available"))));
        return FText::FromString(FString::Printf(TEXT("%d/%u  %s  v%s  [%08X]  %s\n%s"),
            PC->NativeNewGRFOnlineContentSelection + 1, WA->GetNativeNewGRFOnlineContentTotalCount(),
            *FString(Name.Length(), Name.Get()), *FString(Version.Length(), Version.Get()), Row.grfid,
            Status, *FString(Description.Length(), Description.Get())));
    };
    return SNew(SBorder)
        .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && PC->bShowNativeNewGRFManager && WA && WA->IsNativeMainMenu() ? EVisibility::Visible : EVisibility::Collapsed; })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.035f, 0.05f, 0.07f, 0.98f))
        .Padding(14.0f)
        [ SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)
            [ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f)[ SNew(STextBlock).Text(FText::FromString(TEXT("NewGRF Manager — New Game Set"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 18)) ]
                + SHorizontalBox::Slot().AutoWidth()[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeNewGRFManager = false; return FReply::Handled(); })[ SNew(STextBlock).Text(FText::FromString(TEXT("Close"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return FText::FromString(WA ? TEXT("Changes are staged in OpenTTD. Apply updates the new-game set; existing games are unchanged.") : TEXT("OpenTTD disconnected.")); }) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Active New Game Set"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 14)) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text_Lambda([GetNameText, this]() { const auto* PC = OwnerController.Get(); return GetNameText(0, PC ? PC->NativeNewGRFActiveSelection : 0); }).AutoWrapText(true) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeNewGRFActiveSelection = FMath::Max(0, PC->NativeNewGRFActiveSelection - 1); PC->NativeNewGRFParameterSelection = 0; if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFParameters(PC->NativeNewGRFActiveSelection); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Previous"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { if (auto* WA = PC->GetWorldActor()) PC->NativeNewGRFActiveSelection = FMath::Clamp(PC->NativeNewGRFActiveSelection + 1, 0, FMath::Max(0, WA->GetNativeNewGRFs(0).Num() - 1)); PC->NativeNewGRFParameterSelection = 0; if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFParameters(PC->NativeNewGRFActiveSelection); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFParameters(PC->NativeNewGRFActiveSelection); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Load Parameters"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFCatalog(0); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh Active"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeNewGRFActiveSelection < (PC->GetWorldActor() ? PC->GetWorldActor()->GetNativeNewGRFs(0).Num() : 0); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->ModifyNativeNewGRFs(1, PC->NativeNewGRFActiveSelection); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Remove"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA) return FText::FromString(TEXT("Parameters unavailable"));
                    const auto& Params = WA->GetNativeNewGRFParameters();
                    if (Params.IsEmpty()) return FText::FromString(TEXT("Select an active GRF and load its parameters."));
                    const int32 Index = FMath::Clamp(PC->NativeNewGRFParameterSelection, 0, Params.Num() - 1);
                    const auto& P = Params[Index];
                    const int32 Length = static_cast<int32>(std::strlen(P.name));
                    FUTF8ToTCHAR Name(P.name, Length);
                    const FString Label = Length > 0 ? FString(Name.Length(), Name.Get()) : FString::Printf(TEXT("Parameter %d"), P.index + 1);
                    return FText::FromString(FString::Printf(TEXT("%s: %u (default %u, range %u–%u)%s"), *Label, P.value, P.default_value, P.minimum, P.maximum, P.type == 1 ? TEXT(" [Boolean]") : TEXT("")));
                }).AutoWrapText(true).ToolTipText_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || !WA->GetNativeNewGRFParameters().IsValidIndex(PC->NativeNewGRFParameterSelection)) return FText::GetEmpty();
                    const auto& P = WA->GetNativeNewGRFParameters()[PC->NativeNewGRFParameterSelection];
                    const int32 Length = static_cast<int32>(std::strlen(P.description));
                    if (Length == 0) return FText::GetEmpty();
                    FUTF8ToTCHAR Description(P.description, Length);
                    return FText::FromString(FString(Description.Length(), Description.Get()));
                }) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SEditableTextBox)
                .MinDesiredWidth(140.0f)
                .Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && WA->GetNativeNewGRFParameters().IsValidIndex(PC->NativeNewGRFParameterSelection) ? FText::AsNumber(WA->GetNativeNewGRFParameters()[PC->NativeNewGRFParameterSelection].value) : FText::GetEmpty(); })
                .HintText(FText::FromString(TEXT("Enter parameter value")))
                .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
                {
                    const FString Input = Text.ToString().TrimStartAndEnd();
                    if (!Input.IsNumeric()) return;
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor())
                    {
                        const auto& Params = WA->GetNativeNewGRFParameters();
                        if (!Params.IsValidIndex(PC->NativeNewGRFParameterSelection)) return;
                        const auto& P = Params[PC->NativeNewGRFParameterSelection];
                        const uint32 Value = static_cast<uint32>(FMath::Clamp<int64>(FCString::Atoi64(*Input), P.minimum, P.maximum));
                        WA->ModifyNativeNewGRFParameter(PC->NativeNewGRFActiveSelection, P.index, Value);
                    }
                }) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeNewGRFParameterSelection = FMath::Max(0, PC->NativeNewGRFParameterSelection - 1); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Previous Parameter"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { const auto* WA = PC->GetWorldActor(); PC->NativeNewGRFParameterSelection = FMath::Clamp(PC->NativeNewGRFParameterSelection + 1, 0, FMath::Max(0, WA ? WA->GetNativeNewGRFParameters().Num() - 1 : 0)); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Next Parameter"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && WA->GetNativeNewGRFParameters().IsValidIndex(PC->NativeNewGRFParameterSelection); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const auto& P = WA->GetNativeNewGRFParameters()[PC->NativeNewGRFParameterSelection]; const uint32 Next = P.type == 1 ? (P.value == 0 ? 1u : 0u) : (P.value > P.minimum ? P.value - 1u : P.minimum); WA->ModifyNativeNewGRFParameter(PC->NativeNewGRFActiveSelection, P.index, Next); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("− / Toggle"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && WA->GetNativeNewGRFParameters().IsValidIndex(PC->NativeNewGRFParameterSelection); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const auto& P = WA->GetNativeNewGRFParameters()[PC->NativeNewGRFParameterSelection]; const uint32 Next = P.type == 1 ? (P.value == 0 ? 1u : 0u) : (P.value < P.maximum ? P.value + 1u : P.maximum); WA->ModifyNativeNewGRFParameter(PC->NativeNewGRFActiveSelection, P.index, Next); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("+ / Toggle"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SHorizontalBox)
                .Visibility_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && !WA->NativeNewGRFUsesAction14Parameters() ? EVisibility::Visible : EVisibility::Collapsed; })
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton)
                    .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && !WA->NativeNewGRFUsesAction14Parameters() && WA->GetNativeNewGRFParameters().Num() < 128; })
                    .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->ModifyNativeNewGRFs(7, PC->NativeNewGRFActiveSelection); return FReply::Handled(); })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Add Legacy Parameter"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton)
                    .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return PC && WA && !WA->NativeNewGRFUsesAction14Parameters() && !WA->GetNativeNewGRFParameters().IsEmpty(); })
                    .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->ModifyNativeNewGRFs(8, PC->NativeNewGRFActiveSelection); return FReply::Handled(); })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Remove Last Parameter"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Installed NewGRFs"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 14)) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text_Lambda([GetNameText, this]() { const auto* PC = OwnerController.Get(); return GetNameText(1, PC ? PC->NativeNewGRFInstalledSelection : 0); }).AutoWrapText(true) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeNewGRFInstalledSelection = FMath::Max(0, PC->NativeNewGRFInstalledSelection - 1); if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFCatalog(1); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Previous"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { ++PC->NativeNewGRFInstalledSelection; if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFCatalog(1); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFCatalog(1); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh Installed"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); if (!PC) return false; const auto& Rows = PC->GetWorldActor() ? PC->GetWorldActor()->GetNativeNewGRFs(1) : TArray<Ttd3dBridge::NewGRFRecord>(); return Rows.IsValidIndex(PC->NativeNewGRFInstalledSelection) && !(Rows[PC->NativeNewGRFInstalledSelection].flags & (1u << 1)); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const auto& Rows = WA->GetNativeNewGRFs(1); if (Rows.IsValidIndex(PC->NativeNewGRFInstalledSelection)) WA->ModifyNativeNewGRFs(0, static_cast<int32>(Rows[PC->NativeNewGRFInstalledSelection].catalog_index)); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Add to Set"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight().Padding(4.0f)[ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->ModifyNativeNewGRFs(2, PC->NativeNewGRFActiveSelection); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Move Up"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->ModifyNativeNewGRFs(3, PC->NativeNewGRFActiveSelection); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Move Down"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->ModifyNativeNewGRFs(4, 0); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Apply to New Games"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { WA->ModifyNativeNewGRFs(5, 0); WA->RequestNativeNewGRFCatalog(0); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Discard"))) ] ] ]
            + SVerticalBox::Slot().AutoHeight().Padding(6.0f, 8.0f, 2.0f, 2.0f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Online NewGRF Content"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 14)) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(STextBlock).Text_Lambda(GetOnlineContentText).AutoWrapText(true) ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeNewGRFOnlineContentSelection = FMath::Max(0, PC->NativeNewGRFOnlineContentSelection - 1); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Previous Content"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { const auto* WA = PC->GetWorldActor(); PC->NativeNewGRFOnlineContentSelection = FMath::Clamp(PC->NativeNewGRFOnlineContentSelection + 1, 0, FMath::Max(0, WA ? WA->GetNativeNewGRFOnlineContent().Num() - 1 : 0)); } return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Next Content"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeNewGRFContentRefresh(); return FReply::Handled(); } )[ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh Online"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton)
                    .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const auto& Rows = WA ? WA->GetNativeNewGRFOnlineContent() : TArray<Ttd3dBridge::NewGRFContentRecord>(); return PC && Rows.IsValidIndex(PC->NativeNewGRFOnlineContentSelection) && Rows[PC->NativeNewGRFOnlineContentSelection].state <= 2; })
                    .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) { const auto& Rows = WA->GetNativeNewGRFOnlineContent(); if (Rows.IsValidIndex(PC->NativeNewGRFOnlineContentSelection)) { const auto& Row = Rows[PC->NativeNewGRFOnlineContentSelection]; const bool bSelected = Row.state != 1 && Row.state != 2; WA->SetNativeNewGRFContentSelected(Row.content_id, bSelected); } } return FReply::Handled(); })
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const auto& Rows = WA ? WA->GetNativeNewGRFOnlineContent() : TArray<Ttd3dBridge::NewGRFContentRecord>(); if (!PC || !Rows.IsValidIndex(PC->NativeNewGRFOnlineContentSelection)) return FText::FromString(TEXT("Select for Download")); const uint32 State = Rows[PC->NativeNewGRFOnlineContentSelection].state; return FText::FromString((State == 1 || State == 2) ? TEXT("Remove Selection") : TEXT("Select for Download")); }) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton)
                    .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!WA) return false; for (const auto& Row : WA->GetNativeNewGRFOnlineContent()) if (Row.state == 1) return true; return false; })
                    .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->DownloadNativeNewGRFContent(); return FReply::Handled(); })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Download Selected"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[ SNew(SButton)
                    .IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeNewGRFOnlineContentState() == Ttd3dBridge::NewGRFContentDownloading; })
                    .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->CancelNativeNewGRFContentDownload(); return FReply::Handled(); })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Cancel Download"))) ] ] ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeAirportPicker()
{
    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            return WA && WA->IsNativeOpenTTDViewActive() && PC->GetToolMode() == ETtdToolMode::BuildAirport
                ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.08f, 0.12f, 0.18f, 0.96f))
        .Padding(10.0f)
        [ SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA) return FText::FromString(TEXT("Loading OpenTTD airport types..."));
                    const auto* Airport = WA->GetNativeOpenTTDSnapshot().Airports.FindByPredicate(
                        [PC](const auto& Entry) { return Entry.type == PC->SelectedNativeAirportType; });
                    if (!Airport) return FText::FromString(TEXT("No airport types available in this game"));
                    const int32 NameLength = static_cast<int32>(std::strlen(Airport->name));
                    FUTF8ToTCHAR Name(Airport->name, NameLength);
                    const TCHAR* Availability = (Airport->flags & 0x02) != 0 ? TEXT("available") : TEXT("currently unavailable");
                    return FText::FromString(FString::Printf(TEXT("%s | %ux%u | %u layouts | %s"),
                        *FString(Name.Length(), Name.Get()), Airport->size_x, Airport->size_y,
                        Airport->layout_count, Availability));
                }) ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
            [ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().Airports.Num() > 1; })
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (PC && WA)
                        {
                            const auto& Airports = WA->GetNativeOpenTTDSnapshot().Airports;
                            int32 Index = Airports.IndexOfByPredicate([PC](const auto& Entry) { return Entry.type == PC->SelectedNativeAirportType; });
                            if (Index == INDEX_NONE) Index = 0;
                            else Index = (Index + Airports.Num() - 1) % Airports.Num();
                            if (Airports.IsValidIndex(Index)) PC->SelectedNativeAirportType = Airports[Index].type;
                            PC->SelectedNativeAirportLayout = 0;
                        }
                        return FReply::Handled();
                    }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Previous type"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; return WA && WA->GetNativeOpenTTDSnapshot().Airports.Num() > 1; })
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (PC && WA)
                        {
                            const auto& Airports = WA->GetNativeOpenTTDSnapshot().Airports;
                            int32 Index = Airports.IndexOfByPredicate([PC](const auto& Entry) { return Entry.type == PC->SelectedNativeAirportType; });
                            if (Index == INDEX_NONE) Index = 0;
                            else Index = (Index + 1) % Airports.Num();
                            if (Airports.IsValidIndex(Index)) PC->SelectedNativeAirportType = Airports[Index].type;
                            PC->SelectedNativeAirportLayout = 0;
                        }
                        return FReply::Handled();
                    }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next type"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                [ SNew(SButton).IsEnabled_Lambda([this]()
                    {
                        const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!PC || !WA) return false;
                        const auto* Airport = WA->GetNativeOpenTTDSnapshot().Airports.FindByPredicate([PC](const auto& Entry) { return Entry.type == PC->SelectedNativeAirportType; });
                        return Airport && Airport->layout_count > 1;
                    })
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (PC && WA)
                        {
                            const auto* Airport = WA->GetNativeOpenTTDSnapshot().Airports.FindByPredicate([PC](const auto& Entry) { return Entry.type == PC->SelectedNativeAirportType; });
                            if (Airport && Airport->layout_count > 0) PC->SelectedNativeAirportLayout = (PC->SelectedNativeAirportLayout + 1) % Airport->layout_count;
                        }
                        return FReply::Handled();
                    }) [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!PC || !WA) return FText::FromString(TEXT("Layout")); const auto* Airport = WA->GetNativeOpenTTDSnapshot().Airports.FindByPredicate([PC](const auto& Entry) { return Entry.type == PC->SelectedNativeAirportType; }); return FText::FromString(Airport && Airport->layout_count ? FString::Printf(TEXT("Layout %u/%u"), PC->SelectedNativeAirportLayout + 1, Airport->layout_count) : TEXT("Layout unavailable")); }) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f, 3.0f, 2.0f, 0.0f)
            [ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(TEXT("Click a clear site to place"))) ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeRailTypePicker()
{
    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (!PC || !WA || !WA->IsNativeOpenTTDViewActive()) return EVisibility::Collapsed;
            const ETtdToolMode Mode = PC->GetToolMode();
            const bool bRailTool = Mode == ETtdToolMode::RailNS || Mode == ETtdToolMode::RailNE ||
                Mode == ETtdToolMode::RailEW || Mode == ETtdToolMode::RailNW || Mode == ETtdToolMode::RailLeft ||
                Mode == ETtdToolMode::RailRight || Mode == ETtdToolMode::AutoRail || Mode == ETtdToolMode::Depot ||
                Mode == ETtdToolMode::Station || Mode == ETtdToolMode::Waypoint || Mode == ETtdToolMode::TunnelRail ||
                Mode == ETtdToolMode::BridgeRail || Mode == ETtdToolMode::ConvertRail;
            return bRailTool ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.08f, 0.12f, 0.18f, 0.96f))
        .Padding(10.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(4.0f)
            [ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA) return FText::FromString(TEXT("Rail type unavailable"));
                    const auto& Types = WA->GetNativeOpenTTDSnapshot().RailTypes;
                    const uint8 EffectiveType = WA->GetNativeRailTypeForBuild(PC->SelectedNativeRailType);
                    const auto* Type = Types.FindByPredicate([EffectiveType](const auto& Entry)
                        { return Entry.type == EffectiveType && (Entry.flags & 0x02) != 0; });
                    if (!Type) return FText::FromString(TEXT("No rail types available"));
                    const int32 Length = static_cast<int32>(std::strlen(Type->name));
                    FUTF8ToTCHAR Name(Type->name, Length);
                    return FText::FromString(FString::Printf(TEXT("Rail type: %s"), *FString(Name.Length(), Name.Get())));
                }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4.0f)
            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                {
                    auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (PC && WA)
                    {
                        TArray<uint8> Available;
                        for (const auto& Entry : WA->GetNativeOpenTTDSnapshot().RailTypes)
                            if ((Entry.flags & 0x02) != 0) Available.Add(Entry.type);
                        int32 Index = Available.IndexOfByKey(PC->SelectedNativeRailType);
                        Index = Available.IsEmpty() ? INDEX_NONE : (Index + 1 + Available.Num()) % Available.Num();
                        if (Available.IsValidIndex(Index)) PC->SelectedNativeRailType = Available[Index];
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeRoadTypePicker()
{
    return SNew(SBorder)
        .Visibility_Lambda([this]()
        {
            const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (!PC || !WA || !WA->IsNativeOpenTTDViewActive()) return EVisibility::Collapsed;
            const ETtdToolMode M = PC->GetToolMode();
            const bool bRoadTool = M == ETtdToolMode::BuildRoad || M == ETtdToolMode::RoadDepot || M == ETtdToolMode::BusStop || M == ETtdToolMode::TruckStop || M == ETtdToolMode::TunnelRoad || M == ETtdToolMode::BridgeRoad || M == ETtdToolMode::ConvertRoad;
            return bRoadTool ? EVisibility::Visible : EVisibility::Collapsed;
        })
        .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
        .BorderBackgroundColor(FLinearColor(0.08f, 0.12f, 0.18f, 0.96f)).Padding(10.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(4.0f)
            [ SNew(STextBlock).Text_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA) return FText::FromString(TEXT("Road type unavailable"));
                    const auto& Types = WA->GetNativeOpenTTDSnapshot().RoadTypes;
                    const uint8 Id = WA->GetNativeRoadTypeForBuild(PC->SelectedNativeRoadType);
                    const auto* Type = Types.FindByPredicate([Id](const auto& E) { return E.type == Id && (E.flags & 2) != 0; });
                    if (!Type) return FText::FromString(TEXT("No road types available"));
                    FUTF8ToTCHAR N(Type->name, static_cast<int32>(std::strlen(Type->name)));
                    return FText::FromString(FString::Printf(TEXT("Road type: %s%s"), (Type->flags & 4) ? TEXT("Tram / ") : TEXT(""), *FString(N.Length(), N.Get())));
                }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4.0f)
            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                {
                    auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (PC && WA)
                    {
                        TArray<uint8> A; for (const auto& E : WA->GetNativeOpenTTDSnapshot().RoadTypes) if ((E.flags & 2) != 0) A.Add(E.type);
                        int32 I = A.IndexOfByKey(PC->SelectedNativeRoadType); I = A.IsEmpty() ? INDEX_NONE : (I + 1 + A.Num()) % A.Num();
                        if (A.IsValidIndex(I)) PC->SelectedNativeRoadType = A[I];
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeAircraftOrdersWidget()
{
    TSharedRef<SVerticalBox> OrderRows = SNew(SVerticalBox);
    constexpr int32 OrdersPerPage = 8;
    for (int32 Row = 0; Row < OrdersPerPage; ++Row)
    {
        OrderRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [ SNew(SButton)
            .Visibility_Lambda([this, Row]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!PC || !WA || PC->OpenAircraftId < 0) return EVisibility::Collapsed;
                const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                    [PC](const auto& Entry) { return Entry.id == static_cast<uint32>(PC->OpenAircraftId); });
                return Detail && NativeAircraftOrderPage * OrdersPerPage + Row < Detail->manual_order_count
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ButtonColorAndOpacity_Lambda([this, Row]()
            {
                const auto* PC = OwnerController.Get();
                return PC && PC->SelectedNativeOrderIndex == NativeAircraftOrderPage * OrdersPerPage + Row
                    ? FLinearColor(0.20f, 0.33f, 0.48f, 1.0f) : FLinearColor::White;
            })
            .OnClicked_Lambda([this, Row]() -> FReply
            {
                if (auto* PC = OwnerController.Get()) PC->SelectedNativeOrderIndex = NativeAircraftOrderPage * OrdersPerPage + Row;
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text_Lambda([this, Row]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!PC || !WA || PC->OpenAircraftId < 0) return FText::GetEmpty();
                const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
                const int32 OrderIndex = NativeAircraftOrderPage * OrdersPerPage + Row;
                const auto* Order = Snapshot.VehicleOrders.FindByPredicate([PC, OrderIndex](const auto& Entry)
                {
                    return Entry.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && Entry.order_index == OrderIndex;
                });
                if (!Order) return FText::FromString(FString::Printf(TEXT("%d. Order data unavailable"), OrderIndex + 1));
                FString Destination = FString::Printf(TEXT("Destination #%u"), Order->destination);
                if (const auto* Station = Snapshot.Entities.FindByPredicate([Order](const auto& Entry)
                    { return Entry.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station) && Entry.id == Order->destination; }))
                {
                    const int32 NameLength = static_cast<int32>(std::strlen(Station->name));
                    FUTF8ToTCHAR Name(Station->name, NameLength);
                    Destination = FString(Name.Length(), Name.Get());
                }
                const TCHAR* TypeName = Order->order_type == 1 ? TEXT("Airport") :
                    Order->order_type == 2 ? TEXT("Depot") : Order->order_type == 6 ? TEXT("Waypoint") :
                    Order->order_type == 7 ? TEXT("Conditional") : TEXT("Order");
                const TCHAR* LoadName = Order->load_type == 2 ? TEXT("Full load") : Order->load_type == 3 ? TEXT("Any full load") : Order->load_type == 4 ? TEXT("No loading") : TEXT("Load if possible");
                const TCHAR* UnloadName = Order->unload_type == 1 ? TEXT("Unload all") : Order->unload_type == 2 ? TEXT("Transfer") : Order->unload_type == 4 ? TEXT("Do not unload") : TEXT("Unload if accepted");
                const uint32 UnitTicks = Snapshot.TimetableMode == 0 ? 74u : Snapshot.TimetableMode == 1 ? 37u : 1u;
                const TCHAR* UnitName = Snapshot.TimetableMode == 0 ? TEXT("days") : Snapshot.TimetableMode == 1 ? TEXT("seconds") : TEXT("ticks");
                const FString Timetable = (Order->flags & 0x03) != 0
                    ? FString::Printf(TEXT(" | timetable %u/%u %s"), Order->wait_time / UnitTicks, Order->travel_time / UnitTicks, UnitName) : FString();
                FString Refit;
                if ((Order->flags & 0x08) != 0) Refit = TEXT(" | auto refit");
                else if ((Order->flags & 0x04) != 0)
                {
                    FString CargoName = FString::Printf(TEXT("cargo %u"), Order->refit_cargo);
                    if (const auto* Cargo = Snapshot.Cargos.FindByPredicate([Order](const auto& Entry) { return Entry.cargo_type == Order->refit_cargo; }))
                    {
                        const int32 CargoNameLength = static_cast<int32>(std::strlen(Cargo->name));
                        FUTF8ToTCHAR CargoNameUtf8(Cargo->name, CargoNameLength);
                        CargoName = FString(CargoNameUtf8.Length(), CargoNameUtf8.Get());
                    }
                    Refit = FString::Printf(TEXT(" | refit %s"), *CargoName);
                }
                const FString Handling = Order->order_type == 1 ? FString::Printf(TEXT(" | %s | %s"), LoadName, UnloadName) : FString();
                return FText::FromString(FString::Printf(TEXT("%s%d. %s: %s%s%s%s"),
                    PC->SelectedNativeOrderIndex == OrderIndex ? TEXT("> ") : TEXT(""),
                    OrderIndex + 1, TypeName, *Destination, *Timetable, *Refit, *Handling));
            }) ]
        ];
    }

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
        [ SNew(STextBlock).Text_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!PC || !WA || PC->OpenAircraftId < 0) return FText::FromString(TEXT("Select an aircraft to view its orders."));
                const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                    [PC](const auto& Entry) { return Entry.id == static_cast<uint32>(PC->OpenAircraftId); });
                return FText::FromString(FString::Printf(TEXT("Native aircraft orders (%u manual)"), Detail ? Detail->manual_order_count : 0));
            }) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ BuildNativeSkipOrderControls(3) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ BuildNativeBulkTimetableControls(3) ]
        + SVerticalBox::Slot().AutoHeight().MaxHeight(150.0f)
        [ SNew(SScrollBox) + SScrollBox::Slot()[ OrderRows ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
            [ SAssignNew(NativeAircraftTimetableBox, SEditableTextBox)
                .HintText_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const uint8 Mode = WA ? WA->GetNativeOpenTTDSnapshot().TimetableMode : 0;
                    return FText::FromString(Mode == 0 ? TEXT("Time value in days") : Mode == 1 ? TEXT("Time value in seconds") : TEXT("Time value in ticks"));
                }) ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return O && (O->order_type == 1 || O->order_type == 7);
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0 && NativeAircraftTimetableBox.IsValid())
                    {
                        const FString Input = NativeAircraftTimetableBox->GetText().ToString().TrimStartAndEnd();
                        const int32 Value = FCString::Atoi(*Input);
                        if (Input.IsNumeric() && Value >= 0 && Value <= UINT16_MAX)
                            WA->RequestNativeChangeVehicleTimetable(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, 0, static_cast<uint16>(Value));
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Set wait"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return O && O->order_type != 7;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0 && NativeAircraftTimetableBox.IsValid())
                    {
                        const FString Input = NativeAircraftTimetableBox->GetText().ToString().TrimStartAndEnd();
                        const int32 Value = FCString::Atoi(*Input);
                        if (Input.IsNumeric() && Value >= 0 && Value <= UINT16_MAX)
                            WA->RequestNativeChangeVehicleTimetable(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, 1, static_cast<uint16>(Value));
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Set travel"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return Order && Order->order_type == 1;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                    {
                        const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                        if (Order && Order->order_type == 1)
                        {
                            const uint8 LoadTypes[] = {0, 2, 3, 4};
                            int32 Index = 0; while (Index < 3 && LoadTypes[Index] != Order->load_type) ++Index;
                            WA->RequestNativeModifyVehicleOrder(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, 3, LoadTypes[(Index + 1) % 4]);
                        }
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Cycle load rule"))) ] ]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return Order && Order->order_type == 1;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                    {
                        const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                        if (Order && Order->order_type == 1)
                        {
                            const uint8 UnloadTypes[] = {0, 1, 2, 4};
                            int32 Index = 0; while (Index < 3 && UnloadTypes[Index] != Order->unload_type) ++Index;
                            WA->RequestNativeModifyVehicleOrder(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, 2, UnloadTypes[(Index + 1) % 4]);
                        }
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Cycle unload rule"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0 || GetNativeRefitCargoOptions(3).IsEmpty()) return false;
                    const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return Order && (Order->order_type == 1 || Order->order_type == 2) && Order->load_type != 4;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                    {
                        const auto Options = GetNativeRefitCargoOptions(3);
                        if (!Options.IsEmpty()) WA->RequestNativeSetVehicleOrderRefit(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, Options[FMath::Clamp(NativeRefitCargoOption, 0, Options.Num() - 1)].cargo_type);
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Set order refit to selected cargo"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return Order && Order->order_type == 1 && Order->load_type != 4;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                        WA->RequestNativeSetVehicleOrderRefit(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, 0xFD);
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Auto refit at station"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([PC](const auto& X) { return X.vehicle_id == static_cast<uint32>(PC->OpenAircraftId) && X.order_index == PC->SelectedNativeOrderIndex; });
                    return Order && (Order->order_type == 1 || Order->order_type == 2) && Order->load_type != 4;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                        WA->RequestNativeSetVehicleOrderRefit(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, 0xFE);
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear order refit"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return NativeAircraftOrderPage > 0; })
                .OnClicked_Lambda([this]() -> FReply { NativeAircraftOrderPage = FMath::Max(0, NativeAircraftOrderPage - 1); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Previous orders"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); });
                    return D && (NativeAircraftOrderPage + 1) * OrdersPerPage < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply { ++NativeAircraftOrderPage; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Next orders"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0 || PC->SelectedNativeOrderIndex <= 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); });
                    return D && PC->SelectedNativeOrderIndex < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0 && PC->SelectedNativeOrderIndex > 0)
                    {
                        WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex - 1);
                        --PC->SelectedNativeOrderIndex;
                        NativeAircraftOrderPage = PC->SelectedNativeOrderIndex / OrdersPerPage;
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Move earlier"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); });
                    return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                    {
                        WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex + 1);
                        ++PC->SelectedNativeOrderIndex;
                        NativeAircraftOrderPage = PC->SelectedNativeOrderIndex / OrdersPerPage;
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Move later"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); });
                    return D && PC->SelectedNativeOrderIndex < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                    {
                        WA->RequestNativeDeleteVehicleOrder(static_cast<uint32>(PC->OpenAircraftId), PC->SelectedNativeOrderIndex);
                        PC->SelectedNativeOrderIndex = FMath::Max(0, PC->SelectedNativeOrderIndex - 1);
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Delete selected"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]()
                {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenAircraftId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenAircraftId); });
                    return D && D->manual_order_count > 0;
                })
                .OnClicked_Lambda([this]() -> FReply
                {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenAircraftId >= 0)
                    {
                        WA->RequestNativeVehicleClearOrders(static_cast<uint32>(PC->OpenAircraftId));
                        PC->SelectedNativeOrderIndex = 0;
                        NativeAircraftOrderPage = 0;
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Clear all"))) ] ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeEntityDirectoryWidget()
{
    TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    for (int32 Row = 0; Row < 16; ++Row)
    {
        Rows->AddSlot().AutoHeight().Padding(1.0f)
        [
            SNew(SButton)
            .ButtonColorAndOpacity_Lambda([this, Row]()
            {
                const auto* PC = OwnerController.Get();
                const auto* Entity = GetNativeEntityDirectoryEntry(Row);
                return PC && Entity && PC->SelectedNativeEntityKind == Entity->kind && PC->SelectedNativeEntityId == Entity->id
                    ? FLinearColor(0.12f, 0.35f, 0.42f, 1.0f) : FLinearColor::White;
            })
            .OnClicked(this, &STtdHudWidget::NavigateNativeEntityDirectoryRow, Row)
            [ SNew(STextBlock).Text(this, &STtdHudWidget::GetNativeEntityDirectoryRowText, Row) ]
        ];
    }
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeEntityDirectoryVisibility)
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.035f, 0.055f, 0.075f, 0.97f)).Padding(12.0f)
        [
            SNew(SBox).WidthOverride(540.0f).HeightOverride(660.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [ MakeTtdFramedHeader(ETtdHudIcon::Directory, TEXT("DIRECTORY — TOWNS, INDUSTRIES & STATIONS"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeEntityDirectory = false; return FReply::Handled(); })) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeEntityDirectoryKind = 0; PC->NativeEntityDirectoryPage = 0; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("All"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeEntityDirectoryKind = 3; PC->NativeEntityDirectoryPage = 0; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Towns"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeEntityDirectoryKind = 2; PC->NativeEntityDirectoryPage = 0; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Industries"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) { PC->NativeEntityDirectoryKind = 1; PC->NativeEntityDirectoryPage = 0; } return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Stations"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeEntityDirectorySortMode = (PC->NativeEntityDirectorySortMode + 1) % 2; return FReply::Handled(); }) [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeEntityDirectorySortMode ? TEXT("Sort: size") : TEXT("Sort: name")); }) ] ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                [ SAssignNew(NativeEntityDirectorySearchBox, SEditableTextBox).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC ? PC->NativeEntityDirectorySearch : FString()); }).HintText(FText::FromString(TEXT("Search names"))).OnTextChanged_Lambda([this](const FText& Text) { if (auto* PC = OwnerController.Get()) { PC->NativeEntityDirectorySearch = Text.ToString(); PC->NativeEntityDirectoryPage = 0; } }) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; if (!WA) return FText::FromString(TEXT("OpenTTD is unavailable")); if (!WA->IsNativeEntityDirectoryComplete()) return FText::FromString(TEXT("Loading map-wide OpenTTD directory...")); return FText::FromString(FString::Printf(TEXT("%d matching entities - click a row to navigate"), GetNativeEntityDirectoryFilteredCount())); }) ]
                + SVerticalBox::Slot().FillHeight(1.0f)
                [
                    SNew(SBorder)
                    .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                    .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                    .Padding(FMargin(6.0f, 4.0f))
                    [ SNew(SScrollBox) + SScrollBox::Slot()[ Rows ] ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                [
                    SNew(SBorder)
                    .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                    .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                    .Padding(FMargin(8.0f, 4.0f))
                    [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f)).ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f)).Text(this, &STtdHudWidget::GetNativeEntityDirectoryDetailsText).AutoWrapText(true) ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            return PC && PC->SelectedNativeEntityId != UINT32_MAX &&
                                (PC->SelectedNativeEntityKind == 1 || PC->SelectedNativeEntityKind == 2 || PC->SelectedNativeEntityKind == 3 || PC->SelectedNativeEntityKind == 4);
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                if (PC->SelectedNativeEntityKind == 3 && PC->SelectedNativeEntityId != UINT32_MAX)
                                {
                                    PC->bShowNativeTownAuthoritySection = false;
                                    PC->OpenNativeTownDetail(PC->SelectedNativeEntityId, true);
                                }
                                else if (PC->SelectedNativeEntityKind == 2 && PC->SelectedNativeEntityId != UINT32_MAX)
                                {
                                    PC->OpenNativeIndustryDetail(PC->SelectedNativeEntityId, true);
                                }
                                else if (PC->SelectedNativeEntityKind == 1 && PC->SelectedNativeEntityId != UINT32_MAX)
                                {
                                    PC->CloseNativeTownDetail();
                                    PC->OpenNativeIndustryId = -1;
                                    PC->OpenStationId = static_cast<int32>(PC->SelectedNativeEntityId);
                                }
                                else if (PC->SelectedNativeEntityKind == 4 && PC->SelectedNativeEntityId != UINT32_MAX)
                                {
                                    PC->OpenNativeWaypointDetail(PC->SelectedNativeEntityId, true);
                                }
                            }
                            return FReply::Handled();
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                if (PC && PC->SelectedNativeEntityKind == 3) return FText::FromString(TEXT("Open Town Details"));
                                if (PC && PC->SelectedNativeEntityKind == 2) return FText::FromString(TEXT("Open Industry Details"));
                                if (PC && PC->SelectedNativeEntityKind == 1) return FText::FromString(TEXT("Open Station Details"));
                                if (PC && PC->SelectedNativeEntityKind == 4) return FText::FromString(TEXT("Open Waypoint"));
                                return FText::FromString(TEXT("Open Details"));
                            })
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                    [
                        SNew(SButton)
                        .Visibility_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            return PC && PC->SelectedNativeEntityKind == 3 && PC->SelectedNativeEntityId != UINT32_MAX
                                ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                if (PC->SelectedNativeEntityKind == 3 && PC->SelectedNativeEntityId != UINT32_MAX)
                                {
                                    PC->bShowNativeTownAuthoritySection = true;
                                    PC->OpenNativeTownDetail(PC->SelectedNativeEntityId, true);
                                }
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Local Authority"))) ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && PC->NativeEntityDirectoryPage > 0; }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeEntityDirectoryPage = FMath::Max(0, PC->NativeEntityDirectoryPage - 1); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Previous"))) ] ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(FString::Printf(TEXT("Page %d"), PC ? PC->NativeEntityDirectoryPage + 1 : 1)); }) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).IsEnabled_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC && (PC->NativeEntityDirectoryPage + 1) * 16 < GetNativeEntityDirectoryFilteredCount(); }).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) ++PC->NativeEntityDirectoryPage; return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next"))) ] ]
                    + SHorizontalBox::Slot().FillWidth(1.0f) [ SNew(SSpacer) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f) [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeEntityDirectory(); return FReply::Handled(); }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh"))) ] ]
                ]
            ]
        ];
}
FText STtdHudWidget::GetShipWindowText() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->OpenShipId < 0) return FText::FromString(TEXT("Select a ship above to manage it."));
    const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
    const uint32 ShipId = static_cast<uint32>(PC->OpenShipId);
    const auto* Vehicle = Snapshot.Vehicles.FindByPredicate([ShipId](const auto& Entry)
    {
        return Entry.id == ShipId && Entry.vehicle_type == 2;
    });
    const auto* Detail = Snapshot.VehicleDetails.FindByPredicate([ShipId](const auto& Entry)
    {
        return Entry.id == ShipId;
    });
    const FString ShipName = LookupNativeVehicleDisplayName(Snapshot, ShipId, TEXT("Ship"));
    const FString ModelName = Vehicle ? LookupNativeEngineDisplayName(Snapshot, Vehicle->engine_id) : TEXT("Ship");
    const uint32 RelPct = Detail ? ttd3d::presentation::NativeReliabilityToPercent(Detail->reliability) : 0u;
    const uint32 AgeYr = Detail ? (Detail->age_days / 365u) : 0u;
    const int64 Profit = Detail ? Detail->profit_this_year : 0;
    TArray<const Ttd3dBridge::VehicleOrderRecord*> Orders;
    for (const auto& Order : Snapshot.VehicleOrders)
    {
        if (Order.vehicle_id == ShipId) Orders.Add(&Order);
    }
    Orders.Sort([](const auto& A, const auto& B) { return A.order_index < B.order_index; });
    FString Text = FString::Printf(
        TEXT("%s — %s\nSpeed: %s (max %s) · Rel: %u%% · Age: %uy · Profit: $%lld"),
        *ShipName, *ModelName,
        Vehicle ? *TtdNativeSpeedText(Vehicle->display_speed_text) : TEXT("--"),
        Detail ? *TtdNativeSpeedText(Detail->display_max_speed_text) : TEXT("--"),
        RelPct, AgeYr, Profit);
    if (Orders.IsEmpty()) Text += TEXT("\n(No orders)");
    for (const auto* Order : Orders)
    {
        FString Target = FString::Printf(TEXT("%s #%u"), Order->order_type == 1 ? TEXT("Dock") : (Order->order_type == 6 ? TEXT("Buoy") : TEXT("Order")), Order->destination);
        if (Order->order_type == 1 || Order->order_type == 6)
        {
            const uint8 ExpectedKind = Order->order_type == 1
                ? static_cast<uint8>(Ttd3dBridge::EntityKind::Station)
                : static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint);
            if (const auto* Ent = Snapshot.Entities.FindByPredicate([Order, ExpectedKind](const auto& E) { return E.kind == ExpectedKind && E.id == Order->destination; }))
            {
                if (Ent->name[0] != '\0') Target = FString(UTF8_TO_TCHAR(Ent->name));
            }
        }
        Text += FString::Printf(TEXT("\n%s%u. %s%s"),
            Order->order_index == PC->SelectedNativeOrderIndex ? TEXT("> ") : TEXT("  "),
            Order->order_index + 1, *Target,
            Detail && Order->order_index == Detail->current_order_index ? TEXT("  [CURRENT]") : TEXT(""));
    }
    if (Snapshot.bVehicleOrdersTruncated) Text += TEXT("\nOrder data truncated");
    return FText::FromString(Text);
}

TArray<Ttd3dBridge::RefitOptionRecord> STtdHudWidget::GetNativeRefitCargoOptions(uint8 VehicleType) const
{
	TArray<Ttd3dBridge::RefitOptionRecord> Options;
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA) return Options;
    const int32 VehicleId = VehicleType == 0 ? PC->OpenTrainId : VehicleType == 1 ? PC->OpenRoadVehId : VehicleType == 2 ? PC->OpenShipId : PC->OpenAircraftId;
    if (VehicleId < 0) return Options;
	return WA->GetNativeRefitOptions(static_cast<uint32>(VehicleId));
}

FText STtdHudWidget::GetNativeRefitCargoText(uint8 VehicleType) const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::FromString(TEXT("No refit cargo"));
	const TArray<Ttd3dBridge::RefitOptionRecord> Options = GetNativeRefitCargoOptions(VehicleType);
    if (Options.IsEmpty()) return FText::FromString(TEXT("No refit options"));
	const auto& Option = Options[FMath::Clamp(NativeRefitCargoOption, 0, Options.Num() - 1)];
	const uint8 CargoType = Option.cargo_type;
    const auto* Cargo = WA->GetNativeOpenTTDSnapshot().Cargos.FindByPredicate([CargoType](const auto& Entry)
    {
        return Entry.cargo_type == CargoType;
    });
    if (!Cargo) return FText::FromString(TEXT("Refit cargo"));
    const int32 NameLength = static_cast<int32>(std::strlen(Cargo->name));
    FUTF8ToTCHAR Name(Cargo->name, NameLength);
    const FString CargoName(Name.Length(), Name.Get());
	const FString SubtypeText = Option.subtype == UINT8_MAX ? TEXT("Keep current subtype") : UTF8_TO_TCHAR(Option.subtype_name);
	return FText::FromString(FString::Printf(TEXT("Refit: %s — %s (capacity %u, cost %lld)"), *CargoName, *SubtypeText, Option.capacity, Option.cost));
}

bool STtdHudWidget::CanNativeRefitVehicle(uint8 VehicleType) const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || GetNativeRefitCargoOptions(VehicleType).IsEmpty()) return false;
    const int32 VehicleId = VehicleType == 0 ? PC->OpenTrainId : VehicleType == 1 ? PC->OpenRoadVehId : VehicleType == 2 ? PC->OpenShipId : PC->OpenAircraftId;
    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([VehicleId](const auto& Entry)
    {
        return VehicleId >= 0 && Entry.id == static_cast<uint32>(VehicleId);
    });
    return Detail && (Detail->state_flags & 0x10) != 0;
}

void STtdHudWidget::CycleNativeRefitCargo(uint8 VehicleType)
{
	const TArray<Ttd3dBridge::RefitOptionRecord> Options = GetNativeRefitCargoOptions(VehicleType);
    if (Options.Num() > 1) NativeRefitCargoOption = (NativeRefitCargoOption + 1) % Options.Num();
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeRefitWidget(uint8 VehicleType)
{
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, VehicleType]() { return GetNativeRefitCargoOptions(VehicleType).Num() > 1; })
            .OnClicked_Lambda([this, VehicleType]() -> FReply { CycleNativeRefitCargo(VehicleType); return FReply::Handled(); })
            [ SNew(STextBlock).Text_Lambda([this, VehicleType]() { return GetNativeRefitCargoText(VehicleType); }) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, VehicleType]() { return CanNativeRefitVehicle(VehicleType); })
            .OnClicked_Lambda([this, VehicleType]() -> FReply {
                auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr;
                if (!PC || !WA) return FReply::Handled();
                const int32 VehicleId = VehicleType == 0 ? PC->OpenTrainId : VehicleType == 1 ? PC->OpenRoadVehId : VehicleType == 2 ? PC->OpenShipId : PC->OpenAircraftId;
				const TArray<Ttd3dBridge::RefitOptionRecord> Options = GetNativeRefitCargoOptions(VehicleType);
                if (VehicleId >= 0 && !Options.IsEmpty())
				{
					const auto& Option = Options[FMath::Clamp(NativeRefitCargoOption, 0, Options.Num() - 1)];
					WA->RequestNativeRefitVehicle(static_cast<uint32>(VehicleId), Option.cargo_type, Option.subtype);
				}
                return FReply::Handled();
            }) [ SNew(STextBlock).Text(FText::FromString(VehicleType == 3 ? TEXT("Refit in hangar") : TEXT("Refit in depot"))) ] ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeBulkTimetableControls(uint8 VehicleType)
{
    auto GetVehicleId = [this, VehicleType]() -> int32
    {
        const auto* PC = OwnerController.Get();
        if (!PC) return -1;
        switch (VehicleType)
        {
        case 0: return PC->OpenTrainId;
        case 1: return PC->OpenRoadVehId;
        case 2: return PC->OpenShipId;
        default: return PC->OpenAircraftId;
        }
    };
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SAssignNew(NativeBulkTimetableBoxes[VehicleType], SEditableTextBox)
            .HintText_Lambda([this]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const uint8 Mode = WA ? WA->GetNativeOpenTTDSnapshot().TimetableMode : 0;
                return FText::FromString(Mode == 0 ? TEXT("Timetable value in days") : Mode == 1 ? TEXT("Timetable value in seconds") : TEXT("Timetable value in ticks"));
            }) ]
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const int32 VehicleId = GetVehicleId();
                    if (!PC || !WA || VehicleId < 0) return false;
                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                    return Detail && Detail->manual_order_count > 0;
                })
                .OnClicked_Lambda([this, GetVehicleId, VehicleType]() -> FReply
                {
                    const int32 VehicleId = GetVehicleId();
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0 && NativeBulkTimetableBoxes[VehicleType].IsValid())
                    {
                        const FString Input = NativeBulkTimetableBoxes[VehicleType]->GetText().ToString().TrimStartAndEnd();
                        const int32 Value = FCString::Atoi(*Input);
                        if (Input.IsNumeric() && Value >= 0 && Value <= UINT16_MAX)
                            WA->RequestNativeBulkChangeVehicleTimetable(static_cast<uint32>(VehicleId), 0, static_cast<uint16>(Value));
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Set all waits"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const int32 VehicleId = GetVehicleId();
                    if (!PC || !WA || VehicleId < 0) return false;
                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                    return Detail && Detail->manual_order_count > 0;
                })
                .OnClicked_Lambda([this, GetVehicleId, VehicleType]() -> FReply
                {
                    const int32 VehicleId = GetVehicleId();
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0 && NativeBulkTimetableBoxes[VehicleType].IsValid())
                    {
                        const FString Input = NativeBulkTimetableBoxes[VehicleType]->GetText().ToString().TrimStartAndEnd();
                        const int32 Value = FCString::Atoi(*Input);
                        if (Input.IsNumeric() && Value >= 0 && Value <= UINT16_MAX)
                            WA->RequestNativeBulkChangeVehicleTimetable(static_cast<uint32>(VehicleId), 1, static_cast<uint16>(Value));
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Set all travel"))) ] ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().VAlign(VAlign_Center).Padding(4.0f, 0.0f)
            [ SNew(SCheckBox)
                .IsChecked_Lambda([this, VehicleType]() { return bNativeAutofillPreserveWait[VehicleType] ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([this, VehicleType](ECheckBoxState State) { bNativeAutofillPreserveWait[VehicleType] = State == ECheckBoxState::Checked; })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Preserve wait times"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton)
                .IsEnabled_Lambda([this, GetVehicleId]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const int32 VehicleId = GetVehicleId();
                    if (!PC || !WA || VehicleId < 0) return false;
                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                    return Detail && Detail->manual_order_count > 0;
                })
                .OnClicked_Lambda([this, GetVehicleId, VehicleType]() -> FReply
                {
                    const int32 VehicleId = GetVehicleId();
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0)
                    {
                        const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                            [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                        const bool bAutofillActive = Detail && (Detail->state_flags & 0x40) != 0;
                        WA->RequestNativeSetVehicleTimetableAutofill(static_cast<uint32>(VehicleId), !bAutofillActive,
                            !bAutofillActive && bNativeAutofillPreserveWait[VehicleType]);
                    }
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text_Lambda([this, GetVehicleId]()
                    {
                        const auto* PC = OwnerController.Get();
                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const int32 VehicleId = GetVehicleId();
                        const auto* Detail = WA && VehicleId >= 0 ? WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                            [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); }) : nullptr;
                        return FText::FromString(Detail && (Detail->state_flags & 0x40) != 0 ? TEXT("Stop autofill") : TEXT("Start autofill"));
                    }) ] ]
            + SWrapBox::Slot().VAlign(VAlign_Center).Padding(4.0f, 0.0f)
            [ SNew(SCheckBox)
                .IsChecked_Lambda([this, VehicleType]() { return bNativeOnTimeApplyToGroup[VehicleType] ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([this, VehicleType](ECheckBoxState State) { bNativeOnTimeApplyToGroup[VehicleType] = State == ECheckBoxState::Checked; })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Shared vehicles"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton)
                .IsEnabled_Lambda([this, GetVehicleId]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const int32 VehicleId = GetVehicleId();
                    if (!PC || !WA || VehicleId < 0) return false;
                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                    return Detail && (Detail->state_flags & 0x80) != 0;
                })
                .OnClicked_Lambda([this, GetVehicleId, VehicleType]() -> FReply
                {
                    const int32 VehicleId = GetVehicleId();
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0)
                        WA->RequestNativeSetVehicleOnTime(static_cast<uint32>(VehicleId), bNativeOnTimeApplyToGroup[VehicleType]);
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Set on time"))) ] ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)
            [ SAssignNew(NativeTimetableStartDateBoxes[VehicleType], SEditableTextBox)
                .HintText(FText::FromString(TEXT("YYYY-MM-DD"))) ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton)
                .IsEnabled_Lambda([this, GetVehicleId]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const int32 VehicleId = GetVehicleId();
                    if (!PC || !WA || VehicleId < 0) return false;
                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                    return Detail && Detail->manual_order_count > 0;
                })
                .OnClicked_Lambda([this, GetVehicleId, VehicleType]() -> FReply
                {
                    const int32 VehicleId = GetVehicleId();
                    int32 Year = 0;
                    uint8 Month = 0, Day = 0;
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && VehicleId >= 0 &&
                        NativeTimetableStartDateBoxes[VehicleType].IsValid() &&
                        ParseTimetableDate(NativeTimetableStartDateBoxes[VehicleType]->GetText().ToString(), Year, Month, Day))
                    {
                        WA->RequestNativeSetTimetableStart(static_cast<uint32>(VehicleId), Year, Month, Day,
                            bNativeOnTimeApplyToGroup[VehicleType]);
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Set start date"))) ] ]
            + SWrapBox::Slot().VAlign(VAlign_Center).Padding(4.0f, 0.0f)
            [ SNew(STextBlock).Text_Lambda([this, GetVehicleId]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const int32 VehicleId = GetVehicleId();
                    const auto* Detail = WA && VehicleId >= 0 ? WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); }) : nullptr;
                    return Detail && Detail->timetable_start_year >= 0
                        ? FText::FromString(FString::Printf(TEXT("Native start: %d-%02u-%02u"), Detail->timetable_start_year,
                            Detail->timetable_start_month + 1, Detail->timetable_start_day))
                        : FText::FromString(TEXT("Native start: not set"));
                }) ]
        ]
        ;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeSkipOrderControls(uint8 VehicleType)
{
    auto GetVehicleId = [this, VehicleType]() -> int32
    {
        const auto* PC = OwnerController.Get();
        if (!PC) return -1;
        switch (VehicleType)
        {
        case 0: return PC->OpenTrainId;
        case 1: return PC->OpenRoadVehId;
        case 2: return PC->OpenShipId;
        default: return PC->OpenAircraftId;
        }
    };

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [ SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId();
                if (!PC || !WA || VehicleId < 0) return false;
                const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                    [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                return Detail && Detail->manual_order_count > 1 &&
                    Detail->current_order_index < Detail->manual_order_count;
            })
            .OnClicked_Lambda([this, GetVehicleId]() -> FReply
            {
                const auto* PC = OwnerController.Get();
                auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId();
                if (PC && WA && VehicleId >= 0)
                {
                    const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                        [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                    if (Detail && Detail->manual_order_count > 1)
                    {
                        const uint16 NextOrder = static_cast<uint16>((Detail->current_order_index + 1) % Detail->manual_order_count);
                        WA->RequestNativeSkipToVehicleOrder(static_cast<uint32>(VehicleId), NextOrder);
                    }
                }
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Skip to next order"))) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId();
                if (!PC || !WA || VehicleId < 0 || PC->SelectedNativeOrderIndex < 0) return false;
                const auto* Detail = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate(
                    [VehicleId](const auto& Entry) { return Entry.id == static_cast<uint32>(VehicleId); });
                return Detail && Detail->manual_order_count > 1 &&
                    PC->SelectedNativeOrderIndex < Detail->manual_order_count &&
                    PC->SelectedNativeOrderIndex != Detail->current_order_index;
            })
            .OnClicked_Lambda([this, GetVehicleId]() -> FReply
            {
                const auto* PC = OwnerController.Get();
                auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId();
                if (PC && WA && VehicleId >= 0 && PC->SelectedNativeOrderIndex >= 0)
                    WA->RequestNativeSkipToVehicleOrder(static_cast<uint32>(VehicleId), static_cast<uint16>(PC->SelectedNativeOrderIndex));
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(TEXT("Skip to selected order"))) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [
            SNew(SButton)
            .ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(bShowNativeAdvancedOrderControls); })
            .ToolTipText(FText::FromString(TEXT("Show or hide Conditional and Nearest-Depot order builders")))
            .OnClicked_Lambda([this]() -> FReply { bShowNativeAdvancedOrderControls = !bShowNativeAdvancedOrderControls; return FReply::Handled(); })
            [
                SNew(STextBlock).Text_Lambda([this]()
                {
                    return FText::FromString(bShowNativeAdvancedOrderControls ? TEXT("Advanced Orders ▴") : TEXT("Advanced Orders ▾"));
                })
            ]
        ] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 0.0f)
        [
            SNew(SBorder)
            .Visibility_Lambda([this, GetVehicleId]()
            {
                if (bShowNativeAdvancedOrderControls) return EVisibility::Visible;
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId();
                if (!PC || !WA || VehicleId < 0) return EVisibility::Collapsed;
                const auto* SelOrder = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate(
                    [VehicleId, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(VehicleId) && E.order_index == PC->SelectedNativeOrderIndex; });
                return (SelOrder && (SelOrder->order_type == 7 || SelOrder->order_type == 2))
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
            .BorderBackgroundColor(FLinearColor(0.04f, 0.06f, 0.10f, 0.90f))
            .Padding(FMargin(6.0f, 4.0f))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 1.0f)
                [ BuildNativeConditionalOrderControls(VehicleType) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                [ BuildNativeDepotOrderControls(VehicleType) ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeConditionalOrderControls(uint8 VehicleType)
{
    auto GetVehicleId = [this, VehicleType]() -> int32
    {
        const auto* PC = OwnerController.Get();
        if (!PC) return -1;
        switch (VehicleType)
        {
        case 0: return PC->OpenTrainId;
        case 1: return PC->OpenRoadVehId;
        case 2: return PC->OpenShipId;
        default: return PC->OpenAircraftId;
        }
    };
    return SNew(SVerticalBox)
      + SVerticalBox::Slot().AutoHeight()
      [ SNew(SWrapBox).UseAllottedSize(true)
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(STextBlock).Text_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId();
                if (!WA || VehicleId < 0) return FText::FromString(TEXT("Select a conditional order"));
                const auto* Order = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate(
                    [VehicleId, PC](const auto& Entry) { return Entry.vehicle_id == static_cast<uint32>(VehicleId) && Entry.order_index == PC->SelectedNativeOrderIndex && Entry.order_type == 7; });
                if (!Order) return FText::FromString(TEXT("Conditional: select a conditional order"));
                static const TCHAR* Variables[] = { TEXT("Load %"), TEXT("Reliability"), TEXT("Max speed"), TEXT("Age"), TEXT("Service"), TEXT("Always"), TEXT("Lifetime"), TEXT("Max reliability"), TEXT("Reverse" ) };
                static const TCHAR* Comparators[] = { TEXT("="), TEXT("≠"), TEXT("<"), TEXT("≤"), TEXT(">"), TEXT("≥"), TEXT("true"), TEXT("false") };
                return FText::FromString(FString::Printf(TEXT("If %s %s %u, skip to order %u"),
                    Variables[FMath::Min<uint8>(Order->condition_variable, 8)],
                    Comparators[FMath::Min<uint8>(Order->condition_comparator, 7)],
                    Order->condition_value, Order->condition_skip_to_order + 1));
            }) ]
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 VehicleId = GetVehicleId(); if (!WA || VehicleId < 0) return false;
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([VehicleId, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(VehicleId) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; }); return O != nullptr;
            }).OnClicked_Lambda([this, GetVehicleId, VehicleType]() -> FReply
            {
                auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; }))
                {
                    const uint8 NextVariable = static_cast<uint8>((O->condition_variable + 1) % (VehicleType == 0 ? 9 : 8));
                    // OpenTTD's ModifyOrder command normalizes comparator/value when
                    // the condition variable changes; keep that authoritative behavior.
                    WA->RequestNativeModifyVehicleOrder(Id, O->order_index, 5, NextVariable);
                }
                return FReply::Handled();
            }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next condition"))) ] ]
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return false; const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; }); return O && O->condition_variable != 5;
            }).OnClicked_Lambda([this, GetVehicleId]() -> FReply
            {
                const auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; }))
                {
                    const uint16 Next = O->condition_variable == 4 || O->condition_variable == 8 ? (O->condition_comparator == 6 ? 7 : 6) : static_cast<uint16>((O->condition_comparator + 1) % 6);
                    WA->RequestNativeModifyVehicleOrder(Id, O->order_index, 6, Next);
                }
                return FReply::Handled();
            }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next comparator"))) ] ]
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(SEditableTextBox).MinDesiredWidth(68.0f)
            .Text_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return FText::GetEmpty();
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; });
                return O ? FText::AsNumber(O->condition_value) : FText::GetEmpty();
            })
            .HintText(FText::FromString(TEXT("Value")))
            .IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return false;
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; });
                return O && O->condition_variable != 4 && O->condition_variable != 5 && O->condition_variable != 8;
            })
            .OnTextCommitted_Lambda([this, GetVehicleId](const FText& Text, ETextCommit::Type)
            {
                const FString Value = Text.ToString();
                if (!Value.IsNumeric()) return;
                const auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; }))
                {
                    const int32 ParsedValue = FCString::Atoi(*Value);
                    if (ParsedValue >= 0 && ParsedValue <= UINT16_MAX)
                        WA->RequestNativeModifyVehicleOrder(Id, O->order_index, 7, static_cast<uint16>(ParsedValue));
                    else
                        WA->SetToast(TEXT("Condition value must be between 0 and 65535."));
                }
            }) ] ]
      + SVerticalBox::Slot().AutoHeight()
      [ SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([Id](const auto& E) { return E.id == static_cast<uint32>(Id); }); return D && D->manual_order_count < UINT8_MAX;
            }).OnClicked_Lambda([this, GetVehicleId]() -> FReply
            {
                auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([Id](const auto& E) { return E.id == static_cast<uint32>(Id); }))
                {
                    PC->SelectedNativeOrderIndex = D->manual_order_count;
                    WA->RequestNativeConditionalOrder(static_cast<uint32>(Id), static_cast<uint8>(D->manual_order_count));
                }
                return FReply::Handled();
            }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Add conditional order"))) ] ]
        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
        [ SNew(SEditableTextBox).MinDesiredWidth(88.0f)
            .Text_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return FText::GetEmpty();
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; });
                return O ? FText::AsNumber(static_cast<int32>(O->condition_skip_to_order) + 1) : FText::GetEmpty();
            })
            .HintText(FText::FromString(TEXT("Skip to #")))
            .IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return false;
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 7; });
                const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([Id](const auto& E) { return E.id == static_cast<uint32>(Id); });
                return O && D && D->manual_order_count > 0;
            })
            .OnTextCommitted_Lambda([this, GetVehicleId](const FText& Text, ETextCommit::Type)
            {
                const FString Value = Text.ToString();
                if (!Value.IsNumeric()) return;
                const int32 Target = FCString::Atoi(*Value);
                const auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([Id](const auto& E) { return E.id == static_cast<uint32>(Id); }))
                {
                    if (Target >= 1 && Target <= static_cast<int32>(UINT16_MAX) + 1)
                        WA->RequestNativeModifyVehicleOrder(Id, static_cast<uint8>(PC->SelectedNativeOrderIndex), 8, static_cast<uint16>(Target - 1));
                    else
                        WA->SetToast(TEXT("Conditional skip target must be a positive order number."));
                }
            }) ]
      ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeDepotOrderControls(uint8 VehicleType)
{
    auto GetVehicleId = [this, VehicleType]() -> int32
    {
        const auto* PC = OwnerController.Get();
        if (!PC) return -1;
        switch (VehicleType)
        {
        case 0: return PC->OpenTrainId;
        case 1: return PC->OpenRoadVehId;
        case 2: return PC->OpenShipId;
        default: return PC->OpenAircraftId;
        }
    };
    return SNew(SWrapBox).UseAllottedSize(true)
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(STextBlock).Text_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const int32 Id = GetVehicleId();
                if (!PC || !WA || Id < 0) return FText::FromString(TEXT("Select a depot order"));
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate(
                    [Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 2; });
                if (!O) return FText::FromString(TEXT("Depot: select a nearest-depot order"));
                const TCHAR* Action = (O->depot_order_type & 1) != 0 ? TEXT("Service if needed")
                    : (O->depot_action_type & 1) != 0 ? TEXT("Stop in depot")
                    : (O->depot_action_type & 4) != 0 ? TEXT("Unbunch") : TEXT("Always go");
                return FText::FromString(FString::Printf(TEXT("Nearest depot / hangar: %s"), Action));
            }) ]
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!PC || !WA || Id < 0) return false;
                const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 2; });
                return O != nullptr;
            }).OnClicked_Lambda([this, GetVehicleId]() -> FReply
            {
                const auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* O = WA->GetNativeOpenTTDSnapshot().VehicleOrders.FindByPredicate([Id, PC](const auto& E) { return E.vehicle_id == static_cast<uint32>(Id) && E.order_index == PC->SelectedNativeOrderIndex && E.order_type == 2; }))
                {
                    const uint8 Current = (O->depot_order_type & 1) != 0 ? 1 : (O->depot_action_type & 1) != 0 ? 2 : (O->depot_action_type & 4) != 0 ? 3 : 0;
                    WA->RequestNativeModifyVehicleOrder(Id, O->order_index, 4, static_cast<uint16>((Current + 1) % 4));
                }
                return FReply::Handled();
            }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Next depot action"))) ] ]
        + SWrapBox::Slot().Padding(2.0f)
        [ SNew(SButton).IsEnabled_Lambda([this, GetVehicleId]()
            {
                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (!WA || Id < 0) return false; const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([Id](const auto& E) { return E.id == static_cast<uint32>(Id); }); return D && D->manual_order_count < UINT8_MAX;
            }).OnClicked_Lambda([this, GetVehicleId]() -> FReply
            {
                auto* PC = OwnerController.Get(); auto* WA = PC ? PC->GetWorldActor() : nullptr; const int32 Id = GetVehicleId();
                if (PC && WA && Id >= 0) if (const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([Id](const auto& E) { return E.id == static_cast<uint32>(Id); }))
                {
                    PC->SelectedNativeOrderIndex = D->manual_order_count;
                    WA->RequestNativeNearestDepotOrder(static_cast<uint32>(Id), static_cast<uint8>(D->manual_order_count));
                }
                return FReply::Handled();
            }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Add nearest depot"))) ] ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeShipOrdersWidget()
{
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
        [
            SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
            .BorderBackgroundColor(FLinearColor(0.03f, 0.05f, 0.08f, 0.94f))
            .Padding(FMargin(8.0f, 6.0f))
            [
                SNew(STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Mono", 8.5f))
                .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                .AutoWrapText(true)
                .Text(this, &STtdHudWidget::GetShipWindowText)
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ BuildNativeSkipOrderControls(2) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ BuildNativeBulkTimetableControls(2) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ BuildNativeOrderModifierControls(2) ]
        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
        [ SNew(SWrapBox).UseAllottedSize(true)
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() { return OwnerController.IsValid() && OwnerController->SelectedNativeOrderIndex > 0; })
                .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->SelectedNativeOrderIndex = FMath::Max(0, PC->SelectedNativeOrderIndex - 1); return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Previous order"))) ] ]
            + SWrapBox::Slot().Padding(2.0f).VAlign(VAlign_Center)
            [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(FString::Printf(TEXT("Selected order: %d"), PC ? PC->SelectedNativeOrderIndex + 1 : 1)); }) ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenShipId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenShipId); });
                    return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) ++PC->SelectedNativeOrderIndex; return FReply::Handled(); })
                [ SNew(STextBlock).Text(FText::FromString(TEXT("Next order"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenShipId < 0 || PC->SelectedNativeOrderIndex <= 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenShipId); });
                    return D && PC->SelectedNativeOrderIndex < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0 && PC->SelectedNativeOrderIndex > 0) {
                        WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenShipId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex - 1);
                        --PC->SelectedNativeOrderIndex;
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Move earlier"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenShipId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenShipId); });
                    return D && PC->SelectedNativeOrderIndex + 1 < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0) {
                        WA->RequestNativeMoveVehicleOrder(static_cast<uint32>(PC->OpenShipId), PC->SelectedNativeOrderIndex, PC->SelectedNativeOrderIndex + 1);
                        ++PC->SelectedNativeOrderIndex;
                    }
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Move later"))) ] ]
            + SWrapBox::Slot().Padding(2.0f)
            [ SNew(SButton).IsEnabled_Lambda([this]() {
                    const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenShipId < 0) return false;
                    const auto* D = WA->GetNativeOpenTTDSnapshot().VehicleDetails.FindByPredicate([PC](const auto& X) { return X.id == static_cast<uint32>(PC->OpenShipId); });
                    return D && PC->SelectedNativeOrderIndex < D->manual_order_count;
                })
                .OnClicked_Lambda([this]() -> FReply {
                    if (auto* PC = OwnerController.Get()) if (auto* WA = PC->GetWorldActor(); WA && PC->OpenShipId >= 0)
                        WA->RequestNativeDeleteVehicleOrder(static_cast<uint32>(PC->OpenShipId), PC->SelectedNativeOrderIndex);
                    return FReply::Handled();
                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Delete order"))) ] ]
        ]
        ;
}

TSharedRef<SWidget> STtdHudWidget::BuildStationWindow(bool bNative)
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBorder)
        .Visibility_Lambda([this, bNative]()
        {
            return bNative ? GetNativeStationWindowVisibility() : GetStationWindowVisibility();
        })
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
        .Padding(1.0f)
        [
            SNew(SBorder)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f))
            .Padding(FMargin(10.0f, 8.0f))
            [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                [ SNew(STtdIconGlyph).Icon(ETtdHudIcon::Station).Size(18.0f) ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11)).ColorAndOpacity(FLinearColor(0.84f, 0.92f, 1.0f)).Text(FText::FromString(TEXT("STATION"))) ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(FLinearColor(0.45f, 0.18f, 0.20f, 1.0f))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (ATtdPlayerController* PC = OwnerController.Get()) PC->OpenStationId = -1;
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("×"))) ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
            [
                SNew(SBorder)
                .BorderImage(WhiteBrush)
                .BorderBackgroundColor(FLinearColor(0.03f, 0.05f, 0.08f, 0.94f))
                .Padding(FMargin(8.0f, 6.0f))
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
                    .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                    .Text(this, &STtdHudWidget::GetStationWindowText)
                    .WrapTextAt(440.0f)
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
            [
                SNew(SHorizontalBox)
                .Visibility_Lambda([this, bNative]()
                {
                    if (!bNative) return EVisibility::Collapsed;
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenStationId < 0) return EVisibility::Collapsed;
                    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                    if (!Snap.bCompanyValid) return EVisibility::Collapsed;
                    const uint32 StId = static_cast<uint32>(PC->OpenStationId);
                    const auto MatchSt = [StId](const auto& E) { return E.kind == 1 && E.id == StId; };
                    const auto* St = Snap.Entities.FindByPredicate(MatchSt);
                    if (!St) St = WA->GetNativeEntityDirectory().FindByPredicate(MatchSt);
                    return (!St || St->owner == Snap.LocalCompany) ? EVisibility::Visible : EVisibility::Collapsed;
                })
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
                [ SAssignNew(NativeStationNameBox, SEditableTextBox).HintText(FText::FromString(TEXT("Station name (empty resets)"))) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Rename this station")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                            if (auto* WA = PC->GetWorldActor(); WA && PC->OpenStationId >= 0 && NativeStationNameBox.IsValid())
                                WA->RequestNativeRenameStation(static_cast<uint32>(PC->OpenStationId), NativeStationNameBox->GetText().ToString());
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Rename"))) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Reset this station to its default name")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                            if (auto* WA = PC->GetWorldActor(); WA && PC->OpenStationId >= 0)
                                WA->RequestNativeRenameStation(static_cast<uint32>(PC->OpenStationId), FString());
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Reset"))) ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
            [
                SNew(SWrapBox)
                .UseAllottedSize(true)
                .Visibility_Lambda([this, bNative]()
                {
                    if (!bNative) return EVisibility::Collapsed;
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    if (!PC || !WA || PC->OpenStationId < 0) return EVisibility::Collapsed;
                    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                    if (!Snap.bCompanyValid) return EVisibility::Collapsed;
                    const bool bOwnedAirport = Snap.Tiles.ContainsByPredicate([PC, &Snap](const Ttd3dBridge::TileRecord& Tile)
                    {
                        return Tile.entity_id == static_cast<uint32>(PC->OpenStationId) &&
                            ttd3d::presentation::IsTileMatchingSelectedDepot(Tile, 3) &&
                            Tile.owner == Snap.LocalCompany;
                    });
                    return bOwnedAirport ? EVisibility::Visible : EVisibility::Collapsed;
                })
                + SWrapBox::Slot().Padding(2.0f)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity(FLinearColor(0.18f, 0.44f, 0.68f, 1.0f))
                    .ToolTipText(FText::FromString(TEXT("Inspect this airport's hangar to buy and manage aircraft")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        auto* PC = OwnerController.Get();
                        auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (PC && WA && PC->OpenStationId >= 0)
                        {
                            const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                            if (const auto* Tile = Snap.Tiles.FindByPredicate([PC, &Snap](const Ttd3dBridge::TileRecord& T)
                            {
                                return T.entity_id == static_cast<uint32>(PC->OpenStationId) &&
                                    ttd3d::presentation::IsTileMatchingSelectedDepot(T, 3) &&
                                    Snap.bCompanyValid && T.owner == Snap.LocalCompany;
                            }))
                            {
                                PC->SetToolMode(ETtdToolMode::BuyAircraft);
                                PC->SelectedNativeDepotTile = { static_cast<int32>(Tile->x), static_cast<int32>(Tile->y), 0 };
                                PC->SelectedNativeDepotVehicleType = 3;
                                PC->bHasSelectedNativeDepot = true;
                                NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot);
                                PC->OpenStationId = -1;
                            }
                        }
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Open Hangar / Buy Aircraft"))) ]
                ]
                + SWrapBox::Slot().Padding(2.0f)
                [
                    SNew(SButton)
                    .ToolTipText(FText::FromString(TEXT("Close or reopen this airport to incoming landings")))
                    .OnClicked_Lambda([this]() -> FReply
                    {
                        if (auto* PC = OwnerController.Get())
                            if (auto* WA = PC->GetWorldActor(); WA && PC->OpenStationId >= 0)
                                WA->RequestNativeOpenCloseAirport(static_cast<uint32>(PC->OpenStationId));
                        return FReply::Handled();
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Open / Close Airport"))) ]
                ]
            ]
            ]
        ];
}

namespace
{
const TCHAR* FormatNativeTownRatingTier(int16 Rating)
{
    if (Rating > 800) return TEXT("Outstanding");
    if (Rating > 600) return TEXT("Excellent");
    if (Rating > 400) return TEXT("Very Good");
    if (Rating > 200) return TEXT("Good");
    if (Rating > 0) return TEXT("Mediocre");
    if (Rating > -200) return TEXT("Poor");
    if (Rating > -400) return TEXT("Very Poor");
    return TEXT("Appalling");
}
}


STtdHudWidget::FNativeCargoHistorySeries STtdHudWidget::GetNativeCargoHistorySeries(bool bTown,
                                                                                    uint8 CargoIndex) const {
    const auto *PC = OwnerController.Get();
    const auto *WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA)
        return {};
    const uint32 *Prod = nullptr, *Trans = nullptr;
    uint8 Count = 0, Type = 0, R = 255, G = 255, B = 255, A = 255;
    uint32 Mask = 0;
    const char *Name = nullptr;
    if (bTown) {
        if (PC->OpenNativeTownId < 0)
            return {};
        const auto *D = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId));
        if (!D || CargoIndex >= D->supplied_count || CargoIndex >= Ttd3dBridge::MAX_TOWN_SUPPLIED_CARGOS)
            return {};
        const auto &C = D->supplied[CargoIndex];
        Type = C.cargo_type;
        Name = C.cargo_name;
        R = C.legend_r;
        G = C.legend_g;
        B = C.legend_b;
        A = C.legend_a;
        if (NativeCargoHistoryRange == 1) {
            Prod = C.production_quarter_history;
            Trans = C.transported_quarter_history;
            Count = C.history_quarter_count;
            Mask = C.history_quarter_valid_mask;
        } else if (NativeCargoHistoryRange == 2) {
            Prod = C.production_year_history;
            Trans = C.transported_year_history;
            Count = C.history_year_count;
            Mask = C.history_year_valid_mask;
        } else {
            Prod = C.production_history;
            Trans = C.transported_history;
            Count = C.history_count;
            Mask = C.history_month_valid_mask;
        }
    } else {
        if (PC->OpenNativeIndustryId < 0)
            return {};
        const auto *D = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId));
        if (!D || CargoIndex >= D->produced_count || CargoIndex >= Ttd3dBridge::MAX_INDUSTRY_PRODUCED_CARGOS)
            return {};
        const auto &C = D->produced[CargoIndex];
        Type = C.cargo_type;
        Name = C.cargo_name;
        R = C.legend_r;
        G = C.legend_g;
        B = C.legend_b;
        A = C.legend_a;
        if (NativeCargoHistoryRange == 1) {
            Prod = C.production_quarter_history;
            Trans = C.transported_quarter_history;
            Count = C.history_quarter_count;
            Mask = C.history_quarter_valid_mask;
        } else if (NativeCargoHistoryRange == 2) {
            Prod = C.production_year_history;
            Trans = C.transported_year_history;
            Count = C.history_year_count;
            Mask = C.history_year_valid_mask;
        } else {
            Prod = C.production_history;
            Trans = C.transported_history;
            Count = C.history_count;
            Mask = C.history_month_valid_mask;
        }
    }
    return {Name, Type, Prod, Trans, Count, FLinearColor(FColor(R, G, B, A)), Mask};
}
bool STtdHudWidget::IsNativeCargoHistoryCargoVisible(const FNativeCargoHistorySeries &S) const {
    return S.CargoName && S.CargoType < 64 && (NativeCargoHistoryVisibleCargoMask & (uint64(1) << S.CargoType)) != 0;
}
void STtdHudWidget::ToggleNativeCargoHistoryCargo(uint8 CargoType) {
    if (CargoType < 64)
        NativeCargoHistoryVisibleCargoMask ^= uint64(1) << CargoType;
    NativeCargoHistoryScaleCacheUpdatedAt = -1.0;
}
void STtdHudWidget::ToggleNativeCargoHistorySeries(uint8 SeriesIndex) {
    if (SeriesIndex < 2)
        NativeCargoHistoryVisibleSeriesMask ^= uint8(1u << SeriesIndex);
    NativeCargoHistoryScaleCacheUpdatedAt = -1.0;
}
uint32 STtdHudWidget::GetNativeCargoHistoryCommonScaleMaximum(bool bTown) const {
    const auto *PC = OwnerController.Get();
    const int32 Id = PC ? (bTown ? PC->OpenNativeTownId : PC->OpenNativeIndustryId) : INDEX_NONE;
    const double Now = FPlatformTime::Seconds();
    if (Id == NativeCargoHistoryScaleCachedEntityId && NativeCargoHistoryRange == NativeCargoHistoryScaleCachedRange &&
        NativeCargoHistoryVisibleCargoMask == NativeCargoHistoryScaleCachedVisibleMask &&
        NativeCargoHistoryVisibleSeriesMask == NativeCargoHistoryScaleCachedVisibleSeriesMask &&
        bTown == bNativeCargoHistoryScaleCachedTown && Now - NativeCargoHistoryScaleCacheUpdatedAt < 0.10)
        return NativeCargoHistoryCommonScaleMaximum;
    uint32 DataMax = 0;
    bool bHasValidValues = false;
    const uint32 Limit = bTown ? Ttd3dBridge::MAX_TOWN_SUPPLIED_CARGOS : Ttd3dBridge::MAX_INDUSTRY_PRODUCED_CARGOS;
    for (uint8 C = 0; C < Limit; ++C) {
        const auto S = GetNativeCargoHistorySeries(bTown, C);
        if (!IsNativeCargoHistoryCargoVisible(S) || !S.Production || !S.Transported || S.HistoryCount > 24)
            continue;
        for (uint8 I = 0; I < 24; ++I)
            if (S.ValidMask & (uint32(1) << I)) {
                bHasValidValues = true;
                if (NativeCargoHistoryVisibleSeriesMask & 0x01)
                    DataMax = FMath::Max(DataMax, S.Production[I]);
                if (NativeCargoHistoryVisibleSeriesMask & 0x02)
                    DataMax = FMath::Max(DataMax, S.Transported[I]);
            }
    }
    const uint64 UnroundedScaleMax = bHasValidValues
        ? FMath::Max<uint64>(1, (static_cast<uint64>(DataMax) * 11 + 9) / 10)
        : 1;
    const uint32 Max = static_cast<uint32>(FMath::Min<uint64>(UnroundedScaleMax, MAX_uint32));
    NativeCargoHistoryCommonScaleMaximum = Max;
    NativeCargoHistoryScaleCacheUpdatedAt = Now;
    NativeCargoHistoryScaleCachedEntityId = Id;
    NativeCargoHistoryScaleCachedRange = NativeCargoHistoryRange;
    NativeCargoHistoryScaleCachedVisibleMask = NativeCargoHistoryVisibleCargoMask;
    NativeCargoHistoryScaleCachedVisibleSeriesMask = NativeCargoHistoryVisibleSeriesMask;
    bNativeCargoHistoryScaleCachedTown = bTown;
    return Max;
}
FText STtdHudWidget::GetNativeCargoHistoryRangeLabel(bool bTown, uint8 Range) const {
    const auto *PC = OwnerController.Get();
    const auto *WA = PC ? PC->GetWorldActor() : nullptr;
    bool Wallclock = false;
    if (PC && WA && bTown && PC->OpenNativeTownId >= 0) {
        if (const auto *D = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)))
            Wallclock = (D->flags & Ttd3dBridge::TOWN_DETAIL_FLAG_WALLCLOCK_UNITS) != 0;
    } else if (PC && WA && !bTown && PC->OpenNativeIndustryId >= 0) {
        if (const auto *D = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId)))
            Wallclock = (D->flags & Ttd3dBridge::INDUSTRY_DETAIL_FLAG_WALLCLOCK_UNITS) != 0;
    }
    const int32 I = FMath::Clamp<int32>(Range, 0, 2);
    if (Wallclock) {
        static constexpr int32 Step[] = {1, 3, 12}, Span[] = {24, 72, 288};
        return FText::FromString(FString::Printf(TEXT("%d min × 24 (%d min)"), Step[I], Span[I]));
    }
    static constexpr const TCHAR *L[] = {TEXT("Monthly"), TEXT("Quarterly"), TEXT("Yearly")};
    return FText::FromString(L[I]);
}
FText STtdHudWidget::GetNativeCargoHistoryPointLabel(bool bTown, uint8 CargoIndex, uint8 X) const {
    const auto S = GetNativeCargoHistorySeries(bTown, CargoIndex);
    if (!S.CargoName || X >= 24 || (S.ValidMask & (uint32(1) << X)) == 0)
        return FText::GetEmpty();
    const auto *PC = OwnerController.Get();
    const auto *WA = PC ? PC->GetWorldActor() : nullptr;
    bool Wallclock = false;
    int32 HistoryCaptureYear = 0;
    uint8 HistoryCaptureMonth = 0;
    bool bHasHistoryCaptureDate = false;
    if (PC && WA && bTown && PC->OpenNativeTownId >= 0) {
        if (const auto *D = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId))) {
            Wallclock = (D->flags & Ttd3dBridge::TOWN_DETAIL_FLAG_WALLCLOCK_UNITS) != 0;
            HistoryCaptureYear = D->history_capture_calendar_year;
            HistoryCaptureMonth = D->history_capture_calendar_month;
            bHasHistoryCaptureDate = true;
        }
    } else if (PC && WA && !bTown && PC->OpenNativeIndustryId >= 0) {
        if (const auto *D = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId))) {
            Wallclock = (D->flags & Ttd3dBridge::INDUSTRY_DETAIL_FLAG_WALLCLOCK_UNITS) != 0;
            HistoryCaptureYear = D->history_capture_calendar_year;
            HistoryCaptureMonth = D->history_capture_calendar_month;
            bHasHistoryCaptureDate = true;
        }
    }
    if (Wallclock) {
        static constexpr int32 Step[] = {1, 3, 12};
        return FText::FromString(
            FString::Printf(TEXT("%dm"), (24 - static_cast<int32>(X)) * Step[NativeCargoHistoryRange]));
    }
    if (!WA || !bHasHistoryCaptureDate || HistoryCaptureMonth >= 12)
        return FText::GetEmpty();
    if (NativeCargoHistoryRange == 0) {
        static constexpr const TCHAR *M[] = {TEXT("Jan"), TEXT("Feb"), TEXT("Mar"), TEXT("Apr"),
                                             TEXT("May"), TEXT("Jun"), TEXT("Jul"), TEXT("Aug"),
                                             TEXT("Sep"), TEXT("Oct"), TEXT("Nov"), TEXT("Dec")};
        const int32 N = HistoryCaptureYear * 12 + HistoryCaptureMonth - 24 + X;
        const int32 Y = FMath::FloorToInt(static_cast<float>(N) / 12.0f);
        return FText::FromString(FString::Printf(TEXT("%s %02d"), M[((N % 12) + 12) % 12], Y % 100));
    }
    if (NativeCargoHistoryRange == 1) {
        const int32 N = HistoryCaptureYear * 4 + HistoryCaptureMonth / 3 - 24 + X;
        const int32 Y = FMath::FloorToInt(static_cast<float>(N) / 4.0f);
        return FText::FromString(FString::Printf(TEXT("Q%d %02d"), ((N % 4) + 4) % 4 + 1, Y % 100));
    }
    return FText::AsNumber(HistoryCaptureYear - 24 + X);
}
TSharedRef<SWidget> STtdHudWidget::BuildNativeCargoHistoryCharts(bool bTown) {
    constexpr uint8 Rows = 16, Periods = 24;
    constexpr float H = 84.0f, Axis = 48.0f, W = 440.0f;
    TSharedRef<SVerticalBox> Charts = SNew(SVerticalBox);
    TSharedRef<SHorizontalBox> Ranges = SNew(SHorizontalBox);
    for (uint8 R = 0; R < 3; ++R)
        Ranges->AddSlot().FillWidth(1.0f).Padding(
            2.0f, 1.0f)[SNew(SButton)
                            .ButtonColorAndOpacity_Lambda([this, R]() {
                                return NativeCargoHistoryRange == R ? FLinearColor(0.16f, 0.4f, 0.48f, 1)
                                                                    : FLinearColor(0.15f, 0.17f, 0.2f, 1);
                            })
                            .OnClicked_Lambda([this, R]() {
                                NativeCargoHistoryRange = R;
                                NativeCargoHistoryScaleCacheUpdatedAt = -1;
                                return FReply::Handled();
                            })[SNew(STextBlock).Justification(ETextJustify::Center).Text_Lambda([this, bTown, R]() {
                                return GetNativeCargoHistoryRangeLabel(bTown, R);
                            })]];
    Charts->AddSlot().AutoHeight()[Ranges];
    TSharedRef<SHorizontalBox> SeriesControls = SNew(SHorizontalBox);
    for (uint8 SeriesIndex = 0; SeriesIndex < 2; ++SeriesIndex) {
        SeriesControls->AddSlot().AutoWidth().Padding(2.0f, 1.0f)
            [SNew(SButton)
                 .ButtonColorAndOpacity_Lambda([this, SeriesIndex]() {
                     return (NativeCargoHistoryVisibleSeriesMask & (uint8(1u << SeriesIndex))) != 0
                         ? FLinearColor(0.16f, 0.4f, 0.48f, 1.0f)
                         : FLinearColor(0.15f, 0.17f, 0.2f, 1.0f);
                 })
                 .OnClicked_Lambda([this, SeriesIndex]() {
                     ToggleNativeCargoHistorySeries(SeriesIndex);
                     return FReply::Handled();
                 })
                 [SNew(STextBlock).Text(FText::FromString(SeriesIndex == 0
                     ? TEXT("Production (solid)") : TEXT("Transported (translucent)")))] ];
    }
    Charts->AddSlot().AutoHeight()[SeriesControls];
    Charts->AddSlot().AutoHeight().Padding(0, 1)
        [SNew(STextBlock).Text(FText::FromString(TEXT("Cargo color; shared scale across shown series and cargo.")))];
    for (uint8 C = 0; C < Rows; ++C) {
        TSharedRef<SVerticalBox> Row = SNew(SVerticalBox);
        TSharedRef<SHorizontalBox> Heading = SNew(SHorizontalBox);
        Heading->AddSlot().FillWidth(
            1)[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).Text_Lambda([this, bTown, C]() {
            const auto S = GetNativeCargoHistorySeries(bTown, C);
            return S.CargoName ? FText::FromString(UTF8_TO_TCHAR(S.CargoName)) : FText::GetEmpty();
        })];
        Heading->AddSlot().AutoWidth()[SNew(SButton).OnClicked_Lambda([this, bTown, C]() {
            ToggleNativeCargoHistoryCargo(GetNativeCargoHistorySeries(bTown, C).CargoType);
            return FReply::Handled();
        })[SNew(STextBlock).Text_Lambda([this, bTown, C]() {
            return FText::FromString(
                IsNativeCargoHistoryCargoVisible(GetNativeCargoHistorySeries(bTown, C)) ? TEXT("Hide") : TEXT("Show"));
        })]];
        Row->AddSlot().AutoHeight().Padding(0, 2)[Heading];
        TSharedRef<SHorizontalBox> Bars = SNew(SHorizontalBox);
        for (uint8 X = 0; X < Periods; ++X) {
            const auto Valid = [this, bTown, C, X]() {
                const auto S = GetNativeCargoHistorySeries(bTown, C);
                return IsNativeCargoHistoryCargoVisible(S) && S.HistoryCount <= Periods &&
                       (S.ValidMask & (uint32(1) << X)) != 0;
            };
            TSharedRef<SHorizontalBox> Pair = SNew(SHorizontalBox);
            for (int32 K = 0; K < 2; ++K) {
                const bool Prod = K == 0;
                const uint8 SeriesBit = Prod ? 0x01 : 0x02;
                Pair->AddSlot()
                    .AutoWidth()
                    .VAlign(VAlign_Bottom)
                    .Padding(0, 0, 1,
                             0)[SNew(SBox)
                                    .WidthOverride(5)
                                    .HeightOverride_Lambda([this, bTown, C, X, Prod, SeriesBit, Valid]() {
                                        if (!Valid() || (NativeCargoHistoryVisibleSeriesMask & SeriesBit) == 0)
                                            return 0.0f;
                                        const auto S = GetNativeCargoHistorySeries(bTown, C);
                                        const uint32 V = Prod ? S.Production[X] : S.Transported[X];
                                        return V == 0
                                                   ? 0.0f
                                                   : FMath::Max(1.0f,
                                                                static_cast<float>(V) /
                                                                    GetNativeCargoHistoryCommonScaleMaximum(bTown) * H);
                                    })
                                    .Visibility_Lambda([this, Valid, SeriesBit]() {
                                        return Valid() && (NativeCargoHistoryVisibleSeriesMask & SeriesBit) != 0
                                            ? EVisibility::Visible : EVisibility::Collapsed;
                                    })[SNew(SBorder).BorderBackgroundColor_Lambda([this, bTown, C, Prod]() {
                                        auto Col = GetNativeCargoHistorySeries(bTown, C).Color;
                                        if (!Prod)
                                            Col.A *= 0.28f;
                                        return Col;
                                    })]];
            }
            TSharedRef<SVerticalBox> Col = SNew(SVerticalBox);
            Col->AddSlot().AutoHeight()[SNew(SBox).HeightOverride(
                H)[SNew(SOverlay) + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom)[Pair]]];
            Col->AddSlot().AutoHeight().HAlign(
                HAlign_Center)[SNew(STextBlock)
                                   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
                                   .Text_Lambda([this, bTown, C, X]() {
                                       const auto S = GetNativeCargoHistorySeries(bTown, C);
                                       if (!IsNativeCargoHistoryCargoVisible(S) || S.HistoryCount > Periods ||
                                           (S.ValidMask & (uint32(1) << X)) == 0)
                                           return FText::GetEmpty();
                                       uint8 Last = 0;
                                       for (uint8 I = 0; I < Periods; ++I)
                                           if (S.ValidMask & (uint32(1) << I))
                                               Last = I;
                                       return X % 6 == 0 || X == Last ? GetNativeCargoHistoryPointLabel(bTown, C, X)
                                                                      : FText::GetEmpty();
                                   })];
            Bars->AddSlot().FillWidth(1).HAlign(HAlign_Center)[Col];
        }
        TSharedRef<SVerticalBox> Grid = SNew(SVerticalBox);
        for (uint8 Y = 0; Y < 3; ++Y)
            Grid->AddSlot().FillHeight(
                1)[SNew(SHorizontalBox) +
                   SHorizontalBox::Slot()
                       .AutoWidth()
                       .VAlign(VAlign_Center)
                       .Padding(0, 0, 4, 0)[SNew(STextBlock)
                                                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
                                                .Text_Lambda([this, bTown, Y]() {
                                                    const uint32 Max = GetNativeCargoHistoryCommonScaleMaximum(bTown);
                                                    return FText::AsNumber(Y == 0 ? Max : Y == 1 ? (Max + 1) / 2 : 0);
                                                })] +
                   SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(SBox).HeightOverride(1.0f)[
                       SNew(SBorder).BorderBackgroundColor(FLinearColor(0.55f, 0.58f, 0.62f, Y == 2 ? 0.85f : 0.30f))]]];
        TSharedRef<SOverlay> Plot = SNew(SOverlay);
        Plot->AddSlot()[Grid];
        Plot->AddSlot().Padding(FMargin(Axis, 0, 0, 0))[Bars];
        Row->AddSlot().AutoHeight().Padding(0, 2)[SNew(SBox).WidthOverride(W).HeightOverride(H + 18)[Plot]];
        Row->AddSlot().AutoHeight().Padding(0, 2)[SNew(STextBlock).Text_Lambda([this, bTown, C]() {
            const auto S = GetNativeCargoHistorySeries(bTown, C);
            if (!S.CargoName)
                return FText::GetEmpty();
            if (!IsNativeCargoHistoryCargoVisible(S))
                return FText::FromString(TEXT("Cargo hidden from graph"));
            return S.HistoryCount == 0 ? FText::FromString(TEXT("No valid completed history samples"))
                                       : FText::GetEmpty();
        })];
        Charts->AddSlot().AutoHeight()[SNew(SBox).Visibility_Lambda([this, bTown, C]() {
            return GetNativeCargoHistorySeries(bTown, C).CargoName ? EVisibility::Visible : EVisibility::Collapsed;
        })[Row]];
    }
    return Charts;
}


TSharedRef<SWidget> STtdHudWidget::BuildNativeTownDetailWindow()
{
    TSharedRef<SVerticalBox> ActionButtons = SNew(SVerticalBox);
    for (uint8 ActionIdx = 0; ActionIdx < Ttd3dBridge::MAX_TOWN_ACTIONS; ++ActionIdx)
    {
        ActionButtons->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
        [
            SNew(SButton)
            .Visibility_Lambda([this, ActionIdx]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const auto* Detail = (PC && WA && PC->OpenNativeTownId >= 0) ? WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) : nullptr;
                if (!Detail || ActionIdx >= Detail->action_count) return EVisibility::Collapsed;
                return (Detail->actions[ActionIdx].flags & 0x01u) != 0 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .ButtonColorAndOpacity_Lambda([this, ActionIdx]()
            {
                const auto* PC = OwnerController.Get();
                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                const auto* Detail = (PC && WA && PC->OpenNativeTownId >= 0) ? WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) : nullptr;
                if (PC && PC->SelectedNativeTownAction == ActionIdx) return FLinearColor(0.18f, 0.45f, 0.52f, 1.0f);
                if (Detail && ActionIdx < Detail->action_count && (Detail->actions[ActionIdx].flags & 0x02u) != 0)
                    return FLinearColor(0.95f, 0.85f, 0.65f, 1.0f);
                return FLinearColor(0.55f, 0.55f, 0.55f, 1.0f);
            })
            .OnClicked_Lambda([this, ActionIdx]() -> FReply
            {
                if (auto* PC = OwnerController.Get()) PC->SelectedNativeTownAction = ActionIdx;
                return FReply::Handled();
            })
            [
                SNew(STextBlock).Text_Lambda([this, ActionIdx]()
                {
                    const auto* PC = OwnerController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const auto* Detail = (PC && WA && PC->OpenNativeTownId >= 0) ? WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) : nullptr;
                    if (!Detail || ActionIdx >= Detail->action_count) return FText::GetEmpty();
                    const auto& Act = Detail->actions[ActionIdx];
                    const bool bAvailable = (Act.flags & 0x02u) != 0;
                    return FText::FromString(FString::Printf(TEXT("%s  ($%lld)  [%s]"),
                        UTF8_TO_TCHAR(Act.name), Act.cost, bAvailable ? TEXT("Available") : TEXT("Unavailable")));
                })
            ]
        ];
    }

    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeTownDetailVisibility)
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.10f, 0.97f))
        .Padding(FMargin(12.0f, 10.0f))
        [
            SNew(SBox).WidthOverride(500.0f).MaxDesiredHeight(660.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                [ MakeTtdFramedHeader(ETtdHudIcon::Headquarters, TEXT("TOWN INSPECTOR"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->CloseNativeTownDetail(); return FReply::Handled(); })) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
                        .Text_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!PC || !WA || PC->OpenNativeTownId < 0) return FText::FromString(TEXT("Town"));
                            if (const auto* Detail = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)))
                            {
                                const bool bCity = (Detail->flags & Ttd3dBridge::TOWN_ENTITY_FLAG_IS_CITY) != 0;
                                return FText::FromString(FString::Printf(TEXT("%s: %s"),
                                    bCity ? TEXT("City") : TEXT("Town"), UTF8_TO_TCHAR(Detail->name)));
                            }
                            return FText::FromString(FString::Printf(TEXT("Town #%d"), PC->OpenNativeTownId));
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            return PC && WA && PC->OpenNativeTownId >= 0;
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                {
                                    const uint32 TownId = static_cast<uint32>(PC->OpenNativeTownId);
                                    WA->SetNativeTownCatchment(TownId, !WA->IsNativeTownCatchmentVisible(TownId));
                                }
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                const bool bVisible = PC && WA && PC->OpenNativeTownId >= 0 &&
                                    WA->IsNativeTownCatchmentVisible(static_cast<uint32>(PC->OpenNativeTownId));
                                return FText::FromString(bVisible ? TEXT("Hide Catchment") : TEXT("Catchment"));
                            }) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            return PC && WA && PC->OpenNativeTownId >= 0 &&
                                WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) &&
                                WA->IsNativeEntityDirectoryComplete();
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                {
                                    const uint32 TownId = static_cast<uint32>(PC->OpenNativeTownId);
                                    WA->SetNativeTownAuthorityZone(TownId, !WA->IsNativeTownAuthorityZoneVisible(TownId));
                                }
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                const bool bVisible = PC && WA && PC->OpenNativeTownId >= 0 &&
                                    WA->IsNativeTownAuthorityZoneVisible(static_cast<uint32>(PC->OpenNativeTownId));
                                return FText::FromString(bVisible ? TEXT("Hide Zone") : TEXT("Show Zone"));
                            }) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                if (auto* WA = PC->GetWorldActor())
                                {
                                    if (const auto* Detail = PC->OpenNativeTownId >= 0 ? WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) : nullptr)
                                        PC->JumpCameraToTile(ttd3d::sim::TileCoord{Detail->tile_x, Detail->tile_y});
                                }
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Center"))) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                PC->bShowNativeTownAuthoritySection = !PC->bShowNativeTownAuthoritySection;
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                    WA->RequestNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId), true);
                            }
                            return FReply::Handled();
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return FText::FromString(PC && PC->bShowNativeTownAuthoritySection ? TEXT("Hide Authority") : TEXT("Local Authority"));
                            })
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                            {
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                    WA->RequestNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId), true);
                            }
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh"))) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get()) PC->CloseNativeTownDetail();
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                    ]
                ]
                + SVerticalBox::Slot().FillHeight(1.0f)
                [
                    SNew(SScrollBox)
                    + SScrollBox::Slot()
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                        [
                            SNew(SBorder)
                            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                            .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                            .Padding(FMargin(8.0f, 6.0f))
                            [
                                SNew(STextBlock)
                                .Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
                                .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                .Text(this, &STtdHudWidget::GetNativeTownDetailText)
                                .AutoWrapText(true)
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)
                            [
                                SNew(SEditableTextBox)
                                .HintText(FText::FromString(TEXT("Town name (blank restores generated name)")))
                                .Text_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    return (PC && WA && PC->OpenNativeTownId >= 0)
                                        ? FText::FromString(WA->GetNativeTownRenameDisplayName(static_cast<uint32>(PC->OpenNativeTownId)))
                                        : FText::GetEmpty();
                                })
                                .IsEnabled_Lambda([this]()
                                {
                                    const auto* PC = OwnerController.Get();
                                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                    return PC && WA && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 && PC->OpenNativeTownId >= 0 &&
                                        !WA->IsNativeTownRenamePending(static_cast<uint32>(PC->OpenNativeTownId));
                                })
                                .OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType)
                                {
                                    if (CommitType != ETextCommit::OnEnter) return;
                                    if (auto* PC = OwnerController.Get())
                                        if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                            WA->RequestNativeTownRename(static_cast<uint32>(PC->OpenNativeTownId), Text.ToString());
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Scenario Editor: Enter renames; blank resets"))) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(SHorizontalBox)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                return PC && WA && PC->OpenNativeTownId >= 0 && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 2 ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                                {
                                    if (auto* PC = OwnerController.Get())
                                    {
                                        if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                        {
                                            WA->RequestNativeTownExpansion(static_cast<uint32>(PC->OpenNativeTownId), 0);
                                        }
                                    }
                                    return FReply::Handled();
                                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Expand buildings + roads"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                                {
                                    if (auto* PC = OwnerController.Get())
                                    {
                                        if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                        {
                                            WA->RequestNativeTownExpansion(static_cast<uint32>(PC->OpenNativeTownId), 1);
                                        }
                                    }
                                    return FReply::Handled();
                                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Buildings only"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                                {
                                    if (auto* PC = OwnerController.Get())
                                    {
                                        if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                        {
                                            WA->RequestNativeTownExpansion(static_cast<uint32>(PC->OpenNativeTownId), 2);
                                        }
                                    }
                                    return FReply::Handled();
                                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Roads only"))) ] ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                            [ SNew(SButton).OnClicked_Lambda([this]() -> FReply
                                {
                                    const auto* PC = OwnerController.Get();
                                    if (!PC || PC->OpenNativeTownId < 0) return FReply::Handled();

                                    const uint32 TownId = static_cast<uint32>(PC->OpenNativeTownId);
                                    FString TownName = TEXT("this town");
                                    if (const auto* WA = PC->GetWorldActor())
                                    {
                                        if (const auto* Detail = WA->GetNativeTownDetail(TownId))
                                        {
                                            TownName = UTF8_TO_TCHAR(Detail->name);
                                        }
                                    }

                                    const FText Prompt = FText::FromString(FString::Printf(
                                        TEXT("Delete %s permanently? This cannot be undone."), *TownName));
                                    if (FMessageDialog::Open(EAppMsgType::YesNo, Prompt) == EAppReturnType::Yes)
                                    {
                                        if (auto* WA = PC->GetWorldActor()) WA->RequestNativeTownDeletion(TownId);
                                    }
                                    return FReply::Handled();
                                }) [ SNew(STextBlock).Text(FText::FromString(TEXT("Delete town…"))) ] ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(SVerticalBox)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                if (!PC || !WA || PC->OpenNativeTownId < 0) return EVisibility::Collapsed;
                                const auto* Detail = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId));
                                return (Detail && Detail->supplied_count > 0) ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(STextBlock)
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
                                .Text(FText::FromString(TEXT("Cargo history")))
                            ]
                            + SVerticalBox::Slot().AutoHeight()
                            [ BuildNativeCargoHistoryCharts(true) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 2.0f)
                        [
                            SNew(SVerticalBox)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                return PC && PC->bShowNativeTownAuthoritySection ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("--- Local Authority ---"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)) ]
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                            [ SNew(STextBlock).Text(this, &STtdHudWidget::GetNativeTownAuthorityRatingsText).AutoWrapText(true) ]
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                            [ ActionButtons ]
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                            [ SNew(STextBlock).Text(this, &STtdHudWidget::GetNativeTownAuthorityActionInfoText).AutoWrapText(true) ]
                            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                            [
                                SNew(SHorizontalBox)
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [
                                    SNew(SButton)
                                    .IsEnabled_Lambda([this]()
                                    {
                                        const auto* PC = OwnerController.Get();
                                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                        if (!PC || !WA || PC->OpenNativeTownId < 0) return false;
                                        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                        const auto* Detail = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId));
                                        return Snap.bCompanyValid && Snap.NativeGameMode == 1 && Detail &&
                                            PC->SelectedNativeTownAction < Detail->action_count &&
                                            (Detail->actions[PC->SelectedNativeTownAction].flags & 0x01u) != 0;
                                    })
                                    .OnClicked_Lambda([this]() -> FReply
                                    {
                                        if (auto* PC = OwnerController.Get())
                                            if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                                WA->RequestNativeTownAction(static_cast<uint32>(PC->OpenNativeTownId), PC->SelectedNativeTownAction, true);
                                        return FReply::Handled();
                                    })
                                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Query Cost"))) ]
                                ]
                                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
                                [
                                    SNew(SButton)
                                    .IsEnabled_Lambda([this]()
                                    {
                                        const auto* PC = OwnerController.Get();
                                        const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                        if (!PC || !WA || PC->OpenNativeTownId < 0) return false;
                                        const auto& Snap = WA->GetNativeOpenTTDSnapshot();
                                        const auto* Detail = WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId));
                                        return Snap.bCompanyValid && Snap.NativeGameMode == 1 && Detail &&
                                            PC->SelectedNativeTownAction < Detail->action_count &&
                                            (Detail->actions[PC->SelectedNativeTownAction].flags & 0x02u) != 0;
                                    })
                                    .OnClicked_Lambda([this]() -> FReply
                                    {
                                        if (auto* PC = OwnerController.Get())
                                            if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeTownId >= 0)
                                                WA->RequestNativeTownAction(static_cast<uint32>(PC->OpenNativeTownId), PC->SelectedNativeTownAction, false);
                                        return FReply::Handled();
                                    })
                                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Do It"))) ]
                                ]
                            ]
                        ]
                    ]
                ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeIndustryDetailWindow()
{
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeIndustryDetailVisibility)
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(0.06f, 0.07f, 0.09f, 0.97f))
        .Padding(FMargin(12.0f, 10.0f))
        [
            SNew(SBox).WidthOverride(480.0f).MaxDesiredHeight(560.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                [ MakeTtdFramedHeader(ETtdHudIcon::Directory, TEXT("INDUSTRY INSPECTOR"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->OpenNativeIndustryId = -1; return FReply::Handled(); })) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
                        .Text_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            if (!PC || !WA || PC->OpenNativeIndustryId < 0) return FText::FromString(TEXT("Industry"));
                            if (const auto* Detail = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId)))
                                return FText::FromString(FString::Printf(TEXT("%s (%s)"), UTF8_TO_TCHAR(Detail->name), UTF8_TO_TCHAR(Detail->type_name)));
                            return FText::FromString(FString::Printf(TEXT("Industry #%d"), PC->OpenNativeIndustryId));
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeIndustryId >= 0)
                                    if (const auto* Detail = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId)))
                                        PC->JumpCameraToTile(ttd3d::sim::TileCoord{Detail->centre_tile_x, Detail->centre_tile_y});
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Center"))) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .IsEnabled_Lambda([this]()
                        {
                            const auto* PC = OwnerController.Get();
                            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                            const auto* Detail = (PC && WA && PC->OpenNativeIndustryId >= 0) ? WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId)) : nullptr;
                            return Detail && Detail->town_id != UINT32_MAX;
                        })
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeIndustryId >= 0)
                                    if (const auto* Detail = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId)); Detail && Detail->town_id != UINT32_MAX)
                                        PC->OpenNativeTownDetail(Detail->town_id, true);
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Town"))) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get())
                                if (auto* WA = PC->GetWorldActor(); WA && PC->OpenNativeIndustryId >= 0)
                                    WA->RequestNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId), true);
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("Refresh"))) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]() -> FReply
                        {
                            if (auto* PC = OwnerController.Get()) PC->OpenNativeIndustryId = -1;
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(FText::FromString(TEXT("X"))) ]
                    ]
                ]
                + SVerticalBox::Slot().FillHeight(1.0f)
                [
                    SNew(SScrollBox)
                    + SScrollBox::Slot()
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                        [
                            SNew(SBorder)
                            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                            .BorderBackgroundColor(FLinearColor(0.05f, 0.07f, 0.10f, 0.92f))
                            .Padding(FMargin(8.0f, 6.0f))
                            [
                                SNew(STextBlock)
                                .Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
                                .ColorAndOpacity(FLinearColor(0.88f, 0.93f, 0.98f))
                                .Text(this, &STtdHudWidget::GetNativeIndustryDetailText)
                                .AutoWrapText(true)
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
                        [
                            SNew(SVerticalBox)
                            .Visibility_Lambda([this]()
                            {
                                const auto* PC = OwnerController.Get();
                                const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                if (!PC || !WA || PC->OpenNativeIndustryId < 0) return EVisibility::Collapsed;
                                const auto* Detail = WA->GetNativeIndustryDetail(static_cast<uint32>(PC->OpenNativeIndustryId));
                                return (Detail && Detail->produced_count > 0) ? EVisibility::Visible : EVisibility::Collapsed;
                            })
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(STextBlock)
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
                                .Text(FText::FromString(TEXT("Produced cargo history")))
                            ]
                            + SVerticalBox::Slot().AutoHeight()
                            [ BuildNativeCargoHistoryCharts(false) ]
                        ]
                    ]
                ]
            ]
        ];
}

EVisibility STtdHudWidget::GetClassicHudVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return PC && PC->IsNativeOpenTTDViewportMode() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility STtdHudWidget::GetNativeHudVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    const bool bNativeMenu = WA && TtdNativeHudVisibility::IsNativeTitle(WA->GetNativeOpenTTDSnapshot().NativeGameMode);
    return PC && PC->IsNativeOpenTTDViewportMode() && !bNativeMenu
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeCompanyHudVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    return PC && PC->IsNativeOpenTTDViewportMode() && WA &&
        TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
            WA->GetNativeOpenTTDSnapshot().bCompanyValid)
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeSaveLoadVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return PC && PC->IsNativeOpenTTDViewportMode() && PC->bShowNativeSaveLoadWindow
        ? EVisibility::Visible
        : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeFinancesVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    return PC && PC->IsNativeOpenTTDViewportMode() && WA &&
        TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
            WA->GetNativeOpenTTDSnapshot().bCompanyValid) && PC->bShowFinancesWindow
        ? EVisibility::Visible
        : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeTrainListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    const bool bWantFleet = PC && WA && WA->IsNativeOpenTTDViewActive() &&
        TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
            WA->GetNativeOpenTTDSnapshot().bCompanyValid) && PC->bShowTrainListWindow;
    const auto Focus = static_cast<ttd3d::presentation::NativeDepotDockFocus>(NativeDepotDockFocusState);
    return bWantFleet && ttd3d::presentation::ShouldShowRightDockFleet(GetActiveNativeDepotVehicleType() >= 0, true, Focus)
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeShipListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    const bool bWantFleet = PC && WA && WA->IsNativeOpenTTDViewActive() &&
        TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
            WA->GetNativeOpenTTDSnapshot().bCompanyValid) && bShowNativeShipListWindow;
    const auto Focus = static_cast<ttd3d::presentation::NativeDepotDockFocus>(NativeDepotDockFocusState);
    return bWantFleet && ttd3d::presentation::ShouldShowRightDockFleet(GetActiveNativeDepotVehicleType() >= 0, true, Focus)
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeRoadVehListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    const bool bWantFleet = PC && WA && WA->IsNativeOpenTTDViewActive() &&
        TtdNativeHudVisibility::HasCompanyPresentation(WA->GetNativeOpenTTDSnapshot().NativeGameMode,
            WA->GetNativeOpenTTDSnapshot().bCompanyValid) && PC->bShowRoadVehListWindow;
    const auto Focus = static_cast<ttd3d::presentation::NativeDepotDockFocus>(NativeDepotDockFocusState);
    return bWantFleet && ttd3d::presentation::ShouldShowRightDockFleet(GetActiveNativeDepotVehicleType() >= 0, true, Focus)
        ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeMapOverviewPanel()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeMapOverviewVisibility)
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.22f, 0.36f, 0.52f, 0.92f))
        .Padding(1.0f)
        [
            SNew(SBorder)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.96f))
            .Padding(FMargin(8.0f))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                [ MakeTtdFramedHeader(ETtdHudIcon::Map, TEXT("WORLD MAP"), FOnClicked::CreateLambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeMapWindow = false; return FReply::Handled(); })) ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Left)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([this]()
                        {
                            if (auto* PC = OwnerController.Get()) PC->bShowNativeMapSignList = !PC->bShowNativeMapSignList;
                            return FReply::Handled();
                        })
                        [ SNew(STextBlock).Text(NSLOCTEXT("TtdMapSigns", "SignList", "Sign list")) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                    [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->bShowNativeMapVehicles = !PC->bShowNativeMapVehicles; return FReply::Handled(); })
                        [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->bShowNativeMapVehicles ? TEXT("Vehicles on") : TEXT("Vehicles off")); }) ] ]
                ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeMapOverlayMode = 0; return FReply::Handled(); })
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeMapOverlayMode == 0 ? TEXT("[Terrain]") : TEXT("Terrain")); }) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeMapOverlayMode = 1; return FReply::Handled(); })
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeMapOverlayMode == 1 ? TEXT("[Transport]") : TEXT("Transport")); }) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeMapOverlayMode = 2; return FReply::Handled(); })
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeMapOverlayMode == 2 ? TEXT("[Industry]") : TEXT("Industry")); }) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeMapOverlayMode = 3; return FReply::Handled(); })
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeMapOverlayMode == 3 ? TEXT("[Towns]") : TEXT("Towns")); }) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (auto* PC = OwnerController.Get()) PC->NativeMapOverlayMode = 4; return FReply::Handled(); })
                    [ SNew(STextBlock).Text_Lambda([this]() { const auto* PC = OwnerController.Get(); return FText::FromString(PC && PC->NativeMapOverlayMode == 4 ? TEXT("[Owners]") : TEXT("Owners")); }) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox).WidthOverride(300.0f).HeightOverride(300.0f)
                [
                    SNew(STtdNativeMapOverview)
                    .OwnerController(OwnerController.Get())
                    .GetHiddenIndustryMask([this]() { return HiddenNativeMapIndustryMask; })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(2.0f)
            [ BuildNativeMapLegend() ]
            ]
        ];
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeMapLegend()
{
    const auto MakeModeLegend = [](int32 Mode) -> TSharedRef<SWidget>
    {
        TArray<TPair<FString, FLinearColor>> Entries;
        switch (Mode)
        {
            case 0:
                Entries = {
                    { TEXT("Grass / fields"), FLinearColor(0.27f, 0.46f, 0.20f) }, { TEXT("Railway"), FLinearColor(0.82f, 0.82f, 0.78f) },
                    { TEXT("Road"), FLinearColor(0.54f, 0.50f, 0.40f) }, { TEXT("Town"), FLinearColor(0.62f, 0.51f, 0.38f) },
                    { TEXT("Trees"), FLinearColor(0.10f, 0.31f, 0.14f) }, { TEXT("Water"), FLinearColor(0.10f, 0.34f, 0.60f) },
                    { TEXT("Station / airport"), FLinearColor(0.92f, 0.76f, 0.22f) }, { TEXT("Industry"), FLinearColor(0.76f, 0.38f, 0.16f) },
                    { TEXT("Tunnel / bridge"), FLinearColor(0.76f, 0.76f, 0.73f) },
                    { TEXT("Object / owned land"), FLinearColor(0.48f, 0.53f, 0.43f) }
                };
                break;
            case 1:
                Entries = {
                    { TEXT("No transport"), FLinearColor(0.20f, 0.27f, 0.20f) }, { TEXT("Railway"), FLinearColor(0.90f, 0.90f, 0.86f) },
                    { TEXT("Road / tram"), FLinearColor(0.84f, 0.37f, 0.20f) }, { TEXT("Station / airport"), FLinearColor(1.0f, 0.78f, 0.18f) },
                    { TEXT("Tunnel / bridge"), FLinearColor(0.66f, 0.70f, 0.73f) }
                };
                break;
            case 2:
                Entries = {
                    { TEXT("No industry"), FLinearColor(0.17f, 0.23f, 0.17f) }, { TEXT("Industry"), FLinearColor(1.0f, 0.36f, 0.10f) },
                    { TEXT("Water"), FLinearColor(0.08f, 0.20f, 0.31f) }
                };
                break;
            case 3:
                Entries = {
                    { TEXT("No town"), FLinearColor(0.17f, 0.23f, 0.17f) }, { TEXT("Town footprint"), FLinearColor(0.96f, 0.70f, 0.25f) },
                    { TEXT("Water"), FLinearColor(0.08f, 0.20f, 0.31f) }
                };
                break;
            default:
                Entries = {
                    { TEXT("Unowned"), FLinearColor(0.14f, 0.17f, 0.15f) },
                    { TEXT("Owned: company colors (sample)"), FLinearColor::MakeFromHSV8(37, 190, 220) }
                };
                break;
        }

        TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
        for (const TPair<FString, FLinearColor>& Entry : Entries)
        {
            Rows->AddSlot().AutoHeight().Padding(2.0f, 1.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                [
                    SNew(SBorder)
                    .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                    .BorderBackgroundColor(Entry.Value)
                    .Padding(0.0f)
                    [ SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [ SNew(STextBlock).Text(FText::FromString(Entry.Key)) ]
            ];
        }
        return Rows;
    };

    auto MakeInteractiveIndustryLegend = [this]() -> TSharedRef<SWidget>
    {
        auto CollectVisibleTypes = [this](TArray<const Ttd3dBridge::IndustryTypeRecord*>& OutTypes)
        {
            OutTypes.Reset();
            const auto* PC = OwnerController.Get();
            const auto* WA = PC ? PC->GetWorldActor() : nullptr;
            if (!WA) return;
            const auto& All = WA->GetNativeOpenTTDSnapshot().IndustryTypes;
            for (const auto& E : All) if ((E.flags & 0x02) != 0) OutTypes.Add(&E);
            if (OutTypes.IsEmpty())
                for (const auto& E : All) if ((E.flags & 0x01) != 0) OutTypes.Add(&E);
        };

        TSharedRef<SVerticalBox> GridRows = SNew(SVerticalBox);
        for (int32 PairIdx = 0; PairIdx < 20; ++PairIdx)
        {
            auto MakeCell = [this, CollectVisibleTypes](int32 SlotIdx) -> TSharedRef<SWidget>
            {
                return SNew(SButton)
                    .ContentPadding(FMargin(3.0f, 1.0f))
                    .Visibility_Lambda([SlotIdx, CollectVisibleTypes]()
                    {
                        TArray<const Ttd3dBridge::IndustryTypeRecord*> Types;
                        CollectVisibleTypes(Types);
                        return Types.IsValidIndex(SlotIdx) ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .ButtonColorAndOpacity_Lambda([this, SlotIdx, CollectVisibleTypes]()
                    {
                        TArray<const Ttd3dBridge::IndustryTypeRecord*> Types;
                        CollectVisibleTypes(Types);
                        if (!Types.IsValidIndex(SlotIdx)) return FSlateColor(FLinearColor(0.16f, 0.20f, 0.26f, 0.95f));
                        const bool bHidden = (HiddenNativeMapIndustryMask & (1ULL << (Types[SlotIdx]->type & 63u))) != 0;
                        return FSlateColor(bHidden ? FLinearColor(0.10f, 0.12f, 0.15f, 0.45f) : FLinearColor(0.18f, 0.23f, 0.30f, 0.96f));
                    })
                    .OnClicked_Lambda([this, SlotIdx, CollectVisibleTypes]() -> FReply
                    {
                        TArray<const Ttd3dBridge::IndustryTypeRecord*> Types;
                        CollectVisibleTypes(Types);
                        if (Types.IsValidIndex(SlotIdx))
                            HiddenNativeMapIndustryMask ^= (1ULL << (Types[SlotIdx]->type & 63u));
                        return FReply::Handled();
                    })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                        [
                            SNew(SBorder)
                            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
                            .BorderBackgroundColor_Lambda([SlotIdx, CollectVisibleTypes]()
                            {
                                TArray<const Ttd3dBridge::IndustryTypeRecord*> Types;
                                CollectVisibleTypes(Types);
                                return Types.IsValidIndex(SlotIdx) ? GetNativeIndustryMinimapColor(Types[SlotIdx]->type) : FLinearColor::Black;
                            })
                            .Padding(0.0f)
                            [ SNew(SBox).WidthOverride(12.0f).HeightOverride(12.0f) ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
                            .Text_Lambda([SlotIdx, CollectVisibleTypes]()
                            {
                                TArray<const Ttd3dBridge::IndustryTypeRecord*> Types;
                                CollectVisibleTypes(Types);
                                if (!Types.IsValidIndex(SlotIdx)) return FText::GetEmpty();
                                const auto* E = Types[SlotIdx];
                                const FUTF8ToTCHAR Conv(E->name, static_cast<int32>(std::strlen(E->name)));
                                return FText::FromString(FString(Conv.Length(), Conv.Get()));
                            })
                        ]
                    ];
            };

            GridRows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f, 0.0f) [ MakeCell(PairIdx * 2) ]
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f, 0.0f) [ MakeCell(PairIdx * 2 + 1) ]
            ];
        }

        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { HiddenNativeMapIndustryMask = 0ULL; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).Text(FText::FromString(TEXT("Enable All"))) ] ]
                + SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
                [ SNew(SButton).OnClicked_Lambda([this]() -> FReply { HiddenNativeMapIndustryMask = ~0ULL; return FReply::Handled(); }) [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).Text(FText::FromString(TEXT("Disable All"))) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox).MaxDesiredHeight(185.0f)
                [ SNew(SScrollBox) + SScrollBox::Slot()[ GridRows ] ]
            ];
    };

    TSharedRef<SVerticalBox> Legend = SNew(SVerticalBox);
    TSharedPtr<SWidgetSwitcher> ModeSwitcher;
    SAssignNew(ModeSwitcher, SWidgetSwitcher)
        .WidgetIndex_Lambda([this]() { const auto* PC = OwnerController.Get(); return PC ? FMath::Clamp(PC->NativeMapOverlayMode, 0, 4) : 0; });
    for (int32 Mode = 0; Mode < 5; ++Mode)
    {
        ModeSwitcher->AddSlot()[Mode == 2 ? MakeInteractiveIndustryLegend() : MakeModeLegend(Mode)];
    }
    Legend->AddSlot().AutoHeight()[ModeSwitcher.ToSharedRef()];
    Legend->AddSlot().AutoHeight().Padding(2.0f, 2.0f, 0.0f, 0.0f)
    [ SNew(STextBlock).Text(FText::FromString(TEXT("Click map to center | Vehicle markers are map-wide"))) ];
    return Legend;
}

EVisibility STtdHudWidget::GetNativeMapOverviewVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    return PC && WA && WA->IsNativeOpenTTDViewActive() && !WA->IsNativeMainMenu() && PC->bShowNativeMapWindow
        ? EVisibility::Visible : EVisibility::Collapsed;
}

FText STtdHudWidget::GetNativeFinancesText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::FromString(TEXT("Connecting to OpenTTD..."));
    const auto& Native = WA->GetNativeOpenTTDSnapshot();
    if (!Native.bCompanyValid) return FText::FromString(TEXT("No active company"));

    auto FormatBalance = [](int64 Amount) -> FString
    {
        if (Amount < 0)
        {
            const uint64 Magnitude = static_cast<uint64>(-(Amount + 1)) + 1ULL;
            return FString::Printf(TEXT("-$%llu"), Magnitude);
        }
        return FString::Printf(TEXT("$%lld"), Amount);
    };

    // OpenTTD stores yearly_expenses with expenses positive and income/revenue negative
    // (company_gui.cpp DrawPrice: >0 -> negative income, <0 -> positive income, 0 -> $0).
    auto FormatExpenseAmount = [](int64 RawAmount) -> FString
    {
        if (RawAmount == 0) return TEXT("$0");
        if (RawAmount < 0)
        {
            const uint64 Magnitude = static_cast<uint64>(-(RawAmount + 1)) + 1ULL;
            return FString::Printf(TEXT("+$%llu"), Magnitude);
        }
        return FString::Printf(TEXT("-$%lld"), RawAmount);
    };

    FString Ledger = FString::Printf(TEXT("%s — %s\nCash: %s\nLoan: %s\nOwn Funds: %s"),
        *Native.NativeCompanyName, *Native.NativePresidentName,
        *FormatBalance(Native.CompanyMoney),
        *FormatBalance(Native.CompanyLoan),
        *FormatBalance(Native.CompanyMoney - Native.CompanyLoan));
    static const TCHAR* CategoryNames[Ttd3dBridge::FINANCE_CATEGORY_COUNT] = {
        TEXT("Construction"), TEXT("New vehicles"), TEXT("Train running"), TEXT("Road running"),
        TEXT("Air running"), TEXT("Ship running"), TEXT("Property"), TEXT("Train revenue"),
        TEXT("Road revenue"), TEXT("Air revenue"), TEXT("Ship revenue"), TEXT("Loan interest"), TEXT("Other")
    };
    if (Native.FinanceYears.Num() > 0)
    {
        // Bridge publishes finance_years newest-first (0 = current, 1 = -1 yr, 2 = -2 yr);
        // OpenTTD's finance window displays columns oldest-to-newest left-to-right.
        const int32 YearCount = Native.FinanceYears.Num();
        TArray<int32> ColumnIndices;
        ColumnIndices.Reserve(YearCount);
        for (int32 Index = YearCount - 1; Index >= 0; --Index)
        {
            ColumnIndices.Add(Index);
        }

        Ledger += TEXT("\n\nAnnual ledger");
        Ledger += TEXT("\nYear              ");
        for (const int32 YearIndex : ColumnIndices)
        {
            Ledger += FString::Printf(TEXT(" | %8d"), Native.FinanceYears[YearIndex].economy_year);
        }

        struct FFinanceSection
        {
            const TCHAR* Title;
            const uint32* Categories;
            int32 Count;
        };
        static const uint32 RevenueCategories[] = { 7, 8, 9, 10 };
        static const uint32 OperatingCategories[] = { 2, 3, 4, 5, 6, 11 };
        static const uint32 CapitalCategories[] = { 0, 1, 12 };
        static const FFinanceSection Sections[] = {
            { TEXT("Revenue"), RevenueCategories, UE_ARRAY_COUNT(RevenueCategories) },
            { TEXT("Operating Expenses"), OperatingCategories, UE_ARRAY_COUNT(OperatingCategories) },
            { TEXT("Capital Expenses"), CapitalCategories, UE_ARRAY_COUNT(CapitalCategories) }
        };

        TArray<int64> ProfitRawTotals;
        ProfitRawTotals.Init(0, ColumnIndices.Num());

        for (const FFinanceSection& Section : Sections)
        {
            Ledger += FString::Printf(TEXT("\n%s"), Section.Title);
            TArray<int64> SectionRawTotals;
            SectionRawTotals.Init(0, ColumnIndices.Num());

            for (int32 ItemIndex = 0; ItemIndex < Section.Count; ++ItemIndex)
            {
                const uint32 Category = Section.Categories[ItemIndex];
                const FString Label = FString::Printf(TEXT("  %s"), CategoryNames[Category]);
                Ledger += FString::Printf(TEXT("\n%-18s"), *Label);
                for (int32 Col = 0; Col < ColumnIndices.Num(); ++Col)
                {
                    const int64 RawAmount = Native.FinanceYears[ColumnIndices[Col]].category_amounts[Category];
                    SectionRawTotals[Col] += RawAmount;
                    ProfitRawTotals[Col] += RawAmount;
                    Ledger += FString::Printf(TEXT(" | %8s"), *FormatExpenseAmount(RawAmount));
                }
            }

            Ledger += FString::Printf(TEXT("\n%-18s"), TEXT("  Total"));
            for (int32 Col = 0; Col < ColumnIndices.Num(); ++Col)
            {
                Ledger += FString::Printf(TEXT(" | %8s"), *FormatExpenseAmount(SectionRawTotals[Col]));
            }
        }

        Ledger += FString::Printf(TEXT("\n\n%-18s"), TEXT("Profit"));
        for (int32 Col = 0; Col < ColumnIndices.Num(); ++Col)
        {
            Ledger += FString::Printf(TEXT(" | %8s"), *FormatExpenseAmount(ProfitRawTotals[Col]));
        }
    }
    else
    {
        Ledger += TEXT("\nAnnual ledger is not present in this snapshot.");
    }
    return FText::FromString(Ledger);
}

FText STtdHudWidget::GetNativeStatusText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA) return FText::FromString(TEXT("Connecting to OpenTTD…"));
    const ttd3d::sim::TileCoord Tile = PC->GetHoveredTile();
    const auto& Native = WA->GetNativeOpenTTDSnapshot();
    if (Native.NativeGameMode == 0)
    {
        return FText::FromString(TEXT("OPEN TTD MAIN MENU\nOpenTTD is ready. Start a new game, load a save, open a scenario, or choose another route."));
    }
    const ETtdToolMode Mode = PC->GetToolMode();
    ttd3d::presentation::NativeStatusHintKind HintKind = ttd3d::presentation::NativeStatusHintKind::Inspect;
    if (Mode == ETtdToolMode::PickOrderStation || Mode == ETtdToolMode::PickRoadOrder)
        HintKind = ttd3d::presentation::NativeStatusHintKind::OrderPick;
    else if (Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
             Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft || PC->bHasSelectedNativeDepot)
        HintKind = ttd3d::presentation::NativeStatusHintKind::BuyVehicle;
    else if (Mode != ETtdToolMode::Inspect)
        HintKind = (PC->IsRemoveMode() || Mode == ETtdToolMode::Dynamite)
            ? ttd3d::presentation::NativeStatusHintKind::Remove
            : ttd3d::presentation::NativeStatusHintKind::Build;

    const FString ContextLine = (HintKind == ttd3d::presentation::NativeStatusHintKind::Inspect && !PC->GetSelectedDescription().IsEmpty())
        ? PC->GetSelectedDescription()
        : FString(UTF8_TO_TCHAR(ttd3d::presentation::FormatNativeModeHint(HintKind, PC->bHasSelectedNativeDepot)));

    return FText::FromString(FString::Printf(
        TEXT("%04d-%02u-%02u  |  %s  |  Cash $%lld  |  Loan $%lld  |  %s%s  |  F1: pause  Space: dismiss\n"
             "%s  |  Tile: (%d, %d)  |  %s\n%s"),
        Native.CalendarYear, static_cast<uint32>(Native.CalendarMonth) + 1, Native.CalendarDay,
        Native.bCompanyValid ? TEXT("Connected") : TEXT("No active company"),
        Native.CompanyMoney, Native.CompanyLoan,
        Native.bPaused ? TEXT("Paused") : TEXT("Running"),
        Native.bFastForward ? TEXT(" (fast forward)") : TEXT(""),
        *PC->GetActiveModeStatusText(), Tile.x, Tile.y, *ContextLine, *WA->GetLastToastMessage()));
}

EVisibility STtdHudWidget::GetGameMenuVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    return (PC && PC->bShowGameMenu &&
        !(PC->IsNativeOpenTTDViewportMode() && WA && WA->GetNativeOpenTTDSnapshot().NativeGameMode == 0))
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeTitleVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || !PC->IsNativeOpenTTDViewportMode())
        return EVisibility::Collapsed;
    if (!WA->HasNativeRuntimeStateForCurrentSession())
        return EVisibility::Collapsed;
    const FTtdOpenTTDRegionSnapshot& Snapshot = WA->GetNativeOpenTTDSnapshot();
    if (Snapshot.NativeGameMode != 0)
    {
        NativeTitlePage = ENativeTitlePage::Home;
        return EVisibility::Collapsed;
    }
    if (PC->bShowNativeSaveLoadWindow ||
        PC->bShowOptionsWindow || PC->bShowNativeNewGRFManager)
        return EVisibility::Collapsed;
    return EVisibility::Visible;
}

TSharedRef<SWidget> STtdHudWidget::BuildNativeTitleLauncher()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    auto MakeButton = [this](const TCHAR* Label, TFunction<void(ATtdPlayerController*)> Action)
    {
        return SNew(SButton).OnClicked_Lambda([this, Action]() -> FReply
        {
            if (ATtdPlayerController* PC = OwnerController.Get()) Action(PC);
            return FReply::Handled();
        })[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(Label)) ];
    };
    auto BackButton = [this]()
    {
        return SNew(SButton).OnClicked_Lambda([this]() -> FReply
        {
            if (ATtdPlayerController* PC = OwnerController.Get()) PC->bShowHighScoreTable = false;
            NativeTitlePage = ENativeTitlePage::Home;
            if (NativeTitleFirstButton.IsValid())
            {
                NativeTitleLastFocusedPage = NativeTitlePage;
                bNativeTitleHasFocusedPage = true;
                return FReply::Handled().SetUserFocus(NativeTitleFirstButton.ToSharedRef(), EFocusCause::Navigation);
            }
            return FReply::Handled();
        })[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Back to Title"))) ];
    };

    return SNew(SBorder)
        .Visibility(this, &STtdHudWidget::GetNativeTitleVisibility)
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.68f))
        .HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SBorder).BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.07f, 0.11f, 0.14f, 0.97f)).Padding(FMargin(28.0f, 22.0f))
            [
                SNew(SBox).WidthOverride(800.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 20)).Text(FText::FromString(TEXT("TRANSPORT TYCOON 3D"))).ColorAndOpacity(FLinearColor(0.98f, 0.84f, 0.34f)) ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 14.0f)
                    [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("OpenTTD 16  |  Choose a game"))).ColorAndOpacity(FLinearColor(0.76f, 0.84f, 0.88f)) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                    [ SAssignNew(NativeTitleHomeBox, SVerticalBox).Visibility_Lambda([this]() { return NativeTitlePage == ENativeTitlePage::Home ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SAssignNew(NativeTitleFirstButton, SButton).OnClicked_Lambda([this]() -> FReply { InitializeNativeNewGameWorldOptions(); NativeTitlePage = ENativeTitlePage::NewGame; return FReply::Handled(); })[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("New Game Setup"))) ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Play Scenario..."), [](ATtdPlayerController* PC) { PC->OpenNativeFileDialog(1); }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Play Heightmap..."), [](ATtdPlayerController* PC) { PC->OpenNativeFileDialog(2); }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("New Scenario Editor"), [this](ATtdPlayerController*) { NativeTitlePage = ENativeTitlePage::Scenario; }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Edit Scenario..."), [](ATtdPlayerController* PC) { PC->OpenNativeFileDialog(1, true); }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Load Game..."), [](ATtdPlayerController* PC) { PC->OpenNativeSaveLoadDialog(false); }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Multiplayer"), [this](ATtdPlayerController*) { NativeTitlePage = ENativeTitlePage::Multiplayer; }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("High Scores"), [this](ATtdPlayerController* PC) { PC->bShowHighScoreTable = true; PC->NativeHighScoreProfile = 3; NativeTitlePage = ENativeTitlePage::HighScores; }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SButton).IsEnabled(false).ToolTipText(FText::FromString(TEXT("The content browser is currently unavailable. Custom NewGRF graphics are outside the current project scope.")))[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Online Content (Unavailable)"))) ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Options & Settings"), [](ATtdPlayerController* PC) { PC->bShowOptionsWindow = true; }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Help & OpenTTD Manual"), [](ATtdPlayerController*) { FPlatformProcess::LaunchURL(TEXT("https://wiki.openttd.org/en/Manual/"), nullptr, nullptr); }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Quit to Desktop"), [this](ATtdPlayerController*) { ShowQuitConfirmation(); }) ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SAssignNew(NativeTitleNewGameBox, SVerticalBox).Visibility_Lambda([this]() { return NativeTitlePage == ENativeTitlePage::NewGame ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("New Game Settings"))) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                        [
                            SNew(SBox)
                            .MaxDesiredHeight_Lambda([this]() { return FMath::Clamp(CachedViewportSize.Y - 220.0f, 260.0f, 560.0f); })
                            [ SNew(SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[ BuildNativeNewGameSettingsWidget() ] ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ MakeButton(TEXT("Start New Game"), [this](ATtdPlayerController*) { StartNativeTitleNewGame(); }) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ BackButton() ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SAssignNew(NativeTitleScenarioBox, SVerticalBox).Visibility_Lambda([this]() { return NativeTitlePage == ENativeTitlePage::Scenario ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SVerticalBox::Slot().AutoHeight()[ BuildNativeScenarioHeightmapButtons() ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)[ SNew(SBox).MaxDesiredHeight_Lambda([this]() { return FMath::Clamp(CachedViewportSize.Y - 260.0f, 240.0f, 520.0f); })[ SNew(SScrollBox) + SScrollBox::Slot()[ BuildNativeScenarioSetupWidget() ] ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ BackButton() ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SAssignNew(NativeTitleMultiplayerBox, SVerticalBox).Visibility_Lambda([this]() { return NativeTitlePage == ENativeTitlePage::Multiplayer ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)[ SNew(SBox).MaxDesiredHeight_Lambda([this]() { return FMath::Clamp(CachedViewportSize.Y - 240.0f, 240.0f, 540.0f); })[ SNew(SScrollBox) + SScrollBox::Slot()[ BuildNativeMultiplayerWidget() ] ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ BackButton() ] ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
                    [ SAssignNew(NativeTitleHighScoresBox, SVerticalBox).Visibility_Lambda([this]() { return NativeTitlePage == ENativeTitlePage::HighScores ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(this, &STtdHudWidget::GetMenuSubtitleText).AutoWrapText(true) ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ SNew(SButton).OnClicked_Lambda([this]() -> FReply { if (ATtdPlayerController* PC = OwnerController.Get()) PC->NativeHighScoreProfile = PC->NativeHighScoreProfile > 0 ? PC->NativeHighScoreProfile - 1 : 3; return FReply::Handled(); })[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text_Lambda([this]() { const ATtdPlayerController* PC = OwnerController.Get(); return FText::FromString(PC ? FString::Printf(TEXT("Change profile (current: %u)"), PC->NativeHighScoreProfile) : TEXT("Change profile")); }) ] ]
                        + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[ BackButton() ] ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 8.0f, 0.0f, 0.0f)
                    [ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 14)).Text(FText::FromString(TEXT("Keyboard: Tab / Shift+Tab to move, Enter or Space to select, Esc to go back."))).ColorAndOpacity(FLinearColor(0.68f, 0.74f, 0.78f)) ]
                ]
            ]
        ];
}

bool STtdHudWidget::StartNativeTitleNewGame()
{
    InitializeNativeNewGameWorldOptions();
    ATtdPlayerController* PC = OwnerController.Get();
    ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA) return false;

    FTtdOpenTTDNewGameOptions Options;
    Options.MapX = NativeNewGameMapX;
    Options.MapY = NativeNewGameMapY;
    Options.Landscape = NativeNewGameLandscape;
    Options.LandGenerator = NativeNewGameGenerator;
    Options.Smoothness = NativeNewGameSmoothness;
    Options.Variety = NativeNewGameVariety;
    Options.NumberTowns = NativeNewGameTowns;
    Options.IndustryDensity = NativeNewGameIndustries;
    Options.AverageHeight = NativeNewGameAverageHeight;
    Options.AmountOfRivers = NativeNewGameRivers;
    Options.TerrainType = NativeNewGameTerrainType;
    Options.SeaLakes = NativeNewGameSeaLakes;
    Options.CustomTerrainType = NativeNewGameCustomTerrain;
    Options.CustomSeaLevel = NativeNewGameCustomSeaLevel;
    Options.CustomTownNumber = NativeNewGameCustomTowns;
    Options.CustomIndustryNumber = NativeNewGameCustomIndustries;
    Options.GenerationSeed = NativeNewGameSeed;
    Options.StartingYear = NativeNewGameStartingYear;
    Options.SnowCoverage = NativeNewGameSnowCoverage;
    Options.DesertCoverage = NativeNewGameDesertCoverage;
    Options.WaterBorders = NativeNewGameWaterBorders;
    Options.WaterBorderPreset = NativeNewGameWaterBorderPreset;
    Options.FreeformEdges = bNativeNewGameFreeformEdges ? 1 : 0;

    if (!WA->StartNativeNewGame(Options))
    {
        WA->SetToast(TEXT("OpenTTD could not start the new game. Check the selected settings and try again."));
        return false;
    }
    NativeTitlePage = ENativeTitlePage::Home;
    return true;
}

TSharedRef<SWidget> STtdHudWidget::BuildQuitConfirmationWidget()
{
    const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    return SNew(SBorder)
        .Visibility_Lambda([this]() { return bShowQuitConfirmation ? EVisibility::Visible : EVisibility::Collapsed; })
        .BorderImage(WhiteBrush)
        .BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.76f))
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        [
            SNew(SBorder)
            .BorderImage(WhiteBrush)
            .BorderBackgroundColor(FLinearColor(0.07f, 0.11f, 0.14f, 0.99f))
            .Padding(FMargin(28.0f, 22.0f))
            [
                SNew(SBox).WidthOverride(420.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 8.0f)
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Quit TTD3D?"))).ColorAndOpacity(FLinearColor(0.98f, 0.84f, 0.34f)) ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 16.0f)
                    [ SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
                        {
                            if (bQuitConfirmationWaitingForNative)
                                return FText::FromString(TEXT("OpenTTD is applying its exit-save settings and closing safely..."));
                            if (!QuitConfirmationFailure.IsEmpty()) return FText::FromString(QuitConfirmationFailure);
                            return FText::FromString(TEXT("OpenTTD will close safely. Its gui.autosave_on_exit setting controls whether an exit autosave is made."));
                        }) ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(3.0f)
                        [
                            SAssignNew(QuitConfirmationCancelButton, SButton)
                            .IsEnabled_Lambda([this]() { return !bQuitConfirmationWaitingForNative; })
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() { return CancelQuitConfirmation(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Cancel"))) ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).Padding(3.0f)
                        [
                            SAssignNew(QuitConfirmationQuitButton, SButton)
                            .IsEnabled_Lambda([this]() { return !bQuitConfirmationWaitingForNative; })
                            .HAlign(HAlign_Center)
                            .OnClicked_Lambda([this]() { return ConfirmQuit(); })
                            [ SNew(STextBlock).Text(FText::FromString(TEXT("Quit to Desktop"))) ]
                        ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 10.0f, 0.0f, 0.0f)
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Tab to move · Enter or Space to select · Esc to cancel"))) ]
                ]
            ]
        ];
}

void STtdHudWidget::ShowQuitConfirmation()
{
    if (bShowQuitConfirmation) return;
    bQuitConfirmationWaitingForNative = false;
    QuitConfirmationFailure.Reset();
    if (ATtdPlayerController* PC = OwnerController.Get()) PC->bQuitConfirmationModalActive = true;
    QuitConfirmationReturnFocusTarget = FSlateApplication::IsInitialized()
        ? FSlateApplication::Get().GetKeyboardFocusedWidget()
        : nullptr;
    bShowQuitConfirmation = true;
    bQuitConfirmationHasFocus = false;
}

FReply STtdHudWidget::CancelQuitConfirmation()
{
    if (bQuitConfirmationWaitingForNative) return FReply::Handled();
    bShowQuitConfirmation = false;
    bQuitConfirmationHasFocus = false;
    if (ATtdPlayerController* PC = OwnerController.Get()) PC->bQuitConfirmationModalActive = false;
    if (QuitConfirmationReturnFocusTarget.IsValid())
    {
        return FReply::Handled().SetUserFocus(QuitConfirmationReturnFocusTarget.ToSharedRef(), EFocusCause::Navigation);
    }
    return FReply::Handled();
}

FReply STtdHudWidget::ConfirmQuit()
{
    if (bQuitConfirmationWaitingForNative) return FReply::Handled();
    ATtdPlayerController* PC = OwnerController.Get();
    ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA || !WA->RequestNativeQuit())
    {
        QuitConfirmationFailure = WA
            ? WA->GetNativeQuitFailure()
            : TEXT("OpenTTD is unavailable. The game was not closed.");
        return FReply::Handled();
    }
    QuitConfirmationFailure.Reset();
    bQuitConfirmationWaitingForNative = true;
    return FReply::Handled();
}

FReply STtdHudWidget::OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent)
{
    if (!bShowQuitConfirmation && GetNativeTitleVisibility() == EVisibility::Visible)
    {
        const TSharedPtr<SWidget> Target = GetNativeTitleInitialFocusTarget();
        if (Target.IsValid())
        {
            NativeTitleLastFocusedPage = NativeTitlePage;
            bNativeTitleHasFocusedPage = true;
            return FReply::Handled().SetUserFocus(Target.ToSharedRef(), EFocusCause::SetDirectly);
        }
    }
    return SCompoundWidget::OnFocusReceived(MyGeometry, InFocusEvent);
}

TSharedPtr<SWidget> STtdHudWidget::FindFirstNativeTitleFocusable(const TSharedRef<SWidget>& Root) const
{
    if (Root->GetVisibility() != EVisibility::Visible || !Root->IsEnabled()) return nullptr;

    if (const FChildren* Children = Root->GetChildren())
    {
        for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
        {
            SWidget& Child = *const_cast<SWidget*>(&Children->GetChildAt(ChildIndex).Get());
            const TSharedPtr<SWidget> Target = FindFirstNativeTitleFocusable(Child.AsShared());
            if (Target.IsValid()) return Target;
        }
    }

    return Root->SupportsKeyboardFocus() ? TSharedPtr<SWidget>(Root) : nullptr;
}

TSharedPtr<SWidget> STtdHudWidget::GetNativeTitleInitialFocusTarget() const
{
    TSharedPtr<SVerticalBox> PageBox;
    switch (NativeTitlePage)
    {
    case ENativeTitlePage::Home: PageBox = NativeTitleHomeBox; break;
    case ENativeTitlePage::NewGame: PageBox = NativeTitleNewGameBox; break;
    case ENativeTitlePage::Scenario: PageBox = NativeTitleScenarioBox; break;
    case ENativeTitlePage::Multiplayer: PageBox = NativeTitleMultiplayerBox; break;
    case ENativeTitlePage::HighScores: PageBox = NativeTitleHighScoresBox; break;
    }

    if (PageBox.IsValid())
    {
        const TSharedPtr<SWidget> Target = FindFirstNativeTitleFocusable(PageBox.ToSharedRef());
        if (Target.IsValid()) return Target;
    }
    return NativeTitleFirstButton;
}

void STtdHudWidget::Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime)
{
    SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
    const FVector2D LocalSize = AllottedGeometry.GetLocalSize();
    if (LocalSize.X >= 320.0 && LocalSize.Y >= 240.0)
    {
        CachedViewportSize = LocalSize;
    }
    if (ATtdPlayerController* PC = OwnerController.Get())
    {
        // Keep depot focus responsive when clicking a depot/hangar in the 3D world.
        const bool bDepotChanged = PC->bHasSelectedNativeDepot && (
            !bLastObservedSelectedDepot ||
            PC->SelectedNativeDepotTile.x != LastObservedDepotTileX ||
            PC->SelectedNativeDepotTile.y != LastObservedDepotTileY);
        if (bDepotChanged)
        {
            NativeDepotVehiclePage = 0;
            NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Depot);
        }
        bLastObservedSelectedDepot = PC->bHasSelectedNativeDepot;
        LastObservedDepotTileX = PC->SelectedNativeDepotTile.x;
        LastObservedDepotTileY = PC->SelectedNativeDepotTile.y;

        // Bring newly selected Train / Road / Ship vehicle panels to the foreground in the right dock,
        // and work around OpenNativeVehicleDetails opening bShowTrainListWindow for ships (type 2).
        if (PC->OpenShipId >= 0 && PC->OpenShipId != LastObservedOpenShipId)
        {
            if (PC->bShowTrainListWindow && PC->OpenTrainId < 0)
            {
                PC->bShowTrainListWindow = false;
                bShowNativeShipListWindow = true;
            }
            if (bShowNativeShipListWindow)
            {
                NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Fleet);
            }
        }
        else if (PC->OpenTrainId >= 0 && PC->OpenTrainId != LastObservedOpenTrainId && PC->bShowTrainListWindow)
        {
            NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Fleet);
        }
        else if (PC->OpenRoadVehId >= 0 && PC->OpenRoadVehId != LastObservedOpenRoadVehId && PC->bShowRoadVehListWindow)
        {
            NativeDepotDockFocusState = static_cast<uint8>(ttd3d::presentation::NativeDepotDockFocus::Fleet);
        }
        LastObservedOpenTrainId = PC->OpenTrainId;
        LastObservedOpenRoadVehId = PC->OpenRoadVehId;
        LastObservedOpenShipId = PC->OpenShipId;

        if (ATtdGameWorldActor* WA = PC->GetWorldActor())
        {
            if (WA->HasActiveNativeErrorPresentation())
            {
                const FString CurrentErr = WA->GetNativeErrorMessage();
                if (CurrentErr != LastObservedNativeErrorText)
                {
                    LastObservedNativeErrorText = CurrentErr;
                    NativeErrorBannerDismissAt = InCurrentTime + 6.0;
                }
                else if (NativeErrorBannerDismissAt > 0.0 && InCurrentTime >= NativeErrorBannerDismissAt)
                {
                    WA->DismissNativeErrorPresentation();
                    LastObservedNativeErrorText.Empty();
                    NativeErrorBannerDismissAt = 0.0;
                }
            }
            else
            {
                LastObservedNativeErrorText.Empty();
                NativeErrorBannerDismissAt = 0.0;
            }
        }
    }
    UpdateNativeMapSignWidgets();

    if (bQuitConfirmationWaitingForNative)
    {
        const ATtdPlayerController* PC = OwnerController.Get();
        const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
        if (!WA || !WA->IsNativeQuitRequestPending())
        {
            bQuitConfirmationWaitingForNative = false;
            QuitConfirmationFailure = WA
                ? WA->GetNativeQuitFailure()
                : TEXT("OpenTTD became unavailable before it could close.");
        }
    }

    if (bShowQuitConfirmation && !bQuitConfirmationHasFocus && QuitConfirmationCancelButton.IsValid() &&
        FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().SetKeyboardFocus(QuitConfirmationCancelButton.ToSharedRef(), EFocusCause::SetDirectly);
        bQuitConfirmationHasFocus = true;
    }

    const bool bTitleVisible = GetNativeTitleVisibility() == EVisibility::Visible;
    const bool bPageChanged = NativeTitlePage != NativeTitleLastFocusedPage;
    if (!bShowQuitConfirmation && bTitleVisible && (!bNativeTitleWasVisible || !bNativeTitleHasFocusedPage || bPageChanged) &&
        FSlateApplication::IsInitialized())
    {
        const TSharedPtr<SWidget> Target = GetNativeTitleInitialFocusTarget();
        if (Target.IsValid())
        {
            FSlateApplication::Get().SetKeyboardFocus(Target.ToSharedRef(), EFocusCause::SetDirectly);
            NativeTitleLastFocusedPage = NativeTitlePage;
            bNativeTitleHasFocusedPage = true;
        }
    }
    if (!bTitleVisible) bNativeTitleHasFocusedPage = false;
    bNativeTitleWasVisible = bTitleVisible;
}

FReply STtdHudWidget::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
    if (bShowQuitConfirmation)
    {
        if (InKeyEvent.GetKey() == EKeys::Escape)
        {
            if (ATtdPlayerController* PC = OwnerController.Get())
                PC->MarkNativeEscapeConsumedBySlate();
            return bQuitConfirmationWaitingForNative ? FReply::Handled() : CancelQuitConfirmation();
        }
        if (InKeyEvent.GetKey() == EKeys::Tab && QuitConfirmationCancelButton.IsValid() && QuitConfirmationQuitButton.IsValid())
        {
            const TSharedPtr<SWidget> Focused = FSlateApplication::IsInitialized()
                ? FSlateApplication::Get().GetKeyboardFocusedWidget()
                : nullptr;
            const TSharedPtr<SWidget> Target = Focused == QuitConfirmationCancelButton
                ? StaticCastSharedPtr<SWidget>(QuitConfirmationQuitButton)
                : StaticCastSharedPtr<SWidget>(QuitConfirmationCancelButton);
            FSlateApplication::Get().SetKeyboardFocus(Target.ToSharedRef(), EFocusCause::Navigation);
            return FReply::Handled();
        }
    }

    ATtdPlayerController* PC = OwnerController.Get();
    if (PC && GetNativeTitleVisibility() == EVisibility::Visible && InKeyEvent.GetKey() == EKeys::Escape)
    {
        PC->MarkNativeEscapeConsumedBySlate();
        if (NativeTitlePage != ENativeTitlePage::Home)
        {
            PC->bShowHighScoreTable = false;
            NativeTitlePage = ENativeTitlePage::Home;
            if (NativeTitleFirstButton.IsValid())
            {
                NativeTitleLastFocusedPage = NativeTitlePage;
                bNativeTitleHasFocusedPage = true;
                return FReply::Handled().SetUserFocus(NativeTitleFirstButton.ToSharedRef(), EFocusCause::Navigation);
            }
        }
        return FReply::Handled();
    }
    if (!bShowQuitConfirmation && PC && InKeyEvent.GetKey() == EKeys::Escape &&
        PC->OpenNativeMapSignId != Ttd3dBridge::MAP_SIGN_NONE)
    {
        PC->MarkNativeEscapeConsumedBySlate();
        PC->CloseNativeMapSignEditor();
        return FReply::Handled();
    }
    if (!bShowQuitConfirmation && PC &&
        PC->HandleNativeTransparencyKey(InKeyEvent.GetKey(), InKeyEvent.GetModifierKeys(), InKeyEvent.IsRepeat()))
    {
        return FReply::Handled();
    }
    return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

EVisibility STtdHudWidget::GetOptionsVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowOptionsWindow) ? EVisibility::Visible : EVisibility::Collapsed;
}

void STtdHudWidget::RefreshNativeEntityDirectoryCache() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA) { NativeEntityDirectoryCache.Reset(); return; }
    const uint32 Revision = WA->GetNativeEntityDirectoryRevision();
    if (NativeEntityDirectoryCacheRevision == Revision && NativeEntityDirectoryCacheKind == PC->NativeEntityDirectoryKind &&
        NativeEntityDirectoryCacheSort == PC->NativeEntityDirectorySortMode && NativeEntityDirectoryCacheSearch == PC->NativeEntityDirectorySearch) return;
    NativeEntityDirectoryCache.Reset();
    const FString Needle = PC->NativeEntityDirectorySearch.TrimStartAndEnd();
    for (const auto& Entity : WA->GetNativeEntityDirectory())
    {
        if (PC->NativeEntityDirectoryKind != 0 && Entity.kind != PC->NativeEntityDirectoryKind) continue;
        const FString Name = UTF8_TO_TCHAR(Entity.name);
        if (!Needle.IsEmpty() && !Name.Contains(Needle, ESearchCase::IgnoreCase)) continue;
        NativeEntityDirectoryCache.Add(Entity);
    }
    const int32 SortMode = PC->NativeEntityDirectorySortMode;
    NativeEntityDirectoryCache.Sort([SortMode](const auto& A, const auto& B)
    {
        if (SortMode == 0)
        {
            const int32 NameOrder = FCString::Stricmp(UTF8_TO_TCHAR(A.name), UTF8_TO_TCHAR(B.name));
            return NameOrder == 0 ? (A.kind == B.kind ? A.id < B.id : A.kind < B.kind) : NameOrder < 0;
        }
        const uint32 ScoreA = A.kind == 1 ? A.metric_b : A.metric_a;
        const uint32 ScoreB = B.kind == 1 ? B.metric_b : B.metric_a;
        return ScoreA == ScoreB ? FCString::Stricmp(UTF8_TO_TCHAR(A.name), UTF8_TO_TCHAR(B.name)) < 0 : ScoreA > ScoreB;
    });
    NativeEntityDirectoryCacheSearch = PC->NativeEntityDirectorySearch;
    NativeEntityDirectoryCacheKind = PC->NativeEntityDirectoryKind;
    NativeEntityDirectoryCacheSort = PC->NativeEntityDirectorySortMode;
    NativeEntityDirectoryCacheRevision = Revision;
}

const Ttd3dBridge::NativeEntityRecord* STtdHudWidget::GetNativeEntityDirectoryEntry(int32 RowIndex) const
{
    const auto* PC = OwnerController.Get();
    if (!PC || RowIndex < 0) return nullptr;
    RefreshNativeEntityDirectoryCache();
    const int32 Index = PC->NativeEntityDirectoryPage * 16 + RowIndex;
    return NativeEntityDirectoryCache.IsValidIndex(Index) ? &NativeEntityDirectoryCache[Index] : nullptr;
}

int32 STtdHudWidget::GetNativeEntityDirectoryFilteredCount() const
{
    RefreshNativeEntityDirectoryCache();
    return NativeEntityDirectoryCache.Num();
}

FText STtdHudWidget::GetNativeEntityDirectoryRowText(int32 RowIndex) const
{
    const auto* Entity = GetNativeEntityDirectoryEntry(RowIndex);
    if (!Entity) return FText::GetEmpty();
    const FString Name = UTF8_TO_TCHAR(Entity->name);
    if (Entity->kind == 3)
    {
        const bool bGrowing = (Entity->reserved & Ttd3dBridge::TOWN_ENTITY_FLAG_IS_GROWING) != 0;
        const bool bCity = (Entity->reserved & Ttd3dBridge::TOWN_ENTITY_FLAG_IS_CITY) != 0;
        const uint32 GrowthDays = Entity->metric_d >> 16;
        const bool bHasRating = (Entity->reserved & Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_RATING) != 0;
        const int16 LocalRating = static_cast<int16>(Entity->metric_d & 0xFFFFu);
        const FString GrowthStr = bGrowing ? FString::Printf(TEXT("grows %ud"), GrowthDays) : TEXT("stopped");
        const FString RatingStr = bHasRating ? FString(FormatNativeTownRatingTier(LocalRating)) : TEXT("no rating");
        return FText::FromString(FString::Printf(TEXT("%s%s  ·  pop %u  ·  houses %u  ·  %s  ·  %s"),
            *Name, bCity ? TEXT(" (City)") : TEXT(""), Entity->metric_a, Entity->metric_b, *GrowthStr, *RatingStr));
    }
    if (Entity->kind == 2)
    {
        const uint32 ProdLevel = Entity->metric_c & 0xFFu;
        const uint32 ProdLevelPct = (ProdLevel * 100u + 8u) / 16u;
        const bool bClosing = (Entity->reserved & Ttd3dBridge::INDUSTRY_ENTITY_FLAG_CLOSING) != 0;
        return FText::FromString(FString::Printf(TEXT("%s  ·  rate %u  ·  level %u%%%s  ·  waiting %u"),
            *Name, Entity->metric_a, ProdLevelPct, bClosing ? TEXT(" [Closing]") : TEXT(""), Entity->metric_b));
    }
    return FText::FromString(FString::Printf(TEXT("%s  ·  waiting %u  ·  rating %u%%"), *Name, Entity->metric_b, (Entity->metric_c * 101u) >> 8));
}

FText STtdHudWidget::GetNativeEntityDirectoryDetailsText() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->SelectedNativeEntityId == UINT32_MAX) return FText::FromString(TEXT("Select a town, industry or station to see its native metrics and navigate."));
    const auto& LiveEntities = WA->GetNativeOpenTTDSnapshot().Entities;
    const auto MatchSelected = [PC](const auto& Row)
    {
        return Row.kind == PC->SelectedNativeEntityKind && Row.id == PC->SelectedNativeEntityId;
    };
    const auto* Entity = LiveEntities.FindByPredicate(MatchSelected);
    if (!Entity) Entity = WA->GetNativeEntityDirectory().FindByPredicate(MatchSelected);
    if (!Entity) return FText::FromString(TEXT("Selected entity is no longer in the current directory."));
    FString ParentName = TEXT("None");
    if (Entity->parent_id != UINT32_MAX)
    {
        const auto MatchParentTown = [Entity](const auto& Row) { return Row.kind == 3 && Row.id == Entity->parent_id; };
        if (const auto* LiveTown = LiveEntities.FindByPredicate(MatchParentTown))
            ParentName = UTF8_TO_TCHAR(LiveTown->name);
        else if (const auto* Town = WA->GetNativeEntityDirectory().FindByPredicate(MatchParentTown))
            ParentName = UTF8_TO_TCHAR(Town->name);
        else ParentName = FString::Printf(TEXT("#%u"), Entity->parent_id);
    }
    if (Entity->kind == 3)
    {
        const bool bGrowing = (Entity->reserved & Ttd3dBridge::TOWN_ENTITY_FLAG_IS_GROWING) != 0;
        const bool bFunded = (Entity->reserved & Ttd3dBridge::TOWN_ENTITY_FLAG_FUNDED_BUILDINGS) != 0;
        const bool bHasRating = (Entity->reserved & Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_RATING) != 0;
        const uint16 GrowthRate = static_cast<uint16>(Entity->metric_c & 0xFFFFu);
        const uint16 GrowCounter = static_cast<uint16>(Entity->metric_c >> 16);
        const uint32 GrowthDays = Entity->metric_d >> 16;
        const int16 LocalRating = static_cast<int16>(Entity->metric_d & 0xFFFFu);
        const FString GrowthDesc = bGrowing
            ? FString::Printf(TEXT("growing every %u days (rate %u, next %u ticks%s)"), GrowthDays, GrowthRate, GrowCounter, bFunded ? TEXT(", funded") : TEXT(""))
            : TEXT("not growing");
        const FString RatingDesc = bHasRating
            ? FString::Printf(TEXT("%s (%d)"), FormatNativeTownRatingTier(LocalRating), LocalRating)
            : TEXT("None");
        return FText::FromString(FString::Printf(
            TEXT("Town %s | pop %u | houses %u | %s | Local rating: %s | map tile (%d, %d)"),
            UTF8_TO_TCHAR(Entity->name), Entity->metric_a, Entity->metric_b, *GrowthDesc, *RatingDesc, Entity->tile_x, Entity->tile_y));
    }
    if (Entity->kind == 2)
    {
        const uint32 ProdLevel = Entity->metric_c & 0xFFu;
        const uint32 ProdLevelPct = (ProdLevel * 100u + 8u) / 16u;
        const uint32 ProdCount = (Entity->metric_c >> 16) & 0xFFu;
        const uint32 AccCount = (Entity->metric_c >> 24) & 0xFFu;
        FString Summary = FString::Printf(
            TEXT("Industry %s | town %s | level %u%% | accepts %u, produces %u cargos | rate sum %u | waiting %u | map tile (%d, %d)"),
            UTF8_TO_TCHAR(Entity->name), *ParentName, ProdLevelPct, AccCount, ProdCount, Entity->metric_a, Entity->metric_b, Entity->tile_x, Entity->tile_y);
        if (const auto* Detail = WA->GetNativeIndustryDetail(Entity->id))
        {
            for (uint32 i = 0; i < Detail->produced_count; ++i)
            {
                const auto& P = Detail->produced[i];
                Summary += FString::Printf(TEXT("\nProduces %s: %u last period (%u%% transported)"),
                    UTF8_TO_TCHAR(P.cargo_name), P.production_last_month, P.pct_transported_last_month);
            }
        }
        return FText::FromString(Summary);
    }
    if (Entity->kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint))
    {
        const TCHAR* TypeName = Entity->metric_b == 6 ? TEXT("buoy") :
            (Entity->metric_b == 8 ? TEXT("road waypoint") : TEXT("rail waypoint"));
        const FString Owner = Entity->owner == 0xFF ? TEXT("neutral") : FString::Printf(TEXT("company %u"), Entity->owner + 1);
        const auto* Detail = WA->GetNativeWaypointDetail(Entity->id);
        const FString Rename = Detail && (Detail->flags & Ttd3dBridge::WAYPOINT_DETAIL_CAN_RENAME) != 0
            ? TEXT("rename available") : TEXT("read-only");
        return FText::FromString(FString::Printf(TEXT("Waypoint %s | %s | %s | owner %s | map tile (%d, %d)"),
            UTF8_TO_TCHAR(Entity->name), TypeName, *Rename, *Owner, Entity->tile_x, Entity->tile_y));
    }
    uint32 AcceptedCargoCount = 0;
    for (uint64 Mask = Entity->cargo_acceptance_mask; Mask != 0; Mask >>= 1) AcceptedCargoCount += Mask & 1;
    FString Details = FString::Printf(TEXT("Station %s | town %s | facilities 0x%X | waiting %u | average rating %u%% | accepted cargos %u | map tile (%d, %d)"), UTF8_TO_TCHAR(Entity->name), *ParentName, Entity->metric_a, Entity->metric_b, (Entity->metric_c * 101u) >> 8, AcceptedCargoCount, Entity->tile_x, Entity->tile_y);
    uint32 CargoRows = 0;
    for (const auto& Cargo : WA->GetNativeOpenTTDSnapshot().StationCargo)
    {
        if (Cargo.station_id != Entity->id) continue;
        const auto* CargoDefinition = WA->GetNativeOpenTTDSnapshot().Cargos.FindByPredicate([&Cargo](const auto& Row) { return Row.cargo_type == Cargo.cargo_type; });
        const FString CargoName = CargoDefinition ? UTF8_TO_TCHAR(CargoDefinition->name) : FString::Printf(TEXT("Cargo %u"), Cargo.cargo_type);
        if ((Cargo.flags & 0x02) != 0)
            Details += FString::Printf(TEXT("\n%s: waiting %u, rating %u%%"), *CargoName, Cargo.waiting, (static_cast<uint32>(Cargo.rating) * 101u) >> 8);
        else
            Details += FString::Printf(TEXT("\n%s: waiting %u, no rating"), *CargoName, Cargo.waiting);
        ++CargoRows;
    }
    if (CargoRows == 0) Details += TEXT("\nPer-cargo waiting and ratings appear when the station's native map region is visible.");
    return FText::FromString(Details);
}
FReply STtdHudWidget::NavigateNativeEntityDirectoryRow(int32 RowIndex)
{
    const auto* Entity = GetNativeEntityDirectoryEntry(RowIndex);
    auto* PC = OwnerController.Get();
    if (Entity && PC)
    {
        PC->SelectedNativeEntityKind = Entity->kind;
        PC->SelectedNativeEntityId = Entity->id;
        PC->JumpCameraToTile(ttd3d::sim::TileCoord{Entity->tile_x, Entity->tile_y});
        if (auto* WA = PC->GetWorldActor())
        {
            if (Entity->kind == 3)
            {
                WA->RequestNativeTownDetail(Entity->id, false);
                if (PC->OpenNativeTownId >= 0) PC->OpenNativeTownDetail(Entity->id, false);
            }
            else if (Entity->kind == 2)
            {
                WA->RequestNativeIndustryDetail(Entity->id, false);
                if (PC->OpenNativeIndustryId >= 0) PC->OpenNativeIndustryDetail(Entity->id, false);
            }
            else if (Entity->kind == 4 && PC->OpenNativeWaypointId >= 0)
            {
                PC->OpenNativeWaypointDetail(Entity->id, false);
            }
        }
    }
    return FReply::Handled();
}

EVisibility STtdHudWidget::GetNativeTownDetailVisibility() const
{
    const auto* PC = OwnerController.Get();
    return PC && PC->IsNativeOpenTTDViewportMode() && PC->OpenNativeTownId >= 0
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeIndustryDetailVisibility() const
{
    const auto* PC = OwnerController.Get();
    return PC && PC->IsNativeOpenTTDViewportMode() && PC->OpenNativeIndustryId >= 0
        ? EVisibility::Visible : EVisibility::Collapsed;
}

FText STtdHudWidget::GetNativeTownDetailText() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->OpenNativeTownId < 0) return FText::GetEmpty();
    const uint32 TownId = static_cast<uint32>(PC->OpenNativeTownId);
    const auto* Detail = WA->GetNativeTownDetail(TownId);
    if (!Detail)
    {
        return FText::FromString(WA->IsNativeTownDetailLoading(TownId)
            ? TEXT("Loading native OpenTTD town details...")
            : TEXT("Town details unavailable in current OpenTTD state."));
    }
    const bool bGrowing = (Detail->flags & Ttd3dBridge::TOWN_ENTITY_FLAG_IS_GROWING) != 0;
    const bool bFunded = Detail->fund_buildings_months > 0;
    const bool bCustomGrowth = (Detail->flags & Ttd3dBridge::TOWN_DETAIL_FLAG_CUSTOM_GROWTH) != 0;
    const bool bWallclock = (Detail->flags & Ttd3dBridge::TOWN_DETAIL_FLAG_WALLCLOCK_UNITS) != 0;
    const TCHAR* PeriodName = bWallclock ? TEXT("last minute") : TEXT("last month");

    FString Text = FString::Printf(TEXT("Population: %u  |  Houses: %u  |  Tile: (%d, %d)\n"),
        Detail->population, Detail->num_houses, Detail->tile_x, Detail->tile_y);
    if (bGrowing)
    {
        Text += FString::Printf(TEXT("Growth: Grows every %u days (rate %u ticks, next in %u ticks)"),
            Detail->growth_days, Detail->growth_rate, Detail->grow_counter);
        if (bFunded) Text += FString::Printf(TEXT(" [Funded: %u mo]"), Detail->fund_buildings_months);
        if (bCustomGrowth) Text += TEXT(" [Custom/GS]");
        Text += TEXT("\n");
    }
    else
    {
        Text += TEXT("Growth: Town is not growing\n");
    }
    if (Detail->road_build_months > 0)
    {
        Text += FString::Printf(TEXT("Road reconstruction active: %u months remaining\n"), Detail->road_build_months);
    }
    Text += FString::Printf(TEXT("Local company rating: %s"), UTF8_TO_TCHAR(Detail->local_rating_label));
    if ((Detail->flags & Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_RATING) != 0)
        Text += FString::Printf(TEXT(" (%d)"), Detail->local_rating);
    if ((Detail->flags & Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_STATUE) != 0) Text += TEXT(" [Statue]");
    if ((Detail->flags & Ttd3dBridge::TOWN_ENTITY_FLAG_LOCAL_EXCLUSIVE) != 0)
        Text += FString::Printf(TEXT(" [Exclusive: %u mo]"), Detail->exclusive_counter);
    else if ((Detail->flags & Ttd3dBridge::TOWN_ENTITY_FLAG_OTHER_EXCLUSIVE) != 0)
        Text += FString::Printf(TEXT(" [Other exclusive: %u mo]"), Detail->exclusive_counter);
    if (Detail->local_unwanted_months > 0)
        Text += FString::Printf(TEXT(" [Bribe caught: %u mo]"), Detail->local_unwanted_months);
    Text += TEXT("\n");

    if ((Detail->flags & Ttd3dBridge::TOWN_DETAIL_FLAG_NOISE_ENABLED) != 0)
    {
        Text += FString::Printf(TEXT("Airport noise: %u / %u\n"), Detail->noise_reached, Detail->max_noise);
    }

    if (Detail->supplied_count > 0)
    {
        Text += FString::Printf(TEXT("Supplied (%s):\n"), PeriodName);
        for (uint32 i = 0; i < Detail->supplied_count; ++i)
        {
            const auto& S = Detail->supplied[i];
            Text += FString::Printf(TEXT("  %s: %u / %u (%u%% transported) | current: %u / %u\n"),
                UTF8_TO_TCHAR(S.cargo_name), S.transported_last_month, S.production_last_month,
                S.pct_transported_last_month, S.transported_this_month, S.production_this_month);
            if (S.history_count > 0)
            {
                Text += TEXT("    History (oldest -> recent): ");
                const uint32 Show = FMath::Min<uint32>(S.history_count, 8u);
                for (uint32 h = S.history_count - Show; h < S.history_count; ++h)
                {
                    Text += FString::Printf(TEXT("%u/%u "), S.transported_history[h], S.production_history[h]);
                }
                Text += TEXT("\n");
            }
        }
    }

    if (Detail->goal_count > 0)
    {
        Text += TEXT("Cargo required for town growth:\n");
        for (uint32 i = 0; i < Detail->goal_count; ++i)
        {
            const auto& G = Detail->goals[i];
            const bool bGeneral = (G.flags & 0x01u) != 0;
            const bool bMet = (G.flags & 0x02u) != 0;
            const bool bWinterOnly = (G.flags & 0x04u) != 0;
            if (bGeneral)
            {
                Text += FString::Printf(TEXT("  %s: %s\n"), UTF8_TO_TCHAR(G.cargo_name),
                    bMet ? TEXT("delivered") : (bWinterOnly ? TEXT("required in winter") : TEXT("required")));
            }
            else
            {
                Text += FString::Printf(TEXT("  %s: %u / %u (%s)\n"), UTF8_TO_TCHAR(G.cargo_name),
                    G.delivered_last_month, G.goal, bMet ? TEXT("met") : TEXT("required"));
            }
        }
    }
    return FText::FromString(Text.TrimEnd());
}

FText STtdHudWidget::GetNativeTownAuthorityRatingsText() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    const auto* Detail = (PC && WA && PC->OpenNativeTownId >= 0) ? WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) : nullptr;
    if (!Detail) return FText::FromString(TEXT("Ratings unavailable."));
    if (Detail->rating_count == 0) return FText::FromString(TEXT("No companies have a rating in this town yet."));
    FString Text = TEXT("Company ratings:\n");
    for (uint32 i = 0; i < Detail->rating_count; ++i)
    {
        const auto& R = Detail->ratings[i];
        Text += FString::Printf(TEXT("  %s: %s (%d)"), UTF8_TO_TCHAR(R.company_name), UTF8_TO_TCHAR(R.rating_label), R.rating);
        if ((R.flags & 0x01u) != 0) Text += TEXT(" [You]");
        if ((R.flags & 0x02u) != 0) Text += TEXT(" [Exclusive]");
        if ((R.flags & 0x04u) != 0) Text += TEXT(" [Statue]");
        if ((R.flags & 0x08u) != 0) Text += TEXT(" [Unwanted]");
        Text += TEXT("\n");
    }
    return FText::FromString(Text.TrimEnd());
}

FText STtdHudWidget::GetNativeTownAuthorityActionInfoText() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    const auto* Detail = (PC && WA && PC->OpenNativeTownId >= 0) ? WA->GetNativeTownDetail(static_cast<uint32>(PC->OpenNativeTownId)) : nullptr;
    if (!Detail || PC->SelectedNativeTownAction >= Detail->action_count)
        return FText::FromString(TEXT("Select a Local Authority action above."));
    const uint32 TownId = static_cast<uint32>(PC->OpenNativeTownId);
    const auto& Act = Detail->actions[PC->SelectedNativeTownAction];
    const auto& Snap = WA->GetNativeOpenTTDSnapshot();
    FString Text = FString::Printf(TEXT("%s\nNative cost: $%lld"), UTF8_TO_TCHAR(Act.description), Act.cost);
    if (!Snap.bCompanyValid || Snap.NativeGameMode != 1)
    {
        Text += TEXT("\nActions require an active company in a normal game.");
    }
    else if ((Act.flags & 0x02u) == 0)
    {
        Text += TEXT("\nCurrently unavailable according to OpenTTD Local Authority rules.");
    }
    int64 QuoteCost = 0;
    bool bQuoteAllowed = false;
    FString QuoteError;
    if (WA->HasNativeTownActionQuote(TownId, PC->SelectedNativeTownAction, QuoteCost, bQuoteAllowed, QuoteError))
    {
        Text += bQuoteAllowed
            ? FString::Printf(TEXT("\nLast OpenTTD quote: $%lld (allowed, not executed)"), QuoteCost)
            : FString::Printf(TEXT("\nLast OpenTTD quote: rejected (%s)"), *QuoteError);
    }
    const FString Feedback = WA->GetLastNativeTownActionFeedback(TownId);
    if (!Feedback.IsEmpty()) Text += FString::Printf(TEXT("\nLast result: %s"), *Feedback);
    return FText::FromString(Text);
}

FText STtdHudWidget::GetNativeIndustryDetailText() const
{
    const auto* PC = OwnerController.Get();
    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->OpenNativeIndustryId < 0) return FText::GetEmpty();
    const uint32 IndustryId = static_cast<uint32>(PC->OpenNativeIndustryId);
    const auto* Detail = WA->GetNativeIndustryDetail(IndustryId);
    if (!Detail)
    {
        return FText::FromString(WA->IsNativeIndustryDetailLoading(IndustryId)
            ? TEXT("Loading native OpenTTD industry details...")
            : TEXT("Industry details unavailable in current OpenTTD state."));
    }
    const bool bClosing = (Detail->flags & Ttd3dBridge::INDUSTRY_ENTITY_FLAG_CLOSING) != 0;
    const bool bWallclock = (Detail->flags & Ttd3dBridge::INDUSTRY_DETAIL_FLAG_WALLCLOCK_UNITS) != 0;
    const TCHAR* PeriodName = bWallclock ? TEXT("last minute") : TEXT("last month");
    FString Text;
    if (bClosing) Text += TEXT("WARNING: Industry has announced imminent closure!\n");
    Text += FString::Printf(TEXT("Type: %s  |  Town: %s\n"),
        UTF8_TO_TCHAR(Detail->type_name),
        Detail->town_name[0] != '\0' ? UTF8_TO_TCHAR(Detail->town_name) : TEXT("None"));
    Text += FString::Printf(TEXT("Footprint: %u x %u at (%d, %d)  |  Centre: (%d, %d)\n"),
        Detail->width, Detail->height, Detail->tile_x, Detail->tile_y, Detail->centre_tile_x, Detail->centre_tile_y);
    Text += FString::Printf(TEXT("Production level: %u%% (native level %u)\n"), Detail->prod_level_pct, Detail->prod_level);

    if (Detail->accepted_count > 0)
    {
        Text += TEXT("\nCargo accepted:\n");
        for (uint32 i = 0; i < Detail->accepted_count; ++i)
        {
            const auto& A = Detail->accepted[i];
            const bool bStockpiling = (A.flags & 0x01u) != 0;
            const bool bHasHistory = (A.flags & 0x02u) != 0;
            Text += FString::Printf(TEXT("  %s"), UTF8_TO_TCHAR(A.cargo_name));
            if (bStockpiling) Text += FString::Printf(TEXT("  (waiting: %u)"), A.waiting);
            if (bHasHistory) Text += FString::Printf(TEXT("  [%s: %u, current: %u]"), PeriodName, A.accepted_last_month, A.accepted_this_month);
            Text += TEXT("\n");
        }
    }
    else
    {
        Text += TEXT("\nCargo accepted: None\n");
    }

    if (Detail->produced_count > 0)
    {
        const auto& First = Detail->produced[0];
        Text += FString::Printf(TEXT("\nCargo produced (%s):\n"), PeriodName);
        for (uint32 i = 0; i < Detail->produced_count; ++i)
        {
            const auto& P = Detail->produced[i];
            Text += FString::Printf(
                TEXT("  %s: %u produced, %u transported (%u%%) | current: %u/%u | rate %u | waiting %u\n"),
                UTF8_TO_TCHAR(P.cargo_name), P.production_last_month, P.transported_last_month,
                P.pct_transported_last_month, P.transported_this_month, P.production_this_month,
                P.rate, P.waiting);
            if (P.history_count > 0)
            {
                Text += TEXT("    History (oldest -> recent): ");
                const uint32 Show = FMath::Min<uint32>(P.history_count, 8u);
                for (uint32 h = P.history_count - Show; h < P.history_count; ++h)
                {
                    Text += FString::Printf(TEXT("%u/%u "), P.transported_history[h], P.production_history[h]);
                }
                Text += TEXT("\n");
            }
        }
    }
    else
    {
        Text += TEXT("\nCargo produced: None\n");
    }
    return FText::FromString(Text.TrimEnd());
}

EVisibility STtdHudWidget::GetNativeEntityDirectoryVisibility() const
{
    const auto* PC = OwnerController.Get();
    return PC && PC->IsNativeOpenTTDViewportMode() && PC->bShowNativeEntityDirectory ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetTownListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowTownListWindow) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetIndustryListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowIndustryListWindow) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetRoadVehListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowRoadVehListWindow) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetRoadDepotWindowVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->OpenRoadDepotId >= 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetRoadVehWindowVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->OpenRoadVehId >= 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetRailToolbarVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowRailToolbar) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetRoadToolbarVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowRoadToolbar) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetLandscapeToolbarVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowLandscapeToolbar) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetFinancesVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowFinancesWindow) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetTrainListVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->bShowTrainListWindow) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetDepotWindowVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->OpenDepotId >= 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetTrainWindowVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && PC->OpenTrainId >= 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetStationWindowVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return (PC && !PC->IsNativeOpenTTDViewportMode() && PC->OpenStationId >= 0)
        ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STtdHudWidget::GetNativeStationWindowVisibility() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    if (!PC || !PC->IsNativeOpenTTDViewportMode() || PC->OpenStationId < 0)
        return EVisibility::Collapsed;
    // Defer the overlapping right-side station card while an airport hangar depot panel is focused.
    if (PC->bHasSelectedNativeDepot && PC->SelectedNativeDepotVehicleType == 3 &&
        GetActiveNativeDepotVehicleType() == 3)
    {
        const auto Focus = static_cast<ttd3d::presentation::NativeDepotDockFocus>(NativeDepotDockFocusState);
        if (ttd3d::presentation::ShouldShowRightDockDepot(true, HasOpenRightDockFleetPanel(), Focus))
            return EVisibility::Collapsed;
    }
    return EVisibility::Visible;
}

FText STtdHudWidget::GetStatusBarText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::FromString(TEXT("TTD3D Loading..."));

    const auto& Snap = WA->GetSnapshot();
    int64 Cash = 0;
    int64 Loan = 0;
    uint64 Delivered = 0;
    if (!Snap.companies.empty())
    {
        Cash = Snap.companies[0].cash;
        Loan = Snap.companies[0].loan;
        Delivered = Snap.companies[0].total_delivered_units;
    }
    return FText::FromString(FString::Printf(
        TEXT("%04d-%02u-%02u  |  Cash: $%lld  |  Loan: $%lld  |  Trains: %llu  |  Delivered: %llu"),
        Snap.year,
        static_cast<uint32>(Snap.month + 1),
        static_cast<uint32>(Snap.day + 1),
        Cash,
        Loan,
        static_cast<unsigned long long>(Snap.trains.size()),
        static_cast<unsigned long long>(Delivered)));
}

FText STtdHudWidget::GetBottomDateText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::FromString(TEXT("1950-01-01"));
    const auto& Snap = WA->GetSnapshot();
    return FText::FromString(FString::Printf(
        TEXT("%04d-%02u-%02u"),
        Snap.year,
        static_cast<uint32>(Snap.month + 1),
        static_cast<uint32>(Snap.day + 1)));
}

FText STtdHudWidget::GetBottomStatusText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA) return FText::GetEmpty();

    const auto Hover = PC->GetHoveredTile();
    const FString Cost = PC->GetEstimatedToolCostText();
    const FString CostSuffix = Cost.IsEmpty() ? FString() : FString::Printf(TEXT(" | %s"), *Cost);
    return FText::FromString(FString::Printf(
        TEXT("Tool: %s [Facing: %s]%s  |  Tile: (%d, %d)  |  %s\n%s"),
        *PC->GetToolModeName(),
        *PC->GetPlacementFacingName(),
        *CostSuffix,
        Hover.x,
        Hover.y,
        *WA->GetLastToastMessage(),
        *PC->GetSelectedDescription()));
}

FText STtdHudWidget::GetBottomCashText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA || WA->GetSnapshot().companies.empty()) return FText::FromString(TEXT("$0"));
    return FText::FromString(FString::Printf(TEXT("Cash: $%lld"), WA->GetSnapshot().companies[0].cash));
}

FText STtdHudWidget::GetRotateButtonText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return FText::FromString(FString::Printf(
        TEXT("Rotate [%s]: %s"),
        PC && PC->IsNativeOpenTTDViewportMode() ? TEXT("Shift+X") : TEXT("X"),
        PC ? *PC->GetPlacementFacingName() : TEXT("E")));
}

FText STtdHudWidget::GetMenuSubtitleText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::GetEmpty();
    if (!WA->bConnectToOpenTTD)
    {
        return FText::FromString(TEXT("LEGACY SIMULATION DEMO — not OpenTTD-authoritative. Remove -TTD3DDemoSimulation to play the native game."));
    }
    if (PC->IsNativeOpenTTDViewportMode())
    {
        const FTtdOpenTTDRegionSnapshot& Snapshot = WA->GetNativeOpenTTDSnapshot();
        if (Snapshot.NativeGameMode == 0)
        {
            if (!WA->IsNativeBridgeConnected())
            {
                const FString LastMessage = WA->GetLastToastMessage();
                return FText::FromString(LastMessage.IsEmpty()
                    ? TEXT("Connecting to bridge-enabled OpenTTD…\nThe 3D world and game controls will appear when the native game is ready.")
                    : FString::Printf(TEXT("%s\nWaiting for the OpenTTD bridge."), *LastMessage));
            }
            if (PC->bShowHighScoreTable)
            {
                static const TCHAR* ProfileNames[] = { TEXT("Easy"), TEXT("Medium"), TEXT("Hard"), TEXT("Custom") };
                FString Table = TEXT("OpenTTD Highscore Table\n");
                bool bHasScore = false;
                for (const Ttd3dBridge::HighScoreRecord& Record : Snapshot.HighScores)
                {
                    if (Record.profile != PC->NativeHighScoreProfile) continue;
                    const uint8 Profile = FMath::Min<uint8>(Record.profile, UE_ARRAY_COUNT(ProfileNames) - 1);
                    const FString Name = UTF8_TO_TCHAR(Record.name);
                    if (!Name.IsEmpty())
                    {
                        bHasScore = true;
                        Table += FString::Printf(TEXT("%s  |  %s  |  %u\n"), ProfileNames[Profile], *Name, Record.score);
                    }
                }
                if (!bHasScore) Table += TEXT("No saved high scores are available yet.");
                return FText::FromString(Table);
            }
            return FText::FromString(TEXT("OpenTTD Main Menu   |   Choose a route to begin"));
        }
        static const TCHAR* LandscapeNames[] = { TEXT("Temperate"), TEXT("Arctic"), TEXT("Tropic"), TEXT("Toyland") };
        const uint8 LandscapeIndex = FMath::Min<uint8>(Snapshot.Landscape, 3);
        if (!bNativeNewGameSettingsInitialized && Snapshot.MapWidth >= 64 && Snapshot.MapHeight >= 64)
        {
            NativeNewGameMapX = static_cast<uint8>(FMath::Clamp(FMath::FloorLog2(Snapshot.MapWidth), 6, 12));
            NativeNewGameMapY = static_cast<uint8>(FMath::Clamp(FMath::FloorLog2(Snapshot.MapHeight), 6, 12));
            NativeNewGameLandscape = LandscapeIndex;
            NativeNewGameGenerator = FMath::Min<uint8>(Snapshot.LandGenerator, 1);
            NativeNewGameSmoothness = FMath::Min<uint8>(Snapshot.TerrainSmoothness, 3);
            NativeNewGameVariety = FMath::Min<uint8>(Snapshot.TerrainVariety, 3);
            NativeNewGameTowns = FMath::Min<uint8>(Snapshot.NumberTowns, 3);
            NativeNewGameIndustries = FMath::Min<uint8>(Snapshot.IndustryDensity, 5);
            NativeNewGameAverageHeight = FMath::Min<uint8>(Snapshot.AverageHeight, 3);
            NativeNewGameRivers = FMath::Min<uint8>(Snapshot.AmountOfRivers, 3);
            NativeNewGameTerrainType = FMath::Min<uint8>(Snapshot.TerrainType, 5);
            NativeNewGameSeaLakes = FMath::Min<uint8>(Snapshot.SeaLakes, 4);
            NativeNewGameCustomTerrain = FMath::Max<uint8>(Snapshot.CustomTerrainType, 1);
            NativeNewGameCustomSeaLevel = FMath::Clamp<uint8>(Snapshot.CustomSeaLevel, 1, 90);
            NativeNewGameCustomTowns = FMath::Clamp<uint16>(Snapshot.CustomTownNumber, 1, 5000);
            NativeNewGameCustomIndustries = FMath::Clamp<uint16>(Snapshot.CustomIndustryNumber, 1, 64000);
            bNativeNewGameSettingsInitialized = true;
        }
        return FText::FromString(FString::Printf(TEXT("%04d-%02u-%02u   |   %ux%u tiles   |   %s"),
            Snapshot.CalendarYear, Snapshot.CalendarMonth + 1, Snapshot.CalendarDay,
            Snapshot.MapWidth, Snapshot.MapHeight, LandscapeNames[LandscapeIndex]));
    }
    return FText::FromString(FString::Printf(
        TEXT("Seed: %lld   |   Map: %dx%d Tiles"),
        WA->WorldSeed,
        WA->MapSizeTiles,
        WA->MapSizeTiles));
}

FText STtdHudWidget::GetCargoButtonText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return FText::FromString(FString::Printf(
        TEXT("Wagon Cargo: %s (Click to Cycle)"),
        PC ? *PC->GetSelectedCargoName() : TEXT("Coal")));
}

FText STtdHudWidget::GetFinancesText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA || WA->GetSnapshot().companies.empty()) return FText::GetEmpty();

    const auto& C = WA->GetSnapshot().companies[0];
    const auto& L = C.current_year_ledger;
    const int64 Net = L.train_income - (L.construction + L.new_vehicles + L.train_running + L.loan_interest);
    return FText::FromString(FString::Printf(
        TEXT("Construction: -$%lld\nNew Vehicles: -$%lld\nTrain Running: -$%lld\nLoan Interest: -$%lld\nTrain Income: +$%lld\nYear Net: $%lld\nCash: $%lld | Loan: $%lld"),
        L.construction, L.new_vehicles, L.train_running, L.loan_interest, L.train_income, Net, C.cash, C.loan));
}

FText STtdHudWidget::GetDepotTitleText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return FText::FromString(FString::Printf(
        TEXT("=== Train Depot #%d ==="),
        PC ? (PC->OpenDepotId + 1) : 1));
}

FText STtdHudWidget::GetTrainWindowText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->OpenTrainId < 0) return FText::GetEmpty();
    if (WA->IsNativeOpenTTDViewActive())
    {
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        const auto* Vehicle = Snapshot.Vehicles.FindByPredicate([PC](const Ttd3dBridge::VehicleRecord& Entry)
        {
            return Entry.id == static_cast<uint32>(PC->OpenTrainId);
        });
        if (!Vehicle) return FText::FromString(TEXT("Native train details are not in the current snapshot."));
        const auto* Detail = Snapshot.VehicleDetails.FindByPredicate([PC](const Ttd3dBridge::VehicleDetailRecord& Entry)
        {
            return Entry.id == static_cast<uint32>(PC->OpenTrainId);
        });
        const TCHAR* State = Detail && (Detail->state_flags & 0x10) ? TEXT("IN DEPOT")
            : (Detail && (Detail->state_flags & 1) ? TEXT("STOPPED") : TEXT("RUNNING"));
        TArray<const Ttd3dBridge::VehicleOrderRecord*> NativeOrders;
        for (const Ttd3dBridge::VehicleOrderRecord& Order : Snapshot.VehicleOrders)
        {
            if (Order.vehicle_id == Vehicle->id) NativeOrders.Add(&Order);
        }
        NativeOrders.Sort([](const Ttd3dBridge::VehicleOrderRecord& A, const Ttd3dBridge::VehicleOrderRecord& B)
        {
            return A.order_index < B.order_index;
        });
        FString Orders = Detail && Detail->manual_order_count ? FString() : TEXT("no orders");
        const int32 VisibleOrderStart = FMath::Clamp(PC->SelectedNativeOrderIndex - 2, 0, FMath::Max(0, NativeOrders.Num() - 6));
        const int32 VisibleOrderCount = FMath::Min(NativeOrders.Num() - VisibleOrderStart, 6);
        for (int32 OrderIndex = 0; OrderIndex < VisibleOrderCount; ++OrderIndex)
        {
            const Ttd3dBridge::VehicleOrderRecord& Order = *NativeOrders[VisibleOrderStart + OrderIndex];
            FString Target = FString::Printf(TEXT("destination #%u"), Order.destination);
            if (Order.order_type == 1)
            {
                if (const auto* Station = Snapshot.Entities.FindByPredicate([&Order](const Ttd3dBridge::NativeEntityRecord& Entry)
                    {
                        return Entry.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station) && Entry.id == Order.destination;
                    }))
                {
                    const int32 NameLength = static_cast<int32>(std::strlen(Station->name));
                    FUTF8ToTCHAR Name(Station->name, NameLength);
                    Target = FString(Name.Length(), Name.Get());
                }
                else
                {
                    Target = FString::Printf(TEXT("station #%u (outside snapshot)"), Order.destination);
                }
            }
            Orders += FString::Printf(TEXT("\n%s%u. %s%s"),
                Order.order_index == PC->SelectedNativeOrderIndex ? TEXT("> ") : TEXT("  "),
                Order.order_index + 1, *Target,
                Detail && Order.order_index == Detail->current_order_index ? TEXT("  [CURRENT]") : TEXT(""));
        }
        if (Detail && Detail->manual_order_count > NativeOrders.Num())
        {
            Orders += FString::Printf(TEXT("\n  +%u more order(s) outside snapshot"), Detail->manual_order_count - NativeOrders.Num());
        }
        if (Snapshot.bVehicleOrdersTruncated) Orders += TEXT("\nOrder data truncated");
        const FString VehicleName = LookupNativeVehicleDisplayName(Snapshot, Vehicle->id, TEXT("Train"));
        const FString EngineName = LookupNativeEngineDisplayName(Snapshot, Vehicle->engine_id);
        int32 CarCount = 0;
        for (const auto& Part : Snapshot.TrainFleetVehicles)
            if (Part.consist_head_id == Vehicle->id) ++CarCount;
        const uint32 AgeYr = Detail ? (Detail->age_days / 365u) : 0u;
        const int64 Profit = Detail ? Detail->profit_this_year : 0;
        return FText::FromString(FString::Printf(
            TEXT("%s — %s (%d %s)\n%s · %s (max %s) · Rel %u%% · Age %uy · Profit $%lld\n%s"),
            *VehicleName, *EngineName, FMath::Max(1, CarCount), CarCount == 1 ? TEXT("car") : TEXT("cars"),
            State, *TtdNativeSpeedText(Vehicle->display_speed_text),
            Detail ? *TtdNativeSpeedText(Detail->display_max_speed_text) : TEXT("--"),
            Detail ? ttd3d::presentation::NativeReliabilityToPercent(Detail->reliability) : 0u,
            AgeYr, Profit, *Orders));
    }
    const auto* Eng = WA->GetEngine();
    if (!Eng || static_cast<size_t>(PC->OpenTrainId) >= Eng->Trains().size()) return FText::GetEmpty();

    const auto& T = Eng->Trains()[PC->OpenTrainId];
    uint32 Loaded = 0;
    for (const auto& Car : T.cars) Loaded += Car.cargo_amount;
    FString OrderList;
    if (T.orders.empty())
    {
        OrderList = TEXT("  (No orders — click +Go To, then click stations)");
    }
    else
    {
        for (size_t i = 0; i < T.orders.size(); ++i)
        {
            OrderList += FString::Printf(TEXT("\n  %llu. %s%s"),
                static_cast<unsigned long long>(i + 1),
                *WA->GetStationName(T.orders[i].station.value),
                (i == T.current_order_index) ? TEXT("  <--") : TEXT(""));
        }
    }
    return FText::FromString(FString::Printf(
        TEXT("Train #%u (%s)\nSpeed: %u / %u km/h | Cars: %llu | Cargo: %u | Rel: %u%%\nOrders:%s"),
        T.id.value + 1,
        T.stopped ? TEXT("STOPPED — Click Start/Stop") : TEXT("RUNNING"),
        T.cur_speed,
        T.max_speed,
        static_cast<unsigned long long>(T.cars.size()),
        Loaded,
        T.reliability,
        *OrderList));
}

FText STtdHudWidget::GetRoadVehWindowText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->OpenRoadVehId < 0) return FText::GetEmpty();
    if (WA->IsNativeOpenTTDViewActive())
    {
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        const auto* Vehicle = Snapshot.Vehicles.FindByPredicate([PC](const Ttd3dBridge::VehicleRecord& Entry)
        {
            return Entry.id == static_cast<uint32>(PC->OpenRoadVehId) && Entry.vehicle_type == 1;
        });
        if (!Vehicle) return FText::FromString(TEXT("Native road vehicle details are not in the current snapshot."));
        const auto* Detail = Snapshot.VehicleDetails.FindByPredicate([PC](const Ttd3dBridge::VehicleDetailRecord& Entry)
        {
            return Entry.id == static_cast<uint32>(PC->OpenRoadVehId);
        });
        const TCHAR* State = Detail && (Detail->state_flags & 0x10) ? TEXT("IN DEPOT")
            : (Detail && (Detail->state_flags & 1) ? TEXT("STOPPED") : TEXT("RUNNING"));
        TArray<const Ttd3dBridge::VehicleOrderRecord*> NativeOrders;
        for (const Ttd3dBridge::VehicleOrderRecord& Order : Snapshot.VehicleOrders)
        {
            if (Order.vehicle_id == Vehicle->id) NativeOrders.Add(&Order);
        }
        NativeOrders.Sort([](const Ttd3dBridge::VehicleOrderRecord& A, const Ttd3dBridge::VehicleOrderRecord& B)
        {
            return A.order_index < B.order_index;
        });
        FString Orders = Detail && Detail->manual_order_count ? FString() : TEXT("no orders");
        const int32 VisibleOrderStart = FMath::Clamp(PC->SelectedNativeOrderIndex - 2, 0, FMath::Max(0, NativeOrders.Num() - 6));
        const int32 VisibleOrderCount = FMath::Min(NativeOrders.Num() - VisibleOrderStart, 6);
        for (int32 OrderIndex = 0; OrderIndex < VisibleOrderCount; ++OrderIndex)
        {
            const Ttd3dBridge::VehicleOrderRecord& Order = *NativeOrders[VisibleOrderStart + OrderIndex];
            FString Target = FString::Printf(TEXT("destination #%u"), Order.destination);
            if (Order.order_type == 1)
            {
                if (const auto* Station = Snapshot.Entities.FindByPredicate([&Order](const Ttd3dBridge::NativeEntityRecord& Entry)
                    {
                        return Entry.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station) && Entry.id == Order.destination;
                    }))
                {
                    const int32 NameLength = static_cast<int32>(std::strlen(Station->name));
                    FUTF8ToTCHAR Name(Station->name, NameLength);
                    Target = FString(Name.Length(), Name.Get());
                }
                else Target = FString::Printf(TEXT("station #%u (outside snapshot)"), Order.destination);
            }
            Orders += FString::Printf(TEXT("\n%s%u. %s%s"),
                Order.order_index == PC->SelectedNativeOrderIndex ? TEXT("> ") : TEXT("  "),
                Order.order_index + 1, *Target,
                Detail && Order.order_index == Detail->current_order_index ? TEXT("  [CURRENT]") : TEXT(""));
        }
        if (Detail && Detail->manual_order_count > NativeOrders.Num())
            Orders += FString::Printf(TEXT("\n  +%u more order(s) outside snapshot"), Detail->manual_order_count - NativeOrders.Num());
        if (Snapshot.bVehicleOrdersTruncated) Orders += TEXT("\nOrder data truncated");
        const FString VehicleName = LookupNativeVehicleDisplayName(Snapshot, Vehicle->id, TEXT("Road Vehicle"));
        const FString EngineName = LookupNativeEngineDisplayName(Snapshot, Vehicle->engine_id);
        const uint32 AgeYr = Detail ? (Detail->age_days / 365u) : 0u;
        const int64 Profit = Detail ? Detail->profit_this_year : 0;
        return FText::FromString(FString::Printf(
            TEXT("%s — %s\n%s · %s (max %s) · Rel %u%% · Age %uy · Profit $%lld\n%s"),
            *VehicleName, *EngineName,
            State, *TtdNativeSpeedText(Vehicle->display_speed_text),
            Detail ? *TtdNativeSpeedText(Detail->display_max_speed_text) : TEXT("--"),
            Detail ? ttd3d::presentation::NativeReliabilityToPercent(Detail->reliability) : 0u,
            AgeYr, Profit, *Orders));
    }
    const auto* Eng = WA->GetEngine();
    if (!Eng || static_cast<size_t>(PC->OpenRoadVehId) >= Eng->RoadVehicles().size()) return FText::GetEmpty();

    const auto& RV = Eng->RoadVehicles()[PC->OpenRoadVehId];
    FString OrderList;
    if (RV.orders.empty())
    {
        OrderList = TEXT("  (No orders — click +Go To, then click road/town)");
    }
    else
    {
        for (size_t i = 0; i < RV.orders.size(); ++i)
        {
            OrderList += FString::Printf(TEXT("\n  %llu. Tile (%d, %d)%s"),
                static_cast<unsigned long long>(i + 1),
                RV.orders[i].x,
                RV.orders[i].y,
                (i == RV.current_order_index) ? TEXT("  <--") : TEXT(""));
        }
    }
    return FText::FromString(FString::Printf(
        TEXT("%s #%u (%s)\nSpeed: %u km/h | Cargo: %u / %u\nOrders:%s"),
        RV.kind == ttd3d::sim::RoadVehicleKind::Bus ? TEXT("City Bus") : TEXT("Cargo Truck"),
        RV.id + 1,
        RV.stopped ? TEXT("STOPPED — Add 2+ orders, click Start") : TEXT("RUNNING"),
        RV.speed,
        RV.cargo_amount,
        RV.cargo_capacity,
        *OrderList));
}

FText STtdHudWidget::GetTrainListText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::GetEmpty();
    FString Out;
    if (WA->IsNativeOpenTTDViewActive())
    {
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        for (const Ttd3dBridge::VehicleRecord& Vehicle : Snapshot.Vehicles)
        {
            if (Vehicle.vehicle_type != 0) continue;
            if ((Vehicle.role_flags & 0x02) != 0) continue;
            if ((Vehicle.role_flags & 0x08) != 0)
            {
                Out += FString::Printf(TEXT("Free wagon #%u | Engine %u | select as attach source\n"), Vehicle.id, Vehicle.engine_id);
                continue;
            }
            if ((Vehicle.role_flags & 0x01) == 0)
            {
                Out += FString::Printf(TEXT("Wagon #%u | Train #%u | Engine %u\n"), Vehicle.id, Vehicle.consist_head_id, Vehicle.engine_id);
                continue;
            }
            const auto* Detail = Snapshot.VehicleDetails.FindByPredicate([&Vehicle](const Ttd3dBridge::VehicleDetailRecord& Entry)
            {
                return Entry.id == Vehicle.id;
            });
            const TCHAR* State = Detail && (Detail->state_flags & 0x10) ? TEXT("DEPOT")
                : (Detail && (Detail->state_flags & 0x01) ? TEXT("STOPPED") : TEXT("RUNNING"));
            Out += FString::Printf(TEXT("Train #%u | Engine %u | %s | %s | %u order(s)\n"),
                Vehicle.id, Vehicle.engine_id, *TtdNativeSpeedText(Vehicle.display_speed_text), State, Detail ? Detail->order_count : 0);
        }
        if (Snapshot.bVehiclesTruncated || Snapshot.bVehicleDetailsTruncated)
            Out += TEXT("Fleet snapshot is truncated.\n");
        return Out.IsEmpty() ? FText::FromString(TEXT("No trains in the visible map snapshot.")) : FText::FromString(Out);
    }
    for (const auto& Tr : WA->GetSnapshot().trains)
    {
        Out += FString::Printf(TEXT("Train #%u | %u km/h | %llu cars | Rel %u%%\n"),
            Tr.id.value + 1, Tr.cur_speed, static_cast<unsigned long long>(Tr.cars.size()), Tr.reliability);
    }
    return Out.IsEmpty() ? FText::FromString(TEXT("No active trains.")) : FText::FromString(Out);
}

FText STtdHudWidget::GetTownListText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::GetEmpty();
    FString Out;
    for (const auto& T : WA->GetSnapshot().towns)
    {
        Out += FString::Printf(TEXT("#%u %s | Pop: %u | (%d, %d)\n"),
            T.id.value + 1, *WA->GetTownName(T.id.value), T.population, T.tile.x, T.tile.y);
    }
    return Out.IsEmpty() ? FText::FromString(TEXT("No towns.")) : FText::FromString(Out);
}

FText STtdHudWidget::GetIndustryListText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::GetEmpty();
    FString Out;
    for (size_t i = 0; i < WA->GetSnapshot().industries.size(); ++i)
    {
        const auto& Ind = WA->GetSnapshot().industries[i];
        Out += FString::Printf(TEXT("#%llu %s | (%d, %d)\n"),
            static_cast<unsigned long long>(i + 1), *WA->GetIndustryName(Ind.output_cargo.value), Ind.tile.x, Ind.tile.y);
    }
    return Out.IsEmpty() ? FText::FromString(TEXT("No industries.")) : FText::FromString(Out);
}

FText STtdHudWidget::GetRoadVehListText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!WA) return FText::GetEmpty();
    FString Out;
    if (WA->IsNativeOpenTTDViewActive())
    {
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        for (const Ttd3dBridge::VehicleRecord& Vehicle : Snapshot.Vehicles)
        {
            if (Vehicle.vehicle_type != 1 || (Vehicle.role_flags & 0x01) == 0) continue;
            const auto* Detail = Snapshot.VehicleDetails.FindByPredicate([&Vehicle](const Ttd3dBridge::VehicleDetailRecord& Entry)
            {
                return Entry.id == Vehicle.id;
            });
            const TCHAR* Kind = (Vehicle.role_flags & 0x04) != 0 ? TEXT("Bus") : TEXT("Truck");
            const TCHAR* State = Detail && (Detail->state_flags & 0x10) ? TEXT("DEPOT")
                : (Detail && (Detail->state_flags & 0x01) ? TEXT("STOPPED") : TEXT("RUNNING"));
            Out += FString::Printf(TEXT("Road vehicle #%u | %s | Engine %u | %s | %s | %u order(s)\n"),
                Vehicle.id, Kind, Vehicle.engine_id, *TtdNativeSpeedText(Vehicle.display_speed_text), State, Detail ? Detail->order_count : 0);
        }
        if (Snapshot.bVehiclesTruncated || Snapshot.bVehicleDetailsTruncated)
            Out += TEXT("Fleet snapshot is truncated.\n");
        return Out.IsEmpty() ? FText::FromString(TEXT("No road vehicles in the visible map snapshot.")) : FText::FromString(Out);
    }
    for (const auto& RV : WA->GetSnapshot().road_vehicles)
    {
        Out += FString::Printf(TEXT("#%u %s | %u km/h | (%d, %d)\n"),
            RV.id + 1,
            RV.kind == ttd3d::sim::RoadVehicleKind::Bus ? TEXT("City Bus") : TEXT("Cargo Truck"),
            RV.speed,
            RV.sub_tile.x / 16,
            RV.sub_tile.y / 16);
    }
    return Out.IsEmpty() ? FText::FromString(TEXT("No road vehicles.")) : FText::FromString(Out);
}

FText STtdHudWidget::GetRoadDepotTitleText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    return FText::FromString(FString::Printf(
        TEXT("=== Road Depot #%d ==="),
        PC ? (PC->OpenRoadDepotId + 1) : 1));
}

FText STtdHudWidget::GetStationWindowText() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (!PC || !WA || PC->OpenStationId < 0) return FText::GetEmpty();
    if (WA->IsNativeOpenTTDViewActive())
    {
        const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
        const uint32 WantedStationId = static_cast<uint32>(PC->OpenStationId);
        const auto MatchStation = [WantedStationId](const auto& Entity)
        {
            return Entity.kind == 1 && Entity.id == WantedStationId;
        };
        // Prefer live streamed region snapshot entity (live waiting count, rating, facilities, and catchment cargo),
        // falling back to the map-wide directory for off-camera stations.
        const auto* Station = Snapshot.Entities.FindByPredicate(MatchStation);
        if (!Station)
        {
            Station = WA->GetNativeEntityDirectory().FindByPredicate(MatchStation);
        }
        if (!Station)
        {
            return FText::FromString(TEXT("Loading station details from OpenTTD..."));
        }

        FString ParentName = TEXT("None");
        if (Station->parent_id != UINT32_MAX)
        {
            const auto MatchTown = [Station](const auto& Entity)
            {
                return Entity.kind == 3 && Entity.id == Station->parent_id;
            };
            if (const auto* LiveTown = Snapshot.Entities.FindByPredicate(MatchTown))
                ParentName = UTF8_TO_TCHAR(LiveTown->name);
            else if (const auto* DirTown = WA->GetNativeEntityDirectory().FindByPredicate(MatchTown))
                ParentName = UTF8_TO_TCHAR(DirTown->name);
        }

        TArray<FString> FacilityNames;
        if (Station->metric_a & (1u << 0)) FacilityNames.Add(TEXT("Train"));
        if (Station->metric_a & (1u << 1)) FacilityNames.Add(TEXT("Truck"));
        if (Station->metric_a & (1u << 2)) FacilityNames.Add(TEXT("Bus"));
        if (Station->metric_a & (1u << 3)) FacilityNames.Add(TEXT("Airport"));
        if (Station->metric_a & (1u << 4)) FacilityNames.Add(TEXT("Dock"));
        const FString FacilitiesLabel = FacilityNames.IsEmpty()
            ? TEXT("None")
            : FString::Join(FacilityNames, TEXT(", "));

        TArray<FString> AcceptedNames;
        for (const auto& CargoDef : Snapshot.Cargos)
        {
            if (CargoDef.cargo_type < 64 && ((Station->cargo_acceptance_mask & (1ULL << CargoDef.cargo_type)) != 0))
            {
                AcceptedNames.Add(UTF8_TO_TCHAR(CargoDef.name));
            }
        }
        const FString AcceptedLabel = AcceptedNames.IsEmpty()
            ? TEXT("None (loading / pickup station)")
            : FString::Join(AcceptedNames, TEXT(", "));

        const FString AvgRatingLabel = Station->metric_d > 0
            ? FString::Printf(TEXT("%u%%"), (Station->metric_c * 101u) >> 8)
            : TEXT("No service yet");

        const FString OwnerSuffix = (Station->owner == 0x10)
            ? TEXT("  [Neutral]")
            : (Snapshot.bCompanyValid && Station->owner != Snapshot.LocalCompany
                ? FString::Printf(TEXT("  [Company %u]"), static_cast<uint32>(Station->owner) + 1u)
                : FString());

        FString Details = FString::Printf(
            TEXT("%s%s\nTown: %s  |  Facilities: %s\nTotal Waiting: %u  |  Avg Rating: %s\nAccepts: %s\n\nCARGO          | WAITING | RATING / STATUS\n---------------+---------+--------------------------"),
            UTF8_TO_TCHAR(Station->name), *OwnerSuffix, *ParentName, *FacilitiesLabel,
            Station->metric_b, *AvgRatingLabel, *AcceptedLabel);

        uint32 CargoRows = 0;
        for (const Ttd3dBridge::StationCargoRecord& Cargo : Snapshot.StationCargo)
        {
            if (Cargo.station_id != Station->id) continue;
            // Show cargos that have waiting units, an active service rating, or are supplied by catchment industries/houses.
            const bool bHasRating = (Cargo.flags & Ttd3dBridge::STATION_CARGO_FLAG_RATED) != 0;
            const bool bSupplied = (Cargo.flags & Ttd3dBridge::STATION_CARGO_FLAG_SUPPLIED) != 0;
            if (Cargo.waiting == 0 && !bHasRating && !bSupplied) continue;

            const auto* Definition = Snapshot.Cargos.FindByPredicate([&Cargo](const auto& Row)
                { return Row.cargo_type == Cargo.cargo_type; });
            const FString CargoName = Definition
                ? FString(UTF8_TO_TCHAR(Definition->name))
                : FString::Printf(TEXT("Cargo %u"), Cargo.cargo_type);
            const FString StatusText = bHasRating
                ? FString::Printf(TEXT("%u%% rating"), (static_cast<uint32>(Cargo.rating) * 101u) >> 8)
                : (Cargo.waiting > 0 ? TEXT("Waiting for pickup") : TEXT("Catchment supply (send vehicle)"));
            Details += FString::Printf(TEXT("\n%-14s | %7u | %s"),
                *CargoName.Left(14), Cargo.waiting, *StatusText);
            ++CargoRows;
        }
        if (CargoRows == 0)
        {
            Details += TEXT("\n(none)         |       0 | No cargo supplied in catchment");
        }
        if (Snapshot.bStationCargoTruncated)
        {
            Details += TEXT("\n[Note: cargo detail snapshot truncated]");
        }
        return FText::FromString(Details);
    }
    const auto& Stations = WA->GetSnapshot().stations;
    if (static_cast<size_t>(PC->OpenStationId) >= Stations.size()) return FText::GetEmpty();

    const auto& St = Stations[PC->OpenStationId];
    return FText::FromString(FString::Printf(
        TEXT("%s\nWaiting Passengers: %u | Coal: %u | Wood: %u\nCoal Rating: %u%% | Pass Rating: %u%%"),
        *WA->GetStationName(St.id.value),
        St.waiting_cargo[0],
        St.waiting_cargo[1],
        St.waiting_cargo[7],
        (static_cast<uint32>(St.ratings[1]) * 101u) >> 8,
        (static_cast<uint32>(St.ratings[0]) * 101u) >> 8));
}

FSlateColor STtdHudWidget::GetToolButtonColor(uint8 ModeIndex) const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const bool bActive = PC && static_cast<uint8>(PC->GetToolMode()) == ModeIndex;
    return bActive ? FLinearColor(0.22f, 0.60f, 0.92f, 1.0f) : FLinearColor(0.20f, 0.24f, 0.22f, 1.0f);
}

FSlateColor STtdHudWidget::GetSpeedButtonColor(int32 Speed) const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    const bool bActive = WA && (WA->IsNativeOpenTTDViewActive()
        ? (Speed == 0 ? WA->GetNativeOpenTTDSnapshot().bPaused
            : Speed == 1 ? (!WA->GetNativeOpenTTDSnapshot().bPaused && !WA->GetNativeOpenTTDSnapshot().bFastForward)
            : WA->GetNativeOpenTTDSnapshot().bFastForward)
        : WA->GetSimSpeed() == Speed);
    return bActive ? FLinearColor(0.25f, 0.72f, 0.35f, 1.0f) : FLinearColor(0.20f, 0.24f, 0.22f, 1.0f);
}

FSlateColor STtdHudWidget::GetRemoveButtonColor() const
{
    const ATtdPlayerController* PC = OwnerController.Get();
    const bool bRem = PC && PC->IsRemoveMode();
    return bRem ? FLinearColor(0.85f, 0.20f, 0.18f, 1.0f) : FLinearColor(0.20f, 0.24f, 0.22f, 1.0f);
}

FSlateColor STtdHudWidget::GetToggleColor(bool bActive) const
{
    return bActive ? FLinearColor(0.25f, 0.65f, 0.40f, 1.0f) : FLinearColor(0.20f, 0.24f, 0.22f, 1.0f);
}

