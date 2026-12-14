#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeHotkeyPolicy.hpp"

#include <array>

namespace {

using ttd3d::presentation::CanHandleNativeTransparencyHotkey;
using ttd3d::presentation::NativeHotkeyAction;
using ttd3d::presentation::NativeHotkeyContext;
using ttd3d::presentation::NativeHotkeyInputFence;
using ttd3d::presentation::NativeHotkeyKey;
using ttd3d::presentation::NativeHotkeyModifiers;
using ttd3d::presentation::NativeHotkeyToolState;
using ttd3d::presentation::ResolveNativeHotkey;

NativeHotkeyContext MakeNormalCompanyContext() {
    NativeHotkeyContext ctx;
    ctx.native_game_mode = 1;
    ctx.has_runtime_state = true;
    ctx.company_valid = true;
    ctx.has_hover_tile = true;
    return ctx;
}

NativeHotkeyContext MakeSpectatorContext() {
    NativeHotkeyContext ctx = MakeNormalCompanyContext();
    ctx.company_valid = false;
    return ctx;
}

NativeHotkeyContext MakeEditorContext() {
    NativeHotkeyContext ctx;
    ctx.native_game_mode = 2;
    ctx.has_runtime_state = true;
    ctx.company_valid = false;
    ctx.has_hover_tile = true;
    return ctx;
}

NativeHotkeyContext MakeMainMenuContext() {
    NativeHotkeyContext ctx;
    ctx.native_game_mode = 0;
    ctx.has_runtime_state = true;
    ctx.company_valid = false;
    ctx.has_hover_tile = true;
    return ctx;
}

}  // namespace

TEST_CASE("Space dismisses native news or error presentation and never pauses", "[presentation_3d][hotkeys]") {
    NativeHotkeyContext ctx = MakeNormalCompanyContext();
    ctx.news_alert_visible = true;
    ctx.error_presentation_active = true;

    // News takes precedence over error presentation, and neither pauses.
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::DismissNewsAlert);

    ctx.news_alert_visible = false;
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::DismissErrorPresentation);

    // Info/success toast only (no active error presentation) must not be dismissed or pause.
    ctx.error_presentation_active = false;
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::None);

    // Spectators and Scenario Editor can also dismiss news/errors with Space without pausing.
    NativeHotkeyContext spectator = MakeSpectatorContext();
    spectator.error_presentation_active = true;
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::DismissErrorPresentation);
    spectator.error_presentation_active = false;
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::None);

    NativeHotkeyContext editor = MakeEditorContext();
    editor.news_alert_visible = true;
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::DismissNewsAlert);

    // Modified Space chords never dismiss or pause.
    ctx.news_alert_visible = true;
    ctx.error_presentation_active = true;
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {.ctrl = true}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {.alt = true}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {.shift = true}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Space, {.cmd = true}) == NativeHotkeyAction::None);
}

TEST_CASE("F1 and physical Pause require exact unmodified press and retain global availability", "[presentation_3d][hotkeys]") {
    const std::array<NativeHotkeyContext, 3> playable_contexts = {
        MakeNormalCompanyContext(),
        MakeSpectatorContext(),
        MakeEditorContext(),
    };

    for (const auto& ctx : playable_contexts) {
        CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::F1, {}) == NativeHotkeyAction::TogglePause);
        CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Pause, {}) == NativeHotkeyAction::TogglePause);

        for (const NativeHotkeyKey key : {NativeHotkeyKey::F1, NativeHotkeyKey::Pause}) {
            CHECK(ResolveNativeHotkey(ctx, key, {.shift = true}) == NativeHotkeyAction::None);
            CHECK(ResolveNativeHotkey(ctx, key, {.ctrl = true}) == NativeHotkeyAction::None);
            CHECK(ResolveNativeHotkey(ctx, key, {.alt = true}) == NativeHotkeyAction::None);
            CHECK(ResolveNativeHotkey(ctx, key, {.cmd = true}) == NativeHotkeyAction::None);
        }
    }

    // Ordinary non-modal floating windows (Options, SaveLoad, NewGRF, Transparency)
    // do not blanket-disable classic global hotkeys.
    NativeHotkeyContext floating = MakeNormalCompanyContext();
    floating.options_window_open = true;
    floating.save_load_window_open = true;
    floating.newgrf_manager_open = true;
    floating.transparency_toolbar_open = true;
    floating.error_presentation_active = true;

    CHECK(ResolveNativeHotkey(floating, NativeHotkeyKey::F1, {}) == NativeHotkeyAction::TogglePause);
    CHECK(ResolveNativeHotkey(floating, NativeHotkeyKey::Pause, {}) == NativeHotkeyAction::TogglePause);
    CHECK(ResolveNativeHotkey(floating, NativeHotkeyKey::Space, {}) == NativeHotkeyAction::DismissErrorPresentation);
    CHECK(ResolveNativeHotkey(floating, NativeHotkeyKey::M, {}) == NativeHotkeyAction::ToggleMapWindow);
    CHECK(ResolveNativeHotkey(floating, NativeHotkeyKey::C, {}) == NativeHotkeyAction::CenterCameraOnHoverTile);
    CHECK(CanHandleNativeTransparencyHotkey(floating));
}

