// The Inspector's "+ Add Part" browser (editor/main.cpp, popup "AddComponent"), drawn the way the editor draws it, through OkayUI (the
// stand-in imgui.h of okayui/probe first on the include path, as in the editor the release ships). The owner's report (2026-12-06): "it
// shows a list but when i click anything, nothing happens."
// Checks, headless:
//  1. the button opens the popup and the list has rows;
//  2. a mouse click on a row of the right-hand list (a Selectable in a child window of the popup) reports the click, so the part is
//     added, and the popup closes;
//  3. a click on a category on the left switches the list and keeps the popup open;
//  4. typing a search and pressing Enter adds the first match and closes the popup (the search box has the keys as the popup opens);
//  5. a row scrolled out of a child list in a popup or a modal (the Project panel's Move to... and Find References lists) takes no click.
// Written from the editor's own code (the popup's layout and calls), not from any other project.
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace okayuitest;

namespace {

struct AddPart {
    bool clickedButton = false;
    std::vector<std::string> added;
    std::string cat = "Looks";
    char filter[64] = "";
    bool open = false;
    OkayUI::Rect button{}, firstRow{}, secondCat{};
    int rowsShown = 0;
    bool editorLike = false;   // the editor's frame: Dear ImGui coordinates, framed widgets, the Inspector's label column, a Scene view after it
    int sceneClicks = 0;

