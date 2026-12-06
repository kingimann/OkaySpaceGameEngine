#include "test_framework.hpp"
#include <Okay.hpp>
#include <cstdio>
#include <fstream>

using namespace okay;

int main() {
    RUN_SUITE("ui_extra");

    // --- Tweening: tween_move animates the transform to the target ------
    {
        Scene s("Tw"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Mover");
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_move(5, 3, 1.0, \"out_quad\"); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);   // 1.5s, past the 1s tween
        CHECK_NEAR(go->transform->localPosition.x, 5.0f, 0.05f);
        CHECK_NEAR(go->transform->localPosition.y, 3.0f, 0.05f);
    }

    // --- Tween on-complete: a named callback fires when the tween ends ---
    {
        Scene s("TwDone"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Mover");
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_move(5, 0, 1.0, \"linear\", \"done\"); }\n"
            "function done() { set_y(9); }\n");
        s.Start();
        s.Update(0.1f);
        CHECK_NEAR(go->transform->localPosition.y, 0.0f, 0.001f);   // not done yet
        for (int i = 0; i < 15; ++i) s.Update(0.1f);               // past the tween
        CHECK_NEAR(go->transform->localPosition.y, 9.0f, 0.001f);   // callback ran
    }

    // --- tween_jump lands exactly on the target ------------------------
    {
        Scene s("TwJump"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Coin");
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_jump(4, 1, 3, 1.0); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);
        CHECK_NEAR(go->transform->localPosition.x, 4.0f, 0.05f);
        CHECK_NEAR(go->transform->localPosition.y, 1.0f, 0.05f);
    }

    // --- tween_path ends at the last waypoint --------------------------
    {
        Scene s("TwPath"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Walker");
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_path(1.0, 2, 0, 2, 2, 0, 2); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);
        CHECK_NEAR(go->transform->localPosition.x, 0.0f, 0.05f);
        CHECK_NEAR(go->transform->localPosition.y, 2.0f, 0.05f);
    }

    // --- tween_move_by glides by a relative offset ---------------------
    {
        Scene s("TwBy"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Slide");
        go->transform->localPosition = {1, 1, 0};
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_move_by(3, 0, 1.0); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);
        CHECK_NEAR(go->transform->localPosition.x, 4.0f, 0.05f);   // 1 + 3
        CHECK_NEAR(go->transform->localPosition.y, 1.0f, 0.05f);
    }

    // --- tween_number counts a sibling TextRenderer up -----------------
    {
        Scene s("TwNum"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Score");
        go->AddComponent<TextRenderer>();
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_number(0, 100, 1.0, \"Score: \"); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);
        CHECK(go->GetComponent<TextRenderer>()->text == "Score: 100");
    }

    // --- tween_rotate_to / tween_scale_xy reach absolute targets -------
    {
        Scene s("TwRotScale"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Obj");
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_scale_xy(3, 5, 1.0); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);
        CHECK_NEAR(go->transform->localScale.x, 3.0f, 0.05f);
        CHECK_NEAR(go->transform->localScale.y, 5.0f, 0.05f);
    }

    // --- tween_ui_move / tween_ui_size animate a UI widget -------------
    {
        Scene s("TwUI"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        GameObject* go = s.CreateGameObject("Panel");
        auto* pn = go->AddComponent<UIPanel>();
        pn->position = {0, 0}; pn->size = {10, 10};
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_ui_move(200, 100, 1.0); tween_ui_size(300, 80, 1.0); }\n");
        s.Start();
        for (int i = 0; i < 15; ++i) s.Update(0.1f);
        CHECK_NEAR(pn->position.x, 200.0f, 0.5f);
        CHECK_NEAR(pn->position.y, 100.0f, 0.5f);
        CHECK_NEAR(pn->size.x, 300.0f, 0.5f);
        CHECK_NEAR(pn->size.y, 80.0f, 0.5f);
    }

    // --- Tween shake settles back to the starting position --------------
    {
        Scene s("TwShake"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Shaker");
        go->transform->localPosition = {2, 2, 0};
        go->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() { tween_shake(1.0, 0.5); }\n");
        s.Start();
        for (int i = 0; i < 10; ++i) s.Update(0.1f);   // past the 0.5s shake
        CHECK_NEAR(go->transform->localPosition.x, 2.0f, 0.001f);
        CHECK_NEAR(go->transform->localPosition.y, 2.0f, 0.001f);
    }

    // --- Save system: save_game writes a slot file; exists/delete work --
    {
        std::remove("saves/utest.okaygame");
        Scene s("Sv"); s.physicsEnabled = false;
        GameObject* go = s.CreateGameObject("Hero");
        auto* sc = go->AddComponent<ScriptComponent>("okayscript");
        sc->LoadSource(
            "var saved = 0; var existed = 0;\n"
            "function on_start() {\n"
            "  saved = save_game(\"utest\");\n"
            "  existed = save_exists(\"utest\");\n"
            "}\n");
        s.Start();
        CHECK_NEAR(sc->VM()->GetGlobal("saved").AsFloat(), 1.0f, 1e-4f);
        CHECK_NEAR(sc->VM()->GetGlobal("existed").AsFloat(), 1.0f, 1e-4f);
        CHECK(std::ifstream("saves/utest.okayslot").good());   // SaveGame writes the framework's slot files
        std::remove("saves/utest.okayslot");
    }

    // --- Scroll View: owning lookup, clamped scroll, child offset, save -
    {
        Scene s("Sc"); s.physicsEnabled = false;
        GameObject* svGo = s.CreateGameObject("Scroll");
        auto* sv = svGo->AddComponent<UIScrollView>();
        sv->position = {0, 0}; sv->size = {200, 100}; sv->contentHeight = 400;

        GameObject* item = s.CreateGameObject("Item");
        auto* btn = item->AddComponent<UIButton>();
        btn->anchor = UIAnchor::TopLeft; btn->position = {10, 150}; btn->size = {100, 30};
        item->transform->SetParent(svGo->transform, false);

        CHECK(OwningScrollView(item) == sv);
        CHECK_NEAR(sv->ScrollMax(), 300.0f, 1e-3f);   // 400 - 100
        sv->ScrollBy(1000.0f);                        // clamps to max
        CHECK_NEAR(sv->scroll, 300.0f, 1e-3f);
        sv->SetScroll(50.0f);

        // The child's resolved screen Y is shifted up by the scroll amount.
        Vec2 o, sz;
        GetUIScreenRect(item, 1280, 720, o, sz);
        CHECK_NEAR(o.y, 150.0f - 50.0f, 0.5f);

        // Serialization round-trips the scroll view.
        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* sv2 = s2.Find("Scroll")->GetComponent<UIScrollView>();
        CHECK(sv2 != nullptr);
        if (sv2) { CHECK_NEAR(sv2->size.x, 200.0f, 1e-3f); CHECK_NEAR(sv2->contentHeight, 400.0f, 1e-3f); }
    }

    // --- Layout Group: stacks children by their sizes + spacing --------
    {
        Scene s("Lay"); s.physicsEnabled = false;
        GameObject* g = s.CreateGameObject("List");
        auto* lg = g->AddComponent<UILayoutGroup>();
        lg->direction = UILayoutGroup::Direction::Vertical;
        lg->origin = {10, 20}; lg->spacing = 5.0f;

        auto addBtn = [&](float h) {
            GameObject* it = s.CreateGameObject("It");
            auto* b = it->AddComponent<UIButton>();
            b->size = {120, h};
            it->transform->SetParent(g->transform, false);
            return b;
        };
        UIButton* b0 = addBtn(30);
        UIButton* b1 = addBtn(40);
        UIButton* b2 = addBtn(20);
        lg->Arrange();

        CHECK_NEAR(b0->position.y, 20.0f, 1e-3f);             // origin.y
        CHECK_NEAR(b1->position.y, 20.0f + 30 + 5, 1e-3f);    // + b0 height + spacing
        CHECK_NEAR(b2->position.y, 20.0f + 30 + 5 + 40 + 5, 1e-3f);
        CHECK_NEAR(b0->position.x, 10.0f, 1e-3f);             // origin.x (vertical)
        CHECK_NEAR(lg->ContentSize(), 30.0f + 5 + 40 + 5 + 20, 1e-3f);

        // Horizontal lays out along X.
        lg->direction = UILayoutGroup::Direction::Horizontal;
        lg->Arrange();
        CHECK_NEAR(b1->position.x, 10.0f + 120 + 5, 1e-3f);
    }

    // --- Input field: focus on click, type, backspace, submit ----------
    {
        Scene s("In"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        GameObject* go = s.CreateGameObject("Field");
        auto* in = go->AddComponent<UIInputField>();
        in->anchor = UIAnchor::TopLeft; in->position = {0, 0}; in->size = {200, 40};
        s.Start();

        // Click inside to focus.
        Input::FeedMouse({20, 20}, 1u << 0);
        s.Update(0.016f);
        CHECK(in->focused);

        // Type via the OS text channel — uppercase + symbols work now.
        Input::FeedMouse({20, 20}, 0);      // release
        Input::ClearTypedText(); Input::FeedText("H"); s.Update(0.016f);
        Input::ClearTypedText(); Input::FeedText("i"); s.Update(0.016f);
        Input::ClearTypedText(); Input::FeedText("!"); s.Update(0.016f);
        CHECK(in->text == "Hi!");

        // Backspace removes the last char (edge-detected from the key state).
        Input::ClearTypedText();
        Input::FeedKeys({}); s.Update(0.016f);
        Input::FeedKeys({(char)8}); s.Update(0.016f);
        CHECK(in->text == "Hi");

        // Password mode masks the display but keeps the real text.
        in->contentType = UIInputField::ContentType::Password;
        CHECK(in->DisplayText() == "**");
        CHECK(in->text == "Hi");

        // Content type filters input: Integer rejects letters/symbols.
        in->contentType = UIInputField::ContentType::Integer;
        in->text.clear();
        Input::FeedKeys({});   // release the backspace key from the edge state
        Input::ClearTypedText(); Input::FeedText("4a2!"); s.Update(0.016f);
        CHECK(in->text == "42");
        in->contentType = UIInputField::ContentType::Standard;

        // Clicking outside removes focus.
        Input::FeedKeys({});
        Input::FeedMouse({500, 500}, 1u << 0);
        s.Update(0.016f);
        CHECK(!in->focused);

        // Serializes its text + placeholder.
        in->text = "saved"; in->placeholder = "name";
        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* in2 = s2.Find("Field")->GetComponent<UIInputField>();
        CHECK(in2 && in2->text == "saved");
        CHECK(in2 && in2->placeholder == "name");
    }

    // --- UI style customization round-trips through serialization -------
    {
        Scene s("style"); s.physicsEnabled = false;
        auto* pn = s.CreateGameObject("Panel")->AddComponent<UIPanel>();
        pn->cornerRadius = 12.0f;
        pn->borderWidth = 3.0f;
        pn->borderColor = Color::FromBytes(10, 20, 30, 40);
        auto* btn = s.CreateGameObject("Btn")->AddComponent<UIButton>();
        btn->cornerRadius = 8.0f;
        btn->fontScale = 3.5f;
        btn->borderWidth = 2.0f;
        btn->borderColor = Color::FromBytes(200, 100, 50, 255);
        pn->useGradient = true;
        pn->colorBottom = Color::FromBytes(5, 6, 7, 8);
        auto* tr = s.CreateGameObject("Txt")->AddComponent<TextRenderer>();
        tr->screenSpace = true;
        tr->align = 2;
        tr->outline = true;
        tr->outlineColor = Color::FromBytes(1, 2, 3, 4);
        tr->bold = true;

        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* pn2 = s2.Find("Panel")->GetComponent<UIPanel>();
        CHECK_NEAR(pn2->cornerRadius, 12.0f, 1e-4f);
        CHECK_NEAR(pn2->borderWidth, 3.0f, 1e-4f);
        CHECK_NEAR(pn2->borderColor.r, Color::FromBytes(10, 20, 30, 40).r, 1e-3f);
        CHECK(pn2->useGradient);
        CHECK_NEAR(pn2->colorBottom.a, Color::FromBytes(5, 6, 7, 8).a, 1e-3f);
        auto* btn2 = s2.Find("Btn")->GetComponent<UIButton>();
        CHECK_NEAR(btn2->cornerRadius, 8.0f, 1e-4f);
        CHECK_NEAR(btn2->fontScale, 3.5f, 1e-4f);
        CHECK_NEAR(btn2->borderWidth, 2.0f, 1e-4f);
        auto* tr2 = s2.Find("Txt")->GetComponent<TextRenderer>();
        CHECK(tr2->align == 2);
        CHECK(tr2->outline);
        CHECK(tr2->bold);
        CHECK_NEAR(tr2->outlineColor.g, Color::FromBytes(1, 2, 3, 4).g, 1e-3f);
    }

    // --- Dropdown: open on click, pick an option, fire on_change --------
    {
        Scene s("Dd"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        GameObject* go = s.CreateGameObject("Drop");
        auto* dd = go->AddComponent<UIDropdown>();
        dd->anchor = UIAnchor::TopLeft; dd->position = {0, 0}; dd->size = {200, 40};
        dd->options = {"A", "B", "C"}; dd->value = 0;
        dd->placeholder = "Pick one";
        // value = -1 shows the placeholder, not an option.
        dd->value = -1;
        CHECK(!dd->HasSelection() && dd->HeaderText() == "Pick one");
        dd->value = 0;
        s.Start();

        // Clear any leftover button state from earlier blocks, then click.
        Input::FeedMouse({10, 10}, 0);
        s.Update(0.016f);
        // Click the header to open.
        Input::FeedMouse({10, 10}, 1u << 0);
        s.Update(0.016f);
        CHECK(dd->open);

        // Release, then click the 3rd option (rows start at y=40, each 40 tall).
        Input::FeedMouse({10, 10}, 0);
        s.Update(0.016f);
        Input::FeedMouse({10, 40 + 80 + 10}, 1u << 0);   // row index 2 -> "C"
        s.Update(0.016f);
        CHECK(dd->value == 2);
        CHECK(!dd->open);
        CHECK(dd->Selected() == "C");

        // Round-trips options + selection through serialization.
        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* dd2 = s2.Find("Drop")->GetComponent<UIDropdown>();
        CHECK(dd2 && dd2->value == 2);
        CHECK(dd2 && dd2->options.size() == 3);
        CHECK(dd2 && dd2->options[1] == "B");
        CHECK(dd2 && dd2->placeholder == "Pick one");
        Input::FeedMouse({0, 0}, 0);
    }

    // --- UI script API: read/drive widgets by name from a script -------
    {
        Scene s("UiApi"); s.physicsEnabled = false;
        // Target widgets.
        auto* sl = s.CreateGameObject("Vol")->AddComponent<UISlider>();
        sl->value = 0.25f;
        auto* tg = s.CreateGameObject("Mute")->AddComponent<UIToggle>();
        tg->on = false;
        auto* dd = s.CreateGameObject("Quality")->AddComponent<UIDropdown>();
        dd->options = {"Low", "Medium", "High"}; dd->value = 0;
        auto* lbl = s.CreateGameObject("Label")->AddComponent<TextRenderer>();
        lbl->text = "old";

        // A controller script drives them all by name.
        auto* ctrl = s.CreateGameObject("Ctrl")->AddComponent<ScriptComponent>("okayscript");
        ctrl->LoadSource(
            "var read = 0; var pick = \"\";\n"
            "function on_start() {\n"
            "  ui_set_slider(\"Vol\", 0.8);\n"
            "  read = ui_slider_value(\"Vol\");\n"
            "  ui_set_toggle(\"Mute\", 1);\n"
            "  ui_set_dropdown(\"Quality\", 2);\n"
            "  pick = ui_dropdown_text(\"Quality\");\n"
            "  ui_set_text(\"Label\", \"new\");\n"
            "}\n");
        s.Start();

        CHECK_NEAR(sl->value, 0.8f, 1e-4f);
        CHECK(tg->on);
        CHECK(dd->value == 2);
        CHECK(lbl->text == "new");
        CHECK_NEAR(ctrl->VM()->GetGlobal("read").AsFloat(), 0.8f, 1e-4f);
        CHECK(ctrl->VM()->GetGlobal("pick").AsString() == "High");
    }

    // --- UIImage fill: FilledRect geometry + serialization -------------
    {
        Scene s("Fill"); s.physicsEnabled = false;
        auto* im = s.CreateGameObject("Bar")->AddComponent<UIImage>();
        im->size = {100, 20};
        im->cornerRadius = 6.0f;

        float ox, oy, fw, fh;
        // Right fill at 0.25 -> left quarter visible.
        im->fillMode = UIImage::FillMode::Right; im->fillAmount = 0.25f;
        im->FilledRect(100, 20, ox, oy, fw, fh);
        CHECK_NEAR(ox, 0.0f, 1e-4f); CHECK_NEAR(fw, 25.0f, 1e-4f);
        // Left fill at 0.25 -> right quarter visible (origin shifts).
        im->fillMode = UIImage::FillMode::Left;
        im->FilledRect(100, 20, ox, oy, fw, fh);
        CHECK_NEAR(ox, 75.0f, 1e-4f); CHECK_NEAR(fw, 25.0f, 1e-4f);
        // Up fill at 0.5 -> bottom half visible.
        im->fillMode = UIImage::FillMode::Up; im->fillAmount = 0.5f;
        im->FilledRect(100, 20, ox, oy, fw, fh);
        CHECK_NEAR(oy, 10.0f, 1e-4f); CHECK_NEAR(fh, 10.0f, 1e-4f);

        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* im2 = s2.Find("Bar")->GetComponent<UIImage>();
        CHECK(im2 && im2->fillMode == UIImage::FillMode::Up);
        CHECK_NEAR(im2->fillAmount, 0.5f, 1e-4f);
        CHECK_NEAR(im2->cornerRadius, 6.0f, 1e-4f);
    }

    // --- Slider / progress / toggle style round-trip -------------------
    {
        Scene s("Sty2"); s.physicsEnabled = false;
        auto* sl = s.CreateGameObject("Sld")->AddComponent<UISlider>();
        sl->cornerRadius = 7.0f; sl->knobSize = 1.2f; sl->showValue = true;
        sl->textColor = Color::FromBytes(11, 22, 33, 44);
        auto* pb = s.CreateGameObject("Bar")->AddComponent<UIProgressBar>();
        pb->cornerRadius = 9.0f; pb->showPercent = true;
        auto* tg = s.CreateGameObject("Tg")->AddComponent<UIToggle>();
        tg->cornerRadius = 5.0f;

        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* sl2 = s2.Find("Sld")->GetComponent<UISlider>();
        CHECK_NEAR(sl2->cornerRadius, 7.0f, 1e-4f);
        CHECK_NEAR(sl2->knobSize, 1.2f, 1e-4f);
        CHECK(sl2->showValue);
        CHECK_NEAR(sl2->textColor.a, Color::FromBytes(11, 22, 33, 44).a, 1e-3f);
        auto* pb2 = s2.Find("Bar")->GetComponent<UIProgressBar>();
        CHECK_NEAR(pb2->cornerRadius, 9.0f, 1e-4f);
        CHECK(pb2->showPercent);
        auto* tg2 = s2.Find("Tg")->GetComponent<UIToggle>();
        CHECK_NEAR(tg2->cornerRadius, 5.0f, 1e-4f);
    }

    // --- Tooltip: hover timing + serialization -------------------------
    {
        Scene s("Tt"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        GameObject* go = s.CreateGameObject("Help");
        auto* bt = go->AddComponent<UIButton>();
        bt->anchor = UIAnchor::TopLeft; bt->position = {0, 0}; bt->size = {100, 40};
        auto* tt = go->AddComponent<UITooltip>();
        tt->text = "Click me"; tt->delay = 0.3f;
        s.Start();

        // Pointer off the widget -> never ready.
        Input::FeedMouse({500, 500}, 0);
        s.Update(0.5f);
        CHECK(!tt->Ready());

        // Hover the widget; needs to accumulate past the delay.
        Input::FeedMouse({10, 10}, 0); s.Update(0.2f);
        CHECK(!tt->Ready());
        s.Update(0.2f);                 // total 0.4s > 0.3 delay
        CHECK(tt->Ready());

        // Leaving resets immediately.
        Input::FeedMouse({500, 500}, 0); s.Update(0.016f);
        CHECK(!tt->Ready());

        // A finger has no hover (mobile UI, 2026-11-30): held on the widget the hint shows after the delay, lifted it goes, and
        // the mouse the OS leaves where the finger was lifted does not bring it back.
        Input::ClearTypedText();
        Input::FeedTouch(31, 0, {10, 10}); Input::FeedMouse({10, 10}, 1); s.Update(0.2f);
        CHECK(!tt->Ready());
        Input::ClearTypedText(); s.Update(0.2f);
        CHECK(tt->Ready());                      // a long press
        Input::FeedTouch(31, 2, {10, 10}); Input::FeedMouse({10, 10}, 0); s.Update(0.016f);
        CHECK(!tt->Ready());
        Input::ClearTypedText(); s.Update(0.5f);
        CHECK(!tt->Ready());                     // the mouse still sits on it: no stuck hint
        Input::FeedMouse({12, 12}, 0); s.Update(0.4f);
        CHECK(tt->Ready());                      // the real mouse moves: hover works again
        Input::FeedMouse({500, 500}, 0); s.Update(0.016f);

        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* tt2 = s2.Find("Help")->GetComponent<UITooltip>();
        CHECK(tt2 && tt2->text == "Click me");
        CHECK(tt2 && tt2->delay > 0.29f && tt2->delay < 0.31f);
    }

    // --- Slider whole-numbers + progress fill direction ----------------
    {
        Scene s("set"); s.physicsEnabled = false;
        auto* sl = s.CreateGameObject("S")->AddComponent<UISlider>();
        sl->minValue = 0; sl->maxValue = 10; sl->wholeNumbers = true; sl->vertical = true;
        sl->SetValue(3.7f);
        CHECK_NEAR(sl->value, 4.0f, 1e-4f);    // snapped to integer

        auto* pb = s.CreateGameObject("P")->AddComponent<UIProgressBar>();
        pb->value = 0.25f; pb->fillDir = UIProgressBar::FillDir::BottomTop;
        float ox, oy, fw, fh;
        pb->FillRect(100, 80, ox, oy, fw, fh);
        CHECK_NEAR(fh, 20.0f, 1e-4f); CHECK_NEAR(oy, 60.0f, 1e-4f);  // grows from bottom

        auto* bn = s.CreateGameObject("Bn")->AddComponent<UIButton>();
        bn->hoverScale = 1.15f;
        auto* pl = s.CreateGameObject("Pl")->AddComponent<UIPanel>();
        pl->shadow = true; pl->shadowOffset = {7, 9};

        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        auto* sl2 = s2.Find("S")->GetComponent<UISlider>();
        CHECK(sl2->wholeNumbers);
        CHECK(sl2->vertical);
        auto* pb2 = s2.Find("P")->GetComponent<UIProgressBar>();
        CHECK(pb2->fillDir == UIProgressBar::FillDir::BottomTop);
        auto* bn2 = s2.Find("Bn")->GetComponent<UIButton>();
        CHECK_NEAR(bn2->hoverScale, 1.15f, 1e-4f);
        auto* pl2 = s2.Find("Pl")->GetComponent<UIPanel>();
        CHECK(pl2->shadow && pl2->shadowOffset.x > 6.9f && pl2->shadowOffset.y > 8.9f);
    }

    // --- Disabled widgets ignore input ---------------------------------
    {
        Scene s("dis"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        auto* tg = s.CreateGameObject("T")->AddComponent<UIToggle>();
        tg->position = {0, 0}; tg->size = {30, 30}; tg->interactable = false;
        s.Start();
        Input::FeedMouse({10, 10}, 0); s.Update(0.016f);
        Input::FeedMouse({10, 10}, 1u << 0); s.Update(0.016f);
        CHECK(!tg->on);   // disabled toggle ignored the click
        // Round-trips.
        std::string txt = SceneSerializer::Serialize(s);
        Scene s2("x"); SceneSerializer::Deserialize(s2, txt);
        CHECK(!s2.Find("T")->GetComponent<UIToggle>()->interactable);
        Input::FeedMouse({0, 0}, 0);
    }

    // --- Drag & drop: UIDraggable moves and reports a drop -------------
    {
        Scene s("dnd"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        auto* item = s.CreateGameObject("Item");
        auto* ip = item->AddComponent<UIPanel>(); ip->position = {0, 0}; ip->size = {40, 40};
        item->AddComponent<UIDraggable>();
        auto* slot = s.CreateGameObject("Slot");
        auto* sp = slot->AddComponent<UIPanel>(); sp->position = {200, 0}; sp->size = {60, 60};
        slot->AddComponent<UIDropTarget>();
        s.Start();
        Prefs::Clear();

        // Press on the item, drag toward the slot, release over it.
        Input::FeedMouse({10, 10}, 0); s.Update(0.016f);
        Input::FeedMouse({10, 10}, 1u << 0); s.Update(0.016f);   // grab
        Input::FeedMouse({220, 20}, 1u << 0); s.Update(0.016f);  // drag onto slot
        CHECK(ip->position.x > 100.0f);                          // moved
        Input::FeedMouse({220, 20}, 0); s.Update(0.016f);        // release on slot
        CHECK(item->GetComponent<UIDraggable>()->LastDropTarget() == slot);
        CHECK(Prefs::GetString("ui_drop_source", "") == "Item");
        CHECK(Prefs::GetString("ui_drop_target", "") == "Slot");
        Prefs::Clear(); Input::FeedMouse({0, 0}, 0);
    }

    // --- Scroll View wheel-scrolls in the built game (Input wheel) -----
    {
        Scene s("scroll"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        auto* sv = s.CreateGameObject("SV")->AddComponent<UIScrollView>();
        sv->position = {0, 0}; sv->size = {200, 100}; sv->contentHeight = 400;
        s.Start();
        CHECK_NEAR(sv->scroll, 0.0f, 1e-4f);
        // Wheel down over the viewport scrolls; clamped to ScrollMax (300).
        Input::ClearTypedText(); Input::FeedMouseWheel(-3.0f);
        Input::FeedMouse({20, 20}, 0);
        s.Update(0.016f);
        CHECK(sv->scroll > 0.0f);
        // Wheel only scrolls when the pointer is over the viewport.
        float was = sv->scroll;
        Input::ClearTypedText(); Input::FeedMouseWheel(-3.0f);
        Input::FeedMouse({900, 900}, 0);
        s.Update(0.016f);
        CHECK_NEAR(sv->scroll, was, 1e-4f);
        Input::ClearTypedText();
    }

    // --- Issue #888 finding 143: a wheel notch over a scroll view inside another scrolls only the inner one ------
    {
        Scene s("nested"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        GameObject* outerGo = s.CreateGameObject("Outer");
        auto* outer = outerGo->AddComponent<UIScrollView>();
        outer->position = {0, 0}; outer->size = {400, 300}; outer->autoContent = false; outer->contentHeight = 796;
        GameObject* innerGo = s.CreateGameObject("Inner");
        innerGo->transform->SetParent(outerGo->transform, false);
        auto* inner = innerGo->AddComponent<UIScrollView>();
        inner->position = {20, 20}; inner->size = {200, 100}; inner->autoContent = false; inner->contentHeight = 298;
        s.Start();
        Input::ClearTypedText(); Input::FeedMouseWheel(-1.0f);
        Input::FeedMouse({60, 60}, 0);   // over the inner view
        s.Update(0.016f);
        CHECK_NEAR(inner->scroll, 30.0f, 1e-3f);
        CHECK_NEAR(outer->scroll, 0.0f, 1e-3f);   // the page under the box stays put
        // Over the outer view only, the outer one scrolls.
        Input::ClearTypedText(); Input::FeedMouseWheel(-1.0f);
        Input::FeedMouse({300, 250}, 0);
        s.Update(0.016f);
        CHECK_NEAR(outer->scroll, 30.0f, 1e-3f);
        CHECK_NEAR(inner->scroll, 30.0f, 1e-3f);
        Input::ClearTypedText();
    }

    // --- Issue #888 finding 144: content that gets shorter pulls the scroll back inside the new end ---------------
    {
        Scene s("shrink"); s.physicsEnabled = false;
        UICanvas::Set(1280, 720);
        GameObject* svGo = s.CreateGameObject("List");
        auto* sv = svGo->AddComponent<UIScrollView>();
        sv->position = {0, 0}; sv->size = {200, 100};   // autoContent on (the default)
        std::vector<GameObject*> rows;
        for (int i = 0; i < 10; ++i) {
            GameObject* r = s.CreateGameObject("Row" + std::to_string(i));
            auto* b = r->AddComponent<UIButton>();
            b->anchor = UIAnchor::TopLeft; b->position = {0, 40.0f * i}; b->size = {180, 30};
            r->transform->SetParent(svGo->transform, false);
            rows.push_back(r);
        }
        UpdateUILayouts(s);
        CHECK(sv->ScrollMax() > 250.0f);
        sv->SetScroll(sv->ScrollMax());                 // scrolled to the end of the long list
        for (int i = 2; i < 10; ++i) rows[i]->active = false;   // the filter leaves two rows
        UpdateUILayouts(s);
        CHECK(sv->ScrollMax() < 1.0f);
        CHECK(sv->scroll <= sv->ScrollMax() + 1e-3f);   // not stuck past the end showing an empty box
    }

    // --- Menu navigation reaches toggles, sliders, dropdowns -----------
    {
        Scene s("nav"); s.physicsEnabled = false;
        auto* bt = s.CreateGameObject("B")->AddComponent<UIButton>();
        bt->position = {0, 0};
        auto* tg = s.CreateGameObject("T")->AddComponent<UIToggle>();
        tg->position = {0, 50}; tg->on = false;
        auto* sl = s.CreateGameObject("S")->AddComponent<UISlider>();
        sl->position = {0, 100}; sl->minValue = 0; sl->maxValue = 1; sl->value = 0.5f;

        Input::FeedKeys({}); NavigateUI(s);           // focus the first (button)
        CHECK(bt->IsFocused());
        Input::FeedKeys({'s'}); NavigateUI(s);        // down -> toggle
        CHECK(tg->IsFocused() && !bt->IsFocused());
        Input::FeedKeys({}); Input::FeedKeys({' '}); NavigateUI(s);  // activate toggle
        CHECK(tg->on);
        Input::FeedKeys({}); Input::FeedKeys({'s'}); NavigateUI(s);  // down -> slider
        CHECK(sl->IsFocused());
        Input::FeedKeys({}); Input::FeedKeys({'d'}); NavigateUI(s);  // right -> +5%
        CHECK(sl->value > 0.5f);
        Input::FeedKeys({});
    }

    // --- Raw Image: the UV rect tiles, offsets and mirrors the texture --------
    {
        UIRawImage ri;
        auto one = ri.Pieces(200, 100);                    // (0,0,1,1): the image once
        CHECK(one.size() == 1);
        CHECK_NEAR(one[0].w, 200.0f, 1e-3f); CHECK_NEAR(one[0].u1, 1.0f, 1e-4f);
        ri.uvW = 3; ri.uvH = 2;                            // tiled 3 x 2
        auto tiles = ri.Pieces(300, 200);
        CHECK(tiles.size() == 6);
        float area = 0; for (const auto& p : tiles) area += p.w * p.h;
        CHECK_NEAR(area, 300.0f * 200.0f, 1e-2f);
        ri.uvX = 0.5f; ri.uvW = 1; ri.uvH = 1;             // offset half an image: two pieces
        auto off = ri.Pieces(100, 100);
        CHECK(off.size() == 2);
        CHECK_NEAR(off[0].w, 50.0f, 1e-3f); CHECK_NEAR(off[0].u0, 0.5f, 1e-4f); CHECK_NEAR(off[1].u0, 0.0f, 1e-4f);
        ri.uvX = 1; ri.uvW = -1;                           // mirrored
        auto mir = ri.Pieces(100, 100);
        CHECK(mir.size() == 1);
        CHECK(mir[0].u0 > mir[0].u1);
        ri.uvX = 0; ri.uvW = 1; ri.scroll = {0.25f, 0};    // scrolling wraps the offset
        for (int i = 0; i < 5; ++i) ri.Update(1.0f);
        CHECK_NEAR(ri.uvX, 0.25f, 1e-4f);
        // Saved and loaded with the scene, and laid out like any widget.
        Scene s("raw");
        GameObject* g = s.CreateGameObject("Raw");
        auto* r = g->AddComponent<UIRawImage>();
        r->texture = "Assets/bg.png"; r->uvW = 4; r->uvH = 2; r->scroll = {0.1f, -0.2f};
        r->position = {10, 20}; r->size = {300, 150}; r->anchor = UIAnchor::Center;
        CHECK(GetUIRect(g).valid);
        Scene s2("raw2");
        GameObject* back = SceneSerializer::InstantiateFromText(s2, SceneSerializer::SerializeObject(*g));
        auto* rb = back ? back->GetComponent<UIRawImage>() : nullptr;
        CHECK(rb != nullptr);
        if (rb) {
            CHECK(rb->texture == "Assets/bg.png");
            CHECK_NEAR(rb->uvW, 4.0f, 1e-4f); CHECK_NEAR(rb->scroll.y, -0.2f, 1e-4f);
            CHECK_NEAR(rb->size.x, 300.0f, 1e-4f);
            CHECK(rb->anchor == UIAnchor::Center);
        }
    }

    // --- Phones: Expand keeps the whole layout on screen; Safe Area avoids notches --
    {
        Canvas cv; cv.referenceResolution = {1280, 720};
        cv.screenMatch = Canvas::ScreenMatch::Expand;
        CHECK_NEAR(cv.ScaleFactor(1179, 2556), 1179.0f / 1280.0f, 1e-4f);   // portrait phone: width limits
        CHECK_NEAR(cv.ScaleFactor(2560, 720), 1.0f, 1e-4f);                   // ultrawide: height limits
        cv.screenMatch = Canvas::ScreenMatch::Shrink;
        CHECK_NEAR(cv.ScaleFactor(1179, 2556), 2556.0f / 720.0f, 1e-3f);
        // A 780-wide menu fits a portrait phone with Expand (logical width >= 780).
        cv.screenMatch = Canvas::ScreenMatch::Expand;
        CHECK(1179.0f / cv.ScaleFactor(1179, 2556) >= 780.0f);

        Scene s("safe");
        GameObject* sa = s.CreateGameObject("Safe Area");
        sa->AddComponent<UISafeArea>();
        GameObject* hud = s.CreateGameObject("Score");
        hud->transform->SetParent(sa->transform, false);
        auto* p = hud->AddComponent<UIPanel>();
        p->anchor = UIAnchor::TopLeft; p->position = {0, 0}; p->size = {100, 40};
        UISafeInsets() = {0.0f, 0.05f, 0.0f, 0.02f};   // a notch at the top, a home bar at the bottom
        Vec2 o, sz;
        CHECK(GetUIScreenRect(sa, 1000, 2000, o, sz));
        CHECK_NEAR(o.y, 100.0f, 1e-3f); CHECK_NEAR(sz.y, 2000.0f - 100.0f - 40.0f, 1e-3f);
        CHECK(GetUIScreenRect(hud, 1000, 2000, o, sz));
        CHECK_NEAR(o.y, 100.0f, 1e-3f);                    // the HUD sits below the notch
        CHECK_NEAR(UIResolveOrigin(hud, 1000, 2000).y, 100.0f, 1e-3f);
        sa->GetComponent<UISafeArea>()->top = false;       // a side can be switched off
        CHECK_NEAR(UIResolveOrigin(hud, 1000, 2000).y, 0.0f, 1e-3f);
        UISafeInsets() = {};                               // desktop: fills the screen
        CHECK(GetUIScreenRect(sa, 1000, 2000, o, sz));
        CHECK_NEAR(sz.x, 1000.0f, 1e-3f); CHECK_NEAR(sz.y, 2000.0f, 1e-3f);
        // Saved with the scene, sides included.
        sa->GetComponent<UISafeArea>()->left = false;
        Scene s2("safe2");
        GameObject* back = SceneSerializer::InstantiateFromText(s2, SceneSerializer::SerializeObject(*sa));
        auto* sb = back ? back->GetComponent<UISafeArea>() : nullptr;
        CHECK(sb && !sb->left && !sb->top && sb->right && sb->bottom);
        // Canvas match mode round-trips; old saves (no field) keep blending.
        Scene s3("cv");
        GameObject* cg = s3.CreateGameObject("Canvas");
        cg->AddComponent<Canvas>()->screenMatch = Canvas::ScreenMatch::Shrink;
        Scene s4("cv2");
        GameObject* cb = SceneSerializer::InstantiateFromText(s4, SceneSerializer::SerializeObject(*cg));
        CHECK(cb && cb->GetComponent<Canvas>()->screenMatch == Canvas::ScreenMatch::Shrink);
    }

    TEST_MAIN_RESULT();
}
