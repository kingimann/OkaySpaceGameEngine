# 12. In-game UI

The widgets a player sees inside a game: HUDs, menus, dialogs, loading, pause and settings screens, and in-world labels. It is a retained set of
components (a Canvas, anchored widgets, layout containers) drawn by one engine renderer that the player and the editor preview (`editor/UIPreviewPainter.hpp`, written in Dear ImGui's names and drawn by OkayUI) share.
Covers `engine/include/okay/UI/*`, `engine/src/UI/*`, about 50 `Components/UI*` headers, `Scene/UI*` and the editor's UI authoring helpers (about 14k engine lines, plus 0.7k lines of editor helper files and the UI code inside `editor/main.cpp`).
Area 40 (OkayUI) is a different, immediate-mode toolkit; read it first if the question is about `ui_begin`, the F1 test panel or the launcher look of script UI.

## 12. In-game UI

### 12.1 Canvas, anchors, flex layout, safe area
- **System:** Game UI - Menus, buttons, health bars and other on-screen interface inside your game, built in the editor or written as markup.
  Home: `engine/include/okay/UI/`, `engine/include/okay/Components/Canvas.hpp`. Entry: `engine/include/okay/Components/Canvas.hpp`. Also called: in-game UI, scene UI, Canvas, UIElement, HTML UI, UIRenderer.
- **What:** Where every widget sits on screen: a Canvas scales a design size (1280x720) to the window, widgets are placed by anchor presets or a general UI Frame, and containers (layout group, flex, mask, safe area) arrange children.
- **Parts:**
  - 12.1.1 Canvas and scaling - `Components/Canvas` - Constant Pixel Size or Scale With Screen Size, Screen Match (Match Width/Height blend, Expand, Shrink), sort order, master opacity, world-space switch
  - 12.1.2 Anchor presets - `Components/UIAnchor` - nine fixed points plus three stretch presets, position is an offset (or margins for stretch)
  - 12.1.3 UI Frame - `Components/UIFrame` - anchorMin/anchorMax/pivot rect that replaces the preset, plus rotation (degrees clockwise around the pivot) and scale (width and height); children inherit both; widget fields stay in step with it; "Use UI Frame" and "Convert all UI" convert scenes without moving anything
  - 12.1.4 Uniform widget rect and draw order - `Components/UIElement` - UIRect and GetUIRect for any widget, the one shared UI layer table, SortUIDrawItems and the draw-order rule
  - 12.1.5 Layout Group - `Components/UILayoutGroup` - column, row, grid, and Flex Row / Flex Column with wrap, justify and align
  - 12.1.6 Flex Item - `Components/UIFlexItem` - per-child grow, shrink and basis inside a flex layout
  - 12.1.7 Mask - `Components/UIMask` - clips descendants (and their clicks) to the widget rect, nests with scroll views
  - 12.1.8 Safe Area - `Components/UISafeArea` - keeps HUD clear of the notch and home bar; the host supplies the insets
  - 12.1.9 Per-frame layout pass - `UI/UILayoutUpdate` - settles frames, fits scroll extents, re-arranges flex, rebinds list rows; shared by player and editor
  - 12.1.10 Layout tools - `Scene/UILayoutTools` - wrap in panel, fit to children, match size, stack, avoid overlap (used by the editor)
  - 12.1.11 Aspect Ratio box - `Components/UIAspectRatio` - a container that keeps a fixed width : height inside its parent or the screen (Fit, Fill, Width controls, Height controls, alignment, padding); children lay out inside it
- **Code:** `Components/Canvas`, `Components/UIAnchor`, `Components/UIFrame`, `Components/UIElement`, `Components/UILayoutGroup`, `Components/UIFlexItem`, `Components/UIMask`, `Components/UISafeArea`, `Components/UIWorldContext`, `UI/UILayoutUpdate`, `Scene/UILayoutTools`, `editor/UIInspectorLayout.*`
- **API:** `Canvas::ScaleFactor(w, h)`, `ResolveAnchorRect`, `GetUIRect`, `UpdateUILayouts`, `ConvertToUIFrame`, `UIFrameCorners`; script: `ui_set_*` by widget name, plus `ui_get_rotation` / `ui_set_rotation` / `ui_get_scale` / `ui_set_scale` (see 12.13)
- **Editor:** Inspector cards for Canvas, Layout Group, Scroll View, UI Frame, UI Flex Item, UI Mask; UI view toolbar (Align, Match size, Stack, Wrap in Panel, Fit to Children)
- **Docs:** `docs/ui/in_game_ui.md` (Styling and layout tools, Phones and tablets), `docs/engine_api.md`
- **Tests:** `ui_frame`, `ui_layout_containers`, `ui_system`, `ui_layer_table`, `ui_layering`, `ui_library`
- **Status:** Works - the components are implemented and the tests above cover anchor math, frame conversion, flex, mask clipping and the layer table
- **Open:** the aspect-ratio container is `UIAspectRatio` (12.1.11; it does not yet follow a world-space Canvas). UI Frame rotation and scale are in (children inherit them; old scenes load with no turn and a scale of 1)
- **Related:** 12.9, 12.10, 12.11, 12.6
- **Words:** canvas, CanvasScaler, anchors, anchors (UI), anchor preset, stretch, margins, UI Frame, UIFrame, pivot, flex, flexbox, layout group, grid layout, mask, safe area, notch, reference resolution, Screen Match, Expand, Shrink, sort order
- **Seen as:** a HUD is the wrong size on another resolution; a menu is cut off on a phone; a button drifts when the window resizes; children overlap in a row or column; a scroll list shows items outside its box; text sits under the notch
- **Ask me like:** "work on 12.1.3, convert old anchored widgets to UI Frames"; "the pause menu is cropped on a portrait phone"

### 12.2 Widgets: button, image, raw image, text, panel, progress, rating
- **System:** Game UI
- **What:** The basic building blocks of a screen: buttons, panels, text, pictures, progress bars, rating stars and the crosshair, each with shapes, borders, shadows and state colours.
- **Parts:**
  - 12.2.1 Button - `Components/UIButton` - hover/pressed/disabled colours, shape, shadow, calls the sibling script's on_click() or a native method
  - 12.2.2 Native button actions - `Components/NativeUIActions` - Button On Click to a component method (Target, Function, Arg), e.g. Drink on a survival stat
  - 12.2.3 Text - `Components/TextRenderer` - 8x8 bitmap or TTF text, world or screen space, box with alignment, localized key, shadow, typewriter reveal
  - 12.2.4 Panel - `Components/UIPanel` - background card with gradient, border, shadow and shape
  - 12.2.5 Shapes - `UI/UIShape` - rectangle, rounded, circle, pill and polygon silhouettes with row spans and hit tests
  - 12.2.6 Image - `Components/UIImage` - texture, tint, nine-slice, fill (cooldowns), preserve aspect, circle/rounded mask
  - 12.2.7 Raw Image - `Components/UIRawImage` - texture through a UV rect: tile, scroll, mirror
  - 12.2.8 Progress bar - `Components/UIProgressBar` - fill bar with segments, trail, number format
  - 12.2.9 Radial progress - `Components/UIRadialProgress` - ring or pie, cooldowns, spinner mode
  - 12.2.10 Rating - `Components/UIRating` - clickable star rating with half stars
  - 12.2.11 Crosshair - `Components/Crosshair` - screen-centre reticle with gap, dot and outline
  - 12.2.12 Radial menu - `Components/UIGameHud` (UIRadialMenu) - a wheel of up to 12 choices opened by a key or a call, picked by direction, writes the choice to a variable, on_select()
  - 12.2.13 Kill feed - `Components/UIGameHud` (UIKillFeed) - the stack of "A > B [weapon]" lines that age out and fade; Push from a script or `Announce` to every feed
  - 12.2.14 Ammo counter - `Components/UIGameHud` (UIAmmoCounter) - "12 / 90" with bullet pips, low and empty colours, RELOADING; reads a Ranged Weapon, variables or typed numbers
  - 12.2.15 Interaction prompt - `Components/UIGameHud` (UIInteractionPrompt) - a key cap and a word that fades in only when the player is near a target (or a variable is set); the key runs on_interact()
  - 12.2.16 Objective tracker - `Components/UIGameHud` (UIObjectiveTracker) - the active quests and their objectives (ticks and "2/5") from the scene's Quest Log, placeable and restylable
  - 12.2.17 Compass - `Components/UIGameHud` (UICompass) - a heading strip (N, E, S, W, degrees) with markers for named objects; heading from an object, the camera or a variable
  - 12.2.18 Item tooltip card - `Components/UIGameHud` (UIItemTooltipCard) - the card for one item from the item database (rarity colour, stats, compare with what is worn), same words as the inventory tooltips
  - 12.2.19 Ability icon - `Components/UIGameHud` (UIAbilityIcon) - an icon with a cooldown ring (the sibling UIRadialProgress), seconds left, key and charges; Use(), on_ability_use(), on_ability_ready()
  - 12.2.20 Rich text links and icons - `UI/RichText`, `Components/UIDataGlue` (UIRichLinks) - `[url=target]words[/url]` underlined and clickable (on_link, Prefs ui_link) and `[icon=item or image]` inline pictures
- **Code:** `Components/UIButton`, `Components/NativeUIActions`, `Components/TextRenderer`, `Components/UIPanel`, `UI/UIShape`, `Components/UIImage`, `Components/UIRawImage`, `Components/UIProgressBar`, `Components/UIRadialProgress`, `Components/UIRating`, `Components/Crosshair`, `Components/UIGameHud`, `UI/UIGameHudDraw`
- **API:** `UIButton`, `UIPanel`, `TextRenderer`, `UIImage`, `UIRawImage`, `UIProgressBar`, `UIRadialProgress`, `UIRating`, `Crosshair`, `UIRadialMenu` (Open, Close, Choose, Chosen), `UIKillFeed` (Push, Clear), `UIAmmoCounter` (SetAmmo, Text), `UIInteractionPrompt`, `UICompass` (Heading), `UIItemTooltipCard` (Show, Hide), `UIAbilityIcon` (Use, Reset, IsReady, SecondsLeft); script: `ui_set_text`, `ui_get_text`, `ui_clicked`, `ui_set_progress`, `ui_set_fill`, `ui_set_interactable`
- **Editor:** GameObject > UI (and the UI view's + Add menu); Inspector headers UI Button, UI Panel, UI Image, UI Raw Image, Text, UI Progress Bar, UI Radial Progress, UI Rating, Crosshair; GameObject > UI > Game HUD (Health Bar, Radial Menu, Kill Feed, Ammo Counter, Interaction Prompt, Objective Tracker, Compass, Item Tooltip Card, Ability Icon); Inspector headers of those
- **Docs:** `docs/ui/in_game_ui.md` (Images, Building blocks), `docs/engine_api.md`
- **Tests:** `ui` (tests/test_ui.cpp), `ui_extra`, `uiwidgets`, `uishape`, `text`, `minimap`, `ui_renderer_golden`, `world_text_rich` (rich text on world text, `[size=N]`, line heights), `ui_library2`, `ui_library2_example`, `ui_library2_shots`
- **Status:** Works - implemented per the headers; tests cover hit testing, serialization of every style field, nine-slice, fill, shapes, text options
- **Open:** rich text (`TextRenderer::richText`, tags parsed by `UI/RichText.hpp`, including `[size=N]`; see `docs/ui/in_game_ui.md`) works on screen-space and world text (`ui2d::DrawWorldText`, test `world_text_rich`); `[url=...]` links and `[icon=...]` pictures draw on screen-space text only (12.2.20; icons in the pixel font, not measured for a TTF font); a line is as tall as its largest size, but a line's width is not measured with `[size]` (wrapping and centring ignore it); world text is drawn in flat (2D) scenes only; no rating or progress "data source" beyond the Bar Bind (12.13)
- **Related:** 12.3, 12.7, 12.11, 2.9, 1.8
- **Words:** button, panel, label, text, TextRenderer, image, UIImage, raw image, nine-slice, 9-slice, progress bar, health bar, radial, cooldown, rating, stars, crosshair, reticle, shape, rounded corners, pill, shadow, gradient
- **Seen as:** a button does nothing on click; text is blurry or too small; an image shows a red box or "can't load"; a bar does not fill; corners are square when they should be round; text does not update when the language changes
- **Ask me like:** "work on 12.2.8, segmented progress bars"; "the health bar should follow the hp variable"

### 12.3 Input widgets: slider, toggle, input field, dropdown, stepper, keybind
- **System:** Game UI
- **What:** Controls the player changes: sliders, checkboxes and switches, text boxes, dropdown lists, numeric steppers, "press a key to bind" fields and a swatch colour picker.
- **Parts:**
  - 12.3.1 Slider - `Components/UISlider` - drag to a value in a range, whole-number mode, step, format, on_change()
  - 12.3.2 Toggle - `Components/UIToggle` - checkbox or sliding switch with label, on_toggle()
  - 12.3.3 Input field - `Components/UIInputField` - OS text input, caret, placeholder, number or password mode, character whitelist, multiline, on_submit(); reachable by keyboard / pad menu navigation (`NavigateUI`: d-pad highlights, A / Enter starts editing; `focusable`, saved in scenes; on an Xbox the on-screen keyboard comes up, see 18.10.8)
  - 12.3.4 Dropdown - `Components/UIDropdown` - header plus open option list, swallows the click under the list
  - 12.3.5 Stepper - `Components/UIStepper` - [-] value [+] with step and range
  - 12.3.6 Keybind field - `Components/UIKeybindField` - listen for a key, Escape cancels, Backspace resets, saves to Prefs
  - 12.3.7 Colour picker - `Components/UIColorPicker` - swatch strip built from child buttons and a preview panel
  - 12.3.8 Range slider - `Components/UIRangeSlider` - one track, two handles (low and high), step, whole numbers, minimum gap, nearest-handle drag, keys swap handles, on_change()
  - 12.3.9 Input validator - `Components/UIInputValidator` - rules for the UI Input Field on the same object (required, length, email, whole number, number range, letters, must equal another field), red ring and message, on_valid() and on_invalid()
- **Code:** `Components/UISlider`, `Components/UIToggle`, `Components/UIInputField`, `Components/UIDropdown`, `Components/UIStepper`, `Components/UIKeybindField`, `Components/UIColorPicker`, `Components/UIRangeSlider`, `Components/UIInputValidator`, `editor/UIInspectorOverlay.*`, `editor/UIInspectorWidgetsMore.*`
- **API:** `UISlider`, `UIToggle`, `UIInputField`, `UIDropdown`, `UIStepper`, `UIKeybindField`, `UIColorPicker`, `UIRangeSlider` (SetRange, SetLow, SetHigh, Low, High), `UIInputValidator` (Check, IsValid, Error); script handlers `on_change`, `on_toggle`, `on_submit`, `on_keybind_change`; `ui_slider_value`, `ui_set_slider`, `ui_toggle_value`, `ui_dropdown_value`
- **Editor:** Inspector headers for each (UI Slider, UI Toggle, UI Input Field, UI Dropdown, UI Stepper, UI Color Picker); Create > UI > Controls
- **Docs:** `docs/ui/in_game_ui.md`, `docs/engine_api.md`
- **Tests:** `ui` (tests/test_ui.cpp), `ui_extra`, `uiwidgets`, `ui_overlays`, `ui_input_guard`, `uishape`, `ui_library`, `ui_library_example`, `ui_library_shots`
- **Status:** Works - implemented and tested except the colour picker, which has no test of its own
- **Open:** radio buttons exist: `UIToggle` with Style = Radio and a group name (`radioGroup`; picking one clears the others in its group, see `docs/ui/in_game_ui.md`). Virtual joystick, D-pad, touch button, and tap, double tap, long press, swipe, pinch and two-finger rotate are in (`docs/engine/input.md`). Search bar, date and time picker and sandboxed file picker are `UISearchBar`, `UIDateTimePicker` and `UIFilePicker`
- **Related:** 12.2, 12.4, 12.12, 8.3
- **Words:** slider, volume slider, checkbox, toggle, switch, input field, text box, password, dropdown, combo, option list, stepper, keybind, rebind button, colour picker, swatch
- **Seen as:** a slider will not drag or jumps; typing does nothing or opens game input; Enter does not submit; a dropdown list draws under other widgets or lets clicks through; the bind field does not remember its key
- **Ask me like:** "work on 12.3.3, add a multiline text area"; "add radio buttons"

### 12.4 Lists, tabs, modals, context menu, tooltips, scroll views
- **System:** Game UI
- **What:** Bigger interface pieces: scrolling regions, long virtual lists, tab bars, dialogs that block input, right-click menus, tooltips, toasts, slot grids and drag and drop.
- **Parts:**
  - 12.4.1 List View - `Components/UIListView` - virtualized rows from a template (10,000 rows cost like 10), items or script binding, rows never saved
  - 12.4.2 Tabs - `Components/UITabs` - five styles, per-tab icon/badge/enabled, scrolling overflow, prev/next keys, pages, script control
  - 12.4.3 Modal - `Components/UIModal` - dimmed backdrop, blocks other widgets and focus, stack, Escape or gamepad B closes, on_modal_close()
  - 12.4.4 Context menu - `Components/UIContextMenu` - right-click items, separators, onSelect and on_context_select()
  - 12.4.5 Tooltip - `Components/UITooltip`, `UI/TooltipPlace` - hover delay, keeps the box on screen (flips and clamps)
  - 12.4.6 Scroll view - `Components/UIScrollView` - vertical and horizontal, scrollbars, wheel, Shift+wheel, measured or fixed content
  - 12.4.7 Toast - `Components/UIToast` - host plus UIToastItem cards (info, success, warning, error) stacking with a slide
  - 12.4.8 Slot grid - `Components/UISlotGrid` - rows by columns of button slots with selection (no inventory logic)
  - 12.4.9 UI drag and drop - `Components/UIDraggable` - UIDraggable and UIDropTarget with on_drop() and on_receive(); the world-sprite twin is `Components/Draggable` (Draggable and DropZone)
  - 12.4.10 Inventory screen input - `engine/src/UI/InventoryInput.cpp` - hotbar and grid layout, hit testing and the drag state machine shared by player and editor (header is `Inventory/InventoryInput`, belongs to 11.1)
  - 12.4.11 Menu bar - `Components/UIAppParts` (UIMenuBar) - File / Edit style menus that drop down, with separators, greyed entries and shortcut text; keys and a click claim; writes the choice to a variable, on_select()
  - 12.4.12 Toolbar - `Components/UIAppParts` (UIToolbar) - a row of icon buttons with toggles, one-of-a-group runs and separators; the toggle states are saved and written to variables
  - 12.4.13 Tree view - `Components/UIAppParts` (UITreeView) - nested rows that open and close, one selected row, keyboard walking, scrolling, only the visible rows drawn
  - 12.4.14 Data table - `Components/UIAppParts` (UIDataTable) - columns and rows, header-click sorting (numbers as numbers), a selection that follows the row, scrolling and row virtualisation (10000 rows tested)
  - 12.4.15 Wizard - `Components/UIAppParts` (UIWizard) - steps with a progress strip, Back and Next, a step can refuse Next until its form or condition is valid, a page object per step
  - 12.4.16 Form group - `Components/UIAppParts` (UIFormGroup) - labelled input boxes made from a spec, each checked by a UI Input Validator, answers written to variables, Submit()
  - 12.4.17 Colour picker, advanced - `Components/UIColorPicker`, `Components/UIAppParts` (UIColorSquare), `Render/ColorHSV` - the swatch strip plus a hue / saturation square and value and alpha sliders (off by default)
  - 12.4.18 Style library - `Scene/UIStyleLib`, `Components/UIStyleVariant`, `assets/ui/ui_styles.okaydata` - 111 named styles made from shape, fill, border, effect and four state looks, with 5 sizes and 4 densities, applied to buttons, panels, inputs, dropdowns, bars, toggles, sliders, tabs and layout groups; script `ui_set_style`
  - 12.4.19 Look library - `Scene/UIStyleLib`, `assets/ui/ui_themes.okaydata` - 54 looks (12 built-in, 42 in data) put on one screen or widget with `ui_set_look`, no global theme, `.okaylook` presets, old `.okaytheme` files usable as a look, look sound names
  - 12.4.20 Vector icons - `UI/UIIcons`, `UI/UIIconDraw`, `assets/ui/ui_icons.okaydata` - 371 icons drawn by our own code from shapes, crisp at any size, used as `icon:name` on an Image, a Button or in rich text
  - 12.4.21 Screens as data and the Starter Pack - `Scene/UIScreens`, `assets/ui/ui_screens.okaydata` - 56 ready-made screens in 9 sections (34 from data with working buttons, 22 older ones), layout variants, a Starter Pack main menu to game over flow
  - 12.4.22 UI Gallery and the simpler GameObject > UI menu - `Scene/UIGalleryIndex`, `editor/UIGalleryWindow`, `editor/UIMenuModel` - one searchable list of every component, style, theme, icon and screen with preview and one-click add; a flat list of nine essentials (Text, Image, Button, Panel, Text Field, Slider, Toggle, Dropdown, Scroll Area) then Game HUD, Menus & Screens and More (twelve entries in all; five near-copies are Gallery-only)
- **Code:** `Components/UIListView`, `Components/UITabs`, `Components/UIModal`, `Components/UIContextMenu`, `Components/UITooltip`, `UI/TooltipPlace`, `Components/UIScrollView`, `Components/UIToast`, `Components/UISlotGrid`, `Components/UIDraggable`, `Components/Draggable`, `engine/src/UI/InventoryInput.cpp`, `editor/UIInspectorOverlay.*`
- **API:** `UIListView`, `UITabs` (Select, Layout), `UIModal::Open/Close`, `UIContextMenu`, `UITooltip`, `PlaceTooltip`, `UIScrollView`, `UIToast`; script `ui_set_tab`, `ui_tab_value`, `ui_set_tab_badge`, `ui_drop_source`, `ui_drop_target`
- **Editor:** Inspector headers (UI Tabs with Generate Pages, UI Scroll View, UI List View, UI Modal, UI Context Menu, UI Tooltip, UI Draggable, UI Drop Target, UI Slot Grid); Create > UI > Controls and Layout
- **Docs:** `docs/ui/in_game_ui.md` (Tabs section), `docs/engine_api.md`
- **Tests:** `ui_tabs`, `ui_overlays`, `ui_layout_containers`, `ui_extra`, `ui_nav_touch`, `ui_input_guard`, `item_dragdrop` (world drag and drop), `ui_library3`, `ui_library3_example`, `ui_library3_shots` (menu bar, toolbar, tree view, data table, wizard, form group, colour picker), `ui_library4`, `ui_library4_example`, `ui_library4_shots` (styles, themes, icons, screens, gallery), `menu_bar_model`
- **Status:** Works - modals, context menu, keybind, virtual list, horizontal scroll and the new tabs came with the UI plan P1 PRs (ROADMAP: #381, #386, #391); toast and slot grid have no tests of their own
- **Open:** the old row listed "2-D navigation (UI plan P0-P4)": navigation, touch and modals are on main (see 12.12), so only the later plan phases remain (12.7, 12.10, 12.13); accordion, breadcrumbs, pagination, skeleton and bottom sheet are `UIAccordion`, `UIBreadcrumbs`, `UIPagination`, `UISkeleton` and `UIBottomSheet`. Slice 3 of the library added the menu bar, toolbar, tree view, data table, wizard, form group and the colour picker's advanced mode (12.4.11 to 12.4.17; gamepad focus, scroll-bar dragging, sub-menus and table column resize are open, see `docs/ui/in_game_ui.md`). Still missing from the library request: carousel
- **Related:** 12.12, 12.5, 11.1, 12.7
- **Words:** list view, scroll view, scroll, tabs, tab bar, modal, dialog, popup, context menu, right-click menu, tooltip, toast, notification, slot grid, drag and drop, drop target
- **Seen as:** a long list is slow or drops rows; tabs do not switch pages or overflow; a dialog lets clicks through to widgets behind it; Escape does not close a modal; a tooltip runs off the screen or never shows; scrolling with a finger does not work
- **Ask me like:** "work on 12.4.1, bind a leaderboard list to an array"; "tooltips get cut off at the screen edge"

### 12.5 HTML UI
- **System:** Game UI
- **What:** A whole menu or HUD written as text and turned into real widget objects: either a line-based markup (called OkayUI markup here) or a small HTML plus CSS subset, with reusable styles and custom widgets.
- **Parts:**
  - 12.5.1 Line markup - `Components/UIDocument` - one widget per indented line, `style` classes, `define` custom widgets with parameters, data binding with `{key}`
  - 12.5.2 HTML and CSS mode - `Components/UIDocument` - tags to widgets, tag/class/id/inline selectors, a CSS property subset, onclick/onchange scripts (auto-detected when the text starts with `<`)
  - 12.5.3 Diagnostics and rebuild - `Components/UIDocument` - unknown types and keys reported with line numbers; Rebuild replaces generated widgets
- **Code:** `Components/UIDocument`, `editor/main.cpp` (UI Document inspector, ~34885-34936)
- **API:** `UIDocument::markup`, `UIDocument::Rebuild`; script handlers written inline as OkayScript
- **Editor:** Inspector header "UI Document" (markup editor and Rebuild)
- **Docs:** `docs/ui/in_game_ui.md`
- **Tests:** `uidocument`
- **Status:** Works - parser and builder are in the engine and covered by `uidocument` (markup, CSS, defines, binding, round trip)
- **Open:** no flexbox or grid, no media queries, no external CSS/JS files (per `docs/ui/in_game_ui.md`); possible naming clash: the markup is called "OkayUI markup" but builds scene widgets, not the OkayUI toolkit of area 40; the UI plan asked for a UIDocument-to-hierarchy round trip in the editor (not found)
- **Related:** 12.7, 12.13, 40.5
- **Words:** UIDocument, HTML UI, CSS, UXML, USS, markup, UI toolkit, define, style, onclick, template
- **Seen as:** a menu written as text looks different from the HTML; a CSS rule does nothing; a custom widget does not repeat; the document rebuilds and loses hand edits
- **Ask me like:** "work on 12.5.2, add flex layout to the HTML mode"

### 12.6 World-space UI
- **System:** Game UI
- **What:** UI that lives in the 3D world: floating labels and health bars over objects, a full Canvas drawn on a plane in the world, and single widgets placed as 3D objects.
- **Parts:**
  - 12.6.1 World label - `Components/WorldUI` - text with optional panel and bar anchored to a world point, scales with distance (nameplates, damage numbers, markers)
  - 12.6.2 World-space Canvas - `Components/Canvas`, `Components/UIWorldContext` - "World Space" switch, design resolution, pixels per unit, billboard; every widget projects through the camera
  - 12.6.3 Standalone 3D widget - `Components/WorldSpaceUI` - any widget becomes its own in-world object, optional constant on-screen size
- **Code:** `Components/WorldUI`, `Components/WorldSpaceUI`, `Components/UIWorldContext`, `Components/Canvas`
- **API:** `WorldUI`, `WorldSpaceUI`, `UIWorldCtx`, `GetUIScreenRect`
- **Editor:** Create > UI > 3D UI (in-world); Inspector headers World UI (3D label), World Space UI (3D), Canvas > World Space
- **Docs:** `docs/ui/in_game_ui.md`
- **Tests:** `worldcanvas`, `worldtoscreen`, `ui_renderer_options`, `ui_nameplate_bound` (what is drawn: card, pill, bar and texts at five sizes and two fonts), `ui_text_example` (the shipped sample), `ui_text_shots` (headless pictures)
- **Status:** Works - implemented; `worldcanvas` checks widgets projecting through the camera context
- **Open:** per `docs/ui/in_game_ui.md`: steeply tilted panels draw as axis-aligned rects (approximate); the Scene view shows world labels but not full world canvases (use the Game view); panels, progress bars and text scale with the projection and text honours its alignment (the other widget kinds in world space were not checked: they may still draw at design size)
- **Related:** 12.1, 12.11, 4.8
- **Words:** world space UI, 3D UI, nameplate, health bar over head, floating text, damage numbers, billboard, world canvas, in-world menu, terminal
- **Seen as:** a nameplate does not follow its object; in-world text is mirrored or too big far away; a button in a world panel cannot be clicked; the panel does not show in the Scene view
- **Ask me like:** "work on 12.6.1, floating damage numbers"; "the in-world shop panel is not clickable"

### 12.7 Themes and the launcher-matching UI kit
- **System:** Game UI
- **What:** The Slate look shared with the launcher, one-click style presets for each widget, copy and paste of a widget's look, ready-made kit pieces and prebuilt screens (main menu, pause, settings, HUD, lobby, shop, loading), and a skin component.
- **Parts:**
  - 12.7.1 Slate palette and kit - `Scene/UITemplates` - Card, Heading, List Row, Badge, Avatar, Divider, button kinds, Switch, Spinner, Notification
  - 12.7.2 Prebuilt screens - `Scene/UITemplates` - Main Menu, Pause, Settings, Confirm Dialog, HUD, Health Bar, Dialog Box, Shop, Game Over, Lobby, Scoreboard, Leaderboard, Matchmaking, five loading screens; each lands on one shared Canvas
  - 12.7.3 Style presets and copy/paste style - `Scene/UIStyles` - per-component preset chips, Copy style / Paste style
  - 12.7.4 UI Theme component - `Components/UITheme` - twelve built-in looks (Dark, Light, Sci-fi, Fantasy, Modern Flat and seven more, see `docs/ui/in_game_ui.md`) plus a custom palette, baked onto child widgets on request; looks can be saved as `.okaytheme` files in the project and loaded again; the companion `UIStyleVariant` component gives a widget one of seven roles (Default, Primary, Secondary, Danger, Ghost, Outline, Pill)
  - 12.7.5 UI font - `Components/TextRenderer`, `editor/UIRuntimeTools.cpp` (UI Theme window, Text in this scene) - launcher Roboto by default, scene-chosen TTF/OTF, or classic pixel font
  - 12.7.6 UI Theme window - `editor/main.cpp` (~42418-42667) - reusable styles applied across widgets, "Apply to All UI"
- **Code:** `Scene/UITemplates`, `Scene/UIStyles`, `Components/UITheme`, `editor/main.cpp` (`DrawUIThemer`, `DrawUIWidgetItems`)
- **API:** `UITemplates::AddMainMenu/AddPauseMenu/AddSettings/AddHUD/AddShop...`, `UIStyles::ApplyButton/ApplyPanel...`, `UITheme::Apply`; script `apply_ui_theme`, `set_ui_theme`, `ui_style("classic")`
- **Editor:** GameObject > UI (Kit, Prebuilt Screens), View > Editors & Tools > UI Theme, "Look" chips at the top of each UI inspector, Save Selected as UI
- **Docs:** `docs/ui/in_game_ui.md` (Adding UI in the editor, Theming)
- **Tests:** `ui_templates`, `ui_tabs`, `uicapture_look`, `runtime_ui` (UITheme looks, roles and saved `.okaytheme` files)
- **Status:** Partial - kit, screens and presets are implemented and tested; UITheme (12 looks, roles, saved `.okaytheme` files) is tested in `test_runtime_ui` but is still a one-shot skin baked onto widgets, not the stylesheet system the UI plan describes
- **Open:** "full component library" (see the missing list in 12.3 and 12.4); stylesheet assets with selectors, hover/pressed/focused/disabled states and transitions (UI plan P2; this part is still open); a real blur behind panels is not possible with the painter (per the `UITheme` header)
- **Related:** 12.2, 12.8, 12.10, 40.2
- **Words:** theme, skin, Slate, launcher look, UI kit, template, prebuilt screen, main menu, HUD, preset, style, copy style, Look chips, UITheme, UI font, dark mode
- **Seen as:** a new widget does not match the launcher colours; a prebuilt screen overlaps another; "Apply to All UI" changes too much; the font looks pixelated or wrong; centred menus draw on top of each other
- **Ask me like:** "work on 12.7.4, stylesheet assets with hover states"; "add a Settings screen to this scene"

### 12.8 Loading, pause and settings screens
- **System:** Game UI
- **What:** Drop-in screens: a loading overlay with seven layouts, a pause menu (Resume, Restart, Main Menu, Quit, volume sliders) and a settings screen bound to audio, window and render quality.
- **Parts:**
  - 12.8.1 Loading screen - `Components/LoadingScreen` - show-on-start or scene transition, progress, fade, rotating tips, bar and spinner styles, logo, slow zoom
  - 12.8.2 Loading layouts - `Components/LoadingScreenLayout` - one draw-command list (rect, gradient, image, text, arc) drawn identically by the player and the editor preview
  - 12.8.3 Pause menu - `Components/PauseMenu` - Escape or Start on any pad toggles, B on a pad closes it (2026-11-22, controller-only play), freezes time, free cursor, builds editable UI objects in the scene, keyboard and gamepad
  - 12.8.4 Settings screen - `Components/SettingsScreen` - Music, Effects, Monitor, Display mode, Resolution, Refresh rate, VSync, Quality; Apply then "Keep these settings?" for 10 seconds; Text size, Colour filter, High contrast, Reduce motion, Reduce flashing, Subtitles, Sound captions, Hold to toggle, Aim assist, High-vis focus and Focus thickness bound to `Accessibility` (applied live, saved to Prefs on Done); Done returns to the pause menu
- **Code:** `Components/LoadingScreen`, `Components/LoadingScreenLayout`, `Components/PauseMenu`, `Components/SettingsScreen`, `editor/main.cpp` (Loading Screen and Pause Menu inspectors ~31719, ~29517)
- **API:** `LoadingScreen::Begin("Scene")`, `PauseMenu`, `SettingsScreen::AnyOpen`, `GameInputBlocked`
- **Editor:** Inspector headers Loading Screen (live animated preview, Look buttons) and Pause Menu; Create > UI > Prebuilt Screens > Menus and Loading Screens; Localized switch (Localization window)
- **Docs:** `docs/ui/in_game_ui.md` (Loading screens)
- **Tests:** `loading_screen`, `loading_screen_layout`, `pausemenu`, `pause_menu`, `ui_input_guard`, `ui_templates`, `accessibility_wired`
- **Status:** Works - implemented and tested (headless loading logic, pause freeze and quit flag, pause card at three aspects)
- **Open:** no known gaps; save-slot UI components (area 35) are not here
- **Related:** 12.7, 7.4, 1.8, 35
- **Words:** loading screen, splash, pause menu, settings screen, options menu, resume, quit, tips, progress bar, main menu
- **Seen as:** the pause menu does not freeze the game or free the mouse; the settings sliders do nothing; the loading screen never ends or flashes; the pause card is cut off on a tall screen
- **Ask me like:** "work on 12.8.1, add a video background to the loading screen"; "Escape does not open the pause menu"

### 12.9 Mobile scaling
- **System:** Game UI
- **What:** Making UI fit phones and tablets: screen-shape matching, safe area, touch scrolling and the Game view's device emulator (43 phones, foldables and tablets plus a custom device; real resolution and density, touch with two fingers, keyboard, tilt, slow-device and network conditions, several devices side by side).
- **Parts:**
  - 12.9.1 Screen match modes - `Components/Canvas` - Expand keeps a landscape layout whole on a portrait phone
  - 12.9.2 Safe area insets - `Components/UISafeArea` - the host sets `UISafeInsets()` (the editor from the emulated device, a mobile build from the OS); the per-frame layout pass in `UI/UILayoutUpdate` is shared by player and editor
  - 12.9.3 Touch scrolling - `Components/UITouchScroll` - finger drag and fling in scroll and list views
  - 12.9.4 Device emulator - `editor/DeviceEmulatorModel.hpp` (device table, safe areas per orientation, placement and mouse-to-touch maths, touch emulation, keyboard, tilt, conditions, settings; no UI library) and `editor/DeviceEmulator.cpp` (drawing and frame-loop feed; main.cpp only calls `DevEmu*`) - 43 devices (iPhone, Android, foldables, iPad, Android tablets) with pixels, ppi, corner radius, cut-out (notch, island, punch hole, home button), status and home/nav bars, insets for all four turns; a Custom device saved in the project; Fit / 100% / zoom with pan; 3D rendered at the device's pixels; the Screen API reports the device (`Screen.dpi`, `orientation`, `safeArea*`, `darkMode`, `keyboardHeight`); animated rotate and auto-rotate from the tilt; the mouse is a finger (touch events, Alt = second finger for pinch / rotate, Alt+Shift = two-finger pan, touch points shown); an on-screen keyboard for game text fields that shrinks the safe area; status bar (time, signal, battery), light / dark theme, Android Back = Escape; tilt pad feeding `Input.acceleration`; frame-rate cap and Slow / Offline network (through the net simulator) while playing; up to 3 more devices side by side; screenshots to `Logs/Screenshots`. Settings per project in `ProjectSettings/device_emulator.cfg`; the old okay_settings.txt keys (`gamedevice2`, `gamedeviceland`, `gamesafearea`, `gamedevice`) are still read and written
  - 12.9.5 Device simulator window - View > Simulator (`editor/DeviceEmulator.cpp` toolbar and side panel, `editor/DeviceFrameDraw.cpp` our own generic bezels drawn with OkayUI, `DrawSimulatorWindow` in main.cpp) - the game on the device in its own dockable window that becomes the game's surface while shown (the Game view shows a note); toolbar: device, rotate left / right, Home, Lock, volume down / up, screenshot, screen recording (an uncompressed AVI, our own RIFF writer, 15 frames a second, `Logs/Recordings`), zoom Fit / 100% / Physical size (the monitor's pixels per inch, with a bank-card check) / percents; side panel: tilt pad, presets (upright, flat, landscape left / right, upside down, face down), Shake, gyroscope rate; location with city presets; battery and charging; dark theme; system language from the project's localization languages; network Online / Slow 3G / LTE / WiFi / Offline with transfer timing; interruptions (Home, Lock, incoming call, low-memory warning) that pause the game (`Game::PushPause("device")`) and reach scripts as `on_application_pause(paused)`, `on_low_memory()`, `on_device_button(name)` (`okay/Core/DeviceStatus.hpp`, `okay/Scene/SceneDeviceEvents.hpp`); performance: frame cap or the screen's refresh rate, a low-end throttle that pads frames (an approximation, not the device's real speed), the device's memory budget (half its memory) against what the game added since Play; touch: touches only (the desktop wheel kept out; the finger can stop acting as the mouse); up to 8 custom devices saved in the project with memory, refresh rate and speed class
  - 12.9.6 Constant Physical Size - `Components/Canvas` (`ScaleMode::ConstantPhysicalSize`, `referenceDpi`, default 160 = Android's dp), `Components/UIAnchor` (`UIPhysicalScale`) - a design pixel is 1/referenceDpi inch on a phone or tablet (one that reports its orientation: the platform layer or the simulator), so buttons are the same size under the thumb on every phone; a desktop draws it 1:1; saved as the canvas record's last number; Inspector "UI Scale Mode" and "Reference DPI"
  - 12.9.7 Fingers on every widget - `Components/UITouchScroll` (`UITouchPress`, `UIWidgetPointer`, `UITouchNear`, `UITouchNearRect`, `UIMinTouchTargetDp`, `UITouchReachPx`), `UITouchOtherTargetUnder` in `Components/EventSystem` - each button, toggle, slider, range slider, stepper, tab bar, dropdown header, text field, rating and scroll bar follows its own finger (two thumbs press two buttons or drag two sliders; a lifted, cancelled or lost finger never leaves a press stuck; no hover on touch); buttons, toggles, steppers, tabs, dropdowns, fields and ratings act on the lift and a drag cancels them, sliders and scroll bars keep the finger while it drags, hold-repeat fires on touch-down; a minimum touch target (Event System "Min Touch Target", default 44 dp, 0 = off) lets a small widget take a finger close to it (also keybind fields and the app-style widgets through `UIWidgetPointerLocal`; a finger reaches a thin scroll bar within half the target of the edge), but only where no other tappable widget is right under the finger; the mouse gets no extra reach; tooltips show on a long press; `UIDropdown::HoldsClick` no longer builds a list each frame
  - 12.9.8 On-screen keyboard follows the focused field - `Components/UIInputField` (`UIKeyboardFollower`), `player/PlayerRun.cpp` - a field taking the focus calls `okay::mobile::ShowKeyboard`, losing it `HideKeyboard` (only the changes, so a script's own `Device.ShowKeyboard` is left alone); the editor's simulator opens its keyboard from the text focus itself
  - 12.9.9 The focused field above the keyboard - `UI/UILayoutUpdate` (`UIKeyboardLift`, `UIKeyboardAvoid`, run by `UpdateUILayouts`), `UICanvas::KeyboardPan` applied by `GetUIScreenRect` and `UIResolveOrigin` to top-level widgets - while a field has the focus and `Screen.keyboardHeight` > 0 the nearest Scroll View scrolls it up, and what is left pans the whole screen-space UI up (Android's adjustPan); both go back when the keyboard closes or the focus leaves; drawing and hit tests move together
- **Code:** `Components/Canvas`, `Components/UISafeArea`, `Components/UITouchScroll`, `UI/UILayoutUpdate`, `editor/DeviceEmulatorModel.hpp`, `editor/DeviceEmulator.cpp`, `editor/DeviceFrameDraw.cpp`, `Core/DeviceStatus`, `Scene/SceneDeviceEvents`
- **API:** `UISafeInsets()`, `Canvas::screenMatch`, `Canvas::ScaleMode::ConstantPhysicalSize`, `Canvas::referenceDpi`, `UIPhysicalScale`, `UITouchScroll::Step`, `UITouchPress::Update`, `EventSystem::minTouchTarget`, `UIKeyboardFollower::Step`, `UICanvas::Dpi/Orientation/DarkTheme/KeyboardHeight` (scripts: `Screen.width/height/dpi/orientation/safeAreaX/Y/Width/Height/darkMode/keyboardHeight`), `Input::FeedAcceleration` (scripts: `Input.acceleration`, OkayScript `device_acceleration()`), `okay::device::Current()` (scripts: `Device.batteryLevel/batteryCharging/networkReachability/systemLanguage/volume/appPaused`, `Location.enabled/latitude/longitude/accuracy`, `Input.gyroRate`), events `on_application_pause`, `on_low_memory`, `on_device_button`
- **Editor:** View > Simulator (its own window: device, rotate, Home, Lock, volume, screenshot, record, zoom, sensors and environment panel); Game view Device menu (grouped), Rotate (right-click: the other way), Zoom, Back (Android), "..." device options (the same sections as the Simulator's panel); Canvas "Add Safe Area"
- **Docs:** `docs/ui/in_game_ui.md` (Phones and tablets), `docs/platform/web_mobile.md`
- **Tests:** `device_emulator`, `okayui_port_devframe` (golden picture of the device frames and app screens), `menu_bar_model` (View > Simulator), `ui_nav_touch` (multi-touch, every widget on its own finger, touch targets and one-frame taps, the scroll bar's finger, the field above the keyboard, the keyboard follower), `ui_render_bench` (0 allocations per frame on the mobile tier), `ui_system` (Constant Physical Size, its save, the safe area on a turn), `ui_frame`, `ui_input_guard`, `script_camera` (screen_w / screen_h)
- **Status:** Works - match modes, safe area and touch scroll are implemented; touch tap and fling are covered by `ui_nav_touch`
- **Open:** device simulator: never run on Windows or with a real window here (built and unit-tested on Linux; the editor itself was only syntax-checked), the throttle is a frame-time padding, not the device's speed; memory is the editor process's growth since Play (the engine has no per-game counter); the network condition reaches the game's sockets (delay, loss; no bandwidth limit) but not web requests; the recording is uncompressed (large) and has no sound; volume buttons are events and `Device.volume`, they do not change the game's audio; no notification-shade or permission prompts; extra devices are a display only (input goes to the main one) and use the main device's UI layout pass. `UITouchScroll` is covered by `ui_touch_scroll`. On-screen controls are in: virtual joystick, D-pad and touch button (`Components/TouchControls`, `docs/engine/input.md`)
- **Related:** 12.1, 8.4, 18.2
- **Words:** mobile, phone, tablet, foldable, safe area, notch, punch hole, dynamic island, portrait, landscape, touch, pinch, emulator, simulator, device frame, resolution, dpi, on-screen keyboard, accelerometer, tilt, dark mode, status bar
- **Seen as:** UI is tiny or cropped on a phone; buttons sit under the notch; finger scrolling does not work; the device preview shows the wrong insets
- **Ask me like:** "work on 12.9.4, add more phone presets"; "add a virtual joystick for mobile"

### 12.10 UI editing in the editor
- **System:** Game UI
- **What:** How designers build UI inside the editor: a UI-only Scene view mode and a dockable UI tab, click-drag handles, alignment tools, UI inspectors and a preview that draws through the same renderer as the game.
- **Parts:**
  - 12.10.1 UI view and tab - `editor/main.cpp` (`DrawViewport`, ~41508-42171) - "UI" toolbar button, View > UI Editing Mode and UI Editor (separate tab), frame against the Game view resolution
  - 12.10.9 Device preview in the UI view - `editor/DeviceEmulator.cpp` (`DevEmuUIEdit*`, one block at the end), `editor/main.cpp` (`DrawViewport`) - with a phone picked (the same device as the Game view and the Simulator) the UI view shows its Device dropdown and Rotate button instead of the screen list, draws the phone's body, rounded corners, cut-out, status and home bar over the UI, and makes the phone's safe area, density, orientation and theme the screen facts while the view edits and draws, so Safe Area containers, anchors and Constant Physical Size canvases lay out (and are picked and dragged) as on the phone, also when the Game view is hidden; the "Safe area" overlay outlines the phone's own safe area (a 5% inset with no device); the UI view's toolbar row wraps instead of running off a narrow view; demo `OKAY_UI_DEMO=mobileui` (with `OKAY_UI_PLAY` its text field takes the focus above the simulator's keyboard)
  - 12.10.2 UI overlay and handles - `editor/SceneUIEdit.cpp` (`DrawUIOverlay`, `EditUIWidgets`) - clickable and draggable widgets, resize handles, smart guides, grid and Subdivide snap, off-screen outline
  - 12.10.3 Align and distribute - `editor/main.cpp` (~38073-38200), `Scene/UILayoutTools` - Align, Distribute, Match size, Stack, Wrap in Panel, Fit to Children
  - 12.10.4 Preview painter - `editor/UIPreviewPainter.*` - ui2d::Painter over a draw list in Dear ImGui's names (drawn by OkayUI since 2026-11-27), so the preview equals the built game
  - 12.10.5 Layout inspectors - `editor/UIInspectorLayout.*` - flex fields, scroll axis, UI Frame, Flex Item, Mask, List View, "Use UI Frame" and "Convert all UI"
  - 12.10.6 Overlay-widget inspectors - `editor/UIInspectorOverlay.*` - UI Modal, UI Context Menu, UI Keybind Field and their Create > UI builders
  - 12.10.7 Create > UI menus - `editor/main.cpp` (`DrawUIWidgetItems` ~5389-5550, menu ~6092-6248) - single widgets, kit, prebuilt screens, 3D UI
  - 12.10.8 Widget inspectors - `editor/main.cpp` (~34698-36498) - Canvas, Event System, UI Button, Panel, Input Field, Dropdown, Slider, Tabs and the rest
- **Code:** `editor/UIPreviewPainter.*`, `editor/UIInspectorLayout.*`, `editor/UIInspectorOverlay.*`, `editor/main.cpp`, `Scene/UILayoutTools`, `Scene/UIStyles`
- **API:** menu items GameObject > UI, View > Editors & Tools > UI Editing Mode, UI Editor (separate tab), UI Theme
- **Editor:** Scene view (UI button, "..." menu toggle for the overlay), UI tab, Inspector
- **Docs:** `docs/editor/editor.md` (UI editing), `docs/ui/in_game_ui.md`
- **Tests:** `ui_frame` (undo through `editor/EditorState.cpp`), `ui_renderer_options`, `editor` (selftest)
- **Status:** Partial - the UI view, handles, tools and inspectors exist; items the UI plan P4 asked for are not all there
- **Open:** UI plan P4: anchor preset picker and pivot handles, UI prefabs with variants, UIDocument-to-hierarchy round trip, a `--selftest` that creates and saves a UI prefab (none found); the editor's Scene view shows no full world-space canvases
- **Related:** 15.3, 15.2, 12.1, 12.7, 12.11
- **Words:** UI editing mode, UI tab, UI editor, UI overlay, handles, smart guides, snap, subdivide, align, distribute, Create > UI, UIPreviewPainter, UI inspector
- **Seen as:** a widget cannot be dragged or resized in the UI view; the preview differs from the game; the UI is invisible in the Scene view; alignment tools are greyed out; undo of a UI move misbehaves
- **Ask me like:** "work on 12.10.2, anchor handles in the UI view"; "the editor UI preview does not match Play"

### 12.11 UI renderer, painters and batching
- **System:** Game UI
- **What:** The single sorted UI pass that draws every screen-space widget, the small painter interface it draws through, and a batcher that turns draw calls into a few GPU geometry calls.
- **Parts:**
  - 12.11.1 Scene UI pass - `UI/UIRenderer` - `RenderSceneUI(scene, painter, w, h, options)` sorts by canvas, draw order and hierarchy; options for edit-time resting state and world labels
  - 12.11.2 Painter interface - `UI/UIPainter` - SDL-free drawing surface (rects, lines, textures, geometry, clip, colour mods)
  - 12.11.3 Window painter - `Platform/Painter` - `okay::platform::Painter` extends `ui2d::Painter` with textures, clear and present: the OpenGL painter (`engine/src/Platform/GLPainter.cpp`) or the software one (`okayui/soft`; a picture drawn straight but scaled, like the game picture in the app's touch editor, works out each column's and row's texels once per triangle instead of per pixel, with whole-number bilinear weights: about 3x faster paint); the old SDL painter `UI/UIPainterSDL` was deleted with SDL
  - 12.11.4 Batch painter - `UI/UIBatcher` - one vertex buffer and atlas, few draw calls (target: 500 widgets under 1 ms and 20 calls)
  - 12.11.5 Drawing helpers - `UI/UIRenderer` - FillUIShape, rings, shadows, TTF text, minimap raster helpers shared with inventory and loading overlays
  - 12.11.6 Golden scenes - `tests/ui_golden_scenes.hpp` - scenes drawn and compared with `tests/golden/ui/*.png`
  - 12.11.7 Crisp at any size - `UI/UIRenderer`, `UI/UIBatcher`, `UI/UIFontPolicy` - circles, rings, triangles, thick lines, round pictures and the crosshair ring are rasterised on the device pixel grid with analytic coverage; pictures sample linearly (nearest in the pixel-art look) through `Painter::SetImageFilter`; baked glyph sizes step by about 6% above 32 px so the cache stays bounded; "UI filtering": Smooth by default, Pixel-art with the scene UI font "pixel", `OKAY_UI_FILTER=pixel|smooth` overrides (`docs/ui/in_game_ui.md` "Crisp at any size", try it `docs/try_it.md` crisp1)
  - 12.11.8 UI quality (Fast / Good / Best / Old look) - `UI/UIRenderer`, `UI/UIImageScale`, `UI/UIFontPolicy`, `Graphics/TtfFont`, `Graphics/TtfRaster` - exact edge coverage from sub-scan-lines, device-pixel snapping of shapes and borders, text on the pixel grid (quarter-pixel faces, sub-pixel glyph phases in Best), stem darkening, kerning from `kern`/`GPOS`, soft shadow mesh, dithered gradients (Best), filtered picture downscale (`Painter::LoadTextureSized`); scene setting `uiQuality` (UI Theme > Text in this scene > UI quality), `OKAY_CLASSIC_UI=1` and `OKAY_UI_QUALITY` override; example scene `examples/ui_quality` (`docs/ui/in_game_ui.md`, try it `docs/try_it.md` ui-quality-1)
- **Code:** `UI/UIRenderer`, `UI/UIPainter`, `Platform/Painter`, `UI/UIBatcher`, `UI/UIShape`, `UI/UIImageScale`, `tests/ui_golden_scenes.hpp`, `tests/ui_quality_scene.hpp`, `editor/UIPreviewPainter.*`
- **API:** `okay::ui2d::RenderSceneUI`, `ui2d::Painter`, `platform::Painter`, `ui2d::BatchPainter::Flush`, `UIRenderOptions`
- **Editor:** Game view and Scene UI preview draw through it (via `UIPreviewPainter`)
- **Docs:** `docs/ui/in_game_ui.md` (Crisp at any size), `docs/ui/in_game_ui.md`
- **Tests:** `ui_renderer_golden`, `ui_render_bench`, `ui_renderer_options`, `ui_layering`, `ui_layer_table`, `uishape`, `ui_crisp`, `ui_quality`
- **Status:** Works - UI plan P0 (shared layer table, renderer moved out of the player, batching) is on main per ROADMAP #361; benchmark and golden tests exist
- **Open:** UI quality is checked only on our software painter (`okayui/soft`; the golden pictures were first made with SDL's, now deleted), not on Windows, the GL / Direct3D 11 drivers or high-DPI; turned or scaled (UI Frame) widgets keep a hard outer edge; no linear-light blending, no project-wide quality default; the player (`player/PlayerRun.cpp`) still draws other overlays itself (inventory, crafting, F1 panel); no GPU blur
- **Related:** 12.10, 12.2, 2.9, 40.3
- **Words:** UI renderer, RenderSceneUI, painter, batcher, draw calls, atlas, golden image, layer table, UI performance, window painter
- **Seen as:** UI is slow with many widgets; a widget draws in the wrong order; UI looks different in editor and player; text is not drawn; a golden image test fails
- **Ask me like:** "work on 12.11.4, UI draw call count"; "the editor preview and the player draw the pause menu differently"

### 12.12 UI input, focus and navigation
- **System:** Game UI
- **What:** How the pointer, keyboard, gamepad and fingers reach widgets: top-most hit testing, hover and selection, 2-D focus movement, modal input blocking and the "game input blocked" guard.
- **Parts:**
  - 12.12.1 Event System - `Components/EventSystem` - the one place game UI input goes through: UIRaycast (draw order, hidden widgets skipped), Hovered, Pressed, Selected, IsPointerOverUI; sends enter/exit along the parent chain, down, up, click and drag begin/drag/drag end past a drag threshold (scripts: on_mouse_enter, on_mouse_exit, on_mouse_down, on_mouse_up, on_click, on_drag_start, on_drag, on_drag_end, on_cancel); widgets reach the pointer through it (UIClipHitTest asks UIEventSystemReaches, so a covered widget gets no hover or click); settings saved with the scene: drag threshold, navigation on/off, block world clicks (Scene::DispatchPointer and GameInputBlocked), submit/cancel/navigate actions, first selected; NavigateUI reads them and reports the focus to it; a scene with UI and no Event System keeps the old widget input and logs one warning; Inspector shows the settings with tooltips, a live readout in Play and a warning for two Event Systems; script `ui_selected()`
  - 12.12.2 Navigation - `Components/UINavigation` - nearest widget in the pressed direction, wrap, value widgets keep Left/Right, focus scrolls into view; the ring shows for keyboard, gamepad and script focus and hides on a mouse click
  - 12.12.3 Touch input - `Components/UITouchScroll` - finger drag, fling, tap fires on lift
  - 12.12.4 Input guards - `Components/UIModal`, `Components/SettingsScreen` - modals and open screens block game input (Input::UICaptured, GameInputBlocked)
  - 12.12.5 Hit testing contract - `Components/UIWorldContext`, `Components/UIElement` - one widget rect used for draw, click and drag in screen and world space
  - 12.12.6 Focus graph - `UI/FocusGraph` - (#574) directional focus with tab order, explicit links, wrap and focus traps; `BuildFocusGraph(scene, graph)` fills it from the visible, focusable widgets; `NavigateUI` uses its tab order and links through UI Focus Hint (12.12.7); arrow moves still use the same scoring directly
  - 12.12.7 Focus hint - `Components/UIDataGlue` (UIFocusHint) - tab order and explicit Up/Down/Left/Right neighbours for `NavigateUI`; Tab and Shift+Tab walk the tab order (reading order without hints)
- **Code:** `Components/EventSystem`, `Components/UINavigation`, `Components/UITouchScroll`, `Components/UIModal`, `Components/SettingsScreen`, `Components/UIWorldContext`, `UI/FocusGraph`, `Components/UIDataGlue`
- **API:** `NavigateUI`, `UIRaycast`, `UIRaycastTarget`, `SceneEventSystem`, `EventSystem::IsPointerOverUI`, `EventSystem::Select`, `EventSystem::FrameEvents`, `UIEventSystemReaches`, `UIBlocksWorldPointer`, `Input::UICaptured`
- **Editor:** Event System inspector: settings with tooltips, live pointer / hovered / pressed / selected / last event readout in Play, a warning when the scene has two; the UI view uses the same rects for click-to-select
- **Docs:** -
- **Tests:** `ui_nav_touch`, `ui_overlays`, `ui_input_guard`, `uicapture_look`, `ui_system`, `focus_remap`, `ui_focus`, `ui_focus_render`, `ui_library2` (Tab order and links)
- **Status:** Works - navigation, touch and focus rules are implemented and tested; a focus graph with tab order, links and traps (`UI/FocusGraph`, `BuildFocusGraph` in `UINavigation.hpp`) merged in #574; `NavigateUI` now uses its tab order and explicit links through UI Focus Hint (12.12.7), tested in `ui_library2`
- **Open:** the arrow keys still pick the neighbour by the same geometry rule `NavigateUI` always used (a hint only overrides one direction); focus traps are still the modal check, not a FocusGraph group (the accessibility text size, colour filter and high contrast are applied by the UI renderer, 32.3); the focus ring is themed and tied to high-visibility focus and a thickness scale (`UI/UIFocus`, tests `ui_focus`, `ui_focus_render`); remapping all UI actions and screen-reader hints belong to area 32. Touch gestures (tap, double tap, long press, swipe, pinch, rotate) are in `docs/engine/input.md`. A mouse double-click is still not its own UI event. The Event System's raycast uses the screen rects, so a world-space canvas does not cover screen widgets for it; it is not added to a scene on its own (a scene without one logs a warning and keeps the old widget input).
- **Related:** 8.3, 8.4, 32.1, 12.4
- **Words:** event system, hover, pressed, selected, gamepad navigation, focus, D-pad, keyboard menu navigation, touch, tap, pointer over UI, input capture, UICaptured
- **Seen as:** gamepad cannot move through a menu; focus ring stays on a hidden widget; clicks on the HUD also fire in the world; the camera keeps turning while a menu is open; the wrong widget gets the click
- **Ask me like:** "work on 12.12.2, explicit neighbour links for navigation"; "my character shoots when I click a button"

### 12.13 Data binding, UI animation and script control
- **System:** Game UI
- **What:** Making UI react without code or from scripts: bars and labels that follow variables, intro/idle/outro animations, and script calls that read and change widgets by name.
- **Parts:**
  - 12.13.1 Bar bind - `Components/UIBarBind` - progress bar or radial fill follows a visual-script variable or a Prefs value
  - 12.13.2 Text bind - `Components/UITextBind` - `format` with `{key}` placeholders filled each frame, `{score|0}` defaults
  - 12.13.6 Owner keys - `Components/UIOwnerData` - `{owner.name}`, `{owner.level}`, `{owner.health}`, `owner.healthFrac`: text and bars read the character the UI is a child of (the nameplate uses them); no owner falls back to the global variable
  - 12.13.3 UI Animation - `Components/UIAnimation` - fade, slide, pop, drop intros, pulse/bob/sway/blink/glow loops, outro that can hide the object
  - 12.13.4 Script control by name - `Scripting/OkayScriptVM` - `ui_set_text`, `ui_set_progress`, `ui_show`, `ui_hide`, `ui_play`, `ui_clicked`, drop helpers, `tween_ui_move`, `tween_ui_size`
  - 12.13.7 Two-way bind - `Components/UIDataGlue` (UIBind) - a slider, stepper, toggle, dropdown, range slider or input field writes a variable when the player changes it and shows the variable when anything else changes it
  - 12.13.8 Visible if - `Components/UIDataGlue`, `Components/UIVars` (UIVisibleIf) - shows or hides an object from a variable or an expression (`hp < 30`, `!hasKey`, `score >= 10 && lives > 0`)
  - 12.13.9 List bind - `Components/UIDataGlue` (UIListBind) - an array variable (a visual-script list or an Actions array) fills the sibling UIListView; `{item}`, `{index}` and map fields fill the row template's texts
  - 12.13.10 Hot reload - `Components/UIDataGlue` (UIHotReload) - watches a UI markup file or an `.okaytheme` while the game runs and applies it when it changes
  - 12.13.5 Typed scripts and graph nodes - `Script/EngineApi` - UI component members reachable from the typed language and from Engine API nodes; the visual node Show/Hide UI
- **Code:** `Components/UIBarBind`, `Components/UITextBind`, `Components/UIAnimation`, `Components/UIDataGlue`, `Components/UIVars`, `Scripting/OkayScriptVM`, `Script/EngineApi`
- **API:** `UIBarBind`, `UITextBind`, `UIBind`, `UIVisibleIf`, `UIListBind`, `UIHotReload` (ReloadNow), `UIAnimation::Play/PlayOut/Stop`, script `ui_*`, `tween_ui_*`
- **Editor:** Inspector headers UI Text Bind, UI Bar Bind, UI Animation; the prebuilt HUD wires hp, score and loading variables
- **Docs:** `docs/ui/in_game_ui.md`, `docs/scripting/scripting.md` (UI section), `docs/engine_api.md`
- **Tests:** `ui_animation`, `ui` (bar bind, text bind), `uidocument` (binding), `ui_extra` (UI script API, tweens), `ui_nameplate_bound` (owner keys), `ui_library2` (bind, visible-if, list bind, hot reload), `ui_library2_example`
- **Status:** Partial - bindings, animation and name-based script calls work; the generic script API from the UI plan (P3) is not there
- **Open:** UI plan P3 not found: `ui_create`, `ui_destroy`, `ui_find`, generic `ui_get/ui_set(prop)`, events `on_hover_enter`, `on_hover_exit`, `on_value_changed`, two-way binding to SyncVars (UI Bind covers variables and the Actions pools, 12.13.7; networked SyncVars are not bound), visual nodes On Value Changed, Set Progress, Focus, Create Widget; a settings menu built purely from nodes; UI Bind writes the number the widget holds (a dropdown also writes its words to `<var>_text`) but not a stat or a networked value; the list bind reads arrays of numbers and visual-script lists, not a database
- **Related:** 14.4, 13.7, 1.2, 12.4
- **Words:** data binding, bind, UIBarBind, UITextBind, UIAnimation, fade in, slide in, pulse, ui_set_text, ui_show, HUD variable, score label, health bar bind
- **Seen as:** a score label stays at its first value; a health bar does not follow hp; an intro animation snaps; a script cannot find a widget by name
- **Ask me like:** "work on 12.13.4, add ui_create and ui_destroy"; "bind a leaderboard to a player-score array"