TEST_CASE("Exact modifier matching blocks Ctrl/Alt/Shift/Cmd chord leakage", "[presentation_3d][hotkeys]") {
    const NativeHotkeyContext ctx = MakeNormalCompanyContext();

    const std::array<NativeHotkeyKey, 16> unmodified_keys = {
        NativeHotkeyKey::One,
        NativeHotkeyKey::Two,
        NativeHotkeyKey::Three,
        NativeHotkeyKey::Four,
        NativeHotkeyKey::Five,
        NativeHotkeyKey::Six,
        NativeHotkeyKey::Nine,
        NativeHotkeyKey::A,
        NativeHotkeyKey::S,
        NativeHotkeyKey::B,
        NativeHotkeyKey::T,
        NativeHotkeyKey::V,
        NativeHotkeyKey::R,
        NativeHotkeyKey::C,
        NativeHotkeyKey::M,
        NativeHotkeyKey::Escape,
    };

    for (const NativeHotkeyKey key : unmodified_keys) {
        CHECK(ResolveNativeHotkey(ctx, key, {}) != NativeHotkeyAction::None);
        CHECK(ResolveNativeHotkey(ctx, key, {.ctrl = true}) == NativeHotkeyAction::None);
        CHECK(ResolveNativeHotkey(ctx, key, {.alt = true}) == NativeHotkeyAction::None);
        CHECK(ResolveNativeHotkey(ctx, key, {.shift = true}) == NativeHotkeyAction::None);
        CHECK(ResolveNativeHotkey(ctx, key, {.cmd = true}) == NativeHotkeyAction::None);
        CHECK(ResolveNativeHotkey(ctx, key, {.ctrl = true, .alt = true}) == NativeHotkeyAction::None);
    }

    // Alt+U requires exact Alt-only modifier match.
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::U, {.alt = true}) == NativeHotkeyAction::SelectBuyRoadVehicle);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::U, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::U, {.ctrl = true, .alt = true}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::U, {.alt = true, .shift = true}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::U, {.alt = true, .cmd = true}) == NativeHotkeyAction::None);
}

