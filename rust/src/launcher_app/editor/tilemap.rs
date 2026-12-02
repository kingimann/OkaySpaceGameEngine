//! Tile painting by finger, as plain rules with no drawing and no engine (so they are tested on their own): which cells a
//! stroke of the Paint, Erase, Fill, Rectangle and Pick tools changes, as (x, y, tile) for okay_tilemap_paint. A finger that
//! moves fast between two frames leaves no gaps (every cell the line from the last cell to the new one passes through is
//! painted); Fill changes the connected cells that hold the same tile as the one tapped (up, down, left and right, never
//! past the map's edge); Rectangle shows its box while the finger moves and paints it when the finger lifts; Pick takes the
//! tapped cell's tile as the one to paint with. Written from the usual rules of paint programs (a flood fill over four
//! neighbours, a line walked one cell at a time); our own code.

/// The painting tools.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Brush {
    #[default]
    Paint,
    Erase,
    Fill,
    Rect,
    Pick,
    /// Tap a placed tile to turn or flip it (how: the stroke's [`Turn`]).
    Turn,
}

impl Brush {
    pub const ALL: [Brush; 6] = [Brush::Paint, Brush::Erase, Brush::Fill, Brush::Rect, Brush::Pick, Brush::Turn];
    pub fn label(self) -> &'static str {
        match self {
            Brush::Paint => "Paint",
            Brush::Erase => "Erase",
            Brush::Fill => "Fill",
            Brush::Rect => "Box",
            Brush::Pick => "Pick",
            Brush::Turn => "Turn",
        }
    }
    /// What it does, for the tooltip and the screen reader.
    pub fn tip(self) -> &'static str {
        match self {
            Brush::Paint => "Paint the chosen tile where your finger goes",
            Brush::Erase => "Clear tiles where your finger goes",
            Brush::Fill => "Fill the area of matching tiles you tap",
            Brush::Rect => "Drag a box; it fills with the tile when you lift your finger",
            Brush::Pick => "Tap a tile in the map to paint with it",
            Brush::Turn => "Tap a tile in the map to rotate or flip it, the way chosen below",
        }
    }
}


// ---- a tile turned or flipped on its own ----------------------------------------------------------------------------------------

/// A tile's value as the engine reads and paints it (okay.h OKAY_TILE_*): the tile set cell in the low 28 bits, how the tile is
/// turned in the three bits above.
pub const TILE_ID_MASK: i32 = 0x0FFF_FFFF;
pub const TURN_SHIFT: i32 = 28;
pub const FLIP_H: i32 = 1;
pub const FLIP_V: i32 = 2;
pub const TRANSPOSE: i32 = 4;

/// The tile set cell of a tile value (0 = empty).
pub fn tile_id(v: i32) -> i32 {
    v & TILE_ID_MASK
}
/// A tile value's turn: a set of FLIP_H, FLIP_V and TRANSPOSE (0 = as cut).
pub fn tile_turn(v: i32) -> i32 {
    (v >> TURN_SHIFT) & 7
}
/// A tile's value from its cell and its turn (an empty tile has no turn).
pub fn with_turn(id: i32, turn: i32) -> i32 {
    let id = id & TILE_ID_MASK;
    if id == 0 {
        0
    } else {
        id | ((turn & 7) << TURN_SHIFT)
    }
}

/// How a tap or a button changes a tile's turn.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Turn {
    /// A quarter turn to the right.
    #[default]
    Right,
    /// Mirrored left to right.
    FlipAcross,
    /// Mirrored top to bottom.
    FlipDown,
}

impl Turn {
    pub const ALL: [Turn; 3] = [Turn::Right, Turn::FlipAcross, Turn::FlipDown];
    pub fn label(self) -> &'static str {
        match self {
            Turn::Right => "Rotate tile",
            Turn::FlipAcross => "Flip left-right",
            Turn::FlipDown => "Flip up-down",
        }
    }
    /// The word on a narrow button.
    pub fn short(self) -> &'static str {
        match self {
            Turn::Right => "Rotate tile",
            Turn::FlipAcross => "Flip across",
            Turn::FlipDown => "Flip down",
        }
    }
    /// The turn after this change (the picture drawn is changed that way on top of how it is turned now).
    pub fn apply(self, turn: i32) -> i32 {
        match self {
            Turn::Right => rotate_right(turn),
            Turn::FlipAcross => flip_across(turn),
            Turn::FlipDown => flip_down(turn),
        }
    }
}

