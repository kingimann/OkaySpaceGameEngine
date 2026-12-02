// The touch editor's 2D calls (okay/CApi/okay.h "2D in the touch editor", engine/src/CApi/Editor2D.cpp), through the C header
// as the Rust app makes them: a picture from the project made into a sprite and drawn with its real pixels (its halves, a
// flip, a sprite sheet's frame in the animation preview), drawing order, layers hidden and locked, "Make it fall", a tile
// map cut from a tile set and painted by strokes (one undo step each, a cancelled stroke leaves nothing), resized, made
// solid, kept in the scene file, a falling sprite landing on it while the game plays, and the game camera kept inside the
// level. The pictures are tiny BMP files written here byte by byte (from the BMP file format: a 14-byte file header, a
// 40-byte BITMAPINFOHEADER, 24-bit rows bottom-up padded to four bytes).
#include "test_framework.hpp"
#include "okay/CApi/okay.h"
#include "okay/Components/CameraFollow.hpp"   // CameraFollow::KeepInside: the clamp on its own
#include "okay/Components/Tilemap.hpp"        // the tile turns on their own

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::string Take2(char* s) {
    std::string r = s ? s : "";
    okay_string_free(s);
    return r;
}
std::string Run2(okay_engine* e, const char* command, const std::string& args) { return Take2(okay_automation_run(e, command, args.c_str())); }
double Num2(const std::string& json, const char* path) {
    double v = -12345.0;
    okay_json_number(json.c_str(), path, &v);
    return v;
}
std::string Text2(const std::string& json, const char* path) { return Take2(okay_json_text(json.c_str(), path)); }
/// A property's value (component.get) as text.
std::string Prop(okay_engine* e, const std::string& object, const std::string& path) {
    return Text2(Run2(e, "component.get", "{\"object\":\"" + object + "\",\"path\":\"" + path + "\"}"), "data.value");
}
double PropNum(okay_engine* e, const std::string& object, const std::string& path) {
    return Num2(Run2(e, "component.get", "{\"object\":\"" + object + "\",\"path\":\"" + path + "\"}"), "data.value");
}
int Steps(okay_engine* e) {
    const std::string h = Run2(e, "undo.history", "{}");
    int n = 0;
    while (!Text2(h, ("data.undo." + std::to_string(n)).c_str()).empty()) ++n;
    return n;
}

/// A 24-bit BMP of w x h pixels; `rgb(x, y)` gives each pixel (y = 0 the top row).
template <class F>
void WriteBmp(const fs::path& p, int w, int h, F rgb) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const int stride = (w * 3 + 3) & ~3;
    const std::uint32_t size = 54u + (std::uint32_t)(stride * h);
    std::vector<std::uint8_t> b(size, 0);
    auto u32 = [&](int at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[(std::size_t)at + i] = (std::uint8_t)(v >> (8 * i)); };
    auto u16 = [&](int at, std::uint16_t v) { b[(std::size_t)at] = (std::uint8_t)v; b[(std::size_t)at + 1] = (std::uint8_t)(v >> 8); };
    b[0] = 'B'; b[1] = 'M';
    u32(2, size); u32(10, 54); u32(14, 40); u32(18, (std::uint32_t)w); u32(22, (std::uint32_t)h);
    u16(26, 1); u16(28, 24); u32(34, (std::uint32_t)(stride * h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint32_t c = rgb(x, h - 1 - y);   // bottom-up rows
            std::uint8_t* q = &b[54 + (std::size_t)y * stride + (std::size_t)x * 3];
            q[0] = (std::uint8_t)(c & 255); q[1] = (std::uint8_t)((c >> 8) & 255); q[2] = (std::uint8_t)(c >> 16);   // B, G, R
        }
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), (std::streamsize)b.size());
}
constexpr std::uint32_t kRed = 0xE01010, kGreen = 0x10D020, kBlue = 0x1020E0;

/// The pixel's colour: which of red, green, blue it mostly is ('r', 'g', 'b'), else '-'.
char Hue(const uint32_t* px, int w, int x, int y) {
    const std::uint32_t p = px[(std::size_t)y * w + x];
    const int r = (int)(p & 255), g = (int)((p >> 8) & 255), b = (int)((p >> 16) & 255);
    if (r > 150 && g < 90 && b < 90) return 'r';
    if (g > 150 && r < 90 && b < 90) return 'g';
    if (b > 150 && r < 90 && g < 90) return 'b';
    return '-';
}

}  // namespace

static void TestEditor2DMore(const fs::path& tmp);