TEST_CASE("Title menu, pre-runtime state, blocking modals, and text focus block world hotkeys", "[presentation_3d][hotkeys]") {
    const std::array<NativeHotkeyKey, 10> world_keys = {
        NativeHotkeyKey::One,
        NativeHotkeyKey::A,
        NativeHotkeyKey::S,
        NativeHotkeyKey::B,
        NativeHotkeyKey::E,
        NativeHotkeyKey::M,
        NativeHotkeyKey::C,
        NativeHotkeyKey::Space,
        NativeHotkeyKey::F1,
        NativeHotkeyKey::Pause,
    };

    // Main menu (NativeGameMode == 0)
    const NativeHotkeyContext main_menu = MakeMainMenuContext();
    CHECK_FALSE(CanHandleNativeTransparencyHotkey(main_menu));
    for (const NativeHotkeyKey key : world_keys) {
        CHECK(ResolveNativeHotkey(main_menu, key, {}) == NativeHotkeyAction::None);
    }
    CHECK(ResolveNativeHotkey(main_menu, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::CloseGameMenu);

    // Connecting / no runtime state yet
    NativeHotkeyContext no_runtime = MakeNormalCompanyContext();
    no_runtime.has_runtime_state = false;
    CHECK_FALSE(CanHandleNativeTransparencyHotkey(no_runtime));
    for (const NativeHotkeyKey key : world_keys) {
        CHECK(ResolveNativeHotkey(no_runtime, key, {}) == NativeHotkeyAction::None);
    }

    // Text entry focus blocks everything including Esc and transparency.
    NativeHotkeyContext text_focus = MakeNormalCompanyContext();
    text_focus.text_entry_focused = true;
    CHECK_FALSE(CanHandleNativeTransparencyHotkey(text_focus));
    for (const NativeHotkeyKey key : world_keys) {
        CHECK(ResolveNativeHotkey(text_focus, key, {}) == NativeHotkeyAction::None);
    }
    CHECK(ResolveNativeHotkey(text_focus, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::None);

    // Actual blocking modal states block everything including Esc and transparency.
    for (int modal_kind = 0; modal_kind < 4; ++modal_kind) {
        NativeHotkeyContext modal = MakeNormalCompanyContext();
        if (modal_kind == 0) modal.quit_confirmation_modal_active = true;
        if (modal_kind == 1) modal.active_slate_modal_window = true;
        if (modal_kind == 2) modal.join_picker_window_open = true;
        if (modal_kind == 3) modal.high_score_table_open = true;

        CHECK_FALSE(CanHandleNativeTransparencyHotkey(modal));
        for (const NativeHotkeyKey key : world_keys) {
            CHECK(ResolveNativeHotkey(modal, key, {}) == NativeHotkeyAction::None);
        }
        CHECK(ResolveNativeHotkey(modal, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::None);
    }

    // In-game menu overlay blocks world hotkeys, while Esc closes the menu (or sub-window on top).
    NativeHotkeyContext game_menu = MakeNormalCompanyContext();
    game_menu.game_menu_open = true;
    game_menu.tool_state = NativeHotkeyToolState::OtherPlacement;
    CHECK_FALSE(CanHandleNativeTransparencyHotkey(game_menu));
    for (const NativeHotkeyKey key : world_keys) {
        CHECK(ResolveNativeHotkey(game_menu, key, {}) == NativeHotkeyAction::None);
    }
    CHECK(ResolveNativeHotkey(game_menu, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::CloseGameMenu);
    game_menu.options_window_open = true;
    CHECK(ResolveNativeHotkey(game_menu, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::CloseOptionsWindow);
}

TEST_CASE("Action-specific spectator, company, and editor guards", "[presentation_3d][hotkeys]") {
    // Spectator: Map/Center/Pause/Space allowed; construction and Editor FoundTown denied.
    const NativeHotkeyContext spectator = MakeSpectatorContext();
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::M, {}) == NativeHotkeyAction::ToggleMapWindow);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::C, {}) == NativeHotkeyAction::CenterCameraOnHoverTile);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::F1, {}) == NativeHotkeyAction::TogglePause);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::E, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::One, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::A, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::S, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::B, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::T, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::U, {.alt = true}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::V, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::R, {}) == NativeHotkeyAction::None);

    // Scenario Editor: FoundTown/Industry/Object/Road/Map allowed; company rail/vehicle denied.
    NativeHotkeyContext editor = MakeEditorContext();
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::F5, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::F9, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::E, {}) == NativeHotkeyAction::FoundTown);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::G, {}) == NativeHotkeyAction::SelectEditorIndustry);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::L, {}) == NativeHotkeyAction::None);
    editor.tool_state = NativeHotkeyToolState::BuildIndustry;
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::L, {}) == NativeHotkeyAction::CycleEditorIndustryLayout);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::O, {}) == NativeHotkeyAction::SelectEditorObject);
    editor.tool_state = NativeHotkeyToolState::BuildEditorObject;
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::V, {}) == NativeHotkeyAction::CycleEditorObjectView);
    editor.tool_state = NativeHotkeyToolState::Inspect;
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::B, {}) == NativeHotkeyAction::SelectBuildRoad);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::R, {}) == NativeHotkeyAction::ToggleRemoveMode);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::M, {}) == NativeHotkeyAction::ToggleMapWindow);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::One, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::A, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::S, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::T, {}) == NativeHotkeyAction::None);
    editor.tool_state = NativeHotkeyToolState::BridgeRoad;
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::T, {}) == NativeHotkeyAction::CycleBridgeType);

    // Normal game with valid company: Editor-only keys denied; company construction allowed.
    NativeHotkeyContext normal = MakeNormalCompanyContext();
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::E, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::G, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::O, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::A, {}) == NativeHotkeyAction::SelectAutoRail);
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::T, {}) == NativeHotkeyAction::SelectBuyTrain);
    normal.tool_state = NativeHotkeyToolState::BridgeRail;
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::T, {}) == NativeHotkeyAction::CycleBridgeType);
    normal.tool_state = NativeHotkeyToolState::Signal;
    CHECK(ResolveNativeHotkey(normal, NativeHotkeyKey::V, {}) == NativeHotkeyAction::CycleSignalVariant);
}

