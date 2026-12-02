//! 2D in the touch editor ([`okay::launcher_app::editor::EditorView`]'s 2D part, `editor/twod.rs`) on a project made from the
//! Platformer starter, through the Engine C interface: the starter pictures written, one made into a sprite, a tile map cut
//! from the starter tiles and painted by a finger's stroke (down, moved, lifted) as one undo step, Undo reading the cells
//! again, the layers' switches, In front, Solid and Falls, an animation, the snap step and the camera kept in the level.
mod common;
use common::turn;
use okay::ffi;
use okay::launcher_app::editor::twod::{self, PictureFor};
use okay::launcher_app::editor::EditorView;
use std::fs;

#[test]
fn make_a_2d_level_like_a_finger_would() {
    let _t = turn();
    let base = std::env::temp_dir().join(format!("okay_rust_editor2d_{}", std::process::id()));
    let _ = fs::remove_dir_all(&base);
    fs::create_dir_all(&base).unwrap();
    let mut launcher = okay::Launcher::open(Some(&base)).unwrap();
    let dir = launcher.create_project("Hills", Some("Platformer")).unwrap();
    let mut v = EditorView::default();
    v.open(Some(("Hills", &dir))).unwrap();
    assert!(v.is_2d, "the Platformer starter is a 2D scene");
    // the Add sheet offers a photo, a picture and a tile map in a 2D scene
    v.read_add_items();
    for id in ["app2d:photo", "app2d:picture", "app2d:tilemap"] {
        assert!(v.add_items.iter().any(|i| i.id == id && i.group == "Sprites"), "{}", id);
    }

    // the starter pictures, and a sprite of the hero (one undo step, selected, a note with Undo)
    assert!(v.make_starter_pictures(), "{}", v.message);
    let pics = twod::pictures_in(&dir, 50);
    assert!(
        pics.contains(&"Assets/Pictures/Starter Hero.png".to_string()) && pics.contains(&"Assets/Pictures/Starter Tiles.png".to_string())
    );
    assert_eq!(v.picture_size("Assets/Pictures/Starter Tiles.png"), Some((128, 32)));
    let rows = v.rows.len();
    assert!(v.use_picture("Assets/Pictures/Starter Hero.png", PictureFor::NewSprite), "{}", v.message);
    assert_eq!(v.rows.len(), rows + 1);
    assert!(v.selected_sprite());
    let o = v.inspected.clone().unwrap();
    assert_eq!(twod::prop_text(&o, "SpriteRenderer", "texture"), "Assets/Pictures/Starter Hero.png");
    assert!(v.snack.as_ref().is_some_and(|s| s.undo && s.text.starts_with("Added Starter Hero")));
    // a picture from outside the project (a phone's photo) is copied into Assets/Pictures first
    let outside = base.join("photo.png");
    let (w, h, px) = twod::starter_hero();
    okay::Engine::write_png(&outside.to_string_lossy(), w as i32, h as i32, &px).unwrap();
    assert!(v.use_picture(&outside.to_string_lossy(), PictureFor::Sprite), "{}", v.message);
    assert!(dir.join("Assets/Pictures/photo.png").is_file());
    let o = v.inspected.clone().unwrap();
    assert_eq!(twod::prop_text(&o, "SpriteRenderer", "texture"), "Assets/Pictures/photo.png");

    // In front, Solid, Falls, an animation of the sheet's four frames
    assert!(v.order(true, true), "{}", v.message);
    assert!(v.make(ffi::OKAY_MAKE_FALL), "{}", v.message);
    let o = v.inspected.clone().unwrap();
    assert!(twod::has_part(&o, "Rigidbody2D") && twod::has_part(&o, "BoxCollider2D"));
    assert!(v.animate(4, 1, 0, 10.0, true), "{}", v.message);
    let o = v.inspected.clone().unwrap();
    assert_eq!(twod::prop_num(&o, "SpriteAnimator", "atlasColumns"), Some(4.0));
    v.open_animation();
    assert!(matches!(v.twod.panel, Some(twod::Panel2D::Animate { cols: 4, rows: 1, .. })));
    v.twod.panel = None;
    assert!(v.flip(true));
    assert!(twod::prop_bool(&v.inspected.clone().unwrap(), "SpriteRenderer", "flipX"));
    assert!(v.set_layer(1));
    assert_eq!(v.sprite_layer(), Some(1));

    // a tile map cut from the starter tiles: painting starts on it
    assert!(v.use_picture("Assets/Pictures/Starter Tiles.png", PictureFor::NewTileMap));
    match v.twod.panel.clone() {
        Some(twod::Panel2D::TileSet { cols, rows, .. }) => assert_eq!((cols, rows), (8, 2)), // 16-pixel tiles, guessed
        other => panic!("the cutting panel: {:?}", other),
    }
    v.twod.panel = None;
    assert!(v.add_tilemap(Some("Assets/Pictures/Starter Tiles.png"), 8, 2), "{}", v.message);
    assert!(v.selected_tilemap());
    let p = v.twod.paint.clone().expect("painting starts on a new tile map");
    assert_eq!((p.info.width, p.info.height, p.info.columns, p.info.rows), (24, 12, 8, 2));
    assert!(p.grid.tiles.iter().all(|t| *t == 0));
    // the picture at a phone's size, the map in view
    v.frame_selected();
    let _ = v.picture(390, 600, 1.0);
    // a finger: down on cell (2, 3), moved to (6, 3), lifted: five cells, one undo step
    let centre = |v: &mut EditorView, c: (i32, i32)| {
        v.twod.paint.as_mut().unwrap().cursor = Some(c);
        let q = v.paint_cursor_quad().expect("the cell is on the screen");
        ((q[0] + q[4]) * 0.5, (q[1] + q[5]) * 0.5)
    };
    v.twod.paint.as_mut().unwrap().tile = 4;
    let a = centre(&mut v, (2, 3));
    let b = centre(&mut v, (6, 3));
    let steps = v.can_undo;
    v.paint_down(a.0, a.1);
    v.paint_move((a.0 + b.0) * 0.5, a.1);
    v.paint_move(b.0, b.1);
    v.paint_up();
    assert!(steps || v.can_undo);
    let g = v.twod.paint.as_ref().unwrap().grid.clone();
    for x in 2..=6 {
        assert_eq!(g.get(x, 3), 4, "cell {} painted", x);
    }
    assert_eq!(g.get(1, 3), 0);
    assert_eq!(g.get(7, 3), 0);
    // Undo takes the whole stroke back, and the painter reads the cells again
    assert!(v.undo(), "{}", v.message);
    assert!(v.twod.paint.as_ref().unwrap().grid.tiles.iter().all(|t| *t == 0));
    assert!(v.redo());
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(4, 3), 4);
    // Fill from an empty cell paints the empty area; Pick takes the tile under the finger
    v.twod.paint.as_mut().unwrap().brush = okay::launcher_app::editor::tilemap::Brush::Pick;
    let c = centre(&mut v, (4, 3));
    v.paint_down(c.0, c.1);
    v.paint_up();
    let p = v.twod.paint.clone().unwrap();
    assert_eq!((p.tile, p.brush), (4, okay::launcher_app::editor::tilemap::Brush::Paint));
    // a second finger cancels a stroke: nothing changes
    let d = centre(&mut v, (10, 8));
    v.paint_down(d.0, d.1);
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(10, 8), 4);
    v.paint_cancel();
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(10, 8), 0);
    v.paint_stop();
    assert!(v.twod.paint.is_none());
    // a bigger map, solid
    assert!(v.tilemap_resize(30, 12), "{}", v.message);
    assert_eq!(v.tilemap_size(), Some((30, 12)));
    assert!(v.make(ffi::OKAY_MAKE_SOLID), "{}", v.message);
    assert!(twod::has_part(&v.inspected.clone().unwrap(), "TilemapCollider2D"));

    // the layers' switches (editor only)
    v.set_layer_flags(twod::TILE_MAPS.0, true, false);
    assert_eq!(v.layer_flags(twod::TILE_MAPS.0), (true, false));
    v.set_layer_flags(twod::TILE_MAPS.0, false, false);
    assert_eq!(v.layer_flags(twod::TILE_MAPS.0), (false, false));

    // the snap step, and the camera kept in the level
    v.set_snap_step(0.5);
    assert_eq!(v.snap_step(), 0.5);
    assert!(!v.camera_bounded());
    assert!(v.camera_bounds(true), "{}", v.message);
    assert!(v.camera_bounded());
    assert!(v.save(), "{}", v.message);
    v.close();
    let _ = fs::remove_dir_all(&base);
}