void TestEditor2D(const fs::path& tmp) {
    RUN_SUITE("2D in the touch editor: pictures as sprites, drawing order, layers, one-tap physics, animation, tile maps painted by strokes");
    {   // the camera's clamp on its own: inside, against an edge, and a level smaller than the view
        float x = 0, y = 0;
        okay::CameraFollow::KeepInside(x, y, 4, 3, {-10, -10}, {10, 10});
        CHECK(x == 0 && y == 0);
        x = -9; y = 9.5f;
        okay::CameraFollow::KeepInside(x, y, 4, 3, {-10, -10}, {10, 10});
        CHECK(x == -6 && y == 7);
        x = 50; y = 0;
        okay::CameraFollow::KeepInside(x, y, 4, 3, {0, 0}, {6, 20});
        CHECK(x == 3 && y == 3);
    }
    const fs::path proj = tmp / "TwoDProj";
    std::error_code ec;
    fs::create_directories(proj / "Assets" / "Scenes", ec);
    // a 4 x 2 picture: the left half red, the right half green; a tile set of two 2 x 2 tiles: red, then blue
    WriteBmp(proj / "Assets" / "Pictures" / "two.bmp", 4, 2, [](int x, int) { return x < 2 ? kRed : kGreen; });
    WriteBmp(proj / "Assets" / "tiles.bmp", 4, 2, [](int x, int) { return x < 2 ? kRed : kBlue; });
    WriteBmp(proj / "Assets" / "big.bmp", 640, 320, [](int, int) { return kGreen; });
    {   // a picture's size from its header, and RGBA written as a PNG by the engine's writer (no window, no editor)
        int pw = 0, ph = 0;
        CHECK(okay_picture_size((proj / "Assets" / "tiles.bmp").string().c_str(), &pw, &ph) == 1 && pw == 4 && ph == 2);
        CHECK(okay_picture_size((proj / "Assets" / "none.png").string().c_str(), &pw, &ph) == 0 && pw == 0);
        const unsigned char rgba[2 * 3 * 4] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
        const fs::path png = proj / "Assets" / "Made" / "small.png";
        CHECK(okay_picture_write_png(png.string().c_str(), 2, 3, rgba) == OKAY_OK);
        CHECK(okay_picture_size(png.string().c_str(), &pw, &ph) == 1 && pw == 2 && ph == 3);
        CHECK(okay_picture_write_png(png.string().c_str(), 0, 3, rgba) == OKAY_ERR_ARGUMENT && okay_picture_write_png(nullptr, 2, 3, rgba) == OKAY_ERR_ARGUMENT);
    }
    okay_engine* ed = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(ed != nullptr);
    if (!ed) return;
    CHECK(Num2(Run2(ed, "scene.new", "{\"template\":\"2d\",\"discard\":true}"), "ok") == 1.0);
    CHECK(Num2(Run2(ed, "object.delete", "{\"objects\":[\"Sprite\"]}"), "ok") == 1.0);   // the start's green box: our sprites alone
    float cam[6];
    CHECK(okay_view_camera(ed, cam) == OKAY_OK);
    okay_view_orbit(ed, -cam[3], -cam[4]);   // looked at straight on, as a 2D scene opens
    const int W = 200, H = 120;
    CHECK(okay_view_render(ed, W, H, OKAY_VIEW_EDITOR) != nullptr);

    // ---- a picture from the project becomes a sprite: its size from the picture, crisp, selected, one undo step
    const int s0 = Steps(ed);
    CHECK(okay_sprite_add_picture(ed, "Assets/Pictures/nothing.png") == OKAY_ERR);
    CHECK(okay_sprite_add_picture(ed, nullptr) == OKAY_ERR_ARGUMENT && okay_sprite_add_picture(nullptr, "x") == OKAY_ERR_ARGUMENT);
    CHECK(okay_sprite_add_picture(ed, (proj / "Assets" / "Pictures" / "two.bmp").string().c_str()) == OKAY_OK);   // a full path inside the project
    CHECK(Steps(ed) == s0 + 1);
    const std::string a = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    CHECK(!a.empty());
    CHECK(Prop(ed, a, "SpriteRenderer.texture") == "Assets/Pictures/two.bmp");   // kept relative to the project
    CHECK_NEAR(PropNum(ed, a, "SpriteRenderer.size.x"), 1.0, 1e-4);   // 4 x 2 pixels: grown to a 1-unit long side
    CHECK_NEAR(PropNum(ed, a, "SpriteRenderer.size.y"), 0.5, 1e-4);
    CHECK(Prop(ed, a, "SpriteRenderer.texFilter") == "Pixel");
    CHECK(okay_sprite_add_picture(ed, "Assets/big.bmp") == OKAY_OK);   // a big picture: shrunk to 4 units, smooth
    const std::string big = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    CHECK_NEAR(PropNum(ed, big, "SpriteRenderer.size.x"), 4.0, 1e-4);
    CHECK_NEAR(PropNum(ed, big, "SpriteRenderer.size.y"), 2.0, 1e-4);
    CHECK(Prop(ed, big, "SpriteRenderer.texFilter") == "Smooth");
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);   // one step takes it away
    CHECK(Run2(ed, "scene.hierarchy", "{}").find(big) == std::string::npos);

    // ---- drawn with its picture: red on the left, green on the right; flipped, the other way round
    Run2(ed, "editor.select", "{\"objects\":[\"" + a + "\"]}");
    CHECK(okay_view_frame_selected(ed) == OKAY_OK);
    const uint32_t* px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(px != nullptr);
    CHECK(Hue(px, W, W / 2 - 6, H / 2) == 'r' && Hue(px, W, W / 2 + 6, H / 2) == 'g');
    CHECK(Num2(Run2(ed, "component.set", "{\"object\":\"" + a + "\",\"path\":\"SpriteRenderer.flipX\",\"value\":true}"), "ok") == 1.0);
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2 - 6, H / 2) == 'g' && Hue(px, W, W / 2 + 6, H / 2) == 'r');
    Run2(ed, "component.set", "{\"object\":\"" + a + "\",\"path\":\"SpriteRenderer.flipX\",\"value\":false}");
    // a picture changed: the whole new picture, the sprite's height kept
    CHECK(okay_sprite_set_picture(ed, a.c_str(), "Assets/tiles.bmp") == OKAY_OK);
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2 + 6, H / 2) == 'b');
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Prop(ed, a, "SpriteRenderer.texture") == "Assets/Pictures/two.bmp");

    // ---- animation: the sheet's two frames (2 x 2 each); the first shows, the preview walks to the second
    const int s1 = Steps(ed);
    CHECK(okay_sprite_animate(ed, a.c_str(), 2, 1, 0, 8.0f, 1) == OKAY_OK);
    CHECK(Steps(ed) == s1 + 1);
    CHECK_NEAR(PropNum(ed, a, "SpriteRenderer.uvMax.x"), 0.5, 1e-5);
    CHECK_NEAR(PropNum(ed, a, "SpriteRenderer.size.x"), 0.5, 1e-4);   // one frame's shape (square) at the sprite's height
    CHECK_NEAR(PropNum(ed, a, "SpriteAnimator.atlasColumns"), 2.0, 1e-9);
    CHECK_NEAR(PropNum(ed, a, "SpriteAnimator.fps"), 8.0, 1e-6);
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2 - 3, H / 2) == 'r' && Hue(px, W, W / 2 + 3, H / 2) == 'r');
    CHECK(okay_view_preview(ed, 0.13f) == OKAY_OK);   // frame 1 at 8 a second
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2 - 3, H / 2) == 'g' && Hue(px, W, W / 2 + 3, H / 2) == 'g');
    CHECK(okay_view_preview(ed, 0.26f) == OKAY_OK);   // looped back to frame 0
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2, H / 2) == 'r');
    okay_view_preview(ed, -1.0f);
    CHECK(okay_sprite_animate(ed, a.c_str(), 2, 1, 0, 500.0f, 1) == OKAY_ERR_ARGUMENT);
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);   // the animation and the frame's shape go together
    CHECK_NEAR(PropNum(ed, a, "SpriteRenderer.uvMax.x"), 1.0, 1e-5);
    CHECK_NEAR(PropNum(ed, a, "SpriteRenderer.size.x"), 1.0, 1e-4);

    // ---- drawing order: In front / Behind inside the sorting layer, nothing to do is no step
    Run2(ed, "object.create", "{\"kind\":\"sprite\",\"name\":\"Other\"}");
    const std::string b = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    CHECK(okay_sprite_order(ed, a.c_str(), OKAY_ORDER_FRONT) == OKAY_OK);
    CHECK(PropNum(ed, a, "SpriteRenderer.sortOrder") > PropNum(ed, b, "SpriteRenderer.sortOrder"));
    const int s2 = Steps(ed);
    CHECK(okay_sprite_order(ed, a.c_str(), OKAY_ORDER_FRONT) == OKAY_OK && Steps(ed) == s2);   // already in front
    CHECK(okay_sprite_order(ed, a.c_str(), OKAY_ORDER_BACKWARD) == OKAY_OK);
    CHECK(PropNum(ed, a, "SpriteRenderer.sortOrder") < PropNum(ed, b, "SpriteRenderer.sortOrder") && Steps(ed) == s2 + 1);
    CHECK(okay_sprite_order(ed, a.c_str(), 9) == OKAY_ERR_ARGUMENT);
    CHECK(Num2(Run2(ed, "object.delete", "{\"objects\":[\"" + b + "\"]}"), "ok") == 1.0);

    // ---- layers: hidden is not drawn and cannot be tapped; locked is drawn and cannot be tapped
    Run2(ed, "editor.select", "{\"objects\":[\"" + a + "\"]}");
    CHECK(okay_view_layer(ed, 0, -1) == 0);
    CHECK(okay_view_layer(ed, 0, OKAY_LAYER_HIDDEN) == OKAY_LAYER_HIDDEN);
    CHECK(Text2(Run2(ed, "editor.selection", "{}"), "data.primary").empty() || Text2(Run2(ed, "editor.selection", "{}"), "data.primary") == "null");
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2 - 6, H / 2) == '-');
    CHECK(okay_view_pick(ed, (float)W / 2 - 6, (float)H / 2) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_view_layer(ed, 0, OKAY_LAYER_LOCKED) == OKAY_LAYER_LOCKED);
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, W / 2 - 6, H / 2) == 'r');
    CHECK(okay_view_pick(ed, (float)W / 2 - 6, (float)H / 2) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_view_layer(ed, 0, 0) == 0);
    CHECK(okay_view_pick(ed, (float)W / 2 - 6, (float)H / 2) == OKAY_OK);
    CHECK(Text2(Run2(ed, "editor.selection", "{}"), "data.primary") == a);
    CHECK(okay_view_layer(ed, 0, 8) == -1 && okay_view_layer(nullptr, 0, 0) == -1);

    // ---- "Make it fall": a box the sprite's size and a body gravity pulls, one step; undone together
    const int s3 = Steps(ed);
    CHECK(okay_sprite_make(ed, a.c_str(), OKAY_MAKE_FALL) == OKAY_OK);
    CHECK(Steps(ed) == s3 + 1);
    CHECK(Prop(ed, a, "Rigidbody2D.bodyType") == "Dynamic");
    CHECK_NEAR(PropNum(ed, a, "BoxCollider2D.size.x"), 1.0, 1e-4);
    CHECK_NEAR(PropNum(ed, a, "BoxCollider2D.size.y"), 0.5, 1e-4);
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Run2(ed, "object.inspect", "{\"object\":\"" + a + "\"}").find("Rigidbody2D") == std::string::npos);
    CHECK(okay_sprite_make(ed, a.c_str(), OKAY_MAKE_SOLID) == OKAY_OK);
    CHECK(Run2(ed, "object.inspect", "{\"object\":\"" + a + "\"}").find("BoxCollider2D") != std::string::npos);
    CHECK(okay_sprite_make(ed, a.c_str(), OKAY_MAKE_NOT_SOLID) == OKAY_OK);
    CHECK(Run2(ed, "object.inspect", "{\"object\":\"" + a + "\"}").find("BoxCollider2D") == std::string::npos);
    CHECK(okay_sprite_make(ed, a.c_str(), 0) == OKAY_ERR_ARGUMENT);

    // ---- a tile map cut from the tile set, painted by strokes
    CHECK(okay_tilemap_add(ed, "Assets/tiles.bmp", 2, 1, 8, 4) == OKAY_OK);
    const std::string m = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    int info[4] = {0, 0, 0, 0};
    float ts = 0;
    CHECK(okay_tilemap_info(ed, m.c_str(), info, &ts) == OKAY_OK && info[0] == 8 && info[1] == 4 && info[2] == 2 && info[3] == 1 && ts == 1.0f);
    CHECK(Prop(ed, m, "Tilemap.tileset") == "Assets/tiles.bmp");
    CHECK(okay_tilemap_info(ed, a.c_str(), info, nullptr) == OKAY_ERR_ARGUMENT);   // a sprite is not a tile map
    CHECK(okay_view_frame_selected(ed) == OKAY_OK);
    okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    float q[8];
    CHECK(okay_tilemap_cell_quad(ed, m.c_str(), 0, 0, 0, 0, q) == OKAY_OK);
    const float c0x = (q[0] + q[4]) * 0.5f, c0y = (q[1] + q[5]) * 0.5f;   // the middle of cell (0, 0) on the screen
    CHECK(q[1] > q[7]);   // the bottom of the cell is lower on the screen than its top
    int cell[2] = {-1, -1};
    CHECK(okay_tilemap_cell_at(ed, m.c_str(), c0x, c0y, cell) == OKAY_OK && cell[0] == 0 && cell[1] == 0);
    const int s4 = Steps(ed);
    CHECK(okay_tilemap_paint(ed, nullptr, 0) == -1);   // no stroke yet
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_OK);
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_ERR_REFUSED);
    const int first[] = {0, 0, 1, 1, 0, 2, 99, 99, 1};
    CHECK(okay_tilemap_paint(ed, first, 3) == 2);   // the cell off the map is left out
    const int again[] = {1, 0, 2, 2, 0, 1};
    CHECK(okay_tilemap_paint(ed, again, 2) == 1);   // one already that tile
    CHECK(okay_tilemap_paint_end(ed, 1) == OKAY_OK);
    CHECK(Steps(ed) == s4 + 1);   // the whole stroke is one step
    std::vector<int> tiles(64, -1);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 32);
    CHECK(tiles[0] == 1 && tiles[1] == 2 && tiles[2] == 1 && tiles[3] == 0 && tiles[8] == 0);
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, (int)c0x, (int)c0y) == 'r');
    CHECK(okay_tilemap_cell_quad(ed, m.c_str(), 1, 0, 1, 0, q) == OKAY_OK);
    CHECK(Hue(px, W, (int)((q[0] + q[4]) * 0.5f), (int)((q[1] + q[5]) * 0.5f)) == 'b');
    // a cancelled stroke (a second finger came down): the cells go back, no step
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_OK);
    const int wipe[] = {0, 0, 0, 5, 3, 2};
    CHECK(okay_tilemap_paint(ed, wipe, 2) == 2);
    CHECK(okay_tilemap_paint_end(ed, 0) == OKAY_OK);
    CHECK(Steps(ed) == s4 + 1);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 32 && tiles[0] == 1 && tiles[3 * 8 + 5] == 0);
    CHECK(okay_tilemap_paint_end(ed, 1) == OKAY_ERR_ARGUMENT);
    // Undo takes the stroke back, Redo brings it again
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 32 && tiles[0] == 0 && tiles[1] == 0);
    CHECK(Num2(Run2(ed, "undo.redo", "{}"), "ok") == 1.0);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 32 && tiles[0] == 1 && tiles[1] == 2);
    // a bigger map keeps its tiles
    CHECK(okay_tilemap_resize(ed, m.c_str(), 10, 4) == OKAY_OK);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 40 && tiles[0] == 1 && tiles[1] == 2 && tiles[2] == 1);
    CHECK(okay_tilemap_resize(ed, m.c_str(), 0, 4) == OKAY_ERR_ARGUMENT);
    // a tapped tile map is selected; hidden, it is not drawn
    Run2(ed, "editor.select", "{\"objects\":[]}");
    CHECK(okay_view_pick(ed, c0x, c0y) == OKAY_OK && Text2(Run2(ed, "editor.selection", "{}"), "data.primary") == m);
    CHECK(okay_view_layer(ed, OKAY_LAYER_TILE_MAPS, OKAY_LAYER_HIDDEN) == OKAY_LAYER_HIDDEN);
    px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(Hue(px, W, (int)c0x, (int)c0y) != 'r');
    okay_view_layer(ed, OKAY_LAYER_TILE_MAPS, 0);

    // ---- the ground: a row of solid tiles; a sprite made to fall lands on it while the game plays
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_OK);
    std::vector<int> row;
    for (int x = 0; x < 10; ++x) row.insert(row.end(), {x, 0, 1});
    CHECK(okay_tilemap_paint(ed, row.data(), 10) >= 7);
    CHECK(okay_tilemap_paint_end(ed, 1) == OKAY_OK);
    CHECK(okay_sprite_make(ed, m.c_str(), OKAY_MAKE_SOLID) == OKAY_OK);
    CHECK(Prop(ed, m, "TilemapCollider2D.enabled") != "" || Run2(ed, "object.inspect", "{\"object\":\"" + m + "\"}").find("TilemapCollider2D") != std::string::npos);
    CHECK(okay_sprite_make(ed, m.c_str(), OKAY_MAKE_FALL) == OKAY_ERR_REFUSED);
    const std::string mt = Run2(ed, "transform.get", "{\"object\":\"" + m + "\"}");
    const double ox = Num2(mt, "data.position.x"), oy = Num2(mt, "data.position.y");
    Run2(ed, "transform.set", "{\"object\":\"" + a + "\",\"position\":[" + std::to_string(ox + 3.0) + "," + std::to_string(oy + 4.0) + ",0]}");
    CHECK(okay_sprite_make(ed, a.c_str(), OKAY_MAKE_FALL) == OKAY_OK);
    // ---- the game camera kept inside the level
    CHECK(okay_camera2d_bounds(ed, 1) == OKAY_OK);
    const std::string camId = Text2(Run2(ed, "scene.find", "{\"component\":\"Camera\"}"), "data.objects.0.id");
    if (!camId.empty()) {
        CHECK(Prop(ed, camId, "CameraFollow.keepInside") == "true");
        CHECK(PropNum(ed, camId, "CameraFollow.boundsMin.x") <= ox + 1e-4 && PropNum(ed, camId, "CameraFollow.boundsMax.x") >= ox + 10 - 1e-4);
    }
    // ---- kept in the scene file: the tile set, the tiles, the animation, the camera's box
    CHECK(okay_sprite_animate(ed, a.c_str(), 2, 1, 0, 6.0f, 0) == OKAY_OK);
    const fs::path scene = proj / "Assets" / "Scenes" / "TwoD.okayscene";
    CHECK(Num2(Run2(ed, "scene.save", "{\"path\":\"" + scene.generic_string() + "\"}"), "ok") == 1.0);
    CHECK(Num2(Run2(ed, "play.start", "{}"), "ok") == 1.0);
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_ERR_REFUSED);   // no painting while the game plays
    CHECK(okay_sprite_add_picture(ed, "Assets/tiles.bmp") == OKAY_ERR_REFUSED);
    Run2(ed, "play.step", "{\"frames\":150,\"dt\":0.0166667}");
    const double fy = Num2(Run2(ed, "transform.get", "{\"object\":\"" + a + "\"}"), "data.position.y");
    CHECK(fy > oy + 1.0 && fy < oy + 1.8);   // resting on the tiles' top (oy + 1), not fallen through
    Run2(ed, "play.stop", "{}");
    okay_engine_destroy(ed);
    okay_engine* re = okay_editor_open(proj.string().c_str(), scene.string().c_str());
    CHECK(re != nullptr);
    if (!re) return;
    const std::string m2 = Text2(Run2(re, "scene.find", "{\"name\":\"Tile Map\"}"), "data.objects.0.id");
    CHECK(Prop(re, m2, "Tilemap.tileset") == "Assets/tiles.bmp");
    CHECK_NEAR(PropNum(re, m2, "Tilemap.tileColumns"), 2.0, 1e-9);
    CHECK(okay_tilemap_tiles(re, m2.c_str(), tiles.data(), (int)tiles.size()) == 40 && tiles[0] == 1 && tiles[1] == 1);
    CHECK(Run2(re, "object.inspect", "{\"object\":\"" + m2 + "\"}").find("TilemapCollider2D") != std::string::npos);
    const std::string a2 = Text2(Run2(re, "scene.find", "{\"name\":\"two\"}"), "data.objects.0.id");
    CHECK_NEAR(PropNum(re, a2, "SpriteAnimator.fps"), 6.0, 1e-5);
    CHECK(Prop(re, a2, "SpriteAnimator.loop") == "false");
    if (!camId.empty()) CHECK(Prop(re, camId, "CameraFollow.keepInside") == "true");
    CHECK(okay_tilemap_add(re, "Assets/tiles.bmp", 0, 1, 4, 4) == OKAY_ERR_ARGUMENT);
    CHECK(okay_tilemap_add(re, nullptr, 1, 1, 4, 4) == OKAY_OK);   // no tile set: coloured tiles
    okay_engine_destroy(re);
    TestEditor2DMore(tmp);
}