TEST_CASE("Esc cancels active placement before closing non-modal transparency toolbar", "[presentation_3d][hotkeys]") {
    NativeHotkeyContext ctx = MakeNormalCompanyContext();
    ctx.transparency_toolbar_open = true;
    ctx.tool_state = NativeHotkeyToolState::OtherPlacement;
    ctx.dragging_tool = true;

    // 1. Active placement / drag cancels before non-modal transparency toolbar.
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::CancelActivePlacement);
    ctx.dragging_tool = false;
    ctx.tool_state = NativeHotkeyToolState::Inspect;

    // 2. Next Esc closes transparency toolbar.
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::CloseTransparencyToolbar);
    ctx.transparency_toolbar_open = false;

    // 3. Next Esc opens game menu.
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::ToggleGameMenu);
    ctx.game_menu_open = true;

    // 4. Next Esc closes game menu.
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}) == NativeHotkeyAction::CloseGameMenu);
}

TEST_CASE("Slate-handled Esc consumption fence prevents double-fire and never strands keys", "[presentation_3d][hotkeys]") {
    NativeHotkeyInputFence fence;
    NativeHotkeyContext ctx = MakeNormalCompanyContext();
    ctx.tool_state = NativeHotkeyToolState::OtherPlacement;

    // Sequence 1: Slate handles Esc (e.g. Quit confirmation / Map Sign editor / Title subpage)
    // and PlayerTick also sees Esc pressed in the same frame.
    fence.MarkEscapeConsumedBySlate();
    const bool tick1_suppressed = fence.ConsumeEscapeFenceForTick();
    REQUIRE(tick1_suppressed);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}, tick1_suppressed) == NativeHotkeyAction::None);

    // Tick 2: Next physical Esc press is NOT stranded and cancels active placement normally.
    const bool tick2_suppressed = fence.ConsumeEscapeFenceForTick();
    REQUIRE_FALSE(tick2_suppressed);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}, tick2_suppressed) ==
          NativeHotkeyAction::CancelActivePlacement);

    // Sequence 2: Slate swallows Esc so PlayerInput never sees Esc on tick 3.
    // Tick 3 still consumes/clears the fence so tick 4's Esc is not wrongly eaten.
    fence.MarkEscapeConsumedBySlate();
    REQUIRE(fence.ConsumeEscapeFenceForTick());
    const bool tick4_suppressed = fence.ConsumeEscapeFenceForTick();
    REQUIRE_FALSE(tick4_suppressed);
    ctx.tool_state = NativeHotkeyToolState::Inspect;
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}, tick4_suppressed) ==
          NativeHotkeyAction::ToggleGameMenu);

    // Sequence 3: Map-generation baseline change before that tick's hotkey pass
    // does not erase Slate consumption; that tick still suppresses duplicate Esc
    // and the next tick's physical Esc is not stranded.
    fence.MarkEscapeConsumedBySlate();
    // Simulate map-generation baseline update (must NOT call fence.Reset()).
    REQUIRE(fence.IsEscapeConsumedBySlate());
    const bool post_mapgen_tick_suppressed = fence.ConsumeEscapeFenceForTick();
    REQUIRE(post_mapgen_tick_suppressed);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}, post_mapgen_tick_suppressed) ==
          NativeHotkeyAction::None);
    const bool next_tick_suppressed = fence.ConsumeEscapeFenceForTick();
    REQUIRE_FALSE(next_tick_suppressed);
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}, next_tick_suppressed) ==
          NativeHotkeyAction::ToggleGameMenu);

    // Sequence 4: Quit-modal early return still consumes/clears the fence so
    // dismissing the modal never strands the next physical Esc press.
    fence.MarkEscapeConsumedBySlate();
    (void)fence.ConsumeEscapeFenceForTick();
    CHECK_FALSE(fence.IsEscapeConsumedBySlate());
    CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::Escape, {}, fence.ConsumeEscapeFenceForTick()) ==
          NativeHotkeyAction::ToggleGameMenu);

    // Sequence 5: Lifecycle reset (EndPlay / viewport mode transition) clears pending fence cleanly.
    fence.MarkEscapeConsumedBySlate();
    REQUIRE(fence.IsEscapeConsumedBySlate());
    fence.Reset();
    CHECK_FALSE(fence.IsEscapeConsumedBySlate());
    CHECK_FALSE(fence.ConsumeEscapeFenceForTick());
}