/// Where a point (x, y) of a drawn tile (the tile's square centred on 0, y down) reads its own picture for a turn: swapped,
/// then x negated, then y negated, as each bit is set (the engine's `Tilemap::TileSourcePoint`).
fn source_of(turn: i32, p: (i32, i32)) -> (i32, i32) {
    let (mut x, mut y) = p;
    if turn & TRANSPOSE != 0 {
        std::mem::swap(&mut x, &mut y);
    }
    if turn & FLIP_H != 0 {
        x = -x;
    }
    if turn & FLIP_V != 0 {
        y = -y;
    }
    (x, y)
}

/// The turn whose drawing reads the picture as `read` does: found by trying the eight (two generic points tell them apart).
fn turn_reading(read: impl Fn((i32, i32)) -> (i32, i32)) -> i32 {
    (0..8).find(|t| [(1, 2), (-3, 5)].iter().all(|p| source_of(*t, *p) == read(*p))).unwrap_or(0)
}

/// The turn after a quarter turn to the right of what is drawn (four of them are none).
pub fn rotate_right(turn: i32) -> i32 {
    // the new drawing at p shows what was drawn a quarter turn to the left of p: (x, y) -> (y, -x)
    turn_reading(|(x, y)| source_of(turn, (y, -x)))
}
/// The turn after what is drawn is mirrored left to right.
pub fn flip_across(turn: i32) -> i32 {
    turn_reading(|(x, y)| source_of(turn, (-x, y)))
}
/// The turn after what is drawn is mirrored top to bottom.
pub fn flip_down(turn: i32) -> i32 {
    turn_reading(|(x, y)| source_of(turn, (x, -y)))
}
/// In words, for the screen: "Not turned", "Turned right", "Flipped and turned left" ...
pub fn turn_words(turn: i32) -> String {
    let turn = turn & 7;
    let quarter = ["", " right", " upside down", " left"];
    let mut t = 0;
    for q in 0..4 {
        if t == turn {
            return if q == 0 { "Not turned".into() } else { format!("Turned{}", quarter[q]) };
        }
        t = rotate_right(t);
    }
    let mut t = flip_across(0);
    for q in 0..4 {
        if t == turn {
            return if q == 0 { "Flipped".into() } else { format!("Flipped, then turned{}", quarter[q]) };
        }
        t = rotate_right(t);
    }
    "Turned".into()
}

// ---- a map that grows ---------------------------------------------------------------------------------------------------------

/// The most tiles a tile map has each way (the engine's limit).
pub const MAP_LIMIT: i32 = 1024;

/// How many tiles a map grows on each side.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Grow {
    pub left: i32,
    pub down: i32,
    pub right: i32,
    pub up: i32,
}

impl Grow {
    pub fn none(self) -> bool {
        self == Grow::default()
    }
}

/// How far a map `width` x `height` must grow so every cell in `cells` is inside it; None when that would pass the limit.
pub fn grow_for(width: i32, height: i32, cells: &[(i32, i32)]) -> Option<Grow> {
    let mut g = Grow::default();
    for &(x, y) in cells {
        g.left = g.left.max(-x);
        g.down = g.down.max(-y);
        g.right = g.right.max(x - (width - 1));
        g.up = g.up.max(y - (height - 1));
    }
    (width + g.left + g.right <= MAP_LIMIT && height + g.down + g.up <= MAP_LIMIT).then_some(g)
}

impl Grid {
    /// The same cells in a bigger map: the cell (x, y) is (x + left, y + down) now; the new cells are empty.
    pub fn grown(&self, g: Grow) -> Grid {
        let (w, h) = (self.width + g.left + g.right, self.height + g.down + g.up);
        let mut out = Grid::new(w, h, vec![0; (w.max(0) * h.max(0)) as usize]);
        for y in 0..self.height {
            for x in 0..self.width {
                out.set(x + g.left, y + g.down, self.get(x, y));
            }
        }
        out
    }
}