    void Draw() {
        if (editorLike) {
            OkayUI::PushStyleVar(OkayUI::StyleVar_FramedWidgets, 1.0f);
            OkayUI::PushStyleVar(OkayUI::StyleVar_TextRowHeight, -1.0f);
        }
        if (OkayUI::Begin("Inspector", 0, 0, editorLike ? 300 : 900, 700)) {
            if (editorLike) OkayUI::PushStyleVar(OkayUI::StyleVar_LabelColumn, 120.0f);
            ImGui::Text("Object");
            const bool hit = ImGui::Button("+  Add Part", ImVec2(-1, 32));
            button = OkayUI::GetItemRect();
            if (hit) { filter[0] = '\0'; ImGui::OpenPopup("AddComponent"); }
            ImGui::SetNextWindowSize(ImVec2(680, 0), ImGuiCond_Always);
            ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            open = false; rowsShown = 0;
            if (ImGui::BeginPopup("AddComponent")) {
                open = true;
                ImGui::TextDisabled("%s", "Part");
                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                ImGui::SetNextItemWidth(-1);
                const bool enter = ImGui::InputTextWithHint("##acfilter", "Search", filter, sizeof(filter), ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::Separator();
                const bool searching = filter[0] != '\0';
                bool firstUsed = false;
                const ImVec2 body = ImGui::GetCursorPos();
                const float leftW = 210.0f, bodyH = 400.0f;
                ImGui::SetCursorPos(ImVec2(body.x + leftW + 8.0f, body.y));
                ImGui::BeginChild("##acitems", ImVec2(0, bodyH), ImGuiChildFlags_Borders);
                struct Row { const char* cat; const char* label; };
                static const Row kRows[] = {{"Looks", "Sprite"}, {"Looks", "Mesh"}, {"Physics", "Physics Body"}, {"Physics", "Box Collider"}};
                for (const Row& r : kRows) {
                    if (searching ? !std::strstr(r.label, filter) : cat != r.cat) continue;
                    ImGui::PushID(r.label);
                    bool clicked = ImGui::Selectable(r.label, false, ImGuiSelectableFlags_None, ImVec2(0, 24));
                    if (rowsShown == 0) firstRow = OkayUI::GetItemRect();
                    ImGui::PopID();
                    if (!clicked && searching && enter && !firstUsed) { firstUsed = true; clicked = true; }
                    ++rowsShown;
                    if (clicked) { added.push_back(r.label); ImGui::CloseCurrentPopup(); }
                }
                ImGui::EndChild();
                ImGui::SetCursorPos(body);
                ImGui::BeginChild("##accats", ImVec2(leftW, bodyH), ImGuiChildFlags_Borders);
                int ci = 0;
                for (const char* c : {"Looks", "Physics"}) {
                    char lbl[64]; std::snprintf(lbl, sizeof lbl, "%s##cat", c);
                    if (ImGui::Selectable(lbl, cat == c, ImGuiSelectableFlags_DontClosePopups, ImVec2(0, 24))) { cat = c; filter[0] = '\0'; }
                    if (ci++ == 1) secondCat = OkayUI::GetItemRect();
                }
                ImGui::EndChild();
                if (enter) { filter[0] = '\0'; ImGui::CloseCurrentPopup(); }
                ImGui::EndPopup();
            }
            if (editorLike) OkayUI::PopStyleVar();
        }
        OkayUI::End();
        if (editorLike) {   // the Scene view, drawn after the Inspector, under the popup (the popup opens at the display's centre)
            if (OkayUI::Begin("Scene", 300, 0, 700, 700)) {
                ImGui::InvisibleButton("##canvas", ImVec2(680, 660));
                if (ImGui::IsItemClicked()) ++sceneClicks;
            }
            OkayUI::End();
            OkayUI::PopStyleVar(2);
        }
    }
};

void Click(Sim& sim, AddPart& a, const OkayUI::Rect& r) {
    sim.Move(r.x + r.w * 0.5f, r.y + r.h * 0.5f); sim.Frame([&] { a.Draw(); });
    sim.down = true; sim.Frame([&] { a.Draw(); });
    sim.down = false; sim.Frame([&] { a.Draw(); });
}

void open_and_click_a_row() {
    Reset();
    Sim sim(1000, 760);
    AddPart a;
    sim.Frames(3, [&] { a.Draw(); });
    Click(sim, a, a.button);
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(a.open);
    CHECK(a.rowsShown == 2);
    CHECK(a.firstRow.w > 100.0f && a.firstRow.h >= 20.0f);
    Click(sim, a, a.firstRow);
    CHECK(a.added.size() == 1 && a.added[0] == "Sprite");
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(!a.open);
}

void category_then_row() {
    Reset();
    Sim sim(1000, 760);
    AddPart a;
    sim.Frames(3, [&] { a.Draw(); });
    Click(sim, a, a.button);
    sim.Frames(2, [&] { a.Draw(); });
    Click(sim, a, a.secondCat);
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(a.open);                       // a category click keeps the browser open
    CHECK(a.cat == "Physics");
    CHECK(a.added.empty());
    Click(sim, a, a.firstRow);
    CHECK(a.added.size() == 1 && a.added[0] == "Physics Body");
}

void editor_like_click() {
    Reset();
    OkayUI::UseImGuiCoordinates(true);
    Sim sim(1000, 760);
    AddPart a;
    a.editorLike = true;
    sim.Frames(3, [&] { a.Draw(); });
    Click(sim, a, a.button);
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(a.open);
    CHECK(a.rowsShown == 2);
    Click(sim, a, a.secondCat);
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(a.open && a.cat == "Physics");
    Click(sim, a, a.firstRow);
    CHECK(a.added.size() == 1 && !a.added.empty() && a.added[0] == "Physics Body");
    CHECK(a.sceneClicks == 0);   // the click went to the browser, not the view under it
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(!a.open);
    OkayUI::UseImGuiCoordinates(false);
}

void search_and_enter() {
    Reset();
    Sim sim(1000, 760);
    AddPart a;
    sim.Frames(3, [&] { a.Draw(); });
    Click(sim, a, a.button);
    sim.Frames(2, [&] { a.Draw(); });
    sim.text = "Body"; sim.Frame([&] { a.Draw(); }); sim.text.clear();
    sim.Frame([&] { a.Draw(); });
    CHECK(std::string(a.filter) == "Body");
    sim.edge[Key_Enter] = true; sim.Frame([&] { a.Draw(); }); sim.edge[Key_Enter] = false;
    CHECK(a.added.size() == 1 && a.added[0] == "Physics Body");
    sim.Frames(2, [&] { a.Draw(); });
    CHECK(!a.open);
}

// A button over a child list of 20 rows, 100 pixels tall, in a popup or a modal. Once the list is scrolled down its first rows sit above
// it, cut away, under the button: the button's click is the button's, not a hidden row's (rows are drawn after the button and used to win).
void hidden_rows_take_no_click(bool modal) {
    Reset();
    OkayUI::UseImGuiCoordinates(true);
    Sim sim(1000, 760);
    int rowClicked = -1, buttonClicks = 0;
    OkayUI::Rect above{}, list{}, shown{};
    auto ui = [&] {
        OkayUI::PushStyleVar(OkayUI::StyleVar_FramedWidgets, 1.0f);
        if (OkayUI::Begin("Main", 0, 0, 1000, 760)) {
            if (sim.frames == 1) ImGui::OpenPopup(modal ? "Move to" : "List");
            ImGui::SetNextWindowSize(ImVec2(400, 0), ImGuiCond_Always);
            const bool open = modal ? ImGui::BeginPopupModal("Move to", nullptr, 0) : ImGui::BeginPopup("List");
            if (open) {
                if (ImGui::Button("New Folder", ImVec2(160, 0))) ++buttonClicks;
                above = OkayUI::GetItemRect();
                ImGui::BeginChild("##rows", ImVec2(0, 100), ImGuiChildFlags_Borders);
                const float top = list.y + 2.0f;   // the list's top as drawn last frame
                for (int i = 0; i < 20; ++i) {
                    char lbl[16]; std::snprintf(lbl, sizeof lbl, "Folder %d", i);
                    const bool hit = ImGui::Selectable(lbl, false, ImGuiSelectableFlags_DontClosePopups, ImVec2(0, 24));
                    if (hit) rowClicked = i;
                    const OkayUI::Rect r = OkayUI::GetItemRect();
                    if (r.y >= top && shown.h == 0.0f) shown = r;
                }
                ImGui::EndChild();
                list = OkayUI::GetItemRect();
                ImGui::EndPopup();
            }
        }
        OkayUI::End();
        OkayUI::PopStyleVar();
    };
    sim.Frames(4, ui);
    CHECK(list.h > 0.0f && above.h > 0.0f);
    sim.Move(list.x + 40.0f, list.y + 50.0f); sim.Frame(ui);
    for (int i = 0; i < 6; ++i) { sim.wheel = -3.0f; sim.Frame(ui); }   // scroll the list down: its first rows go up, under the button
    sim.Frames(2, ui);
    sim.Move(above.x + 10.0f, above.y + above.h * 0.5f); sim.Frame(ui);
    sim.down = true; sim.Frame(ui); sim.down = false; sim.Frame(ui);
    CHECK(buttonClicks == 1);
    CHECK(rowClicked == -1);
    // a row that is shown still takes its click
    shown = OkayUI::Rect{};
    sim.Frame(ui);
    CHECK(shown.h > 0.0f);
    sim.Move(shown.x + 20.0f, shown.y + shown.h * 0.5f); sim.Frame(ui);
    sim.down = true; sim.Frame(ui); sim.down = false; sim.Frame(ui);
    CHECK(rowClicked > 0);
    OkayUI::UseImGuiCoordinates(false);
}

}  // namespace

int main() {
    RUN_SUITE("okayui port add part");
    open_and_click_a_row();
    category_then_row();
    editor_like_click();
    search_and_enter();
    hidden_rows_take_no_click(false);
    hidden_rows_take_no_click(true);
    TEST_MAIN_RESULT();
}
