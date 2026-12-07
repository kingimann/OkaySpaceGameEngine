#include "test_framework.hpp"
#include <Okay.hpp>
#include <cstdio>
#include <filesystem>

using namespace okay;

// Easy-Save-3-style save system: typed values, many files, disk round-trip.
int main() {
    RUN_SUITE("savedata");

    const std::string path = "/tmp/okay_test_save.okaysave";
    std::remove(path.c_str());

    // --- Typed set/get round-trip through a file ------------------------------
    {
        SaveFile sf;
        sf.SetInt("coins", 120);
        sf.SetFloat("health", 7.5f);
        sf.SetBool("tutorialDone", true);
        sf.SetString("name", "Hero of Okay");
        sf.SetVec3("spawn", Vec3{1.5f, 0.0f, -3.0f});
        CHECK(sf.Save(path));

        SaveFile in;
        CHECK(in.Load(path));
        CHECK(in.GetInt("coins") == 120);
        CHECK_NEAR(in.GetFloat("health"), 7.5f, 0.001f);
        CHECK(in.GetBool("tutorialDone") == true);
        CHECK(in.GetString("name") == "Hero of Okay");
        Vec3 sp = in.GetVec3("spawn");
        CHECK_NEAR(sp.x, 1.5f, 0.001f);
        CHECK_NEAR(sp.z, -3.0f, 0.001f);
    }

    // --- Defaults for missing keys + Has/Delete -------------------------------
    {
        SaveFile sf;
        sf.Load(path);
        CHECK(sf.GetInt("missing", 42) == 42);
        CHECK(sf.Has("coins"));
        sf.Delete("coins");
        CHECK(!sf.Has("coins"));
    }

    // --- Save facade: write-through + per-file isolation ----------------------
    {
        const std::string f1 = "/tmp/okay_save_slot1.okaysave";
        const std::string f2 = "/tmp/okay_save_slot2.okaysave";
        std::remove(f1.c_str()); std::remove(f2.c_str());
        Save::DeleteFile(f1); Save::DeleteFile(f2);

        Save::SetInt("level", 3, f1);
        Save::SetInt("level", 9, f2);
        CHECK(Save::GetInt("level", 0, f1) == 3);   // files don't bleed into each other
        CHECK(Save::GetInt("level", 0, f2) == 9);
        CHECK(Save::FileExists(f1));                 // write-through persisted it

        // A fresh facade read (clear the in-memory cache) still sees the disk value.
        Save::DeleteFile(f2);                        // removes file + cache entry
        CHECK(!Save::FileExists(f2));
        CHECK(Save::GetInt("level", -1, f2) == -1);  // gone -> default

        std::remove(f1.c_str());
    }

    // Base dir (persistentDataPath): a relative save lands in the chosen folder;
    // absolute paths are never relocated; clearing it restores legacy behaviour.
    {
        std::filesystem::create_directories("/tmp/okay_savebase_test");
        Save::SetBaseDir("/tmp/okay_savebase_test");
        const std::string rel = "coins.okaysave";
        Save::DeleteFile(rel);
        Save::SetInt("n", 42, rel);
        CHECK(Save::GetInt("n", 0, rel) == 42);
        CHECK(std::filesystem::exists("/tmp/okay_savebase_test/coins.okaysave"));
        Save::DeleteFile(rel);

        const std::string abs = "/tmp/okay_abs_save.okaysave";
        Save::DeleteFile(abs);
        Save::SetInt("x", 7, abs);
        CHECK(std::filesystem::exists(abs));   // absolute path bypasses the base dir
        Save::DeleteFile(abs);

        Save::SetBaseDir("");   // restore for any later tests
        std::filesystem::remove_all("/tmp/okay_savebase_test");
    }

    std::remove(path.c_str());
        // --- The save text without a file (savefmt::SaveText / ParseSaveText: what Save writes and Load reads) ----
    {
        SaveFile sf;
        sf.SetInt("b", 2);
        sf.SetString("a=key\n", "line\nbreak\\");
        const std::string text = savefmt::SaveText(sf.Raw());
        CHECK(text.rfind("okaysave 3\n", 0) == 0 && text.find("#end\n#sum ") != std::string::npos);
        CHECK(text.find("a\\=key\\n=s:line\\nbreak\\\\\n") < text.find("b=i:2\n"));   // keys in order, escaped
        CHECK(sf.Save("/tmp/okay_test_save_text.okaysave"));
        std::string disk;
        CHECK(savefmt::ReadFileCapped("/tmp/okay_test_save_text.okaysave", 1 << 20, disk) && disk == text);
        std::remove("/tmp/okay_test_save_text.okaysave");
        std::remove("/tmp/okay_test_save_text.okaysave.bak");
        std::unordered_map<std::string, std::string> back;
        std::string why;
        CHECK(savefmt::ParseSaveText(text, back) && back == sf.Raw());
        std::string cut = text.substr(0, text.size() - 3);
        CHECK(!savefmt::ParseSaveText(cut, back, &why) && why.find("cut short") != std::string::npos);
        std::string edited = text;
        edited[text.find("i:2")] = 'j';
        CHECK(!savefmt::ParseSaveText(edited, back, &why) && why.find("checksum") != std::string::npos);
        CHECK(savefmt::ParseSaveText("okaysave 1\nx=s:1\n", back) && back.at("x") == "s:1");
        CHECK(!savefmt::ParseSaveText("okaysave 4\n", back, &why) && why.find("newer") != std::string::npos);
    }

    TEST_MAIN_RESULT();
}