/// A tile map's cells as the engine gives them: `width` x `height`, row 0 at the bottom, 0 = empty.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Grid {
    pub width: i32,
    pub height: i32,
    pub tiles: Vec<i32>,
}

impl Grid {
    pub fn new(width: i32, height: i32, tiles: Vec<i32>) -> Grid {
        Grid { width: width.max(0), height: height.max(0), tiles }
    }
    pub fn inside(&self, x: i32, y: i32) -> bool {
        x >= 0 && y >= 0 && x < self.width && y < self.height
    }
    pub fn get(&self, x: i32, y: i32) -> i32 {
        if self.inside(x, y) {
            self.tiles.get((y * self.width + x) as usize).copied().unwrap_or(0)
        } else {
            0
        }
    }
    pub fn set(&mut self, x: i32, y: i32, id: i32) {
        if self.inside(x, y) {
            if let Some(t) = self.tiles.get_mut((y * self.width + x) as usize) {
                *t = id;
            }
        }
    }
}

/// Every cell the straight line from `a` to `b` passes through, in order, `a` and `b` included (no diagonal gaps: a step
/// that moves both ways goes through one side cell first).
pub fn line_cells(a: (i32, i32), b: (i32, i32)) -> Vec<(i32, i32)> {
    let (mut x, mut y) = a;
    let (dx, dy) = ((b.0 - a.0).abs(), (b.1 - a.1).abs());
    let (sx, sy) = ((b.0 - a.0).signum(), (b.1 - a.1).signum());
    let mut out = vec![(x, y)];
    // walk the cell borders the line crosses: compare how far along the line the next vertical and the next horizontal
    // border are (in units of dx * dy, so it stays in whole numbers)
    let (mut ix, mut iy) = (0i64, 0i64);
    let (nx, ny) = (dx as i64, dy as i64);
    while ix < nx || iy < ny {
        // the next border on X is at (ix + 0.5) / nx of the way, on Y at (iy + 0.5) / ny
        let ex = (1 + 2 * ix) * ny;
        let ey = (1 + 2 * iy) * nx;
        if iy >= ny || (ix < nx && ex <= ey) {
            x += sx;
            ix += 1;
        } else {
            y += sy;
            iy += 1;
        }
        out.push((x, y));
    }
    out
}

/// The connected cells holding the same tile as (x, y), up, down, left and right, set to `id`: the changes (none when the
/// cell is off the map or already `id`). At most `limit` cells (a huge empty map is not filled past it).
pub fn fill(grid: &Grid, x: i32, y: i32, id: i32, limit: usize) -> Vec<(i32, i32, i32)> {
    if !grid.inside(x, y) {
        return Vec::new();
    }
    let from = grid.get(x, y);
    if from == id {
        return Vec::new();
    }
    let mut seen = vec![false; (grid.width * grid.height) as usize];
    let mut todo = vec![(x, y)];
    let mut out = Vec::new();
    while let Some((cx, cy)) = todo.pop() {
        if !grid.inside(cx, cy) || grid.get(cx, cy) != from {
            continue;
        }
        let i = (cy * grid.width + cx) as usize;
        if seen[i] {
            continue;
        }
        seen[i] = true;
        out.push((cx, cy, id));
        if out.len() >= limit {
            break;
        }
        todo.extend([(cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)]);
    }
    out
}

/// The box from `a` to `b` (either corner first) set to `id`, cut to the map.
pub fn rect(grid: &Grid, a: (i32, i32), b: (i32, i32), id: i32) -> Vec<(i32, i32, i32)> {
    let (x0, x1) = (a.0.min(b.0).max(0), a.0.max(b.0).min(grid.width - 1));
    let (y0, y1) = (a.1.min(b.1).max(0), a.1.max(b.1).min(grid.height - 1));
    let mut out = Vec::new();
    for y in y0..=y1 {
        for x in x0..=x1 {
            if grid.get(x, y) != id {
                out.push((x, y, id));
            }
        }
    }
    out
}

