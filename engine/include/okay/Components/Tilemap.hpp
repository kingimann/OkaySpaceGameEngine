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

    void Resize(int width, int height) {
        m_w = width < 0 ? 0 : width;
        m_h = height < 0 ? 0 : height;
        m_tiles.assign(static_cast<std::size_t>(m_w) * m_h, 0);
    }
    int Width() const { return m_w; }
    int Height() const { return m_h; }

    bool InBounds(int x, int y) const { return x >= 0 && y >= 0 && x < m_w && y < m_h; }

    int GetTile(int x, int y) const {
        return InBounds(x, y) ? m_tiles[static_cast<std::size_t>(y) * m_w + x] : 0;
    }
    void SetTile(int x, int y, int id) {
        if (InBounds(x, y)) m_tiles[static_cast<std::size_t>(y) * m_w + x] = id;
    }
    void Fill(int id) { std::fill(m_tiles.begin(), m_tiles.end(), id); }
    /// The colour a tile id is drawn in when there is no tile set: stable and distinct for each id (each channel 80..207).
    static void TileColor(int id, unsigned char rgb[3]) {
        const unsigned h = static_cast<unsigned>(id) * 2654435761u;
        rgb[0] = static_cast<unsigned char>(80 + (h & 0x7F));
        rgb[1] = static_cast<unsigned char>(80 + ((h >> 8) & 0x7F));
        rgb[2] = static_cast<unsigned char>(80 + ((h >> 16) & 0x7F));
    }
    /// A new size that keeps the tiles where they are (cells off the new edge are dropped, new cells are empty).
    void ResizeKeep(int width, int height) {
        const std::vector<int> old = m_tiles;
        const int ow = m_w, oh = m_h;
        Resize(width, height);
        for (int y = 0; y < std::min(oh, m_h); ++y)
            for (int x = 0; x < std::min(ow, m_w); ++x) m_tiles[static_cast<std::size_t>(y) * m_w + x] = old[static_cast<std::size_t>(y) * ow + x];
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

private:
    int m_w = 0, m_h = 0;
    std::vector<int> m_tiles;
};

} // namespace okay
