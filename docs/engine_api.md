# Engine API reference

Generated from the engine's binding table (`engine/src/Script/EngineApi.cpp`): the same bindings
typed scripts (`okayscript-next`, `class Name : Behaviour`) call and the visual-script
**Engine API** nodes run. Don't edit this page by hand;
after changing the table, regenerate it with `OKAY_WRITE_API_DOCS=1 ./tests/test_vs_types`
(run from the build folder). The `vs_types` test fails while it's out of date.

In a graph, members of GameObject, Transform and Rigidbody act on the graph's own object, or on
whatever is wired into (or typed into) their last input, **Target**. Steps run in the flow;
value nodes give a value whenever something reads them.

## GameObject

An object in the scene.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `gameObject.name` | `GameObject.name` | value | Target (Object) | name (Text) | The object's name (as shown in the Hierarchy). |
| `gameObject.name = name` | `GameObject.name=` | step | name (Text), Target (Object) | - | The object's name (as shown in the Hierarchy). |
| `gameObject.tag` | `GameObject.tag` | value | Target (Object) | tag (Text) | The object's tag. |
| `gameObject.tag = tag` | `GameObject.tag=` | step | tag (Text), Target (Object) | - | The object's tag. |
| `gameObject.active` | `GameObject.active` | value | Target (Object) | active (Bool) | Whether the object is active. Inactive objects don't update or draw. |
| `gameObject.active = active` | `GameObject.active=` | step | active (Bool), Target (Object) | - | Whether the object is active. Inactive objects don't update or draw. |
| `gameObject.transform` | `GameObject.transform` | value | Target (Object) | transform (Object) | The object's Transform (position, rotation, scale). |
| `GameObject.Find(name)` | `GameObject.Find/1` | value | name (Text) | Result (Object) | The first switched-on object with this name, or a "Parent/Child" path; none when there is none. |
| `GameObject.FindWithTag(tag)` | `GameObject.FindWithTag/1` | value | tag (Text) | Result (Object) | The first switched-on object with this tag. |

## Transform

Position, rotation and scale of an object.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `transform.position` | `Transform.position` | value | Target (Object) | position (Vector3) | Position in the world. |
| `transform.position = position` | `Transform.position=` | step | position (Vector3), Target (Object) | - | Position in the world. |
| `transform.localPosition` | `Transform.localPosition` | value | Target (Object) | localPosition (Vector3) | Position relative to the parent. |
| `transform.localPosition = localPosition` | `Transform.localPosition=` | step | localPosition (Vector3), Target (Object) | - | Position relative to the parent. |
| `transform.eulerAngles` | `Transform.eulerAngles` | value | Target (Object) | eulerAngles (Vector3) | Rotation in the world, as X / Y / Z angles in degrees. |
| `transform.eulerAngles = eulerAngles` | `Transform.eulerAngles=` | step | eulerAngles (Vector3), Target (Object) | - | Rotation in the world, as X / Y / Z angles in degrees. |
| `transform.localEulerAngles` | `Transform.localEulerAngles` | value | Target (Object) | localEulerAngles (Vector3) | Rotation relative to the parent, in degrees. |
| `transform.localEulerAngles = localEulerAngles` | `Transform.localEulerAngles=` | step | localEulerAngles (Vector3), Target (Object) | - | Rotation relative to the parent, in degrees. |
| `transform.localScale` | `Transform.localScale` | value | Target (Object) | localScale (Vector3) | Scale relative to the parent. |
| `transform.localScale = localScale` | `Transform.localScale=` | step | localScale (Vector3), Target (Object) | - | Scale relative to the parent. |
| `transform.forward` | `Transform.forward` | value | Target (Object) | forward (Vector3) | The direction the object faces (its +Z), in the world. |
| `transform.right` | `Transform.right` | value | Target (Object) | right (Vector3) | The object's right (+X), in the world. |
| `transform.up` | `Transform.up` | value | Target (Object) | up (Vector3) | The object's up (+Y), in the world. |
| `transform.gameObject` | `Transform.gameObject` | value | Target (Object) | gameObject (Object) | The object this Transform belongs to. |
| `transform.Translate(offset)` | `Transform.Translate/1` | step | offset (Vector3), Target (Object) | - | Move by an offset (relative to the parent). |
| `transform.Translate(x, y, z)` | `Transform.Translate/3` | step | x (Number), y (Number), z (Number), Target (Object) | - | Move by x, y, z (relative to the parent). |
| `transform.Rotate(degrees)` | `Transform.Rotate/1` | step | degrees (Vector3), Target (Object) | - | Turn by X / Y / Z degrees around the object's own axes. |
| `transform.Rotate(x, y, z)` | `Transform.Rotate/3` | step | x (Number), y (Number), z (Number), Target (Object) | - | Turn by x, y, z degrees around the object's own axes. |
| `transform.LookAt(target)` | `Transform.LookAt/1` | step | target (Vector3), Target (Object) | - | Turn so forward points at a world position. |

## Vector3

A point or direction: x, y, z.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `vector.magnitude` | `Vector3.magnitude` | value | Vector3 (Vector3) | magnitude (Number) | The length. |
| `vector.normalized` | `Vector3.normalized` | value | Vector3 (Vector3) | normalized (Vector3) | The same direction with length 1. |
| `Vector3.zero` | `Vector3.zero` | value | - | zero (Vector3) | (0, 0, 0) |
| `Vector3.one` | `Vector3.one` | value | - | one (Vector3) | (1, 1, 1) |
| `Vector3.up` | `Vector3.up` | value | - | up (Vector3) | (0, 1, 0) |
| `Vector3.down` | `Vector3.down` | value | - | down (Vector3) | (0, -1, 0) |
| `Vector3.right` | `Vector3.right` | value | - | right (Vector3) | (1, 0, 0) |
| `Vector3.left` | `Vector3.left` | value | - | left (Vector3) | (-1, 0, 0) |
| `Vector3.forward` | `Vector3.forward` | value | - | forward (Vector3) | (0, 0, 1) |
| `Vector3.back` | `Vector3.back` | value | - | back (Vector3) | (0, 0, -1) |
| `Vector3.Distance(a, b)` | `Vector3.Distance/2` | value | a (Vector3), b (Vector3) | Result (Number) | Distance between two points. |
| `Vector3.Dot(a, b)` | `Vector3.Dot/2` | value | a (Vector3), b (Vector3) | Result (Number) | Dot product. |
| `Vector3.Cross(a, b)` | `Vector3.Cross/2` | value | a (Vector3), b (Vector3) | Result (Vector3) | Cross product. |
| `Vector3.Lerp(a, b, t)` | `Vector3.Lerp/3` | value | a (Vector3), b (Vector3), t (Number) | Result (Vector3) | Blend from a (t = 0) to b (t = 1). |
| `Vector3.MoveTowards(current, target, maxDistance)` | `Vector3.MoveTowards/3` | value | current (Vector3), target (Vector3), maxDistance (Number) | Result (Vector3) | Step from current toward target, moving at most maxDistance. |

## Rigidbody

A physics body: velocity, mass and forces. The object needs a Rigidbody component.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<Rigidbody>().velocity` | `Rigidbody.velocity` | value | Target (Object) | velocity (Vector3) | Speed and direction in units per second. |
| `GetComponent<Rigidbody>().velocity = velocity` | `Rigidbody.velocity=` | step | velocity (Vector3), Target (Object) | - | Speed and direction in units per second. |
| `GetComponent<Rigidbody>().angularVelocity` | `Rigidbody.angularVelocity` | value | Target (Object) | angularVelocity (Vector3) | Spin around X / Y / Z in radians per second. |
| `GetComponent<Rigidbody>().angularVelocity = angularVelocity` | `Rigidbody.angularVelocity=` | step | angularVelocity (Vector3), Target (Object) | - | Spin around X / Y / Z in radians per second. |
| `GetComponent<Rigidbody>().mass` | `Rigidbody.mass` | value | Target (Object) | mass (Number) | How heavy the body is (more than 0). |
| `GetComponent<Rigidbody>().mass = mass` | `Rigidbody.mass=` | step | mass (Number), Target (Object) | - | How heavy the body is (more than 0). |
| `GetComponent<Rigidbody>().gravityScale` | `Rigidbody.gravityScale` | value | Target (Object) | gravityScale (Number) | How strongly gravity pulls it: 1 normal, 0 none. |
| `GetComponent<Rigidbody>().gravityScale = gravityScale` | `Rigidbody.gravityScale=` | step | gravityScale (Number), Target (Object) | - | How strongly gravity pulls it: 1 normal, 0 none. |
| `GetComponent<Rigidbody>().drag` | `Rigidbody.drag` | value | Target (Object) | drag (Number) | How quickly it slows down by itself (0 = never). |
| `GetComponent<Rigidbody>().drag = drag` | `Rigidbody.drag=` | step | drag (Number), Target (Object) | - | How quickly it slows down by itself (0 = never). |
| `GetComponent<Rigidbody>().isKinematic` | `Rigidbody.isKinematic` | value | Target (Object) | isKinematic (Bool) | When true, forces and gravity don't move it; only scripts do. |
| `GetComponent<Rigidbody>().isKinematic = isKinematic` | `Rigidbody.isKinematic=` | step | isKinematic (Bool), Target (Object) | - | When true, forces and gravity don't move it; only scripts do. |
| `GetComponent<Rigidbody>().AddForceAtPosition(force, point)` | `Rigidbody.AddForceAtPosition/2` | step | force (Vector3), point (Vector3), Target (Object) | - | Push it at a world point (off-centre pushes also spin it). |
| `GetComponent<Rigidbody>().AddForce(force)` | `Rigidbody.AddForce/1` | step | force (Vector3), Target (Object) | - | Push it, over the next physics step (heavier bodies move less). |
| `GetComponent<Rigidbody>().AddImpulse(impulse)` | `Rigidbody.AddImpulse/1` | step | impulse (Vector3), Target (Object) | - | Kick it at once (a jump, a hit). |
| `GetComponent<Rigidbody>().AddTorque(torque)` | `Rigidbody.AddTorque/1` | step | torque (Vector3), Target (Object) | - | Twist it around X / Y / Z (a 2D body turns by the Z part). |

## PlayerView

Switches one player between first person and third person. A Player Controller with View set to Both has one; PlayerController has the same calls.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<PlayerView>().SetView(view)` | `PlayerView.SetView/1` | step | view (Number), Target (Object) | - | Ease to a view: 0 first person (camera at the eyes), 1 third person (over the shoulder). |
| `GetComponent<PlayerView>().GetView()` | `PlayerView.GetView/0` | value | Target (Object) | Result (Number) | The view asked for: 0 first person, 1 third person. The camera may still be on its way there. |

## PlayerController

The first / third person controller. Its View says which views the player has; SetView only switches when it is Both.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<PlayerController>().SetView(view)` | `PlayerController.SetView/1` | step | view (Number), Target (Object) | - | Ease to a view: 0 first person, 1 third person. Does nothing unless the View is Both. |
| `GetComponent<PlayerController>().GetView()` | `PlayerController.GetView/0` | value | Target (Object) | Result (Number) | The view the player is in: 0 first person, 1 third person. |
| `GetComponent<PlayerController>().SetViewMode(mode)` | `PlayerController.SetViewMode/1` | step | mode (Number), Target (Object) | - | Which views the player has: 0 first person only, 1 third person only, 2 both. |

## UIColorPicker

A row of color swatches. The chosen swatch is the current color.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIColorPicker>().SetValue(index)` | `UIColorPicker.SetValue/1` | step | index (Number), Target (Object) | - | Select a swatch by index. The chip shows that color. |
| `GetComponent<UIColorPicker>().Value()` | `UIColorPicker.Value/0` | value | Target (Object) | Result (Number) | The selected swatch, or -1. |
| `GetComponent<UIColorPicker>().SetAdvanced(on)` | `UIColorPicker.SetAdvanced/1` | step | on (Bool), Target (Object) | - | Show or hide the hue / saturation square and the value and alpha sliders. |
| `GetComponent<UIColorPicker>().SetHSVA(hue, saturation, value, alpha)` | `UIColorPicker.SetHSVA/4` | step | hue (Number), saturation (Number), value (Number), alpha (Number), Target (Object) | - | Make a colour from hue (0 to 360 degrees), saturation, value and alpha (each 0 to 1). |
| `GetComponent<UIColorPicker>().Hex()` | `UIColorPicker.Hex/0` | value | Target (Object) | Result (Text) | The current colour as "#RRGGBB" ("#RRGGBBAA" when see-through). |

## Crosshair

An aim reticle. SpreadRecover pulls an extra gap back to 0; 0 keeps the authored spread.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<Crosshair>().SetSpread(pixels)` | `Crosshair.SetSpread/1` | step | pixels (Number), Target (Object) | - | Set the extra gap around the ticks, in pixels. |
| `GetComponent<Crosshair>().SetSpreadRecover(pixelsPerSecond)` | `Crosshair.SetSpreadRecover/1` | step | pixelsPerSecond (Number), Target (Object) | - | How fast the extra gap eases back to 0. 0 leaves the spread where it is. |
| `GetComponent<Crosshair>().KickSpread(pixels)` | `Crosshair.KickSpread/1` | step | pixels (Number), Target (Object) | - | Push the ticks apart. They ease back while spread recover is above 0. |
| `GetComponent<Crosshair>().Spread()` | `Crosshair.Spread/0` | value | Target (Object) | Result (Number) | The extra gap around the ticks, in pixels. |

## UIRadialProgress

A ring or pie. Thickness 0 is a pie. Spin turns the arc into a loader.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIRadialProgress>().SetValue(value)` | `UIRadialProgress.SetValue/1` | step | value (Number), Target (Object) | - | Fill fraction from 0 to 1. |
| `GetComponent<UIRadialProgress>().SetThickness(pixels)` | `UIRadialProgress.SetThickness/1` | step | pixels (Number), Target (Object) | - | Ring width in pixels. 0 draws a pie. |
| `GetComponent<UIRadialProgress>().SetStartAngle(degrees)` | `UIRadialProgress.SetStartAngle/1` | step | degrees (Number), Target (Object) | - | Where the arc starts. 0 is 12 o'clock. |
| `GetComponent<UIRadialProgress>().SetClockwise(on)` | `UIRadialProgress.SetClockwise/1` | step | on (Bool), Target (Object) | - | Fill clockwise when on. |
| `GetComponent<UIRadialProgress>().SetSpin(on)` | `UIRadialProgress.SetSpin/1` | step | on (Bool), Target (Object) | - | Spin the arc as a loader. |
| `GetComponent<UIRadialProgress>().SetShowPercent(on)` | `UIRadialProgress.SetShowPercent/1` | step | on (Bool), Target (Object) | - | Draw the fill as a percent in the middle. |

## UISlotGrid

A grid of buttons. Selecting one fires on_change. It does not know about inventory.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UISlotGrid>().SetValue(index)` | `UISlotGrid.SetValue/1` | step | index (Number), Target (Object) | - | Select a slot by index. -1 clears the selection. |
| `GetComponent<UISlotGrid>().SetColumns(columns)` | `UISlotGrid.SetColumns/1` | step | columns (Number), Target (Object) | - | How many slots across (1 to 16). |
| `GetComponent<UISlotGrid>().SetRows(rows)` | `UISlotGrid.SetRows/1` | step | rows (Number), Target (Object) | - | How many slots down (1 to 16). |
| `GetComponent<UISlotGrid>().Value()` | `UISlotGrid.Value/0` | value | Target (Object) | Result (Number) | The selected slot, or -1. |

## UIDropdown

A dropdown. Search, a row cap and per-option glyphs are optional.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIDropdown>().SetSearchable(on)` | `UIDropdown.SetSearchable/1` | step | on (Bool), Target (Object) | - | Show a search row that filters the options while the list is open. |
| `GetComponent<UIDropdown>().SetMaxVisible(rows)` | `UIDropdown.SetMaxVisible/1` | step | rows (Number), Target (Object) | - | How many matching options the open list shows. 0 shows every match. |
| `GetComponent<UIDropdown>().SetOptionIcon(index, glyph)` | `UIDropdown.SetOptionIcon/2` | step | index (Number), glyph (Text), Target (Object) | - | A short glyph drawn in front of one option. |
| `GetComponent<UIDropdown>().Searchable()` | `UIDropdown.Searchable/0` | value | Target (Object) | Result (Bool) | True when the open list has a search row. |

## UIScrollView

A scroll view. Inertia, elastic edges and the bar style are optional.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIScrollView>().SetInertia(rate)` | `UIScrollView.SetInertia/1` | step | rate (Number), Target (Object) | - | Wheel glide. 0 scrolls one notch immediately. Higher stops the glide sooner. |
| `GetComponent<UIScrollView>().SetElastic(on)` | `UIScrollView.SetElastic/1` | step | on (Bool), Target (Object) | - | Let the content pass the ends, then spring back. |
| `GetComponent<UIScrollView>().SetBarStyle(style)` | `UIScrollView.SetBarStyle/1` | step | style (Number), Target (Object) | - | Scrollbar: 0 the usual bar, 1 thin, 2 hidden until the view is scrolling. |

## UITabs

A tab bar. Closable tabs fire on_tab_close. Vertical is a style.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UITabs>().SetClosable(on)` | `UITabs.SetClosable/1` | step | on (Bool), Target (Object) | - | Draw an X on each tab. Clicking it removes that tab. |
| `GetComponent<UITabs>().CloseTab(index)` | `UITabs.CloseTab/1` | step | index (Number), Target (Object) | - | Remove one tab and fire on_tab_close. |
| `GetComponent<UITabs>().Count()` | `UITabs.Count/0` | value | Target (Object) | Result (Number) | How many tabs are left. |

## UITooltip

A hover tooltip. It already waits and follows the cursor. Rich text and the offset are optional.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UITooltip>().SetRichText(on)` | `UITooltip.SetRichText/1` | step | on (Bool), Target (Object) | - | Draw <b> and #rrggbb in the tooltip text. |
| `GetComponent<UITooltip>().SetOffset(x, y)` | `UITooltip.SetOffset/2` | step | x (Number), y (Number), Target (Object) | - | Pixels from the cursor to the box. 14, 14 is the usual spot. |
| `GetComponent<UITooltip>().SetDelay(seconds)` | `UITooltip.SetDelay/1` | step | seconds (Number), Target (Object) | - | How long the pointer must hover before the tooltip shows. |

## UIInputField

A text field. Password, a character limit and integer or decimal mode already exist. Multiline is optional.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIInputField>().SetMultiline(on)` | `UIInputField.SetMultiline/1` | step | on (Bool), Target (Object) | - | Enter inserts a newline instead of submitting. |
| `GetComponent<UIInputField>().SetMaxLength(length)` | `UIInputField.SetMaxLength/1` | step | length (Number), Target (Object) | - | The most characters the field accepts. |
| `GetComponent<UIInputField>().SetContentType(type)` | `UIInputField.SetContentType/1` | step | type (Number), Target (Object) | - | 0 standard, 1 integer, 2 decimal, 3 password. |

## UIToast

A stack of toast notifications. The object needs a UI Toast.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIToast>().Push(title, body, kind)` | `UIToast.Push/3` | step | title (Text), body (Text), kind (Number), Target (Object) | - | Show a toast. kind: 0 info, 1 success, 2 warning, 3 error. |
| `GetComponent<UIToast>().SetDuration(seconds)` | `UIToast.SetDuration/1` | step | seconds (Number), Target (Object) | - | How long a new toast stays up, in seconds. |
| `GetComponent<UIToast>().SetCorner(corner)` | `UIToast.SetCorner/1` | step | corner (Number), Target (Object) | - | Where the stack sits: 0 top-right, 1 top-left, 2 bottom-right, 3 bottom-left, 4 top-center. |
| `GetComponent<UIToast>().SetMaxStack(count)` | `UIToast.SetMaxStack/1` | step | count (Number), Target (Object) | - | How many toasts stay on screen. The oldest one drops off past this. |
| `GetComponent<UIToast>().Count()` | `UIToast.Count/0` | value | Target (Object) | Result (Number) | How many toasts are on screen right now. |

## UIModal

A modal dialog. Style Card restyles the Card, Title, Message, Confirm and Cancel inside it.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIModal>().Open()` | `UIModal.Open/0` | step | Target (Object) | - | Show the dialog. |
| `GetComponent<UIModal>().Close()` | `UIModal.Close/0` | step | Target (Object) | - | Hide the dialog. Fires on_modal_close. |
| `GetComponent<UIModal>().SetStyleCard(on)` | `UIModal.SetStyleCard/1` | step | on (Bool), Target (Object) | - | Turn the card styling on or off. Off leaves the dialog as it was authored. |
| `GetComponent<UIModal>().SetCardRadius(radius)` | `UIModal.SetCardRadius/1` | step | radius (Number), Target (Object) | - | Corner radius of the card named Card, in pixels. |
| `GetComponent<UIModal>().SetTitle(text)` | `UIModal.SetTitle/1` | step | text (Text), Target (Object) | - | Title text. Empty leaves whatever the Title label already says. |
| `GetComponent<UIModal>().SetMessage(text)` | `UIModal.SetMessage/1` | step | text (Text), Target (Object) | - | Body text. Empty leaves whatever the Message label already says. |
| `GetComponent<UIModal>().SetConfirmText(text)` | `UIModal.SetConfirmText/1` | step | text (Text), Target (Object) | - | Confirm button label. Empty leaves the button's own label. |
| `GetComponent<UIModal>().SetCancelText(text)` | `UIModal.SetCancelText/1` | step | text (Text), Target (Object) | - | Cancel button label. Empty leaves the button's own label. |
| `GetComponent<UIModal>().IsOpen()` | `UIModal.IsOpen/0` | value | Target (Object) | Result (Bool) | True while the dialog is shown. |

## UITheme

A saved skin for panels, buttons, sliders and the rest of the UI kit. The object needs a UI Theme.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UITheme>().SetPreset(preset)` | `UITheme.SetPreset/1` | step | preset (Number), Target (Object) | - | Switch to a built-in look and bake it: 0 custom, 1 dark, 2 light, 3 sci-fi, 4 fantasy. |
| `GetComponent<UITheme>().Apply()` | `UITheme.Apply/0` | step | Target (Object) | - | Bake this skin onto this object and its children. Widgets keep their positions. |
| `GetComponent<UITheme>().ApplyTo(objectName)` | `UITheme.ApplyTo/1` | step | objectName (Text), Target (Object) | - | Bake this skin onto the named object and its children. |

## UISlider

A draggable value. The object needs a UI Slider. on_change fires when the value moves.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UISlider>().SetValue(value)` | `UISlider.SetValue/1` | step | value (Number), Target (Object) | - | Set the value (snaps to the step). Fires OnValueChanged when it changes. |
| `GetComponent<UISlider>().SetStep(step)` | `UISlider.SetStep/1` | step | step (Number), Target (Object) | - | Snap spacing. 0 keeps the slider continuous. |
| `GetComponent<UISlider>().SetFormat(format)` | `UISlider.SetFormat/1` | step | format (Text), Target (Object) | - | Value label. "{v}" is the number. Empty keeps two decimals. |
| `GetComponent<UISlider>().GetValue()` | `UISlider.GetValue/0` | value | Target (Object) | Result (Number) | The current value. |

## UIProgressBar

A fill bar (health, loading). The object needs a UI Progress Bar.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIProgressBar>().SetValue(value)` | `UIProgressBar.SetValue/1` | step | value (Number), Target (Object) | - | Fill amount, 0 to 1. A damage trail eases down when Trail is set. |
| `GetComponent<UIProgressBar>().SetSegments(count)` | `UIProgressBar.SetSegments/1` | step | count (Number), Target (Object) | - | Chunk count. 0 or 1 is one solid bar. |
| `GetComponent<UIProgressBar>().SetTrail(seconds)` | `UIProgressBar.SetTrail/1` | step | seconds (Number), Target (Object) | - | Seconds for the damage trail to catch a drop. 0 hides it. |
| `GetComponent<UIProgressBar>().SetTextFormat(format)` | `UIProgressBar.SetTextFormat/1` | step | format (Text), Target (Object) | - | Label on the bar. "{n}" is the percent, "{v}" is 0..1. |

## UIButton

A clickable button. The object needs a UI Button. on_click fires when it is pressed.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIButton>().SetEase(ease, seconds)` | `UIButton.SetEase/2` | step | ease (Number), seconds (Number), Target (Object) | - | Hover/press ease: 0 linear, 1 smooth, 2 ease-out, 3 ease-in, and how many seconds it takes. |
| `GetComponent<UIButton>().SetInteractable(on)` | `UIButton.SetInteractable/1` | step | on (Bool), Target (Object) | - | False greys the button out and ignores clicks. |
| `GetComponent<UIButton>().Press()` | `UIButton.Press/0` | step | Target (Object) | - | Click the button. Fires OnClick. |
| `GetComponent<UIButton>().Focus()` | `UIButton.Focus/0` | step | Target (Object) | - | Move keyboard and gamepad focus here, show the focus ring, and scroll it into view. |

## UISearchBar

A search field over a list. on_change fires when the text or the chosen row changes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UISearchBar>().SetQuery(text)` | `UISearchBar.SetQuery/1` | step | text (Text), Target (Object) | - | Show only the items that contain this text. Fires OnValueChanged when it changes. |
| `GetComponent<UISearchBar>().Clear()` | `UISearchBar.Clear/0` | step | Target (Object) | - | Empty the search and clear the chosen row. |
| `GetComponent<UISearchBar>().MatchCount()` | `UISearchBar.MatchCount/0` | value | Target (Object) | Result (Number) | How many items match the search. |

## UIDateTimePicker

A date and time. Invalid days are pulled back to a real calendar day. on_change fires when it changes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIDateTimePicker>().SetDate(year, month, day)` | `UIDateTimePicker.SetDate/3` | step | year (Number), month (Number), day (Number), Target (Object) | - | Set the date. 31 February becomes the last day of February. |
| `GetComponent<UIDateTimePicker>().SetTime(hour, minute)` | `UIDateTimePicker.SetTime/2` | step | hour (Number), minute (Number), Target (Object) | - | Set the clock. Hours stay in 0 to 23 and minutes in 0 to 59. |
| `GetComponent<UIDateTimePicker>().Text()` | `UIDateTimePicker.Text/0` | value | Target (Object) | Result (Text) | The date and time as text, such as 2026-02-28 14:05. |

## UIFilePicker

A file list that can only open inside one folder. on_submit fires when a file is chosen.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIFilePicker>().SetRoot(folder)` | `UIFilePicker.SetRoot/1` | step | folder (Text), Target (Object) | - | The only folder this picker may open. |
| `GetComponent<UIFilePicker>().Open(name)` | `UIFilePicker.Open/1` | step | name (Text), Target (Object) | - | Enter a folder or choose a file in the folder on screen. Paths that leave the folder do nothing. |
| `GetComponent<UIFilePicker>().Selected()` | `UIFilePicker.Selected/0` | value | Target (Object) | Result (Text) | The chosen file, relative to the folder. Empty when none is chosen. |

## UIAccordion

Stacked headings that open and close. on_change fires when one opens or closes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIAccordion>().Toggle(index)` | `UIAccordion.Toggle/1` | step | index (Number), Target (Object) | - | Open or close one section. The first section is 0. |
| `GetComponent<UIAccordion>().SetExpanded(index, open)` | `UIAccordion.SetExpanded/2` | step | index (Number), open (Bool), Target (Object) | - | Open or close one section. |
| `GetComponent<UIAccordion>().IsExpanded(index)` | `UIAccordion.IsExpanded/1` | value | index (Number), Target (Object) | Result (Bool) | True when that section is open. |

## UIBreadcrumbs

