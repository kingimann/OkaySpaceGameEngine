---
id: light-camera-gizmos
row: | light-camera-gizmos | Light and camera gizmos: real camera frustums, a shape for every light type, drag handles for range, angles, size, FOV, near and far, clickable icons | Editor: File > Open `examples\lighting\gizmo_tour.okayscene`, click a light or camera icon in the Scene view | Gizmo maths tested on Linux (`scene_gizmos`); the editor was checked by screenshot on Linux (Xvfb), not on Windows |
---
## Light and camera gizmos

Lights and cameras in the 3D Scene view now look like they do in a professional editor, and you can change them by
dragging. The example scene has one of each light type and two cameras.

1. Start the editor (`Tools\OkayEngine.exe`). **File > Open Scene...** and pick `examples\lighting\gizmo_tour.okayscene`.
   Make sure **View > Gizmos (selection / camera / lights)** is ticked (it is by default).
2. With nothing selected you should see, each in a dim version of its colour:
   * **Main Camera** (behind the scene): a blue frustum, narrow at the camera and wide 20 m out, with a small triangle
     on top of its far end.
   * **Top Camera (orthographic)** (on the right, high up): a blue box pointing straight down.
   * **Sun (directional)**: a small ring with parallel rays and an arrow pointing down at an angle.
   * **Bulb (point)** (orange, left): a sphere of rings of radius 3.
   * **Spot (spot)** (light blue, over the crate): a cone pointing down, with a thinner inner cone inside it.
   * **Panel (area)** (pink, right): a 2 x 1 rectangle with an arrow, inside a sphere of rings.
   Each has an icon with its name. Icons get a bit smaller when you zoom out and bigger when you zoom in.
3. Click the **Spot** icon. It is selected (Inspector shows the Light), its lines get bright, and dots appear: yellow
   at the bottom centre (range) and left and right on the rim (angle), orange top and bottom (the inner edge).
   * Hover a dot: a label shows its value, for example `Spot angle 50.0 deg`.
   * Drag a yellow rim dot outwards: the cone widens and the label counts up; the Inspector's Spot Angle follows.
   * Drag an orange dot towards the centre: the inner cone narrows and Spot Softness goes up.
   * Press **Ctrl+Z**: the whole drag is undone in one step.
4. Click the **Bulb** icon and drag any of its six dots: the range changes. Click the **Panel** icon and drag the dots on
   the middle of its edges: width and height change (and the light in the view follows).
5. Click the **Main Camera** icon. Blue dots sit on the view axis (near, very close to the camera, and far, at the end);
   yellow dots on the top and bottom of the far end change the field of view. A **Camera Preview** inset shows what the
   camera sees. Drag the far dot towards the camera: the frustum gets shorter and the label shows `Far ... m`. Drag a FOV
   dot up: the frustum and the preview widen.
6. Click the **Top Camera** icon: its yellow dots change the orthographic **Size**, and the Camera Preview now works for
   it too (it used to show only perspective cameras).
7. Put a cube right behind an icon and click the icon: the light or camera is selected, not the cube.
8. Untick **View > Gizmos**: all of it disappears; tick it again: it is back.

Tests: `ctest -R scene_gizmos` (frustum corners, the orthographic box, the 25 m far cap, cone radii, the sphere outline,
handle drags to values and their limits, the camera fields written back, icon size and pick). The example scene is
loaded and played by `ctest -R examples_work`. The editor was looked at on Linux by screenshot (Xvfb); nothing was run on
Windows.
