#pragma once

#include "CoreMinimal.h"
#include "ttd3d_bridge_protocol.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace ttd3d::ui {

using FNativeRailStationChoiceCallback = TFunction<void(uint32)>;

/** Builds the exact Slate choice rows used by the native station join picker. */
[[nodiscard]] inline TSharedRef<SVerticalBox> MakeNativeRailStationJoinPickerRows(
    const TArray<Ttd3dBridge::NativeEntityRecord>& Candidates,
    const FNativeRailStationChoiceCallback& OnChoice)
{
    TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    const auto AddChoice = [&Rows, &OnChoice](uint32 StationId, const FString& Label)
    {
        Rows->AddSlot().AutoHeight().Padding(3.0f)
        [
            SNew(SButton)
            .OnClicked_Lambda([OnChoice, StationId]()
            {
                OnChoice(StationId);
                return FReply::Handled();
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ]
        ];
    };

    AddChoice(Ttd3dBridge::RAIL_STATION_JOIN_CREATE_NEW, TEXT("Create new station"));
    for (const Ttd3dBridge::NativeEntityRecord& Candidate : Candidates)
    {
        if (Candidate.kind != static_cast<uint8>(Ttd3dBridge::EntityKind::Station)) continue;
        FString Name = UTF8_TO_TCHAR(Candidate.name);
        if (Name.IsEmpty()) Name = FString::Printf(TEXT("Station %u"), Candidate.id);
        AddChoice(Candidate.id, FString::Printf(TEXT("%s  (%d, %d)"), *Name, Candidate.tile_x, Candidate.tile_y));
    }
    return Rows;
}

}  // namespace ttd3d::ui
