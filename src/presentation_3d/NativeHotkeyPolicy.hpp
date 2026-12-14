#pragma once

#include <cstdint>

namespace ttd3d::presentation {

struct NativeHotkeyModifiers {
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    bool cmd = false;

    [[nodiscard]] constexpr bool IsNone() const noexcept {
        return !ctrl && !alt && !shift && !cmd;
    }

    [[nodiscard]] constexpr bool IsAltOnly() const noexcept {
        return alt && !ctrl && !shift && !cmd;
    }

    [[nodiscard]] constexpr bool operator==(const NativeHotkeyModifiers& other) const noexcept = default;
};

enum class NativeHotkeyKey : std::uint8_t {
    None = 0,
    Escape,
    Space,
    F1,
    F4,
    F5,
    F8,
    F9,
    Pause,
    One,
    Two,
    Three,
    Four,
    Five,
    Six,
    Seven,
    Eight,
    Nine,
    A,
    B,
    C,
    E,
    G,
    L,
    M,
    O,
    R,
    S,
    T,
    U,
    V,
};

enum class NativeHotkeyToolState : std::uint8_t {
    Inspect = 0,
    OtherPlacement,
    Signal,
    BridgeRail,
    BridgeRoad,
    BuildIndustry,
    BuildEditorObject,
};

struct NativeHotkeyContext {
    // OpenTTD GameMode: 0 = Menu, 1 = Normal, 2 = Scenario Editor.
    std::uint8_t native_game_mode = 0;
    bool has_runtime_state = false;
    bool company_valid = false;
    bool text_entry_focused = false;

    // Actual blocking modal / overlay states. Ordinary non-modal floating
    // windows (Options, Finances, Save/Load, etc.) are intentionally NOT
    // blanket-blocked here (classic window.cpp:2678-2729).
    bool quit_confirmation_modal_active = false;
    bool active_slate_modal_window = false;
    bool join_picker_window_open = false;
    bool game_menu_open = false;
    bool high_score_table_open = false;

    // Non-modal window visibility used for Esc close precedence only.
    bool save_load_window_open = false;
    bool options_window_open = false;
    bool newgrf_manager_open = false;
    bool transparency_toolbar_open = false;

    // Active placement / presentation state.
    bool dragging_tool = false;
    NativeHotkeyToolState tool_state = NativeHotkeyToolState::Inspect;
    bool has_hover_tile = false;
    bool news_alert_visible = false;
    bool error_presentation_active = false;

    [[nodiscard]] constexpr bool IsMainMenu() const noexcept {
        return !has_runtime_state || native_game_mode == 0;
    }

    [[nodiscard]] constexpr bool IsNormalGame() const noexcept {
        return has_runtime_state && native_game_mode == 1;
    }

    [[nodiscard]] constexpr bool IsScenarioEditor() const noexcept {
        return has_runtime_state && native_game_mode == 2;
    }

    [[nodiscard]] constexpr bool HasBlockingModal() const noexcept {
        return quit_confirmation_modal_active || active_slate_modal_window ||
               join_picker_window_open || high_score_table_open;
    }

    [[nodiscard]] constexpr bool HasActivePlacement() const noexcept {
        return dragging_tool || tool_state != NativeHotkeyToolState::Inspect;
    }
};

enum class NativeHotkeyAction : std::uint8_t {
    None = 0,
    DismissNewsAlert,
    DismissErrorPresentation,
    TogglePause,
    ToggleMapWindow,
    OpenMapWindow,
    OpenFinancesWindow,
    QuickSave,
    QuickLoad,
    CenterCameraOnHoverTile,
    FoundTown,
    SelectEditorIndustry,
    CycleEditorIndustryLayout,
    SelectEditorObject,
    CycleEditorObjectView,
    SelectRailNS,
    SelectRailNE,
    SelectRailEW,
    SelectRailNW,
    SelectRailLeft,
    SelectRailRight,
    SelectDepot,
    SelectWaypoint,
    SelectStation,
    SelectAutoRail,
    SelectOrCycleSignal,
    CycleSignalVariant,
    SelectBuildRoad,
    CycleBridgeType,
    SelectBuyTrain,
    SelectBuyRoadVehicle,
    ToggleRoadAxis,
    ToggleRemoveMode,
    CloseSaveLoadWindow,
    CloseOptionsWindow,
    CloseNewGRFManager,
    CloseGameMenu,
    CancelActivePlacement,
    CloseTransparencyToolbar,
    ToggleGameMenu,
};

/**
 * Per-tick fence preventing a single physical Escape press handled in Slate
 * (quit confirmation, title subpage, map sign editor) from also firing a
 * second Escape action in PlayerTick on the same frame.
 */
class NativeHotkeyInputFence {
public:
    void MarkEscapeConsumedBySlate() noexcept {
        escape_consumed_by_slate_ = true;
    }