/// Tile maps that grow, a tile turned and flipped, tile maps in an order, and animation clips by name: as a finger and the
/// buttons would, then saved and opened again.
#[test]
fn grow_turn_order_and_name_clips_like_a_finger_would() {
    use okay::launcher_app::editor::tilemap::{self, Brush, Turn};
    let _t = turn();
    let base = std::env::temp_dir().join(format!("okay_rust_editor2d_more_{}", std::process::id()));
    let _ = fs::remove_dir_all(&base);
    fs::create_dir_all(&base).unwrap();
    let mut launcher = okay::Launcher::open(Some(&base)).unwrap();
    let dir = launcher.create_project("Caves", Some("Platformer")).unwrap();
    let mut v = EditorView::default();
    v.open(Some(("Caves", &dir))).unwrap();
    assert!(v.make_starter_pictures(), "{}", v.message);
    assert!(v.add_tilemap(Some("Assets/Pictures/Starter Tiles.png"), 8, 2), "{}", v.message);
    let first = v.selected.clone().unwrap();
    v.frame_selected();
    let _ = v.picture(390, 600, 1.0);
    let centre = |v: &mut EditorView, c: (i32, i32)| {
        v.twod.paint.as_mut().unwrap().cursor = Some(c);
        let q = v.paint_cursor_quad().expect("the cell is on the screen");
        ((q[0] + q[4]) * 0.5, (q[1] + q[5]) * 0.5)
    };
    v.twod.paint.as_mut().unwrap().tile = 4;

    // a stroke that starts two tiles left of the map and ends above it: the map grows, one Undo takes it all back
    let a = centre(&mut v, (-2, 3));
    let b = centre(&mut v, (-2, 14));
    v.paint_down(a.0, a.1);
    v.paint_move(b.0, b.1);
    v.paint_up();
    let p = v.twod.paint.clone().unwrap();
    assert_eq!((p.grid.width, p.grid.height), (26, 15), "grew two to the left and three up");
    assert_eq!((p.info.width, p.info.height), (26, 15));
    assert_eq!(v.tilemap_size(), Some((26, 15)));
    for y in 3..=14 {
        assert_eq!(p.grid.get(0, y + 0), 4, "the stroke's tile at row {}", y);
    }
    assert_eq!(p.grid.get(0, 2), 0);
    assert_eq!(p.grid.get(1, 3), 0);
    assert!(v.undo(), "{}", v.message);
    assert_eq!(v.tilemap_size(), Some((24, 12)), "one Undo takes the growing back with the painting");
    assert!(v.twod.paint.as_ref().unwrap().grid.tiles.iter().all(|t| *t == 0));
    assert!(v.redo());
    assert_eq!(v.tilemap_size(), Some((26, 15)));
    // a second finger takes back a stroke that grew the map: the size too
    let c = centre(&mut v, (30, 1));
    v.paint_down(c.0, c.1);
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.width, 31);
    v.paint_cancel();
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.width, 26);
    assert_eq!(v.tilemap_size(), Some((26, 15)));

    // the tile being painted turned to the right, painted; the Turn tool then flips the placed tile
    v.paint_turn(Turn::Right);
    assert_eq!(v.twod.paint.as_ref().unwrap().turn, tilemap::rotate_right(0));
    let d = centre(&mut v, (5, 5));
    v.paint_down(d.0, d.1);
    v.paint_up();
    let want = tilemap::with_turn(4, tilemap::rotate_right(0));
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(5, 5), want);
    {
        let p = v.twod.paint.as_mut().unwrap();
        p.brush = Brush::Turn;
        p.action = Turn::FlipAcross;
    }
    v.paint_down(d.0, d.1);
    v.paint_up();
    let want2 = tilemap::with_turn(4, tilemap::flip_across(tilemap::rotate_right(0)));
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(5, 5), want2);
    let e = centre(&mut v, (8, 8)); // an empty cell: the Turn tool does nothing there
    v.paint_down(e.0, e.1);
    v.paint_up();
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(8, 8), 0);
    assert!(v.undo());
    assert_eq!(v.twod.paint.as_ref().unwrap().grid.get(5, 5), want, "Undo turns it back");
    assert!(v.redo());
    // the picture with the turned tile, to look at
    let (w, h, scale) = (390, 600, 1.0);
    let (px, pw, ph, _) = v.picture(w, h, scale);
    assert!(pw > 0 && ph > 0 && !px.is_empty() || v.picture(w, h + 1, scale).1 > 0);
    v.paint_stop();

    // a second tile map, then the drawing order and hiding one at a time
    assert!(v.add_tilemap(None, 1, 1), "{}", v.message);
    let second = v.selected.clone().unwrap();
    v.paint_stop();
    let maps = v.tile_maps();
    assert_eq!(maps.iter().map(|m| m.0.clone()).collect::<Vec<_>>(), vec![first.clone(), second.clone()], "the first made is at the back");
    assert!(!v.move_tile_map(&second, 1), "already in front"); // refused: the reason is said
    assert!(!v.message.is_empty());
    assert!(v.move_tile_map(&first, 1), "{}", v.message);
    assert_eq!(v.tile_maps().iter().map(|m| m.0.clone()).collect::<Vec<_>>(), vec![second.clone(), first.clone()]);
    assert!(v.undo());
    assert_eq!(v.tile_maps()[0].0, first, "Undo puts the order back");
    assert!(v.tile_maps().iter().all(|m| !m.2));
    v.hide_tile_map(&second, true);
    assert_eq!(v.tile_maps().iter().map(|m| m.2).collect::<Vec<_>>(), vec![false, true]);
    v.hide_tile_map(&second, false);
    assert!(v.tile_maps().iter().all(|m| !m.2));

    // animation clips by name on the hero's sheet
    assert!(v.use_picture("Assets/Pictures/Starter Hero.png", PictureFor::NewSprite), "{}", v.message);
    assert!(v.animate(4, 1, 0, 8.0, true), "{}", v.message);
    assert_eq!(v.sheet_frames(), (4, 1));
    let clip = |name: &str, first: i32, count: i32| twod::Clip { name: name.into(), row: 0, first, count, fps: 6.0, looped: true };
    assert!(v.save_clip(None, &clip("idle", 0, 2)), "{}", v.message);
    assert!(v.save_clip(None, &clip("run", 2, 0)), "{}", v.message);
    assert!(!v.save_clip(None, &clip("RUN", 0, 1)), "the same name in another case is the same name");
    assert_eq!(v.message, "Another clip already has that name.");
    assert!(!v.save_clip(None, &clip("  ", 0, 1)));
    assert!(v.set_start_clip(Some("run")), "{}", v.message);
    let c = v.clips_now();
    assert_eq!(c.start, "run");
    assert_eq!(c.names(), vec!["idle", "run"]);
    assert_eq!((c.list[1].first, c.list[1].count), (2, 0));
    // a clip renamed keeps being the one that plays first; a clip off the sheet is brought back onto it
    assert!(v.save_clip(Some(1), &twod::Clip { name: "dash".into(), first: 9, ..clip("dash", 0, 0) }), "{}", v.message);
    let c = v.clips_now();
    assert_eq!((c.start.as_str(), c.list[1].name.as_str(), c.list[1].first), ("dash", "dash", 3));
    assert!(v.delete_clip(0));
    assert_eq!(v.clips_now().names(), vec!["dash"]);
    assert!(v.delete_clip(0));
    assert_eq!(v.clips_now(), twod::Clips::default(), "the start clip goes with its clip");
    assert!(v.save_clip(None, &clip("idle", 0, 2)));
    assert!(v.save_clip(None, &clip("run", 2, 0)));
    assert!(v.set_start_clip(Some("run")));
    let sprite = v.selected.clone().unwrap();

    // saved, closed and opened again: the grown map, its turned tile, the order and the clips are all still there
    assert!(v.save(), "{}", v.message);
    v.close();
    let mut r = EditorView::default();
    r.open(Some(("Caves", &dir))).unwrap();
    let maps = r.tile_maps();
    assert_eq!(maps.len(), 2);
    assert!(r.select(&maps[0].0));
    assert!(r.paint_start());
    let g = r.twod.paint.clone().unwrap().grid;
    assert_eq!((g.width, g.height), (26, 15));
    assert_eq!(g.get(5, 5), want2);
    assert_eq!(g.get(0, 7), 4);
    r.paint_stop();
    assert!(r.select(&sprite));
    let c = r.clips_now();
    assert_eq!(c.start, "run");
    assert_eq!(c.names(), vec!["idle", "run"]);
    assert_eq!((c.list[0].first, c.list[0].count, c.list[1].first), (0, 2, 2));
    r.close();
    let _ = fs::remove_dir_all(&base);
}
