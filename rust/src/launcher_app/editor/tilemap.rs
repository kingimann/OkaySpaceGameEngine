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
}

impl Brush {
    pub const ALL: [Brush; 5] = [Brush::Paint, Brush::Erase, Brush::Fill, Brush::Rect, Brush::Pick];
    pub fn label(self) -> &'static str {
        match self {
            Brush::Paint => "Paint",
            Brush::Erase => "Erase",
            Brush::Fill => "Fill",
            Brush::Rect => "Box",
            Brush::Pick => "Pick",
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
        }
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

/// One finger's stroke with a tool: what each step paints. `tile` is the tile chosen (Erase paints 0).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Stroke {
    pub brush: Brush,
    pub tile: i32,
    /// The cell the finger went down on and the one it is on now.
    pub start: Option<(i32, i32)>,
    pub last: Option<(i32, i32)>,
    /// Pick's answer: the tile under the finger.
    pub picked: Option<i32>,
}

impl Stroke {
    pub fn new(brush: Brush, tile: i32) -> Stroke {
        Stroke { brush, tile, ..Default::default() }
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
                if grid.inside(cell.0, cell.1) && grid.get(cell.0, cell.1) != self.id() {
                    vec![(cell.0, cell.1, self.id())]
                } else {
                    Vec::new()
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
                line_cells(last, cell)
                    .into_iter()
                    .filter(|c| grid.inside(c.0, c.1) && grid.get(c.0, c.1) != id)
                    .map(|c| (c.0, c.1, id))
                    .collect()
            }
            Brush::Pick => {
                if grid.inside(cell.0, cell.1) {
                    self.picked = Some(grid.get(cell.0, cell.1));
                }
                Vec::new()
            }
            Brush::Fill | Brush::Rect => Vec::new(),
        }
    }
    /// The finger lifted: the changes to paint now (Rectangle's box).
    pub fn up(&mut self, grid: &Grid) -> Vec<(i32, i32, i32)> {
        match (self.brush, self.start, self.last) {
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
        // off the map: nothing
        assert!(Stroke::new(Brush::Paint, 2).down(&g, (-1, 0)).is_empty());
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
        assert_eq!(Brush::ALL.iter().map(|b| b.label()).collect::<Vec<_>>(), ["Paint", "Erase", "Fill", "Box", "Pick"]);
    }
}