A path such as Home / Library / Books. Choosing a crumb drops the ones after it.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIBreadcrumbs>().SetPath(path)` | `UIBreadcrumbs.SetPath/1` | step | path (Text), Target (Object) | - | Replace the path. Folders are separated by /. |
| `GetComponent<UIBreadcrumbs>().Select(index)` | `UIBreadcrumbs.Select/1` | step | index (Number), Target (Object) | - | Keep this crumb and drop the ones after it. The first crumb is 0. |
| `GetComponent<UIBreadcrumbs>().Path()` | `UIBreadcrumbs.Path/0` | value | Target (Object) | Result (Text) | The path, folders separated by /. |

## UIPagination

Page buttons. The page stays inside 1 to the page count. on_change fires when the page changes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIPagination>().SetPage(page)` | `UIPagination.SetPage/1` | step | page (Number), Target (Object) | - | Show this page. Numbers outside 1 to the page count are pulled back in. |
| `GetComponent<UIPagination>().Next()` | `UIPagination.Next/0` | step | Target (Object) | - | Go to the next page. The last page stays put. |
| `GetComponent<UIPagination>().Previous()` | `UIPagination.Previous/0` | step | Target (Object) | - | Go to the previous page. The first page stays put. |
| `GetComponent<UIPagination>().SetTotal(items, perPage)` | `UIPagination.SetTotal/2` | step | items (Number), perPage (Number), Target (Object) | - | Set how many items there are and how many fit on a page, then fix the page count. |
| `GetComponent<UIPagination>().Page()` | `UIPagination.Page/0` | value | Target (Object) | Result (Number) | The page on screen, starting at 1. |

## UISkeleton

Grey bars shown while something is still loading.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UISkeleton>().SetLoading(on)` | `UISkeleton.SetLoading/1` | step | on (Bool), Target (Object) | - | True shows the loading bars. False clears them. |
| `GetComponent<UISkeleton>().IsLoading()` | `UISkeleton.IsLoading/0` | value | Target (Object) | Result (Bool) | True while the loading bars are showing. |

## UIRangeSlider

A track with two handles that pick a low and a high value. on_change fires when either moves.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIRangeSlider>().SetRange(low, high)` | `UIRangeSlider.SetRange/2` | step | low (Number), high (Number), Target (Object) | - | Move both handles. The values are snapped to the step and held inside the track. |
| `GetComponent<UIRangeSlider>().SetLow(value)` | `UIRangeSlider.SetLow/1` | step | value (Number), Target (Object) | - | Move the left handle. It stops at the right handle. |
| `GetComponent<UIRangeSlider>().SetHigh(value)` | `UIRangeSlider.SetHigh/1` | step | value (Number), Target (Object) | - | Move the right handle. It stops at the left handle. |
| `GetComponent<UIRangeSlider>().Low()` | `UIRangeSlider.Low/0` | value | Target (Object) | Result (Number) | The value of the left handle. |
| `GetComponent<UIRangeSlider>().High()` | `UIRangeSlider.High/0` | value | Target (Object) | Result (Number) | The value of the right handle. |

## UIInputValidator

Rules for the UI Input Field on the same object. on_valid and on_invalid fire when the answer changes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIInputValidator>().Check()` | `UIInputValidator.Check/0` | step | Target (Object) | Result (Bool) | Check the field now and answer true when the text is acceptable. Use it before you accept a form. |
| `GetComponent<UIInputValidator>().IsValid()` | `UIInputValidator.IsValid/0` | value | Target (Object) | Result (Bool) | True when the text passed at the last check. |
| `GetComponent<UIInputValidator>().Error()` | `UIInputValidator.Error/0` | value | Target (Object) | Result (Text) | The sentence that says what is wrong, or an empty string. |

## UIBottomSheet

A panel that slides up from the bottom. on_change fires when it opens or closes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIBottomSheet>().Open()` | `UIBottomSheet.Open/0` | step | Target (Object) | - | Slide the sheet open. |
| `GetComponent<UIBottomSheet>().Close()` | `UIBottomSheet.Close/0` | step | Target (Object) | - | Slide the sheet closed. |
| `GetComponent<UIBottomSheet>().Toggle()` | `UIBottomSheet.Toggle/0` | step | Target (Object) | - | Open it if it is closed, or close it if it is open. |
| `GetComponent<UIBottomSheet>().IsOpen()` | `UIBottomSheet.IsOpen/0` | value | Target (Object) | Result (Bool) | True while the sheet is open. |

## UIRadialMenu

A wheel of choices. on_select fires when one is chosen; Chosen() is its index (0 is the top, going clockwise).

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIRadialMenu>().Open()` | `UIRadialMenu.Open/0` | step | Target (Object) | - | Show the wheel. |
| `GetComponent<UIRadialMenu>().Close()` | `UIRadialMenu.Close/0` | step | Target (Object) | - | Hide the wheel without choosing. |
| `GetComponent<UIRadialMenu>().Choose(index)` | `UIRadialMenu.Choose/1` | step | index (Number), Target (Object) | Result (Bool) | Choose wedge number `index` as if the player picked it. False when there is no such wedge. |
| `GetComponent<UIRadialMenu>().Chosen()` | `UIRadialMenu.Chosen/0` | value | Target (Object) | Result (Number) | The wedge chosen last (-1 for none yet). |
| `GetComponent<UIRadialMenu>().IsOpen()` | `UIRadialMenu.IsOpen/0` | value | Target (Object) | Result (Bool) | True while the wheel is showing. |

## UIKillFeed

The lines that stack in a corner when something dies. Lines fade after their lifetime.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIKillFeed>().Push(killer, victim, weapon)` | `UIKillFeed.Push/3` | step | killer (Text), victim (Text), weapon (Text), Target (Object) | - | Add a line. `weapon` may be an empty string. |
| `GetComponent<UIKillFeed>().Clear()` | `UIKillFeed.Clear/0` | step | Target (Object) | - | Remove every line. |

## UIAmmoCounter

The ammo number. It reads a Ranged Weapon or variables; SetAmmo types the numbers in by hand.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIAmmoCounter>().SetAmmo(current, reserve)` | `UIAmmoCounter.SetAmmo/2` | step | current (Number), reserve (Number), Target (Object) | - | Show these numbers (used when no weapon or variable supplies them). |
| `GetComponent<UIAmmoCounter>().Text()` | `UIAmmoCounter.Text/0` | value | Target (Object) | Result (Text) | The number as shown, like "12 / 90". |

## UIInteractionPrompt

A key cap and a word that shows only when the player is near. on_interact fires when the key is pressed while it shows.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIInteractionPrompt>().SetAction(text)` | `UIInteractionPrompt.SetAction/1` | step | text (Text), Target (Object) | - | Change the word next to the key. |
| `GetComponent<UIInteractionPrompt>().IsShowing()` | `UIInteractionPrompt.IsShowing/0` | value | Target (Object) | Result (Bool) | True when the prompt should be on screen now. |

## UICompass

A heading strip. North is +Z.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UICompass>().Heading()` | `UICompass.Heading/0` | value | Target (Object) | Result (Number) | The heading now, in degrees clockwise from north. |

## UIItemTooltipCard

The card for one item from the item database.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIItemTooltipCard>().Show(item, count)` | `UIItemTooltipCard.Show/2` | step | item (Text), count (Number), Target (Object) | - | Show the card for this item id and stack size. |
| `GetComponent<UIItemTooltipCard>().Hide()` | `UIItemTooltipCard.Hide/0` | step | Target (Object) | - | Hide the card. |

## UIAbilityIcon

An ability slot with a cooldown ring. on_ability_use and on_ability_ready fire on the object's script.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIAbilityIcon>().Use()` | `UIAbilityIcon.Use/0` | step | Target (Object) | Result (Bool) | Spend a charge and start the cooldown. False when it is not ready. |
| `GetComponent<UIAbilityIcon>().Reset()` | `UIAbilityIcon.Reset/0` | step | Target (Object) | - | Make the ability ready now. |
| `GetComponent<UIAbilityIcon>().IsReady()` | `UIAbilityIcon.IsReady/0` | value | Target (Object) | Result (Bool) | True when a charge is ready. |
| `GetComponent<UIAbilityIcon>().SecondsLeft()` | `UIAbilityIcon.SecondsLeft/0` | value | Target (Object) | Result (Number) | Seconds until the next charge. |

## UIHotReload

Watches a UI markup file or .okaytheme and applies it when it changes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIHotReload>().ReloadNow()` | `UIHotReload.ReloadNow/0` | step | Target (Object) | Result (Bool) | Apply the file now. False (and the reason in the log) when it could not be applied. |

## UIMenuBar

A bar of menus. on_select fires when an entry is chosen; ChosenPath() is "File/Open".

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIMenuBar>().Open(menu)` | `UIMenuBar.Open/1` | step | menu (Number), Target (Object) | - | Drop menu number `menu` down (0 is the first). |
| `GetComponent<UIMenuBar>().Close()` | `UIMenuBar.Close/0` | step | Target (Object) | - | Close the open menu. |
| `GetComponent<UIMenuBar>().Choose(menu, entry)` | `UIMenuBar.Choose/2` | step | menu (Number), entry (Number), Target (Object) | Result (Bool) | Choose an entry as if it was clicked. False for a separator, a greyed-out entry or one that does not exist. |
| `GetComponent<UIMenuBar>().ChosenPath()` | `UIMenuBar.ChosenPath/0` | value | Target (Object) | Result (Text) | The entry chosen last, like "File/Open" (empty before the first). |
| `GetComponent<UIMenuBar>().IsOpen()` | `UIMenuBar.IsOpen/0` | value | Target (Object) | Result (Bool) | True while a menu is dropped down. |

## UIToolbar

A row of buttons, toggles and one-of-a-group choices. on_select fires when one is pressed.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIToolbar>().Press(index)` | `UIToolbar.Press/1` | step | index (Number), Target (Object) | Result (Bool) | Press button number `index` (separators count). False when it cannot be pressed. |
| `GetComponent<UIToolbar>().IsOn(index)` | `UIToolbar.IsOn/1` | value | index (Number), Target (Object) | Result (Bool) | True while the toggle or radio button is on. |
| `GetComponent<UIToolbar>().SetOn(index, on)` | `UIToolbar.SetOn/2` | step | index (Number), on (Bool), Target (Object) | - | Turn a toggle or radio button on or off without pressing it. |

## UITreeView

Nested rows that open and close. on_select fires when the selected row changes.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UITreeView>().Select(row)` | `UITreeView.Select/1` | step | row (Number), Target (Object) | Result (Bool) | Select node number `row` (opens the rows above it). False when there is no such node. |
| `GetComponent<UITreeView>().Selected()` | `UITreeView.Selected/0` | value | Target (Object) | Result (Number) | The selected node (-1 for none). |
| `GetComponent<UITreeView>().SelectedPath()` | `UITreeView.SelectedPath/0` | value | Target (Object) | Result (Text) | The selected node's path, like "World/Level 1". |
| `GetComponent<UITreeView>().Toggle(node)` | `UITreeView.Toggle/1` | step | node (Number), Target (Object) | - | Open a closed node, or close an open one. |
| `GetComponent<UITreeView>().ExpandAll()` | `UITreeView.ExpandAll/0` | step | Target (Object) | - | Open every node. |
| `GetComponent<UITreeView>().CollapseAll()` | `UITreeView.CollapseAll/0` | step | Target (Object) | - | Close every node. |
| `GetComponent<UITreeView>().SetNodes(nodes)` | `UITreeView.SetNodes/1` | step | nodes (Text), Target (Object) | - | Replace the tree (World|>Level 1|>>Boss ...). |

## UIDataTable

Columns and rows with sorting and a selected row. on_select and on_sort fire on the object's script.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIDataTable>().SortBy(column, ascending)` | `UIDataTable.SortBy/2` | step | column (Number), ascending (Bool), Target (Object) | - | Sort by a column (0 is the first; -1 keeps the written order). |
| `GetComponent<UIDataTable>().SetRows(rows)` | `UIDataTable.SetRows/1` | step | rows (Text), Target (Object) | - | Replace every row (Ava|Mage|42;Bo|Rogue|17). |
| `GetComponent<UIDataTable>().AddRow(cells)` | `UIDataTable.AddRow/1` | step | cells (Text), Target (Object) | - | Add one row at the end (Ava|Mage|42). |
| `GetComponent<UIDataTable>().Select(row)` | `UIDataTable.Select/1` | step | row (Number), Target (Object) | Result (Bool) | Select a row by its place in the written rows. False when there is no such row. |
| `GetComponent<UIDataTable>().Selected()` | `UIDataTable.Selected/0` | value | Target (Object) | Result (Number) | The selected row's place in the written rows (-1 for none). |
| `GetComponent<UIDataTable>().RowCount()` | `UIDataTable.RowCount/0` | value | Target (Object) | Result (Number) | How many rows there are. |
| `GetComponent<UIDataTable>().Cell(row, column)` | `UIDataTable.Cell/2` | value | row (Number), column (Number), Target (Object) | Result (Text) | The text of a cell, counting rows in the order shown (after sorting). |

## UIWizard

A sequence of steps. on_next, on_back, on_invalid and on_finish fire on the object's script.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIWizard>().Next()` | `UIWizard.Next/0` | step | Target (Object) | Result (Bool) | Go to the next step (or finish on the last). False when the step is not valid yet. |
| `GetComponent<UIWizard>().Back()` | `UIWizard.Back/0` | step | Target (Object) | Result (Bool) | Go back one step. |
| `GetComponent<UIWizard>().GoTo(step)` | `UIWizard.GoTo/1` | step | step (Number), Target (Object) | Result (Bool) | Jump to a step (earlier ones always; later ones only with Free Navigation). |
| `GetComponent<UIWizard>().Restart()` | `UIWizard.Restart/0` | step | Target (Object) | - | Go back to the first step. |
| `GetComponent<UIWizard>().Step()` | `UIWizard.Step/0` | value | Target (Object) | Result (Number) | The current step (0 is the first). |
| `GetComponent<UIWizard>().IsFinished()` | `UIWizard.IsFinished/0` | value | Target (Object) | Result (Bool) | True after Next on the last step. |

## UIFormGroup

Labelled input fields that check themselves. on_submit and on_invalid fire on the object's script.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<UIFormGroup>().Submit()` | `UIFormGroup.Submit/0` | step | Target (Object) | Result (Bool) | Check every field. When all are valid, write the answers to the variables and run on_submit; else show the problems. |
| `GetComponent<UIFormGroup>().Reset()` | `UIFormGroup.Reset/0` | step | Target (Object) | - | Empty every field. |
| `GetComponent<UIFormGroup>().IsValid()` | `UIFormGroup.IsValid/0` | value | Target (Object) | Result (Bool) | True when every field is acceptable now. |
| `GetComponent<UIFormGroup>().ErrorCount()` | `UIFormGroup.ErrorCount/0` | value | Target (Object) | Result (Number) | How many fields are not acceptable now. |
| `GetComponent<UIFormGroup>().Value(label)` | `UIFormGroup.Value/1` | value | label (Text), Target (Object) | Result (Text) | What is typed in the field with this label. |
| `GetComponent<UIFormGroup>().SetValue(label, text)` | `UIFormGroup.SetValue/2` | step | label (Text), text (Text), Target (Object) | - | Type text into the field with this label. |

## Input

Keyboard, mouse and gamepad.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Input.mousePosition` | `Input.mousePosition` | value | - | mousePosition (Vector3) | The pointer in window pixels (X right, Y down). |
| `Input.gamepadConnected` | `Input.gamepadConnected` | value | - | gamepadConnected (Bool) | True while a controller is plugged in. |
| `Input.swipeDirection` | `Input.swipeDirection` | value | - | swipeDirection (Text) | "up", "down", "left" or "right" when a swipe happened this frame, otherwise empty. |
| `Input.pinchScale` | `Input.pinchScale` | value | - | pinchScale (Number) | How far apart two fingers are compared with where the pinch began. 1 means unchanged. Greater than 1 means they moved apart. |
| `Input.twistDegrees` | `Input.twistDegrees` | value | - | twistDegrees (Number) | How far two fingers have twisted, in degrees. Positive is counter-clockwise. |
| `Input.touchScreen` | `Input.touchScreen` | value | - | touchScreen (Bool) | True once a touch screen has been used or reported. |
| `Input.acceleration` | `Input.acceleration` | value | - | acceleration (Vector3) | Gravity as the device feels it, in g (upright: 0, -1, 0; flat face up: 0, 0, -1; no sensor: 0, 0, 0). |
| `Input.gyroRate` | `Input.gyroRate` | value | - | gyroRate (Vector3) | How fast the device is turning, radians a second about its x (across the screen), y (up) and z (out of the screen) axes; 0 with no gyroscope. |
| `Input.GetAxis(axis)` | `Input.GetAxis/1` | value | axis (Text) | Result (Number) | "Horizontal" (A/D, left/right, stick) or "Vertical" (W/S, up/down, stick): -1 to 1. |
| `Input.GetMouseButton(button)` | `Input.GetMouseButton/1` | value | button (Number) | Result (Bool) | True while the mouse button is held (0 left, 1 right, 2 middle). |
| `Input.GetMouseButtonDown(button)` | `Input.GetMouseButtonDown/1` | value | button (Number) | Result (Bool) | True on the frame the mouse button is pressed. |
| `Input.GetMouseButtonUp(button)` | `Input.GetMouseButtonUp/1` | value | button (Number) | Result (Bool) | True on the frame the mouse button is released. |
| `Input.GetActionVector(action)` | `Input.GetActionVector/1` | value | action (Text) | Result (Vector3) | A direction action ("Move", "Look") as x, y in -1..1 (y up; z is 0). |
| `Input.Rumble(low, high, seconds)` | `Input.Rumble/3` | step | low (Number), high (Number), seconds (Number) | - | Shake the controller: low (heavy) and high (light) motor strength 0 to 1, for some seconds. |
| `Input.RebindAction(action, binding)` | `Input.RebindAction/2` | step | action (Text), binding (Text) | Result (Bool) | Bind an action to "key:e", "mouse:right", "pad:rt"... for this player (saved). False if the binding isn't understood. |
| `Input.DefineAction(action, binding, binding2)` | `Input.DefineAction/3` | step | action (Text), binding (Text), binding2 (Text) | - | Add a game action (or change its defaults), e.g. ("Dash", "key:q", "pad:rs"). Use "" for an unused binding. |
| `Input.DefineDirection(action, binding, binding2)` | `Input.DefineDirection/3` | step | action (Text), binding (Text), binding2 (Text) | - | Add a direction action, e.g. ("Steer", "keys:i,k,j,l", "stick:right"). |
| `Input.PlayerActionValue(action, player)` | `Input.PlayerActionValue/2` | value | action (Text), player (Number) | Result (Vector3) | A local player's action as x, y, z: a button is x 0 to 1, an axis is x, a 2D vector is x and y (y up), a 3D vector uses z too. |
| `Input.PlayerActionHeld(action, player)` | `Input.PlayerActionHeld/2` | value | action (Text), player (Number) | Result (Bool) | True while a local player's action is held (past its press point). |
| `Input.PlayerActionPressed(action, player)` | `Input.PlayerActionPressed/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame a local player's action is pressed. |
| `Input.PlayerActionReleased(action, player)` | `Input.PlayerActionReleased/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame a local player's action is released. |
| `Input.PlayerActionStarted(action, player)` | `Input.PlayerActionStarted/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame a local player's action starts (the first press of a hold, tap or multi-tap). |
| `Input.PlayerActionPerformed(action, player)` | `Input.PlayerActionPerformed/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame a local player's action is performed (its hold, tap, multi-tap or repeat completes). |
| `Input.PlayerActionCanceled(action, player)` | `Input.PlayerActionCanceled/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame a local player's action is canceled (let go too early, too slow). |
| `Input.PlayerActionProgress(action, player)` | `Input.PlayerActionProgress/2` | value | action (Text), player (Number) | Result (Number) | How far through a hold the action is, 0 to 1 (a hold-to-confirm bar). |
| `Input.PlayerActionPhase(action, player)` | `Input.PlayerActionPhase/2` | value | action (Text), player (Number) | Result (Text) | "started", "performed", "canceled" or "waiting": where a local player's action is. |
| `Input.SetActionMapEnabled(map, enabled, player)` | `Input.SetActionMapEnabled/3` | value | map (Text), enabled (Bool), player (Number) | Result (Bool) | Switch a local player's action map on or off (Gameplay, UI ...). False for an unknown map. |
| `Input.PlayerRebind(action, binding, part, input, player)` | `Input.PlayerRebind/5` | value | action (Text), binding (Number), part (Number), input (Text), player (Number) | Result (Bool) | Change one input of a local player's action (binding and part count from 0), e.g. ("Jump", 0, 0, "key:j", 0). False if it is not understood. |
| `Input.MyPlayer()` | `Input.MyPlayer/0` | value | - | Result (Number) | The local player index of the Player Input component on this object (use it as the player of the Player calls), or -1 when there is none or the game is not playing. |
| `Input.PlayerScheme(player)` | `Input.PlayerScheme/1` | value | player (Number) | Result (Text) | The control scheme a local player is in now (Keyboard+Mouse, Gamepad ...); it follows the device used last when the player uses any device. |
| `Input.Gesture(name)` | `Input.Gesture/1` | value | name (Text) | Result (Bool) | True on the frame a touch gesture happens. name is "tap", "double tap", "long press", "swipe", "swipe up", "swipe down", "swipe left", "swipe right", "pinch" or "rotate". |
| `Input.GetKey(key)` | `Input.GetKey/1` | value | key (Text) | Result (Bool) | True while the key is held. |
| `Input.GetKeyDown(key)` | `Input.GetKeyDown/1` | value | key (Text) | Result (Bool) | True on the frame the key is pressed. |
| `Input.GetKeyUp(key)` | `Input.GetKeyUp/1` | value | key (Text) | Result (Bool) | True on the frame the key is released. |
| `Input.GetButton(action)` | `Input.GetButton/1` | value | action (Text) | Result (Bool) | True while the action is held ("Jump", "Fire"...), on keyboard, mouse or controller. A player number (0-3) reads one controller's action. |
| `Input.GetButton(action, player)` | `Input.GetButton/2` | value | action (Text), player (Number) | Result (Bool) | True while the action is held ("Jump", "Fire"...), on keyboard, mouse or controller. A player number (0-3) reads one controller's action. |
| `Input.GetButtonDown(action)` | `Input.GetButtonDown/1` | value | action (Text) | Result (Bool) | True on the frame the action is pressed. |
| `Input.GetButtonDown(action, player)` | `Input.GetButtonDown/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame the action is pressed. |
| `Input.GetButtonUp(action)` | `Input.GetButtonUp/1` | value | action (Text) | Result (Bool) | True on the frame the action is released. |
| `Input.GetButtonUp(action, player)` | `Input.GetButtonUp/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame the action is released. |
| `Input.GetActionValue(action)` | `Input.GetActionValue/1` | value | action (Text) | Result (Number) | How far the action is pressed, 0 to 1 (a trigger can be part way). |
| `Input.GetActionValue(action, player)` | `Input.GetActionValue/2` | value | action (Text), player (Number) | Result (Number) | How far the action is pressed, 0 to 1 (a trigger can be part way). |

## Time

Frame timing.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Time.deltaTime` | `Time.deltaTime` | value | - | deltaTime (Number) | Seconds since the last frame (inside FixedUpdate: the fixed step). |
| `Time.fixedDeltaTime` | `Time.fixedDeltaTime` | value | - | fixedDeltaTime (Number) | The FixedUpdate step in seconds. |
| `Time.physicsSteps` | `Time.physicsSteps` | value | - | physicsSteps (Number) | How many times a second physics runs. 50 is the usual rate. 0 runs physics once per frame. |
| `Time.physicsSteps = physicsSteps` | `Time.physicsSteps=` | step | physicsSteps (Number) | - | How many times a second physics runs. 50 is the usual rate. 0 runs physics once per frame. |
| `Time.smoothPhysics` | `Time.smoothPhysics` | value | - | smoothPhysics (Bool) | Draw bodies between physics steps so motion stays smooth at any frame rate. |
| `Time.smoothPhysics = smoothPhysics` | `Time.smoothPhysics=` | step | smoothPhysics (Bool) | - | Draw bodies between physics steps so motion stays smooth at any frame rate. |
| `Time.timeScale` | `Time.timeScale` | value | - | timeScale (Number) | How fast game time runs (1 = normal, 0.5 = half speed). |
| `Time.timeScale = timeScale` | `Time.timeScale=` | step | timeScale (Number) | - | How fast game time runs (1 = normal, 0.5 = half speed). |
| `Time.sessionTime` | `Time.sessionTime` | value | - | sessionTime (Number) | Seconds of game time since this Play began (Time.time keeps counting across Plays; this starts from 0 each time). |
| `Time.sessionUnscaledTime` | `Time.sessionUnscaledTime` | value | - | sessionUnscaledTime (Number) | Real seconds since this Play began: a pause, slow motion and hit stops do not change it. |
| `Time.sessionFrameCount` | `Time.sessionFrameCount` | value | - | sessionFrameCount (Number) | Frames since this Play began. |
| `Time.unscaledDeltaTime` | `Time.unscaledDeltaTime` | value | - | unscaledDeltaTime (Number) | Seconds since the last frame, ignoring the time scale and pauses. |
| `Time.unscaledTime` | `Time.unscaledTime` | value | - | unscaledTime (Number) | Real seconds since the game started: a pause, slow motion and hit stops do not change it. |
| `Time.fps` | `Time.fps` | value | - | fps (Number) | Frames per second over the last half second of real frame times (0 before the first frame). |
| `Time.hitchCount` | `Time.hitchCount` | value | - | hitchCount (Number) | How many frames took over a tenth of a second since this Play began. |
| `Time.paused` | `Time.paused` | value | - | paused (Bool) | True while the game is paused (a menu, a cutscene or the pause button holds it). |
| `Time.time` | `Time.time` | value | - | time (Number) | Seconds since the game started. |
| `Time.frameCount` | `Time.frameCount` | value | - | frameCount (Number) | Frames since the game started. |
| `Time.PushPause(reason)` | `Time.PushPause/1` | step | reason (Text) | - | Hold the game paused for a reason of your own ("dialogue", "shop"). The game stays paused until every reason is let go, so two scripts that pause never resume each other. |
| `Time.PopPause(reason)` | `Time.PopPause/1` | step | reason (Text) | Result (Bool) | Let go of one hold of that reason. False when nothing held it. |
| `Time.IsPausedBy(reason)` | `Time.IsPausedBy/1` | value | reason (Text) | Result (Bool) | True while that reason is holding the pause. |
| `Time.HitStop(seconds)` | `Time.HitStop/1` | step | seconds (Number) | - | Freeze game time for a moment (a heavy hit); scale above 0 slows it instead (0.1 = a tenth of the speed). |
| `Time.HitStop(seconds, scale)` | `Time.HitStop/2` | step | seconds (Number), scale (Number) | - | Freeze game time for a moment (a heavy hit); scale above 0 slows it instead (0.1 = a tenth of the speed). |
| `Time.SlowMotion(scale, seconds)` | `Time.SlowMotion/2` | step | scale (Number), seconds (Number) | - | Bullet time: run at this speed (0.2 = a fifth) for some real seconds, then back to normal by itself. Composes with Time.timeScale. |
| `Time.RampTimeScale(target, seconds)` | `Time.RampTimeScale/2` | step | target (Number), seconds (Number) | - | Ease Time.timeScale to a new value over some real seconds, in a straight line. |

## Debug

Messages to the Console.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Debug.Log(message)` | `Debug.Log/1` | step | message (Any) | - | Print a message to the Console. |
| `Debug.LogWarning(message)` | `Debug.LogWarning/1` | step | message (Any) | - | Print a warning to the Console. |
| `Debug.LogError(message)` | `Debug.LogError/1` | step | message (Any) | - | Print an error to the Console. |

## Audio

The mixer: overall volume and each group's (Music, SFX, UI, Voice), as a settings menu sets them.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Audio.masterVolume` | `Audio.masterVolume` | value | - | masterVolume (Number) | Overall volume, 0 to 1. |
| `Audio.masterVolume = masterVolume` | `Audio.masterVolume=` | step | masterVolume (Number) | - | Overall volume, 0 to 1. |
| `Audio.muted` | `Audio.muted` | value | - | muted (Bool) | Silence everything. |
| `Audio.muted = muted` | `Audio.muted=` | step | muted (Bool) | - | Silence everything. |
| `Audio.MuteGroup(group, mute)` | `Audio.MuteGroup/2` | step | group (Text), mute (Bool) | - | Mute or unmute one group. |
| `Audio.SaveSettings()` | `Audio.SaveSettings/0` | step | - | - | Store the volumes in the player's prefs now (they are also saved when the game closes). |
| `Audio.SetGroupVolume(group, volume)` | `Audio.SetGroupVolume/2` | step | group (Text), volume (Number) | - | Set one group's volume, 0 to 1 ("Music", "SFX", "UI" or "Voice"). |
| `Audio.GetGroupVolume(group)` | `Audio.GetGroupVolume/1` | value | group (Text) | Result (Number) | One group's volume. |

