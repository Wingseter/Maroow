# Headless Frame Smoke Notes

Hard-won mechanics for anyone writing a scenario that renders real ImGui frames
and drives a synthesized mouse or keyboard (`shell_smoke_frames.cpp`,
`shell_smoke_constraints.cpp`). Each was measured, not inferred, and each
produces a silently wrong test rather than a loud failure if you get it wrong.

- **Locating a widget.** `ImGuiContext::HoveredId` names whatever the cursor is
  over; compare it against `ImGui::FindWindowByName(title)->GetID(label)` while
  sweeping the mouse. This only holds while the widget is emitted at plain
  window scope — `widgets::seg_toggle` has a balanced `PushID`/`PopID` and the
  constraint panels close every `BeginChild` before their parameters, so it
  holds there today. A `BeginTabItem`, a surviving `PushID` or a wrapping child
  breaks the seed and the sweep then reports the widget "absent". Always sweep
  at least one control that already exists, so a broken seed cannot be mistaken
  for a missing widget.
- **A widget on a `SameLine()` needs its own sweep column.** A left-edge column
  reaches checkboxes and sliders but not the second button of a row —
  `Delete...` sits right of `Rename...` and is missed entirely by a column at
  the item's left edge.
- **On macOS, `io.AddKeyEvent(ImGuiMod_Ctrl, true)` does not press Ctrl.**
  `io.ConfigMacOSXBehaviors` defaults on, and `AddKeyAnalogEvent` swaps Cmd and
  Ctrl at the EVENT layer, so the flag raises `io.KeySuper`; `AddMouseButtonEvent`
  then converts the left press into a **right** click. Measured as
  `keyctrl=0 super=1 mdown=0 mdown1=1 active=0` — the widget never activates.
  Clear `ConfigMacOSXBehaviors` for the gesture and restore it, and assert
  `ImGuiContext::TempInputId` before typing so a regression says "Ctrl+click did
  not open the text input" instead of reporting a bare wrong value.
- **Two presses at the same pixel are a double click**, and ImGui turns a
  double-clicked `DragScalar` into a text input instead of dragging it. A
  repeated gesture in one scenario hits this: the second drag left the widget
  active as a temp input with the value unchanged. Advance the simulated clock
  (`io.DeltaTime`) past `io.MouseDoubleClickTime` between gestures.
- **A modal stays open until something calls `CloseCurrentPopup()`.**
  `draw_constraint_catalog_popups()` calls `BeginPopupModal` unconditionally, so
  clearing the surface's own request state does not close it, and the open modal
  then blocks every later click in the scenario. Drive the modal's own button —
  a popup is an ordinary window, so `FindWindowByName("Title##suffix")` plus the
  same `HoveredId` sweep works on it — and check `window->Active` to tell an
  open modal from a stale one.
- **`window->GetID(label)` is the wrong seed if anything pushed an ID.** The
  Timeline window draws its dopesheet inside
  `BeginTabBar("timeline_views")` + `BeginTabItem("Dopesheet")`, and
  `BeginTabItem` **pushes the tab's id**, so every widget below it is hashed
  against that and not against the window root. A sweep seeded with
  `FindWindowByName(kTimelineWindowTitle)->GetID("Mode")` matches nothing and
  reports the widget "absent" — `TabBarCalcTabID`
  (`external/imgui/imgui_widgets.cpp:10033`) hashes the label under the tab
  bar's pushed id. Reproduce the chain instead:
  `ImHashStr(label, 0, ImHashStr("Dopesheet", 0, window->GetID("timeline_views")))`.
  Measured in MAR-185, where the widget was drawn and hoverable the whole time.
- **`ScrollMax` is one frame behind.** It is written in `Begin()`
  (`external/imgui/imgui.cpp:8393-8394`) — but *from* `window->ContentSize`,
  which `Begin()` itself recomputes twenty lines earlier at **`:7995`**, via
  `CalcWindowContentSizes`, from the **previous** frame's `DC.CursorMaxPos`.
  (`End()` at `:8711` never assigns `ContentSize` at all; the only assignments
  anywhere are `:7995` and the `:8022` reset.) So the write is current and the
  **input** is stale, and on the first pass after a layout change it still
  reads `0`. A scroll-into-view loop that breaks on `ScrollMax == Scroll` gives
  up before the window has ever reported its real extent, and the widget below
  the fold is then reported missing. Render a frame first, re-read `ScrollMax`
  every iteration, and keep a fallback for the `0` case.
- **Forcing focus closes an open popup.** `SetWindowFocus(parent)` inside a
  per-frame render helper dismisses a combo popup — `FocusWindow`
  (`imgui.cpp:13553`) calls `ClosePopupsOverWindow` at `:13588` — so an item
  sweep then finds an empty popup and blames the item. Confine `SetWindowFocus`
  to the opening frames.
- **A popup's `InnerClipRect` is not settled on the frame it opens.** Render one
  more frame before capturing the rectangle a sweep will be bounded by,
  otherwise the loop walks straight past the item list. **This is the same
  one-frame-behind mechanism as `ScrollMax` above**: the rect is derived at
  `:8382-8383` from `InnerRect`, which is sized off `ContentSizeIdeal`
  (`:8110`) — the same previous-frame `CursorMaxPos` measurement. The two
  entries share one cause, and understanding that lag explains both.
- **A UI-free helper cannot observe a deleted widget.** Calling the function a
  button calls asserts the handler, not the button; such a test passes unchanged
  after the widget is removed. When "the widget is on screen" is the deliverable,
  the frame is the only mechanism that can see it — demonstrated by deleting
  `draw_constraint_catalog_buttons()`'s body, which left MAR-178's own scenario
  printing its full success line while the frame smoke failed by name.
- **Escape does not close a MODAL, so "close the dialog" is not a free path.**
  `NavUpdateCancelRequest` (`external/imgui/imgui.cpp:14844`) reaches its
  popup-closing arm only under
  `!(g.OpenPopupStack.back().Window->Flags & ImGuiWindowFlags_Modal)` (`:14873`),
  and `BeginPopupModal` sets `ImGuiWindowFlags_Modal` unconditionally at
  `:13103`. A non-modal popup closes on Escape; a modal never does. The path
  exists **only if the modal is given a `bool*`**: `BeginPopupModal(name, p_open,
  flags)` forwards it to `Begin` (`:13104`), which draws a title-bar close
  control, and calls `ClosePopupToLevel` when it goes false (`:13105-13109`).
  Measured while planning MAR-190, whose AC3 requires *"modal close"* as a path
  distinct from *"cancel"* — **without the `bool*` that criterion is not failed,
  it is unimplementable**, and nothing would have said so. Combine with the
  existing entry above: a modal stays open until something calls
  `CloseCurrentPopup()`, and an open modal blocks every later click in the
  scenario. If you add a modal and a test must close it by a route other than its
  own Cancel button, pass the `bool*` when you write it, not when a case needs it.
