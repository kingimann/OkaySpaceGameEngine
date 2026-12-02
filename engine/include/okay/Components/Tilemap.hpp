#pragma once
#include "okay/Core/SafeCast.hpp"
#include "okay/Scene/Component.hpp"
#include "okay/Scene/Transform.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace okay {

/// A grid of integer tile ids (0 = empty), positioned by the GameObject's
/// Transform. Provides cell<->world conversion and simple queries — the data
/// backbone of a 2D tile-based game.
/// With a `tileset` picture the tiles are drawn from it: the picture is cut into
/// `tileColumns` x `tileRows` equal cells, and tile id N (1, 2, ...) is the Nth
/// cell, counted from the top-left, row by row. Without one every id is a colour.
class Tilemap : public Behaviour {
public:
    float tileSize = 1.0f;
    /// The picture the tiles are cut from (a project path, as a sprite's texture); empty = coloured cells.
    std::string tileset;
    int tileColumns = 1;
    int tileRows = 1;

    /// The tileset cell of tile `id` as a 0..1 rectangle of the picture (origin top-left), or false for 0, a
    /// negative id or one past the last cell.
    bool TileUv(int id, float& u0, float& v0, float& u1, float& v1) const {
        const int cols = tileColumns > 0 ? tileColumns : 1, rows = tileRows > 0 ? tileRows : 1;
        if (id <= 0 || id > cols * rows) return false;
        const int c = (id - 1) % cols, r = (id - 1) / cols;
        u0 = (float)c / cols; u1 = (float)(c + 1) / cols;
        v0 = (float)r / rows; v1 = (float)(r + 1) / rows;
        return true;
    }

    /// How one tile is turned when it is drawn (a bit set, 0 = as cut). Where a corner of the drawn tile reads the tile set
    /// picture: with the tile's own square centred on (0, 0) and y down, the point is turned in this order: swapped
    /// (kTileTranspose: x and y change places), then x negated (kTileFlipH), then y negated (kTileFlipV). Rotating a tile a
    /// quarter turn to the right is kTileTranspose | kTileFlipV, to the left kTileTranspose | kTileFlipH.
    enum : int { kTileFlipH = 1, kTileFlipV = 2, kTileTranspose = 4, kTileFlagMask = 7 };
    /// Where the drawn point (x, y) of a tile (-0.5..0.5 each way, y down) reads the tile's own picture, same units.
    static void TileSourcePoint(int flags, float& x, float& y) {
        if (flags & kTileTranspose) { const float t = x; x = y; y = t; }
        if (flags & kTileFlipH) x = -x;
        if (flags & kTileFlipV) y = -y;
    }
    /// The tile set picture's coordinates at the four corners of a drawn tile (bottom-left, bottom-right, top-right,
    /// top-left) for the cell rectangle u0,v0 - u1,v1 (as TileUv gives it) turned by `flags`.
    static void TileCornerUv(int flags, float u0, float v0, float u1, float v1, float uv[4][2]) {
        const float cx[4] = {-0.5f, 0.5f, 0.5f, -0.5f}, cy[4] = {0.5f, 0.5f, -0.5f, -0.5f};
        for (int k = 0; k < 4; ++k) {
            float x = cx[k], y = cy[k];
            TileSourcePoint(flags, x, y);
            uv[k][0] = u0 + (x + 0.5f) * (u1 - u0);
            uv[k][1] = v0 + (y + 0.5f) * (v1 - v0);
        }
    }

    void Resize(int width, int height) {
        m_w = width < 0 ? 0 : width;
        m_h = height < 0 ? 0 : height;
        m_tiles.assign(static_cast<std::size_t>(m_w) * m_h, 0);
        m_flags.assign(m_tiles.size(), 0);
    }
    int Width() const { return m_w; }
    int Height() const { return m_h; }

    bool InBounds(int x, int y) const { return x >= 0 && y >= 0 && x < m_w && y < m_h; }

