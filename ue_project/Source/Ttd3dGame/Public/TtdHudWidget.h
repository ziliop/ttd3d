#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "ttd3d_bridge_protocol.h"

class ATtdPlayerController;
struct FTtdOpenTTDRegionSnapshot;
class SVerticalBox;

class STtdHudWidget : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(STtdHudWidget) {}
        SLATE_ARGUMENT(ATtdPlayerController*, OwnerController)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);
    virtual void Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime) override;
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override;
    virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
    TSharedRef<SWidget> BuildNativeGroupWindow();
    TSharedRef<SWidget> BuildNativeAutoReplaceControls();
    TSharedRef<SWidget> BuildNativeMultiplayerWidget();
    TSharedRef<SWidget> BuildNativeTitleLauncher();
    TSharedRef<SWidget> BuildNativeStringGameOptionsCatalog();
    const TArray<int32>& GetNativeMultiplayerServerRows(const FTtdOpenTTDRegionSnapshot& Snapshot, const FString& Filter) const;
    void CycleNativeMultiplayerServerSort();
    FText GetNativeMultiplayerServerSortLabel() const;
    TSharedRef<SWidget> BuildNativeMapOverviewPanel();
    TSharedRef<SWidget> BuildNativeCompanyIdentityEditor();
    TSharedRef<SWidget> BuildNativeMapLegend();
    TSharedRef<SWidget> BuildStationWindow(bool bNative);
    struct FNativeCargoHistorySeries
    {
        const char* CargoName = nullptr;
        uint8 CargoType = 0;
        const uint32* Production = nullptr;
        const uint32* Transported = nullptr;
        uint8 HistoryCount = 0;
        FLinearColor Color = FLinearColor::White;
        uint32 ValidMask = 0;
    };
    FNativeCargoHistorySeries GetNativeCargoHistorySeries(bool bTown, uint8 CargoIndex) const;
    uint32 GetNativeCargoHistoryCommonScaleMaximum(bool bTown) const;
    FText GetNativeCargoHistoryRangeLabel(bool bTown, uint8 Range) const;
    FText GetNativeCargoHistoryPointLabel(bool bTown, uint8 CargoIndex, uint8 DataIndex) const;
    bool IsNativeCargoHistoryCargoVisible(const FNativeCargoHistorySeries& Series) const;
    void ToggleNativeCargoHistoryCargo(uint8 CargoType);
    void ToggleNativeCargoHistorySeries(uint8 SeriesIndex);
    TSharedRef<SWidget> BuildNativeCargoHistoryCharts(bool bTown);
    TSharedRef<SWidget> BuildNativeTownDetailWindow();
    TSharedRef<SWidget> BuildNativeIndustryDetailWindow();
    uint16 GetNativeAutoReplaceGroupId() const;
    uint8 GetNativeAutoReplaceVehicleType() const;
    void RefreshNativeFleetFilterCache() const;
    const TArray<Ttd3dBridge::VehicleRecord>& GetNativeFleetFilteredRows(uint8 VehicleType) const;
    TSharedRef<SWidget> BuildNativeFleetSortControl(uint8 VehicleType);
    void CycleNativeFleetSort(uint8 VehicleType);
    FText GetNativeFleetSortLabel(uint8 VehicleType) const;
    EVisibility GetClassicHudVisibility() const;
    EVisibility GetNativeHudVisibility() const;
    EVisibility GetNativeCompanyHudVisibility() const;
    EVisibility GetNativeSaveLoadVisibility() const;
    EVisibility GetNativeFinancesVisibility() const;
    EVisibility GetNativeTrainListVisibility() const;
    EVisibility GetNativeRoadVehListVisibility() const;
    EVisibility GetNativeMapOverviewVisibility() const;
    EVisibility GetNativeEntityDirectoryVisibility() const;
    int32 TrainFleetPage = 0;
    int32 RoadFleetPage = 0;
    int32 ShipFleetPage = 0;
    int32 AircraftFleetPage = 0;
    int32 NativeFleetSortModes[4] = {0, 0, 0, 0};
    int32 NativeAircraftOrderPage = 0;
    int32 NativeConstructionCategory = 0;
    int32 NativeTrainEnginePage = 0;
    int32 NativeRoadEnginePage = 0;
    int32 NativeShipEnginePage = 0;
    int32 NativeAircraftEnginePage = 0;
    uint8 NativeCargoHistoryRange = 0; // 0 monthly, 1 quarterly, 2 yearly.
    uint64 NativeCargoHistoryVisibleCargoMask = MAX_uint64;
    uint8 NativeCargoHistoryVisibleSeriesMask = 0x03; // Production, transported.
    mutable uint32 NativeCargoHistoryCommonScaleMaximum = 1;
    mutable double NativeCargoHistoryScaleCacheUpdatedAt = -1.0;
    mutable int32 NativeCargoHistoryScaleCachedEntityId = INDEX_NONE;
    mutable uint8 NativeCargoHistoryScaleCachedRange = 0xFF;
    mutable uint64 NativeCargoHistoryScaleCachedVisibleMask = 0;
    mutable uint8 NativeCargoHistoryScaleCachedVisibleSeriesMask = 0xFF;
    mutable bool bNativeCargoHistoryScaleCachedTown = false;
    int32 NativeRefitCargoOption = 0;
    int32 NativeGameOptionsPage = 0;
    uint8 NativeGameOptionsCategoryFilter = 4; // 1 Basic, 2 Advanced, 4 All, 8 changed vs default, 16 changed vs new game.
    uint8 NativeGameOptionsScopeFilter = 0; // 0 all, 1 game, 2 company, 3 client.
    FString NativeGameOptionsSearch;
    mutable uint8 NativeNewGameMapX = 8;
    mutable uint8 NativeNewGameMapY = 8;
    mutable uint8 NativeNewGameLandscape = 0;
    mutable uint8 NativeNewGameGenerator = 1;
    mutable uint8 NativeNewGameSmoothness = 1;
    mutable uint8 NativeNewGameVariety = 2;
    mutable uint8 NativeNewGameTowns = 2;
    mutable uint8 NativeNewGameIndustries = 4;
    mutable uint8 NativeNewGameAverageHeight = 0;
    mutable uint8 NativeNewGameRivers = 2;
    mutable uint8 NativeNewGameTerrainType = 1;
    mutable uint8 NativeNewGameSeaLakes = 2;
    mutable uint8 NativeNewGameCustomTerrain = 30;
    mutable uint8 NativeNewGameCustomSeaLevel = 1;
    mutable uint16 NativeNewGameCustomTowns = 15;
    mutable uint16 NativeNewGameCustomIndustries = 25;
    mutable uint32 NativeNewGameSeed = MAX_uint32;
    mutable int32 NativeNewGameStartingYear = 1950;
    mutable bool bNativeNewGameStartingYearInitialized = false;
    mutable uint8 NativeNewGameSnowCoverage = 50;
    mutable uint8 NativeNewGameDesertCoverage = 50;
    mutable uint8 NativeNewGameWaterBorders = 16;
    mutable uint8 NativeNewGameWaterBorderPreset = 0;
    mutable bool bNativeNewGameFreeformEdges = true;
    mutable bool bNativeNewGameWorldOptionsInitialized = false;
    mutable bool bNativeNewGameSettingsInitialized = false;
    mutable bool bNativeScenarioRandomTerrain = false;
    mutable uint8 NativeScenarioLandGenerator = 1;
    mutable uint8 NativeScenarioSmoothness = 1;
    mutable uint8 NativeScenarioVariety = 0;
    mutable uint8 NativeScenarioFlatHeight = 1;
    FText GetNativeStatusText() const;
    FText GetNativeFinancesText() const;
    EVisibility GetGameMenuVisibility() const;
    EVisibility GetNativeTitleVisibility() const;
    EVisibility GetOptionsVisibility() const;
    EVisibility GetTownListVisibility() const;
    EVisibility GetIndustryListVisibility() const;
    EVisibility GetRoadVehListVisibility() const;
    EVisibility GetRoadDepotWindowVisibility() const;
    EVisibility GetRoadVehWindowVisibility() const;
    EVisibility GetRailToolbarVisibility() const;
    EVisibility GetRoadToolbarVisibility() const;
    EVisibility GetLandscapeToolbarVisibility() const;
    EVisibility GetFinancesVisibility() const;
    EVisibility GetTrainListVisibility() const;
    EVisibility GetDepotWindowVisibility() const;
    EVisibility GetTrainWindowVisibility() const;
    EVisibility GetStationWindowVisibility() const;
    EVisibility GetNativeStationWindowVisibility() const;
    EVisibility GetNativeTownDetailVisibility() const;
    EVisibility GetNativeIndustryDetailVisibility() const;
    FText GetNativeTownDetailText() const;
    FText GetNativeTownAuthorityRatingsText() const;
    FText GetNativeTownAuthorityActionInfoText() const;
    FText GetNativeIndustryDetailText() const;

    FText GetStatusBarText() const;
    FText GetBottomDateText() const;
    FText GetBottomStatusText() const;
    FText GetBottomCashText() const;
    FText GetRotateButtonText() const;
    FText GetMenuSubtitleText() const;
    FText GetCargoButtonText() const;
    FText GetFinancesText() const;
    FText GetDepotTitleText() const;
    FText GetTrainWindowText() const;
    FText GetShipWindowText() const;
    const Ttd3dBridge::NativeEntityRecord* GetNativeEntityDirectoryEntry(int32 RowIndex) const;
    void RefreshNativeEntityDirectoryCache() const;
    FText GetNativeEntityDirectoryRowText(int32 RowIndex) const;
    FText GetNativeEntityDirectoryDetailsText() const;
    int32 GetNativeEntityDirectoryFilteredCount() const;
    FReply NavigateNativeEntityDirectoryRow(int32 RowIndex);
    TSharedRef<SWidget> BuildNativeEntityDirectoryWidget();
    TSharedRef<SWidget> BuildNativeNewsPanel();
    TSharedRef<SWidget> BuildNativeSubsidyWindow();
    TSharedRef<SWidget> BuildNativeNewsAlert();
    void InitializeNativeNewGameWorldOptions();
    TSharedRef<SWidget> BuildNativeAircraftOverlay();
    TSharedRef<SWidget> BuildNativeAirportPicker();
    TSharedRef<SWidget> BuildNativeRailTypePicker();
    TSharedRef<SWidget> BuildNativeRoadTypePicker();
    TSharedRef<SWidget> BuildNativeAircraftOrdersWidget();
    TSharedRef<SWidget> BuildNativeBulkTimetableControls(uint8 VehicleType);
    TSharedRef<SWidget> BuildNativeCloneControls(TFunction<int32()> SelectedVehicleId);
    TSharedRef<SWidget> BuildNativeReplaceControls(TFunction<int32()> SelectedVehicleId);
    TSharedRef<SWidget> BuildNativeNewGameSettingsWidget();
    TSharedRef<SWidget> BuildNativeNewGRFManagerPanel();
    TSharedRef<SWidget> BuildNativeGameMenuButton();
    TSharedRef<SWidget> BuildHighScoreButton();
    TSharedRef<SWidget> BuildNativeConstructionPalette();
    TSharedRef<SVerticalBox> BuildNativeFileRows();
    TSharedRef<SWidget> BuildNativeFileDialog();
    TSharedRef<SWidget> BuildNativeScenarioPreviewPanel();
    TSharedRef<SWidget> BuildNativeScenarioSetupWidget();
    TSharedRef<SWidget> BuildNativeScenarioHeightmapButtons();
    TSharedRef<SWidget> BuildNativeVehicleBreakdownsOption();
    TSharedRef<SWidget> BuildNativeEconomyInflationOption();
    TSharedRef<SWidget> BuildNativeDisastersOption();
    TSharedRef<SWidget> BuildNativeGameOptionsCatalog();
    TSharedRef<SWidget> BuildOptionsPanel();
    FText GetNativeRefitCargoText(uint8 VehicleType) const;
    TArray<Ttd3dBridge::RefitOptionRecord> GetNativeRefitCargoOptions(uint8 VehicleType) const;
    bool CanNativeRefitVehicle(uint8 VehicleType) const;
    void CycleNativeRefitCargo(uint8 VehicleType);
    TSharedRef<SWidget> BuildNativeRefitWidget(uint8 VehicleType);
    TSharedRef<SWidget> BuildNativeShipOrdersWidget();
    TSharedRef<SWidget> BuildNativeSkipOrderControls(uint8 VehicleType);
    TSharedRef<SWidget> BuildNativeConditionalOrderControls(uint8 VehicleType);
    TSharedRef<SWidget> BuildNativeDepotOrderControls(uint8 VehicleType);
    FText GetTrainListText() const;
    FText GetTownListText() const;
    FText GetIndustryListText() const;
    FText GetRoadVehListText() const;
    FText GetRoadDepotTitleText() const;
    FText GetRoadVehWindowText() const;
    FText GetStationWindowText() const;

    FSlateColor GetToolButtonColor(uint8 ModeIndex) const;
    FSlateColor GetSpeedButtonColor(int32 Speed) const;
    FSlateColor GetRemoveButtonColor() const;
    FSlateColor GetToggleColor(bool bActive) const;

    TWeakObjectPtr<ATtdPlayerController> OwnerController;
    enum class ENativeTitlePage : uint8 { Home, NewGame, Scenario, Multiplayer, HighScores };
    mutable ENativeTitlePage NativeTitlePage = ENativeTitlePage::Home;
    ENativeTitlePage NativeTitleLastFocusedPage = ENativeTitlePage::Home;
    TSharedPtr<class SButton> NativeTitleFirstButton;
    TSharedPtr<SVerticalBox> NativeTitleHomeBox;
    TSharedPtr<SVerticalBox> NativeTitleNewGameBox;
    TSharedPtr<SVerticalBox> NativeTitleScenarioBox;
    TSharedPtr<SVerticalBox> NativeTitleMultiplayerBox;
    TSharedPtr<SVerticalBox> NativeTitleHighScoresBox;
    bool bNativeTitleWasVisible = false;
    bool bNativeTitleHasFocusedPage = false;
    bool StartNativeTitleNewGame();
    TSharedPtr<SWidget> FindFirstNativeTitleFocusable(const TSharedRef<SWidget>& Root) const;
    TSharedPtr<SWidget> GetNativeTitleInitialFocusTarget() const;
    struct FNativeMultiplayerWidgetControls
    {
        class SEditableTextBox* AddressBox = nullptr;
        class SEditableTextBox* ClientNameBox = nullptr;
        class SEditableTextBox* PasswordBox = nullptr;
        class SEditableTextBox* ChallengePasswordBox = nullptr;
        class SEditableTextBox* HostNameBox = nullptr;
        class SEditableTextBox* HostPasswordBox = nullptr;
        class SEditableTextBox* FilterBox = nullptr;
        class SEditableTextBox* ChatBox = nullptr;
        class SEditableTextBox* ChatRecipientBox = nullptr;
        FString SelectedServerAddress;
        uint8 ChatDestination = 0;
    };
    TSharedPtr<class SEditableTextBox> NativeSaveNameBox;
    int32 NativeMultiplayerServerSortMode = 5;
    mutable uint32 NativeMultiplayerServerRowsCrc = UINT32_MAX;
    mutable uint32 NativeMultiplayerServerRowsOffset = UINT32_MAX;
    mutable int32 NativeMultiplayerServerRowsSortMode = INDEX_NONE;
    mutable FString NativeMultiplayerServerRowsFilter;
    mutable TArray<int32> NativeMultiplayerServerRowIndices;
    bool bNativeJoinAsSpectator = true;
    bool bNativeMultiplayerJoinQueued = false;
    bool bNativeMultiplayerPasswordSubmitQueued = false;
    bool bShowNativeHostSetup = false;
    bool bConfirmStopNativeHost = false;
    uint8 NativeMultiplayerHostVisibility = 0; // Local, Public, InviteOnly.
    uint32 NativeMultiplayerHostMaxClients = 15;
    uint32 NativeMultiplayerHostMaxCompanies = 8;
    FString NativeMultiplayerHostValidationError;
    uint32 NativeMultiplayerPendingAttemptId = 0;
    TSharedPtr<class SEditableTextBox> NativeEntityDirectorySearchBox;
    mutable TArray<Ttd3dBridge::NativeEntityRecord> NativeEntityDirectoryCache;
    mutable FString NativeEntityDirectoryCacheSearch;
    mutable int32 NativeEntityDirectoryCacheKind = -1;
    mutable int32 NativeEntityDirectoryCacheSort = -1;
    mutable uint32 NativeEntityDirectoryCacheRevision = UINT32_MAX;
    mutable uint32 NativeFleetFilterCacheRevision = UINT32_MAX;
    mutable uint16 NativeFleetFilterCacheGroupId = UINT16_MAX;
    mutable bool bNativeFleetFilterCacheActive = false;
    mutable bool bNativeFleetFilterCacheIncludeSubgroups = false;
    mutable int32 NativeFleetFilterCacheSortModes[4] = {MAX_int32, MAX_int32, MAX_int32, MAX_int32};
    mutable TArray<Ttd3dBridge::VehicleRecord> NativeFilteredTrainRows;
    mutable TArray<Ttd3dBridge::VehicleRecord> NativeFilteredRoadRows;
    mutable TArray<Ttd3dBridge::VehicleRecord> NativeFilteredShipRows;
    mutable TArray<Ttd3dBridge::VehicleRecord> NativeFilteredAircraftRows;
    TSharedPtr<class SEditableTextBox> NativeTrainNameBox;
    TSharedPtr<class SEditableTextBox> NativeGroupNameBox;
    TSharedPtr<class SEditableTextBox> NativeCompanyNameBox;
    TSharedPtr<class SEditableTextBox> NativePresidentNameBox;
    TSharedPtr<class SEditableTextBox> NativeRoadVehicleNameBox;
    TSharedPtr<class SEditableTextBox> NativeAircraftNameBox;
    TSharedPtr<class SEditableTextBox> NativeAircraftTimetableBox;
    TSharedPtr<class SEditableTextBox> NativeBulkTimetableBoxes[4];
    bool bNativeAutofillPreserveWait[4] = { true, true, true, true };
    bool bNativeOnTimeApplyToGroup[4] = { false, false, false, false };
    TSharedPtr<class SEditableTextBox> NativeTimetableStartDateBoxes[4];
};