/// The box from `a` to `b` (either corner first) set to `id`, also where it passes the map's edge (the map grows to hold it).
pub fn rect_open(grid: &Grid, a: (i32, i32), b: (i32, i32), id: i32) -> Vec<(i32, i32, i32)> {
    let mut out = Vec::new();
    for y in a.1.min(b.1)..=a.1.max(b.1) {
        for x in a.0.min(b.0)..=a.0.max(b.0) {
            if grid.get(x, y) != id {
                out.push((x, y, id));
            }
        }
    }
    out
}

/// One finger's stroke with a tool: what each step paints. `tile` is the tile chosen (Erase paints 0).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Stroke {
    pub brush: Brush,
    pub tile: i32,
    /// The cell the finger went down on and the one it is on now.
    pub start: Option<(i32, i32)>,
    pub last: Option<(i32, i32)>,
    /// Pick's answer: the tile under the finger (its turn too).
    pub picked: Option<i32>,
    /// What the Turn tool does to a tile it is tapped on.
    pub turn: Turn,
}

impl Stroke {
    pub fn new(brush: Brush, tile: i32) -> Stroke {
        Stroke { brush, tile, ..Default::default() }
    }
    /// The map grew on its left and bottom: the cells this stroke remembers moved with it.
    pub fn shifted(&mut self, g: Grow) {
        for c in [&mut self.start, &mut self.last].into_iter().flatten() {
            *c = (c.0 + g.left, c.1 + g.down);
        }
    }
    /// Paint and Box reach past the map's edge (the map then grows); the other tools stay inside.
    fn grows(&self) -> bool {
        matches!(self.brush, Brush::Paint | Brush::Rect) && self.id() != 0
    }
    fn id(&self) -> i32 {
        if self.brush == Brush::Erase {
            0
        } else {
            self.tile.max(0)
        }
    }
    /// The finger went down on `cell`: the changes to paint now.
    pub fn down(&mut self, grid: &Grid, cell: (i32, i32)) -> Vec<(i32, i32, i32)> {
        self.start = Some(cell);
        self.last = Some(cell);
        match self.brush {
            Brush::Paint | Brush::Erase => {
                if (self.grows() || grid.inside(cell.0, cell.1)) && grid.get(cell.0, cell.1) != self.id() {
                    vec![(cell.0, cell.1, self.id())]
                } else {
                    Vec::new()
                }
            }
            Brush::Turn => {
                let v = grid.get(cell.0, cell.1);
                if tile_id(v) == 0 {
                    Vec::new()
                } else {
                    vec![(cell.0, cell.1, with_turn(v, self.turn.apply(tile_turn(v))))]
                }
            }
            Brush::Fill => fill(grid, cell.0, cell.1, self.id(), 200_000),
            Brush::Pick => {
                if grid.inside(cell.0, cell.1) {
                    self.picked = Some(grid.get(cell.0, cell.1));
                }
                Vec::new()
            }
            Brush::Rect => Vec::new(),
        }
    }
    /// The finger moved to `cell`: the changes to paint now (Paint and Erase along the line from the last cell).
    pub fn moved(&mut self, grid: &Grid, cell: (i32, i32)) -> Vec<(i32, i32, i32)> {
        let Some(last) = self.last else { return self.down(grid, cell) };
        if last == cell {
            return Vec::new();
        }
        self.last = Some(cell);
        match self.brush {
            Brush::Paint | Brush::Erase => {
                let id = self.id();
                let grows = self.grows();
                line_cells(last, cell)
                    .into_iter()
                    .filter(|c| (grows || grid.inside(c.0, c.1)) && grid.get(c.0, c.1) != id)
                    .map(|c| (c.0, c.1, id))
                    .collect()
            }
            Brush::Pick => {
                if grid.inside(cell.0, cell.1) {
                    self.picked = Some(grid.get(cell.0, cell.1));
                }
                Vec::new()
            }
            Brush::Fill | Brush::Rect | Brush::Turn => Vec::new(),
        }
    }
    /// The finger lifted: the changes to paint now (Rectangle's box).
    pub fn up(&mut self, grid: &Grid) -> Vec<(i32, i32, i32)> {
        match (self.brush, self.start, self.last) {
            (Brush::Rect, Some(a), Some(b)) if self.grows() => rect_open(grid, a, b, self.id()),
            (Brush::Rect, Some(a), Some(b)) => rect(grid, a, b, self.id()),
            _ => Vec::new(),
        }
    }
    /// The box Rectangle would paint now (its two corners), for the preview under the finger.
    pub fn preview(&self) -> Option<((i32, i32), (i32, i32))> {
        match self.brush {
            Brush::Rect => Some((self.start?, self.last?)),
            _ => self.last.map(|c| (c, c)),
        }
    }
}

