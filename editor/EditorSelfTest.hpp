#pragma once
// The editor's headless self-test (EditorSelfTest.cpp). Moved out of main.cpp unchanged
// (docs/engine/modularization_plan.md Part B, move 12).

// Runs every check, prints "editor selftest: OK" or the failures; returns the process exit code (0 = passed).
int RunSelfTest();