TEST_CASE("Native F4 and F8 open map and finances with stock gates", "[presentation_3d][hotkeys]") {
    const auto company = MakeNormalCompanyContext();
    const auto spectator = MakeSpectatorContext();
    const auto editor = MakeEditorContext();
    const auto menu = MakeMainMenuContext();
    for (const auto& ctx : {company, spectator}) {
        CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::F4, {}) == NativeHotkeyAction::OpenMapWindow);
        CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::M, {}) == NativeHotkeyAction::ToggleMapWindow);
    }
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::F4, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::M, {}) == NativeHotkeyAction::ToggleMapWindow);
    CHECK(ResolveNativeHotkey(company, NativeHotkeyKey::F8, {}) == NativeHotkeyAction::OpenFinancesWindow);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::F8, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(editor, NativeHotkeyKey::F8, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(menu, NativeHotkeyKey::F4, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(menu, NativeHotkeyKey::F8, {}) == NativeHotkeyAction::None);
    for (const auto key : {NativeHotkeyKey::F4, NativeHotkeyKey::F8}) {
        for (const auto modifiers : {NativeHotkeyModifiers{true, false, false, false}, NativeHotkeyModifiers{false, true, false, false}, NativeHotkeyModifiers{false, false, true, false}, NativeHotkeyModifiers{false, false, false, true}})
            CHECK(ResolveNativeHotkey(company, key, modifiers) == NativeHotkeyAction::None);
        auto blocked = company;
        blocked.text_entry_focused = true;
        CHECK(ResolveNativeHotkey(blocked, key, {}) == NativeHotkeyAction::None);
        blocked = company;
        blocked.active_slate_modal_window = true;
        CHECK(ResolveNativeHotkey(blocked, key, {}) == NativeHotkeyAction::None);
        blocked = company;
        blocked.game_menu_open = true;
        CHECK(ResolveNativeHotkey(blocked, key, {}) == NativeHotkeyAction::None);
    }
}

TEST_CASE("Native F5 and F9 quick-save and quick-load in normal play with stock gates", "[presentation_3d][hotkeys]") {
    const auto company = MakeNormalCompanyContext();
    const auto spectator = MakeSpectatorContext();
    const auto editor = MakeEditorContext();
    const auto menu = MakeMainMenuContext();
    for (const auto& ctx : {company, spectator}) {
        CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::F5, {}) == NativeHotkeyAction::QuickSave);
        CHECK(ResolveNativeHotkey(ctx, NativeHotkeyKey::F9, {}) == NativeHotkeyAction::QuickLoad);
    }
    CHECK(ResolveNativeHotkey(company, NativeHotkeyKey::Seven, {}) == NativeHotkeyAction::SelectDepot);
    CHECK(ResolveNativeHotkey(company, NativeHotkeyKey::Eight, {}) == NativeHotkeyAction::SelectWaypoint);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::Seven, {}) == NativeHotkeyAction::None);
    CHECK(ResolveNativeHotkey(spectator, NativeHotkeyKey::Eight, {}) == NativeHotkeyAction::None);
    for (const auto key : {NativeHotkeyKey::F5, NativeHotkeyKey::F9}) {
        CHECK(ResolveNativeHotkey(editor, key, {}) == NativeHotkeyAction::None);
        CHECK(ResolveNativeHotkey(menu, key, {}) == NativeHotkeyAction::None);
        for (const auto modifiers : {
                 NativeHotkeyModifiers{true, false, false, false},
                 NativeHotkeyModifiers{false, true, false, false},
                 NativeHotkeyModifiers{false, false, true, false},
                 NativeHotkeyModifiers{false, false, false, true},
             }) {
            CHECK(ResolveNativeHotkey(company, key, modifiers) == NativeHotkeyAction::None);
        }
        auto blocked = company;
        blocked.text_entry_focused = true;
        CHECK(ResolveNativeHotkey(blocked, key, {}) == NativeHotkeyAction::None);
        blocked = company;
        blocked.active_slate_modal_window = true;
        CHECK(ResolveNativeHotkey(blocked, key, {}) == NativeHotkeyAction::None);
        blocked = company;
        blocked.game_menu_open = true;
        CHECK(ResolveNativeHotkey(blocked, key, {}) == NativeHotkeyAction::None);
    }
}