/// Apply changes to a copy of the grid (what the map holds after them), for the next step's Fill and Pick.
pub fn apply(grid: &mut Grid, changes: &[(i32, i32, i32)]) {
    for (x, y, id) in changes {
        grid.set(*x, *y, *id);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn grid(w: i32, h: i32) -> Grid {
        Grid::new(w, h, vec![0; (w * h) as usize])
    }

    #[test]
    fn a_line_leaves_no_gaps() {
        assert_eq!(line_cells((0, 0), (0, 0)), vec![(0, 0)]);
        assert_eq!(line_cells((0, 0), (3, 0)), vec![(0, 0), (1, 0), (2, 0), (3, 0)]);
        assert_eq!(line_cells((2, 2), (2, -1)), vec![(2, 2), (2, 1), (2, 0), (2, -1)]);
        // a diagonal steps through a side cell each time: every cell touches the one before by an edge
        let d = line_cells((0, 0), (3, 3));
        assert_eq!(d.first(), Some(&(0, 0)));
        assert_eq!(d.last(), Some(&(3, 3)));
        assert_eq!(d.len(), 7);
        for w in d.windows(2) {
            assert_eq!((w[1].0 - w[0].0).abs() + (w[1].1 - w[0].1).abs(), 1);
        }
        let s = line_cells((0, 0), (-5, 2));
        assert_eq!(s.len(), 8);
        assert_eq!(s.last(), Some(&(-5, 2)));
        for w in s.windows(2) {
            assert_eq!((w[1].0 - w[0].0).abs() + (w[1].1 - w[0].1).abs(), 1);
        }
    }

    #[test]
    fn fill_stops_at_other_tiles_and_the_edge() {
        let mut g = grid(5, 3);
        for y in 0..3 {
            g.set(2, y, 7); // a wall down the middle
        }
        let c = fill(&g, 0, 0, 3, 1000);
        assert_eq!(c.len(), 6); // the left two columns
        assert!(c.iter().all(|(x, _, id)| *x < 2 && *id == 3));
        assert!(fill(&g, 2, 1, 7, 1000).is_empty()); // already that tile
        assert!(fill(&g, 9, 9, 1, 1000).is_empty()); // off the map
        assert_eq!(fill(&g, 2, 0, 0, 1000).len(), 3); // the wall itself, erased
        assert_eq!(fill(&grid(100, 100), 0, 0, 1, 50).len(), 50); // a limit
    }

    #[test]
    fn a_box_is_cut_to_the_map() {
        let g = grid(4, 4);
        assert_eq!(rect(&g, (1, 1), (2, 2), 5).len(), 4);
        assert_eq!(rect(&g, (3, 3), (-2, 2), 5).len(), 8); // either corner first, cut at x = 0
        let mut h = g.clone();
        apply(&mut h, &rect(&g, (0, 0), (3, 0), 5));
        assert!(rect(&h, (0, 0), (3, 0), 5).is_empty()); // already painted
    }

    #[test]
    fn strokes_of_each_tool() {
        let mut g = grid(6, 4);
        // Paint: the cell down, then the line to where the finger moved; nothing again for the same cell
        let mut s = Stroke::new(Brush::Paint, 2);
        let d = s.down(&g, (0, 0));
        assert_eq!(d, vec![(0, 0, 2)]);
        apply(&mut g, &d); // what the map holds now (the editor keeps its copy so)
        let m = s.moved(&g, (3, 0));
        assert_eq!(m, vec![(1, 0, 2), (2, 0, 2), (3, 0, 2)]);
        assert!(s.moved(&g, (3, 0)).is_empty());
        apply(&mut g, &m);
        assert!(s.up(&g).is_empty());
        // Paint reaches past the map's edge (the map grows); Erase does not
        assert_eq!(Stroke::new(Brush::Paint, 2).down(&g, (-1, 0)), vec![(-1, 0, 2)]);
        assert!(Stroke::new(Brush::Erase, 2).down(&g, (-1, 0)).is_empty());
        // Erase paints 0 where there is something
        let mut e = Stroke::new(Brush::Erase, 2);
        let erased = e.down(&g, (1, 0));
        assert_eq!(erased, vec![(1, 0, 0)]);
        apply(&mut g, &erased);
        assert!(e.moved(&g, (1, 1)).is_empty()); // already empty
                                                 // Fill: the empty area around (everything but the three painted cells)
        let f = Stroke::new(Brush::Fill, 4).down(&g, (5, 3));
        assert_eq!(f.len(), 6 * 4 - 3);
        // Pick: the tile under the finger, nothing painted
        let mut p = Stroke::new(Brush::Pick, 1);
        assert!(p.down(&g, (2, 0)).is_empty());
        assert_eq!(p.picked, Some(2));
        // Rectangle: a preview while it moves, the box when the finger lifts
        let mut r = Stroke::new(Brush::Rect, 3);
        assert!(r.down(&g, (1, 1)).is_empty());
        assert!(r.moved(&g, (3, 2)).is_empty());
        assert_eq!(r.preview(), Some(((1, 1), (3, 2))));
        assert_eq!(r.up(&g).len(), 6);
        assert_eq!(Brush::ALL.iter().map(|b| b.label()).collect::<Vec<_>>(), ["Paint", "Erase", "Fill", "Box", "Pick", "Turn"]);
    }

    #[test]
    fn a_map_grows_to_hold_what_is_painted() {
        // inside: nothing to grow; past each edge: just enough
        assert_eq!(grow_for(4, 3, &[(0, 0), (3, 2)]), Some(Grow::default()));
        assert_eq!(grow_for(4, 3, &[(-2, 1), (5, 1)]), Some(Grow { left: 2, down: 0, right: 2, up: 0 }));
        assert_eq!(grow_for(4, 3, &[(1, -1), (1, 6)]), Some(Grow { left: 0, down: 1, right: 0, up: 4 }));
        assert_eq!(grow_for(4, 3, &[]), Some(Grow::default()));
        // the limit is the engine's: 1024 each way
        assert!(grow_for(1000, 3, &[(1100, 0)]).is_none());
        assert!(grow_for(1000, 3, &[(1023, 0)]).is_some());
        // the cells move with the map: the cell (x, y) is (x + left, y + down) after growing left and down
        let mut g = grid(3, 2);
        g.set(1, 1, 7);
        let big = g.grown(Grow { left: 2, down: 1, right: 1, up: 0 });
        assert_eq!((big.width, big.height), (6, 3));
        assert_eq!(big.get(3, 2), 7);
        assert_eq!(big.tiles.iter().filter(|t| **t != 0).count(), 1);
        // a stroke that goes past the edge asks for the change and keeps its place after the grow
        let mut s = Stroke::new(Brush::Paint, 2);
        let d = s.down(&g, (-1, 0));
        assert_eq!(d, vec![(-1, 0, 2)]);
        let m = s.moved(&g, (-1, 3));
        assert_eq!(m.len(), 4); // the line from the last cell: (-1, 0) again, then (-1, 1) (-1, 2) (-1, 3)
        let cells: Vec<(i32, i32)> = d.iter().chain(m.iter()).map(|c| (c.0, c.1)).collect();
        let need = grow_for(3, 2, &cells).unwrap();
        assert_eq!(need, Grow { left: 1, down: 0, right: 0, up: 2 });
        s.shifted(need);
        assert_eq!(s.last, Some((0, 3)));
        // a Box past the edge paints all of it; erasing stays inside
        let mut r = Stroke::new(Brush::Rect, 3);
        r.down(&g, (2, 1));
        r.moved(&g, (4, 2));
        assert_eq!(r.up(&g).len(), 6);
        let mut e = Stroke::new(Brush::Rect, 0);
        e.down(&g, (2, 1));
        e.moved(&g, (4, 2));
        assert!(e.up(&g).is_empty()); // nothing there to erase
    }

    #[test]
    fn a_tile_turns_and_flips() {
        // a quarter turn to the right and to the left, as the engine names them (okay.h): TRANSPOSE | FLIP_V and TRANSPOSE | FLIP_H
        assert_eq!(rotate_right(0), TRANSPOSE | FLIP_V);
        assert_eq!(flip_across(0), FLIP_H);
        assert_eq!(flip_down(0), FLIP_V);
        // four quarter turns come back; a flip twice comes back; every one of the eight turns can be reached
        let mut t = 0;
        let mut seen = vec![0];
        for _ in 0..4 {
            t = rotate_right(t);
            seen.push(t);
        }
        assert_eq!(t, 0);
        seen.sort();
        seen.dedup();
        assert_eq!(seen.len(), 4);
        for start in 0..8 {
            assert_eq!(flip_across(flip_across(start)), start);
            assert_eq!(flip_down(flip_down(start)), start);
            let mut r = start;
            for _ in 0..4 {
                r = rotate_right(r);
            }
            assert_eq!(r, start);
            assert!(rotate_right(start) < 8);
        }
        // flipping both ways is a half turn
        assert_eq!(flip_down(flip_across(0)), rotate_right(rotate_right(0)));
        // the flipped ones are the other four
        let mut f = flip_across(0);
        let mut flipped = vec![f];
        for _ in 0..3 {
            f = rotate_right(f);
            flipped.push(f);
        }
        flipped.sort();
        flipped.dedup();
        assert_eq!(flipped.len(), 4);
        assert!(flipped.iter().all(|t| !seen.contains(t)));
        // words
        assert_eq!(turn_words(0), "Not turned");
        assert_eq!(turn_words(rotate_right(0)), "Turned right");
        assert_eq!(turn_words(rotate_right(rotate_right(0))), "Turned upside down");
        assert_eq!(turn_words(flip_across(0)), "Flipped");
        assert!(turn_words(rotate_right(flip_across(0))).starts_with("Flipped, then turned"));
        for t in 0..8 {
            assert!(!turn_words(t).is_empty());
        }
        // a tile value keeps the cell and the turn apart; an empty tile has no turn
        let v = with_turn(5, rotate_right(0));
        assert_eq!((tile_id(v), tile_turn(v)), (5, rotate_right(0)));
        assert_eq!(with_turn(0, 7), 0);
        assert_eq!(with_turn(TILE_ID_MASK, 7) & TILE_ID_MASK, TILE_ID_MASK);
        assert!(with_turn(5, 7) > 0); // the top turn bit is bit 30: still a positive number for the engine
        assert_eq!(Turn::Right.apply(0), rotate_right(0));
    }

    #[test]
    fn the_turn_tool_turns_a_placed_tile() {
        let mut g = grid(3, 1);
        g.set(1, 0, 4);
        let mut s = Stroke::new(Brush::Turn, 1);
        assert!(s.down(&g, (0, 0)).is_empty()); // an empty cell
        assert!(s.down(&g, (9, 0)).is_empty()); // off the map
        let c = s.down(&g, (1, 0));
        assert_eq!(c, vec![(1, 0, with_turn(4, rotate_right(0)))]);
        apply(&mut g, &c);
        s.turn = Turn::FlipAcross;
        let c = s.down(&g, (1, 0));
        assert_eq!(tile_id(c[0].2), 4);
        assert_eq!(tile_turn(c[0].2), flip_across(rotate_right(0)));
        // Paint puts down the tile with its turn; the same tile turned another way is a change, the same turn is none
        let mut p = Stroke::new(Brush::Paint, with_turn(4, TRANSPOSE));
        assert_eq!(p.down(&g, (1, 0)), vec![(1, 0, with_turn(4, TRANSPOSE))]);
        let mut q = Stroke::new(Brush::Paint, with_turn(4, rotate_right(0)));
        assert!(q.down(&g, (1, 0)).is_empty());
    }
}