// Tile maps that grow when painted past their edge, a tile turned and flipped on its own, several tile maps in a drawing
// order (moved, hidden one by one), and a sprite's animation clips by name (kept in the scene file, played at the start).
static void TestEditor2DMore(const fs::path& tmp) {
    const fs::path proj = tmp / "TwoDMoreProj";
    std::error_code ec;
    fs::create_directories(proj / "Assets" / "Scenes", ec);
    // one tile of 4 x 4 pixels: top-left red, top-right green, bottom-left blue, bottom-right red
    WriteBmp(proj / "Assets" / "one.bmp", 4, 4, [](int x, int y) { return y < 2 ? (x < 2 ? kRed : kGreen) : (x < 2 ? kBlue : kRed); });
    // a sprite sheet of 4 frames across and 2 rows
    WriteBmp(proj / "Assets" / "sheet.bmp", 8, 4, [](int x, int y) { return y >= 2 ? kGreen : (x / 2 == 1 ? kGreen : x / 2 == 2 ? kBlue : kRed); });
    okay_engine* ed = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(ed != nullptr);
    if (!ed) return;
    CHECK(Num2(Run2(ed, "scene.new", "{\"template\":\"2d\",\"discard\":true}"), "ok") == 1.0);
    CHECK(Num2(Run2(ed, "object.delete", "{\"objects\":[\"Sprite\"]}"), "ok") == 1.0);
    float cam[6];
    CHECK(okay_view_camera(ed, cam) == OKAY_OK);
    okay_view_orbit(ed, -cam[3], -cam[4]);
    const int W = 240, H = 160;
    int info[4];

    // ---- a map grows inside a stroke: one undo step, the tiles stay where they are in the world
    CHECK(okay_tilemap_add(ed, "Assets/one.bmp", 1, 1, 4, 3) == OKAY_OK);
    const std::string m = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    const std::string t0 = Run2(ed, "transform.get", "{\"object\":\"" + m + "\"}");
    const double ox = Num2(t0, "data.position.x"), oy = Num2(t0, "data.position.y");
    const int s0 = Steps(ed);
    CHECK(okay_tilemap_grow(ed, m.c_str(), -1, 0, 0, 0) == OKAY_ERR_ARGUMENT);
    CHECK(okay_tilemap_grow(ed, m.c_str(), 2000, 0, 0, 0) == OKAY_ERR_REFUSED);
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_OK);
    const int a[] = {1, 1, 1};
    CHECK(okay_tilemap_paint(ed, a, 1) == 1);
    CHECK(okay_tilemap_grow(ed, m.c_str(), 2, 1, 0, 3) == OKAY_OK);   // two to the left, one below, three above
    CHECK(okay_tilemap_info(ed, m.c_str(), info, nullptr) == OKAY_OK && info[0] == 6 && info[1] == 7);
    std::vector<int> tiles(64, -1);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 42);
    CHECK(tiles[2 * 6 + 3] == 1 && tiles[1 * 6 + 1] == 0);   // the painted tile is now at (3, 2)
    const int b[] = {0, 0, 1 | OKAY_TILE_FLIP_H, 9, 9, 1 | OKAY_TILE_TRANSPOSE | OKAY_TILE_FLIP_V};   // the second is past the edge: left out
    CHECK(okay_tilemap_paint(ed, b, 2) == 1);
    CHECK(okay_tilemap_paint_end(ed, 1) == OKAY_OK);
    CHECK(Steps(ed) == s0 + 1);
    const std::string t1 = Run2(ed, "transform.get", "{\"object\":\"" + m + "\"}");
    CHECK_NEAR(Num2(t1, "data.position.x"), ox - 2.0, 1e-4);
    CHECK_NEAR(Num2(t1, "data.position.y"), oy - 1.0, 1e-4);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 42 && tiles[0] == (1 | OKAY_TILE_FLIP_H) && (tiles[0] & OKAY_TILE_ID_MASK) == 1);
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);   // one Undo takes back the growing and the painting
    CHECK(okay_tilemap_info(ed, m.c_str(), info, nullptr) == OKAY_OK && info[0] == 4 && info[1] == 3);
    CHECK_NEAR(Num2(Run2(ed, "transform.get", "{\"object\":\"" + m + "\"}"), "data.position.x"), ox, 1e-4);
    CHECK(Num2(Run2(ed, "undo.redo", "{}"), "ok") == 1.0);
    CHECK(okay_tilemap_info(ed, m.c_str(), info, nullptr) == OKAY_OK && info[0] == 6 && info[1] == 7);
    // a cancelled stroke shrinks it back
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_OK);
    CHECK(okay_tilemap_grow(ed, m.c_str(), 1, 1, 1, 1) == OKAY_OK);
    CHECK(okay_tilemap_paint_end(ed, 0) == OKAY_OK);
    CHECK(okay_tilemap_info(ed, m.c_str(), info, nullptr) == OKAY_OK && info[0] == 6 && info[1] == 7);
    CHECK_NEAR(Num2(Run2(ed, "transform.get", "{\"object\":\"" + m + "\"}"), "data.position.x"), ox - 2.0, 1e-4);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 42 && tiles[0] == (1 | OKAY_TILE_FLIP_H) && tiles[2 * 6 + 3] == 1);
    // on its own a grow is one step too; the desktop's resize keeps the turns
    const int s1 = Steps(ed);
    CHECK(okay_tilemap_grow(ed, m.c_str(), 0, 0, 1, 0) == OKAY_OK && Steps(ed) == s1 + 1);
    CHECK(okay_tilemap_grow(ed, m.c_str(), 0, 0, 0, 0) == OKAY_OK && Steps(ed) == s1 + 1);
    CHECK(okay_tilemap_resize(ed, m.c_str(), 6, 7) == OKAY_OK);
    CHECK(okay_tilemap_tiles(ed, m.c_str(), tiles.data(), (int)tiles.size()) == 42 && tiles[0] == (1 | OKAY_TILE_FLIP_H));

    // ---- turned tiles are drawn turned: the one tile (red, green / blue, red) as cut, flipped, and turned to the right
    CHECK(okay_tilemap_resize(ed, m.c_str(), 3, 1) == OKAY_OK);
    CHECK(okay_tilemap_paint_begin(ed, m.c_str()) == OKAY_OK);
    const int c[] = {0, 0, 1, 1, 0, 1 | OKAY_TILE_FLIP_H, 2, 0, 1 | OKAY_TILE_TRANSPOSE | OKAY_TILE_FLIP_V};
    CHECK(okay_tilemap_paint(ed, c, 3) == 3);
    CHECK(okay_tilemap_paint_end(ed, 1) == OKAY_OK);
    CHECK(okay_view_frame_selected(ed) == OKAY_OK);
    const uint32_t* px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(px != nullptr);
    if (px) {
        auto corner = [&](int cx, int which) {   // a point a quarter in from a corner of cell (cx, 0): 0 = TL, 1 = TR, 2 = BL
            float q[8];
            CHECK(okay_tilemap_cell_quad(ed, m.c_str(), cx, 0, cx, 0, q) == OKAY_OK);
            const float mx = (q[0] + q[4]) * 0.5f, my = (q[1] + q[5]) * 0.5f;
            const float ex = which == 0 ? q[6] : which == 1 ? q[4] : q[0], ey = which == 0 ? q[7] : which == 1 ? q[5] : q[1];
            return Hue(px, W, (int)(ex + (mx - ex) * 0.5f), (int)(ey + (my - ey) * 0.5f));
        };
        CHECK(corner(0, 0) == 'r' && corner(0, 1) == 'g' && corner(0, 2) == 'b');   // as cut
        CHECK(corner(1, 0) == 'g' && corner(1, 1) == 'r' && corner(1, 2) == 'r');   // flipped left to right
        CHECK(corner(2, 0) == 'b' && corner(2, 1) == 'r' && corner(2, 2) == 'r');   // a quarter turn to the right: the bottom-left goes up
    }
    {   // the turns on their own: as cut reads the picture as the player always did, and the eight are all different
        float uv[4][2];
        okay::Tilemap::TileCornerUv(0, 0, 0, 1, 1, uv);
        CHECK(uv[0][0] == 0 && uv[0][1] == 1 && uv[2][0] == 1 && uv[2][1] == 0);
        int seen[8] = {0};
        for (int f = 0; f < 8; ++f) {
            okay::Tilemap::TileCornerUv(f, 0, 0, 1, 1, uv);
            seen[f] = (int)(uv[0][0] * 1 + uv[0][1] * 2 + uv[1][0] * 4 + uv[1][1] * 8 + 0.5f);
            for (int g = 0; g < f; ++g) CHECK(seen[g] != seen[f]);
        }
    }

    // ---- several tile maps: a drawing order, one at a time shown or hidden
    CHECK(okay_tilemap_add(ed, "Assets/one.bmp", 1, 1, 3, 1) == OKAY_OK);
    const std::string m2 = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    std::vector<char> list(512, 0);
    const int len = okay_tilemap_list(ed, list.data(), (int)list.size());
    CHECK(len == (int)std::strlen(list.data()) && std::string(list.data()).find(m + "\t") == 0 && std::string(list.data()).find("\n" + m2 + "\t") != std::string::npos);
    CHECK(okay_tilemap_order(ed, m2.c_str(), 1) == OKAY_ERR_REFUSED);   // already the front one
    const int s2 = Steps(ed);
    CHECK(okay_tilemap_order(ed, m2.c_str(), -1) == OKAY_OK && Steps(ed) == s2 + 1);
    list.assign(512, 0);
    okay_tilemap_list(ed, list.data(), (int)list.size());
    CHECK(std::string(list.data()).find(m2 + "\t") == 0);
    CHECK(Num2(Run2(ed, "undo.undo", "{}"), "ok") == 1.0);
    list.assign(512, 0);
    okay_tilemap_list(ed, list.data(), (int)list.size());
    CHECK(std::string(list.data()).find(m + "\t") == 0);
    CHECK(okay_tilemap_hidden(ed, m.c_str(), -1) == 0);
    CHECK(okay_tilemap_hidden(ed, m.c_str(), 1) == 1);
    list.assign(512, 0);
    okay_tilemap_list(ed, list.data(), (int)list.size());
    {
        const std::string t(list.data());
        CHECK(t.find(m + "\t") == 0 && t.substr(0, t.find('\n')).back() == '1');
    }
    CHECK(okay_tilemap_hidden(ed, "no such object", 1) == -1);
    okay_tilemap_hidden(ed, m.c_str(), 0);

    // ---- a sprite's animation clips by name
    CHECK(okay_sprite_add_picture(ed, "Assets/sheet.bmp") == OKAY_OK);
    const std::string sp = Text2(Run2(ed, "editor.selection", "{}"), "data.primary");
    CHECK(okay_sprite_set_clips(ed, sp.c_str(), "\nrun\t0\t0\t0\t8\t1\n") == OKAY_ERR_REFUSED);   // not animated yet
    CHECK(okay_sprite_animate(ed, sp.c_str(), 4, 2, 0, 8.0f, 1) == OKAY_OK);
    const int s3 = Steps(ed);
    CHECK(okay_sprite_set_clips(ed, sp.c_str(), "run\nidle\t0\t0\t1\t4\t1\nrun\t0\t1\t3\t10\t1\nrun\t0\t0\t2\t8\t1\n") == OKAY_ERR_ARGUMENT);   // two called run
    CHECK(okay_sprite_set_clips(ed, sp.c_str(), "jump\nidle\t0\t0\t1\t4\t1\n") == OKAY_ERR_ARGUMENT);   // the start clip is not there
    CHECK(okay_sprite_set_clips(ed, sp.c_str(), "\nidle\t5\t0\t1\t4\t1\n") == OKAY_ERR_ARGUMENT);   // a row not on the sheet
    CHECK(okay_sprite_set_clips(ed, sp.c_str(), "\n\t0\t0\t1\t4\t1\n") == OKAY_ERR_ARGUMENT);   // no name
    CHECK(Steps(ed) == s3);
    CHECK(okay_sprite_set_clips(ed, sp.c_str(), "run\nidle\t0\t0\t1\t4\t1\nrun\t1\t1\t3\t10\t1\n") == OKAY_OK);
    CHECK(Steps(ed) == s3 + 1);
    std::vector<char> clips(512, 0);
    const int cl = okay_sprite_clips(ed, sp.c_str(), clips.data(), (int)clips.size());
    CHECK(cl == (int)std::strlen(clips.data()));
    CHECK(std::string(clips.data()) == "run\nidle\t0\t0\t1\t4\t1\nrun\t1\t1\t3\t10\t1\n");
    const fs::path scene = proj / "Assets" / "Scenes" / "More.okayscene";
    CHECK(Num2(Run2(ed, "scene.save", "{\"path\":\"" + scene.generic_string() + "\"}"), "ok") == 1.0);
    // the game starts with the clip named: row 1, the row's second frame is what the sprite shows
    CHECK(Num2(Run2(ed, "play.start", "{}"), "ok") == 1.0);
    Run2(ed, "play.step", "{\"frames\":2,\"dt\":0.0166667}");
    CHECK_NEAR(PropNum(ed, sp, "SpriteRenderer.uvMin.x"), 0.25, 1e-5);
    CHECK_NEAR(PropNum(ed, sp, "SpriteRenderer.uvMin.y"), 0.5, 1e-5);
    Run2(ed, "play.stop", "{}");
    okay_engine_destroy(ed);

    // ---- kept in the scene file: the turns, the clips and the start clip; and a file without the turns still loads
    okay_engine* re = okay_editor_open(proj.string().c_str(), scene.string().c_str());
    CHECK(re != nullptr);
    if (!re) return;
    const std::string found = Text2(Run2(re, "scene.find", "{\"component\":\"Tilemap\"}"), "data.objects.0.id");
    CHECK(!found.empty());
    CHECK(okay_tilemap_info(re, found.c_str(), info, nullptr) == OKAY_OK && info[0] == 3 && info[1] == 1);
    CHECK(okay_tilemap_tiles(re, found.c_str(), tiles.data(), 3) == 3 && tiles[0] == 1 && tiles[1] == (1 | OKAY_TILE_FLIP_H) &&
          tiles[2] == (1 | OKAY_TILE_TRANSPOSE | OKAY_TILE_FLIP_V));
    const std::string sp2 = Text2(Run2(re, "scene.find", "{\"component\":\"SpriteAnimator\"}"), "data.objects.0.id");
    std::vector<char> clips2(512, 0);
    CHECK(okay_sprite_clips(re, sp2.c_str(), clips2.data(), (int)clips2.size()) > 0);
    CHECK(std::string(clips2.data()) == "run\nidle\t0\t0\t1\t4\t1\nrun\t1\t1\t3\t10\t1\n");
    okay_engine_destroy(re);
    {   // this map's line as an older build wrote it: no turns
        std::ifstream in(scene, std::ios::binary);
        std::string whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::size_t at = whole.find(" turns ");
        CHECK(at != std::string::npos);
        if (at == std::string::npos) return;
        whole.erase(at, whole.find('\n', at) - at);
        const fs::path oldScene = proj / "Assets" / "Scenes" / "Old.okayscene";
        std::ofstream(oldScene, std::ios::binary) << whole;
        okay_engine* oe = okay_editor_open(proj.string().c_str(), oldScene.string().c_str());
        CHECK(oe != nullptr);
        if (oe) {
            const std::string om = Text2(Run2(oe, "scene.find", "{\"component\":\"Tilemap\"}"), "data.objects.0.id");
            CHECK(okay_tilemap_info(oe, om.c_str(), info, nullptr) == OKAY_OK && info[0] == 3);
            CHECK(okay_tilemap_tiles(oe, om.c_str(), tiles.data(), 3) == 3 && tiles[0] == 1 && tiles[1] == 1 && tiles[2] == 1);   // no turns: as cut
            okay_engine_destroy(oe);
        }
    }
}