    // Consumes and clears the fence unconditionally each tick so a Slate-swallowed
    // Escape never strands a subsequent physical Escape press on a future frame.
    [[nodiscard]] bool ConsumeEscapeFenceForTick() noexcept {
        const bool consumed = escape_consumed_by_slate_;
        escape_consumed_by_slate_ = false;
        return consumed;
    }

    [[nodiscard]] bool IsEscapeConsumedBySlate() const noexcept {
        return escape_consumed_by_slate_;
    }

    void Reset() noexcept {
        escape_consumed_by_slate_ = false;
    }

private:
    bool escape_consumed_by_slate_ = false;
};

[[nodiscard]] constexpr bool CanHandleNativeTransparencyHotkey(const NativeHotkeyContext& ctx) noexcept {
    return !ctx.IsMainMenu() && !ctx.text_entry_focused && !ctx.HasBlockingModal() && !ctx.game_menu_open;
}

[[nodiscard]] constexpr NativeHotkeyAction ResolveNativeHotkey(
    const NativeHotkeyContext& ctx,
    NativeHotkeyKey key,
    NativeHotkeyModifiers modifiers,
    bool escape_consumed_by_slate = false) noexcept
{
    if (key == NativeHotkeyKey::None || ctx.text_entry_focused || ctx.HasBlockingModal()) {
        return NativeHotkeyAction::None;
    }

    if (key == NativeHotkeyKey::Escape) {
        if (escape_consumed_by_slate || !modifiers.IsNone()) {
            return NativeHotkeyAction::None;
        }
        if (ctx.save_load_window_open) return NativeHotkeyAction::CloseSaveLoadWindow;
        if (ctx.options_window_open) return NativeHotkeyAction::CloseOptionsWindow;
        if (ctx.newgrf_manager_open) return NativeHotkeyAction::CloseNewGRFManager;
        if (ctx.IsMainMenu()) return NativeHotkeyAction::CloseGameMenu;
        if (ctx.game_menu_open) return NativeHotkeyAction::CloseGameMenu;
        if (ctx.HasActivePlacement()) return NativeHotkeyAction::CancelActivePlacement;
        if (ctx.transparency_toolbar_open) return NativeHotkeyAction::CloseTransparencyToolbar;
        return NativeHotkeyAction::ToggleGameMenu;
    }

    if (ctx.IsMainMenu() || ctx.game_menu_open) {
        return NativeHotkeyAction::None;
    }

    if (key == NativeHotkeyKey::U) {
        if (modifiers.IsAltOnly() && ctx.IsNormalGame() && ctx.company_valid) {
            return NativeHotkeyAction::SelectBuyRoadVehicle;
        }
        return NativeHotkeyAction::None;
    }

    if (!modifiers.IsNone()) {
        return NativeHotkeyAction::None;
    }

    switch (key) {
        case NativeHotkeyKey::Space:
            if (ctx.news_alert_visible) return NativeHotkeyAction::DismissNewsAlert;
            if (ctx.error_presentation_active) return NativeHotkeyAction::DismissErrorPresentation;
            return NativeHotkeyAction::None;
        case NativeHotkeyKey::F1:
        case NativeHotkeyKey::Pause:
            return NativeHotkeyAction::TogglePause;
        case NativeHotkeyKey::M:
            return NativeHotkeyAction::ToggleMapWindow;
        case NativeHotkeyKey::F4:
            return ctx.IsNormalGame() ? NativeHotkeyAction::OpenMapWindow : NativeHotkeyAction::None;
        case NativeHotkeyKey::F5:
            return ctx.IsNormalGame() ? NativeHotkeyAction::QuickSave : NativeHotkeyAction::None;
        case NativeHotkeyKey::F8:
            return (ctx.IsNormalGame() && ctx.company_valid) ? NativeHotkeyAction::OpenFinancesWindow : NativeHotkeyAction::None;
        case NativeHotkeyKey::F9:
            return ctx.IsNormalGame() ? NativeHotkeyAction::QuickLoad : NativeHotkeyAction::None;
        case NativeHotkeyKey::C:
            return ctx.has_hover_tile ? NativeHotkeyAction::CenterCameraOnHoverTile
                                      : NativeHotkeyAction::None;
        default:
            break;
    }

    if (ctx.IsScenarioEditor()) {
        switch (key) {
            case NativeHotkeyKey::E:
                return NativeHotkeyAction::FoundTown;
            case NativeHotkeyKey::G:
                return NativeHotkeyAction::SelectEditorIndustry;
            case NativeHotkeyKey::L:
                return ctx.tool_state == NativeHotkeyToolState::BuildIndustry
                           ? NativeHotkeyAction::CycleEditorIndustryLayout
                           : NativeHotkeyAction::None;
            case NativeHotkeyKey::O:
                return NativeHotkeyAction::SelectEditorObject;
            case NativeHotkeyKey::B:
                return NativeHotkeyAction::SelectBuildRoad;
            case NativeHotkeyKey::T:
                return ctx.tool_state == NativeHotkeyToolState::BridgeRoad
                           ? NativeHotkeyAction::CycleBridgeType
                           : NativeHotkeyAction::None;
            case NativeHotkeyKey::V:
                return ctx.tool_state == NativeHotkeyToolState::BuildEditorObject
                           ? NativeHotkeyAction::CycleEditorObjectView
                           : NativeHotkeyAction::ToggleRoadAxis;
            case NativeHotkeyKey::R:
                return NativeHotkeyAction::ToggleRemoveMode;
            default:
                return NativeHotkeyAction::None;
        }
    }

    if (!ctx.IsNormalGame() || !ctx.company_valid) {
        return NativeHotkeyAction::None;
    }

    switch (key) {
        case NativeHotkeyKey::One:
            return NativeHotkeyAction::SelectRailNS;
        case NativeHotkeyKey::Two:
            return NativeHotkeyAction::SelectRailNE;
        case NativeHotkeyKey::Three:
            return NativeHotkeyAction::SelectRailEW;
        case NativeHotkeyKey::Four:
            return NativeHotkeyAction::SelectRailNW;
        case NativeHotkeyKey::Five:
            return NativeHotkeyAction::SelectRailLeft;
        case NativeHotkeyKey::Six:
            return NativeHotkeyAction::SelectRailRight;
        case NativeHotkeyKey::Seven:
            return NativeHotkeyAction::SelectDepot;
        case NativeHotkeyKey::Eight:
            return NativeHotkeyAction::SelectWaypoint;
        case NativeHotkeyKey::Nine:
            return NativeHotkeyAction::SelectStation;
        case NativeHotkeyKey::A:
            return NativeHotkeyAction::SelectAutoRail;
        case NativeHotkeyKey::S:
            return NativeHotkeyAction::SelectOrCycleSignal;
        case NativeHotkeyKey::B:
            return NativeHotkeyAction::SelectBuildRoad;
        case NativeHotkeyKey::T:
            return (ctx.tool_state == NativeHotkeyToolState::BridgeRail ||
                    ctx.tool_state == NativeHotkeyToolState::BridgeRoad)
                       ? NativeHotkeyAction::CycleBridgeType
                       : NativeHotkeyAction::SelectBuyTrain;
        case NativeHotkeyKey::V:
            return ctx.tool_state == NativeHotkeyToolState::Signal
                       ? NativeHotkeyAction::CycleSignalVariant
                       : NativeHotkeyAction::ToggleRoadAxis;
        case NativeHotkeyKey::R:
            return NativeHotkeyAction::ToggleRemoveMode;
        default:
            return NativeHotkeyAction::None;
    }
}

}  // namespace ttd3d::presentation