## SaveGame

Whole-game saves in named slots: every object, the player, inventories, script variables.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `SaveGame.playTime` | `SaveGame.playTime` | value | - | playTime (Number) | Seconds played, counting the time in the save that was loaded. |
| `SaveGame.Save(slot, label)` | `SaveGame.Save/2` | step | slot (Text), label (Text) | Result (Bool) | Save the game to a slot ("1", "quick"...) with a label for the load menu. False if it couldn't. |
| `SaveGame.Load(slot)` | `SaveGame.Load/1` | step | slot (Text) | Result (Bool) | Load a slot at the end of this frame. False if there's no save there. |
| `SaveGame.Exists(slot)` | `SaveGame.Exists/1` | value | slot (Text) | Result (Bool) | True if the slot has a save. |
| `SaveGame.Delete(slot)` | `SaveGame.Delete/1` | step | slot (Text) | Result (Bool) | Delete the save in a slot. |
| `SaveGame.Label(slot)` | `SaveGame.Label/1` | value | slot (Text) | Result (Text) | The label a slot was saved with ("" if empty). |

## Localization

Text in the player's language from the project's string table (docs/engine/localization.md). A script hears a change of language in OnLanguageChanged().

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Localization.Language` | `Localization.Language` | value | - | Language (Text) | The current language's code ("en", "fr"...). |
| `Localization.Languages` | `Localization.Languages` | value | - | Languages (List) | The codes of the string table's languages, in the table's order. |
| `Localization.Get(key)` | `Localization.Get/1` | value | key (Text) | Result (Text) | The key's text in the player's language (the default language's when it has none, else the key). |
| `Localization.Get(key, arg0)` | `Localization.Get/2` | value | key (Text), arg0 (Any) | Result (Text) | The key's text with {0} filled in; a number also picks the plural form. |
| `Localization.Get(key, arg0, arg1)` | `Localization.Get/3` | value | key (Text), arg0 (Any), arg1 (Any) | Result (Text) | The key's text with {0} and {1} filled in. |
| `Localization.Get(key, arg0, arg1, arg2)` | `Localization.Get/4` | value | key (Text), arg0 (Any), arg1 (Any), arg2 (Any) | Result (Text) | The key's text with {0}, {1} and {2} filled in. |
| `Localization.SetLanguage(code)` | `Localization.SetLanguage/1` | step | code (Text) | Result (Bool) | Show every localized text in a language of the string table ("fr") and remember it for the next run. False when the table doesn't have it. |
| `Localization.LanguageName(code)` | `Localization.LanguageName/1` | value | code (Text) | Result (Text) | A language's name for a menu ("Français" for "fr"). |

## Sequence

Cutscenes: play a .okayseq timeline through a Sequence Player in the scene.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Sequence.isPlaying` | `Sequence.isPlaying` | value | - | isPlaying (Bool) | True while a sequence plays. |
| `Sequence.time` | `Sequence.time` | value | - | time (Number) | Seconds into the playing sequence (0 when none plays). |
| `Sequence.lastEvent` | `Sequence.lastEvent` | value | - | lastEvent (Text) | The event being delivered: read it in OnSequenceEvent(). |
| `Sequence.Play(name)` | `Sequence.Play/1` | step | name (Text) | Result (Bool) | Play the sequence named like this (a Sequence Player's file, or Assets/<name>.okayseq). False if there is none. |
| `Sequence.Stop()` | `Sequence.Stop/0` | step | - | - | Stop every playing sequence; the camera goes back to the game. |

## PostProcess

The scene's post-processing: exposure, tonemap, bloom, colour grading, vignette, FXAA, SSAO and depth of field (saved with the scene; the Lighting panel edits the same values).

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `PostProcess.exposure` | `PostProcess.exposure` | value | - | exposure (Number) | Scene brightness multiplier (1 = as lit). |
| `PostProcess.exposure = exposure` | `PostProcess.exposure=` | step | exposure (Number) | - | Scene brightness multiplier (1 = as lit). |
| `PostProcess.Set(name, value)` | `PostProcess.Set/2` | step | name (Text), value (Number) | Result (Bool) | Set one value by name: "exposure", "tonemap" (0 none, 1 ACES, 2 filmic), "bloom" (0/1), "bloom_threshold", "bloom_intensity", "bloom_radius", "bloom_softness", "grading", "temperature", "tint", "saturation", "contrast", "vignette", "vignette_smoothness", "fxaa", "ssao", "ssao_radius", "ssao_intensity", "ssao_power", "dof", "dof_focus", "dof_range". False for a name it doesn't know. |

## Fog

The scene's fog: linear (start / end), exponential or height fog, in the colour you set or the sky's.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Fog.enabled` | `Fog.enabled` | value | - | enabled (Bool) | Whether the fog is on. |
| `Fog.enabled = enabled` | `Fog.enabled=` | step | enabled (Bool) | - | Whether the fog is on. |
| `Fog.Set(enabled, start, end)` | `Fog.Set/3` | step | enabled (Bool), start (Number), end (Number) | - | Turn the fog on or off, fading from start to end (world units from the camera) in Linear mode. |
| `Fog.SetColor(r, g, b)` | `Fog.SetColor/3` | step | r (Number), g (Number), b (Number) | - | The fog colour (0 to 1 each). Stops matching the sky's horizon. |
| `Fog.SetMode(mode, density)` | `Fog.SetMode/2` | step | mode (Text), density (Number) | - | "linear", "exponential" or "height", with the density the last two thicken by per unit of distance. |

## Weather

Rain, snow and storms falling around the camera, and the wind particles and water follow.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Weather.preset` | `Weather.preset` | value | - | preset (Text) | The current preset's name. |
| `Weather.Set(preset, intensity)` | `Weather.Set/2` | step | preset (Text), intensity (Number) | - | "none", "rain", "snow" or "storm" at an intensity from 0 to 1; it cross-fades over the scene's weather fade time. |
| `Weather.SetWind(x, y, z)` | `Weather.SetWind/3` | step | x (Number), y (Number), z (Number) | - | The wind (world units per second) that particles drift with and water waves follow. |

## Wind

The wind field: how hard and which way the air moves at a point (weather, wind zones and the scene's own wind together).

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Wind.Strength` | `Wind.Strength` | value | - | Strength (Number) | The wind speed (metres per second) where this object is. |
| `Wind.Direction` | `Wind.Direction` | value | - | Direction (Vector3) | The way the wind blows where this object is, as a unit vector (0, 0, 0 when it is calm). |
| `Wind.At(position)` | `Wind.At/1` | value | position (Vector3) | Result (Vector3) | The wind (speed and direction, metres per second) at a world position, right now. |
| `Wind.SetStrength(metresPerSecond)` | `Wind.SetStrength/1` | step | metresPerSecond (Number) | - | Set the scene's own wind speed (about 3 is a breeze, 10 a strong wind). Makes the wind object if the scene has none. |
| `Wind.SetDirection(direction)` | `Wind.SetDirection/1` | step | direction (Vector3) | - | Aim the scene's own wind along a direction, for example Wind.SetDirection(Vec3(1, 0, 0)) blows toward +X. |
| `Wind.SetGust(amount, perSecond)` | `Wind.SetGust/2` | step | amount (Number), perSecond (Number) | - | How much the scene's wind swells and drops (0 steady, 1 calm to double) and how many gusts come each second (0.2 = one every 5 seconds). |

## NavMeshAgent

Walks the object along the scene's navigation mesh (the grid when none is baked). The object needs a Nav Mesh Agent.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<NavMeshAgent>().speed` | `NavMeshAgent.speed` | value | Target (Object) | speed (Number) | Top speed in units per second. |
| `GetComponent<NavMeshAgent>().speed = speed` | `NavMeshAgent.speed=` | step | speed (Number), Target (Object) | - | Top speed in units per second. |
| `GetComponent<NavMeshAgent>().stoppingDistance` | `NavMeshAgent.stoppingDistance` | value | Target (Object) | stoppingDistance (Number) | How close to the destination counts as there. |
| `GetComponent<NavMeshAgent>().stoppingDistance = stoppingDistance` | `NavMeshAgent.stoppingDistance=` | step | stoppingDistance (Number), Target (Object) | - | How close to the destination counts as there. |
| `GetComponent<NavMeshAgent>().isStopped` | `NavMeshAgent.isStopped` | value | Target (Object) | isStopped (Bool) | True after Stop, until Resume or a new destination. |
| `GetComponent<NavMeshAgent>().velocity` | `NavMeshAgent.velocity` | value | Target (Object) | velocity (Vector3) | How it is moving right now, in units per second. |
| `GetComponent<NavMeshAgent>().destination` | `NavMeshAgent.destination` | value | Target (Object) | destination (Vector3) | The point it was last sent to. |
| `GetComponent<NavMeshAgent>().SetDestination(point)` | `NavMeshAgent.SetDestination/1` | step | point (Vector3), Target (Object) | - | Plan a path to a world point and start walking there. |
| `GetComponent<NavMeshAgent>().Stop()` | `NavMeshAgent.Stop/0` | step | Target (Object) | - | Stop where it is (Resume continues to the same point). |
| `GetComponent<NavMeshAgent>().Resume()` | `NavMeshAgent.Resume/0` | step | Target (Object) | - | Carry on to the destination after Stop. |
| `GetComponent<NavMeshAgent>().HasPath()` | `NavMeshAgent.HasPath/0` | value | Target (Object) | Result (Bool) | True while it is walking to a destination. |
| `GetComponent<NavMeshAgent>().RemainingDistance()` | `NavMeshAgent.RemainingDistance/0` | value | Target (Object) | Result (Number) | Path length left to the destination (0 when there is none). |
| `GetComponent<NavMeshAgent>().Arrived()` | `NavMeshAgent.Arrived/0` | value | Target (Object) | Result (Bool) | True once the last destination was reached (until the next SetDestination). |

## GridPathAgent2D

Walks the object over a 2D tilemap. Empty tiles are open until Pay for mud and roads is on. The object needs a Grid Path Agent.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<GridPathAgent2D>().speed` | `GridPathAgent2D.speed` | value | Target (Object) | speed (Number) | How fast it walks, in world units per second. |
| `GetComponent<GridPathAgent2D>().speed = speed` | `GridPathAgent2D.speed=` | step | speed (Number), Target (Object) | - | How fast it walks, in world units per second. |
| `GetComponent<GridPathAgent2D>().allowDiagonal` | `GridPathAgent2D.allowDiagonal` | value | Target (Object) | allowDiagonal (Bool) | Also step diagonally. A diagonal step never squeezes between two walls. |
| `GetComponent<GridPathAgent2D>().allowDiagonal = allowDiagonal` | `GridPathAgent2D.allowDiagonal=` | step | allowDiagonal (Bool), Target (Object) | - | Also step diagonally. A diagonal step never squeezes between two walls. |
| `GetComponent<GridPathAgent2D>().smoothPath` | `GridPathAgent2D.smoothPath` | value | Target (Object) | smoothPath (Bool) | Straighten the route wherever the line of sight is clear. |
| `GetComponent<GridPathAgent2D>().smoothPath = smoothPath` | `GridPathAgent2D.smoothPath=` | step | smoothPath (Bool), Target (Object) | - | Straighten the route wherever the line of sight is clear. |
| `GetComponent<GridPathAgent2D>().useCosts` | `GridPathAgent2D.useCosts` | value | Target (Object) | useCosts (Bool) | Pay the tilemap's movement costs. Off keeps every open cell the same price. |
| `GetComponent<GridPathAgent2D>().useCosts = useCosts` | `GridPathAgent2D.useCosts=` | step | useCosts (Bool), Target (Object) | - | Pay the tilemap's movement costs. Off keeps every open cell the same price. |
| `GetComponent<GridPathAgent2D>().SetDestination(x, y)` | `GridPathAgent2D.SetDestination/2` | step | x (Number), y (Number), Target (Object) | - | Plan a path to the cell that contains this world point, and start walking. |
| `GetComponent<GridPathAgent2D>().SetCell(x, y)` | `GridPathAgent2D.SetCell/2` | step | x (Number), y (Number), Target (Object) | - | Plan a path to this cell, and start walking. |
| `GetComponent<GridPathAgent2D>().Stop()` | `GridPathAgent2D.Stop/0` | step | Target (Object) | - | Stop where it is and drop the path. |
| `GetComponent<GridPathAgent2D>().Arrived()` | `GridPathAgent2D.Arrived/0` | value | Target (Object) | Result (Bool) | True once the last cell was reached. |
| `GetComponent<GridPathAgent2D>().HasPath()` | `GridPathAgent2D.HasPath/0` | value | Target (Object) | Result (Bool) | True while it is walking a path. |

## GridCostLayer

Prices for a 2D tilemap: a road is cheap, mud is slow, and 0 blocks the tile. A Grid Path Agent pays them when Pay for mud and roads is on.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<GridCostLayer>().SetTileCost(tile, cost)` | `GridCostLayer.SetTileCost/2` | step | tile (Number), cost (Number), Target (Object) | - | Set the price of one tile number. 0 or less makes that tile a wall. Agents on that tile plan again. |
| `GetComponent<GridCostLayer>().SetCellCost(x, y, cost)` | `GridCostLayer.SetCellCost/3` | step | x (Number), y (Number), cost (Number), Target (Object) | - | Set the price of one cell, on top of its tile. 0 or less blocks it. |

## GridObstacle2D

Blocks cells on a 2D tilemap. An agent whose path runs through them plans a new route at once.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<GridObstacle2D>().Place(x, y)` | `GridObstacle2D.Place/2` | step | x (Number), y (Number), Target (Object) | - | Block cells starting at this cell. Agents whose path used one of them plan again. |
| `GetComponent<GridObstacle2D>().Clear()` | `GridObstacle2D.Clear/0` | step | Target (Object) | - | Stop blocking cells. |

## Dialogue

Conversations: start an object's Dialogue Runner (by the object's or the graph's name) and ask whether one runs.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Dialogue.Start(name)` | `Dialogue.Start/1` | step | name (Text) | Result (Bool) | Start the conversation on the object (or graph) with this name; "" means this object's runner. False when there is none. |
| `Dialogue.Stop()` | `Dialogue.Stop/0` | step | - | - | End the running conversation. |
| `Dialogue.IsActive()` | `Dialogue.IsActive/0` | value | - | Result (Bool) | True while a conversation runs. |

## Story

The story's global variables and flags (the scene's Story State; saved with the game).

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Story.Set(name, value)` | `Story.Set/2` | step | name (Text), value (Number) | - | Set a number variable. |
| `Story.SetText(name, value)` | `Story.SetText/2` | step | name (Text), value (Text) | - | Set a text variable. |
| `Story.Get(name)` | `Story.Get/1` | value | name (Text) | Result (Number) | A variable as a number (0 when unset). |
| `Story.GetText(name)` | `Story.GetText/1` | value | name (Text) | Result (Text) | A variable as text ("" when unset). |
| `Story.Has(name)` | `Story.Has/1` | value | name (Text) | Result (Bool) | True once the variable was set. |
| `Story.SetFlag(name, on)` | `Story.SetFlag/2` | step | name (Text), on (Bool) | - | Set or clear a flag. |
| `Story.HasFlag(name)` | `Story.HasFlag/1` | value | name (Text) | Result (Bool) | True while the flag is set. |

## Quest

Quests in the scene's Quest Log: start, complete objectives, read states.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Quest.Start(id)` | `Quest.Start/1` | step | id (Text) | Result (Bool) | Start a quest. False when it is unknown, already active or its prerequisites aren't done. |
| `Quest.Complete(id)` | `Quest.Complete/1` | step | id (Text) | Result (Bool) | Complete an active quest outright (its rewards are granted). |
| `Quest.CompleteObjective(id, index)` | `Quest.CompleteObjective/2` | step | id (Text), index (Number) | Result (Bool) | Mark one objective (0-based) of an active quest done. |
| `Quest.AddProgress(id, index, amount)` | `Quest.AddProgress/3` | step | id (Text), index (Number), amount (Number) | Result (Bool) | Count toward a collect / kill style objective. |
| `Quest.Fail(id)` | `Quest.Fail/1` | step | id (Text) | Result (Bool) | Fail an active quest. |
| `Quest.State(id)` | `Quest.State/1` | value | id (Text) | Result (Text) | "inactive", "active", "completed" or "failed". |
| `Quest.IsActive(id)` | `Quest.IsActive/1` | value | id (Text) | Result (Bool) | True while the quest is active. |

## BehaviorTree

This object's Behavior Tree Runner: its blackboard, and starting or stopping its tree.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `BehaviorTree.isRunning` | `BehaviorTree.isRunning` | value | - | isRunning (Bool) | True while the tree is being ticked. |
| `BehaviorTree.Set(key, value)` | `BehaviorTree.Set/2` | step | key (Text), value (Any) | - | Write a blackboard value: a number, bool, string, Vector3 or GameObject. |
| `BehaviorTree.Get(key)` | `BehaviorTree.Get/1` | value | key (Text) | Result (Any) | Read a blackboard value as whatever it is (use GetFloat / GetBool / GetString / GetVector / GetObject for a typed one). |
| `BehaviorTree.GetFloat(key)` | `BehaviorTree.GetFloat/1` | value | key (Text) | Result (Number) | A blackboard number (0 when the key is missing). |
| `BehaviorTree.GetBool(key)` | `BehaviorTree.GetBool/1` | value | key (Text) | Result (Bool) | A blackboard bool (false when the key is missing). |
| `BehaviorTree.GetString(key)` | `BehaviorTree.GetString/1` | value | key (Text) | Result (Text) | A blackboard string ("" when the key is missing). |
| `BehaviorTree.GetVector(key)` | `BehaviorTree.GetVector/1` | value | key (Text) | Result (Vector3) | A blackboard vector, or an object key's position. |
| `BehaviorTree.GetObject(key)` | `BehaviorTree.GetObject/1` | value | key (Text) | Result (Object) | The object a blackboard key refers to, or null. |
| `BehaviorTree.Run(tree)` | `BehaviorTree.Run/1` | step | tree (Text) | Result (Bool) | Load a .okaybt file and start it ("" starts the current tree over). False when the file can't be read. |
| `BehaviorTree.Stop()` | `BehaviorTree.Stop/0` | step | - | - | Stop the tree; running tasks are aborted and the NPC stops. |

## Spline

A curve through control points (the object's Spline). t is a fraction of the length, 0 to 1.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<Spline>().pointCount` | `Spline.pointCount` | value | Target (Object) | pointCount (Number) | How many control points it has. |
| `GetComponent<Spline>().closed` | `Spline.closed` | value | Target (Object) | closed (Bool) | Whether the last point joins back to the first. |
| `GetComponent<Spline>().closed = closed` | `Spline.closed=` | step | closed (Bool), Target (Object) | - | Whether the last point joins back to the first. |
| `GetComponent<Spline>().EvaluatePosition(t)` | `Spline.EvaluatePosition/1` | value | t (Number), Target (Object) | Result (Vector3) | The world point a fraction t (0 to 1) of the way along. Even steps of t are even steps on the curve. |
| `GetComponent<Spline>().EvaluateTangent(t)` | `Spline.EvaluateTangent/1` | value | t (Number), Target (Object) | Result (Vector3) | The direction of travel a fraction t of the way along (a unit vector). |
| `GetComponent<Spline>().Length()` | `Spline.Length/0` | value | Target (Object) | Result (Number) | The length of the curve in world units. |
| `GetComponent<Spline>().NearestPoint(position)` | `Spline.NearestPoint/1` | value | position (Vector3), Target (Object) | Result (Vector3) | The point on the curve closest to a world position. |

## SplineFollower

Moves the object along a Spline (platforms, rails, carts, patrols). The object needs a Spline Follower.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<SplineFollower>().speed` | `SplineFollower.speed` | value | Target (Object) | speed (Number) | Units per second along the curve (negative runs backwards). |
| `GetComponent<SplineFollower>().speed = speed` | `SplineFollower.speed=` | step | speed (Number), Target (Object) | - | Units per second along the curve (negative runs backwards). |
| `GetComponent<SplineFollower>().distance` | `SplineFollower.distance` | value | Target (Object) | distance (Number) | How far along the curve it is (setting it jumps there). |
| `GetComponent<SplineFollower>().distance = distance` | `SplineFollower.distance=` | step | distance (Number), Target (Object) | - | How far along the curve it is (setting it jumps there). |
| `GetComponent<SplineFollower>().isPlaying` | `SplineFollower.isPlaying` | value | Target (Object) | isPlaying (Bool) | True while it moves. |
| `GetComponent<SplineFollower>().Play()` | `SplineFollower.Play/0` | step | Target (Object) | - | Start (or carry on) moving. |
| `GetComponent<SplineFollower>().Stop()` | `SplineFollower.Stop/0` | step | Target (Object) | - | Stop where it is. |

## LineRenderer

Draws a line through points (lasers, ropes, aiming arcs). The object needs a Line Renderer.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<LineRenderer>().positionCount` | `LineRenderer.positionCount` | value | Target (Object) | positionCount (Number) | How many points the line has (setting it adds or drops points at the end). |
| `GetComponent<LineRenderer>().positionCount = positionCount` | `LineRenderer.positionCount=` | step | positionCount (Number), Target (Object) | - | How many points the line has (setting it adds or drops points at the end). |
| `GetComponent<LineRenderer>().width` | `LineRenderer.width` | value | Target (Object) | width (Number) | Width in world units (times the width curve). |
| `GetComponent<LineRenderer>().width = width` | `LineRenderer.width=` | step | width (Number), Target (Object) | - | Width in world units (times the width curve). |
| `GetComponent<LineRenderer>().SetPosition(index, position)` | `LineRenderer.SetPosition/2` | step | index (Number), position (Vector3), Target (Object) | - | Move one point (the line grows to reach a new index). |
| `GetComponent<LineRenderer>().SetPositions(positions)` | `LineRenderer.SetPositions/1` | step | positions (Any), Target (Object) | - | Replace every point with an array or List of Vector3. |
| `GetComponent<LineRenderer>().GetPosition(index)` | `LineRenderer.GetPosition/1` | value | index (Number), Target (Object) | Result (Vector3) | One point of the line. |

## Animator

The animation graph. On a player it is often on the imported model, and these calls find it.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<Animator>().state` | `Animator.state` | value | Target (Object) | state (Text) | Name of the state the graph is in. |
| `GetComponent<Animator>().SetTrigger(name)` | `Animator.SetTrigger/1` | step | name (Text), Target (Object) | - | Fire a trigger parameter (jump, for example). |
| `GetComponent<Animator>().SetBool(name, on)` | `Animator.SetBool/2` | step | name (Text), on (Bool), Target (Object) | - | Set a bool parameter (crouch, prone, grounded). |
| `GetComponent<Animator>().SetFloat(name, value)` | `Animator.SetFloat/2` | step | name (Text), value (Number), Target (Object) | - | Set a float parameter (speed). |
| `GetComponent<Animator>().Play(clip)` | `Animator.Play/1` | step | clip (Text), Target (Object) | - | Play one of the model's clips by name. |
| `GetComponent<Animator>().GetFloat(name)` | `Animator.GetFloat/1` | value | name (Text), Target (Object) | Result (Number) | Read a float parameter (speed). 0 if the graph has no such name. |
| `GetComponent<Animator>().GetBool(name)` | `Animator.GetBool/1` | value | name (Text), Target (Object) | Result (Bool) | Read a bool parameter (crouch, grounded). |
| `GetComponent<Animator>().GetInt(name)` | `Animator.GetInt/1` | value | name (Text), Target (Object) | Result (Number) | Read an int parameter. |
| `GetComponent<Animator>().SetLayerWeight(layer, weight)` | `Animator.SetLayerWeight/2` | step | layer (Text), weight (Number), Target (Object) | Result (Bool) | Set the mix weight of the Animator layer with this name (on this object or its model). |
| `GetComponent<Animator>().SetLayerWeight(layer, weight)` | `Animator.SetLayerWeight/2:if` | step | layer (Number), weight (Number), Target (Object) | Result (Bool) | Set the mix weight of the Animator layer with this index (0 is the base). |
| `GetComponent<Animator>().GetLayerWeight(layer)` | `Animator.GetLayerWeight/1` | value | layer (Text), Target (Object) | Result (Number) | Mix weight of the Animator layer with this name. 0 if there is no such layer. |
| `GetComponent<Animator>().GetLayerWeight(layer)` | `Animator.GetLayerWeight/1:i` | value | layer (Number), Target (Object) | Result (Number) | Mix weight of the Animator layer with this index. 0 if there is no such layer. |
| `GetComponent<Animator>().SetRootMotion(on)` | `Animator.SetRootMotion/1` | step | on (Bool), Target (Object) | Result (Bool) | Turn root motion on or off for the model on this object (or its child). |
| `GetComponent<Animator>().SetCharacterModel(path)` | `Animator.SetCharacterModel/1` | step | path (Text), Target (Object) | Result (Bool) | Swap the character model for the file at this path. False if the file does not import. |

## IK

Look-At, feet and full-body IK on this object.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<IK>().LookAt(objectName)` | `IK.LookAt/1` | step | objectName (Text), Target (Object) | - | Aim Look-At IK at the object with this name. |
| `GetComponent<IK>().SetWeight(weight)` | `IK.SetWeight/1` | step | weight (Number), Target (Object) | - | Set the weight (0..1) of Look-At, Foot and Full Body IK on this object. |
| `GetComponent<IK>().SetKindWeight(kind, weight)` | `IK.SetKindWeight/2` | step | kind (Text), weight (Number), Target (Object) | Result (Bool) | Set one IK weight: foot, look, aim, hand_l, hand_r or full. Also looks on children. |
| `GetComponent<IK>().SetLimbTarget(limb, objectName)` | `IK.SetLimbTarget/2` | step | limb (Text), objectName (Text), Target (Object) | Result (Bool) | Reach or look at the object with this name. Limb is hand_l, hand_r, foot_l, foot_r, look, aim or head. |
| `GetComponent<IK>().SetLimbTarget(limb, x, y, z)` | `IK.SetLimbTarget/4` | step | limb (Text), x (Number), y (Number), z (Number), Target (Object) | Result (Bool) | Reach or look at a world point. Limb is hand_l, hand_r, foot_l, foot_r, look, aim or head. |
| `GetComponent<IK>().ClearLimbTarget(limb)` | `IK.ClearLimbTarget/1` | step | limb (Text), Target (Object) | Result (Bool) | Drop the goal for that limb so the animation owns it again. |

## TrailRenderer

Leaves a fading ribbon behind the moving object. The object needs a Trail Renderer.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `GetComponent<TrailRenderer>().emitting` | `TrailRenderer.emitting` | value | Target (Object) | emitting (Bool) | Whether new points are added as it moves (off: the trail fades away). |
| `GetComponent<TrailRenderer>().emitting = emitting` | `TrailRenderer.emitting=` | step | emitting (Bool), Target (Object) | - | Whether new points are added as it moves (off: the trail fades away). |
| `GetComponent<TrailRenderer>().Clear()` | `TrailRenderer.Clear/0` | step | Target (Object) | - | Remove the trail at once (it starts again from where the object is). |

## Mathf

Maths helpers.

| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Mathf.PI` | `Mathf.PI` | value | - | PI (Number) | The number pi (3.14159...), half a turn in radians. |
| `Mathf.Abs(value)` | `Mathf.Abs/1` | value | value (Number) | Result (Number) | The value without its sign. |
| `Mathf.Sqrt(value)` | `Mathf.Sqrt/1` | value | value (Number) | Result (Number) | Square root. |
| `Mathf.Sin(value)` | `Mathf.Sin/1` | value | value (Number) | Result (Number) | Sine (radians). |
| `Mathf.Cos(value)` | `Mathf.Cos/1` | value | value (Number) | Result (Number) | Cosine (radians). |
| `Mathf.Tan(value)` | `Mathf.Tan/1` | value | value (Number) | Result (Number) | Tangent (radians). |
| `Mathf.Floor(value)` | `Mathf.Floor/1` | value | value (Number) | Result (Number) | Round down. |
| `Mathf.Ceil(value)` | `Mathf.Ceil/1` | value | value (Number) | Result (Number) | Round up. |
| `Mathf.Round(value)` | `Mathf.Round/1` | value | value (Number) | Result (Number) | Round to the nearest whole number. |
| `Mathf.Sign(value)` | `Mathf.Sign/1` | value | value (Number) | Result (Number) | -1 for negative values, else 1. |
| `Mathf.Clamp01(value)` | `Mathf.Clamp01/1` | value | value (Number) | Result (Number) | Keep between 0 and 1. |
| `Mathf.Min(a, b)` | `Mathf.Min/2` | value | a (Number), b (Number) | Result (Number) | The smaller value. |
| `Mathf.Max(a, b)` | `Mathf.Max/2` | value | a (Number), b (Number) | Result (Number) | The larger value. |
| `Mathf.Pow(value, power)` | `Mathf.Pow/2` | value | value (Number), power (Number) | Result (Number) | value to the power. |
| `Mathf.Atan2(y, x)` | `Mathf.Atan2/2` | value | y (Number), x (Number) | Result (Number) | Angle of (x, y) in radians. |
| `Mathf.Clamp(value, low, high)` | `Mathf.Clamp/3` | value | value (Number), low (Number), high (Number) | Result (Number) | The value kept between low and high. |
| `Mathf.Lerp(a, b, t)` | `Mathf.Lerp/3` | value | a (Number), b (Number), t (Number) | Result (Number) | The number t of the way from a to b (t 0 to 1). |
| `Mathf.MoveTowards(current, target, maxDelta)` | `Mathf.MoveTowards/3` | value | current (Number), target (Number), maxDelta (Number) | Result (Number) | Step from current toward target by at most maxDelta. |

## Automation



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Automation.Call(command, params)` | `Automation.Call/2` | step | command (Text), params (Text) | Result (Text) | Run an automation command (its name and its parameters as JSON text) and give its answer as JSON text {ok, data | error}. Only inside a script that the automation command script.run runs; scripts use automation_call(name, params). |

## Okay.Automation



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Automation.Call(command, params)` | `Okay.Automation.Call/2` | step | command (Text), params (Text) | Result (Text) | Run an automation command (its name and its parameters as JSON text) and give its answer as JSON text {ok, data | error}. Only inside a script that the automation command script.run runs; scripts use automation_call(name, params). |

## Screen



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Screen.width` | `Screen.width` | value | - | width (Number) | The screen's width in pixels. |
| `Screen.height` | `Screen.height` | value | - | height (Number) | The screen's height in pixels. |
| `Screen.dpi` | `Screen.dpi` | value | - | dpi (Number) | Screen pixels per inch (96 on a desktop): a button of dpi / 2.54 pixels is one centimetre wide. |
| `Screen.orientation` | `Screen.orientation` | value | - | orientation (Text) | "portrait", "landscape_left", "portrait_upside_down" or "landscape_right". |
| `Screen.safeAreaX` | `Screen.safeAreaX` | value | - | safeAreaX (Number) | Left edge of the safe area (the part no notch, rounded corner or home bar covers), in pixels. |
| `Screen.safeAreaY` | `Screen.safeAreaY` | value | - | safeAreaY (Number) | Top edge of the safe area, in pixels from the top. |
| `Screen.safeAreaWidth` | `Screen.safeAreaWidth` | value | - | safeAreaWidth (Number) | Width of the safe area in pixels. |
| `Screen.safeAreaHeight` | `Screen.safeAreaHeight` | value | - | safeAreaHeight (Number) | Height of the safe area in pixels (the on-screen keyboard, when shown, is outside it). |
| `Screen.darkMode` | `Screen.darkMode` | value | - | darkMode (Bool) | True when the device is set to its dark appearance. |
| `Screen.keyboardHeight` | `Screen.keyboardHeight` | value | - | keyboardHeight (Number) | Height in pixels of the on-screen keyboard covering the bottom of the screen (0 when hidden). |

## Device



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Device.batteryLevel` | `Device.batteryLevel` | value | - | batteryLevel (Number) | Battery charge 0..1, or -1 when unknown (a desktop). |
| `Device.batteryCharging` | `Device.batteryCharging` | value | - | batteryCharging (Bool) | True while the device is plugged in and charging. |
| `Device.networkReachability` | `Device.networkReachability` | value | - | networkReachability (Text) | The connection: "none", "cellular", "wifi" or "unknown". |
| `Device.systemLanguage` | `Device.systemLanguage` | value | - | systemLanguage (Text) | The device's language code ("en", "fr", "pt-BR"), or "" when unknown. |
| `Device.volume` | `Device.volume` | value | - | volume (Number) | The device's volume 0..1, or -1 when unknown. The volume buttons also call on_device_button("volume_up" / "volume_down"). |
| `Device.appPaused` | `Device.appPaused` | value | - | appPaused (Bool) | True while the app is in the background, the screen is locked or a call is on (on_application_pause(true) ran). |
| `Device.allowedOrientations` | `Device.allowedOrientations` | value | - | allowedOrientations (Text) | The orientations the screen may turn to, comma separated. |
| `Device.thermalState` | `Device.thermalState` | value | - | thermalState (Text) | How hot the device is: "nominal", "fair", "serious" or "critical" (always nominal on a desktop). |
| `Device.lowPowerMode` | `Device.lowPowerMode` | value | - | lowPowerMode (Bool) | True while the phone's Low Power Mode or Battery Saver is on. |
| `Device.qualityTier` | `Device.qualityTier` | value | - | qualityTier (Text) | How capable this device is: "low", "medium" or "high" (the engine's automatic quality pick). |
| `Device.model` | `Device.model` | value | - | model (Text) | The device's model ("Pixel 8", "iPhone16,1"); "" on a desktop. |
| `Device.kind` | `Device.kind` | value | - | kind (Text) | "phone", "tablet", "desktop", "console" or "web". |
| `Device.Vibrate()` | `Device.Vibrate/0` | step | - | Result (Bool) | Vibrate the phone for ms milliseconds (1..5000) at strength 0..1. False when the device cannot (a desktop, a phone with vibration off). |
| `Device.Vibrate(ms)` | `Device.Vibrate/1` | step | ms (Number) | Result (Bool) | Vibrate the phone for ms milliseconds (1..5000) at strength 0..1. False when the device cannot (a desktop, a phone with vibration off). |
| `Device.Vibrate(ms, strength)` | `Device.Vibrate/2` | step | ms (Number), strength (Number) | Result (Bool) | Vibrate the phone for ms milliseconds (1..5000) at strength 0..1. False when the device cannot (a desktop, a phone with vibration off). |
| `Device.VibratePattern(pattern)` | `Device.VibratePattern/1` | step | pattern (Text) | Result (Bool) | Vibrate in a pattern of on and off times in milliseconds, "100,50,100" (on 100, off 50, on 100); 5 seconds at most. |
| `Device.VibratePattern(pattern, strength)` | `Device.VibratePattern/2` | step | pattern (Text), strength (Number) | Result (Bool) | Vibrate in a pattern of on and off times in milliseconds, "100,50,100" (on 100, off 50, on 100); 5 seconds at most. |
| `Device.CancelVibration()` | `Device.CancelVibration/0` | step | - | - | Stop a vibration that is playing. |
| `Device.PermissionStatus(permission)` | `Device.PermissionStatus/1` | step | permission (Text) | Result (Text) | Where a permission stands: "not_determined" (never asked), "granted", "denied", "denied_always" (only the app's settings page can change it) or "restricted". Permissions: camera, microphone, location, notifications, photos, motion, bluetooth. |
| `Device.RequestPermission(permission)` | `Device.RequestPermission/1` | step | permission (Text) | Result (Bool) | Ask the player for a permission. The answer arrives later as on_permission_result("camera:granted"). False when this platform cannot ask. |
| `Device.PermissionRationale(permission)` | `Device.PermissionRationale/1` | step | permission (Text) | Result (Text) | The project's text saying why the game needs a permission (Project Settings > Mobile), to show before asking; "" when none. |
| `Device.ShouldShowPermissionRationale(permission)` | `Device.ShouldShowPermissionRationale/1` | step | permission (Text) | Result (Bool) | True when the player refused once and the game should explain why before asking again (Android; always false on iOS). |
| `Device.LockOrientation(orientation)` | `Device.LockOrientation/1` | step | orientation (Text) | Result (Bool) | Keep the screen in one orientation. False when this device cannot turn its screen (a desktop). |
| `Device.AllowOrientations(orientations)` | `Device.AllowOrientations/1` | step | orientations (Text) | Result (Bool) | Let the screen turn to these orientations: "portrait,landscape", "sensor" or "all". |
| `Device.KeepScreenOn(on)` | `Device.KeepScreenOn/1` | step | on (Bool) | Result (Bool) | Keep the screen from dimming and locking while the game runs (on), or let it again (off). False when this platform cannot. |
| `Device.OpenAppSettings()` | `Device.OpenAppSettings/0` | step | - | Result (Bool) | Open this game's page in the phone's settings (where a refused permission can be turned on). |
| `Device.ShareText(text)` | `Device.ShareText/1` | step | text (Text) | Result (Bool) | Open the system share sheet with this text (and a subject, for e-mail). False when this platform has none. |
| `Device.ShareText(text, subject)` | `Device.ShareText/2` | step | text (Text), subject (Text) | Result (Bool) | Open the system share sheet with this text (and a subject, for e-mail). False when this platform has none. |
| `Device.Notify(id, title, text)` | `Device.Notify/3` | step | id (Text), title (Text), text (Text) | Result (Bool) | Show a notification on this phone now. Tapping it opens the game with on_notification_opened(payload). The same id replaces the one shown before. False when it cannot be shown (no permission yet: Android 13 and newer then ask for it; a desktop). |
| `Device.Notify(id, title, text, payload)` | `Device.Notify/4` | step | id (Text), title (Text), text (Text), payload (Text) | Result (Bool) | Show a notification on this phone now. Tapping it opens the game with on_notification_opened(payload). The same id replaces the one shown before. False when it cannot be shown (no permission yet: Android 13 and newer then ask for it; a desktop). |
| `Device.NotifyLater(id, title, text, seconds)` | `Device.NotifyLater/4` | step | id (Text), title (Text), text (Text), seconds (Number) | Result (Bool) | Show a notification this many seconds from now (1 second to 30 days), also when the game is closed by then. False when this platform cannot schedule one (iOS can; Android cannot yet). |
| `Device.NotifyLater(id, title, text, seconds, payload)` | `Device.NotifyLater/5` | step | id (Text), title (Text), text (Text), seconds (Number), payload (Text) | Result (Bool) | Show a notification this many seconds from now (1 second to 30 days), also when the game is closed by then. False when this platform cannot schedule one (iOS can; Android cannot yet). |
| `Device.CancelNotification(id)` | `Device.CancelNotification/1` | step | id (Text) | Result (Bool) | Take away a notification that is shown or waiting to be shown. |
| `Device.OpenUrl(url)` | `Device.OpenUrl/1` | step | url (Text) | Result (Bool) | Open a web (https://...) or mail (mailto:...) link in the phone's browser or mail app. False when nothing could open it. |
| `Device.ShowKeyboard()` | `Device.ShowKeyboard/0` | step | - | Result (Bool) | Show the on-screen keyboard (a text field does this itself). False when there is none (a desktop). |
| `Device.HideKeyboard()` | `Device.HideKeyboard/0` | step | - | Result (Bool) | Hide the on-screen keyboard. |

## Location



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Location.enabled` | `Location.enabled` | value | - | enabled (Bool) | True when the location service is on and has a position. |
| `Location.latitude` | `Location.latitude` | value | - | latitude (Number) | Latitude in degrees (north positive); 0 when there is no position. |
| `Location.longitude` | `Location.longitude` | value | - | longitude (Number) | Longitude in degrees (east positive); 0 when there is no position. |
| `Location.accuracy` | `Location.accuracy` | value | - | accuracy (Number) | How far off the position may be, in metres. |

## LiveUpdate



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `LiveUpdate.status` | `LiveUpdate.status` | value | - | status (Text) | Live Updates state: "off", "up-to-date", "checking", "downloading", "ready" (a new version waits), "offline" or "failed". |
| `LiveUpdate.progress` | `LiveUpdate.progress` | value | - | progress (Number) | How far the content download is, 0 to 1 (1 when nothing is downloading). |
| `LiveUpdate.version` | `LiveUpdate.version` | value | - | version (Number) | The content version the game shows (0 = only the installed files). |
| `LiveUpdate.pendingVersion` | `LiveUpdate.pendingVersion` | value | - | pendingVersion (Number) | A downloaded and checked content version waiting to be applied (0 = none). |
| `LiveUpdate.message` | `LiveUpdate.message` | value | - | message (Text) | The last Live Updates status line, in plain words. |
| `LiveUpdate.ApplyPending()` | `LiveUpdate.ApplyPending/0` | step | - | Result (Bool) | Call between matches or on a menu: apply a waiting content version now (unless it was published for the next start). True if it was applied. |
| `LiveUpdate.CheckNow()` | `LiveUpdate.CheckNow/0` | step | - | - | Look for a new content version now (it downloads in the background). |
| `LiveUpdate.SetInMatch(playing)` | `LiveUpdate.SetInMatch/1` | step | playing (Bool) | - | Tell Live Updates a match is (true) or is not (false) being played; "between-matches" updates wait for false. |
| `LiveUpdate.GetValue(key)` | `LiveUpdate.GetValue/1` | value | key (Text) | Result (Text) | A live config value now (remote settings and scheduled events), or the fallback when there is none. |
| `LiveUpdate.GetValue(key, fallback)` | `LiveUpdate.GetValue/2` | value | key (Text), fallback (Text) | Result (Text) | A live config value now (remote settings and scheduled events), or the fallback when there is none. |
| `LiveUpdate.GetNumber(key)` | `LiveUpdate.GetNumber/1` | value | key (Text) | Result (Number) | A live config number now, or the fallback when there is none or it is not a number. |
| `LiveUpdate.GetNumber(key, fallback)` | `LiveUpdate.GetNumber/2` | value | key (Text), fallback (Number) | Result (Number) | A live config number now, or the fallback when there is none or it is not a number. |
| `LiveUpdate.IsOn(key)` | `LiveUpdate.IsOn/1` | value | key (Text) | Result (Bool) | Whether a live feature toggle is on now (1, true, on, yes), or the fallback when it is not set. |
| `LiveUpdate.IsOn(key, fallback)` | `LiveUpdate.IsOn/2` | value | key (Text), fallback (Bool) | Result (Bool) | Whether a live feature toggle is on now (1, true, on, yes), or the fallback when it is not set. |

## Okay



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Log(message)` | `Okay.Log/1` | step | message (Any) | - | Write a line to the Console. |
| `Okay.Warn(message)` | `Okay.Warn/1` | step | message (Any) | - | Write a warning (yellow) to the Console. |
| `Okay.Error(message)` | `Okay.Error/1` | step | message (Any) | - | Write an error (red) to the Console. |

## Okay.Time



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Time.Delta()` | `Okay.Time.Delta/0` | value | - | Result (Number) | Seconds since the last frame (inside on_step: the fixed step). |
| `Okay.Time.StepDelta()` | `Okay.Time.StepDelta/0` | value | - | Result (Number) | Seconds between two physics steps (on_step). |
| `Okay.Time.RealDelta()` | `Okay.Time.RealDelta/0` | value | - | Result (Number) | Seconds since the last frame, ignoring the time scale and pauses. |
| `Okay.Time.SinceStart()` | `Okay.Time.SinceStart/0` | value | - | Result (Number) | Game seconds since the game started. |
| `Okay.Time.Frame()` | `Okay.Time.Frame/0` | value | - | Result (Number) | Frames since the game started. |
| `Okay.Time.Scale()` | `Okay.Time.Scale/0` | value | - | Result (Number) | How fast game time runs (1 = normal, 0.5 = half speed). |
| `Okay.Time.SetScale(scale)` | `Okay.Time.SetScale/1` | step | scale (Number) | - | Change how fast game time runs (0 stops it). |
| `Okay.Time.HitStop(seconds)` | `Okay.Time.HitStop/1` | step | seconds (Number) | - | Freeze game time for a moment (a heavy hit); scale above 0 slows it instead (0.1 = a tenth of the speed). |
| `Okay.Time.HitStop(seconds, scale)` | `Okay.Time.HitStop/2` | step | seconds (Number), scale (Number) | - | Freeze game time for a moment (a heavy hit); scale above 0 slows it instead (0.1 = a tenth of the speed). |

## Okay.Objects



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Objects.Self()` | `Okay.Objects.Self/0` | value | - | Result (Object) | This script's own object. |
| `Okay.Objects.Find(name)` | `Okay.Objects.Find/1` | value | name (Text) | Result (Object) | The first switched-on object with this name, or a "Parent/Child" path; none when there is none. |
| `Okay.Objects.FindAny(name)` | `Okay.Objects.FindAny/1` | value | name (Text) | Result (Object) | Like find, but also an object that is switched off. |
| `Okay.Objects.FindTagged(tag)` | `Okay.Objects.FindTagged/1` | value | tag (Text) | Result (Object) | The first switched-on object with this tag. |
| `Okay.Objects.AllTagged(tag)` | `Okay.Objects.AllTagged/1` | value | tag (Text) | Result (Any) | Every switched-on object with this tag. |
| `Okay.Objects.NearestTagged(tag)` | `Okay.Objects.NearestTagged/1` | value | tag (Text) | Result (Object) | The object with this tag nearest to the target. |
| `Okay.Objects.NearestTagged(tag, target)` | `Okay.Objects.NearestTagged/2` | value | tag (Text), target (Object) | Result (Object) | The object with this tag nearest to the target. |
| `Okay.Objects.Create(name)` | `Okay.Objects.Create/1` | step | name (Text) | Result (Object) | Make a new, empty object at a position. |
| `Okay.Objects.Create(name, position)` | `Okay.Objects.Create/2` | step | name (Text), position (Vector3) | Result (Object) | Make a new, empty object at a position. |
| `Okay.Objects.FromPrefab(prefab)` | `Okay.Objects.FromPrefab/1` | step | prefab (Text) | Result (Object) | Make an object from a prefab asset ("prefabs/Enemy.okayprefab") or a prefab registered by name. |
| `Okay.Objects.FromPrefab(prefab, position)` | `Okay.Objects.FromPrefab/2` | step | prefab (Text), position (Vector3) | Result (Object) | Make an object from a prefab asset ("prefabs/Enemy.okayprefab") or a prefab registered by name. |
| `Okay.Objects.Copy(source)` | `Okay.Objects.Copy/1` | step | source (Object) | Result (Object) | Make a copy of an object (with its children) at a position. |
| `Okay.Objects.Copy(source, position)` | `Okay.Objects.Copy/2` | step | source (Object), position (Vector3) | Result (Object) | Make a copy of an object (with its children) at a position. |
| `Okay.Objects.Remove()` | `Okay.Objects.Remove/0` | step | - | - | Remove an object (and its children) at the end of this frame. |
| `Okay.Objects.Remove(target)` | `Okay.Objects.Remove/1` | step | target (Object) | - | Remove an object (and its children) at the end of this frame. |
| `Okay.Objects.RemoveAfter(seconds)` | `Okay.Objects.RemoveAfter/1` | step | seconds (Number) | - | Remove an object after some seconds. |
| `Okay.Objects.RemoveAfter(seconds, target)` | `Okay.Objects.RemoveAfter/2` | step | seconds (Number), target (Object) | - | Remove an object after some seconds. |
| `Okay.Objects.Exists(target)` | `Okay.Objects.Exists/1` | value | target (Object) | Result (Bool) | True while the object is still there (not removed). |
| `Okay.Objects.SetOn(on)` | `Okay.Objects.SetOn/1` | step | on (Bool) | - | Switch an object on or off (an object that is off is not drawn and its scripts wait). |
| `Okay.Objects.SetOn(on, target)` | `Okay.Objects.SetOn/2` | step | on (Bool), target (Object) | - | Switch an object on or off (an object that is off is not drawn and its scripts wait). |
| `Okay.Objects.IsOn()` | `Okay.Objects.IsOn/0` | value | - | Result (Bool) | True when the object and its parents are switched on. |
| `Okay.Objects.IsOn(target)` | `Okay.Objects.IsOn/1` | value | target (Object) | Result (Bool) | True when the object and its parents are switched on. |
| `Okay.Objects.Name()` | `Okay.Objects.Name/0` | value | - | Result (Text) | The object's name. |
| `Okay.Objects.Name(target)` | `Okay.Objects.Name/1` | value | target (Object) | Result (Text) | The object's name. |
| `Okay.Objects.SetName(name)` | `Okay.Objects.SetName/1` | step | name (Text) | - | Rename the object. |
| `Okay.Objects.SetName(name, target)` | `Okay.Objects.SetName/2` | step | name (Text), target (Object) | - | Rename the object. |
| `Okay.Objects.Tag()` | `Okay.Objects.Tag/0` | value | - | Result (Text) | The object's tag. |
| `Okay.Objects.Tag(target)` | `Okay.Objects.Tag/1` | value | target (Object) | Result (Text) | The object's tag. |
| `Okay.Objects.SetTag(tag)` | `Okay.Objects.SetTag/1` | step | tag (Text) | - | Give the object a tag. |
| `Okay.Objects.SetTag(tag, target)` | `Okay.Objects.SetTag/2` | step | tag (Text), target (Object) | - | Give the object a tag. |
| `Okay.Objects.HasTag(tag)` | `Okay.Objects.HasTag/1` | value | tag (Text) | Result (Bool) | True when the object has this tag. |
| `Okay.Objects.HasTag(tag, target)` | `Okay.Objects.HasTag/2` | value | tag (Text), target (Object) | Result (Bool) | True when the object has this tag. |
| `Okay.Objects.Layer()` | `Okay.Objects.Layer/0` | value | - | Result (Number) | The object's layer number (0-31). |
| `Okay.Objects.Layer(target)` | `Okay.Objects.Layer/1` | value | target (Object) | Result (Number) | The object's layer number (0-31). |
| `Okay.Objects.SetLayer(layer)` | `Okay.Objects.SetLayer/1` | step | layer (Number) | - | Put the object on a layer (0-31). |
| `Okay.Objects.SetLayer(layer, target)` | `Okay.Objects.SetLayer/2` | step | layer (Number), target (Object) | - | Put the object on a layer (0-31). |
| `Okay.Objects.HasComponent(type)` | `Okay.Objects.HasComponent/1` | value | type (Text) | Result (Bool) | True when the object has a component of this type ("Rigidbody3D", "AudioSource" ...). |
| `Okay.Objects.HasComponent(type, target)` | `Okay.Objects.HasComponent/2` | value | type (Text), target (Object) | Result (Bool) | True when the object has a component of this type ("Rigidbody3D", "AudioSource" ...). |
| `Okay.Objects.Component(type)` | `Okay.Objects.Component/1` | value | type (Text) | Result (Any) | A handle to the object's component of this type ("Light", "Rigidbody3D" ...), whose own methods and settings a script can then use (light.SetIntensity(2)). None when the object has no such component. |
| `Okay.Objects.Component(type, target)` | `Okay.Objects.Component/2` | value | type (Text), target (Object) | Result (Any) | A handle to the object's component of this type ("Light", "Rigidbody3D" ...), whose own methods and settings a script can then use (light.SetIntensity(2)). None when the object has no such component. |
| `Okay.Objects.AddComponent(type)` | `Okay.Objects.AddComponent/1` | step | type (Text) | Result (Bool) | Add a component by its type name. False when there is no such type. |
| `Okay.Objects.AddComponent(type, target)` | `Okay.Objects.AddComponent/2` | step | type (Text), target (Object) | Result (Bool) | Add a component by its type name. False when there is no such type. |
| `Okay.Objects.Parent()` | `Okay.Objects.Parent/0` | value | - | Result (Object) | The object's parent, or none. |
| `Okay.Objects.Parent(target)` | `Okay.Objects.Parent/1` | value | target (Object) | Result (Object) | The object's parent, or none. |
| `Okay.Objects.SetParent(parent)` | `Okay.Objects.SetParent/1` | step | parent (Object) | - | Put the object under another one (none = to the top), keeping where it is in the world. |
| `Okay.Objects.SetParent(parent, target)` | `Okay.Objects.SetParent/2` | step | parent (Object), target (Object) | - | Put the object under another one (none = to the top), keeping where it is in the world. |
| `Okay.Objects.KeepAcrossLoads()` | `Okay.Objects.KeepAcrossLoads/0` | step | - | - | Keep the object when another scene replaces this one. |
| `Okay.Objects.KeepAcrossLoads(target)` | `Okay.Objects.KeepAcrossLoads/1` | step | target (Object) | - | Keep the object when another scene replaces this one. |

## Okay.Transform



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Transform.Position()` | `Okay.Transform.Position/0` | value | - | Result (Vector3) | Where the object is in the world. |
| `Okay.Transform.Position(target)` | `Okay.Transform.Position/1` | value | target (Object) | Result (Vector3) | Where the object is in the world. |
| `Okay.Transform.SetPosition(position)` | `Okay.Transform.SetPosition/1` | step | position (Vector3) | - | Put the object somewhere in the world. |
| `Okay.Transform.SetPosition(position, target)` | `Okay.Transform.SetPosition/2` | step | position (Vector3), target (Object) | - | Put the object somewhere in the world. |
| `Okay.Transform.MoveBy(offset)` | `Okay.Transform.MoveBy/1` | step | offset (Vector3) | - | Move the object by an offset in world space. |
| `Okay.Transform.MoveBy(offset, target)` | `Okay.Transform.MoveBy/2` | step | offset (Vector3), target (Object) | - | Move the object by an offset in world space. |
| `Okay.Transform.LocalPosition()` | `Okay.Transform.LocalPosition/0` | value | - | Result (Vector3) | Where the object is relative to its parent. |
| `Okay.Transform.LocalPosition(target)` | `Okay.Transform.LocalPosition/1` | value | target (Object) | Result (Vector3) | Where the object is relative to its parent. |
| `Okay.Transform.SetLocalPosition(position)` | `Okay.Transform.SetLocalPosition/1` | step | position (Vector3) | - | Place the object relative to its parent. |
| `Okay.Transform.SetLocalPosition(position, target)` | `Okay.Transform.SetLocalPosition/2` | step | position (Vector3), target (Object) | - | Place the object relative to its parent. |
| `Okay.Transform.MoveLocalBy(offset)` | `Okay.Transform.MoveLocalBy/1` | step | offset (Vector3) | - | Move the object by an offset relative to its parent (in its parent's units). |
| `Okay.Transform.MoveLocalBy(offset, target)` | `Okay.Transform.MoveLocalBy/2` | step | offset (Vector3), target (Object) | - | Move the object by an offset relative to its parent (in its parent's units). |
| `Okay.Transform.Rotation()` | `Okay.Transform.Rotation/0` | value | - | Result (Vector3) | The object's turn in the world as degrees around X, Y and Z. |
| `Okay.Transform.Rotation(target)` | `Okay.Transform.Rotation/1` | value | target (Object) | Result (Vector3) | The object's turn in the world as degrees around X, Y and Z. |
| `Okay.Transform.SetRotation(degrees)` | `Okay.Transform.SetRotation/1` | step | degrees (Vector3) | - | Turn the object to degrees around X, Y and Z (world). |
| `Okay.Transform.SetRotation(degrees, target)` | `Okay.Transform.SetRotation/2` | step | degrees (Vector3), target (Object) | - | Turn the object to degrees around X, Y and Z (world). |
| `Okay.Transform.TurnBy(degrees)` | `Okay.Transform.TurnBy/1` | step | degrees (Vector3) | - | Turn the object further by degrees around its own X, Y and Z. |
| `Okay.Transform.TurnBy(degrees, target)` | `Okay.Transform.TurnBy/2` | step | degrees (Vector3), target (Object) | - | Turn the object further by degrees around its own X, Y and Z. |
| `Okay.Transform.LocalRotation()` | `Okay.Transform.LocalRotation/0` | value | - | Result (Vector3) | The object's turn relative to its parent as degrees around X, Y and Z. |
| `Okay.Transform.LocalRotation(target)` | `Okay.Transform.LocalRotation/1` | value | target (Object) | Result (Vector3) | The object's turn relative to its parent as degrees around X, Y and Z. |
| `Okay.Transform.SetLocalRotation(degrees)` | `Okay.Transform.SetLocalRotation/1` | step | degrees (Vector3) | - | Turn the object to degrees around X, Y and Z relative to its parent. |
| `Okay.Transform.SetLocalRotation(degrees, target)` | `Okay.Transform.SetLocalRotation/2` | step | degrees (Vector3), target (Object) | - | Turn the object to degrees around X, Y and Z relative to its parent. |
| `Okay.Transform.Scale()` | `Okay.Transform.Scale/0` | value | - | Result (Vector3) | The object's size relative to its parent. |
| `Okay.Transform.Scale(target)` | `Okay.Transform.Scale/1` | value | target (Object) | Result (Vector3) | The object's size relative to its parent. |
| `Okay.Transform.SetScale(scale)` | `Okay.Transform.SetScale/1` | step | scale (Vector3) | - | Set the object's size relative to its parent. |
| `Okay.Transform.SetScale(scale, target)` | `Okay.Transform.SetScale/2` | step | scale (Vector3), target (Object) | - | Set the object's size relative to its parent. |
| `Okay.Transform.Forward()` | `Okay.Transform.Forward/0` | value | - | Result (Vector3) | The direction the object faces (its +Z). |
| `Okay.Transform.Forward(target)` | `Okay.Transform.Forward/1` | value | target (Object) | Result (Vector3) | The direction the object faces (its +Z). |
| `Okay.Transform.Right()` | `Okay.Transform.Right/0` | value | - | Result (Vector3) | The object's right (its +X). |
| `Okay.Transform.Right(target)` | `Okay.Transform.Right/1` | value | target (Object) | Result (Vector3) | The object's right (its +X). |
| `Okay.Transform.Up()` | `Okay.Transform.Up/0` | value | - | Result (Vector3) | The object's up (its +Y). |
| `Okay.Transform.Up(target)` | `Okay.Transform.Up/1` | value | target (Object) | Result (Vector3) | The object's up (its +Y). |
| `Okay.Transform.Face(point)` | `Okay.Transform.Face/1` | step | point (Vector3) | - | Turn the object so its forward points at a world point. |
| `Okay.Transform.Face(point, target)` | `Okay.Transform.Face/2` | step | point (Vector3), target (Object) | - | Turn the object so its forward points at a world point. |
| `Okay.Transform.MoveToward(point, speed)` | `Okay.Transform.MoveToward/2` | step | point (Vector3), speed (Number) | Result (Bool) | Move toward a point at a speed (units a second, this frame). True once it is there. |
| `Okay.Transform.MoveToward(point, speed, target)` | `Okay.Transform.MoveToward/3` | step | point (Vector3), speed (Number), target (Object) | Result (Bool) | Move toward a point at a speed (units a second, this frame). True once it is there. |
| `Okay.Transform.DistanceTo(other)` | `Okay.Transform.DistanceTo/1` | value | other (Object) | Result (Number) | World distance between two objects. |
| `Okay.Transform.DistanceTo(other, target)` | `Okay.Transform.DistanceTo/2` | value | other (Object), target (Object) | Result (Number) | World distance between two objects. |

## Okay.Physics



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Physics.Velocity()` | `Okay.Physics.Velocity/0` | value | - | Result (Vector3) | How fast the body moves (units a second; a 2D body uses X and Y). |
| `Okay.Physics.Velocity(target)` | `Okay.Physics.Velocity/1` | value | target (Object) | Result (Vector3) | How fast the body moves (units a second; a 2D body uses X and Y). |
| `Okay.Physics.SetVelocity(velocity)` | `Okay.Physics.SetVelocity/1` | step | velocity (Vector3) | - | Set how fast the body moves. |
| `Okay.Physics.SetVelocity(velocity, target)` | `Okay.Physics.SetVelocity/2` | step | velocity (Vector3), target (Object) | - | Set how fast the body moves. |
| `Okay.Physics.Push(force)` | `Okay.Physics.Push/1` | step | force (Vector3) | - | Push the body over the next physics step (heavier bodies move less). |
| `Okay.Physics.Push(force, target)` | `Okay.Physics.Push/2` | step | force (Vector3), target (Object) | - | Push the body over the next physics step (heavier bodies move less). |
| `Okay.Physics.Kick(impulse)` | `Okay.Physics.Kick/1` | step | impulse (Vector3) | - | Change the body's speed at once (a jump, a hit). |
| `Okay.Physics.Kick(impulse, target)` | `Okay.Physics.Kick/2` | step | impulse (Vector3), target (Object) | - | Change the body's speed at once (a jump, a hit). |
| `Okay.Physics.Twist(torque)` | `Okay.Physics.Twist/1` | step | torque (Vector3) | - | Twist the body around X, Y and Z (a 2D body turns by Z). |
| `Okay.Physics.Twist(torque, target)` | `Okay.Physics.Twist/2` | step | torque (Vector3), target (Object) | - | Twist the body around X, Y and Z (a 2D body turns by Z). |
| `Okay.Physics.Spin()` | `Okay.Physics.Spin/0` | value | - | Result (Vector3) | How fast the body turns, radians a second (a 2D body: Z). |
| `Okay.Physics.Spin(target)` | `Okay.Physics.Spin/1` | value | target (Object) | Result (Vector3) | How fast the body turns, radians a second (a 2D body: Z). |
| `Okay.Physics.SetSpin(spin)` | `Okay.Physics.SetSpin/1` | step | spin (Vector3) | - | Set how fast the body turns. |
| `Okay.Physics.SetSpin(spin, target)` | `Okay.Physics.SetSpin/2` | step | spin (Vector3), target (Object) | - | Set how fast the body turns. |
| `Okay.Physics.Mass()` | `Okay.Physics.Mass/0` | value | - | Result (Number) | The body's mass. |
| `Okay.Physics.Mass(target)` | `Okay.Physics.Mass/1` | value | target (Object) | Result (Number) | The body's mass. |
| `Okay.Physics.SetMass(mass)` | `Okay.Physics.SetMass/1` | step | mass (Number) | - | Set the body's mass. |
| `Okay.Physics.SetMass(mass, target)` | `Okay.Physics.SetMass/2` | step | mass (Number), target (Object) | - | Set the body's mass. |
| `Okay.Physics.SetGravityScale(scale)` | `Okay.Physics.SetGravityScale/1` | step | scale (Number) | - | How strongly gravity pulls this body (0 = floats). |
| `Okay.Physics.SetGravityScale(scale, target)` | `Okay.Physics.SetGravityScale/2` | step | scale (Number), target (Object) | - | How strongly gravity pulls this body (0 = floats). |
| `Okay.Physics.WorldGravity()` | `Okay.Physics.WorldGravity/0` | value | - | Result (Vector3) | The scene's 3D gravity. |
| `Okay.Physics.SetWorldGravity(gravity)` | `Okay.Physics.SetWorldGravity/1` | step | gravity (Vector3) | - | Change the scene's gravity (3D, and X and Y for 2D). |
| `Okay.Physics.Ray(origin, direction)` | `Okay.Physics.Ray/2` | step | origin (Vector3), direction (Vector3) | Result (Object) | Cast a 3D ray; the first object it hits, or none. The hit's point, normal and distance are in last_hit_*. |
| `Okay.Physics.Ray(origin, direction, distance)` | `Okay.Physics.Ray/3` | step | origin (Vector3), direction (Vector3), distance (Number) | Result (Object) | Cast a 3D ray; the first object it hits, or none. The hit's point, normal and distance are in last_hit_*. |
| `Okay.Physics.Ray2d(origin, direction)` | `Okay.Physics.Ray2d/2` | step | origin (Vector3), direction (Vector3) | Result (Object) | Cast a 2D ray (X and Y); the first object it hits, or none. |
| `Okay.Physics.Ray2d(origin, direction, distance)` | `Okay.Physics.Ray2d/3` | step | origin (Vector3), direction (Vector3), distance (Number) | Result (Object) | Cast a 2D ray (X and Y); the first object it hits, or none. |
| `Okay.Physics.LastHitPoint()` | `Okay.Physics.LastHitPoint/0` | value | - | Result (Vector3) | Where the last ray hit. |
| `Okay.Physics.LastHitNormal()` | `Okay.Physics.LastHitNormal/0` | value | - | Result (Vector3) | The surface direction where the last ray hit. |
| `Okay.Physics.LastHitDistance()` | `Okay.Physics.LastHitDistance/0` | value | - | Result (Number) | How far the last ray went before it hit (0 = nothing). |
| `Okay.Physics.OverlapSphere(center, radius)` | `Okay.Physics.OverlapSphere/2` | step | center (Vector3), radius (Number) | Result (Any) | Every object whose 3D collider touches a sphere. |
| `Okay.Physics.OverlapCircle(center, radius)` | `Okay.Physics.OverlapCircle/2` | step | center (Vector3), radius (Number) | Result (Any) | Every object whose 2D collider touches a circle. |
| `Okay.Physics.ContactPoint()` | `Okay.Physics.ContactPoint/0` | value | - | Result (Vector3) | Inside a hit or overlap hook: where the two touched. |
| `Okay.Physics.ContactNormal()` | `Okay.Physics.ContactNormal/0` | value | - | Result (Vector3) | Inside a hit or overlap hook: the surface direction at the touch. |
| `Okay.Physics.ContactSpeed()` | `Okay.Physics.ContactSpeed/0` | value | - | Result (Number) | Inside a hit hook: how hard they hit (0 for an overlap). |

## Okay.Input



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Input.KeyHeld(key)` | `Okay.Input.KeyHeld/1` | value | key (Text) | Result (Bool) | True while the key is held ("space", "w", "left", "f5" ...). Off while a text field has the keyboard. |
| `Okay.Input.KeyPressed(key)` | `Okay.Input.KeyPressed/1` | value | key (Text) | Result (Bool) | True on the frame the key goes down. |
| `Okay.Input.KeyReleased(key)` | `Okay.Input.KeyReleased/1` | value | key (Text) | Result (Bool) | True on the frame the key comes up. |
| `Okay.Input.ActionHeld(action)` | `Okay.Input.ActionHeld/1` | value | action (Text) | Result (Bool) | True while an InputAction is held ("Jump", "Fire" ...), on any device, after the player's rebinding. A player number (0-3) reads one player. |
| `Okay.Input.ActionHeld(action, player)` | `Okay.Input.ActionHeld/2` | value | action (Text), player (Number) | Result (Bool) | True while an InputAction is held ("Jump", "Fire" ...), on any device, after the player's rebinding. A player number (0-3) reads one player. |
| `Okay.Input.ActionPressed(action)` | `Okay.Input.ActionPressed/1` | value | action (Text) | Result (Bool) | True on the frame the action starts. |
| `Okay.Input.ActionPressed(action, player)` | `Okay.Input.ActionPressed/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame the action starts. |
| `Okay.Input.ActionReleased(action)` | `Okay.Input.ActionReleased/1` | value | action (Text) | Result (Bool) | True on the frame the action ends. |
| `Okay.Input.ActionReleased(action, player)` | `Okay.Input.ActionReleased/2` | value | action (Text), player (Number) | Result (Bool) | True on the frame the action ends. |
| `Okay.Input.ActionValue(action)` | `Okay.Input.ActionValue/1` | value | action (Text) | Result (Number) | How far the action is pressed, 0 to 1. |
| `Okay.Input.ActionValue(action, player)` | `Okay.Input.ActionValue/2` | value | action (Text), player (Number) | Result (Number) | How far the action is pressed, 0 to 1. |
| `Okay.Input.ActionDirection(action)` | `Okay.Input.ActionDirection/1` | value | action (Text) | Result (Vector3) | A direction action ("Move", "Look") as X and Y, each -1 to 1. |
| `Okay.Input.ActionDirection(action, player)` | `Okay.Input.ActionDirection/2` | value | action (Text), player (Number) | Result (Vector3) | A direction action ("Move", "Look") as X and Y, each -1 to 1. |
| `Okay.Input.MousePosition()` | `Okay.Input.MousePosition/0` | value | - | Result (Vector3) | The pointer in window pixels (X right, Y down). |
| `Okay.Input.MouseMotion()` | `Okay.Input.MouseMotion/0` | value | - | Result (Vector3) | How far the pointer moved this frame, in pixels. |
| `Okay.Input.MouseWheel()` | `Okay.Input.MouseWheel/0` | value | - | Result (Number) | Wheel turn this frame (up is positive). |
| `Okay.Input.MouseHeld()` | `Okay.Input.MouseHeld/0` | value | - | Result (Bool) | True while a mouse button is held (0 left, 1 right, 2 middle). |
| `Okay.Input.MouseHeld(button)` | `Okay.Input.MouseHeld/1` | value | button (Number) | Result (Bool) | True while a mouse button is held (0 left, 1 right, 2 middle). |
| `Okay.Input.MousePressed()` | `Okay.Input.MousePressed/0` | value | - | Result (Bool) | True on the frame a mouse button goes down. |
| `Okay.Input.MousePressed(button)` | `Okay.Input.MousePressed/1` | value | button (Number) | Result (Bool) | True on the frame a mouse button goes down. |
| `Okay.Input.MouseReleased()` | `Okay.Input.MouseReleased/0` | value | - | Result (Bool) | True on the frame a mouse button comes up. |
| `Okay.Input.MouseReleased(button)` | `Okay.Input.MouseReleased/1` | value | button (Number) | Result (Bool) | True on the frame a mouse button comes up. |
| `Okay.Input.PadHeld(button)` | `Okay.Input.PadHeld/1` | value | button (Text) | Result (Bool) | True while a gamepad button is held ("a", "b", "x", "y", "start", "lb" ...). |
| `Okay.Input.PadHeld(button, player)` | `Okay.Input.PadHeld/2` | value | button (Text), player (Number) | Result (Bool) | True while a gamepad button is held ("a", "b", "x", "y", "start", "lb" ...). |
| `Okay.Input.PadPressed(button)` | `Okay.Input.PadPressed/1` | value | button (Text) | Result (Bool) | True on the frame a gamepad button goes down. |
| `Okay.Input.PadPressed(button, player)` | `Okay.Input.PadPressed/2` | value | button (Text), player (Number) | Result (Bool) | True on the frame a gamepad button goes down. |
| `Okay.Input.PadStick()` | `Okay.Input.PadStick/0` | value | - | Result (Vector3) | A stick as X and Y, -1 to 1 ("left" or "right"). |
| `Okay.Input.PadStick(stick)` | `Okay.Input.PadStick/1` | value | stick (Text) | Result (Vector3) | A stick as X and Y, -1 to 1 ("left" or "right"). |
| `Okay.Input.PadStick(stick, player)` | `Okay.Input.PadStick/2` | value | stick (Text), player (Number) | Result (Vector3) | A stick as X and Y, -1 to 1 ("left" or "right"). |
| `Okay.Input.PadTrigger()` | `Okay.Input.PadTrigger/0` | value | - | Result (Number) | A trigger, 0 to 1 ("left" or "right"). |
| `Okay.Input.PadTrigger(side)` | `Okay.Input.PadTrigger/1` | value | side (Text) | Result (Number) | A trigger, 0 to 1 ("left" or "right"). |
| `Okay.Input.PadTrigger(side, player)` | `Okay.Input.PadTrigger/2` | value | side (Text), player (Number) | Result (Number) | A trigger, 0 to 1 ("left" or "right"). |
| `Okay.Input.Typing()` | `Okay.Input.Typing/0` | value | - | Result (Bool) | True while a text field has the keyboard. |

## Okay.Audio



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Audio.Play()` | `Okay.Audio.Play/0` | step | - | - | Play the object's AudioSource (with a new clip file when one is given; one is added when missing). |
| `Okay.Audio.Play(clip)` | `Okay.Audio.Play/1` | step | clip (Text) | - | Play the object's AudioSource (with a new clip file when one is given; one is added when missing). |
| `Okay.Audio.Play(clip, target)` | `Okay.Audio.Play/2` | step | clip (Text), target (Object) | - | Play the object's AudioSource (with a new clip file when one is given; one is added when missing). |
| `Okay.Audio.Stop()` | `Okay.Audio.Stop/0` | step | - | - | Stop the object's sound. |
| `Okay.Audio.Stop(target)` | `Okay.Audio.Stop/1` | step | target (Object) | - | Stop the object's sound. |
| `Okay.Audio.Pause()` | `Okay.Audio.Pause/0` | step | - | - | Pause the object's sound. |
| `Okay.Audio.Pause(target)` | `Okay.Audio.Pause/1` | step | target (Object) | - | Pause the object's sound. |
| `Okay.Audio.Resume()` | `Okay.Audio.Resume/0` | step | - | - | Go on with a paused sound. |
| `Okay.Audio.Resume(target)` | `Okay.Audio.Resume/1` | step | target (Object) | - | Go on with a paused sound. |
| `Okay.Audio.IsPlaying()` | `Okay.Audio.IsPlaying/0` | value | - | Result (Bool) | True while the object's sound plays. |
| `Okay.Audio.IsPlaying(target)` | `Okay.Audio.IsPlaying/1` | value | target (Object) | Result (Bool) | True while the object's sound plays. |
| `Okay.Audio.SetVolume(volume)` | `Okay.Audio.SetVolume/1` | step | volume (Number) | - | The object's sound volume, 0 to 1. |
| `Okay.Audio.SetVolume(volume, target)` | `Okay.Audio.SetVolume/2` | step | volume (Number), target (Object) | - | The object's sound volume, 0 to 1. |
| `Okay.Audio.SetPitch(pitch)` | `Okay.Audio.SetPitch/1` | step | pitch (Number) | - | The object's sound pitch (1 = normal, 2 = an octave up). |
| `Okay.Audio.SetPitch(pitch, target)` | `Okay.Audio.SetPitch/2` | step | pitch (Number), target (Object) | - | The object's sound pitch (1 = normal, 2 = an octave up). |
| `Okay.Audio.SetLooping(on)` | `Okay.Audio.SetLooping/1` | step | on (Bool) | - | Play the sound again and again. |
| `Okay.Audio.SetLooping(on, target)` | `Okay.Audio.SetLooping/2` | step | on (Bool), target (Object) | - | Play the sound again and again. |
| `Okay.Audio.Set3d(on)` | `Okay.Audio.Set3d/1` | step | on (Bool) | - | Make the sound come from the object's place (quieter further away). |
| `Okay.Audio.Set3d(on, target)` | `Okay.Audio.Set3d/2` | step | on (Bool), target (Object) | - | Make the sound come from the object's place (quieter further away). |
| `Okay.Audio.OneShot(clip)` | `Okay.Audio.OneShot/1` | step | clip (Text) | - | Play a sound file once, not tied to a place. |
| `Okay.Audio.OneShot(clip, volume)` | `Okay.Audio.OneShot/2` | step | clip (Text), volume (Number) | - | Play a sound file once, not tied to a place. |
| `Okay.Audio.OneShotAt(clip, position)` | `Okay.Audio.OneShotAt/2` | step | clip (Text), position (Vector3) | - | Play a sound file once from a place in the world. |
| `Okay.Audio.OneShotAt(clip, position, volume)` | `Okay.Audio.OneShotAt/3` | step | clip (Text), position (Vector3), volume (Number) | - | Play a sound file once from a place in the world. |
| `Okay.Audio.SetGroupVolume(group, volume)` | `Okay.Audio.SetGroupVolume/2` | step | group (Text), volume (Number) | - | One mixer group's volume, 0 to 1 ("Music", "SFX", "UI" or "Voice"). |
| `Okay.Audio.GroupVolume(group)` | `Okay.Audio.GroupVolume/1` | value | group (Text) | Result (Number) | One mixer group's volume. |
| `Okay.Audio.SetMasterVolume(volume)` | `Okay.Audio.SetMasterVolume/1` | step | volume (Number) | - | The volume of every sound together, 0 to 1 (an options menu's main slider). |
| `Okay.Audio.MasterVolume()` | `Okay.Audio.MasterVolume/0` | value | - | Result (Number) | The volume of every sound together, 0 to 1. |
| `Okay.Audio.SetMuted()` | `Okay.Audio.SetMuted/0` | step | - | - | Mute or unmute every sound (the mixer's mute switch). |
| `Okay.Audio.SetMuted(on)` | `Okay.Audio.SetMuted/1` | step | on (Bool) | - | Mute or unmute every sound (the mixer's mute switch). |
| `Okay.Audio.MuteGroup(group)` | `Okay.Audio.MuteGroup/1` | step | group (Text) | - | Mute or unmute one mixer group ("Music", "SFX", "UI" or "Voice"). |
| `Okay.Audio.MuteGroup(group, on)` | `Okay.Audio.MuteGroup/2` | step | group (Text), on (Bool) | - | Mute or unmute one mixer group ("Music", "SFX", "UI" or "Voice"). |
| `Okay.Audio.SetDucking()` | `Okay.Audio.SetDucking/0` | step | - | - | Dip the Music group while a Voice sound plays; the level (0 to 1) is how loud the music stays (-1 keeps the level). |
| `Okay.Audio.SetDucking(on)` | `Okay.Audio.SetDucking/1` | step | on (Bool) | - | Dip the Music group while a Voice sound plays; the level (0 to 1) is how loud the music stays (-1 keeps the level). |
| `Okay.Audio.SetDucking(on, level)` | `Okay.Audio.SetDucking/2` | step | on (Bool), level (Number) | - | Dip the Music group while a Voice sound plays; the level (0 to 1) is how loud the music stays (-1 keeps the level). |
| `Okay.Audio.MusicPlay()` | `Okay.Audio.MusicPlay/0` | step | - | Result (Bool) | Play a track of the scene's MusicPlayer: a track number from 0, a file (added to the list when new), or nothing for the current track. False when it cannot be played. |
| `Okay.Audio.MusicPlay(track)` | `Okay.Audio.MusicPlay/1` | step | track (Any) | Result (Bool) | Play a track of the scene's MusicPlayer: a track number from 0, a file (added to the list when new), or nothing for the current track. False when it cannot be played. |
| `Okay.Audio.MusicNext()` | `Okay.Audio.MusicNext/0` | step | - | - | Go to the MusicPlayer's next track. |
| `Okay.Audio.MusicPrevious()` | `Okay.Audio.MusicPrevious/0` | step | - | - | Go back to the MusicPlayer's track before. |
| `Okay.Audio.MusicStop()` | `Okay.Audio.MusicStop/0` | step | - | - | Stop the music, fading out over some seconds (0 = at once). |
| `Okay.Audio.MusicStop(fade)` | `Okay.Audio.MusicStop/1` | step | fade (Number) | - | Stop the music, fading out over some seconds (0 = at once). |
| `Okay.Audio.MusicPause()` | `Okay.Audio.MusicPause/0` | step | - | - | Pause the music. |
| `Okay.Audio.MusicResume()` | `Okay.Audio.MusicResume/0` | step | - | - | Go on with paused music. |

## Okay.Particles



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Particles.Emit()` | `Okay.Particles.Emit/0` | step | - | - | Send out a burst of particles at once. |
| `Okay.Particles.Emit(count)` | `Okay.Particles.Emit/1` | step | count (Number) | - | Send out a burst of particles at once. |
| `Okay.Particles.Emit(count, target)` | `Okay.Particles.Emit/2` | step | count (Number), target (Object) | - | Send out a burst of particles at once. |
| `Okay.Particles.SetPlaying()` | `Okay.Particles.SetPlaying/0` | step | - | - | Start the effect (a finished one-shot starts again) or stop it sending out particles. |
| `Okay.Particles.SetPlaying(on)` | `Okay.Particles.SetPlaying/1` | step | on (Bool) | - | Start the effect (a finished one-shot starts again) or stop it sending out particles. |
| `Okay.Particles.SetPlaying(on, target)` | `Okay.Particles.SetPlaying/2` | step | on (Bool), target (Object) | - | Start the effect (a finished one-shot starts again) or stop it sending out particles. |
| `Okay.Particles.Alive()` | `Okay.Particles.Alive/0` | value | - | Result (Number) | How many of its particles are alive now. |
| `Okay.Particles.Alive(target)` | `Okay.Particles.Alive/1` | value | target (Object) | Result (Number) | How many of its particles are alive now. |

## Okay.Animation



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Animation.SetNumber(parameter, value)` | `Okay.Animation.SetNumber/2` | step | parameter (Text), value (Number) | - | Set a number parameter of the object's animation state machine. |
| `Okay.Animation.SetNumber(parameter, value, target)` | `Okay.Animation.SetNumber/3` | step | parameter (Text), value (Number), target (Object) | - | Set a number parameter of the object's animation state machine. |
| `Okay.Animation.Number(parameter)` | `Okay.Animation.Number/1` | value | parameter (Text) | Result (Number) | A number parameter. |
| `Okay.Animation.Number(parameter, target)` | `Okay.Animation.Number/2` | value | parameter (Text), target (Object) | Result (Number) | A number parameter. |
| `Okay.Animation.SetFlag(parameter, on)` | `Okay.Animation.SetFlag/2` | step | parameter (Text), on (Bool) | - | Set a yes/no parameter. |
| `Okay.Animation.SetFlag(parameter, on, target)` | `Okay.Animation.SetFlag/3` | step | parameter (Text), on (Bool), target (Object) | - | Set a yes/no parameter. |
| `Okay.Animation.Flag(parameter)` | `Okay.Animation.Flag/1` | value | parameter (Text) | Result (Bool) | A yes/no parameter. |
| `Okay.Animation.Flag(parameter, target)` | `Okay.Animation.Flag/2` | value | parameter (Text), target (Object) | Result (Bool) | A yes/no parameter. |
| `Okay.Animation.Fire(parameter)` | `Okay.Animation.Fire/1` | step | parameter (Text) | - | Fire a one-time parameter (a jump, an attack). |
| `Okay.Animation.Fire(parameter, target)` | `Okay.Animation.Fire/2` | step | parameter (Text), target (Object) | - | Fire a one-time parameter (a jump, an attack). |
| `Okay.Animation.GoTo(state)` | `Okay.Animation.GoTo/1` | step | state (Text) | Result (Bool) | Go to a state now, blending over some seconds. False when there is no such state. |
| `Okay.Animation.GoTo(state, blend)` | `Okay.Animation.GoTo/2` | step | state (Text), blend (Number) | Result (Bool) | Go to a state now, blending over some seconds. False when there is no such state. |
| `Okay.Animation.GoTo(state, blend, target)` | `Okay.Animation.GoTo/3` | step | state (Text), blend (Number), target (Object) | Result (Bool) | Go to a state now, blending over some seconds. False when there is no such state. |
| `Okay.Animation.State()` | `Okay.Animation.State/0` | value | - | Result (Text) | The state the machine is in. |
| `Okay.Animation.State(target)` | `Okay.Animation.State/1` | value | target (Object) | Result (Text) | The state the machine is in. |
| `Okay.Animation.SetSpeed(speed)` | `Okay.Animation.SetSpeed/1` | step | speed (Number) | - | How fast the object's Animator clip plays (1 = normal). A state machine's speed is a number parameter (set_number). |
| `Okay.Animation.SetSpeed(speed, target)` | `Okay.Animation.SetSpeed/2` | step | speed (Number), target (Object) | - | How fast the object's Animator clip plays (1 = normal). A state machine's speed is a number parameter (set_number). |

## Okay.UI



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.UI.SetText(text)` | `Okay.UI.SetText/1` | step | text (Text) | - | Change the words shown by the object's text, button, toggle or text field. |
| `Okay.UI.SetText(text, target)` | `Okay.UI.SetText/2` | step | text (Text), target (Object) | - | Change the words shown by the object's text, button, toggle or text field. |
| `Okay.UI.Text()` | `Okay.UI.Text/0` | value | - | Result (Text) | The words the object shows (a text field: what was typed). |
| `Okay.UI.Text(target)` | `Okay.UI.Text/1` | value | target (Object) | Result (Text) | The words the object shows (a text field: what was typed). |
| `Okay.UI.WasClicked()` | `Okay.UI.WasClicked/0` | value | - | Result (Bool) | True on the frame the object's button was clicked. |
| `Okay.UI.WasClicked(target)` | `Okay.UI.WasClicked/1` | value | target (Object) | Result (Bool) | True on the frame the object's button was clicked. |
| `Okay.UI.SetImage(image)` | `Okay.UI.SetImage/1` | step | image (Text) | - | Show another image file on the object's UI image or sprite. |
| `Okay.UI.SetImage(image, target)` | `Okay.UI.SetImage/2` | step | image (Text), target (Object) | - | Show another image file on the object's UI image or sprite. |
| `Okay.UI.SetColor(color)` | `Okay.UI.SetColor/1` | step | color (Vector3) | - | Tint the object's text, image, sprite or mesh (red, green, blue, 0 to 1). |
| `Okay.UI.SetColor(color, target)` | `Okay.UI.SetColor/2` | step | color (Vector3), target (Object) | - | Tint the object's text, image, sprite or mesh (red, green, blue, 0 to 1). |
| `Okay.UI.Show()` | `Okay.UI.Show/0` | step | - | - | Show a UI object (switch it on). |
| `Okay.UI.Show(target)` | `Okay.UI.Show/1` | step | target (Object) | - | Show a UI object (switch it on). |
| `Okay.UI.Hide()` | `Okay.UI.Hide/0` | step | - | - | Hide a UI object (switch it off). |
| `Okay.UI.Hide(target)` | `Okay.UI.Hide/1` | step | target (Object) | - | Hide a UI object (switch it off). |
| `Okay.UI.SetProgress(value)` | `Okay.UI.SetProgress/1` | step | value (Number) | - | Fill the object's progress bar or slider, 0 to 1. |
| `Okay.UI.SetProgress(value, target)` | `Okay.UI.SetProgress/2` | step | value (Number), target (Object) | - | Fill the object's progress bar or slider, 0 to 1. |
| `Okay.UI.Progress()` | `Okay.UI.Progress/0` | value | - | Result (Number) | How full the progress bar or slider is. |
| `Okay.UI.Progress(target)` | `Okay.UI.Progress/1` | value | target (Object) | Result (Number) | How full the progress bar or slider is. |
| `Okay.UI.SetClickable(on)` | `Okay.UI.SetClickable/1` | step | on (Bool) | - | Let the button be clicked, or grey it out. |
| `Okay.UI.SetClickable(on, target)` | `Okay.UI.SetClickable/2` | step | on (Bool), target (Object) | - | Let the button be clicked, or grey it out. |
| `Okay.UI.SliderValue()` | `Okay.UI.SliderValue/0` | value | - | Result (Number) | A slider's value. |
| `Okay.UI.SliderValue(target)` | `Okay.UI.SliderValue/1` | value | target (Object) | Result (Number) | A slider's value. |
| `Okay.UI.SetSlider(value)` | `Okay.UI.SetSlider/1` | step | value (Number) | - | Set a slider's value. |
| `Okay.UI.SetSlider(value, target)` | `Okay.UI.SetSlider/2` | step | value (Number), target (Object) | - | Set a slider's value. |
| `Okay.UI.ToggleValue()` | `Okay.UI.ToggleValue/0` | step | - | Result (Bool) | True while a toggle is on. |
| `Okay.UI.ToggleValue(target)` | `Okay.UI.ToggleValue/1` | step | target (Object) | Result (Bool) | True while a toggle is on. |
| `Okay.UI.SetToggle(on)` | `Okay.UI.SetToggle/1` | step | on (Bool) | - | Switch a toggle on or off. |
| `Okay.UI.SetToggle(on, target)` | `Okay.UI.SetToggle/2` | step | on (Bool), target (Object) | - | Switch a toggle on or off. |
| `Okay.UI.DropdownValue()` | `Okay.UI.DropdownValue/0` | value | - | Result (Number) | The chosen option of a dropdown (0 = the first). |
| `Okay.UI.DropdownValue(target)` | `Okay.UI.DropdownValue/1` | value | target (Object) | Result (Number) | The chosen option of a dropdown (0 = the first). |
| `Okay.UI.DropdownText()` | `Okay.UI.DropdownText/0` | value | - | Result (Text) | The text of a dropdown's chosen option. |
| `Okay.UI.DropdownText(target)` | `Okay.UI.DropdownText/1` | value | target (Object) | Result (Text) | The text of a dropdown's chosen option. |
| `Okay.UI.SetDropdown(option)` | `Okay.UI.SetDropdown/1` | step | option (Number) | - | Choose a dropdown's option (0 = the first). |
| `Okay.UI.SetDropdown(option, target)` | `Okay.UI.SetDropdown/2` | step | option (Number), target (Object) | - | Choose a dropdown's option (0 = the first). |
| `Okay.UI.SetDropdownSearch(on)` | `Okay.UI.SetDropdownSearch/1` | step | on (Bool) | - | Give a dropdown a search box. |
| `Okay.UI.SetDropdownSearch(on, target)` | `Okay.UI.SetDropdownSearch/2` | step | on (Bool), target (Object) | - | Give a dropdown a search box. |
| `Okay.UI.SetDropdownMax(count)` | `Okay.UI.SetDropdownMax/1` | step | count (Number) | - | How many options a dropdown's list shows before it scrolls. |
| `Okay.UI.SetDropdownMax(count, target)` | `Okay.UI.SetDropdownMax/2` | step | count (Number), target (Object) | - | How many options a dropdown's list shows before it scrolls. |
| `Okay.UI.SetDropdownIcon(option, icon)` | `Okay.UI.SetDropdownIcon/2` | step | option (Number), icon (Text) | - | Put an icon next to one dropdown option. |
| `Okay.UI.SetDropdownIcon(option, icon, target)` | `Okay.UI.SetDropdownIcon/3` | step | option (Number), icon (Text), target (Object) | - | Put an icon next to one dropdown option. |
| `Okay.UI.Tab()` | `Okay.UI.Tab/0` | value | - | Result (Number) | The chosen tab of a tab bar (0 = the first). |
| `Okay.UI.Tab(target)` | `Okay.UI.Tab/1` | value | target (Object) | Result (Number) | The chosen tab of a tab bar (0 = the first). |
| `Okay.UI.TabText()` | `Okay.UI.TabText/0` | value | - | Result (Text) | The label of a tab bar's chosen tab. |
| `Okay.UI.TabText(target)` | `Okay.UI.TabText/1` | value | target (Object) | Result (Text) | The label of a tab bar's chosen tab. |
| `Okay.UI.SelectTab(tab)` | `Okay.UI.SelectTab/1` | step | tab (Number) | - | Choose a tab (0 = the first). |
| `Okay.UI.SelectTab(tab, target)` | `Okay.UI.SelectTab/2` | step | tab (Number), target (Object) | - | Choose a tab (0 = the first). |
| `Okay.UI.SetTabBadge(tab, badge)` | `Okay.UI.SetTabBadge/2` | step | tab (Number), badge (Number) | - | Badge a tab: 0 none, -1 a dot, a number shows the number. |
| `Okay.UI.SetTabBadge(tab, badge, target)` | `Okay.UI.SetTabBadge/3` | step | tab (Number), badge (Number), target (Object) | - | Badge a tab: 0 none, -1 a dot, a number shows the number. |
| `Okay.UI.SetTabEnabled(tab, on)` | `Okay.UI.SetTabEnabled/2` | step | tab (Number), on (Bool) | - | Let a tab be chosen, or grey it out. |
| `Okay.UI.SetTabEnabled(tab, on, target)` | `Okay.UI.SetTabEnabled/3` | step | tab (Number), on (Bool), target (Object) | - | Let a tab be chosen, or grey it out. |
| `Okay.UI.SetTabsClosable(on)` | `Okay.UI.SetTabsClosable/1` | step | on (Bool) | - | Give each tab a close button. |
| `Okay.UI.SetTabsClosable(on, target)` | `Okay.UI.SetTabsClosable/2` | step | on (Bool), target (Object) | - | Give each tab a close button. |
| `Okay.UI.CloseTab(tab)` | `Okay.UI.CloseTab/1` | step | tab (Number) | - | Close a tab. |
| `Okay.UI.CloseTab(tab, target)` | `Okay.UI.CloseTab/2` | step | tab (Number), target (Object) | - | Close a tab. |
| `Okay.UI.SearchText()` | `Okay.UI.SearchText/0` | value | - | Result (Text) | What is typed in a search bar. |
| `Okay.UI.SearchText(target)` | `Okay.UI.SearchText/1` | value | target (Object) | Result (Text) | What is typed in a search bar. |
| `Okay.UI.SetSearchText(query)` | `Okay.UI.SetSearchText/1` | step | query (Text) | - | Type into a search bar. |
| `Okay.UI.SetSearchText(query, target)` | `Okay.UI.SetSearchText/2` | step | query (Text), target (Object) | - | Type into a search bar. |
| `Okay.UI.SearchMatches()` | `Okay.UI.SearchMatches/0` | value | - | Result (Number) | How many entries a search bar's text matches. |
| `Okay.UI.SearchMatches(target)` | `Okay.UI.SearchMatches/1` | value | target (Object) | Result (Number) | How many entries a search bar's text matches. |
| `Okay.UI.SetDate(year, month, day)` | `Okay.UI.SetDate/3` | step | year (Number), month (Number), day (Number) | - | Set a date picker's day. |
| `Okay.UI.SetDate(year, month, day, target)` | `Okay.UI.SetDate/4` | step | year (Number), month (Number), day (Number), target (Object) | - | Set a date picker's day. |
| `Okay.UI.SetTime(hour, minute)` | `Okay.UI.SetTime/2` | step | hour (Number), minute (Number) | - | Set a date picker's time of day. |
| `Okay.UI.SetTime(hour, minute, target)` | `Okay.UI.SetTime/3` | step | hour (Number), minute (Number), target (Object) | - | Set a date picker's time of day. |
| `Okay.UI.DateText()` | `Okay.UI.DateText/0` | value | - | Result (Text) | A date picker's date and time as text. |
| `Okay.UI.DateText(target)` | `Okay.UI.DateText/1` | value | target (Object) | Result (Text) | A date picker's date and time as text. |
| `Okay.UI.ToggleSection(section)` | `Okay.UI.ToggleSection/1` | step | section (Number) | - | Open or close one section of an accordion. |
| `Okay.UI.ToggleSection(section, target)` | `Okay.UI.ToggleSection/2` | step | section (Number), target (Object) | - | Open or close one section of an accordion. |
| `Okay.UI.SectionOpen(section)` | `Okay.UI.SectionOpen/1` | value | section (Number) | Result (Bool) | True while an accordion's section is open. |
| `Okay.UI.SectionOpen(section, target)` | `Okay.UI.SectionOpen/2` | value | section (Number), target (Object) | Result (Bool) | True while an accordion's section is open. |
| `Okay.UI.SelectCrumb(crumb)` | `Okay.UI.SelectCrumb/1` | step | crumb (Number) | - | Go back to one step of a breadcrumb trail. |
| `Okay.UI.SelectCrumb(crumb, target)` | `Okay.UI.SelectCrumb/2` | step | crumb (Number), target (Object) | - | Go back to one step of a breadcrumb trail. |
| `Okay.UI.CrumbPath()` | `Okay.UI.CrumbPath/0` | value | - | Result (Text) | A breadcrumb trail as one text. |
| `Okay.UI.CrumbPath(target)` | `Okay.UI.CrumbPath/1` | value | target (Object) | Result (Text) | A breadcrumb trail as one text. |
| `Okay.UI.Page()` | `Okay.UI.Page/0` | value | - | Result (Number) | The page a pager shows. |
| `Okay.UI.Page(target)` | `Okay.UI.Page/1` | value | target (Object) | Result (Number) | The page a pager shows. |
| `Okay.UI.PageCount()` | `Okay.UI.PageCount/0` | value | - | Result (Number) | How many pages a pager has. |
| `Okay.UI.PageCount(target)` | `Okay.UI.PageCount/1` | value | target (Object) | Result (Number) | How many pages a pager has. |
| `Okay.UI.SetPage(page)` | `Okay.UI.SetPage/1` | step | page (Number) | - | Go to a page. |
| `Okay.UI.SetPage(page, target)` | `Okay.UI.SetPage/2` | step | page (Number), target (Object) | - | Go to a page. |
| `Okay.UI.SetLoading(on)` | `Okay.UI.SetLoading/1` | step | on (Bool) | - | Show a skeleton's loading shimmer, or the content. |
| `Okay.UI.SetLoading(on, target)` | `Okay.UI.SetLoading/2` | step | on (Bool), target (Object) | - | Show a skeleton's loading shimmer, or the content. |
| `Okay.UI.OpenSheet()` | `Okay.UI.OpenSheet/0` | step | - | - | Slide a bottom sheet up. |
| `Okay.UI.OpenSheet(target)` | `Okay.UI.OpenSheet/1` | step | target (Object) | - | Slide a bottom sheet up. |
| `Okay.UI.CloseSheet()` | `Okay.UI.CloseSheet/0` | step | - | - | Slide a bottom sheet down. |
| `Okay.UI.CloseSheet(target)` | `Okay.UI.CloseSheet/1` | step | target (Object) | - | Slide a bottom sheet down. |
| `Okay.UI.SheetIsOpen()` | `Okay.UI.SheetIsOpen/0` | value | - | Result (Bool) | True while a bottom sheet is up. |
| `Okay.UI.SheetIsOpen(target)` | `Okay.UI.SheetIsOpen/1` | value | target (Object) | Result (Bool) | True while a bottom sheet is up. |
| `Okay.UI.KickSpread(amount)` | `Okay.UI.KickSpread/1` | step | amount (Number) | - | Open a crosshair up for a moment (a shot's kick). |
| `Okay.UI.KickSpread(amount, target)` | `Okay.UI.KickSpread/2` | step | amount (Number), target (Object) | - | Open a crosshair up for a moment (a shot's kick). |
| `Okay.UI.SetSpread(spread)` | `Okay.UI.SetSpread/1` | step | spread (Number) | - | Set how far open a crosshair is. |
| `Okay.UI.SetSpread(spread, target)` | `Okay.UI.SetSpread/2` | step | spread (Number), target (Object) | - | Set how far open a crosshair is. |
| `Okay.UI.SetSpreadRecover(speed)` | `Okay.UI.SetSpreadRecover/1` | step | speed (Number) | - | How fast a crosshair closes again. |
| `Okay.UI.SetSpreadRecover(speed, target)` | `Okay.UI.SetSpreadRecover/2` | step | speed (Number), target (Object) | - | How fast a crosshair closes again. |
| `Okay.UI.SetRadial(value)` | `Okay.UI.SetRadial/1` | step | value (Number) | - | Fill a ring progress, 0 to 1. |
| `Okay.UI.SetRadial(value, target)` | `Okay.UI.SetRadial/2` | step | value (Number), target (Object) | - | Fill a ring progress, 0 to 1. |
| `Okay.UI.SetRadialThickness(thickness)` | `Okay.UI.SetRadialThickness/1` | step | thickness (Number) | - | How thick a ring progress is. |
| `Okay.UI.SetRadialThickness(thickness, target)` | `Okay.UI.SetRadialThickness/2` | step | thickness (Number), target (Object) | - | How thick a ring progress is. |
| `Okay.UI.SetRadialStart(degrees)` | `Okay.UI.SetRadialStart/1` | step | degrees (Number) | - | Where a ring progress starts filling, in degrees. |
| `Okay.UI.SetRadialStart(degrees, target)` | `Okay.UI.SetRadialStart/2` | step | degrees (Number), target (Object) | - | Where a ring progress starts filling, in degrees. |
| `Okay.UI.SetRadialSpin(on)` | `Okay.UI.SetRadialSpin/1` | step | on (Bool) | - | Spin a ring progress (a busy sign). |
| `Okay.UI.SetRadialSpin(on, target)` | `Okay.UI.SetRadialSpin/2` | step | on (Bool), target (Object) | - | Spin a ring progress (a busy sign). |
| `Okay.UI.SetRadialClockwise(on)` | `Okay.UI.SetRadialClockwise/1` | step | on (Bool) | - | Fill a ring progress clockwise or the other way. |
| `Okay.UI.SetRadialClockwise(on, target)` | `Okay.UI.SetRadialClockwise/2` | step | on (Bool), target (Object) | - | Fill a ring progress clockwise or the other way. |
| `Okay.UI.SetRadialPercent(on)` | `Okay.UI.SetRadialPercent/1` | step | on (Bool) | - | Show the percent in the middle of a ring progress. |
| `Okay.UI.SetRadialPercent(on, target)` | `Okay.UI.SetRadialPercent/2` | step | on (Bool), target (Object) | - | Show the percent in the middle of a ring progress. |
| `Okay.UI.SetScrollInertia(amount)` | `Okay.UI.SetScrollInertia/1` | step | amount (Number) | - | How long a scroll view keeps gliding after a flick. |
| `Okay.UI.SetScrollInertia(amount, target)` | `Okay.UI.SetScrollInertia/2` | step | amount (Number), target (Object) | - | How long a scroll view keeps gliding after a flick. |
| `Okay.UI.SetScrollElastic(on)` | `Okay.UI.SetScrollElastic/1` | step | on (Bool) | - | Let a scroll view stretch past its ends and spring back. |
| `Okay.UI.SetScrollElastic(on, target)` | `Okay.UI.SetScrollElastic/2` | step | on (Bool), target (Object) | - | Let a scroll view stretch past its ends and spring back. |
| `Okay.UI.SetScrollBar(style)` | `Okay.UI.SetScrollBar/1` | step | style (Number) | - | A scroll view's bar style (a number). |
| `Okay.UI.SetScrollBar(style, target)` | `Okay.UI.SetScrollBar/2` | step | style (Number), target (Object) | - | A scroll view's bar style (a number). |
| `Okay.UI.SetTooltipRich(on)` | `Okay.UI.SetTooltipRich/1` | step | on (Bool) | - | Read a tooltip's text as rich text (colours, bold). |
| `Okay.UI.SetTooltipRich(on, target)` | `Okay.UI.SetTooltipRich/2` | step | on (Bool), target (Object) | - | Read a tooltip's text as rich text (colours, bold). |
| `Okay.UI.SetTooltipOffset(x, y)` | `Okay.UI.SetTooltipOffset/2` | step | x (Number), y (Number) | - | Where a tooltip sits next to the pointer. |
| `Okay.UI.SetTooltipOffset(x, y, target)` | `Okay.UI.SetTooltipOffset/3` | step | x (Number), y (Number), target (Object) | - | Where a tooltip sits next to the pointer. |
| `Okay.UI.SetTooltipDelay(seconds)` | `Okay.UI.SetTooltipDelay/1` | step | seconds (Number) | - | How long the pointer rests before a tooltip shows. |
| `Okay.UI.SetTooltipDelay(seconds, target)` | `Okay.UI.SetTooltipDelay/2` | step | seconds (Number), target (Object) | - | How long the pointer rests before a tooltip shows. |
| `Okay.UI.SetInputMultiline(on)` | `Okay.UI.SetInputMultiline/1` | step | on (Bool) | - | Let a text field take several lines. |
| `Okay.UI.SetInputMultiline(on, target)` | `Okay.UI.SetInputMultiline/2` | step | on (Bool), target (Object) | - | Let a text field take several lines. |
| `Okay.UI.SetInputLimit(count)` | `Okay.UI.SetInputLimit/1` | step | count (Number) | - | The most characters a text field takes. |
| `Okay.UI.SetInputLimit(count, target)` | `Okay.UI.SetInputLimit/2` | step | count (Number), target (Object) | - | The most characters a text field takes. |
| `Okay.UI.SetInputType(type)` | `Okay.UI.SetInputType/1` | step | type (Number) | - | What a text field takes (a number: any text, numbers, a password ...). |
| `Okay.UI.SetInputType(type, target)` | `Okay.UI.SetInputType/2` | step | type (Number), target (Object) | - | What a text field takes (a number: any text, numbers, a password ...). |
| `Okay.UI.ShowToast()` | `Okay.UI.ShowToast/0` | step | - | - | Slide in a toast card on the scene's UIToast. |
| `Okay.UI.ShowToast(title)` | `Okay.UI.ShowToast/1` | step | title (Text) | - | Slide in a toast card on the scene's UIToast. |
| `Okay.UI.ShowToast(title, message)` | `Okay.UI.ShowToast/2` | step | title (Text), message (Text) | - | Slide in a toast card on the scene's UIToast. |
| `Okay.UI.ShowToast(title, message, kind)` | `Okay.UI.ShowToast/3` | step | title (Text), message (Text), kind (Number) | - | Slide in a toast card on the scene's UIToast. |
| `Okay.UI.SetToastDuration()` | `Okay.UI.SetToastDuration/0` | step | - | - | How long a toast stays. |
| `Okay.UI.SetToastDuration(seconds)` | `Okay.UI.SetToastDuration/1` | step | seconds (Number) | - | How long a toast stays. |
| `Okay.UI.SetToastCorner()` | `Okay.UI.SetToastCorner/0` | step | - | - | Which screen corner toasts come in at (a number, 0 to 4). |
| `Okay.UI.SetToastCorner(corner)` | `Okay.UI.SetToastCorner/1` | step | corner (Number) | - | Which screen corner toasts come in at (a number, 0 to 4). |
| `Okay.UI.SetToastMax()` | `Okay.UI.SetToastMax/0` | step | - | - | The most toasts shown at once. |
| `Okay.UI.SetToastMax(count)` | `Okay.UI.SetToastMax/1` | step | count (Number) | - | The most toasts shown at once. |
| `Okay.UI.ToastCount()` | `Okay.UI.ToastCount/0` | value | - | Result (Number) | How many toasts are showing. |
| `Okay.UI.OpenModal()` | `Okay.UI.OpenModal/0` | step | - | - | Open the scene's UIModal. |
| `Okay.UI.CloseModal()` | `Okay.UI.CloseModal/0` | step | - | - | Close the scene's UIModal. |
| `Okay.UI.SetModalCard()` | `Okay.UI.SetModalCard/0` | step | - | - | Draw the modal as a card (or plain). |
| `Okay.UI.SetModalCard(on)` | `Okay.UI.SetModalCard/1` | step | on (Bool) | - | Draw the modal as a card (or plain). |
| `Okay.UI.SetModalTitle()` | `Okay.UI.SetModalTitle/0` | step | - | - | The modal's title. |
| `Okay.UI.SetModalTitle(title)` | `Okay.UI.SetModalTitle/1` | step | title (Text) | - | The modal's title. |
| `Okay.UI.SetModalMessage()` | `Okay.UI.SetModalMessage/0` | step | - | - | The modal's message. |
| `Okay.UI.SetModalMessage(message)` | `Okay.UI.SetModalMessage/1` | step | message (Text) | - | The modal's message. |
| `Okay.UI.SetModalConfirm()` | `Okay.UI.SetModalConfirm/0` | step | - | - | The modal's confirm button label. |
| `Okay.UI.SetModalConfirm(label)` | `Okay.UI.SetModalConfirm/1` | step | label (Text) | - | The modal's confirm button label. |
| `Okay.UI.SetModalCancel()` | `Okay.UI.SetModalCancel/0` | step | - | - | The modal's cancel button label. |
| `Okay.UI.SetModalCancel(label)` | `Okay.UI.SetModalCancel/1` | step | label (Text) | - | The modal's cancel button label. |
| `Okay.UI.DialogueOpen()` | `Okay.UI.DialogueOpen/0` | value | - | Result (Bool) | True while the scene's dialogue box shows a line. |
| `Okay.UI.DamageNumber(text, x, y)` | `Okay.UI.DamageNumber/3` | step | text (Text), x (Number), y (Number) | - | A rising number at a screen point on the scene's UIDamageNumbers (kind: crit, heal, miss or info). |
| `Okay.UI.DamageNumber(text, x, y, kind)` | `Okay.UI.DamageNumber/4` | step | text (Text), x (Number), y (Number), kind (Text) | - | A rising number at a screen point on the scene's UIDamageNumbers (kind: crit, heal, miss or info). |

## Okay.Camera



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Camera.Main()` | `Okay.Camera.Main/0` | value | - | Result (Object) | The camera the game is seen through. |
| `Okay.Camera.SetMain()` | `Okay.Camera.SetMain/0` | step | - | - | See the game through this object's camera. |
| `Okay.Camera.SetMain(target)` | `Okay.Camera.SetMain/1` | step | target (Object) | - | See the game through this object's camera. |
| `Okay.Camera.Follow(subject)` | `Okay.Camera.Follow/1` | step | subject (Object) | - | Make a camera follow an object (none stops it). Larger smoothing follows more tightly. |
| `Okay.Camera.Follow(subject, smoothing)` | `Okay.Camera.Follow/2` | step | subject (Object), smoothing (Number) | - | Make a camera follow an object (none stops it). Larger smoothing follows more tightly. |
| `Okay.Camera.Follow(subject, smoothing, target)` | `Okay.Camera.Follow/3` | step | subject (Object), smoothing (Number), target (Object) | - | Make a camera follow an object (none stops it). Larger smoothing follows more tightly. |
| `Okay.Camera.Fov()` | `Okay.Camera.Fov/0` | value | - | Result (Number) | The camera's field of view in degrees. |
| `Okay.Camera.Fov(target)` | `Okay.Camera.Fov/1` | value | target (Object) | Result (Number) | The camera's field of view in degrees. |
| `Okay.Camera.SetFov(degrees)` | `Okay.Camera.SetFov/1` | step | degrees (Number) | - | Set the camera's field of view in degrees. |
| `Okay.Camera.SetFov(degrees, target)` | `Okay.Camera.SetFov/2` | step | degrees (Number), target (Object) | - | Set the camera's field of view in degrees. |
| `Okay.Camera.SetZoom(size)` | `Okay.Camera.SetZoom/1` | step | size (Number) | - | A flat (orthographic) camera's half height in world units. |
| `Okay.Camera.SetZoom(size, target)` | `Okay.Camera.SetZoom/2` | step | size (Number), target (Object) | - | A flat (orthographic) camera's half height in world units. |
| `Okay.Camera.ScreenToWorld(screen)` | `Okay.Camera.ScreenToWorld/1` | value | screen (Vector3) | Result (Vector3) | The world point under a window pixel, depth units in front of the camera. |
| `Okay.Camera.ScreenToWorld(screen, depth)` | `Okay.Camera.ScreenToWorld/2` | value | screen (Vector3), depth (Number) | Result (Vector3) | The world point under a window pixel, depth units in front of the camera. |
| `Okay.Camera.ScreenToWorld(screen, depth, target)` | `Okay.Camera.ScreenToWorld/3` | value | screen (Vector3), depth (Number), target (Object) | Result (Vector3) | The world point under a window pixel, depth units in front of the camera. |
| `Okay.Camera.WorldToScreen(point)` | `Okay.Camera.WorldToScreen/1` | value | point (Vector3) | Result (Vector3) | The window pixel a world point is drawn at (Z is the depth; negative = behind). |
| `Okay.Camera.WorldToScreen(point, target)` | `Okay.Camera.WorldToScreen/2` | value | point (Vector3), target (Object) | Result (Vector3) | The window pixel a world point is drawn at (Z is the depth; negative = behind). |
| `Okay.Camera.Shake(strength, seconds)` | `Okay.Camera.Shake/2` | step | strength (Number), seconds (Number) | - | Shake a camera: strength 0 to 1, settling over the given seconds. |
| `Okay.Camera.Shake(strength, seconds, target)` | `Okay.Camera.Shake/3` | step | strength (Number), seconds (Number), target (Object) | - | Shake a camera: strength 0 to 1, settling over the given seconds. |

## Okay.Net



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Net.Host()` | `Okay.Net.Host/0` | step | - | Result (Bool) | Start a game others can join (0 = the default port). |
| `Okay.Net.Host(port)` | `Okay.Net.Host/1` | step | port (Number) | Result (Bool) | Start a game others can join (0 = the default port). |
| `Okay.Net.Join(address)` | `Okay.Net.Join/1` | step | address (Text) | Result (Bool) | Join a game at an address ("192.168.1.5" or "host:port"). |
| `Okay.Net.Leave()` | `Okay.Net.Leave/0` | step | - | - | Leave or stop the game. |
| `Okay.Net.IsHost()` | `Okay.Net.IsHost/0` | value | - | Result (Bool) | True on the machine that hosts the game. |
| `Okay.Net.Connected()` | `Okay.Net.Connected/0` | value | - | Result (Bool) | True while in a game. |
| `Okay.Net.MyId()` | `Okay.Net.MyId/0` | value | - | Result (Number) | This player's number in the game. |
| `Okay.Net.PlayerCount()` | `Okay.Net.PlayerCount/0` | value | - | Result (Number) | How many players are in the game. |
| `Okay.Net.Send(event)` | `Okay.Net.Send/1` | step | event (Text) | Result (Bool) | Send a message to every other player. |
| `Okay.Net.Send(event, payload)` | `Okay.Net.Send/2` | step | event (Text), payload (Any) | Result (Bool) | Send a message to every other player. |
| `Okay.Net.SendTo(player, event)` | `Okay.Net.SendTo/2` | step | player (Number), event (Text) | Result (Bool) | Send a message to one player. |
| `Okay.Net.SendTo(player, event, payload)` | `Okay.Net.SendTo/3` | step | player (Number), event (Text), payload (Any) | Result (Bool) | Send a message to one player. |
| `Okay.Net.Listen(event, handler)` | `Okay.Net.Listen/2` | step | event (Text), handler (Text) | Result (Number) | Run a function of the target's scripts, handler(payload, from), when a message with this name arrives. |
| `Okay.Net.Listen(event, handler, target)` | `Okay.Net.Listen/3` | step | event (Text), handler (Text), target (Object) | Result (Number) | Run a function of the target's scripts, handler(payload, from), when a message with this name arrives. |
| `Okay.Net.CallEverywhere(function)` | `Okay.Net.CallEverywhere/1` | step | function (Text) | Result (Bool) | Run a function of the object with the same path on every player's machine, this one included. |
| `Okay.Net.CallEverywhere(function, payload)` | `Okay.Net.CallEverywhere/2` | step | function (Text), payload (Any) | Result (Bool) | Run a function of the object with the same path on every player's machine, this one included. |
| `Okay.Net.CallEverywhere(function, payload, target)` | `Okay.Net.CallEverywhere/3` | step | function (Text), payload (Any), target (Object) | Result (Bool) | Run a function of the object with the same path on every player's machine, this one included. |
| `Okay.Net.SetShared(key, value)` | `Okay.Net.SetShared/2` | step | key (Text), value (Text) | - | A value every player sees (the host's word wins). |
| `Okay.Net.Shared(key)` | `Okay.Net.Shared/1` | value | key (Text) | Result (Text) | A value shared with set_shared. |
| `Okay.Net.Spawn(prefab)` | `Okay.Net.Spawn/1` | step | prefab (Text) | Result (Object) | Make a networked object every player gets. |
| `Okay.Net.Spawn(prefab, position)` | `Okay.Net.Spawn/2` | step | prefab (Text), position (Vector3) | Result (Object) | Make a networked object every player gets. |
| `Okay.Net.Ping()` | `Okay.Net.Ping/0` | value | - | Result (Number) | Round trip to the host in milliseconds. |

## Okay.Timer



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Timer.After(seconds, handler)` | `Okay.Timer.After/2` | step | seconds (Number), handler (Text) | Result (Number) | Run a function of the target's scripts once, after some seconds. Gives a timer number. |
| `Okay.Timer.After(seconds, handler, target)` | `Okay.Timer.After/3` | step | seconds (Number), handler (Text), target (Object) | Result (Number) | Run a function of the target's scripts once, after some seconds. Gives a timer number. |
| `Okay.Timer.Every(seconds, handler)` | `Okay.Timer.Every/2` | step | seconds (Number), handler (Text) | Result (Number) | Run a function of the target's scripts every few seconds. Gives a timer number. |
| `Okay.Timer.Every(seconds, handler, target)` | `Okay.Timer.Every/3` | step | seconds (Number), handler (Text), target (Object) | Result (Number) | Run a function of the target's scripts every few seconds. Gives a timer number. |
| `Okay.Timer.Cancel(timer)` | `Okay.Timer.Cancel/1` | step | timer (Number) | Result (Bool) | Stop a timer. False when it had already finished. |
| `Okay.Timer.Remaining(timer)` | `Okay.Timer.Remaining/1` | value | timer (Number) | Result (Number) | Seconds until a timer runs next (-1 when it is gone). |

## Okay.Events



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Events.Send(event)` | `Okay.Events.Send/1` | step | event (Text) | Result (Number) | Run the function named event(payload) on every script and visual script of one object. Gives how many ran it. |
| `Okay.Events.Send(event, payload)` | `Okay.Events.Send/2` | step | event (Text), payload (Any) | Result (Number) | Run the function named event(payload) on every script and visual script of one object. Gives how many ran it. |
| `Okay.Events.Send(event, payload, target)` | `Okay.Events.Send/3` | step | event (Text), payload (Any), target (Object) | Result (Number) | Run the function named event(payload) on every script and visual script of one object. Gives how many ran it. |
| `Okay.Events.SendAll(event)` | `Okay.Events.SendAll/1` | step | event (Text) | Result (Number) | Run event(payload) on every object in the scene that has it. |
| `Okay.Events.SendAll(event, payload)` | `Okay.Events.SendAll/2` | step | event (Text), payload (Any) | Result (Number) | Run event(payload) on every object in the scene that has it. |
| `Okay.Events.Listen(event, handler)` | `Okay.Events.Listen/2` | step | event (Text), handler (Text) | - | Run handler(payload) of the target's scripts whenever anyone announces this event. |
| `Okay.Events.Listen(event, handler, target)` | `Okay.Events.Listen/3` | step | event (Text), handler (Text), target (Object) | - | Run handler(payload) of the target's scripts whenever anyone announces this event. |
| `Okay.Events.Ignore(event, handler)` | `Okay.Events.Ignore/2` | step | event (Text), handler (Text) | - | Stop listening. |
| `Okay.Events.Ignore(event, handler, target)` | `Okay.Events.Ignore/3` | step | event (Text), handler (Text), target (Object) | - | Stop listening. |
| `Okay.Events.Announce(event)` | `Okay.Events.Announce/1` | step | event (Text) | Result (Number) | Tell every listener of this event. Gives how many heard it. |
| `Okay.Events.Announce(event, payload)` | `Okay.Events.Announce/2` | step | event (Text), payload (Any) | Result (Number) | Tell every listener of this event. Gives how many heard it. |

## Okay.Store



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Store.Set(key, value)` | `Okay.Store.Set/2` | step | key (Text), value (Any) | - | Keep a value under a key for this scene. |
| `Okay.Store.Get(key)` | `Okay.Store.Get/1` | value | key (Text) | Result (Any) | A value kept for this scene, or the fallback. |
| `Okay.Store.Get(key, fallback)` | `Okay.Store.Get/2` | value | key (Text), fallback (Any) | Result (Any) | A value kept for this scene, or the fallback. |
| `Okay.Store.Has(key)` | `Okay.Store.Has/1` | value | key (Text) | Result (Bool) | True when this scene keeps a value under the key. |
| `Okay.Store.Erase(key)` | `Okay.Store.Erase/1` | step | key (Text) | - | Forget a scene value. |
| `Okay.Store.SetGlobal(key, value)` | `Okay.Store.SetGlobal/2` | step | key (Text), value (Any) | - | Keep a value for the whole program (it stays across scene loads). |
| `Okay.Store.GetGlobal(key)` | `Okay.Store.GetGlobal/1` | value | key (Text) | Result (Any) | A program-wide value, or the fallback. |
| `Okay.Store.GetGlobal(key, fallback)` | `Okay.Store.GetGlobal/2` | value | key (Text), fallback (Any) | Result (Any) | A program-wide value, or the fallback. |
| `Okay.Store.HasGlobal(key)` | `Okay.Store.HasGlobal/1` | value | key (Text) | Result (Bool) | True when the program keeps a value under the key. |

## Okay.Scripts



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Scripts.Call(function)` | `Okay.Scripts.Call/1` | step | function (Text) | Result (Any) | Call a public function of the target's script, whatever language it is written in, and give its answer. |
| `Okay.Scripts.Call(function, argument)` | `Okay.Scripts.Call/2` | step | function (Text), argument (Any) | Result (Any) | Call a public function of the target's script, whatever language it is written in, and give its answer. |
| `Okay.Scripts.Call(function, argument, target)` | `Okay.Scripts.Call/3` | step | function (Text), argument (Any), target (Object) | Result (Any) | Call a public function of the target's script, whatever language it is written in, and give its answer. |
| `Okay.Scripts.Has(function)` | `Okay.Scripts.Has/1` | value | function (Text) | Result (Bool) | True when one of the target's scripts has this function. |
| `Okay.Scripts.Has(function, target)` | `Okay.Scripts.Has/2` | value | function (Text), target (Object) | Result (Bool) | True when one of the target's scripts has this function. |
| `Okay.Scripts.Get(name)` | `Okay.Scripts.Get/1` | value | name (Text) | Result (Any) | A setting (public variable) of the target's script. |
| `Okay.Scripts.Get(name, target)` | `Okay.Scripts.Get/2` | value | name (Text), target (Object) | Result (Any) | A setting (public variable) of the target's script. |
| `Okay.Scripts.Set(name, value)` | `Okay.Scripts.Set/2` | step | name (Text), value (Any) | - | Change a setting (public variable) of the target's script. |
| `Okay.Scripts.Set(name, value, target)` | `Okay.Scripts.Set/3` | step | name (Text), value (Any), target (Object) | - | Change a setting (public variable) of the target's script. |

## Okay.Scenes



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Scenes.Name()` | `Okay.Scenes.Name/0` | value | - | Result (Text) | This scene's name. |
| `Okay.Scenes.Load(path)` | `Okay.Scenes.Load/1` | step | path (Text) | - | Replace this scene with a .okayscene file at the end of the frame. |
| `Okay.Scenes.LoadOverTime(path)` | `Okay.Scenes.LoadOverTime/1` | step | path (Text) | Result (Number) | Replace this scene over several frames (a loading screen keeps running); handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.LoadOverTime(path, handler)` | `Okay.Scenes.LoadOverTime/2` | step | path (Text), handler (Text) | Result (Number) | Replace this scene over several frames (a loading screen keeps running); handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.LoadOverTime(path, handler, target)` | `Okay.Scenes.LoadOverTime/3` | step | path (Text), handler (Text), target (Object) | Result (Number) | Replace this scene over several frames (a loading screen keeps running); handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.Add(path)` | `Okay.Scenes.Add/1` | step | path (Text) | Result (Number) | Add a scene's objects to this one over several frames, moved by an offset; handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.Add(path, offset)` | `Okay.Scenes.Add/2` | step | path (Text), offset (Vector3) | Result (Number) | Add a scene's objects to this one over several frames, moved by an offset; handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.Add(path, offset, handler)` | `Okay.Scenes.Add/3` | step | path (Text), offset (Vector3), handler (Text) | Result (Number) | Add a scene's objects to this one over several frames, moved by an offset; handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.Add(path, offset, handler, target)` | `Okay.Scenes.Add/4` | step | path (Text), offset (Vector3), handler (Text), target (Object) | Result (Number) | Add a scene's objects to this one over several frames, moved by an offset; handler(ok) runs when done. Gives a load number. |
| `Okay.Scenes.Unload(load)` | `Okay.Scenes.Unload/1` | step | load (Number) | Result (Bool) | Remove what an added scene brought in. |
| `Okay.Scenes.Progress(load)` | `Okay.Scenes.Progress/1` | value | load (Number) | Result (Number) | How far a load is, 0 to 1. |
| `Okay.Scenes.IsLoaded(load)` | `Okay.Scenes.IsLoaded/1` | value | load (Number) | Result (Bool) | True once a load has finished. |
| `Okay.Scenes.ObjectCount()` | `Okay.Scenes.ObjectCount/0` | value | - | Result (Number) | How many objects the scene has. |

## Okay.Save



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Save.Save()` | `Okay.Save.Save/0` | step | - | Result (Bool) | Save the whole game to a slot, with a label for a load menu. |
| `Okay.Save.Save(slot)` | `Okay.Save.Save/1` | step | slot (Text) | Result (Bool) | Save the whole game to a slot, with a label for a load menu. |
| `Okay.Save.Save(slot, label)` | `Okay.Save.Save/2` | step | slot (Text), label (Text) | Result (Bool) | Save the whole game to a slot, with a label for a load menu. |
| `Okay.Save.Load()` | `Okay.Save.Load/0` | step | - | Result (Bool) | Load a slot at the end of this frame. False when there is no save there. |
| `Okay.Save.Load(slot)` | `Okay.Save.Load/1` | step | slot (Text) | Result (Bool) | Load a slot at the end of this frame. False when there is no save there. |
| `Okay.Save.Exists()` | `Okay.Save.Exists/0` | value | - | Result (Bool) | True when the slot has a save. |
| `Okay.Save.Exists(slot)` | `Okay.Save.Exists/1` | value | slot (Text) | Result (Bool) | True when the slot has a save. |
| `Okay.Save.Erase()` | `Okay.Save.Erase/0` | step | - | Result (Bool) | Delete the save in a slot. |
| `Okay.Save.Erase(slot)` | `Okay.Save.Erase/1` | step | slot (Text) | Result (Bool) | Delete the save in a slot. |
| `Okay.Save.Label()` | `Okay.Save.Label/0` | value | - | Result (Text) | The label a slot was saved with. |
| `Okay.Save.Label(slot)` | `Okay.Save.Label/1` | value | slot (Text) | Result (Text) | The label a slot was saved with. |
| `Okay.Save.PlayTime()` | `Okay.Save.PlayTime/0` | value | - | Result (Number) | Seconds played, counting the loaded save. |
| `Okay.Save.SetSetting(key, value)` | `Okay.Save.SetSetting/2` | step | key (Text), value (Any) | - | Keep a small setting on this machine (volume, best score). Kept on disk with write_settings. |
| `Okay.Save.Setting(key)` | `Okay.Save.Setting/1` | value | key (Text) | Result (Any) | A kept setting, or the fallback. |
| `Okay.Save.Setting(key, fallback)` | `Okay.Save.Setting/2` | value | key (Text), fallback (Any) | Result (Any) | A kept setting, or the fallback. |
| `Okay.Save.WriteSettings()` | `Okay.Save.WriteSettings/0` | step | - | Result (Bool) | Write the settings to disk now. |

## Okay.Inventory



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Inventory.Add(item)` | `Okay.Inventory.Add/1` | step | item (Text) | Result (Bool) | Put items in the object's Inventory. False when they do not all fit. |
| `Okay.Inventory.Add(item, count)` | `Okay.Inventory.Add/2` | step | item (Text), count (Number) | Result (Bool) | Put items in the object's Inventory. False when they do not all fit. |
| `Okay.Inventory.Add(item, count, target)` | `Okay.Inventory.Add/3` | step | item (Text), count (Number), target (Object) | Result (Bool) | Put items in the object's Inventory. False when they do not all fit. |
| `Okay.Inventory.Take(item)` | `Okay.Inventory.Take/1` | step | item (Text) | Result (Bool) | Take items out of the object's Inventory (on it or its root); the item may be an id or a name. False (and nothing taken) when there are not enough. |
| `Okay.Inventory.Take(item, count)` | `Okay.Inventory.Take/2` | step | item (Text), count (Number) | Result (Bool) | Take items out of the object's Inventory (on it or its root); the item may be an id or a name. False (and nothing taken) when there are not enough. |
| `Okay.Inventory.Take(item, count, target)` | `Okay.Inventory.Take/3` | step | item (Text), count (Number), target (Object) | Result (Bool) | Take items out of the object's Inventory (on it or its root); the item may be an id or a name. False (and nothing taken) when there are not enough. |
| `Okay.Inventory.Count(item)` | `Okay.Inventory.Count/1` | value | item (Text) | Result (Number) | How many of an item the Inventory holds (on the object or its root); the item may be an id or a name. |
| `Okay.Inventory.Count(item, target)` | `Okay.Inventory.Count/2` | value | item (Text), target (Object) | Result (Number) | How many of an item the Inventory holds (on the object or its root); the item may be an id or a name. |
| `Okay.Inventory.IsFull()` | `Okay.Inventory.IsFull/0` | value | - | Result (Bool) | True when every slot is used. |
| `Okay.Inventory.IsFull(target)` | `Okay.Inventory.IsFull/1` | value | target (Object) | Result (Bool) | True when every slot is used. |
| `Okay.Inventory.EmptyOut()` | `Okay.Inventory.EmptyOut/0` | step | - | - | Remove everything from the Inventory (on the object or its root). |
| `Okay.Inventory.EmptyOut(target)` | `Okay.Inventory.EmptyOut/1` | step | target (Object) | - | Remove everything from the Inventory (on the object or its root). |
| `Okay.Inventory.Craft(output)` | `Okay.Inventory.Craft/1` | step | output (Text) | Result (Bool) | Craft a recipe of the object's Crafting component from its Inventory (fewer than 1 time crafts once); the output may be an id or a name. |
| `Okay.Inventory.Craft(output, times)` | `Okay.Inventory.Craft/2` | step | output (Text), times (Number) | Result (Bool) | Craft a recipe of the object's Crafting component from its Inventory (fewer than 1 time crafts once); the output may be an id or a name. |
| `Okay.Inventory.Craft(output, times, target)` | `Okay.Inventory.Craft/3` | step | output (Text), times (Number), target (Object) | Result (Bool) | Craft a recipe of the object's Crafting component from its Inventory (fewer than 1 time crafts once); the output may be an id or a name. |
| `Okay.Inventory.CanCraft(output)` | `Okay.Inventory.CanCraft/1` | value | output (Text) | Result (Bool) | True when the Inventory has what the recipe needs; the output may be an id or a name. |
| `Okay.Inventory.CanCraft(output, target)` | `Okay.Inventory.CanCraft/2` | value | output (Text), target (Object) | Result (Bool) | True when the Inventory has what the recipe needs; the output may be an id or a name. |
| `Okay.Inventory.Has(item)` | `Okay.Inventory.Has/1` | value | item (Text) | Result (Bool) | True when the Inventory holds at least this many of the item. |
| `Okay.Inventory.Has(item, count)` | `Okay.Inventory.Has/2` | value | item (Text), count (Number) | Result (Bool) | True when the Inventory holds at least this many of the item. |
| `Okay.Inventory.Has(item, count, target)` | `Okay.Inventory.Has/3` | value | item (Text), count (Number), target (Object) | Result (Bool) | True when the Inventory holds at least this many of the item. |
| `Okay.Inventory.Slot(index)` | `Okay.Inventory.Slot/1` | value | index (Number) | Result (Any) | One slot of the Inventory as [item, count]: ["", 0] for an empty slot, a slot past the end, or an object without an Inventory. |
| `Okay.Inventory.Slot(index, target)` | `Okay.Inventory.Slot/2` | value | index (Number), target (Object) | Result (Any) | One slot of the Inventory as [item, count]: ["", 0] for an empty slot, a slot past the end, or an object without an Inventory. |
| `Okay.Inventory.SetSlot(index, item)` | `Okay.Inventory.SetSlot/2` | step | index (Number), item (Text) | Result (Bool) | Put a stack straight into one slot (an empty item or a count of 0 empties it), capped at the item's stack size. False for a slot past the Inventory's capacity. |
| `Okay.Inventory.SetSlot(index, item, count)` | `Okay.Inventory.SetSlot/3` | step | index (Number), item (Text), count (Number) | Result (Bool) | Put a stack straight into one slot (an empty item or a count of 0 empties it), capped at the item's stack size. False for a slot past the Inventory's capacity. |
| `Okay.Inventory.SetSlot(index, item, count, target)` | `Okay.Inventory.SetSlot/4` | step | index (Number), item (Text), count (Number), target (Object) | Result (Bool) | Put a stack straight into one slot (an empty item or a count of 0 empties it), capped at the item's stack size. False for a slot past the Inventory's capacity. |
| `Okay.Inventory.Capacity()` | `Okay.Inventory.Capacity/0` | value | - | Result (Number) | How many stacks the Inventory has room for (0 = no limit). |
| `Okay.Inventory.Capacity(target)` | `Okay.Inventory.Capacity/1` | value | target (Object) | Result (Number) | How many stacks the Inventory has room for (0 = no limit). |
| `Okay.Inventory.SelectSlot(index)` | `Okay.Inventory.SelectSlot/1` | step | index (Number) | - | Choose the hotbar slot of the object's Inventory UI (a slot past the hotbar is left alone). |
| `Okay.Inventory.SelectSlot(index, target)` | `Okay.Inventory.SelectSlot/2` | step | index (Number), target (Object) | - | Choose the hotbar slot of the object's Inventory UI (a slot past the hotbar is left alone). |
| `Okay.Inventory.MoveStack(from, to)` | `Okay.Inventory.MoveStack/2` | step | from (Number), to (Number) | Result (Bool) | Move items from one slot to another inside the Inventory (0 = the whole stack); stacks merge or swap. False when nothing could move. |
| `Okay.Inventory.MoveStack(from, to, count)` | `Okay.Inventory.MoveStack/3` | step | from (Number), to (Number), count (Number) | Result (Bool) | Move items from one slot to another inside the Inventory (0 = the whole stack); stacks merge or swap. False when nothing could move. |
| `Okay.Inventory.MoveStack(from, to, count, target)` | `Okay.Inventory.MoveStack/4` | step | from (Number), to (Number), count (Number), target (Object) | Result (Bool) | Move items from one slot to another inside the Inventory (0 = the whole stack); stacks merge or swap. False when nothing could move. |
| `Okay.Inventory.Give(receiver, item)` | `Okay.Inventory.Give/2` | step | receiver (Object), item (Text) | Result (Number) | Move items from the object's Inventory into the receiver's, stack by stack, keeping each stack's own data. Gives how many moved. |
| `Okay.Inventory.Give(receiver, item, count)` | `Okay.Inventory.Give/3` | step | receiver (Object), item (Text), count (Number) | Result (Number) | Move items from the object's Inventory into the receiver's, stack by stack, keeping each stack's own data. Gives how many moved. |
| `Okay.Inventory.Give(receiver, item, count, target)` | `Okay.Inventory.Give/4` | step | receiver (Object), item (Text), count (Number), target (Object) | Result (Number) | Move items from the object's Inventory into the receiver's, stack by stack, keeping each stack's own data. Gives how many moved. |
| `Okay.Inventory.Equip(slot, item)` | `Okay.Inventory.Equip/2` | step | slot (Text), item (Text) | Result (Bool) | Wear an item from the Inventory in a named Equipment slot ("Head"); what was worn there goes back into the bag. False when the item is not in the bag or does not fit the slot. |
| `Okay.Inventory.Equip(slot, item, target)` | `Okay.Inventory.Equip/3` | step | slot (Text), item (Text), target (Object) | Result (Bool) | Wear an item from the Inventory in a named Equipment slot ("Head"); what was worn there goes back into the bag. False when the item is not in the bag or does not fit the slot. |
| `Okay.Inventory.Unequip(slot)` | `Okay.Inventory.Unequip/1` | step | slot (Text) | Result (Bool) | Put what a named Equipment slot wears back into the Inventory. False when the slot is empty or the bag is full. |
| `Okay.Inventory.Unequip(slot, target)` | `Okay.Inventory.Unequip/2` | step | slot (Text), target (Object) | Result (Bool) | Put what a named Equipment slot wears back into the Inventory. False when the slot is empty or the bag is full. |
| `Okay.Inventory.Equipped(slot)` | `Okay.Inventory.Equipped/1` | value | slot (Text) | Result (Text) | The item a named Equipment slot wears ("" for none). |
| `Okay.Inventory.Equipped(slot, target)` | `Okay.Inventory.Equipped/2` | value | slot (Text), target (Object) | Result (Text) | The item a named Equipment slot wears ("" for none). |
| `Okay.Inventory.Drop(item)` | `Okay.Inventory.Drop/1` | step | item (Text) | Result (Number) | Drop items from the Inventory onto the ground in front of the object, as pickups. Gives how many were dropped. |
| `Okay.Inventory.Drop(item, count)` | `Okay.Inventory.Drop/2` | step | item (Text), count (Number) | Result (Number) | Drop items from the Inventory onto the ground in front of the object, as pickups. Gives how many were dropped. |
| `Okay.Inventory.Drop(item, count, target)` | `Okay.Inventory.Drop/3` | step | item (Text), count (Number), target (Object) | Result (Number) | Drop items from the Inventory onto the ground in front of the object, as pickups. Gives how many were dropped. |
| `Okay.Inventory.AddSome(item)` | `Okay.Inventory.AddSome/1` | step | item (Text) | Result (Number) | Put as many of the items as fit in the object's Inventory (on it or its root); the item may be an id or a name. Gives how many did not fit (all of them when there is no Inventory). |
| `Okay.Inventory.AddSome(item, count)` | `Okay.Inventory.AddSome/2` | step | item (Text), count (Number) | Result (Number) | Put as many of the items as fit in the object's Inventory (on it or its root); the item may be an id or a name. Gives how many did not fit (all of them when there is no Inventory). |
| `Okay.Inventory.AddSome(item, count, target)` | `Okay.Inventory.AddSome/3` | step | item (Text), count (Number), target (Object) | Result (Number) | Put as many of the items as fit in the object's Inventory (on it or its root); the item may be an id or a name. Gives how many did not fit (all of them when there is no Inventory). |
| `Okay.Inventory.SelectedItem()` | `Okay.Inventory.SelectedItem/0` | value | - | Result (Text) | The item in the selected hotbar slot of the object's Inventory UI ("" for an empty slot). |
| `Okay.Inventory.SelectedItem(target)` | `Okay.Inventory.SelectedItem/1` | value | target (Object) | Result (Text) | The item in the selected hotbar slot of the object's Inventory UI ("" for an empty slot). |
| `Okay.Inventory.GridAdd(item)` | `Okay.Inventory.GridAdd/1` | step | item (Text) | Result (Bool) | Put items in the object's Grid Inventory, all or nothing (turned when that is the only way they fit); fewer than 1 adds one. |
| `Okay.Inventory.GridAdd(item, count)` | `Okay.Inventory.GridAdd/2` | step | item (Text), count (Number) | Result (Bool) | Put items in the object's Grid Inventory, all or nothing (turned when that is the only way they fit); fewer than 1 adds one. |
| `Okay.Inventory.GridAdd(item, count, target)` | `Okay.Inventory.GridAdd/3` | step | item (Text), count (Number), target (Object) | Result (Bool) | Put items in the object's Grid Inventory, all or nothing (turned when that is the only way they fit); fewer than 1 adds one. |
| `Okay.Inventory.GridFits(item)` | `Okay.Inventory.GridFits/1` | value | item (Text) | Result (Bool) | True when one more of the item has room in the Grid Inventory (either way round) and its weight is allowed. |
| `Okay.Inventory.GridFits(item, target)` | `Okay.Inventory.GridFits/2` | value | item (Text), target (Object) | Result (Bool) | True when one more of the item has room in the Grid Inventory (either way round) and its weight is allowed. |
| `Okay.Inventory.GridWeight()` | `Okay.Inventory.GridWeight/0` | value | - | Result (Number) | What everything in the Grid Inventory weighs together. |
| `Okay.Inventory.GridWeight(target)` | `Okay.Inventory.GridWeight/1` | value | target (Object) | Result (Number) | What everything in the Grid Inventory weighs together. |
| `Okay.Inventory.SetBuilding(on)` | `Okay.Inventory.SetBuilding/1` | step | on (Bool) | - | Switch the object's BuildMode on or off. |
| `Okay.Inventory.SetBuilding(on, target)` | `Okay.Inventory.SetBuilding/2` | step | on (Bool), target (Object) | - | Switch the object's BuildMode on or off. |
| `Okay.Inventory.IsBuilding()` | `Okay.Inventory.IsBuilding/0` | value | - | Result (Bool) | True while BuildMode is on. |
| `Okay.Inventory.IsBuilding(target)` | `Okay.Inventory.IsBuilding/1` | value | target (Object) | Result (Bool) | True while BuildMode is on. |
| `Okay.Inventory.AddBuildPiece(name, prefab)` | `Okay.Inventory.AddBuildPiece/2` | step | name (Text), prefab (Text) | Result (Number) | Add a prefab to BuildMode's palette. Gives its slot. |
| `Okay.Inventory.AddBuildPiece(name, prefab, target)` | `Okay.Inventory.AddBuildPiece/3` | step | name (Text), prefab (Text), target (Object) | Result (Number) | Add a prefab to BuildMode's palette. Gives its slot. |
| `Okay.Inventory.ChooseBuildPiece(slot)` | `Okay.Inventory.ChooseBuildPiece/1` | step | slot (Number) | - | Choose which palette piece BuildMode places. |
| `Okay.Inventory.ChooseBuildPiece(slot, target)` | `Okay.Inventory.ChooseBuildPiece/2` | step | slot (Number), target (Object) | - | Choose which palette piece BuildMode places. |
| `Okay.Inventory.BuildAt(origin, direction)` | `Okay.Inventory.BuildAt/2` | step | origin (Vector3), direction (Vector3) | Result (Object) | Place the chosen piece where a ray from origin along direction lands. |
| `Okay.Inventory.BuildAt(origin, direction, target)` | `Okay.Inventory.BuildAt/3` | step | origin (Vector3), direction (Vector3), target (Object) | Result (Object) | Place the chosen piece where a ray from origin along direction lands. |
| `Okay.Inventory.ItemInfo(item)` | `Okay.Inventory.ItemInfo/1` | value | item (Text) | Result (Any) | A field of an item's definition: name, description, icon, category, weight, stack, rarity, equip, use, prefab, width, height, or a custom value by its key. "" for an item nobody defined. |
| `Okay.Inventory.ItemInfo(item, field)` | `Okay.Inventory.ItemInfo/2` | value | item (Text), field (Text) | Result (Any) | A field of an item's definition: name, description, icon, category, weight, stack, rarity, equip, use, prefab, width, height, or a custom value by its key. "" for an item nobody defined. |
| `Okay.Inventory.SpawnPickup(item)` | `Okay.Inventory.SpawnPickup/1` | step | item (Text) | Result (Text) | Put a pickup of the item on the ground in this script's scene. Gives the new pickup's name. |
| `Okay.Inventory.SpawnPickup(item, count)` | `Okay.Inventory.SpawnPickup/2` | step | item (Text), count (Number) | Result (Text) | Put a pickup of the item on the ground in this script's scene. Gives the new pickup's name. |
| `Okay.Inventory.SpawnPickup(item, count, position)` | `Okay.Inventory.SpawnPickup/3` | step | item (Text), count (Number), position (Vector3) | Result (Text) | Put a pickup of the item on the ground in this script's scene. Gives the new pickup's name. |
| `Okay.Inventory.RollLoot(table)` | `Okay.Inventory.RollLoot/1` | step | table (Text) | Result (Number) | Roll a loot table (.okayloot) into the object's Inventory (or its Grid Inventory); what does not fit lands on the ground. Gives how many items were rolled. |
| `Okay.Inventory.RollLoot(table, target)` | `Okay.Inventory.RollLoot/2` | step | table (Text), target (Object) | Result (Number) | Roll a loot table (.okayloot) into the object's Inventory (or its Grid Inventory); what does not fit lands on the ground. Gives how many items were rolled. |

## Okay.Story



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Story.StartDialogue()` | `Okay.Story.StartDialogue/0` | step | - | Result (Bool) | Start a Dialogue Runner: the one with this name, or this object's when no name is given; at a line number, or its start (-1). False when it cannot start. |
| `Okay.Story.StartDialogue(runner)` | `Okay.Story.StartDialogue/1` | step | runner (Text) | Result (Bool) | Start a Dialogue Runner: the one with this name, or this object's when no name is given; at a line number, or its start (-1). False when it cannot start. |
| `Okay.Story.StartDialogue(runner, line)` | `Okay.Story.StartDialogue/2` | step | runner (Text), line (Number) | Result (Bool) | Start a Dialogue Runner: the one with this name, or this object's when no name is given; at a line number, or its start (-1). False when it cannot start. |
| `Okay.Story.StopDialogue()` | `Okay.Story.StopDialogue/0` | step | - | - | Stop the dialogue that is running in the scene. |
| `Okay.Story.DialogueActive()` | `Okay.Story.DialogueActive/0` | value | - | Result (Bool) | True while a dialogue runs in the scene. |
| `Okay.Story.SetValue(name, value)` | `Okay.Story.SetValue/2` | step | name (Text), value (Any) | - | Keep a story value (a number, text or yes/no) under a name for the whole scene. |
| `Okay.Story.Value(name)` | `Okay.Story.Value/1` | value | name (Text) | Result (Any) | A story value; none when it was never set. |
| `Okay.Story.HasValue(name)` | `Okay.Story.HasValue/1` | value | name (Text) | Result (Bool) | True when a story value with this name was set. |
| `Okay.Story.SetFlag(flag)` | `Okay.Story.SetFlag/1` | step | flag (Text) | - | Raise or lower a story flag. |
| `Okay.Story.SetFlag(flag, on)` | `Okay.Story.SetFlag/2` | step | flag (Text), on (Bool) | - | Raise or lower a story flag. |
| `Okay.Story.Flag(flag)` | `Okay.Story.Flag/1` | value | flag (Text) | Result (Bool) | True while a story flag is raised. |
| `Okay.Story.StartQuest(quest)` | `Okay.Story.StartQuest/1` | step | quest (Text) | Result (Bool) | Start a quest of the scene's QuestLog (one is added when missing). False when there is no such quest or it already started. |
| `Okay.Story.CompleteObjective(quest)` | `Okay.Story.CompleteObjective/1` | step | quest (Text) | Result (Bool) | Tick off one objective of a quest (0 = the first). |
| `Okay.Story.CompleteObjective(quest, objective)` | `Okay.Story.CompleteObjective/2` | step | quest (Text), objective (Number) | Result (Bool) | Tick off one objective of a quest (0 = the first). |
| `Okay.Story.AddQuestProgress(quest)` | `Okay.Story.AddQuestProgress/1` | step | quest (Text) | Result (Bool) | Count towards an objective that needs several (collect 5 coins). |
| `Okay.Story.AddQuestProgress(quest, objective)` | `Okay.Story.AddQuestProgress/2` | step | quest (Text), objective (Number) | Result (Bool) | Count towards an objective that needs several (collect 5 coins). |
| `Okay.Story.AddQuestProgress(quest, objective, amount)` | `Okay.Story.AddQuestProgress/3` | step | quest (Text), objective (Number), amount (Number) | Result (Bool) | Count towards an objective that needs several (collect 5 coins). |
| `Okay.Story.CompleteQuest(quest)` | `Okay.Story.CompleteQuest/1` | step | quest (Text) | Result (Bool) | Finish a quest. |
| `Okay.Story.FailQuest(quest)` | `Okay.Story.FailQuest/1` | step | quest (Text) | Result (Bool) | Fail a quest. |
| `Okay.Story.QuestState(quest)` | `Okay.Story.QuestState/1` | value | quest (Text) | Result (Text) | A quest's state as a word: inactive, active, completed or failed. |
| `Okay.Story.QuestActive(quest)` | `Okay.Story.QuestActive/1` | value | quest (Text) | Result (Bool) | True while a quest is going. |
| `Okay.Story.QuestCompleted(quest)` | `Okay.Story.QuestCompleted/1` | value | quest (Text) | Result (Bool) | True once a quest is finished. |
| `Okay.Story.ToggleJournal()` | `Okay.Story.ToggleJournal/0` | step | - | - | Show or hide the quest journal. |

## Okay.Spawners



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Spawners.Start()` | `Okay.Spawners.Start/0` | step | - | Result (Bool) | Start the object's Spawner sending its waves. True when it has one. |
| `Okay.Spawners.Start(target)` | `Okay.Spawners.Start/1` | step | target (Object) | Result (Bool) | Start the object's Spawner sending its waves. True when it has one. |
| `Okay.Spawners.Stop()` | `Okay.Spawners.Stop/0` | step | - | Result (Bool) | Stop the object's Spawner (what it already made stays). True when it has one. |
| `Okay.Spawners.Stop(target)` | `Okay.Spawners.Stop/1` | step | target (Object) | Result (Bool) | Stop the object's Spawner (what it already made stays). True when it has one. |
| `Okay.Spawners.Alive()` | `Okay.Spawners.Alive/0` | value | - | Result (Number) | How many objects the Spawner made are still in the scene ("3 enemies left"). |
| `Okay.Spawners.Alive(target)` | `Okay.Spawners.Alive/1` | value | target (Object) | Result (Number) | How many objects the Spawner made are still in the scene ("3 enemies left"). |

## Okay.Logic



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Logic.Press()` | `Okay.Logic.Press/0` | step | - | Result (Bool) | Press the object's Logic Source: a button presses, any other source flips its output. True when it has one. |
| `Okay.Logic.Press(target)` | `Okay.Logic.Press/1` | step | target (Object) | Result (Bool) | Press the object's Logic Source: a button presses, any other source flips its output. True when it has one. |
| `Okay.Logic.State()` | `Okay.Logic.State/0` | value | - | Result (Bool) | A Logic Target's on / off state, or a Logic Source's output. False when the object has neither. |
| `Okay.Logic.State(target)` | `Okay.Logic.State/1` | value | target (Object) | Result (Bool) | A Logic Target's on / off state, or a Logic Source's output. False when the object has neither. |
| `Okay.Logic.FireOutput(output)` | `Okay.Logic.FireOutput/1` | step | output (Text) | Result (Number) | Raise a named output ("OnOpened") on the object's Logic Sources, running their links. Gives how many links it reached. |
| `Okay.Logic.FireOutput(output, value)` | `Okay.Logic.FireOutput/2` | step | output (Text), value (Text) | Result (Number) | Raise a named output ("OnOpened") on the object's Logic Sources, running their links. Gives how many links it reached. |
| `Okay.Logic.FireOutput(output, value, target)` | `Okay.Logic.FireOutput/3` | step | output (Text), value (Text), target (Object) | Result (Number) | Raise a named output ("OnOpened") on the object's Logic Sources, running their links. Gives how many links it reached. |
| `Okay.Logic.SendMessage(message)` | `Okay.Logic.SendMessage/1` | step | message (Text) | - | Send a named message to every Actions list in the scene (their On Message steps run). |
| `Okay.Logic.RunAction(step)` | `Okay.Logic.RunAction/1` | step | step (Text) | - | Run one step of the no-code Actions ("move 1 0 0") on the object, now. |
| `Okay.Logic.RunAction(step, target)` | `Okay.Logic.RunAction/2` | step | step (Text), target (Object) | - | Run one step of the no-code Actions ("move 1 0 0") on the object, now. |
| `Okay.Logic.LoadActions(text)` | `Okay.Logic.LoadActions/1` | step | text (Text) | - | Add an Actions list, written as the Actions export text, to the object; the scene runs it. The same list is not added twice. |
| `Okay.Logic.LoadActions(text, target)` | `Okay.Logic.LoadActions/2` | step | text (Text), target (Object) | - | Add an Actions list, written as the Actions export text, to the object; the scene runs it. The same list is not added twice. |

## Okay.Navigation



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Navigation.MoveTo(point)` | `Okay.Navigation.MoveTo/1` | step | point (Vector3) | Result (Bool) | Send the object's Nav Mesh Agent walking to a point over the navmesh. True once it has the new destination. |
| `Okay.Navigation.MoveTo(point, target)` | `Okay.Navigation.MoveTo/2` | step | point (Vector3), target (Object) | Result (Bool) | Send the object's Nav Mesh Agent walking to a point over the navmesh. True once it has the new destination. |
| `Okay.Navigation.Stop()` | `Okay.Navigation.Stop/0` | step | - | Result (Bool) | Stop the Nav Mesh Agent where it is (it keeps its destination). True when it has one. |
| `Okay.Navigation.Stop(target)` | `Okay.Navigation.Stop/1` | step | target (Object) | Result (Bool) | Stop the Nav Mesh Agent where it is (it keeps its destination). True when it has one. |
| `Okay.Navigation.Arrived()` | `Okay.Navigation.Arrived/0` | value | - | Result (Bool) | True once the Nav Mesh Agent reached its last destination. |
| `Okay.Navigation.Arrived(target)` | `Okay.Navigation.Arrived/1` | value | target (Object) | Result (Bool) | True once the Nav Mesh Agent reached its last destination. |
| `Okay.Navigation.Remaining()` | `Okay.Navigation.Remaining/0` | value | - | Result (Number) | How far the Nav Mesh Agent still has to walk along its path (0 when it has none). |
| `Okay.Navigation.Remaining(target)` | `Okay.Navigation.Remaining/1` | value | target (Object) | Result (Number) | How far the Nav Mesh Agent still has to walk along its path (0 when it has none). |
| `Okay.Navigation.GridMoveTo(x, y)` | `Okay.Navigation.GridMoveTo/2` | step | x (Number), y (Number) | Result (Bool) | Send the object's Grid Path Agent 2D walking to the grid cell that holds this world point. True once it has the goal. |
| `Okay.Navigation.GridMoveTo(x, y, target)` | `Okay.Navigation.GridMoveTo/3` | step | x (Number), y (Number), target (Object) | Result (Bool) | Send the object's Grid Path Agent 2D walking to the grid cell that holds this world point. True once it has the goal. |
| `Okay.Navigation.GridMoveCell(x, y)` | `Okay.Navigation.GridMoveCell/2` | step | x (Number), y (Number) | Result (Bool) | Send the Grid Path Agent 2D walking to this grid cell. True once it has the goal. |
| `Okay.Navigation.GridMoveCell(x, y, target)` | `Okay.Navigation.GridMoveCell/3` | step | x (Number), y (Number), target (Object) | Result (Bool) | Send the Grid Path Agent 2D walking to this grid cell. True once it has the goal. |
| `Okay.Navigation.GridStop()` | `Okay.Navigation.GridStop/0` | step | - | Result (Bool) | Stop the Grid Path Agent 2D. True when it has one. |
| `Okay.Navigation.GridStop(target)` | `Okay.Navigation.GridStop/1` | step | target (Object) | Result (Bool) | Stop the Grid Path Agent 2D. True when it has one. |
| `Okay.Navigation.GridArrived()` | `Okay.Navigation.GridArrived/0` | value | - | Result (Bool) | True once the Grid Path Agent 2D reached its goal. |
| `Okay.Navigation.GridArrived(target)` | `Okay.Navigation.GridArrived/1` | value | target (Object) | Result (Bool) | True once the Grid Path Agent 2D reached its goal. |
| `Okay.Navigation.SetTileCost(tile, cost)` | `Okay.Navigation.SetTileCost/2` | step | tile (Number), cost (Number) | Result (Bool) | Make every cell of this tile kind cost more (or less) to walk through, on the object's Grid Cost Layer (added when it has none). |
| `Okay.Navigation.SetTileCost(tile, cost, target)` | `Okay.Navigation.SetTileCost/3` | step | tile (Number), cost (Number), target (Object) | Result (Bool) | Make every cell of this tile kind cost more (or less) to walk through, on the object's Grid Cost Layer (added when it has none). |
| `Okay.Navigation.SetCellCost(x, y, cost)` | `Okay.Navigation.SetCellCost/3` | step | x (Number), y (Number), cost (Number) | Result (Bool) | Make one grid cell cost more (or less) to walk through, on the object's Grid Cost Layer (added when it has none). |
| `Okay.Navigation.SetCellCost(x, y, cost, target)` | `Okay.Navigation.SetCellCost/4` | step | x (Number), y (Number), cost (Number), target (Object) | Result (Bool) | Make one grid cell cost more (or less) to walk through, on the object's Grid Cost Layer (added when it has none). |
| `Okay.Navigation.BlockCells(x, y)` | `Okay.Navigation.BlockCells/2` | step | x (Number), y (Number) | Result (Bool) | Block grid cells with the object's Grid Obstacle 2D (added when it has none), starting at this cell; agents whose route used them find a new one. |
| `Okay.Navigation.BlockCells(x, y, target)` | `Okay.Navigation.BlockCells/3` | step | x (Number), y (Number), target (Object) | Result (Bool) | Block grid cells with the object's Grid Obstacle 2D (added when it has none), starting at this cell; agents whose route used them find a new one. |
| `Okay.Navigation.UnblockCells()` | `Okay.Navigation.UnblockCells/0` | step | - | Result (Bool) | Stop the object's Grid Obstacle 2D blocking its cells. |
| `Okay.Navigation.UnblockCells(target)` | `Okay.Navigation.UnblockCells/1` | step | target (Object) | Result (Bool) | Stop the object's Grid Obstacle 2D blocking its cells. |

## Okay.Behavior



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Behavior.SetValue(key, value)` | `Okay.Behavior.SetValue/2` | step | key (Text), value (Any) | Result (Bool) | Write a value on the blackboard of the object's Behavior Tree Runner. |
| `Okay.Behavior.SetValue(key, value, target)` | `Okay.Behavior.SetValue/3` | step | key (Text), value (Any), target (Object) | Result (Bool) | Write a value on the blackboard of the object's Behavior Tree Runner. |
| `Okay.Behavior.Value(key)` | `Okay.Behavior.Value/1` | value | key (Text) | Result (Any) | Read a value from the blackboard of the Behavior Tree Runner (none when the key is not there). |
| `Okay.Behavior.Value(key, target)` | `Okay.Behavior.Value/2` | value | key (Text), target (Object) | Result (Any) | Read a value from the blackboard of the Behavior Tree Runner (none when the key is not there). |
| `Okay.Behavior.Run()` | `Okay.Behavior.Run/0` | step | - | Result (Bool) | Start a behavior tree on the object ("Assets/Guard.okaybt"; left out: start the current one over). A Behavior Tree Runner is added when it has none. True while the tree runs. |
| `Okay.Behavior.Run(tree)` | `Okay.Behavior.Run/1` | step | tree (Text) | Result (Bool) | Start a behavior tree on the object ("Assets/Guard.okaybt"; left out: start the current one over). A Behavior Tree Runner is added when it has none. True while the tree runs. |
| `Okay.Behavior.Run(tree, target)` | `Okay.Behavior.Run/2` | step | tree (Text), target (Object) | Result (Bool) | Start a behavior tree on the object ("Assets/Guard.okaybt"; left out: start the current one over). A Behavior Tree Runner is added when it has none. True while the tree runs. |
| `Okay.Behavior.Stop()` | `Okay.Behavior.Stop/0` | step | - | Result (Bool) | Stop the object's behavior tree. |
| `Okay.Behavior.Stop(target)` | `Okay.Behavior.Stop/1` | step | target (Object) | Result (Bool) | Stop the object's behavior tree. |

## Okay.World



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.World.GroundHeight(x, z)` | `Okay.World.GroundHeight/2` | value | x (Number), z (Number) | Result (Number) | The height of the ground at x, z: the highest terrain, floor or other solid surface there (0 when there is none). |
| `Okay.World.GroundSlope(x, z)` | `Okay.World.GroundSlope/2` | value | x (Number), z (Number) | Result (Number) | How steep the ground is at x, z in degrees (0 flat, 90 a wall; 0 when there is no ground). |
| `Okay.World.HasGround(x, z)` | `Okay.World.HasGround/2` | value | x (Number), z (Number) | Result (Bool) | True when there is ground under x, z (not past the edge of the terrain or floor). |
| `Okay.World.SizeOf()` | `Okay.World.SizeOf/0` | value | - | Result (Vector3) | The size of the object's box in metres (width, height, depth), with what is below it; zero for a light or an empty object. |
| `Okay.World.SizeOf(target)` | `Okay.World.SizeOf/1` | value | target (Object) | Result (Vector3) | The size of the object's box in metres (width, height, depth), with what is below it; zero for a light or an empty object. |
| `Okay.World.CenterOf()` | `Okay.World.CenterOf/0` | value | - | Result (Vector3) | The middle of the object's box in the world (its position when it has no size). |
| `Okay.World.CenterOf(target)` | `Okay.World.CenterOf/1` | value | target (Object) | Result (Vector3) | The middle of the object's box in the world (its position when it has no size). |
| `Okay.World.GapBetween(other)` | `Okay.World.GapBetween/1` | value | other (Object) | Result (Number) | The gap in metres between two objects' boxes (0 when they touch or overlap). |
| `Okay.World.GapBetween(other, target)` | `Okay.World.GapBetween/2` | value | other (Object), target (Object) | Result (Number) | The gap in metres between two objects' boxes (0 when they touch or overlap). |
| `Okay.World.Place(kind, position)` | `Okay.World.Place/2` | step | kind (Text), position (Vector3) | Result (Object) | Make a ready-made shape, light or empty object (a kind such as "mesh:Tree" or "cube"); with on_ground it rests on the ground under the position. |
| `Okay.World.Place(kind, position, on_ground)` | `Okay.World.Place/3` | step | kind (Text), position (Vector3), on_ground (Bool) | Result (Object) | Make a ready-made shape, light or empty object (a kind such as "mesh:Tree" or "cube"); with on_ground it rests on the ground under the position. |
| `Okay.World.RestOnGround()` | `Okay.World.RestOnGround/0` | step | - | Result (Bool) | Move the object straight up or down so it rests on the ground under it. False when there is no ground there. |
| `Okay.World.RestOnGround(target)` | `Okay.World.RestOnGround/1` | step | target (Object) | Result (Bool) | Move the object straight up or down so it rests on the ground under it. False when there is no ground there. |
| `Okay.World.Scatter(kind)` | `Okay.World.Scatter/1` | step | kind (Text) | Result (Number) | Plant copies of a nature shape (Tree, Pine, Bush, Rock ...) over this terrain, kept off roads, buildings and water. How many were planted. |
| `Okay.World.Scatter(kind, count)` | `Okay.World.Scatter/2` | step | kind (Text), count (Number) | Result (Number) | Plant copies of a nature shape (Tree, Pine, Bush, Rock ...) over this terrain, kept off roads, buildings and water. How many were planted. |
| `Okay.World.Scatter(kind, count, seed)` | `Okay.World.Scatter/3` | step | kind (Text), count (Number), seed (Number) | Result (Number) | Plant copies of a nature shape (Tree, Pine, Bush, Rock ...) over this terrain, kept off roads, buildings and water. How many were planted. |
| `Okay.World.Scatter(kind, count, seed, target)` | `Okay.World.Scatter/4` | step | kind (Text), count (Number), seed (Number), target (Object) | Result (Number) | Plant copies of a nature shape (Tree, Pine, Bush, Rock ...) over this terrain, kept off roads, buildings and water. How many were planted. |
| `Okay.World.MakeTerrain()` | `Okay.World.MakeTerrain/0` | step | - | Result (Object) | Make a terrain: hills, mountains, plains, plateau, islands, ridges, canyons or flat, size metres across and about height metres tall. |
| `Okay.World.MakeTerrain(position)` | `Okay.World.MakeTerrain/1` | step | position (Vector3) | Result (Object) | Make a terrain: hills, mountains, plains, plateau, islands, ridges, canyons or flat, size metres across and about height metres tall. |
| `Okay.World.MakeTerrain(position, size)` | `Okay.World.MakeTerrain/2` | step | position (Vector3), size (Number) | Result (Object) | Make a terrain: hills, mountains, plains, plateau, islands, ridges, canyons or flat, size metres across and about height metres tall. |
| `Okay.World.MakeTerrain(position, size, shape)` | `Okay.World.MakeTerrain/3` | step | position (Vector3), size (Number), shape (Text) | Result (Object) | Make a terrain: hills, mountains, plains, plateau, islands, ridges, canyons or flat, size metres across and about height metres tall. |
| `Okay.World.MakeTerrain(position, size, shape, height)` | `Okay.World.MakeTerrain/4` | step | position (Vector3), size (Number), shape (Text), height (Number) | Result (Object) | Make a terrain: hills, mountains, plains, plateau, islands, ridges, canyons or flat, size metres across and about height metres tall. |
| `Okay.World.MakeTerrain(position, size, shape, height, seed)` | `Okay.World.MakeTerrain/5` | step | position (Vector3), size (Number), shape (Text), height (Number), seed (Number) | Result (Object) | Make a terrain: hills, mountains, plains, plateau, islands, ridges, canyons or flat, size metres across and about height metres tall. |
| `Okay.World.MakeWater(position)` | `Okay.World.MakeWater/1` | step | position (Vector3) | Result (Object) | Make a water surface whose level is the position's height: lake, pond, ocean, stormy, river, swamp, tropical, icy or plain. |
| `Okay.World.MakeWater(position, size)` | `Okay.World.MakeWater/2` | step | position (Vector3), size (Number) | Result (Object) | Make a water surface whose level is the position's height: lake, pond, ocean, stormy, river, swamp, tropical, icy or plain. |
| `Okay.World.MakeWater(position, size, look)` | `Okay.World.MakeWater/3` | step | position (Vector3), size (Number), look (Text) | Result (Object) | Make a water surface whose level is the position's height: lake, pond, ocean, stormy, river, swamp, tropical, icy or plain. |
| `Okay.World.MakeRoad(points)` | `Okay.World.MakeRoad/1` | step | points (Any) | Result (Object) | Lay a road along a list of points (vectors; only x and z count) so it lies on the ground, levelling a terrain under it. |
| `Okay.World.MakeRoad(points, width)` | `Okay.World.MakeRoad/2` | step | points (Any), width (Number) | Result (Object) | Lay a road along a list of points (vectors; only x and z count) so it lies on the ground, levelling a terrain under it. |
| `Okay.World.MakeBuilding(position)` | `Okay.World.MakeBuilding/1` | step | position (Vector3) | Result (Object) | Make a building from parts (walls, door, windows, roof) standing on the ground, its door facing north, south, east or west. |
| `Okay.World.MakeBuilding(position, width)` | `Okay.World.MakeBuilding/2` | step | position (Vector3), width (Number) | Result (Object) | Make a building from parts (walls, door, windows, roof) standing on the ground, its door facing north, south, east or west. |
| `Okay.World.MakeBuilding(position, width, depth)` | `Okay.World.MakeBuilding/3` | step | position (Vector3), width (Number), depth (Number) | Result (Object) | Make a building from parts (walls, door, windows, roof) standing on the ground, its door facing north, south, east or west. |
| `Okay.World.MakeBuilding(position, width, depth, floors)` | `Okay.World.MakeBuilding/4` | step | position (Vector3), width (Number), depth (Number), floors (Number) | Result (Object) | Make a building from parts (walls, door, windows, roof) standing on the ground, its door facing north, south, east or west. |
| `Okay.World.MakeBuilding(position, width, depth, floors, door)` | `Okay.World.MakeBuilding/5` | step | position (Vector3), width (Number), depth (Number), floors (Number), door (Text) | Result (Object) | Make a building from parts (walls, door, windows, roof) standing on the ground, its door facing north, south, east or west. |
| `Okay.World.OnRoad(x, z)` | `Okay.World.OnRoad/2` | value | x (Number), z (Number) | Result (Bool) | True when x, z is on a road or path. |
| `Okay.World.ProblemCount()` | `Okay.World.ProblemCount/0` | value | - | Result (Number) | How many placement problems the level has now: floating, sunk, overlapping, on a steep slope, under water, on a road. |
| `Okay.World.Problems()` | `Okay.World.Problems/0` | value | - | Result (Any) | The placement problems as sentences, at most this many. |
| `Okay.World.Problems(most)` | `Okay.World.Problems/1` | value | most (Number) | Result (Any) | The placement problems as sentences, at most this many. |

## Okay.Math



| In a script | Node | Kind | Inputs | Gives | What it does |
|---|---|---|---|---|---|
| `Okay.Math.Random()` | `Okay.Math.Random/0` | step | - | Result (Number) | A random number from low up to high. |
| `Okay.Math.Random(low)` | `Okay.Math.Random/1` | step | low (Number) | Result (Number) | A random number from low up to high. |
| `Okay.Math.Random(low, high)` | `Okay.Math.Random/2` | step | low (Number), high (Number) | Result (Number) | A random number from low up to high. |
| `Okay.Math.RandomWhole(low, high)` | `Okay.Math.RandomWhole/2` | step | low (Number), high (Number) | Result (Number) | A random whole number from low to high, both included. |
| `Okay.Math.Lerp(a, b, t)` | `Okay.Math.Lerp/3` | value | a (Number), b (Number), t (Number) | Result (Number) | The number t of the way from a to b (t 0 to 1). |
| `Okay.Math.Pi()` | `Okay.Math.Pi/0` | value | - | Result (Number) | The number pi (3.14159...), half a turn in radians. |
| `Okay.Math.Clamp(value, low, high)` | `Okay.Math.Clamp/3` | value | value (Number), low (Number), high (Number) | Result (Number) | The value kept between low and high. |