    int GetTile(int x, int y) const {
        return InBounds(x, y) ? m_tiles[static_cast<std::size_t>(y) * m_w + x] : 0;
    }
    /// Set a tile (turned as cut: any turn it had goes).
    void SetTile(int x, int y, int id) {
        if (InBounds(x, y)) { m_tiles[static_cast<std::size_t>(y) * m_w + x] = id; m_flags[static_cast<std::size_t>(y) * m_w + x] = 0; }
    }
    /// A tile's turn (kTileFlipH | kTileFlipV | kTileTranspose bits).
    int GetTileFlags(int x, int y) const { return InBounds(x, y) ? m_flags[static_cast<std::size_t>(y) * m_w + x] : 0; }
    void SetTileFlags(int x, int y, int flags) {
        if (InBounds(x, y)) m_flags[static_cast<std::size_t>(y) * m_w + x] = static_cast<unsigned char>(flags & kTileFlagMask);
    }
    /// A tile and its turn together.
    void SetTileTurned(int x, int y, int id, int flags) { SetTile(x, y, id); SetTileFlags(x, y, flags); }
    void Fill(int id) { std::fill(m_tiles.begin(), m_tiles.end(), id); std::fill(m_flags.begin(), m_flags.end(), static_cast<unsigned char>(0)); }
    /// The colour a tile id is drawn in when there is no tile set: stable and distinct for each id (each channel 80..207).
    static void TileColor(int id, unsigned char rgb[3]) {
        const unsigned h = static_cast<unsigned>(id) * 2654435761u;
        rgb[0] = static_cast<unsigned char>(80 + (h & 0x7F));
        rgb[1] = static_cast<unsigned char>(80 + ((h >> 8) & 0x7F));
        rgb[2] = static_cast<unsigned char>(80 + ((h >> 16) & 0x7F));
    }
    /// A new size that keeps the tiles where they are (cells off the new edge are dropped, new cells are empty).
    void ResizeKeep(int width, int height) { Reframe(0, 0, width - m_w, height - m_h); }
    /// Grow (or shrink, with negative numbers) the map on each side, keeping every tile and its turn where it is: the cell
    /// (x, y) becomes (x + left, y + down). The caller moves the object by (-left, -down) tiles to keep the tiles in place in
    /// the world. Cells that fall off an edge are dropped, new cells are empty.
    void Reframe(int left, int down, int right, int up) {
        const std::vector<int> old = m_tiles;
        const std::vector<unsigned char> oldFlags = m_flags;
        const int ow = m_w, oh = m_h;
        Resize(ow + left + right, oh + down + up);
        for (int y = 0; y < oh; ++y)
            for (int x = 0; x < ow; ++x) {
                const int nx = x + left, ny = y + down;
                if (!InBounds(nx, ny)) continue;
                m_tiles[static_cast<std::size_t>(ny) * m_w + nx] = old[static_cast<std::size_t>(y) * ow + x];
                m_flags[static_cast<std::size_t>(ny) * m_w + nx] = oldFlags[static_cast<std::size_t>(y) * ow + x];
            }
    }

    /// World-space center of cell (x, y).
    Vec3 CellToWorld(int x, int y) const {
        Vec3 o = transform ? transform->Position() : Vec3::Zero;
        return {o.x + (x + 0.5f) * tileSize, o.y + (y + 0.5f) * tileSize, o.z};
    }
    /// Cell containing the given world position.
    void WorldToCell(const Vec3& world, int& x, int& y) const {
        if (tileSize == 0.0f) { x = y = 0; return; }   // avoid divide-by-zero
        Vec3 o = transform ? transform->Position() : Vec3::Zero;
        x = SafeInt(Mathf::Floor((world.x - o.x) / tileSize));
        y = SafeInt(Mathf::Floor((world.y - o.y) / tileSize));
    }

    /// Number of cells holding the given id.
    int Count(int id) const {
        int n = 0;
        for (int t : m_tiles) if (t == id) ++n;
        return n;
    }

    const std::vector<int>& Tiles() const { return m_tiles; }
    /// Every tile's turn, in the same order as Tiles().
    const std::vector<unsigned char>& TileFlags() const { return m_flags; }
    bool AnyTurned() const { for (unsigned char f : m_flags) if (f) return true; return false; }

private:
    int m_w = 0, m_h = 0;
    std::vector<int> m_tiles;
    std::vector<unsigned char> m_flags;   // each tile's turn, same order as m_tiles
};

} // namespace okay
