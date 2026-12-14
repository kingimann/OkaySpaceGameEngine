# Module `geometry`

`../doc/geometry.okay`, made by `okayscript doc` from its `///` comments.

Shapes on a flat plane, and their areas.
Used by the doc tests only.

## Types

### `Point`

```okayscript
public struct Point
```

A point on the plane.

Fields:

- `public double x`: Across, from the left.
- `public double y`: Up, from the bottom.

#### `Point.Length`

```okayscript
public function Point.Length() -> double
```

How far the point is from (0, 0).

#### `Point.Move`

```okayscript
public function Point.Move(ref this, double dx, double dy)
```

Moves the point.

### `Shape`

```okayscript
public enum Shape
```

The shapes this module knows.

Cases:

- `Shape.Circle(double r)`: A circle of radius r.
- `Shape.Rect(double w, double h)`: A rectangle.
- `Shape.Dot`

### `HasArea`

```okayscript
public interface HasArea
```

Anything with an area.

#### `HasArea.Area`

```okayscript
function HasArea.Area() -> double
```

The area, in square units.

## Constants and module variables

### `kMaxSide`

```okayscript
public const int kMaxSide = 1000
```

The largest side a shape may have.

### `kHalfTurn`

```okayscript
public const kHalfTurn = 3.141592653589793
```

Half a turn, in radians.

### `made`

```okayscript
public int made
```

How many shapes were made.

### `kNoDoc`

```okayscript
public const long kNoDoc = 7
```

## Functions

### `AreaOf`

```okayscript
public function AreaOf(Shape s) -> double
```

The area of a shape.

A dot has none.

### `Undocumented`

```okayscript
public function Undocumented<T>(List<T> items, ref int count) -> bool
```
